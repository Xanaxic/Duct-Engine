#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/manager/project_manager_render_path.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/render/editor_render_path.h"
#include "engine/core/io/path_codec.h"

#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/product_render_frame_driver.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/application/scene_render_path_adapter.h"
#include "engine/camera/camera_component.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/core/math/packing.h"
#include "engine/ecs/world.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/material_texture_source.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/scoped_env_var.h"
#include "tests/shared/temp_dir.h"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace {

constexpr float kFrameDeltaSeconds = 1.0F / 60.0F;

// Exercise the same public rollback contract on the three real product implementations.
// Concrete lifecycle corruption is a separate programming-error case, not injected here.
void VerifyEarlyAbortContract(duct::app::IFrameLifecyclePath& path,
                              duct::app::EngineContext& engine) {
    for (int frame = 0; frame < 3; ++frame) {
        auto begun = path.BeginFrame(engine);
        ASSERT_TRUE(begun.IsOk()) << duct::FormatError(begun.GetError());
        EXPECT_TRUE(path.BindFrameResourceContext({}).IsErr());
        auto aborted = path.AbortFrame(duct::render::FrameAbortReason::ValidationFailed);
        ASSERT_TRUE(aborted.IsOk()) << duct::FormatError(aborted.GetError());
        EXPECT_TRUE(path.CurrentFrameSlot().IsErr());
        EXPECT_TRUE(path.AbortFrame(duct::render::FrameAbortReason::ValidationFailed).IsOk());
    }
}

// Faults surround the real Editor physicalization service. A tracked native submission
// still retires its resources; the failing tracking acknowledgement never reaches RetireFrame.
struct PreviewFrameFault : duct::app::IFramePhysicalizationPath {
    duct::app::IFramePhysicalizationPath* real = nullptr;
    duct::rhi::Backend backend{};
    bool removeBeforeSubmit = false;
    bool loseAcknowledgement = false;
    unsigned injections = 0;
    unsigned submittedFrames = 0;
    auto PhysicalizeFrameGraph(duct::frame_graph::Graph& graph,
                               duct::app::FrameResourceContext frame,
                               duct::rhi::GpuRetirementToken rollback)
        -> duct::Result<duct::frame_graph::Physicalization> override {
        if (removeBeforeSubmit) {
            ++injections;
            const auto native =
                backend == duct::rhi::Backend::Vulkan
                    ? duct::NativeErrorCode{duct::NativeErrorDomain::Vulkan, -4}
                    : duct::NativeErrorCode{duct::NativeErrorDomain::HResult, -2005270523};
            return duct::Result<duct::frame_graph::Physicalization>::Err(
                duct::Error(duct::ErrorCode::DeviceLost, "injected preview device removal",
                            duct::ErrorSubsystem::Rendering, native));
        }
        return real->PhysicalizeFrameGraph(graph, frame, rollback);
    }
    auto SubmitPhysicalizedFrame(duct::app::FrameResourceContext frame,
                                 duct::rhi::GpuRetirementToken token)
        -> duct::Result<void> override {
        DUCT_TRY(real->SubmitPhysicalizedFrame(frame, token));
        ++submittedFrames;
        if (loseAcknowledgement) {
            EXPECT_TRUE(token.IsValid());
            ++injections;
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "injected lost submission acknowledgement",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }
    auto AbortPhysicalizedFrame(duct::app::FrameResourceContext frame,
                                duct::rhi::GpuRetirementToken token)
        -> duct::Result<void> override {
        return real->AbortPhysicalizedFrame(frame, token);
    }
};

struct EditorRenderPathStartupFailureObservation final {
    bool factoryCalled = false;
    std::optional<duct::tests::TempDir> projectDirectory;
    duct::rhi::ValidationDiagnosticsHandle validationDiagnostics;
    duct::editor::EditorRenderPath* renderPath = nullptr;
    duct::platform::WindowId windowId{};
    duct::scene::World* sceneWorld = nullptr;
    duct::ecs::World* world = nullptr;
    duct::gpu_runtime::Runtime* gpuRuntime = nullptr;
};

struct EditorRenderPathStartupFailureScenario final {
    PreviewFrameFault* faults = nullptr;
    bool mountEngineResources = true;
    bool writeCorruptDefaultScene = false;
    bool enableVsync = false;
    duct::rhi::Backend backend = duct::rhi::Backend::Vulkan;
    std::function<duct::Result<void>(std::string_view)> uploadStagingReservationProbe{};
    bool gpuValidation = false;
};

[[nodiscard]] auto CreateEditorRenderPathFactory(
    duct::editor::SettingsSession& settings, EditorRenderPathStartupFailureObservation& observation,
    duct::tests::rendering::RequiredValidationDiagnosticsGuard& validationDiagnostics,
    EditorRenderPathStartupFailureScenario scenario) -> duct::app::RenderPathFactory {
    return [&settings, &observation, scenario,
            &validationDiagnostics](duct::app::RenderPathCreateContext context)
               -> duct::Result<duct::app::RenderPathRuntimeContract> {
        if (context.engine.window == nullptr || context.engine.rhiDevice == nullptr) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                duct::ErrorCode::NotInitialized,
                "Editor render path startup-failure GPU test requires the Application Window and "
                "RHI device",
                duct::ErrorSubsystem::Application);
        }
        if (scenario.uploadStagingReservationProbe) {
            // Application has created the runtime but no render-path allocations yet. Configure
            // the approved test probe before handing that same runtime object to the real Editor.
            auto runtime = duct::gpu_runtime::Runtime::Create(
                {.device = context.engine.rhiDevice,
                 .debugName = "application_gpu_runtime",
                 .budgetProvider =
                     [device = context.engine.rhiDevice] { return device->CaptureMemoryBudget(); },
                 .uploadStagingReservationProbe = scenario.uploadStagingReservationProbe});
            if (runtime.IsErr())
                return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                    std::move(runtime).TakeError());
            *context.engine.gpuRuntime = std::move(runtime).Unwrap();
        }
        observation.factoryCalled = true;
        observation.windowId = context.engine.window->Id();
        observation.sceneWorld = context.engine.sceneWorld;
        observation.world = context.engine.world;
        observation.gpuRuntime = context.engine.gpuRuntime;
        observation.validationDiagnostics = context.engine.rhiDevice->GetValidationDiagnostics();
        validationDiagnostics.Arm(observation.validationDiagnostics, scenario.backend);
        return duct::editor::EditorRenderPath::Create(std::move(context), {.settings = &settings})
            .AndThen([&](auto renderPath) {
                observation.renderPath = renderPath.get();
                VerifyEarlyAbortContract(*renderPath, context.engine);
                auto result = duct::app::RenderPathRuntimeContract::CreateManagedPhysicalized(
                    std::move(renderPath));
                if (result.IsOk() && scenario.faults) {
                    auto& services = std::get<duct::app::ManagedPhysicalizedFrameServices>(
                        result.Unwrap().Services());
                    scenario.faults->real = &services.physicalization.get();
                    scenario.faults->backend = scenario.backend;
                    services.physicalization = *scenario.faults;
                }
                return result;
            });
    };
}

[[nodiscard]] auto WriteEngineConfig(duct::tests::TempDir& tempDir, bool enableVsync = false,
                                     duct::rhi::Backend backend = duct::rhi::Backend::Vulkan,
                                     bool gpuBasedValidation = false)
    -> duct::Result<std::filesystem::path> {
    const std::filesystem::path configPath = tempDir.Subpath("engine.toml");
    std::ofstream output(configPath, std::ios::binary | std::ios::trunc);
    if (!output.is_open()) {
        return duct::Result<std::filesystem::path>::Err(
            duct::ErrorCode::PermissionDenied,
            "Failed to create editor render path startup failure engine config",
            duct::ErrorSubsystem::Application);
    }
    output << "[window]\n"
              "title = \"Editor Render Path Startup Failure GPU Test\"\n"
              "width = 1280\n"
              "height = 720\n"
              "resizable = true\n"
              "high_dpi = true\n\n"
              "[rendering]\n"
              "backend = \""
           << (backend == duct::rhi::Backend::D3D12 ? "d3d12" : "vulkan")
           << "\"\n"
              "validation = \"required\"\n"
              "vsync = \""
           << (enableVsync ? "on" : "off") << "\"\nmode = \"scene\"\n";
    if (gpuBasedValidation && backend == duct::rhi::Backend::D3D12)
        output << "gpu_based_validation = true\n";
    output.close();
    if (!output) {
        return duct::Result<std::filesystem::path>::Err(
            duct::ErrorCode::DiskFull,
            "Failed to write editor render path startup failure engine config",
            duct::ErrorSubsystem::Application);
    }
    return duct::Result<std::filesystem::path>::Ok(configPath);
}

[[nodiscard]] auto CreateEditorRenderPathStartupFailureApplication(
    duct::editor::SettingsSession& settings, EditorRenderPathStartupFailureScenario scenario,
    EditorRenderPathStartupFailureObservation& observation,
    duct::tests::rendering::RequiredValidationDiagnosticsGuard& validationDiagnostics)
    -> duct::Result<duct::app::Application> {
    auto tempDirResult = duct::tests::TempDir::Create("editor_render_path_startup_failure_gpu");
    if (tempDirResult.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(tempDirResult).TakeError());
    }
    observation.projectDirectory.emplace(std::move(tempDirResult).Unwrap());
    auto& tempDir = *observation.projectDirectory;
    auto configPathResult =
        WriteEngineConfig(tempDir, scenario.enableVsync, scenario.backend, scenario.gpuValidation);
    if (configPathResult.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(configPathResult).TakeError());
    }
    const std::filesystem::path configPath = std::move(configPathResult).Unwrap();
    const std::filesystem::path contentRoot = tempDir.Subpath("Content");
    std::error_code directoryError;
    std::filesystem::create_directories(contentRoot, directoryError);
    if (directoryError) {
        return duct::Result<duct::app::Application>::Err(
            duct::ErrorCode::PermissionDenied,
            "Failed to create editor render path startup failure project content directory",
            duct::ErrorSubsystem::Application);
    }

    const std::filesystem::path manifestPath = tempDir.Subpath("StartupFailure.ductproj");
    const duct::core::ProjectId projectId = duct::core::GenerateProjectIdV4();
    const duct::config::Project project{
        .id = projectId,
        .name = "EditorRenderPathStartupFailureGpu",
        .projectPath = manifestPath,
        .projectRoot = tempDir.Path(),
        .contentRoot = contentRoot,
        .defaultScene = "Scenes/start.ductscene",
        .engineConfigPath = configPath,
    };
    auto saved = duct::config::WriteProjectManifestAtomic(project, manifestPath);
    if (saved.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(saved).TakeError());
    }

    if (scenario.writeCorruptDefaultScene) {
        const std::filesystem::path sceneDir = contentRoot / "Scenes";
        std::error_code sceneDirectoryError;
        std::filesystem::create_directories(sceneDir, sceneDirectoryError);
        if (sceneDirectoryError) {
            return duct::Result<duct::app::Application>::Err(
                duct::ErrorCode::PermissionDenied,
                "Failed to create editor render path startup failure scene directory",
                duct::ErrorSubsystem::Application);
        }
        const std::filesystem::path scenePath = sceneDir / "start.ductscene";
        std::ofstream sceneOutput(scenePath, std::ios::binary | std::ios::trunc);
        if (!sceneOutput.is_open()) {
            return duct::Result<duct::app::Application>::Err(
                duct::ErrorCode::PermissionDenied, "Failed to create corrupt editor startup scene",
                duct::ErrorSubsystem::Application);
        }
        sceneOutput << "this is not a duct scene file";
        sceneOutput.close();
        if (!sceneOutput) {
            return duct::Result<duct::app::Application>::Err(
                duct::ErrorCode::DiskFull, "Failed to write corrupt editor startup scene",
                duct::ErrorSubsystem::Application);
        }
    }

    duct::app::ApplicationDesc desc;
    desc.projectPath = manifestPath;
    desc.expectedProjectId = projectId;
    desc.renderPathFactory =
        CreateEditorRenderPathFactory(settings, observation, validationDiagnostics, scenario);
    desc.renderPathRequiresEngineResources = scenario.mountEngineResources;
    if (scenario.mountEngineResources) {
        desc.engineResourceRoot = std::filesystem::path(DUCT_ENGINE_RESOURCE_DIR);
    }
    desc.initialFramePolicy = duct::app::ApplicationInitialFramePolicy::Immediate;
#if defined(_WIN32)
    desc.windowChromeMode = duct::platform::WindowChromeMode::CustomEditorChrome;
#endif
    desc.pointerRoutingPolicy = duct::platform::PointerRoutingPolicy::CrossWindowDrag;
    return duct::app::Application::Create(desc);
}

void VerifyEditorRenderPathStartupFailure(EditorRenderPathStartupFailureScenario scenario,
                                          duct::ErrorSubsystem expectedSubsystem,
                                          duct::ErrorCode expectedCode,
                                          std::string_view expectedMessageFragment) {
    duct::editor::SettingsSession settings;
    EditorRenderPathStartupFailureObservation observation;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto createResult = CreateEditorRenderPathStartupFailureApplication(
        settings, scenario, observation, validationDiagnostics);
    ASSERT_TRUE(createResult.IsErr())
        << "Editor render path startup-failure GPU test expected Application::Create to fail";
    EXPECT_TRUE(observation.factoryCalled);
    EXPECT_EQ(createResult.GetError().Subsystem(), expectedSubsystem);
    EXPECT_EQ(createResult.GetError().Code(), expectedCode);
    EXPECT_NE(createResult.GetError().Message().find(expectedMessageFragment),
              std::string_view::npos)
        << "Editor render path startup-failure error was: "
        << duct::FormatError(createResult.GetError());
}

// Both failure cases fail after EditorRenderPath has bound its frame lifecycle to the scene, so
// Application::Create tears the render path down through the default Impl destructor (no explicit
// Shutdown) - the M2a member-order window. The corrupt scene fails in OpenStartupScene; the missing
// engine resources fail in the editor box LoadResourceNow. The success case below exits through
// the managed Application shutdown instead and is a smoke test, not an M2a window.
TEST(EditorRenderPathStartupFailureGpu, VulkanCreateFailsOnCorruptDefaultSceneAndDestructsSafely) {
    VerifyEditorRenderPathStartupFailure(
        EditorRenderPathStartupFailureScenario{
            .mountEngineResources = true,
            .writeCorruptDefaultScene = true,
        },
        duct::ErrorSubsystem::Serialization, duct::ErrorCode::InvalidData, "scene");
}

TEST(EditorRenderPathStartupFailureGpu, VulkanCreateFailsWithoutEngineResourcesAndDestructsSafely) {
    VerifyEditorRenderPathStartupFailure(
        EditorRenderPathStartupFailureScenario{
            .mountEngineResources = false,
            .writeCorruptDefaultScene = false,
        },
        duct::ErrorSubsystem::Asset, duct::ErrorCode::AssetNotFound, "not found in registry");
}

TEST(EditorRenderPathStartupFailureGpu, VulkanCreateSucceedsWithEngineResourcesAndDestructsSafely) {
    duct::editor::SettingsSession settings;
    EditorRenderPathStartupFailureObservation observation;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto createResult =
        CreateEditorRenderPathStartupFailureApplication(settings,
                                                        EditorRenderPathStartupFailureScenario{
                                                            .mountEngineResources = true,
                                                            .writeCorruptDefaultScene = false,
                                                        },
                                                        observation, validationDiagnostics);
    ASSERT_TRUE(createResult.IsOk())
        << "Editor render path smoke expected Application::Create to succeed: "
        << duct::FormatError(createResult.GetError());
    EXPECT_TRUE(observation.factoryCalled);
    // The Application (and its real EditorRenderPath) is destroyed at scope end without
    // Application::Run(); this exercises the managed shutdown + Impl destruction path.
}

TEST(EditorRenderPathStartupFailureGpu,
     VulkanCompositeFramesRunThroughProductDriverAndContinueAfterNotPresented) {
    duct::editor::SettingsSession settings;
    EditorRenderPathStartupFailureObservation observation;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto createResult =
        CreateEditorRenderPathStartupFailureApplication(settings,
                                                        EditorRenderPathStartupFailureScenario{
                                                            .mountEngineResources = true,
                                                            .writeCorruptDefaultScene = false,
                                                        },
                                                        observation, validationDiagnostics);
    ASSERT_TRUE(createResult.IsOk())
        << "Editor composite frame test expected Application::Create to succeed: "
        << duct::FormatError(createResult.GetError());
    auto app = std::move(createResult).Unwrap();

    auto first = duct::app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(first.Unwrap()) ||
                std::holds_alternative<duct::app::FrameNotPresented>(first.Unwrap()));

    auto second = duct::app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
    ASSERT_TRUE(second.IsOk()) << duct::FormatError(second.GetError())
                               << "; a SceneWithUiComposite frame must not poison the next frame";
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(second.Unwrap()) ||
                std::holds_alternative<duct::app::FrameNotPresented>(second.Unwrap()));
}

