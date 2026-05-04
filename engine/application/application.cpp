#include "application.h"
#include "application_internal.h"
#include "game_loop.h"
#include "textured_quad_render_path.h"
#include "triangle_render_path.h"
#include "engine/rendering/scene_renderer/scene_render_path.h"

#include "engine/core/config/engine_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <string>
#include <string_view>
#include <utility>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "shaders"
#endif

namespace duct::app {

static constexpr log::Category kLogCategory{"Application"};

Application::Impl::Impl(config::EngineConfig config, platform::Platform platform,
                        platform::Window window, std::unique_ptr<rhi::RHIDevice> rhiDevice,
                        std::unique_ptr<TriangleRenderPath> trianglePath,
                        std::unique_ptr<TexturedQuadRenderPath> texturedQuadPath,
                        std::unique_ptr<scene_renderer::SceneRenderPath> scenePath,
                        bool renderingEnabled, bool useTrianglePath, bool useTexturedQuadPath,
                        bool useScenePath)
    : config_(std::move(config)), platform_(std::move(platform)), window_(std::move(window)),
      rhiDevice_(std::move(rhiDevice)), trianglePath_(std::move(trianglePath)),
      texturedQuadPath_(std::move(texturedQuadPath)), scenePath_(std::move(scenePath)),
      renderingEnabled_(renderingEnabled), useTrianglePath_(useTrianglePath),
      useTexturedQuadPath_(useTexturedQuadPath), useScenePath_(useScenePath) {}

namespace {

[[nodiscard]] auto ToPlatformVsync(std::string_view value) -> platform::VsyncMode {
    if (value == "off")
        return platform::VsyncMode::Off;
    if (value == "on")
        return platform::VsyncMode::On;
    if (value == "adaptive")
        return platform::VsyncMode::Adaptive;
    return platform::VsyncMode::Mailbox;
}

[[nodiscard]] auto ToRhiPresentMode(std::string_view value) -> rhi::PresentMode {
    if (value == "off")
        return rhi::PresentMode::Immediate;
    if (value == "on")
        return rhi::PresentMode::Fifo;
    return rhi::PresentMode::Mailbox;
}

} // namespace

// Factory

auto Application::Create(const ApplicationDesc& desc) -> Result<Application> {
    DUCT_LOG_INFO(kLogCategory, "Creating application (config: %s)", desc.configPath);

    // 1. Load config. Missing files return defaults from LoadEngineConfig(); malformed files are
    // fatal.
    auto configResult = config::LoadEngineConfig(desc.configPath);
    config::EngineConfig config;
    if (configResult.IsOk()) {
        config = std::move(configResult).Unwrap();
        DUCT_LOG_INFO(kLogCategory, "Config loaded from %s", desc.configPath);
    } else {
        DUCT_LOG_ERROR(kLogCategory, "Failed to load config from %s: %s", desc.configPath,
                       std::string(configResult.GetMessage()).c_str());
        return Result<Application>::Err(configResult.GetError(),
                                        "Failed to load engine config: " +
                                            std::string(configResult.GetMessage()));
    }

    // 2. Init profiler (no-op if disabled at compile time)
    auto profilerResult = profiler::Init();
    if (profilerResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Profiler init failed - continuing without profiling");
    }

    // 3. Create Platform
    auto platformResult = platform::Platform::Create(
        platform::PlatformInitDesc{.appName = config.window.title.c_str()});
    if (platformResult.IsErr()) {
        return Result<Application>::Err(platformResult.GetError(), "Failed to create platform");
    }
    auto plat = std::move(platformResult).Unwrap();

    // 4. Create Window
    auto windowResult = plat.CreateWindow(platform::WindowDesc{
        .title = config.window.title.c_str(),
        .width = static_cast<std::uint32_t>(config.window.width),
        .height = static_cast<std::uint32_t>(config.window.height),
        .vsync = ToPlatformVsync(config.rendering.vsync),
        .resizable = config.window.resizable,
        .highDpi = config.window.highDpi,
    });
    if (windowResult.IsErr()) {
        return Result<Application>::Err(windowResult.GetError(), "Failed to create window");
    }
    auto window = std::move(windowResult).Unwrap();

    // 5. Create RHI Device (if rendering enabled)
    std::unique_ptr<rhi::RHIDevice> rhiDevice;
    if (desc.enableRendering) {
        rhi::RHIConfig rhiConfig{
            .enableValidation = config.rendering.validation,
            .enableDebugLabels = config.rendering.validation,
            .maxFramesInFlight = 2,
            .preferredPresentMode = ToRhiPresentMode(config.rendering.vsync),
        };

        auto deviceResult = rhi::CreateRHIDevice(rhiConfig, window);
        if (deviceResult.IsOk()) {
            rhiDevice = std::move(deviceResult).Unwrap();
            DUCT_LOG_INFO(kLogCategory, "RHI device created");
        } else {
            DUCT_LOG_ERROR(kLogCategory, "RHI device creation failed: %s",
                           std::string(deviceResult.GetMessage()).c_str());
            return Result<Application>::Err(deviceResult.GetError(),
                                            "Failed to create RHI device: " +
                                                std::string(deviceResult.GetMessage()));
        }
    }

    // Resolve shader directory.
    std::string shaderDir = config.rendering.shaderDir;
    if (shaderDir.empty() || shaderDir == "shaders") {
        shaderDir = DUCT_SHADER_DIR;
    }

    bool useTrianglePath = false;
    std::unique_ptr<TriangleRenderPath> trianglePath;
    bool useTexturedQuadPath = false;
    std::unique_ptr<TexturedQuadRenderPath> texturedQuadPath;
    bool useScenePath = false;
    std::unique_ptr<scene_renderer::SceneRenderPath> scenePath;

    // Create render paths based on mode.
    if (rhiDevice) {
        if (config.rendering.mode == "triangle") {
            auto triangleResult = TriangleRenderPath::Create(*rhiDevice, shaderDir);
            if (triangleResult.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Triangle render path creation failed: %s",
                               std::string(triangleResult.GetMessage()).c_str());
                return Result<Application>::Err(triangleResult.GetError(),
                                                "Failed to create triangle render path: " +
                                                    std::string(triangleResult.GetMessage()));
            }
            trianglePath = std::move(triangleResult).Unwrap();
            useTrianglePath = true;
            DUCT_LOG_INFO(kLogCategory, "Triangle render path created");
        } else if (config.rendering.mode == "textured_quad") {
            auto quadResult = TexturedQuadRenderPath::Create(*rhiDevice, shaderDir);
            if (quadResult.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Textured quad render path creation failed: %s",
                               std::string(quadResult.GetMessage()).c_str());
                return Result<Application>::Err(quadResult.GetError(),
                                                "Failed to create textured quad render path: " +
                                                    std::string(quadResult.GetMessage()));
            }
            texturedQuadPath = std::move(quadResult).Unwrap();
            useTexturedQuadPath = true;
            DUCT_LOG_INFO(kLogCategory, "Textured quad render path created");
        } else if (config.rendering.mode == "scene") {
            auto sceneResult = scene_renderer::SceneRenderPath::Create(*rhiDevice, shaderDir);
            if (sceneResult.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Scene render path creation failed: %s",
                               std::string(sceneResult.GetMessage()).c_str());
                return Result<Application>::Err(sceneResult.GetError(),
                                                "Failed to create scene render path: " +
                                                    std::string(sceneResult.GetMessage()));
            }
            scenePath = std::move(sceneResult).Unwrap();
            useScenePath = true;
            DUCT_LOG_INFO(kLogCategory, "Scene render path created");
        }
    }

    auto impl = std::make_unique<Impl>(std::move(config), std::move(plat), std::move(window),
                                       std::move(rhiDevice), std::move(trianglePath),
                                       std::move(texturedQuadPath), std::move(scenePath),
                                       desc.enableRendering, useTrianglePath, useTexturedQuadPath,
                                       useScenePath);

    DUCT_LOG_INFO(kLogCategory, "Application created successfully");
    return Result<Application>::Ok(Application(std::move(impl)));
}

