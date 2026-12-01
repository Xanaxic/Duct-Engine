#pragma once

#include "engine/application/cpu_scope_timing.h"
#include "engine/application/frame_timing.h"
#include "engine/application/gpu_frame_timing.h"
#include "engine/application/render_frame_completion.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/application/startup_handoff.h"
#include "engine/application/startup_transaction.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"
#include "engine/platform/platform.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace duct::rhi {
class Device;
}

namespace duct::app {

struct EngineContext;

class Application;

// Synchronous render-path creation boundary. The optional startup capability is move-only and may
// only be consumed during the factory call; runtime paths must not retain it.
struct RenderPathCreateContext {
    EngineContext& engine;
    std::string_view shaderDirectory;
    std::optional<StartupGateWriter> startupGates;
    config::RenderingConfig rendering{};
};

/// Optional factory for injecting a custom render path from outside
/// duct_application.  When set, Application::Create calls the factory with
/// a borrowed EngineContext and the resolved shader directory.
///
/// Semantics:
///   - factory returns Err  -> Application::Create propagates the error; init
///                             fails visibly.
///   - invalid/null owned paths cannot form a RenderPathRuntimeContract.
///   - factory is empty (default) -> built-in config-driven mode selection.
///             "scene" is the only production built-in mode; unknown modes return
///             an explicit error.
using RenderPathFactory =
    std::function<Result<RenderPathRuntimeContract>(RenderPathCreateContext context)>;

enum class PipelineDiskCacheMode : std::uint8_t { Disabled, UserLocal, Directory };
enum class PipelineDiskCacheProduct : std::uint8_t { Editor, ProjectManager, Runtime };

struct PipelineDiskCacheDesc {
    PipelineDiskCacheMode mode = PipelineDiskCacheMode::Disabled;
    PipelineDiskCacheProduct product = PipelineDiskCacheProduct::Runtime;
    std::filesystem::path directory;
};

/// Descriptor for Application creation.
struct ApplicationDesc {
    const char* configPath = "config/engine.toml";
    std::optional<std::filesystem::path> projectPath;
    // When present, Application's independent manifest reload must resolve this exact identity.
    // Non-workspace callers may omit it; an expected ID without projectPath is invalid.
    std::optional<core::ProjectId> expectedProjectId;
    std::optional<std::filesystem::path> engineResourceRoot;
    bool enableRendering = true;
    bool simulateMainWorld = true;
    bool renderPathRequiresEngineResources = false;
    // Optional presentation capability required by capture/diagnostic render paths. Product
    // paths leave this disabled; enabling it requires the primary swapchain to support CopySrc.
    bool requireSwapchainTransferSource = false;
    bool forceSingleQueue = false;
    bool disableCopyQueueTimestamps = false;
    platform::WindowChromeMode windowChromeMode = platform::WindowChromeMode::NativeDecorated;
    platform::WindowSystemPreference windowSystemPreference =
        platform::WindowSystemPreference::Automatic;
    // Immutable process/window-system routing policy selected before SDL is initialized.
    // Multi-viewport products/labs must opt in here; adapters may not mutate global hints later.
    platform::PointerRoutingPolicy pointerRoutingPolicy =
        platform::PointerRoutingPolicy::SingleWindowDefault;
    platform::WindowSizeConstraints windowSizeConstraints{};
    ApplicationInitialFramePolicy initialFramePolicy = ApplicationInitialFramePolicy::Immediate;

    // Workspace startup composition only. Non-workspace products leave both fields empty and do
    // not manufacture a transaction or gate capability.
    std::shared_ptr<StartupTransaction> startupTransaction;
    std::span<const StartupGateSpec> startupRenderPathGates;

    /// Optional render-path factory injected by the caller.
    /// When null the built-in config-driven mode is used.
    ///
    /// When non-null, set renderPathRequiresEngineResources=true if the custom
    /// path needs engine-owned built-in assets mounted at /engine. Built-in
    /// modes declare their requirements internally.
    RenderPathFactory renderPathFactory;

    // Optional product composition step after project mounts and main-world creation, before the
    // built-in render path consumes the world. The context and config are borrowed for this call.
    std::function<Result<void>(EngineContext&, const config::EngineConfig&)> prepareMainScene;
    PipelineDiskCacheDesc pipelineDiskCache{};
};

namespace game_loop {
auto Run(Application& app) -> Result<void>;
} // namespace game_loop

namespace product_render_runtime {
auto RenderOneFrame(Application& app, float deltaSeconds) -> Result<FrameOutcome>;
} // namespace product_render_runtime

/// Top-level engine lifecycle manager.
/// Owns Platform, Window, RHI Device, and drives the game loop.
/// Move-only — cannot be copied.
class Application {
  public:
    static auto Create(const ApplicationDesc& desc) -> Result<Application>;

    Application(Application&& other) noexcept;
    auto operator=(Application&& other) noexcept -> Application&;

    Application(const Application&) = delete;
    auto operator=(const Application&) -> Application& = delete;

    ~Application();

    /// Run the main loop. Blocks until quit is requested.
    auto Run() -> Result<void>;

    /// Signal the game loop to exit after the current frame.
    void RequestQuit();
    [[nodiscard]] auto GetGpuFrameTiming() const noexcept -> const GpuFrameTiming&;
    // Completed at the next loop boundary; absent until a submitted frame completes.
    [[nodiscard]] auto GetFrameTiming() const noexcept -> std::optional<FrameTiming>;
    [[nodiscard]] auto GetCpuScopeTiming() const noexcept -> std::optional<CpuScopeFrameTiming>;
    void SetCpuScopeRecordingEnabled(bool enabled) noexcept;

  private:
    struct Impl;
    explicit Application(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;

    friend auto game_loop::Run(Application& app) -> Result<void>;
    friend auto product_render_runtime::RenderOneFrame(Application& app, float deltaSeconds)
        -> Result<FrameOutcome>;
};

} // namespace duct::app