auto EditorImages() -> std::vector<duct::dgui::Rect> {
    // Observe submitted image quads, excluding font and small icon geometry.
    std::vector<duct::dgui::Rect> result;
    const auto* drawData = ImGui::GetDrawData();
    if (drawData == nullptr)
        return result;
    const auto fontTexture = ImGui::GetIO().Fonts->TexRef.GetTexID();
    for (const auto* list : drawData->CmdLists) {
        for (const auto& command : list->CmdBuffer) {
            if (command.GetTexID() == fontTexture)
                continue;
            for (unsigned quad = 0; quad + 6 <= command.ElemCount; quad += 6) {
                duct::dgui::Rect rect{{FLT_MAX, FLT_MAX}, {-FLT_MAX, -FLT_MAX}};
                for (unsigned index = 0; index < 6; ++index) {
                    const auto& point =
                        list->VtxBuffer[command.VtxOffset +
                                        list->IdxBuffer[command.IdxOffset + quad + index]]
                            .pos;
                    rect.min.x = std::min(rect.min.x, point.x);
                    rect.min.y = std::min(rect.min.y, point.y);
                    rect.max.x = std::max(rect.max.x, point.x);
                    rect.max.y = std::max(rect.max.y, point.y);
                }
                if (rect.Width() > 100 && rect.Height() > 100)
                    result.push_back(rect);
            }
        }
    }
    return result;
}

struct RestorePointer {
    float x = 0, y = 0;

    RestorePointer() { (void)SDL_GetGlobalMouseState(&x, &y); }
    ~RestorePointer() { EXPECT_TRUE(SDL_WarpMouseGlobal(x, y)) << SDL_GetError(); }
};

auto MoveNativePointer(duct::dgui::Vec2 point) -> bool {
    const bool moved = SDL_WarpMouseGlobal(point.x, point.y);
    EXPECT_TRUE(moved) << SDL_GetError();
    if (moved)
        SDL_PumpEvents();
    return moved;
}

auto InputContext(const EditorRenderPathStartupFailureObservation& observation)
    -> duct::app::EngineContext {
    return {
        .window = static_cast<duct::platform::Window*>(ImGui::GetMainViewport()->PlatformHandle),
        .primaryWindowId = observation.windowId,
        .sceneWorld = observation.sceneWorld,
    };
}

template <typename Render>
auto ClickEditorPoint(EditorRenderPathStartupFailureObservation& observation,
                      duct::app::EngineContext& context, duct::dgui::Vec2 point,
                      ImGuiViewport& viewport, Render&& render) -> bool {
    auto* window = static_cast<duct::platform::Window*>(viewport.PlatformHandle);
    if (window == nullptr || !MoveNativePointer(point)) {
        ADD_FAILURE() << "Cannot aim the native cursor at the editor viewport";
        return false;
    }

    const duct::platform::PointerEventPositionData position{
        .local = {point.x - viewport.Pos.x, point.y - viewport.Pos.y},
        .desktop = {point.x, point.y},
        .hasLocal = true,
        .hasDesktop = true};
    duct::platform::Event event{.type = duct::platform::EventType::MouseMove,
                                .windowId = window->Id()};
    event.data.mouseMove = {.position = position};
    const auto send = [&] {
        const auto sent = observation.renderPath->HandleEvent(context, event);
        EXPECT_TRUE(sent.IsOk()) << duct::FormatError(sent.GetError());
        return sent.IsOk() && render();
    };
    if (!send())
        return false;
    event.data.mouseButton = {.position = position,
                              .button =
                                  static_cast<std::uint8_t>(duct::platform::MouseButton::Left)};
    event.type = duct::platform::EventType::MouseButtonDown;
    if (!send())
        return false;
    event.type = duct::platform::EventType::MouseButtonUp;
    return send();
}

void RenderInputFrame(duct::app::Application& app, bool* recovered = nullptr) {
    auto rendered = duct::app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
    ASSERT_TRUE(rendered.IsOk()) << duct::FormatError(rendered.GetError());
    if (std::holds_alternative<duct::app::FramePresented>(rendered.Unwrap()))
        return;
    const auto* skipped = std::get_if<duct::app::FrameNotPresented>(&rendered.Unwrap());
    ASSERT_TRUE(recovered && skipped &&
                skipped->reason == duct::app::FrameNotPresentedReason::RecoverableRenderPathFailure)
        << "Unexpected frame outcome: " << (skipped ? static_cast<int>(skipped->reason) : -1);
    *recovered = true;
}

void FocusEditorViewport(duct::app::Application& app,
                         EditorRenderPathStartupFailureObservation& observation) {
    // The first frame registers the viewport texture, the second submits its image quad.
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    auto context = InputContext(observation);
    ASSERT_NE(context.window, nullptr);
    ASSERT_TRUE(context.window->SetAlwaysOnTop(true).IsOk());
    struct RestoreWindow {
        duct::platform::Window& window;
        ~RestoreWindow() { EXPECT_TRUE(window.SetAlwaysOnTop(false).IsOk()); }
    } restoreWindow{*context.window};
    ASSERT_TRUE(context.window->Activate().IsOk());
    const auto images = EditorImages();
    ASSERT_EQ(images.size(), 1U);
    const auto& image = images.front();
    const duct::dgui::Vec2 point{image.min.x + image.Width() * 0.5F,
                                 image.min.y + image.Height() * 0.5F};
    ASSERT_TRUE(MoveNativePointer(point));
    auto native = context.window->GetNativeHandle();
    ASSERT_TRUE(native.IsOk()) << duct::FormatError(native.GetError());
    const auto ready = [&] {
        const auto focused = context.window->IsFocused();
        EXPECT_TRUE(focused.IsOk()) << duct::FormatError(focused.GetError());
        return focused.IsOk() && focused.Unwrap() && SDL_GetMouseFocus() == native.Unwrap();
    };
    const auto focusDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (!ready() && std::chrono::steady_clock::now() < focusDeadline) {
        SDL_PumpEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    ASSERT_TRUE(ready()) << "Click the Editor Render Path Startup Failure GPU Test viewport: "
                            "both native keyboard focus and native cursor ownership are required";
    // RenderOneFrame doesn't dispatch SDL events. Forward the observed focus before the click.
    duct::platform::Event focus{.type = duct::platform::EventType::WindowFocus,
                                .windowId = observation.windowId};
    focus.data.windowFocus = {.gained = true};
    ASSERT_TRUE(observation.renderPath->HandleEvent(context, focus).IsOk());
    // Focus is a native batch boundary. Process it before the pointer sequence so none of
    // the click events are still queued when the shortcut is delivered.
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    ASSERT_TRUE(ClickEditorPoint(observation, context, point, *ImGui::GetMainViewport(), [&] {
        RenderInputFrame(app);
        return !::testing::Test::HasFatalFailure();
    }));
}

void SendEditorKey(EditorRenderPathStartupFailureObservation& observation,
                   duct::platform::KeyCode code, bool down,
                   duct::platform::KeyModifierFlags modifiers = {},
                   std::uint16_t nativeModifiers = 0) {
    auto context = InputContext(observation);
    duct::platform::Event event{.type = down ? duct::platform::EventType::KeyDown
                                             : duct::platform::EventType::KeyUp,
                                .windowId = observation.windowId};
    event.data.key = {.key = static_cast<int>(code),
                      .modifiers = modifiers,
                      .mods = nativeModifiers,
                      .repeat = false};
    const auto sent = observation.renderPath->HandleEvent(context, event);
    ASSERT_TRUE(sent.IsOk()) << duct::FormatError(sent.GetError());
}

void CreateEmptyEntityFromInput(duct::app::Application& app,
                                EditorRenderPathStartupFailureObservation& observation) {
    const auto beforeCount = observation.world->GetEntityCount();
    std::vector<duct::core::SceneEntityId> before;
    observation.world->ForEachEntityWith<const duct::scene::SceneId>(
        [&](duct::ecs::EntityHandle, const duct::scene::SceneId& id) {
            before.push_back(id.value);
        });
    const auto modifiers = duct::platform::KeyModifier::Ctrl | duct::platform::KeyModifier::Shift;
    ASSERT_NO_FATAL_FAILURE(SendEditorKey(observation, duct::platform::KeyCode::N, true, modifiers,
                                          SDL_KMOD_CTRL | SDL_KMOD_SHIFT));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    ASSERT_EQ(observation.world->GetEntityCount(), beforeCount + 1U)
        << "Ctrl+Shift+N did not run the Workspace Create Empty command";
    std::vector<duct::ecs::EntityHandle> added;
    observation.world->ForEachEntityWith<const duct::scene::SceneId>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::SceneId& id) {
            if (std::ranges::find(before, id.value) == before.end())
                added.push_back(entity);
        });
    ASSERT_EQ(added.size(), 1U);
    EXPECT_EQ(observation.sceneWorld->GetName(added.front()), "Empty");
    ASSERT_NO_FATAL_FAILURE(SendEditorKey(observation, duct::platform::KeyCode::N, false));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
}

auto ProductWindow() -> ImGuiWindow* {
    return ImGui::FindWindowByName("Duct Editor###duct.editor.product.surface");
}

auto ProductItemId(const ImGuiWindow& window, std::string_view target, const char* nativeLabel)
    -> ImGuiID {
    return ImHashStr(nativeLabel, 0, ImHashStr(target.data(), target.size(), window.ID));
}

void ActivateRenderedItem(duct::app::Application& app, ImGuiWindow& window, std::string_view target,
                          bool* recovered = nullptr) {
    ImGui::ActivateItemByID(ProductItemId(window, target, "##dgui.hit_target"));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app, recovered));
}

void OpenLightingMenu(duct::app::Application& app) {
    auto* root = ProductWindow();
    ASSERT_NE(root, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        ActivateRenderedItem(app, *root, "editor.product.main_menu.Scene.popup.trigger"));
    auto& popups = GImGui->OpenPopupStack;
    ASSERT_EQ(popups.Size, 1);
    ASSERT_NE(popups.back().Window, nullptr);
    ASSERT_NO_FATAL_FAILURE(ActivateRenderedItem(
        app, *popups.back().Window, "editor.product.main_menu.Scene.popup.item.Lighting"));
    ASSERT_EQ(popups.Size, 2);
    ASSERT_NE(popups.back().Window, nullptr);
}

void EnableAutoPreviewFromProductMenu(duct::app::Application& app,
                                      EditorRenderPathStartupFailureObservation& observation) {
    ASSERT_NO_FATAL_FAILURE(OpenLightingMenu(app));
    auto& popups = GImGui->OpenPopupStack;
    const auto uncheckedVertices = popups.back().Window->DrawList->VtxBuffer.Size;
    ASSERT_NO_FATAL_FAILURE(
        ActivateRenderedItem(app, *popups.back().Window,
                             "editor.product.main_menu.Scene.popup.group.Lighting.item."
                             "duct.command.scene.lighting.auto"));
    ASSERT_EQ(popups.Size, 0);
    ASSERT_NO_FATAL_FAILURE(OpenLightingMenu(app));
    // No lighting input changed between draws. The checked item adds its accent dot to the
    // actual submenu geometry; merely observing the popup close would not prove Auto is on.
    EXPECT_GT(popups.back().Window->DrawList->VtxBuffer.Size, uncheckedVertices);
    ASSERT_NO_FATAL_FAILURE(SendEditorKey(observation, duct::platform::KeyCode::Escape, true));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    ASSERT_NO_FATAL_FAILURE(SendEditorKey(observation, duct::platform::KeyCode::Escape, false));
    // Escape closes the top submenu. Close the parent through its own trigger when still open.
    if (!popups.empty()) {
        auto* root = ProductWindow();
        ASSERT_NE(root, nullptr);
        ASSERT_NO_FATAL_FAILURE(
            ActivateRenderedItem(app, *root, "editor.product.main_menu.Scene.popup.trigger"));
    }
    ASSERT_EQ(popups.Size, 0);
}

void RunEditMenuCommand(duct::app::Application& app, std::string_view command,
                        bool* recovered = nullptr) {
    auto* root = ProductWindow();
    ASSERT_NE(root, nullptr);
    ASSERT_NO_FATAL_FAILURE(
        ActivateRenderedItem(app, *root, "editor.product.main_menu.Edit.popup.trigger"));
    auto& popups = GImGui->OpenPopupStack;
    ASSERT_EQ(popups.Size, 1);
    ASSERT_NE(popups.back().Window, nullptr);
    ASSERT_NO_FATAL_FAILURE(ActivateRenderedItem(
        app, *popups.back().Window,
        "editor.product.main_menu.Edit.popup.item.duct.command.edit." + std::string(command),
        recovered));
    ASSERT_EQ(popups.Size, 0);
}

void SelectHierarchyEntity(duct::app::Application& app,
                           const EditorRenderPathStartupFailureObservation& observation,
                           duct::core::SceneEntityId entity) {
    const duct::editor::HierarchyUiState state;
    auto projected = duct::editor::HierarchyProjection::Project(
        {.sceneWorld = observation.sceneWorld,
         .frame = {.frameSerial = 1, .activeDocumentName = "Scene"},
         .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << duct::FormatError(projected.GetError());
    auto* root = ProductWindow();
    ASSERT_NE(root, nullptr);
    for (const auto& row : projected.Unwrap().Model().rows) {
        auto address = projected.Unwrap().Resolve(row.key);
        ASSERT_TRUE(address.IsOk()) << duct::FormatError(address.GetError());
        if (address.Unwrap().entity == entity) {
            ASSERT_NO_FATAL_FAILURE(ActivateRenderedItem(
                app, *root, "editor.scene.hierarchy.row." + std::to_string(row.key.Value())));
            // The Inspector draws from the next frame's selected entity.
            ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
            return;
        }
    }
    FAIL() << "The target entity is not a rendered hierarchy row";
}

void EditInspectorPosition(duct::app::Application& app,
                           EditorRenderPathStartupFailureObservation& observation,
                           duct::core::SceneEntityId entity, std::size_t axis,
                           std::string_view text, bool* recovered = nullptr) {
    auto reflection = duct::editor_framework::ReflectionContext::Create();
    ASSERT_TRUE(reflection.IsOk()) << duct::FormatError(reflection.GetError());
    const duct::editor::InspectorUiState state;
    auto projected = duct::editor::InspectorProjection::Project(
        {.sceneWorld = observation.sceneWorld,
         .reflection = &reflection.Unwrap(),
         .frame = {.frameSerial = 1, .primarySelection = entity},
         .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << duct::FormatError(projected.GetError());
    std::optional<duct::editor::UiKey> position;
    for (const auto& section : projected.Unwrap().Model().sections) {
        for (const auto& row : section.rows) {
            if (const auto* vector = std::get_if<duct::editor::inspector::Float3RowModel>(&row);
                vector && vector->label == "Position")
                position = vector->key;
        }
    }
    ASSERT_TRUE(position.has_value());
    auto* root = ProductWindow();
    ASSERT_NE(root, nullptr);
    const auto id = ProductItemId(*root,
                                  "editor.inspector.float3." + std::to_string(position->Value()) +
                                      "." + std::to_string(axis),
                                  "##number_edit");
    ImGui::ActivateItemByID(id);
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    ASSERT_EQ(GImGui->ActiveId, id) << "Rendered Transform Position input did not activate";
    ASSERT_EQ(GImGui->InputTextState.ID, id);

    const duct::platform::KeyModifierFlags ctrl{
        .bits = duct::platform::KeyModifierBit(duct::platform::KeyModifier::Ctrl)};
    ASSERT_NO_FATAL_FAILURE(
        SendEditorKey(observation, duct::platform::KeyCode::A, true, ctrl, SDL_KMOD_CTRL));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    ASSERT_NO_FATAL_FAILURE(SendEditorKey(observation, duct::platform::KeyCode::A, false));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    auto context = InputContext(observation);
    duct::platform::Event chars{.type = duct::platform::EventType::TextInput,
                                .windowId = observation.windowId};
    ASSERT_LE(text.size(), chars.data.textInput.kMaxUtf8Bytes);
    std::ranges::copy(text, chars.data.textInput.utf8);
    chars.data.textInput.length = static_cast<std::uint8_t>(text.size());
    ASSERT_TRUE(observation.renderPath->HandleEvent(context, chars).IsOk());
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    ASSERT_EQ(std::string_view{GImGui->InputTextState.GetText()}, text)
        << "The rendered Position field must consume the replacement text before Enter";
    ASSERT_NO_FATAL_FAILURE(SendEditorKey(observation, duct::platform::KeyCode::Return, true));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app, recovered));
    ASSERT_NE(GImGui->ActiveId, id) << "Position edit must commit and release the native field";
    ASSERT_NO_FATAL_FAILURE(SendEditorKey(observation, duct::platform::KeyCode::Return, false));
}

void ExpectPosition(const EditorRenderPathStartupFailureObservation& observation,
                    duct::core::SceneEntityId entity, duct::math::float3 expected) {
    const auto handle = observation.sceneWorld->FindBySceneId(entity);
    ASSERT_TRUE(handle.has_value());
    const auto transform = observation.world->GetComponent<duct::scene::Transform>(*handle);
    ASSERT_TRUE(transform.IsOk()) << duct::FormatError(transform.GetError());
    EXPECT_EQ(transform.Unwrap().get().position, expected);
}

void WaitForBakeFailure(duct::app::Application& app, bool& recovered) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!recovered && std::chrono::steady_clock::now() < deadline)
        ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app, &recovered));
    ASSERT_TRUE(recovered) << "Bake did not reach the real recoverable render boundary";
}

