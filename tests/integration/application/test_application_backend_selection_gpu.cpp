#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/core/io/path_codec.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/temp_dir.h"

#include <SDL3/SDL_video.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {

class BackendObservationRenderPath final : public duct::app::IRenderPath {
  public:
    [[nodiscard]] auto Name() const noexcept -> std::string_view override {
        return "BackendObservationRenderPath";
    }

    auto Tick(duct::app::EngineContext&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    auto BuildFrameGraph(duct::app::RenderPathFrameContext&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    void OnFramebufferResized(duct::app::EngineContext&, std::uint32_t, std::uint32_t) override {}
    void Shutdown(duct::app::RenderPathShutdownContext) override {}
};

struct BackendObservation {
    bool factoryCalled = false;
    duct::rhi::Backend actualBackend = duct::rhi::Backend::Vulkan;
    bool sdlWindowDeclaresVulkan = false;
    std::optional<duct::platform::PointerRoutingPolicy> pointerRoutingPolicy;
};

[[nodiscard]] auto CreateProbeFactory(BackendObservation& observation)
    -> duct::app::RenderPathFactory {
    return [&observation](duct::app::RenderPathCreateContext createContext)
               -> duct::Result<duct::app::RenderPathRuntimeContract> {
        auto& context = createContext.engine;
        if (context.platform == nullptr || context.window == nullptr ||
            context.rhiDevice == nullptr) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                duct::ErrorCode::NotInitialized,
                "Backend probe requires Application-owned Window and RHI device",
                duct::ErrorSubsystem::Application);
        }

        auto nativeHandle = context.window->GetNativeHandle();
        if (nativeHandle.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(nativeHandle).TakeError());
        }
        auto* sdlWindow = static_cast<SDL_Window*>(nativeHandle.Unwrap());
        if (sdlWindow == nullptr) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                duct::ErrorCode::InvalidData, "Backend probe received a null SDL window",
                duct::ErrorSubsystem::Application);
        }

        observation.factoryCalled = true;
        observation.actualBackend = context.rhiDevice->GetBackend();
        observation.sdlWindowDeclaresVulkan =
            (SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_VULKAN) != 0;
        auto pointerRouting = context.platform->GetPointerRoutingPolicy();
        if (pointerRouting.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(pointerRouting).TakeError());
        }
        observation.pointerRoutingPolicy = pointerRouting.Unwrap();
        return duct::app::RenderPathRuntimeContract::CreateLabOrTest(
            std::make_unique<BackendObservationRenderPath>());
    };
}

[[nodiscard]] auto CreateConfiguredApplication(std::string_view backend,
                                               BackendObservation& observation)
    -> duct::Result<duct::app::Application> {
    auto tempDirResult = duct::tests::TempDir::Create("application_backend_selection");
    if (tempDirResult.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(tempDirResult).TakeError());
    }
    auto tempDir = std::move(tempDirResult).Unwrap();
    const std::filesystem::path configPath = tempDir.Subpath("engine.toml");

    std::ofstream output(configPath, std::ios::binary | std::ios::trunc);
    if (!output.is_open()) {
        return duct::Result<duct::app::Application>::Err(duct::ErrorCode::PermissionDenied,
                                                         "Failed to create temporary engine config",
                                                         duct::ErrorSubsystem::Application);
    }
    output << "[window]\n"
              "title = \"Application Backend Selection GPU Test\"\n"
              "width = 320\n"
              "height = 200\n"
              "resizable = false\n"
              "high_dpi = false\n\n"
              "[rendering]\n"
              "backend = \""
           << backend
           << "\"\n"
              "validation = false\n"
              "vsync = \"off\"\n"
              "mode = \"scene\"\n";
    output.close();
    if (!output) {
        return duct::Result<duct::app::Application>::Err(duct::ErrorCode::DiskFull,
                                                         "Failed to write temporary engine config",
                                                         duct::ErrorSubsystem::Application);
    }

    auto configPathText = duct::io::PathToUtf8(configPath);
    if (configPathText.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(configPathText).TakeError());
    }
    const std::string configPathUtf8 = std::move(configPathText).Unwrap();

    duct::app::ApplicationDesc desc;
    desc.configPath = configPathUtf8.c_str();
    desc.pointerRoutingPolicy = duct::platform::PointerRoutingPolicy::CrossWindowDrag;
    desc.renderPathFactory = CreateProbeFactory(observation);
    return duct::app::Application::Create(desc);
}

TEST(ApplicationBackendSelectionGpu, VulkanConfigCreatesVulkanSurfaceAndDevice) {
    BackendObservation observation;
    auto applicationResult = CreateConfiguredApplication("vulkan", observation);

    ASSERT_TRUE(applicationResult.IsOk()) << applicationResult.GetError().Message();
    EXPECT_TRUE(observation.factoryCalled);
    EXPECT_EQ(observation.actualBackend, duct::rhi::Backend::Vulkan);
    EXPECT_TRUE(observation.sdlWindowDeclaresVulkan);
    ASSERT_TRUE(observation.pointerRoutingPolicy.has_value());
    EXPECT_EQ(*observation.pointerRoutingPolicy,
              duct::platform::PointerRoutingPolicy::CrossWindowDrag);
}

TEST(ApplicationBackendSelectionGpu, D3D12ConfigDoesNotFallbackToVulkan) {
    BackendObservation observation;
    auto applicationResult = CreateConfiguredApplication("d3d12", observation);

#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
    ASSERT_TRUE(applicationResult.IsOk()) << applicationResult.GetError().Message();
    EXPECT_TRUE(observation.factoryCalled);
    EXPECT_EQ(observation.actualBackend, duct::rhi::Backend::D3D12);
    EXPECT_FALSE(observation.sdlWindowDeclaresVulkan);
    ASSERT_TRUE(observation.pointerRoutingPolicy.has_value());
    EXPECT_EQ(*observation.pointerRoutingPolicy,
              duct::platform::PointerRoutingPolicy::CrossWindowDrag);
#else
    ASSERT_TRUE(applicationResult.IsErr());
    EXPECT_EQ(applicationResult.GetError().Code(), duct::ErrorCode::BackendFailure);
    EXPECT_NE(applicationResult.GetError().Message().find("D3D12"), std::string_view::npos);
    EXPECT_FALSE(observation.factoryCalled);
#endif
}

} // namespace