// Move operations

Application::Application(Application&& other) noexcept : impl_(std::move(other.impl_)) {}

auto Application::operator=(Application&& other) noexcept -> Application& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

// Constructor / Destructor

Application::Application(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Application::~Application() {
    if (!impl_)
        return;

    DUCT_LOG_INFO(kLogCategory, "Shutting down application");

    // Shutdown order: reverse of init
    // 1. Wait for GPU work, then destroy resources that borrow the RHI device.
    if (impl_->rhiDevice_) {
        impl_->rhiDevice_->WaitIdle();
        impl_->texturedQuadPath_.reset();
        impl_->trianglePath_.reset();
        impl_->scenePath_.reset();
        impl_->rhiDevice_.reset();
        DUCT_LOG_INFO(kLogCategory, "RHI device shut down");
    }

    // 2. Window + Platform destroyed via unique_ptr members
    //    (Platform destructor calls SDL_Quit)

    // 3. Profiler shutdown
    profiler::Shutdown();

    DUCT_LOG_INFO(kLogCategory, "Application destroyed");
}

// Run

auto Application::Run() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::Unknown, "Application not initialized");
    }
    return game_loop::Run(*this);
}

// RequestQuit

void Application::RequestQuit() {
    if (impl_) {
        impl_->shouldQuit_ = true;
    }
}

} // namespace duct::app