void ExpectCleanRuntime(duct::gpu_runtime::Runtime& gpu) {
    gpu.CollectRetired();
    const auto ledger = gpu.CaptureLedgerSnapshot();
    EXPECT_EQ(ledger.stagingRingInFlightBytes, 0U);
    EXPECT_EQ(ledger.uploadTicketCount, 0U);
    EXPECT_EQ(ledger.readbackTicketCount, 0U);
}

void VerifyReadbackFailureRecovery(duct::rhi::Backend backend, bool irradiance = false) {
    auto temporary = duct::tests::TempDir::Create("editor_capture_recovery_gpu");
    ASSERT_TRUE(temporary.IsOk());
    auto testDirectory = std::move(temporary).Unwrap();
    duct::tests::ScopedEnvVar userConfig{"APPDATA"};
    userConfig.Set(testDirectory.Path().string());
    duct::editor::SettingsSession settings;
    EditorRenderPathStartupFailureObservation observation;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto created = CreateEditorRenderPathStartupFailureApplication(settings, {.backend = backend},
                                                                   observation, validation);
    ASSERT_TRUE(created.IsOk()) << duct::FormatError(created.GetError());
    auto app = std::move(created).Unwrap();
    auto entity = observation.sceneWorld->CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    if (irradiance) {
        ASSERT_TRUE(
            observation.world->AddComponent<duct::scene::IrradianceVolume>(entity.Unwrap()).IsOk());
    } else {
        ASSERT_TRUE(
            observation.world->AddComponent<duct::scene::ReflectionProbe>(entity.Unwrap()).IsOk());
    }
    const auto entityId = observation.sceneWorld->GetSceneId(entity.Unwrap());
    ASSERT_TRUE(entityId.has_value());
    RestorePointer restorePointer;
    ASSERT_NO_FATAL_FAILURE(FocusEditorViewport(app, observation));
    ASSERT_NO_FATAL_FAILURE(CreateEmptyEntityFromInput(app, observation));
    ASSERT_NO_FATAL_FAILURE(SelectHierarchyEntity(app, observation, *entityId));
    ASSERT_NO_FATAL_FAILURE(EnableAutoPreviewFromProductMenu(app, observation));
    auto& gpu = *observation.gpuRuntime;
    auto blocked = gpu.EnqueueReadback(gpu.ReadbackQueueCapacityBytes(), "capture_capacity");
    ASSERT_TRUE(blocked.IsOk()) << duct::FormatError(blocked.GetError());
    struct ReadbackReservation {
        duct::gpu_runtime::Runtime& runtime;
        std::optional<duct::gpu_runtime::ReadbackTicket> ticket;
        ~ReadbackReservation() { Release(); }
        void Release() {
            if (ticket) {
                const auto aborted = runtime.AbortReadback(*ticket);
                EXPECT_TRUE(aborted.IsOk()) << duct::FormatError(aborted.GetError());
                ticket.reset();
            }
        }
    } reservation{gpu, blocked.Unwrap()};
    const auto logStart = duct::log::SnapshotRecentEntries().nextSequence;
    bool recovered = false;
    ASSERT_NO_FATAL_FAILURE(
        EditInspectorPosition(app, observation, *entityId, 0, "0.25", &recovered));
    ASSERT_NO_FATAL_FAILURE(ExpectPosition(observation, *entityId, {0.25F, 0, 0}));
    ASSERT_NO_FATAL_FAILURE(WaitForBakeFailure(app, recovered));
    const auto logs = duct::log::SnapshotRecentEntries();
    EXPECT_TRUE(std::ranges::any_of(logs.entries, [logStart](const auto& entry) {
        return entry.sequence >= logStart &&
               entry.entry.message.find("readback queue full") != std::string::npos;
    }));
    // Keep the queue full: a retry would abort again, not present five healthy frames.
    for (int frame = 0; frame < 5; ++frame)
        ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    const auto leak = gpu.CaptureLeakReport();
    EXPECT_EQ(leak.readbackTickets.size(), 1U); // Only the deliberately held ticket remains.
    reservation.Release();
    ExpectCleanRuntime(gpu);
    const auto resources = observation.gpuRuntime->GetDevice().CaptureResourceLeakReport();
    EXPECT_FALSE(std::ranges::any_of(resources.committedResources, [](const auto& record) {
        return record.debugName == "reflection_hdr_readback";
    }));
}

TEST(EditorRenderPathStartupFailureGpu,
     VulkanReadbackFailureAbortsOnlyTheBakeFrameAndDoesNotRetry) {
    VerifyReadbackFailureRecovery(duct::rhi::Backend::Vulkan);
}

#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
TEST(EditorRenderPathStartupFailureGpu, D3D12ReadbackFailureAbortsOnlyTheBakeFrameAndDoesNotRetry) {
    VerifyReadbackFailureRecovery(duct::rhi::Backend::D3D12);
}
#endif

TEST(EditorRenderPathStartupFailureGpu,
     VulkanIrradianceMultiViewReadbackFailureRecoversProductFrames) {
    VerifyReadbackFailureRecovery(duct::rhi::Backend::Vulkan, true);
}
#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
TEST(EditorRenderPathStartupFailureGpu,
     D3D12IrradianceMultiViewReadbackFailureRecoversProductFrames) {
    VerifyReadbackFailureRecovery(duct::rhi::Backend::D3D12, true);
}
#endif

auto ReflectionPreviewTextures(duct::rhi::Device& device) -> std::vector<duct::rhi::TextureHandle> {
    std::vector<duct::rhi::TextureHandle> textures;
    for (const auto& record : device.CaptureResourceLeakReport().committedResources) {
        if (record.handleKind == "Texture" && record.debugName == "reflection_probe")
            textures.emplace_back(record.handleIndex, record.handleGeneration);
    }
    return textures;
}

struct ViewportReadback {
    duct::rhi::TextureInfo info{};
    std::vector<std::byte> pixels;
};

void ReadEditorViewport(duct::rhi::Device& device, ViewportReadback& output,
                        duct::rhi::Format expectedFormat = duct::rhi::Format::R16G16B16A16_SFloat) {
    // Observe the renderer's real output through public RHI diagnostics, not an alternate renderer
    // or a test-owned preview. The largest viewport excludes the 128x128 capture-face outputs.
    duct::rhi::TextureHandle viewport;
    duct::rhi::TextureInfo info;
    for (const auto& record : device.CaptureResourceLeakReport().committedResources) {
        if (record.handleKind != "Texture" || record.debugName != "forward_viewport_color")
            continue;
        const duct::rhi::TextureHandle handle{record.handleIndex, record.handleGeneration};
        auto queried = device.GetTextureInfo(handle);
        ASSERT_TRUE(queried.IsOk()) << duct::FormatError(queried.GetError());
        if (std::uint64_t{queried.Unwrap().width} * queried.Unwrap().height >
            std::uint64_t{info.width} * info.height) {
            viewport = handle;
            info = queried.Unwrap();
        }
    }
    ASSERT_TRUE(viewport.IsValid());
    ASSERT_EQ(info.format, expectedFormat);
    const std::uint64_t bytesPerTexel = duct::rhi::FormatBlockLayout(info.format).bytesPerBlock;
    const auto alignment = device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
    const std::uint64_t rowBytes = std::uint64_t{info.width} * bytesPerTexel;
    const auto pitch = (rowBytes + alignment - 1) / alignment * alignment;
    auto created = device.CreateBuffer({.size = pitch * info.height,
                                        .usage = duct::rhi::BufferUsage::TransferDst,
                                        .memoryUsage = duct::rhi::MemoryUsage::GpuToCpu,
                                        .debugName = "editor_preview_observation"});
    ASSERT_TRUE(created.IsOk()) << duct::FormatError(created.GetError());
    struct ReadbackBuffer {
        duct::rhi::Device& device;
        duct::rhi::BufferHandle handle;
        ~ReadbackBuffer() { device.DestroyBuffer(handle); }
    } buffer{device, created.Unwrap()};
    // This synchronous tooling read runs outside the product frame. Production Bake still uses
    // HdrCubeCapture's runtime tickets, submissions and retirement, unchanged.
    auto copied = device.CopyTextureToBuffer(
        viewport, buffer.handle,
        {.bufferRowLength = static_cast<std::uint32_t>(pitch / bytesPerTexel),
         .width = info.width,
         .height = info.height});
    ASSERT_TRUE(copied.IsOk()) << duct::FormatError(copied.GetError());
    std::vector<std::byte> padded(pitch * info.height);
    auto read = device.ReadBuffer(buffer.handle, 0, padded);
    ASSERT_TRUE(read.IsOk()) << duct::FormatError(read.GetError());
    output.info = info;
    output.pixels.resize(rowBytes * info.height);
    for (std::uint32_t y = 0; y < info.height; ++y)
        std::copy_n(padded.begin() + y * pitch, rowBytes, output.pixels.begin() + y * rowBytes);
}

void ExpectSameViewport(const ViewportReadback& a, const ViewportReadback& b) {
    ASSERT_EQ(a.info.width, b.info.width);
    ASSERT_EQ(a.info.height, b.info.height);
    ASSERT_EQ(a.info.format, b.info.format);
    ASSERT_EQ(a.pixels.size(), b.pixels.size());
}

void VerifyPreviewEnvironmentLifetimes(duct::rhi::Backend backend) {
    using namespace duct;
    auto temporary = tests::TempDir::Create("preview_device_lifetimes");
    ASSERT_TRUE(temporary.IsOk());
    auto dir = std::move(temporary).Unwrap();
    tests::ScopedEnvVar config{"APPDATA"};
    config.Set(dir.Path().string());
    enum class Cut { BeforeSubmit, AfterSubmit, FirstUseAbort, Group, Healthy };
    std::set<std::uint64_t> generations;
    std::vector<std::byte> reference;
    for (const auto cut :
         {Cut::BeforeSubmit, Cut::AfterSubmit, Cut::FirstUseAbort, Cut::Group, Cut::Healthy}) {
        SCOPED_TRACE(static_cast<int>(cut));
        editor::SettingsSession settings;
        PreviewFrameFault fault;
        EditorRenderPathStartupFailureObservation observation;
        tests::rendering::RequiredValidationDiagnosticsGuard validation;
        auto created = CreateEditorRenderPathStartupFailureApplication(
            settings, {.faults = &fault, .backend = backend, .gpuValidation = true}, observation,
            validation);
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        auto app = std::move(created).Unwrap();
        auto& gpu = *observation.gpuRuntime;
        auto& device = gpu.GetDevice();
        const auto generation = device.QueueDeviceGeneration();
        ASSERT_TRUE(generations.insert(generation).second);
        auto box = observation.sceneWorld->CreateEntity().Unwrap();
        ASSERT_TRUE(observation.sceneWorld->SetTransform(box, {.position = {0, 2, -10}}).IsOk());
        auto& renderer = observation.world->AddComponent<scene::MeshRenderer>(box).Unwrap().get();
        renderer.meshRef.assetId = scene_renderer::kEditorBoxMeshAssetId;
        renderer.materials = {{scene_renderer::kEditorBoxMaterialAssetId}};
        const auto render = [&] {
            return app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
        };
        const auto start = log::SnapshotRecentEntries().nextSequence;
        const auto ready = [&] {
            const auto logs = log::ReadRecentDelta(start);
            return std::ranges::count_if(logs.entries, [&](const auto& e) {
                return e.entry.message.find("Preview environment resident:") != std::string::npos &&
                       e.entry.message.find("device=" + std::to_string(generation)) !=
                           std::string::npos;
            });
        };
        if (cut == Cut::Group) {
            // Block the real Global descriptor admission. No malformed native descriptors
            // and no changes to the environment producer or backend validation are needed.
            std::vector<gpu_runtime::DescriptorAllocation> held;
            for (;;) {
                auto slot = gpu.AllocateDescriptor({.scope = gpu_runtime::DescriptorScope::Global,
                                                    .debugName = "preview test reservation"});
                if (slot.IsErr()) {
                    ASSERT_EQ(slot.GetError().Code(), ErrorCode::DescriptorPoolExhausted);
                    break;
                }
                held.push_back(slot.Unwrap());
            }
            ASSERT_FALSE(held.empty());
            auto failed = render();
            const auto cleanup = device.IssueCompletedRetirementToken(
                rhi::GpuQueueClass::Graphics, "release preview reservations");
            ASSERT_TRUE(cleanup.IsOk()) << FormatError(cleanup.GetError());
            for (auto slot : held)
                ASSERT_TRUE(gpu.RetireDescriptor(slot, cleanup.Unwrap()).IsOk());
            gpu.CollectRetired();
            ASSERT_TRUE(failed.IsErr());
            const auto details = FormatError(failed.GetError());
            std::printf("[preview] generation=%llu group_failure=%s\n",
                        static_cast<unsigned long long>(generation), details.c_str());
            EXPECT_EQ(failed.GetError().Code(), ErrorCode::DescriptorPoolExhausted);
            EXPECT_NE(details.find("environment bind group"), std::string::npos) << details;
            EXPECT_NE(details.find("output="), std::string::npos);
            EXPECT_NE(details.find(core::FormatGuid(scene_renderer::kDefaultEnvironmentAssetId)),
                      std::string::npos);
            EXPECT_EQ(ready(), 0);
            const auto leaks = gpu.CaptureLeakReport();
            EXPECT_FALSE(std::ranges::any_of(leaks.descriptorAllocations, [](const auto& d) {
                return d.debugName == "preview test reservation" ||
                       d.debugName == "render_residency_environment_bind_group";
            }));
            continue;
        }
        const auto first = render();
        ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
        ASSERT_TRUE(std::holds_alternative<app::FramePresented>(first.Unwrap()));
        // The cold frame spends its upload budget on the environment; the box is not drawn yet.
        EXPECT_EQ(ready(), 0);
        if (cut == Cut::FirstUseAbort) {
            // Even the identical asset ID isn't a fallback use when the scene authors it.
            auto authored = observation.sceneWorld->CreateEntity().Unwrap();
            observation.world->AddComponent<scene::EnvironmentComponent>(authored)
                .Unwrap()
                .get()
                .environment.assetId = scene_renderer::kDefaultEnvironmentAssetId;
            ASSERT_TRUE(render().IsOk());
            EXPECT_EQ(ready(), 0);
            ASSERT_TRUE(observation.sceneWorld->DestroyEntity(authored).IsOk());
            fault.loseAcknowledgement = true;
            const auto failed = render();
            ASSERT_TRUE(failed.IsErr());
            EXPECT_NE(FormatError(failed.GetError()).find("SubmittedUntrackable"),
                      std::string::npos);
            EXPECT_EQ(fault.injections, 1U);
            EXPECT_EQ(ready(), 0);
            continue;
        }
        const auto shaded = render();
        ASSERT_TRUE(shaded.IsOk()) << FormatError(shaded.GetError());
        ASSERT_TRUE(std::holds_alternative<app::FramePresented>(shaded.Unwrap()));
        ASSERT_EQ(ready(), 1);
        const auto ledger = gpu.CaptureLeakReport();
        EXPECT_TRUE(std::ranges::any_of(ledger.descriptorAllocations, [](const auto& d) {
            return d.debugName == "render_residency_environment_bind_group";
        }));
        ViewportReadback image;
        ASSERT_NO_FATAL_FAILURE(ReadEditorViewport(device, image));
        if (reference.empty())
            reference = image.pixels;
        EXPECT_TRUE(std::ranges::equal(image.pixels, reference));
        if (cut == Cut::Healthy) {
            ASSERT_TRUE(observation.sceneWorld->DestroyEntity(box).IsOk());
            ASSERT_TRUE(render().IsOk());
            ViewportReadback empty;
            ASSERT_NO_FATAL_FAILURE(ReadEditorViewport(device, empty));
            ASSERT_EQ(empty.pixels.size(), image.pixels.size());
            std::size_t litTexels = 0;
            for (std::size_t i = 0; i < image.pixels.size(); i += 8) {
                for (std::size_t c = 0; c < 3; ++c) {
                    std::uint16_t a{}, b{};
                    std::memcpy(&a, image.pixels.data() + i + 2 * c, 2);
                    std::memcpy(&b, empty.pixels.data() + i + 2 * c, 2);
                    const auto value = math::HalfBitsToFloat(a);
                    if (value > .03F && std::abs(value - math::HalfBitsToFloat(b)) > .02F) {
                        ++litTexels;
                        break;
                    }
                }
            }
            std::printf("[preview] generation=%llu extent=%ux%u lit_foreground=%zu\n",
                        static_cast<unsigned long long>(generation), image.info.width,
                        image.info.height, litTexels);
            EXPECT_GT(litTexels, 100U);
            // Author the very same HDRI: only the authored path draws its skybox.
            // Compare background pixels, not the grid or geometry in the lower viewport.
            auto sky = observation.sceneWorld->CreateEntity().Unwrap();
            observation.world->AddComponent<scene::EnvironmentComponent>(sky)
                .Unwrap()
                .get()
                .environment.assetId = scene_renderer::kDefaultEnvironmentAssetId;
            ASSERT_TRUE(render().IsOk());
            ViewportReadback withSky;
            ASSERT_NO_FATAL_FAILURE(ReadEditorViewport(device, withSky));
            ASSERT_NO_FATAL_FAILURE(ExpectSameViewport(empty, withSky));
            const auto skyRegion = empty.pixels.size() / 4;
            std::size_t skyPixels = 0;
            for (std::size_t i = 0; i + 8 <= skyRegion; i += 8) {
                std::uint16_t a{}, b{};
                std::memcpy(&a, empty.pixels.data() + i, 2);
                std::memcpy(&b, withSky.pixels.data() + i, 2);
                if (std::abs(math::HalfBitsToFloat(a) - math::HalfBitsToFloat(b)) > .05F)
                    ++skyPixels;
            }
            EXPECT_GT(skyPixels, 100U);
            std::printf("[preview] authored-sky vs no-sky background pixels=%zu\n", skyPixels);
            EXPECT_EQ(ready(), 1);
            continue;
        }
        const auto before = fault.submittedFrames;
        fault.removeBeforeSubmit = cut == Cut::BeforeSubmit;
        fault.loseAcknowledgement = cut == Cut::AfterSubmit;
        auto failed = render();
        ASSERT_TRUE(failed.IsErr());
        const auto details = FormatError(failed.GetError());
        std::printf("[preview] generation=%llu failure=%s\n",
                    static_cast<unsigned long long>(generation), details.c_str());
        EXPECT_NE(details.find(cut == Cut::BeforeSubmit ? "DeviceRemoved" : "SubmittedUntrackable"),
                  std::string::npos)
            << details;
        EXPECT_NE(details.find(core::FormatGuid(scene_renderer::kDefaultEnvironmentAssetId)),
                  std::string::npos);
        EXPECT_EQ(failed.GetError().Code(),
                  cut == Cut::BeforeSubmit ? ErrorCode::DeviceLost : ErrorCode::BackendFailure);
        if (cut == Cut::BeforeSubmit) {
            const auto native = failed.GetError().NativeCode();
            ASSERT_TRUE(native.has_value());
            EXPECT_EQ(native->domain, backend == rhi::Backend::Vulkan ? NativeErrorDomain::Vulkan
                                                                      : NativeErrorDomain::HResult);
            EXPECT_EQ(native->value, backend == rhi::Backend::Vulkan ? -4 : -2005270523);
            EXPECT_EQ(fault.submittedFrames, before);
        } else {
            EXPECT_EQ(fault.submittedFrames, before + 1);
        }
        EXPECT_EQ(fault.injections, 1U);
        EXPECT_EQ(ready(), 1);
    }
}

