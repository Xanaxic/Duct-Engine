#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/manager/project_manager_render_path.h"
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
#include "engine/core/identity/project_id.h"
#include "engine/ecs/world.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/scoped_env_var.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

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

struct EditorRenderPathStartupFailureObservation final {
    bool factoryCalled = false;
    duct::rhi::ValidationDiagnosticsHandle validationDiagnostics;
};

struct EditorRenderPathStartupFailureScenario final {
    bool mountEngineResources = true;
    bool writeCorruptDefaultScene = false;
};

[[nodiscard]] auto CreateEditorRenderPathFactory(
    duct::editor::SettingsSession& settings, EditorRenderPathStartupFailureObservation& observation,
    duct::tests::rendering::RequiredValidationDiagnosticsGuard& validationDiagnostics)
    -> duct::app::RenderPathFactory {
    return [&settings, &observation,
            &validationDiagnostics](duct::app::RenderPathCreateContext context)
               -> duct::Result<duct::app::RenderPathRuntimeContract> {
        if (context.engine.window == nullptr || context.engine.rhiDevice == nullptr) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                duct::ErrorCode::NotInitialized,
                "Editor render path startup-failure GPU test requires the Application Window and "
                "RHI device",
                duct::ErrorSubsystem::Application);
        }
        observation.factoryCalled = true;
        observation.validationDiagnostics = context.engine.rhiDevice->GetValidationDiagnostics();
        validationDiagnostics.Arm(observation.validationDiagnostics, duct::rhi::Backend::Vulkan);
        return duct::editor::EditorRenderPath::Create(std::move(context), {.settings = &settings})
            .AndThen([&context](auto renderPath) {
                VerifyEarlyAbortContract(*renderPath, context.engine);
                return duct::app::RenderPathRuntimeContract::CreateManagedPhysicalized(
                    std::move(renderPath));
            });
    };
}

[[nodiscard]] auto WriteEngineConfig(duct::tests::TempDir& tempDir)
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
              "backend = \"vulkan\"\n"
              "validation = \"required\"\n"
              "vsync = \"off\"\n"
              "mode = \"scene\"\n";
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
    auto tempDir = std::move(tempDirResult).Unwrap();
    auto configPathResult = WriteEngineConfig(tempDir);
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
        CreateEditorRenderPathFactory(settings, observation, validationDiagnostics);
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

    auto first = duct::app::product_render_runtime::RenderOneFrame(app);
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(first.Unwrap()) ||
                std::holds_alternative<duct::app::FrameNotPresented>(first.Unwrap()));

    auto second = duct::app::product_render_runtime::RenderOneFrame(app);
    ASSERT_TRUE(second.IsOk()) << duct::FormatError(second.GetError())
                               << "; a SceneWithUiComposite frame must not poison the next frame";
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(second.Unwrap()) ||
                std::holds_alternative<duct::app::FrameNotPresented>(second.Unwrap()));
}

[[nodiscard]] auto CreateSceneProductRenderPathFactory() -> duct::app::RenderPathFactory {
    return [](duct::app::RenderPathCreateContext context)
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

        return duct::app::SceneRenderPathAdapter::Create(context.engine,
                                                         std::string(context.shaderDirectory))
            .AndThen([&context](auto renderPath) {
                VerifyEarlyAbortContract(*renderPath, context.engine);
                return duct::app::RenderPathRuntimeContract::CreateManagedPhysicalized(
                    std::move(renderPath));
            });
    };
}

[[nodiscard]] auto CreateSceneProductApplication() -> duct::Result<duct::app::Application> {
    auto tempDirResult = duct::tests::TempDir::Create("scene_product_render_gpu");
    if (tempDirResult.IsErr()) {
        return duct::Result<duct::app::Application>::Err(std::move(tempDirResult).TakeError());
    }
    auto tempDir = std::move(tempDirResult).Unwrap();
    auto configPathResult = WriteEngineConfig(tempDir);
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
    desc.renderPathFactory = CreateSceneProductRenderPathFactory();
    desc.renderPathRequiresEngineResources = true;
    desc.engineResourceRoot = std::filesystem::path(DUCT_ENGINE_RESOURCE_DIR);
    desc.initialFramePolicy = duct::app::ApplicationInitialFramePolicy::Immediate;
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
    auto rendered = duct::app::product_render_runtime::RenderOneFrame(application);
    EXPECT_TRUE(rendered.IsOk()) << duct::FormatError(rendered.GetError());
}

TEST(SceneProductPathGpu, BuiltInSceneAdapterRendersThroughProductDriverAndContinues) {
    auto createResult = CreateSceneProductApplication();
    ASSERT_TRUE(createResult.IsOk())
        << "Scene product frame test expected Application::Create to succeed: "
        << duct::FormatError(createResult.GetError());
    auto app = std::move(createResult).Unwrap();

    auto first = duct::app::product_render_runtime::RenderOneFrame(app);
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(first.Unwrap()) ||
                std::holds_alternative<duct::app::FrameNotPresented>(first.Unwrap()));

    auto second = duct::app::product_render_runtime::RenderOneFrame(app);
    ASSERT_TRUE(second.IsOk()) << duct::FormatError(second.GetError())
                               << "; a pure-scene frame must not poison the next frame";
    EXPECT_TRUE(std::holds_alternative<duct::app::FramePresented>(second.Unwrap()) ||
                std::holds_alternative<duct::app::FrameNotPresented>(second.Unwrap()));
}

} // namespace