TEST(EditorPreviewResidencyGpu, VulkanConsumesFallbackAcrossDeviceLifetimes) {
    VerifyPreviewEnvironmentLifetimes(duct::rhi::Backend::Vulkan);
}
#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
TEST(EditorPreviewResidencyGpu, D3D12ConsumesFallbackAcrossDeviceLifetimes) {
    VerifyPreviewEnvironmentLifetimes(duct::rhi::Backend::D3D12);
}
#endif

void VerifyPreviewUploadFailureRecovery(duct::rhi::Backend backend) {
    auto temporary = duct::tests::TempDir::Create("editor_preview_recovery_gpu");
    ASSERT_TRUE(temporary.IsOk());
    auto testDirectory = std::move(temporary).Unwrap();
    duct::tests::ScopedEnvVar userConfig{"APPDATA"};
    userConfig.Set(testDirectory.Path().string());
    duct::editor::SettingsSession settings;
    bool observeRefinement = false;
    std::size_t refinementReservations = 0;
    std::size_t injectedFailures = 0;
    EditorRenderPathStartupFailureObservation observation;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto created = CreateEditorRenderPathStartupFailureApplication(
        settings,
        {.backend = backend,
         .uploadStagingReservationProbe =
             [&](std::string_view target) {
                 if (observeRefinement && target == "render_residency_frame_uploads") {
                     ++refinementReservations;
                     if (injectedFailures == 0) {
                         ++injectedFailures;
                         return duct::Result<void>::Err(
                             duct::ErrorCode::OutOfMemory,
                             "Preview upload staging reservation refused",
                             duct::ErrorSubsystem::Rendering);
                     }
                 }
                 return duct::Result<void>::Ok();
             },
         .gpuValidation = true},
        observation, validation);
    ASSERT_TRUE(created.IsOk()) << duct::FormatError(created.GetError());
    auto app = std::move(created).Unwrap();
    auto entity = observation.sceneWorld->CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    ASSERT_TRUE(
        observation.world->AddComponent<duct::scene::ReflectionProbe>(entity.Unwrap()).IsOk());
    // Place it in front of the isolated workspace's default camera (0,2,-6), looking along -Z.
    ASSERT_TRUE(
        observation.sceneWorld->SetTransform(entity.Unwrap(), {.position = {0, 2, -10}}).IsOk());
    const auto entityId = observation.sceneWorld->GetSceneId(entity.Unwrap());
    ASSERT_TRUE(entityId.has_value());
    RestorePointer restorePointer;
    ASSERT_NO_FATAL_FAILURE(FocusEditorViewport(app, observation));
    ASSERT_NO_FATAL_FAILURE(CreateEmptyEntityFromInput(app, observation));
    ASSERT_NO_FATAL_FAILURE(SelectHierarchyEntity(app, observation, *entityId));
    auto& gpu = *observation.gpuRuntime;
    auto& device = gpu.GetDevice();

    // Capture the negative control at the final pose and selection, with Auto still off.
    ASSERT_NO_FATAL_FAILURE(EditInspectorPosition(app, observation, *entityId, 2, "-10.25"));
    ASSERT_NO_FATAL_FAILURE(ExpectPosition(observation, *entityId, {0, 2, -10.25F}));
    ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
    ASSERT_TRUE(ReflectionPreviewTextures(device).empty());
    ViewportReadback notBaked;
    ASSERT_NO_FATAL_FAILURE(ReadEditorViewport(device, notBaked));
    ASSERT_NO_FATAL_FAILURE(RunEditMenuCommand(app, "undo"));
    ASSERT_NO_FATAL_FAILURE(ExpectPosition(observation, *entityId, {0, 2, -10}));
    ASSERT_NO_FATAL_FAILURE(EnableAutoPreviewFromProductMenu(app, observation));
    ASSERT_TRUE(ReflectionPreviewTextures(device).empty());
    ASSERT_NO_FATAL_FAILURE(RunEditMenuCommand(app, "redo"));
    ASSERT_NO_FATAL_FAILURE(ExpectPosition(observation, *entityId, {0, 2, -10.25F}));

    auto completeTextures = ReflectionPreviewTextures(device);
    const auto previewDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (completeTextures.empty() && std::chrono::steady_clock::now() < previewDeadline) {
        ASSERT_NO_FATAL_FAILURE(RenderInputFrame(app));
        completeTextures = ReflectionPreviewTextures(device);
    }
    ASSERT_EQ(completeTextures.size(), 1U) << "The real Bake must upload its first complete stage";
    ViewportReadback complete;
    ASSERT_NO_FATAL_FAILURE(ReadEditorViewport(device, complete));
    ASSERT_NO_FATAL_FAILURE(ExpectSameViewport(complete, notBaked));
    std::size_t changedChannels = 0;
    for (std::size_t offset = 0; offset < complete.pixels.size(); offset += sizeof(std::uint16_t)) {
        std::uint16_t before = 0, after = 0;
        std::memcpy(&before, notBaked.pixels.data() + offset, sizeof(before));
        std::memcpy(&after, complete.pixels.data() + offset, sizeof(after));
        const auto a = duct::math::HalfBitsToFloat(before);
        const auto b = duct::math::HalfBitsToFloat(after);
        ASSERT_TRUE(std::isfinite(a) && std::isfinite(b)) << "RGBA16F channel at " << offset;
        changedChannels += std::round(255 * std::clamp(a, 0.0F, 1.0F)) !=
                           std::round(255 * std::clamp(b, 0.0F, 1.0F));
    }
    ASSERT_GT(changedChannels, 100U)
        << "Negative control: the complete preview must visibly differ from Not baked";
    ::testing::Test::RecordProperty("complete_preview_changed_unorm8_channels", changedChannels);

    // Fail only the refinement upload, after Forward accepted the first complete stage.
    const auto logStart = duct::log::SnapshotRecentEntries().nextSequence;
    observeRefinement = true;
    bool recovered = false;
    ASSERT_NO_FATAL_FAILURE(WaitForBakeFailure(app, recovered));
    ASSERT_EQ(injectedFailures, 1U);
    const auto logs = duct::log::SnapshotRecentEntries();
    EXPECT_TRUE(std::ranges::any_of(logs.entries, [logStart](const auto& entry) {
        return entry.sequence >= logStart &&
               entry.entry.message.find("Lighting bake request") != std::string::npos &&
               entry.entry.message.find("Preview upload staging reservation refused") !=
                   std::string::npos;
    }));
    // No retry is requested. The resident complete preview must remain the real Forward input.
    for (int frame = 0; frame < 5; ++frame) {
        auto rendered = duct::app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
        ASSERT_TRUE(rendered.IsOk()) << duct::FormatError(rendered.GetError());
        EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(rendered.Unwrap()));
    }
    ViewportReadback afterFailure;
    ASSERT_NO_FATAL_FAILURE(ReadEditorViewport(device, afterFailure));
    ASSERT_NO_FATAL_FAILURE(ExpectSameViewport(afterFailure, complete));
    std::size_t mismatchedBytes = 0;
    for (std::size_t i = 0; i < complete.pixels.size(); ++i)
        mismatchedBytes += afterFailure.pixels[i] != complete.pixels[i];
    EXPECT_EQ(mismatchedBytes, 0U) << "Forward must keep consuming the last complete preview";
    EXPECT_EQ(ReflectionPreviewTextures(device), completeTextures);
    EXPECT_EQ(refinementReservations, 1U) << "Failure must not restart refinement automatically";
    const auto probe =
        observation.world->GetComponent<duct::scene::ReflectionProbe>(entity.Unwrap());
    ASSERT_TRUE(probe.IsOk());
    EXPECT_TRUE(probe.Unwrap().get().reflection.assetId.IsNull())
        << "No published asset can mask loss of the in-memory preview";
    ExpectCleanRuntime(gpu);
}

TEST(EditorRenderPathStartupFailureGpu,
     VulkanPreviewUploadFailureKeepsRenderingTheLastCompleteStage) {
    VerifyPreviewUploadFailureRecovery(duct::rhi::Backend::Vulkan);
}

#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
TEST(EditorRenderPathStartupFailureGpu,
     D3D12PreviewUploadFailureKeepsRenderingTheLastCompleteStage) {
    VerifyPreviewUploadFailureRecovery(duct::rhi::Backend::D3D12);
}
#endif

TEST(EditorRenderPathStartupFailureGpu,
     VulkanLayoutSelectAndResizeRenderEveryPresetThroughProductDriver) {
    auto temporary = duct::tests::TempDir::Create("editor_layout_gpu");
    ASSERT_TRUE(temporary.IsOk());
    auto testDirectory = std::move(temporary).Unwrap();
    duct::tests::ScopedEnvVar userConfig{"APPDATA"};
    userConfig.Set(testDirectory.Path().string());
    duct::editor::SettingsSession settings;
    EditorRenderPathStartupFailureObservation observation;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto created = CreateEditorRenderPathStartupFailureApplication(
        settings, {.enableVsync = true}, observation, validationDiagnostics);
    ASSERT_TRUE(created.IsOk()) << duct::FormatError(created.GetError());
    auto app = std::move(created).Unwrap();
    auto createdBox = observation.sceneWorld->CreateEntity();
    ASSERT_TRUE(createdBox.IsOk());
    ASSERT_TRUE(observation.sceneWorld->SetTransform(createdBox.Unwrap(), {}).IsOk());
    auto boxMesh = observation.world->AddComponent<duct::scene::MeshRenderer>(createdBox.Unwrap());
    ASSERT_TRUE(boxMesh.IsOk());
    boxMesh.Unwrap().get().meshRef.assetId = duct::scene_renderer::kEditorBoxMeshAssetId;
    boxMesh.Unwrap().get().materials.push_back(
        {.assetId = duct::scene_renderer::kEditorBoxMaterialAssetId});
    const auto render = [&](bool resizing = false) {
        auto frame = duct::app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
        EXPECT_TRUE(frame.IsOk()) << duct::FormatError(frame.GetError());
        if (frame.IsErr())
            return false;
        const auto* skipped = std::get_if<duct::app::FrameNotPresented>(&frame.Unwrap());
        const bool completed =
            std::holds_alternative<duct::app::FramePresented>(frame.Unwrap()) ||
            (resizing && skipped &&
             skipped->reason ==
                 duct::app::FrameNotPresentedReason::PresentationOutOfDateAfterSubmission);
        EXPECT_TRUE(completed) << "non-presented reason="
                               << (skipped ? static_cast<int>(skipped->reason) : -1);
        return completed;
    };
    ASSERT_TRUE(render());
    ASSERT_TRUE(render());
    ASSERT_NE(ImGui::GetCurrentContext(), nullptr);

    ASSERT_EQ(EditorImages().size(), 1U);
    auto eventContext = InputContext(observation);
    RestorePointer restorePointer;
    // The product resolves the hovered HWND from the native cursor, including in popups.
    const auto visibleForPointer = eventContext.window->SetAlwaysOnTop(true);
    ASSERT_TRUE(visibleForPointer.IsOk()) << duct::FormatError(visibleForPointer.GetError());
    const auto click = [&](duct::dgui::Vec2 point, ImGuiViewport* viewport) {
        return ClickEditorPoint(observation, eventContext, point, *viewport, render);
    };
    const std::array modes{duct::editor::scene_viewport::LayoutMode::Single,
                           duct::editor::scene_viewport::LayoutMode::TwoColumns,
                           duct::editor::scene_viewport::LayoutMode::TwoRows,
                           duct::editor::scene_viewport::LayoutMode::Three,
                           duct::editor::scene_viewport::LayoutMode::Four};
    // Increase, change orientation, then shrink through the real Select/commit path.
    for (const std::size_t option : {1U, 2U, 3U, 4U, 0U}) {
        SCOPED_TRACE(option);
        const auto drawn = EditorImages();
        ASSERT_FALSE(drawn.empty());
        auto viewport = drawn.front();
        for (const auto& image : drawn) {
            viewport.min.x = std::min(viewport.min.x, image.min.x);
            viewport.min.y = std::min(viewport.min.y, image.min.y);
            viewport.max.x = std::max(viewport.max.x, image.max.x);
            viewport.max.y = std::max(viewport.max.y, image.max.y);
        }
        // Catalog geometry: the 40 px trigger sits 40 px from the viewport's right edge.
        ASSERT_TRUE(
            click({viewport.max.x - 30.0F, viewport.min.y + 17.0F}, ImGui::GetMainViewport()));
        const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        ASSERT_FALSE(popups.empty());
        const auto* popup = popups.back().Window;
        ASSERT_NE(popup, nullptr);
        // Select's approved five-row popup: use its observed height and row center.
        const float rowHeight = (popup->Size.y - 8.0F) / static_cast<float>(modes.size());
        ASSERT_TRUE(click({popup->Pos.x + popup->Size.x * 0.5F,
                           popup->Pos.y + 4.0F + (static_cast<float>(option) + 0.5F) * rowHeight},
                          popup->Viewport));
        // Intents commit after Draw: create new outputs, then display their registered textures.
        ASSERT_TRUE(render());
        ASSERT_TRUE(render());
        ASSERT_EQ(EditorImages().size(),
                  duct::editor::scene_viewport::VisibleCellCount(modes[option]));
        if (option == 4) {
            auto fourImages = EditorImages();
            std::sort(fourImages.begin(), fourImages.end(),
                      [](const auto& first, const auto& second) {
                          return first.min.y == second.min.y ? first.min.x < second.min.x
                                                             : first.min.y < second.min.y;
                      });
            EXPECT_FLOAT_EQ(fourImages[0].min.y, fourImages[1].min.y);
            for (const unsigned projection : {0U, 1U, 2U, 3U, 4U, 0U, 1U, 0U}) {
                SCOPED_TRACE(projection);
                // Click inside the text trigger using the catalog's 8 px top/left inset.
                ASSERT_TRUE(click({fourImages[1].min.x + 18.0F, fourImages[1].min.y + 17.0F},
                                  ImGui::GetMainViewport()));
                ASSERT_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
                const auto* projectionPopup =
                    ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
                ASSERT_NE(projectionPopup, nullptr);
                const float projectionRowHeight = (projectionPopup->Size.y - 8.0F) / 5.0F;
                ASSERT_TRUE(
                    click({projectionPopup->Pos.x + projectionPopup->Size.x * 0.5F,
                           projectionPopup->Pos.y + 4.0F +
                               (static_cast<float>(projection) + 0.5F) * projectionRowHeight},
                          projectionPopup->Viewport));
                ASSERT_TRUE(render());
                ASSERT_TRUE(render());
                ASSERT_EQ(EditorImages().size(), 4U);
            }
        }
        if (option == 1) {
            const auto originalImage = EditorImages().front();
            ASSERT_TRUE(eventContext.window->ToggleMaximize().IsOk());
            SDL_PumpEvents();
            ASSERT_TRUE(render(true));
            ASSERT_TRUE(render());
            ASSERT_EQ(EditorImages().size(), 2U);
            EXPECT_GT(EditorImages().front().Height(), originalImage.Height());
            ASSERT_TRUE(eventContext.window->ToggleMaximize().IsOk());
            SDL_PumpEvents();
            ASSERT_TRUE(render(true));
            ASSERT_TRUE(render());
            ASSERT_EQ(EditorImages().size(), 2U);
            EXPECT_FLOAT_EQ(EditorImages().front().Height(), originalImage.Height());
            ASSERT_NE(observation.gpuRuntime, nullptr);
            const auto resizedImages = EditorImages();
            const auto& left = resizedImages[0].min.x < resizedImages[1].min.x ? resizedImages[0]
                                                                               : resizedImages[1];
            const auto& right = resizedImages[0].min.x < resizedImages[1].min.x ? resizedImages[1]
                                                                                : resizedImages[0];
            const float divider = (left.max.x + right.min.x) * 0.5F;
            const float y = left.min.y + left.Height() * 0.6F;
            const auto pointer = [&](duct::platform::EventType type, float x) {
                if (!MoveNativePointer({x, y}))
                    return false;
                duct::platform::Event event;
                event.type = type;
                event.windowId = eventContext.primaryWindowId;
                if (type == duct::platform::EventType::MouseMove) {
                    event.data.mouseMove.position = {.desktop = {x, y}, .hasDesktop = true};
                } else {
                    event.data.mouseButton.button =
                        static_cast<std::uint8_t>(duct::platform::MouseButton::Left);
                    event.data.mouseButton.position = {.desktop = {x, y}, .hasDesktop = true};
                }
                EXPECT_TRUE(observation.renderPath->HandleEvent(eventContext, event).IsOk());
                return render();
            };
            ASSERT_TRUE(pointer(duct::platform::EventType::MouseMove, divider));
            ASSERT_TRUE(pointer(duct::platform::EventType::MouseButtonDown, divider));
            std::array<duct::gpu_runtime::LedgerSnapshot, 2> cycles;
            for (std::size_t cycle = 0; cycle < cycles.size(); ++cycle) {
                for (int step = 0; step < 16; ++step) {
                    const float x = divider + (step < 8 ? step : 15 - step) * 6.0F;
                    ASSERT_TRUE(pointer(duct::platform::EventType::MouseMove, x));
                    ASSERT_EQ(EditorImages().size(), 2U);
                    if (step == 7)
                        EXPECT_GT(EditorImages().front().Width(), left.Width());
                }
                cycles[cycle] = observation.gpuRuntime->CaptureLedgerSnapshot();
                std::printf("splitter cycle=%zu mirrors=%u retiring=%u descriptors-retired=%u\n",
                            cycle, cycles[cycle].committedRhiResourceMirrorCount,
                            cycles[cycle].runtimeAllocationRetiringCount,
                            cycles[cycle].descriptorRetiredCount);
            }
            EXPECT_LE(cycles[1].committedRhiResourceMirrorCount,
                      cycles[0].committedRhiResourceMirrorCount);
            EXPECT_LE(cycles[1].runtimeAllocationRetiringCount,
                      cycles[0].runtimeAllocationRetiringCount);
            EXPECT_LE(cycles[1].descriptorRetiredCount, cycles[0].descriptorRetiredCount);
            ASSERT_TRUE(pointer(duct::platform::EventType::MouseButtonUp, divider));
            ASSERT_TRUE(render());
            ASSERT_TRUE(render());
        }
    }
}

struct ForwardBudgetObservation {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard& validation;
    duct::rhi::Backend backend;
    duct::rhi::Device* device = nullptr;
    duct::gpu_runtime::Runtime* runtime = nullptr;
    bool exerciseCopyPrefix = false;
    bool forceSingleQueue = false;
    bool disableCopyQueueTimestamps = false;
    unsigned clusterLights = 0;
    bool clusterFog = false;
    bool fullHdClusters = false;
    duct::scene::EnvironmentComponent* clusterEnvironment = nullptr;
    std::optional<duct::rhi::QueuePoint> interruptedCopy;
    duct::rhi::GpuFrontier interruptedFrontier{};
    std::uint64_t interruptedCopyBytes = 0;
    std::filesystem::path textureDirectory;
    std::uint64_t sampledUsage = 0;
    std::function<duct::Result<void>(const duct::rhi::QueuePoint&,
                                     const duct::frame_graph::CompilePlan&)>
        observeCopy;
};

constexpr std::uint32_t kStreamMipCount = 6;
struct StreamingTextureSpec {
    const char* file;
    duct::resource::TextureFormat format;
    std::uint32_t side;
};

constexpr std::array kStreamingTextures{
    StreamingTextureSpec{"base.dtex", duct::resource::TextureFormat::BC7_SRGB, 2048},
    StreamingTextureSpec{"normal.dtex", duct::resource::TextureFormat::BC5_UNorm, 2048},
    StreamingTextureSpec{"emissive.dtex", duct::resource::TextureFormat::R8G8B8A8_SRGB, 1024},
};

auto StreamingTexture(StreamingTextureSpec spec) -> duct::resource::TextureResource {
    using namespace duct;
    const auto block = resource::TextureFormatBlockLayout(spec.format);
    std::vector<std::byte> bytes;
    for (std::uint32_t mip = 0; mip < kStreamMipCount; ++mip) {
        const auto extent = spec.side >> mip;
        const auto size = block.RowBytes(extent) * block.Rows(extent);
        const auto start = bytes.size();
        bytes.resize(start + size);
        for (std::size_t i = 0; i < size; ++i) {
            const auto blockOffset = i % block.bytesPerBlock;
            // BC7 mode 6 (low seven bits); BC5 and RGBA8 accept every payload bit pattern.
            bytes[start + i] = spec.format == resource::TextureFormat::BC7_SRGB && blockOffset == 0
                                   ? std::byte{0x40}
                                   : std::byte((i * 13U + (i >> 12U) + mip * 29U) & 0xffU);
        }
    }
    return {spec.side, spec.side, spec.format, std::move(bytes), kStreamMipCount};
}

auto RegisterStreamingMaterial(duct::app::EngineContext& ctx,
                               const std::filesystem::path& directory, duct::core::AssetId material)
    -> duct::Result<duct::resource::Handle<duct::resource::MaterialResource>> {
    using namespace duct;
    using namespace resource;
    DUCT_TRY(ctx.vfs->Mount({.virtualRoot = "/streaming", .physicalRoot = directory}));
    MaterialTextureSlots slots;
    const std::array bindings{&slots.baseColorMap, &slots.normalMap, &slots.emissiveMap};
    for (std::size_t i = 0; i < kStreamingTextures.size(); ++i) {
        const auto& spec = kStreamingTextures[i];
        DUCT_TRY_ASSIGN(const auto bytes, WriteTextureToBytes(StreamingTexture(spec)));
        DUCT_TRY(io::WriteBinaryFileAtomic(directory / spec.file, bytes));
        const auto texture = core::GenerateAssetIdV4();
        DUCT_TRY(ctx.assetRegistry->RegisterAsset(texture, std::string("/streaming/") + spec.file,
                                                  Traits<TextureResource>::GetTypeHash(),
                                                  {i + 1, 1}));
        DUCT_TRY_ASSIGN([[maybe_unused]] const auto lease,
                        AcquireMaterialTexture(*ctx.resourceRegistry, *ctx.assetRegistry, texture));
        bindings[i]->texture.assetId = texture;
        bindings[i]->sampling.transform.scale = {.01F, .01F};
    }
    constexpr auto path = "/streaming/surface.mat";
    DUCT_TRY(
        ctx.assetRegistry->RegisterAsset(material, path, Traits<MaterialResource>::GetTypeHash()));
    return ctx.resourceRegistry->RegisterLoaded(
        path, MaterialResource({.5F, .5F, .5F, 1}, 0, .75F, 1, {.3F, .3F, .3F}, slots));
}

[[nodiscard]] auto CreateSceneProductRenderPathFactory(ForwardBudgetObservation* budget = nullptr)
    -> duct::app::RenderPathFactory {
    return [budget](duct::app::RenderPathCreateContext context)
               -> duct::Result<duct::app::RenderPathRuntimeContract> {
        auto* world = context.engine.world;
        auto* sceneWorld = context.engine.sceneWorld;
        auto* assets = context.engine.assetRegistry;
        auto* resources = context.engine.resourceRegistry;
        if (world == nullptr || sceneWorld == nullptr || assets == nullptr ||
            resources == nullptr) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                duct::ErrorCode::NotInitialized,
                "Scene product GPU test requires CPU scene services and registries",
                duct::ErrorSubsystem::Application);
        }
        auto environmentPath = assets->GetPath(duct::scene_renderer::kDefaultEnvironmentAssetId);
        if (environmentPath.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(environmentPath).TakeError());
        }
        auto environment =
            resources->Load<duct::resource::EnvironmentResource>(environmentPath.Unwrap());
        if (environment.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(environment).TakeError());
        }

        auto environmentEntity = sceneWorld->CreateEntity();
        if (environmentEntity.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(environmentEntity).TakeError());
        }
        auto environmentComponent =
            world->AddComponent<duct::scene::EnvironmentComponent>(environmentEntity.Unwrap());
        if (environmentComponent.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(environmentComponent).TakeError());
        }
        environmentComponent.Unwrap().get().environment.assetId =
            duct::scene_renderer::kDefaultEnvironmentAssetId;
        environmentComponent.Unwrap().get().isActive = true;

        auto cameraEntity = sceneWorld->CreateEntity();
        if (cameraEntity.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(cameraEntity).TakeError());
        }
        auto cameraComponent =
            world->AddComponent<duct::camera::CameraComponent>(cameraEntity.Unwrap());
        if (cameraComponent.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(cameraComponent).TakeError());
        }
        cameraComponent.Unwrap().get().active = true;

        if (budget != nullptr) {
            budget->device = context.engine.rhiDevice;
            budget->runtime = context.engine.gpuRuntime;
            budget->validation.Arm(*budget->device, budget->backend);
            if (budget->backend == duct::rhi::Backend::D3D12) {
                EXPECT_TRUE(budget->device->GetValidationDiagnostics()->CaptureReport().HasFacility(
                    duct::rhi::ValidationFacility::D3D12GpuBasedValidation));
            }
            auto& environmentSettings = environmentComponent.Unwrap().get();
            const bool stream = !budget->textureDirectory.empty();
            const bool clustered = budget->clusterLights != 0;
            if (clustered)
                budget->clusterEnvironment = &environmentSettings;
            const bool compact =
                budget->exerciseCopyPrefix || stream || (clustered && !budget->fullHdClusters);
            if (compact) {
                environmentSettings.skyMode = duct::scene::SkyMode::Physical;
                environmentSettings.environment = {};
                DUCT_TRY(
                    sceneWorld->SetTransform(cameraEntity.Unwrap(), {.position = {0.F, 0.F, 5.F}}));
            }
            environmentSettings.aoEnabled = true;
            environmentSettings.bloomEnabled = true;
            environmentSettings.fogEnabled = !compact || budget->clusterFog;
            environmentSettings.fogVolumetric = !compact || budget->clusterFog;
            environmentSettings.fogDensity = .02F;
            DUCT_TRY_ASSIGN(auto sun, sceneWorld->CreateEntity());
            DUCT_TRY_ASSIGN(auto sunlight, world->AddComponent<duct::scene::DirectionalLight>(sun));
            sunlight.get().castsShadow = true;
            for (unsigned i = 0; i < budget->clusterLights; ++i) {
                // The renderer accumulates lights in persistent-ID order.
                DUCT_TRY_ASSIGN(auto source, sceneWorld->CreateEntityWithId({0x6b44a512, i + 1}));
                DUCT_TRY_ASSIGN(auto point, world->AddComponent<duct::scene::PointLight>(source));
                point.get().intensity = 2.0F;
                point.get().range = 7.0F;
                point.get().castsShadow = i == 0;
                DUCT_TRY(sceneWorld->SetTransform(
                    source, {.position = {static_cast<float>(i % 8) * .3F - 1.05F,
                                          static_cast<float>(i / 8) * .3F - .6F, 2.3F}}));
            }
            DUCT_TRY_ASSIGN(auto box, sceneWorld->CreateEntity());
            if (!compact)
                DUCT_TRY(sceneWorld->SetTransform(box, {.position = {0.F, 0.F, -5.F}}));
            DUCT_TRY_ASSIGN(auto mesh, resources->Load<duct::resource::MeshResource>(
                                           duct::scene_renderer::kEditorBoxMeshVfsPath));
            DUCT_TRY_ASSIGN(auto material, resources->Load<duct::resource::MaterialResource>(
                                               duct::scene_renderer::kEditorBoxMaterialVfsPath));
            DUCT_TRY_ASSIGN(auto boxMesh, world->AddComponent<duct::scene::MeshRenderer>(box));
            auto meshId = duct::scene_renderer::kEditorBoxMeshAssetId;
            auto materialId = duct::scene_renderer::kEditorBoxMaterialAssetId;
            if (stream) {
                using namespace duct;
                materialId = core::GenerateAssetIdV4();
                DUCT_TRY_ASSIGN(material,
                                RegisterStreamingMaterial(context.engine, budget->textureDirectory,
                                                          materialId));
                DUCT_TRY_ASSIGN(auto runtime,
                                gpu_runtime::Runtime::Create(
                                    {.device = budget->device,
                                     .debugName = "application_gpu_runtime",
                                     .budgetProvider = [budget] {
                                         return rhi::GpuMemoryBudgetSnapshot{
                                             .heaps = {{.domain = rhi::GpuMemoryDomain::DeviceLocal,
                                                        .usageBytes = budget->sampledUsage,
                                                        .budgetBytes = 16ULL << 30,
                                                        .budgetSupported = true}}};
                                     }}));
                *budget->runtime = std::move(runtime);
            } else if (budget->exerciseCopyPrefix) {
                using Mesh = duct::resource::MeshResource;
                DUCT_TRY_ASSIGN(const auto source, resources->Get<Mesh>(mesh));
                const auto vertices = source.get().GetVertices();
                const auto indices = source.get().GetIndices();
                const auto submeshes = source.get().GetSubMeshes();
                std::vector<duct::resource::StaticMeshVertex> payload(vertices.begin(),
                                                                      vertices.end());
                payload.resize(2048, payload.front());
                constexpr auto path = "/tests/copy-prefix-box.ductmesh";
                meshId = duct::core::GenerateAssetIdV4();
                DUCT_TRY(assets->RegisterAsset(meshId, path,
                                               duct::resource::Traits<Mesh>::GetTypeHash()));
                DUCT_TRY_ASSIGN(mesh,
                                resources->RegisterLoaded(
                                    path, Mesh(std::move(payload), {indices.begin(), indices.end()},
                                               {submeshes.begin(), submeshes.end()})));
                using namespace duct::resource;
                constexpr auto texturePath = "/tests/copy-prefix-emissive.dtex";
                const auto textureId = duct::core::GenerateAssetIdV4();
                DUCT_TRY(assets->RegisterAsset(textureId, texturePath,
                                               Traits<TextureResource>::GetTypeHash()));
                constexpr std::size_t kTextureBytes = (256U * 256U + 128U * 128U) * 4U;
                DUCT_TRY_ASSIGN(
                    [[maybe_unused]] const auto texture,
                    resources->RegisterLoaded(
                        texturePath,
                        TextureResource(256, 256, TextureFormat::R8G8B8A8_SRGB,
                                        std::vector<std::byte>(kTextureBytes, std::byte{0xD0}),
                                        2)));
                MaterialTextureSlots slots;
                slots.emissiveMap.texture.assetId = textureId;
                constexpr auto materialPath = "/tests/copy-prefix-surface.mat";
                materialId = duct::core::GenerateAssetIdV4();
                DUCT_TRY(assets->RegisterAsset(materialId, materialPath,
                                               Traits<MaterialResource>::GetTypeHash()));
                DUCT_TRY_ASSIGN(material, resources->RegisterLoaded(
                                              materialPath, MaterialResource({1, 1, 1, 1}, 0, 1, 0,
                                                                             {1, 1, 1}, slots)));
            }
            boxMesh.get().meshRef.assetId = meshId;
            boxMesh.get().meshRef.CacheHandle(mesh);
            boxMesh.get().materials.push_back({.assetId = materialId});
            boxMesh.get().materials.back().CacheHandle(material);

            DUCT_TRY_ASSIGN(auto setup, duct::app::BuildSceneRenderSetupDesc(context.engine));
            setup.capabilityRequest.required.push_back(
                duct::render::Capability::ViewportTextureOutput);
            auto& output = setup.outputSet.outputs.front();
            output.kind = duct::render::OutputKind::ViewportTexture;
            output.format = duct::rhi::Format::R16G16B16A16_SFloat;
            output.extent = clustered && !budget->fullHdClusters ? duct::render::Extent2D{640, 360}
                            : compact ? duct::render::Extent2D{320, 180}
                                      : duct::render::Extent2D{1920, 1080};
            output.extentPolicy = duct::render::ViewportExtentPolicy::Fixed;
            return duct::app::SceneRenderPathAdapter::Create(
                       context.engine, std::string(context.shaderDirectory), std::move(setup),
                       duct::render_runtime::EnvironmentPolicy::RequireActiveEnvironment,
                       {.antiAliasing = compact ? duct::config::AntiAliasingMode::Off
                                                : duct::config::AntiAliasingMode::TAA})
                .AndThen([budget](auto renderPath)
                             -> duct::Result<duct::app::RenderPathRuntimeContract> {
                    DUCT_TRY_ASSIGN(auto path,
                                    duct::app::RenderPathRuntimeContract::CreateManagedPhysicalized(
                                        std::move(renderPath)));
                    if (budget->observeCopy) {
                        path.beforePresentationAfterAuxiliary = budget->observeCopy;
                    } else if (budget->exerciseCopyPrefix && !budget->forceSingleQueue) {
                        path.beforePresentationAfterAuxiliary = [budget](const auto& point,
                                                                         const auto&) {
                            if (budget->interruptedCopy)
                                return duct::Result<void>::Ok();
                            budget->interruptedCopy = point;
                            budget->interruptedFrontier =
                                budget->device->GetLastSubmittedFrontier();
                            budget->interruptedCopyBytes =
                                budget->runtime->CaptureLedgerSnapshot().stagingRing.submittedBytes;
                            return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                                           "Stop before Graphics submission",
                                                           duct::ErrorSubsystem::Application);
                        };
                    }
                    return duct::Result<duct::app::RenderPathRuntimeContract>::Ok(std::move(path));
                });
        }

        return duct::app::SceneRenderPathAdapter::Create(context.engine,
                                                         std::string(context.shaderDirectory))
            .AndThen([&context](auto renderPath) {
                VerifyEarlyAbortContract(*renderPath, context.engine);
                return duct::app::RenderPathRuntimeContract::CreateManagedPhysicalized(
                    std::move(renderPath));
            });
    };
}

[[nodiscard]] auto CreateSceneProductApplication(ForwardBudgetObservation* budget = nullptr)
    -> duct::Result<duct::app::Application> {
    auto tempDirResult = duct::tests::TempDir::Create("scene_product_render_gpu");
    if (tempDirResult.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(tempDirResult).TakeError());
    }
    auto tempDir = std::move(tempDirResult).Unwrap();
    const auto backend = budget != nullptr ? budget->backend : duct::rhi::Backend::Vulkan;
    auto configPathResult = WriteEngineConfig(tempDir, false, backend, budget != nullptr);
    if (configPathResult.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(configPathResult).TakeError());
    }
    const std::filesystem::path configPath = std::move(configPathResult).Unwrap();
    const std::filesystem::path contentRoot = tempDir.Subpath("Content");
    std::error_code directoryError;
    std::filesystem::create_directories(contentRoot, directoryError);
    if (directoryError) {
        return duct::Result<duct::app::Application>::Err(
            duct::ErrorCode::PermissionDenied,
            "Failed to create scene product GPU test content directory",
            duct::ErrorSubsystem::Application);
    }

    const std::filesystem::path manifestPath = tempDir.Subpath("SceneProduct.ductproj");
    const duct::core::ProjectId projectId = duct::core::GenerateProjectIdV4();
    const duct::config::Project project{
        .id = projectId,
        .name = "SceneProductRenderGpu",
        .projectPath = manifestPath,
        .projectRoot = tempDir.Path(),
        .contentRoot = contentRoot,
        .defaultScene = "Scenes/start.ductscene",
        .engineConfigPath = configPath,
    };
    auto saved = duct::config::WriteProjectManifestAtomic(project, manifestPath);
    if (saved.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(saved).TakeError());
    }

    duct::app::ApplicationDesc desc;
    desc.projectPath = manifestPath;
    desc.expectedProjectId = projectId;
    desc.renderPathFactory = CreateSceneProductRenderPathFactory(budget);
    desc.renderPathRequiresEngineResources = true;
    desc.engineResourceRoot = std::filesystem::path(DUCT_ENGINE_RESOURCE_DIR);
    desc.initialFramePolicy = duct::app::ApplicationInitialFramePolicy::Immediate;
    desc.forceSingleQueue = budget && budget->forceSingleQueue;
    desc.disableCopyQueueTimestamps = budget && budget->disableCopyQueueTimestamps;
    return duct::app::Application::Create(desc);
}

TEST(ProjectManagerPathGpu, AbortRejectsInvalidBindingAndLeavesTheNextFrameUsable) {
    auto temporary = duct::tests::TempDir::Create("project_manager_lifecycle");
    ASSERT_TRUE(temporary.IsOk());
    auto tempDir = std::move(temporary).Unwrap();
    auto written = WriteEngineConfig(tempDir);
    ASSERT_TRUE(written.IsOk());
    auto encoded = duct::io::PathToUtf8(written.Unwrap());
    ASSERT_TRUE(encoded.IsOk());
    const auto config = std::move(encoded).Unwrap();
    duct::tests::ScopedEnvVar userConfig{"APPDATA"};
    userConfig.Set(tempDir.Path().string());
    duct::editor::SettingsSession settings;
    duct::editor::ProjectManagerLaunchRequestSink launchSink;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard diagnostics;
    duct::app::ApplicationDesc desc;
    desc.configPath = config.c_str();
    desc.renderPathRequiresEngineResources = true;
    desc.engineResourceRoot = std::filesystem::path(DUCT_ENGINE_RESOURCE_DIR);
    desc.renderPathFactory = [&](duct::app::RenderPathCreateContext context)
        -> duct::Result<duct::app::RenderPathRuntimeContract> {
        diagnostics.Arm(*context.engine.rhiDevice, duct::rhi::Backend::Vulkan);
        return duct::editor::project_manager::RenderPath::Create(
                   context.engine, std::string(context.shaderDirectory),
                   {.launchRequestSink = &launchSink, .settings = &settings})
            .AndThen([&context](auto path) {
                VerifyEarlyAbortContract(*path, context.engine);
                return duct::app::RenderPathRuntimeContract::CreateManagedImported(std::move(path));
            });
    };
    auto created = duct::app::Application::Create(desc);
    ASSERT_TRUE(created.IsOk()) << duct::FormatError(created.GetError());
    auto application = std::move(created).Unwrap();
    auto rendered =
        duct::app::product_render_runtime::RenderOneFrame(application, kFrameDeltaSeconds);
    EXPECT_TRUE(rendered.IsOk()) << duct::FormatError(rendered.GetError());
}

TEST(SceneProductPathGpu, BuiltInSceneAdapterRendersThroughProductDriverAndContinues) {
    auto createResult = CreateSceneProductApplication();
    ASSERT_TRUE(createResult.IsOk())
        << "Scene product frame test expected Application::Create to succeed: "
        << duct::FormatError(createResult.GetError());
    auto app = std::move(createResult).Unwrap();

    auto first = duct::app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(first.Unwrap()) ||
                std::holds_alternative<duct::app::FrameNotPresented>(first.Unwrap()));

    auto second = duct::app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
    ASSERT_TRUE(second.IsOk()) << duct::FormatError(second.GetError())
                               << "; a pure-scene frame must not poison the next frame";
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(second.Unwrap()) ||
                std::holds_alternative<duct::app::FrameNotPresented>(second.Unwrap()));
}

class ForwardLocalBudgetGpu : public ::testing::TestWithParam<duct::rhi::Backend> {};

TEST_P(ForwardLocalBudgetGpu, AsyncClusterWaitsAtTheFirstReaderAndRecoversSubmittedPrefix) {
    using namespace duct;
    using enum rhi::GpuQueueClass;
    namespace fg = frame_graph;
    constexpr auto lane = rhi::QueueIndex(Compute);
    for (const bool fog : {false, true}) {
        SCOPED_TRACE(fog ? "Froxel first reader" : "Color first reader");
        ViewportReadback native;
        for (const bool folded : {false, true}) {
            SCOPED_TRACE(folded ? "Graphics-only" : "Native Compute");
            tests::rendering::RequiredValidationDiagnosticsGuard diagnostics;
            bool inject = false;
            unsigned plans = 0;
            unsigned reclaimed = 0;
            unsigned calibrated = 0;
            std::array<rhi::BufferHandle, 3> interruptedBuffers{};
            std::optional<rhi::QueuePoint> interruptedPoint;
            ForwardBudgetObservation observation{
                .validation = diagnostics,
                .backend = GetParam(),
                .forceSingleQueue = folded,
                .clusterLights = 64,
                .clusterFog = fog,
                .observeCopy = [&](const auto& point, const fg::CompilePlan& plan) -> Result<void> {
                    const auto find = [&](std::string_view prefix) {
                        return std::ranges::find_if(plan.passes, [&](const auto& pass) {
                            return !pass.culled && pass.name.starts_with(prefix);
                        });
                    };
                    const auto cluster = find("local_light_clusters/");
                    if (cluster == plan.passes.end() || cluster->executionQueue != Compute)
                        return Result<void>::Ok();
                    ++plans;
                    const auto copy = find("local_light_copy/");
                    const auto shadow = find("shadow_depth_");
                    const auto depth = find("scene_depth_normal/");
                    const auto first = find(fog ? "volumetric_fog_inject" : "scene_color/");
                    if (copy == plan.passes.end() || shadow == plan.passes.end() ||
                        depth == plan.passes.end() || first == plan.passes.end()) {
                        ADD_FAILURE() << "Async fixture must retain shadow, depth and reader work";
                        return Result<void>::Ok();
                    }
                    const auto& queue = plan.queuePlan;
                    const auto batchOf = [&](const auto& pass) {
                        return queue.passBatches[pass->passIndex];
                    };
                    EXPECT_EQ(batchOf(copy), batchOf(cluster));
                    EXPECT_NE(batchOf(shadow), batchOf(first));
                    EXPECT_NE(batchOf(depth), batchOf(first));
                    EXPECT_FALSE(fg::HappensBefore(queue, batchOf(cluster), batchOf(shadow)));
                    EXPECT_FALSE(fg::HappensBefore(queue, batchOf(cluster), batchOf(depth)));
                    auto handoff = std::ranges::find_if(queue.syncPoints, [&](const auto& sync) {
                        const auto* resource = fg::FindResourceRecord(plan, sync.resource);
                        return resource && resource->name.starts_with("local_light_table/") &&
                               sync.srcQueue == fg::FrameQueueIntent::Compute;
                    });
                    if (handoff == queue.syncPoints.end()) {
                        ADD_FAILURE() << "Missing light table handoff";
                        return Result<void>::Ok();
                    }
                    EXPECT_EQ(handoff->beforePassIndex, first->passIndex);
                    const auto* table = fg::FindResourceRecord(plan, handoff->resource);
                    reclaimed += table->initialState == rhi::ResourceState::CopyDst;
                    if (!inject)
                        return Result<void>::Ok();
                    inject = false;
                    EXPECT_EQ(point.queue, Compute);
                    interruptedPoint = point;
                    interruptedBuffers[0] = table->buffer;
                    for (const auto& resource : plan.resources) {
                        if (resource.name.starts_with("local_light_staging/"))
                            interruptedBuffers[1] = resource.buffer;
                        if (resource.name == "local_light_cluster_uniforms")
                            interruptedBuffers[2] = resource.buffer;
                    }
                    return Result<void>::Err(ErrorCode::BackendFailure,
                                             "interrupted after native cluster compute",
                                             ErrorSubsystem::Application);
                }};
            auto created = CreateSceneProductApplication(&observation);
            ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
            auto app = std::move(created).Unwrap();
            const auto render = [&] {
                return app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
            };
            const auto submitted = [&](unsigned count) {
                for (unsigned frame = 0; frame < count; ++frame) {
                    auto result = render();
                    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
                    ASSERT_TRUE(std::holds_alternative<app::FramePresented>(result.Unwrap()));
                    const auto& timing = app.GetGpuFrameTiming();
                    const auto& compute = timing.queues[lane];
                    if (!compute.batchCount)
                        continue;
                    EXPECT_FALSE(folded);
                    EXPECT_EQ(compute.batchCount, 1U);
                    EXPECT_EQ(compute.passCount, 2U);
                    EXPECT_EQ(compute.signalCount, 1U);
                    EXPECT_GT(compute.measuredPassNs.value_or(0), 0.0);
                    EXPECT_TRUE(compute.calibrationDeviationNs);
                    EXPECT_TRUE(timing.overlapNs);
                    if (!calibrated++)
                        std::printf("Cluster %s fog=%d compute=%.1f ns overlap=%.1f ns "
                                    "deviation=%llu ns\n",
                                    rhi::BackendName(GetParam()), fog,
                                    compute.measuredPassNs.value_or(0),
                                    timing.overlapNs.value_or(-1),
                                    static_cast<unsigned long long>(
                                        compute.calibrationDeviationNs.value_or(0)));
                }
            };
            ASSERT_NO_FATAL_FAILURE(submitted(6));
            if (!folded) {
                ASSERT_GT(plans, 3U);
                ASSERT_GT(calibrated, 0U);
                if (GetParam() == rhi::Backend::Vulkan)
                    EXPECT_GT(reclaimed, 0U);
                inject = true;
                auto broken = render();
                ASSERT_TRUE(broken.IsOk()) << FormatError(broken.GetError());
                ASSERT_TRUE(std::holds_alternative<app::FrameNotPresented>(broken.Unwrap()));
                EXPECT_EQ(std::get<app::FrameNotPresented>(broken.Unwrap()).reason,
                          app::FrameNotPresentedReason::RecoverableRenderPathFailure);
                ASSERT_TRUE(interruptedPoint);
                auto& device = *observation.device;
                EXPECT_EQ(device.GetLastSubmittedFrontier().values[lane], interruptedPoint->value);
                for (const auto handle : interruptedBuffers) {
                    ASSERT_TRUE(handle.IsValid());
                    if (!device.IsFrontierRetired(rhi::FrontierAt(*interruptedPoint)))
                        EXPECT_TRUE(device.GetBufferInfo(handle).IsOk());
                }
            } else {
                EXPECT_EQ(plans, 0U);
                EXPECT_EQ(observation.device->GetLastSubmittedFrontier().values[lane], 0U);
            }
            if (fog) {
                // An interrupted frame invalidates Froxel history. Start the comparison
                // on both routes with the same valid author change, not different histories.
                ASSERT_NE(observation.clusterEnvironment, nullptr);
                observation.clusterEnvironment->fogDensity = .03F;
                ASSERT_NO_FATAL_FAILURE(submitted(1));
                observation.clusterEnvironment->fogDensity = .02F;
            }
            ASSERT_NO_FATAL_FAILURE(submitted(8));
            ViewportReadback pixels;
            ASSERT_NO_FATAL_FAILURE(
                ReadEditorViewport(*observation.device, pixels, rhi::Format::R8G8B8A8_UNorm));
            if (folded) {
                ASSERT_NO_FATAL_FAILURE(ExpectSameViewport(native, pixels));
                EXPECT_EQ(native.pixels, pixels.pixels);
            } else {
                native = std::move(pixels);

                auto& gpu = *observation.runtime;
                const auto row = gpu.AllocateIndexedRow();
                ASSERT_TRUE(row.IsOk());
                std::array<std::byte, rhi::IndexedTableReservation::kRecordStride> rowBytes{};
                ASSERT_TRUE(gpu.WriteIndexedRow(row.Unwrap(), rowBytes, {}).IsOk());
                const auto beforeDirty = plans;
                const auto copiesBefore = gpu.CaptureLedgerSnapshot().indexedMaterialRowCopies;
                ASSERT_NO_FATAL_FAILURE(submitted(2)); // Both frame slots consume the changed row.
                EXPECT_GT(gpu.CaptureLedgerSnapshot().indexedMaterialRowCopies, copiesBefore);
                EXPECT_EQ(plans, beforeDirty);
                ASSERT_NO_FATAL_FAILURE(submitted(1));
                EXPECT_GT(plans, beforeDirty);
                ASSERT_TRUE(gpu.FreeIndexedRow(row.Unwrap()).IsOk());
            }
        }
    }
}

TEST_P(ForwardLocalBudgetGpu, CopyPrefixSurvivesInterruptedGraphicsSubmission) {
    using namespace duct;
    ViewportReadback native;
    for (const bool folded : {false, true}) {
        SCOPED_TRACE(folded ? "Graphics-only" : "Native Copy");
        tests::rendering::RequiredValidationDiagnosticsGuard diagnostics;
        ForwardBudgetObservation observation{.validation = diagnostics,
                                             .backend = GetParam(),
                                             .exerciseCopyPrefix = true,
                                             .forceSingleQueue = folded};
        auto created = CreateSceneProductApplication(&observation);
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        auto app = std::move(created).Unwrap();
        const auto before = observation.runtime->CaptureUploadSubmissionDiagnostics();
        const auto initial = observation.device->IssueCompletedRetirementToken(
            rhi::GpuQueueClass::Graphics, "copy_prefix_initial_rollback_proof");
        ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
        const auto frontierBefore = observation.device->GetLastSubmittedFrontier();

        const auto render = [&] {
            return app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
        };
        auto first = render();
        ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
        const auto observed = observation.runtime->CaptureUploadSubmissionDiagnostics();
        const auto frontier = observation.device->GetLastSubmittedFrontier();
        RecordProperty("first_upload_bytes", observed.frameCopyBytes - before.frameCopyBytes);
        RecordProperty("first_copy_progress",
                       frontier.values[rhi::QueueIndex(rhi::GpuQueueClass::Copy)]);
        if (folded) {
            EXPECT_FALSE(observation.interruptedCopy);
            EXPECT_TRUE(std::holds_alternative<app::FramePresented>(first.Unwrap()));
        } else {
            ASSERT_TRUE(observation.interruptedCopy)
                << "First frame dispatched " << observed.frameCopyBytes - before.frameCopyBytes
                << " staging bytes, Copy progress "
                << frontier.values[rhi::QueueIndex(rhi::GpuQueueClass::Copy)] << ", outcome index "
                << first.Unwrap().index();
            EXPECT_EQ(observation.interruptedCopy->queue, rhi::GpuQueueClass::Copy);
            ASSERT_TRUE(std::holds_alternative<app::FrameNotPresented>(first.Unwrap()));
            EXPECT_EQ(std::get<app::FrameNotPresented>(first.Unwrap()).reason,
                      app::FrameNotPresentedReason::RecoverableRenderPathFailure);
            EXPECT_EQ(observation.interruptedFrontier
                          .values[rhi::QueueIndex(rhi::GpuQueueClass::Graphics)],
                      frontierBefore.values[rhi::QueueIndex(rhi::GpuQueueClass::Graphics)]);
            EXPECT_EQ(frontier.values[rhi::QueueIndex(rhi::GpuQueueClass::Copy)],
                      observation.interruptedCopy->value);
            constexpr auto copiedPayload =
                2048U * sizeof(resource::StaticMeshVertex) + (256U * 256U + 128U * 128U) * 4U;
            EXPECT_GE(observation.interruptedCopyBytes, copiedPayload);
            const auto retained = observation.runtime->CaptureLedgerSnapshot().stagingRing;
            if (retained.submittedBytes < observation.interruptedCopyBytes) {
                auto complete = observation.device->PollCompletedFrontier();
                ASSERT_TRUE(complete.IsOk()) << FormatError(complete.GetError());
                EXPECT_TRUE(rhi::Completed(complete.Unwrap(),
                                           rhi::FrontierAt(*observation.interruptedCopy)));
            }
            EXPECT_EQ(retained.reservedBytes, 0U);
        }
        const auto copied = observation.device->GetLastSubmittedFrontier()
                                .values[rhi::QueueIndex(rhi::GpuQueueClass::Copy)];
        for (int frame = 0; frame < (folded ? 3 : 4); ++frame) {
            auto next = render();
            ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
            EXPECT_TRUE(std::holds_alternative<app::FramePresented>(next.Unwrap()));
        }
        EXPECT_EQ(app.GetGpuFrameTiming().status, app::GpuTimingStatus::Ready);
        EXPECT_GT(app.GetGpuFrameTiming().frameGpuNs, 0.0);
        EXPECT_EQ(observation.device->GetLastSubmittedFrontier()
                      .values[rhi::QueueIndex(rhi::GpuQueueClass::Copy)],
                  copied);
        const auto after = observation.runtime->CaptureUploadSubmissionDiagnostics();
        EXPECT_EQ(after.blockingSubmissionCount, before.blockingSubmissionCount);
        EXPECT_EQ(after.blockingWaitNanoseconds, before.blockingWaitNanoseconds);
        ViewportReadback pixels;
        ASSERT_NO_FATAL_FAILURE(
            ReadEditorViewport(*observation.device, pixels, rhi::Format::R8G8B8A8_UNorm));
        if (folded) {
            ASSERT_NO_FATAL_FAILURE(ExpectSameViewport(native, pixels));
            EXPECT_EQ(native.pixels, pixels.pixels);
        } else {
            native = std::move(pixels);
        }
    }
}

constexpr std::array kStreamingFormats{duct::rhi::Format::BC7_SRGB, duct::rhi::Format::BC5_UNorm,
                                       duct::rhi::Format::R8G8B8A8_SRGB};

auto FindStreamingImages(duct::rhi::Device& device, std::string_view name)
    -> std::array<duct::rhi::TextureHandle, 3> {
    using namespace duct;
    std::array<rhi::TextureHandle, 3> images{};
    for (const auto& record : device.CaptureResourceLeakReport().committedResources) {
        if (record.handleKind != "Texture" || record.lateDestroy || record.debugName != name)
            continue;
        const rhi::TextureHandle handle{record.handleIndex, record.handleGeneration};
        const auto info = device.GetTextureInfo(handle);
        EXPECT_TRUE(info.IsOk()) << FormatError(info.GetError());
        if (info.IsErr())
            continue;
        const auto format = std::ranges::find(kStreamingFormats, info.Unwrap().format);
        if (format == kStreamingFormats.end())
            continue;
        auto& found = images[format - kStreamingFormats.begin()];
        EXPECT_FALSE(found.IsValid());
        found = handle;
    }
    return images;
}

void CheckStreamedBytes(duct::rhi::Device& device, duct::rhi::TextureHandle image,
                        StreamingTextureSpec spec) {
    using namespace duct;
    const auto expected = StreamingTexture(spec);
    auto query = device.GetTextureInfo(image);
    ASSERT_TRUE(query.IsOk()) << FormatError(query.GetError());
    ASSERT_EQ(query.Unwrap().width, spec.side);
    ASSERT_EQ(query.Unwrap().height, spec.side);
    ASSERT_EQ(query.Unwrap().mipLevels, kStreamMipCount);
    const auto block = rhi::FormatBlockLayout(query.Unwrap().format);
    const auto alignment = std::lcm(std::uint64_t{block.bytesPerBlock},
                                    device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const bool tight = device.GetBackend() == rhi::Backend::Vulkan;
    const auto pitchFor = [&](std::uint32_t side) {
        const auto row = block.RowBytes(side);
        return tight ? row : (row + alignment - 1) / alignment * alignment;
    };
    auto staging = device.CreateBuffer({.size = pitchFor(spec.side) * block.Rows(spec.side),
                                        .usage = rhi::BufferUsage::TransferDst,
                                        .memoryUsage = rhi::MemoryUsage::GpuToCpu});
    ASSERT_TRUE(staging.IsOk()) << FormatError(staging.GetError());
    struct Readback {
        rhi::Device& device;
        rhi::BufferHandle handle;
        ~Readback() { device.DestroyBuffer(handle); }
    } buffer{device, staging.Unwrap()};
    for (std::uint32_t mip = 0; mip < kStreamMipCount; ++mip) {
        SCOPED_TRACE(mip);
        const auto side = spec.side >> mip;
        const auto pitch = pitchFor(side);
        const auto row = block.RowBytes(side);
        const auto rows = block.Rows(side);
        auto transfer = device.CopyTextureToBuffer(
            image, buffer.handle,
            {.bufferRowLength =
                 tight ? 0U
                       : static_cast<std::uint32_t>(pitch / block.bytesPerBlock * block.blockWidth),
             .subresource = {.mipLevel = mip},
             .width = side,
             .height = side});
        ASSERT_TRUE(transfer.IsOk()) << FormatError(transfer.GetError());
        std::vector<std::byte> pixels(pitch * rows);
        auto read = device.ReadBuffer(buffer.handle, 0, pixels);
        ASSERT_TRUE(read.IsOk()) << FormatError(read.GetError());
        auto bytes = expected.GetMipData(mip);
        ASSERT_EQ(bytes.size(), row * rows);
        for (std::uint64_t y = 0; y < rows; ++y)
            ASSERT_EQ(std::memcmp(pixels.data() + y * pitch, bytes.data() + y * row, row), 0)
                << "row " << y;
    }
}

struct StreamQueueTrace {
    std::array<unsigned, 3> uploadFrames{};
    std::array<unsigned, 3> handoffs{};
    std::array<unsigned, 3> handoffsWithOldDraw{};
    unsigned copySubmissions = 0;

    auto Observe(const duct::rhi::QueuePoint& point, const duct::frame_graph::CompilePlan& plan)
        -> duct::Result<void> {
        using namespace duct;
        using namespace frame_graph;
        ++copySubmissions;
        EXPECT_EQ(point.queue, rhi::GpuQueueClass::Copy);
        const auto pass = [&](std::string_view name) {
            return std::ranges::find(plan.passes, name, &PassRecord::name);
        };
        const auto producer = pass("transfer_scene_uploads");
        if (producer == plan.passes.end())
            return Result<void>::Ok();
        const auto overlap = pass("upload_scene_resources");
        const auto color = std::ranges::find_if(plan.passes, [](const auto& p) {
            return p.name.starts_with("scene_color/") && !p.culled;
        });
        for (const auto& use : producer->uses) {
            const auto* image = FindResourceRecord(plan, use.resource);
            if (!image || !image->texture.IsValid() || image->width <= 128)
                continue;
            const auto format = std::ranges::find(kStreamingFormats, image->format);
            if (format == kStreamingFormats.end())
                continue;
            const auto i = format - kStreamingFormats.begin();
            ++uploadFrames[i];
            for (const auto& sync : plan.queuePlan.syncPoints) {
                if (sync.resource != use.resource)
                    continue;
                EXPECT_NE(sync.dstQueue, FrameQueueIntent::Copy)
                    << "A private streamed image must not bounce back to Copy";
                if (sync.srcQueue != FrameQueueIntent::Copy ||
                    sync.dstQueue != FrameQueueIntent::Graphics)
                    continue;
                ++handoffs[i];
                EXPECT_EQ(sync.before, rhi::ResourceState::CopyDst);
                EXPECT_EQ(sync.after, rhi::ResourceState::CopyDst);
                if (overlap == plan.passes.end() || color == plan.passes.end() ||
                    sync.beforePassIndex != overlap->passIndex)
                    continue;
                const bool oldImageDrawn = std::ranges::any_of(overlap->uses, [&](const auto& src) {
                    const auto* old = FindResourceRecord(plan, src.resource);
                    return old && old->format == image->format && old->width < image->width &&
                           src.state == rhi::ResourceState::CopySrc &&
                           std::ranges::any_of(
                               color->uses,
                               [&](const auto& sampled) {
                                   return sampled.resource == src.resource &&
                                          sampled.state == rhi::ResourceState::ShaderRead;
                               });
                });
                handoffsWithOldDraw[i] += oldImageDrawn;
            }
        }
        return Result<void>::Ok();
    }
};

TEST_P(ForwardLocalBudgetGpu, StreamsFileMipsAcrossCopyAndMatchesFoldedGraphics) {
    using namespace duct;
    constexpr auto copyLane = rhi::QueueIndex(rhi::GpuQueueClass::Copy);
    constexpr auto graphicsLane = rhi::QueueIndex(rhi::GpuQueueClass::Graphics);
    constexpr auto ready = [](const auto& images) {
        return std::ranges::all_of(images, [](auto handle) { return handle.IsValid(); });
    };
    ViewportReadback converged;
    for (const bool folded : {false, true}) {
        SCOPED_TRACE(folded ? "folded" : "native");
        auto scratch = tests::TempDir::Create("gpu_mip_streaming");
        ASSERT_TRUE(scratch.IsOk()) << FormatError(scratch.GetError());
        tests::rendering::RequiredValidationDiagnosticsGuard diagnostics;
        StreamQueueTrace trace;
        ForwardBudgetObservation observation{
            .validation = diagnostics,
            .backend = GetParam(),
            .forceSingleQueue = folded,
            .textureDirectory = scratch.Unwrap().Path(),
            .observeCopy = [&](const auto& p, const auto& plan) { return trace.Observe(p, plan); }};
        auto created = CreateSceneProductApplication(&observation);
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        auto app = std::move(created).Unwrap();
        auto& gpu = *observation.runtime;
        auto& device = *observation.device;
        const auto copyOrigin = device.GetLastSubmittedFrontier().values[copyLane];
        std::uint64_t peakFrameBytes = 0;
        bool copyTimingObserved = false;
        const auto step = [&]() {
            const auto before = gpu.CaptureUploadSubmissionDiagnostics();
            auto outcome = app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
            EXPECT_TRUE(outcome.IsOk()) << FormatError(outcome.GetError());
            if (outcome.IsErr())
                return false;
            EXPECT_TRUE(std::holds_alternative<app::FramePresented>(outcome.Unwrap()))
                << "Outcome alternative " << outcome.Unwrap().index();
            const auto after = gpu.CaptureUploadSubmissionDiagnostics();
            const auto bytes = after.frameCopyBytes - before.frameCopyBytes;
            peakFrameBytes = std::max(peakFrameBytes, bytes);
            EXPECT_LE(bytes, 8U << 20);
            EXPECT_EQ(after.blockingSubmissionCount, before.blockingSubmissionCount);
            EXPECT_EQ(after.blockingWaitNanoseconds, before.blockingWaitNanoseconds);
            const auto& gpuFrame = app.GetGpuFrameTiming();
            const auto& copy = gpuFrame.queues[copyLane];
            if (copy.batchCount && !copyTimingObserved) {
                copyTimingObserved = true;
                const auto& graphics = gpuFrame.queues[graphicsLane];
                EXPECT_FALSE(folded);
                EXPECT_EQ(gpuFrame.status, app::GpuTimingStatus::Ready);
                EXPECT_GT(gpuFrame.frameGpuNs, 0.0);
                EXPECT_GE(gpuFrame.unattributedGpuNs, 0.0);
                EXPECT_EQ(copy.batchCount, copy.signalCount);
                EXPECT_GT(copy.passCount, 0U);
                EXPECT_TRUE(copy.timestamps.supported);
                EXPECT_GT(copy.measuredPassNs.value_or(-1.0), 0.0);
                EXPECT_TRUE(copy.calibrationDeviationNs);
                EXPECT_TRUE(graphics.calibrationDeviationNs);
                EXPECT_TRUE(gpuFrame.multiQueueSpanNs && gpuFrame.overlapNs);
                for (const auto lane : {rhi::GpuQueueClass::Graphics, rhi::GpuQueueClass::Copy}) {
                    const auto& summary = gpuFrame.queues[rhi::QueueIndex(lane)];
                    std::printf(
                        "Forward timing %s: frequency=%.3f Hz validBits=%u deviation=%llu "
                        "ns passes=%.1f ns batches=%u waits=%u signals=%u\n",
                        app::GpuTimingQueueName(lane).data(), 1.0e9 / summary.timestamps.periodNs,
                        summary.timestamps.validBits,
                        static_cast<unsigned long long>(summary.calibrationDeviationNs.value_or(0)),
                        summary.measuredPassNs.value_or(-1.0), summary.batchCount,
                        summary.timelineWaitCount, summary.signalCount);
                }
            }
            return std::holds_alternative<app::FramePresented>(outcome.Unwrap());
        };
        const auto settle = [&] {
            unsigned idle = 0;
            for (unsigned frame = 0; frame < 240; ++frame) {
                const auto before = gpu.CaptureUploadSubmissionDiagnostics();
                if (!step())
                    return false;
                const auto images = FindStreamingImages(device, "material_mip_candidate");
                const auto after = gpu.CaptureUploadSubmissionDiagnostics();
                const bool allFull =
                    ready(images) && std::ranges::all_of(images, [&](auto image) {
                        auto size = device.GetTextureInfo(image);
                        return size.IsOk() && size.Unwrap().mipLevels == kStreamMipCount;
                    });
                idle = allFull && after.frameCopyBytes == before.frameCopyBytes ? idle + 1 : 0;
                if (idle == 10)
                    return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            return false;
        };
        ASSERT_TRUE(settle()) << "All three images must publish the complete mip chain";
        const auto high = FindStreamingImages(device, "material_mip_candidate");
        const auto tail = FindStreamingImages(device, "render_residency_material_texture");
        ASSERT_TRUE(ready(high));
        ASSERT_TRUE(ready(tail));
        for (std::size_t i = 0; i < high.size(); ++i) {
            SCOPED_TRACE(kStreamingTextures[i].file);
            ASSERT_NO_FATAL_FAILURE(CheckStreamedBytes(device, high[i], kStreamingTextures[i]));
            if (!folded) {
                EXPECT_GE(trace.uploadFrames[i], 2U);
                EXPECT_EQ(trace.handoffs[i], 1U);
                EXPECT_EQ(trace.handoffsWithOldDraw[i], 1U);
            }
        }
        const auto steady = device.GetLastSubmittedFrontier();
        const auto steadyUpload = gpu.CaptureUploadSubmissionDiagnostics();
        for (unsigned frame = 0; frame < 4; ++frame)
            ASSERT_TRUE(step());
        const auto afterSteady = device.GetLastSubmittedFrontier();
        EXPECT_EQ(afterSteady.values[copyLane], steady.values[copyLane]);
        EXPECT_EQ(afterSteady.values[graphicsLane] - steady.values[graphicsLane], 4U);
        EXPECT_EQ(gpu.CaptureUploadSubmissionDiagnostics().frameUploadSubmissionCount,
                  steadyUpload.frameUploadSubmissionCount);
        EXPECT_EQ(copyTimingObserved, !folded);
        const auto& steadyGpu = app.GetGpuFrameTiming();
        EXPECT_EQ(steadyGpu.status, app::GpuTimingStatus::Ready);
        EXPECT_GT(steadyGpu.frameGpuNs, 0.0);
        EXPECT_EQ(steadyGpu.queues[copyLane].batchCount, 0U);
        EXPECT_TRUE(steadyGpu.auxiliaryBatches.empty());
        EXPECT_FALSE(steadyGpu.multiQueueSpanNs);
        const auto copyCount = afterSteady.values[copyLane] - copyOrigin;
        EXPECT_EQ(copyCount, trace.copySubmissions);
        if (folded)
            EXPECT_EQ(copyCount, 0U);
        else
            EXPECT_GT(copyCount, 0U);
        ViewportReadback pixels;
        ASSERT_NO_FATAL_FAILURE(ReadEditorViewport(device, pixels, rhi::Format::R8G8B8A8_UNorm));
        ASSERT_EQ(pixels.info.width, 320U);
        ASSERT_EQ(pixels.info.height, 180U);
        if (folded) {
            ASSERT_NO_FATAL_FAILURE(ExpectSameViewport(converged, pixels));
            EXPECT_EQ(converged.pixels, pixels.pixels);
        } else {
            converged = std::move(pixels);
            // Inject usage through the real runtime budget provider, not through residency.
            auto sample = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            const auto firstUploadFrames = trace.uploadFrames;
            const auto firstHandoffs = trace.handoffsWithOldDraw;
            observation.sampledUsage = 15ULL << 30;
            gpu.RefreshMemoryBudgetIfDue(sample);
            ASSERT_EQ(gpu.GetLocalVramBudget().pressure, rhi::GpuMemoryPressureLevel::Critical);
            const auto pressureUpload = gpu.CaptureUploadSubmissionDiagnostics();
            const auto pressureCopy = device.GetLastSubmittedFrontier().values[copyLane];
            const auto pressureRecords = device.CaptureResourceLeakReport().committedResources;
            ASSERT_TRUE(step());
            EXPECT_EQ(FindStreamingImages(device, "render_residency_material_texture"), tail);
            EXPECT_EQ(FindStreamingImages(device, "material_mip_candidate"),
                      (std::array<rhi::TextureHandle, 3>{}));
            EXPECT_EQ(gpu.CaptureUploadSubmissionDiagnostics().frameCopyBytes,
                      pressureUpload.frameCopyBytes);
            EXPECT_EQ(device.GetLastSubmittedFrontier().values[copyLane], pressureCopy);
            for (const auto& record : device.CaptureResourceLeakReport().committedResources) {
                if (record.handleKind != "Texture")
                    continue;
                EXPECT_TRUE(std::ranges::any_of(pressureRecords, [&](const auto& earlier) {
                    return earlier.handleKind == record.handleKind &&
                           earlier.handleIndex == record.handleIndex &&
                           earlier.handleGeneration == record.handleGeneration;
                })) << record.debugName;
            }
            ViewportReadback downgraded;
            ASSERT_NO_FATAL_FAILURE(
                ReadEditorViewport(device, downgraded, rhi::Format::R8G8B8A8_UNorm));
            EXPECT_NE(converged.pixels, downgraded.pixels);
            device.WaitIdle();
            gpu.CollectRetired();
            for (const auto image : high)
                EXPECT_TRUE(device.GetTextureInfo(image).IsErr());
            observation.sampledUsage = 0;
            sample += std::chrono::seconds(2);
            gpu.RefreshMemoryBudgetIfDue(sample);
            ASSERT_TRUE(step());
            EXPECT_EQ(FindStreamingImages(device, "material_mip_candidate"),
                      (std::array<rhi::TextureHandle, 3>{}));
            const auto restored = device.GetLastSubmittedFrontier().values[copyLane];
            gpu.RefreshMemoryBudgetIfDue(sample + std::chrono::seconds(2));
            ASSERT_TRUE(settle()) << "Pressure recovery must stream the full images again";
            const auto recoveryCopy = device.GetLastSubmittedFrontier().values[copyLane] - restored;
            EXPECT_GT(recoveryCopy, 0U);
            const auto recoveredImages = FindStreamingImages(device, "material_mip_candidate");
            ASSERT_TRUE(ready(recoveredImages));
            for (std::size_t i = 0; i < high.size(); ++i) {
                EXPECT_EQ(trace.handoffs[i], 2U);
                EXPECT_EQ(trace.handoffsWithOldDraw[i], 2U);
                ASSERT_NO_FATAL_FAILURE(
                    CheckStreamedBytes(device, recoveredImages[i], kStreamingTextures[i]));
                std::printf("Streaming %s: first Copy frames=%u, first overlap/old draw=%u, "
                            "recovery Copy frames=%u\n",
                            kStreamingTextures[i].file, firstUploadFrames[i], firstHandoffs[i],
                            trace.uploadFrames[i] - firstUploadFrames[i]);
            }
            ViewportReadback recovered;
            ASSERT_NO_FATAL_FAILURE(
                ReadEditorViewport(device, recovered, rhi::Format::R8G8B8A8_UNorm));
            EXPECT_EQ(converged.pixels, recovered.pixels);
            std::printf("Pressure recovery: Copy=%llu, original Tail handles retained, "
                        "three active images retired\n",
                        static_cast<unsigned long long>(recoveryCopy));
        }
        std::printf("Streaming A/B: %s %s, first convergence Copy=%llu peak staging/frame=%llu B\n",
                    rhi::BackendName(GetParam()), folded ? "folded" : "native",
                    static_cast<unsigned long long>(copyCount),
                    static_cast<unsigned long long>(peakFrameBytes));
    }
}

TEST_P(ForwardLocalBudgetGpu, NativeCopyUploadStillWorksWithoutTimestampQueries) {
    using namespace duct;
    constexpr auto copy = rhi::GpuQueueClass::Copy;
    tests::rendering::RequiredValidationDiagnosticsGuard diagnostics;
    ForwardBudgetObservation observation{
        .validation = diagnostics,
        .backend = GetParam(),
        .exerciseCopyPrefix = true,
        .disableCopyQueueTimestamps = true,
        .observeCopy = [](const auto&, const auto&) { return Result<void>::Ok(); },
    };
    auto created = CreateSceneProductApplication(&observation);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto app = std::move(created).Unwrap();
    EXPECT_EQ(observation.device->GetQueueTopology().Resolve(copy), copy);
    EXPECT_FALSE(observation.device->GetTimestampCapabilities(copy).supported);
    const auto clock = observation.device->ReadTimestampClock(copy);
    ASSERT_TRUE(clock.IsErr());
    EXPECT_EQ(clock.GetError().Code(), ErrorCode::InvalidData);
    const auto start = observation.runtime->CaptureUploadSubmissionDiagnostics();
    bool observed = false;
    for (int frame = 0; frame < 6; ++frame) {
        auto step = app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
        ASSERT_TRUE(step.IsOk()) << FormatError(step.GetError());
        ASSERT_TRUE(std::holds_alternative<app::FramePresented>(step.Unwrap()));
        const auto& timing = app.GetGpuFrameTiming();
        const auto& queue = timing.queues[rhi::QueueIndex(copy)];
        if (!queue.batchCount)
            continue;
        observed = true;
        EXPECT_FALSE(queue.measuredPassNs);
        EXPECT_EQ(queue.fallbackReason, "queue timestamp queries unavailable");
        EXPECT_FALSE(timing.multiQueueSpanNs);
        EXPECT_FALSE(timing.overlapNs);
        EXPECT_GT(timing.frameGpuNs, 0.0);
    }
    EXPECT_TRUE(observed);
    const auto end = observation.runtime->CaptureUploadSubmissionDiagnostics();
    EXPECT_GT(end.frameCopyBytes, start.frameCopyBytes);
    EXPECT_EQ(end.blockingSubmissionCount, start.blockingSubmissionCount);
}

TEST_P(ForwardLocalBudgetGpu, AdmitsBothFullHdTransientSlots) {
    using namespace duct;
    constexpr std::uint64_t kMiB = 1024U * 1024U;
    tests::rendering::RequiredValidationDiagnosticsGuard diagnostics;
    ForwardBudgetObservation observation{.validation = diagnostics, .backend = GetParam()};
    auto created = CreateSceneProductApplication(&observation);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto app = std::move(created).Unwrap();

    const auto budget = observation.runtime->GetLocalVramBudget();
    ASSERT_TRUE(budget.available);
    std::printf("[Forward budget] backend=%s budgetBytes=%llu growthHeadroomBytes=%llu\n",
                rhi::BackendName(GetParam()), static_cast<unsigned long long>(budget.budgetBytes),
                static_cast<unsigned long long>(budget.growthHeadroomBytes));
    for (const auto& heap : observation.device->CaptureMemoryBudget().heaps) {
        std::printf("[Forward budget] %s usageBytes=%llu budgetBytes=%llu\n",
                    heap.debugName.c_str(), static_cast<unsigned long long>(heap.usageBytes),
                    static_cast<unsigned long long>(heap.budgetBytes));
    }
    ASSERT_GT(budget.growthHeadroomBytes, 1024U * kMiB);

    const auto backingBytes = [&] {
        std::uint64_t bytes = 0;
        for (const auto& allocation :
             observation.device->CaptureResourceLeakReport().backingResources) {
            if (!allocation.lateDestroy) {
                bytes += allocation.bytes;
            }
        }
        return bytes;
    };
    const auto before = backingBytes();
    const auto uploadBefore = observation.runtime->CaptureUploadSubmissionDiagnostics();
    std::array<std::uint64_t, 2> allocated{};
    for (unsigned frame = 0; frame < 6; ++frame) {
        auto rendered = app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
        ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        if (const auto* notPresented = std::get_if<app::FrameNotPresented>(&rendered.Unwrap())) {
            FAIL() << "Frame " << frame
                   << " did not present, reason=" << static_cast<int>(notPresented->reason);
        }
        ASSERT_TRUE(std::holds_alternative<app::FramePresented>(rendered.Unwrap()));
        if (frame < allocated.size()) {
            allocated[frame] = backingBytes();
        }
        if (frame == 0) {
            const auto first = observation.runtime->CaptureUploadSubmissionDiagnostics();
            EXPECT_EQ(first.blockingSubmissionCount, uploadBefore.blockingSubmissionCount);
            EXPECT_EQ(first.blockingWaitNanoseconds, uploadBefore.blockingWaitNanoseconds);
            EXPECT_EQ(first.frameUploadSubmissionCount,
                      uploadBefore.frameUploadSubmissionCount + 1);
            EXPECT_GT(first.frameCopyOperationCount, uploadBefore.frameCopyOperationCount);
            EXPECT_GT(first.frameCopyBytes, uploadBefore.frameCopyBytes);
        }
    }
    ASSERT_GT(allocated[0], before);
    ASSERT_GT(allocated[1], allocated[0]);
    std::printf("[Forward budget] 1920x1080 frames=6 slot0=%llu slot1=%llu totalBytes=%llu\n",
                static_cast<unsigned long long>(allocated[0] - before),
                static_cast<unsigned long long>(allocated[1] - allocated[0]),
                static_cast<unsigned long long>(allocated[1] - before));
    EXPECT_GT(allocated[1] - before, 250U * kMiB);
}

void ObservePackedFullHd(duct::rhi::Backend backend, unsigned lightCount) {
    using namespace duct;
    tests::rendering::RequiredValidationDiagnosticsGuard diagnostics;
    ForwardBudgetObservation observation{.validation = diagnostics,
                                         .backend = backend,
                                         .clusterLights = lightCount,
                                         .clusterFog = true,
                                         .fullHdClusters = true};
    auto created = CreateSceneProductApplication(&observation);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto app = std::move(created).Unwrap();
    std::set<std::uint32_t> seenBlocks;
    std::map<std::uintptr_t, std::uint64_t> allHeaps;
    bool ranCompute = false;
    for (unsigned frame = 0; frame != 6; ++frame) {
        auto result = app::product_render_runtime::RenderOneFrame(app, kFrameDeltaSeconds);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        ASSERT_TRUE(std::holds_alternative<app::FramePresented>(result.Unwrap()));
        const auto& gpu =
            app.GetGpuFrameTiming().queues[rhi::QueueIndex(rhi::GpuQueueClass::Compute)];
        ranCompute = ranCompute || gpu.batchCount != 0;
        if (frame < 2) {
            std::map<std::uintptr_t, std::uint64_t> heaps;
            unsigned blocks = 0;
            std::uint64_t bytes = 0;
            for (const auto& record :
                 observation.device->CaptureResourceLeakReport().backingResources) {
                if (record.lateDestroy || record.debugName != "forward_transient" ||
                    !seenBlocks.insert(record.handleIndex).second)
                    continue;
                EXPECT_NE(record.nativeBackingIdentity, 0U);
                EXPECT_GT(record.nativeBackingCapacityBytes, 0U);
                heaps.try_emplace(record.nativeBackingIdentity, record.nativeBackingCapacityBytes);
                allHeaps.try_emplace(record.nativeBackingIdentity,
                                     record.nativeBackingCapacityBytes);
                ++blocks;
                bytes += record.bytes;
            }
            EXPECT_GT(blocks, 0U);
            std::printf("Full HD placed slot %u: backing=%u native=%zu bytes=%llu\n", frame, blocks,
                        heaps.size(), static_cast<unsigned long long>(bytes));
        }
    }
    std::uint64_t nativeBytes = 0;
    for (const auto& item : allHeaps)
        nativeBytes += item.second;
    const auto budget = observation.device->CaptureMemoryBudget();
    for (const auto& heap : budget.heaps)
        if (heap.domain == rhi::GpuMemoryDomain::DeviceLocal && heap.budgetSupported)
            std::printf("Full HD OS local budget: usage=%llu budget=%llu\n",
                        static_cast<unsigned long long>(heap.usageBytes),
                        static_cast<unsigned long long>(heap.budgetBytes));
    std::printf("Full HD native heaps (both slots, deduplicated): count=%zu capacity=%llu\n",
                allHeaps.size(), static_cast<unsigned long long>(nativeBytes));
    std::printf("Full HD native Compute submitted: %d\n", ranCompute);
    ViewportReadback pixels;
    ASSERT_NO_FATAL_FAILURE(
        ReadEditorViewport(*observation.device, pixels, rhi::Format::R8G8B8A8_UNorm));
    EXPECT_EQ(pixels.info.width, 1920U);
    EXPECT_EQ(pixels.info.height, 1080U);
    const auto evidence = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
    if (const auto& output = evidence.Unwrap(); output) {
        std::ofstream file(*output / "viewport.rgba8", std::ios::binary);
        file.write(reinterpret_cast<const char*>(pixels.pixels.data()),
                   static_cast<std::streamsize>(pixels.pixels.size()));
        ASSERT_TRUE(file.good());
    }
}

TEST_P(ForwardLocalBudgetGpu, PackedFullHdTransientSlotsPreserveColor) {
    ASSERT_NO_FATAL_FAILURE(ObservePackedFullHd(GetParam(), 64));
}

TEST_P(ForwardLocalBudgetGpu, PackedFullHdWithoutLocalLightsPreservesColor) {
    ASSERT_NO_FATAL_FAILURE(ObservePackedFullHd(GetParam(), 0));
}

constexpr duct::rhi::Backend kForwardBudgetBackends[] = {
    duct::rhi::Backend::Vulkan,
#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
    duct::rhi::Backend::D3D12,
#endif
};

INSTANTIATE_TEST_SUITE_P(Backends, ForwardLocalBudgetGpu,
                         ::testing::ValuesIn(kForwardBudgetBackends),
                         [](const auto& info) -> std::string {
                             return info.param == duct::rhi::Backend::Vulkan ? "Vulkan" : "D3D12";
                         });

} // namespace
