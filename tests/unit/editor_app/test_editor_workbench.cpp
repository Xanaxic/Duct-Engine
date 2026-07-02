#include "editor-app/app/workbench/editor_workbench.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/platform/input.h"
#include "engine/scene/scene_world.h"
#include "engine/tools/editor_project/project_template.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_document_types.h"
#include "tests/shared/temp_dir.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace {

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::SetCurrentContext(ctx_);
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

class ApplicationControl final : public duct::app::IApplicationControl {
  public:
    void RequestQuit() override { quitRequested = true; }

    bool quitRequested = false;
};

struct WorkbenchHarness {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::app::EngineContext engine;

    WorkbenchHarness() {
        engine.world = &world;
        engine.sceneWorld = &sceneWorld;
    }
};

struct ProjectWorkbenchHarness {
    duct::tests::TempDir temp;
    duct::config::Project project;
    duct::io::VFS vfs;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    ApplicationControl applicationControl;
    duct::app::EngineContext engine;

    static auto Create(std::string_view name, bool removeDefaultScene) -> ProjectWorkbenchHarness {
        auto temp = duct::tests::TempDir::Create(std::string(name)).Unwrap();
        duct::editor_project::CreateProjectTemplateDesc desc{
            .projectName = "WorkbenchProject",
            .targetParentDir = temp.Path(),
        };
        auto created = duct::editor_project::CreateProjectFromTemplate(desc);
        EXPECT_TRUE(created.IsOk()) << created.GetMessage();
        auto project = std::move(created).Unwrap();
        if (removeDefaultScene) {
            auto scenePath = duct::config::ResolveProjectDefaultScenePath(project);
            EXPECT_TRUE(scenePath.IsOk()) << scenePath.GetMessage();
            std::filesystem::remove(scenePath.Unwrap());
        }

        ProjectWorkbenchHarness harness(std::move(temp), std::move(project));
        return harness;
    }

    ProjectWorkbenchHarness(ProjectWorkbenchHarness&&) noexcept = default;
    auto operator=(ProjectWorkbenchHarness&&) noexcept -> ProjectWorkbenchHarness& = delete;
    ProjectWorkbenchHarness(const ProjectWorkbenchHarness&) = delete;
    auto operator=(const ProjectWorkbenchHarness&) -> ProjectWorkbenchHarness& = delete;

  private:
    ProjectWorkbenchHarness(duct::tests::TempDir&& tempDir, duct::config::Project&& projectValue)
        : temp(std::move(tempDir)), project(std::move(projectValue)) {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/project";
        mount.physicalRoot = project.contentRoot;
        auto mounted = vfs.Mount(mount);
        EXPECT_TRUE(mounted.IsOk()) << mounted.GetMessage();

        engine.applicationControl = &applicationControl;
        engine.project = &project;
        engine.vfs = &vfs;
        engine.world = &world;
        engine.sceneWorld = &sceneWorld;
    }
};

[[nodiscard]] auto MakeEscapeKeyDown() -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(duct::platform::KeyCode::Escape);
    return event;
}

[[nodiscard]] auto MakeReturnKeyDown() -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(duct::platform::KeyCode::Return);
    return event;
}

[[nodiscard]] auto MakeCtrlSKeyDown() -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(duct::platform::KeyCode::S);
    event.data.key.modifiers =
        duct::platform::KeyModifierFlags{} | duct::platform::KeyModifier::Ctrl;
    return event;
}

[[nodiscard]] auto MakeWindowResize() -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::WindowResize;
    event.data.windowResize.width = 1280;
    event.data.windowResize.height = 720;
    return event;
}

} // namespace

TEST(EditorWorkbench, InitializeRequiresSceneWorld) {
    duct::editor::EditorWorkbench workbench;
    duct::app::EngineContext engine;

    auto result = workbench.Initialize(engine, duct::editor::EditorWorkbenchDesc{});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorWorkbench, InitializeOwnsRequiredServicesWithoutCachingSceneWorld) {
    WorkbenchHarness harness;
    duct::editor::EditorWorkbench workbench;
    auto result = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    auto services = workbench.Services();
    ASSERT_TRUE(services.IsOk()) << services.GetMessage();
    EXPECT_NE(services.Unwrap().theme, nullptr);
    EXPECT_NE(services.Unwrap().reflection, nullptr);
    ASSERT_NE(services.Unwrap().editContext, nullptr);
    EXPECT_NE(services.Unwrap().panels, nullptr);
    EXPECT_NE(services.Unwrap().layout, nullptr);
    EXPECT_EQ(services.Unwrap().editContext->sceneWorld, nullptr);

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, NoProjectWorkspaceRegistersUnsavedDirtySceneDocument) {
    WorkbenchHarness harness;
    duct::editor::EditorWorkbench workbench;
    auto result = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    auto services = workbench.Services();
    ASSERT_TRUE(services.IsOk()) << services.GetMessage();
    auto* document = services.Unwrap().documents->GetActiveDocument();
    ASSERT_NE(document, nullptr);
    EXPECT_EQ(document->Type(), duct::editor_framework::EditorDocumentType::Scene);
    EXPECT_TRUE(document->Id().IsTransient());
    EXPECT_EQ(document->DisplayName(), "Untitled.ductscene");
    EXPECT_FALSE(document->SourcePath().has_value());
    EXPECT_TRUE(document->IsDirty());
    EXPECT_EQ(harness.world.GetEntityCount(), 0u);

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, LoadLayoutIfNeededDisablesImGuiAutoIniOnRealWorkbenchPath) {
    WorkbenchHarness harness;
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();

    ImGuiContextGuard guard;
    ImGui::GetIO().IniFilename = "imgui.ini";

    auto result = workbench.LoadLayoutIfNeeded();

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(ImGui::GetIO().IniFilename, nullptr);

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, EscapeIsConsumedByWorkbench) {
    WorkbenchHarness harness;
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    workbench.SetInputCaptureState(duct::editor::EditorInputCaptureState{
        .imguiInitialized = true,
    });

    auto result = workbench.HandleEvent(harness.engine, MakeEscapeKeyDown());

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap(), duct::app::EventRouteResult::Consumed);

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, NoProjectDirtyWorkspaceCloseDefers) {
    WorkbenchHarness harness;
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();

    auto close = workbench.OnCloseRequested(harness.engine);

    ASSERT_TRUE(close.IsOk()) << close.GetMessage();
    EXPECT_EQ(close.Unwrap(), duct::app::CloseDecision::Defer);
    ASSERT_TRUE(workbench.PendingClose().has_value());
    EXPECT_EQ(workbench.PendingClose()->source,
              duct::editor::EditorCloseRequestSource::PlatformClose);

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, CleanWorkspaceCloseProceedsWithoutPendingState) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_clean_close", false);
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();

    auto close = workbench.OnCloseRequested(harness.engine);

    ASSERT_TRUE(close.IsOk()) << close.GetMessage();
    EXPECT_EQ(close.Unwrap(), duct::app::CloseDecision::Proceed);
    EXPECT_FALSE(workbench.PendingClose().has_value());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, DirtyWorkspaceCloseDefersAndRecordsPendingState) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_dirty_close", true);
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();

    auto close = workbench.OnCloseRequested(harness.engine);

    ASSERT_TRUE(close.IsOk()) << close.GetMessage();
    EXPECT_EQ(close.Unwrap(), duct::app::CloseDecision::Defer);
    ASSERT_TRUE(workbench.PendingClose().has_value());
    EXPECT_EQ(workbench.PendingClose()->source,
              duct::editor::EditorCloseRequestSource::PlatformClose);
    EXPECT_TRUE(workbench.PendingClose()->errorMessage.empty());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, PendingCloseEscapeCancelsDirtyDecision) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_escape_pending_close", true);
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    workbench.SetInputCaptureState(duct::editor::EditorInputCaptureState{
        .imguiInitialized = true,
    });
    ASSERT_TRUE(workbench.OnCloseRequested(harness.engine).IsOk());

    auto result = workbench.HandleEvent(harness.engine, MakeEscapeKeyDown());

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap(), duct::app::EventRouteResult::Consumed);
    EXPECT_FALSE(workbench.PendingClose().has_value());
    EXPECT_FALSE(harness.applicationControl.quitRequested);

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, PendingCloseReturnSavesAndRequestsQuit) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_return_pending_close", true);
    const auto scenePath = duct::config::ResolveProjectDefaultScenePath(harness.project);
    ASSERT_TRUE(scenePath.IsOk()) << scenePath.GetMessage();
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    workbench.SetInputCaptureState(duct::editor::EditorInputCaptureState{
        .imguiInitialized = true,
    });
    ASSERT_TRUE(workbench.OnCloseRequested(harness.engine).IsOk());

    auto result = workbench.HandleEvent(harness.engine, MakeReturnKeyDown());

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap(), duct::app::EventRouteResult::Consumed);
    EXPECT_TRUE(std::filesystem::exists(scenePath.Unwrap()));
    EXPECT_TRUE(harness.applicationControl.quitRequested);
    EXPECT_FALSE(workbench.PendingClose().has_value());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, PendingCloseConsumesSaveShortcutWithoutBackgroundCommand) {
    WorkbenchHarness harness;
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    workbench.SetInputCaptureState(duct::editor::EditorInputCaptureState{
        .imguiInitialized = true,
    });
    ASSERT_TRUE(workbench.OnCloseRequested(harness.engine).IsOk());

    auto result = workbench.HandleEvent(harness.engine, MakeCtrlSKeyDown());

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap(), duct::app::EventRouteResult::Consumed);
    ASSERT_TRUE(workbench.PendingClose().has_value());
    EXPECT_TRUE(workbench.PendingClose()->errorMessage.empty());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, PendingClosePassesThroughWindowSystemEvents) {
    WorkbenchHarness harness;
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    workbench.SetInputCaptureState(duct::editor::EditorInputCaptureState{
        .imguiInitialized = true,
    });
    ASSERT_TRUE(workbench.OnCloseRequested(harness.engine).IsOk());

    auto result = workbench.HandleEvent(harness.engine, MakeWindowResize());

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap(), duct::app::EventRouteResult::PassThrough);
    EXPECT_TRUE(workbench.PendingClose().has_value());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, CancelPendingCloseKeepsApplicationRunning) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_cancel_close", true);
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    ASSERT_TRUE(workbench.OnCloseRequested(harness.engine).IsOk());

    auto cancel = workbench.CompletePendingClose(harness.engine,
                                                 duct::editor::EditorPendingCloseAction::Cancel);

    ASSERT_TRUE(cancel.IsOk()) << cancel.GetMessage();
    EXPECT_FALSE(harness.applicationControl.quitRequested);
    EXPECT_FALSE(workbench.PendingClose().has_value());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, DiscardPendingCloseRequestsApplicationQuit) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_discard_close", true);
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    ASSERT_TRUE(workbench.OnCloseRequested(harness.engine).IsOk());

    auto discard = workbench.CompletePendingClose(
        harness.engine, duct::editor::EditorPendingCloseAction::DiscardChanges);

    ASSERT_TRUE(discard.IsOk()) << discard.GetMessage();
    EXPECT_TRUE(harness.applicationControl.quitRequested);
    EXPECT_FALSE(workbench.PendingClose().has_value());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, SavePendingCloseWritesSceneAndRequestsApplicationQuit) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_save_close", true);
    const auto scenePath = duct::config::ResolveProjectDefaultScenePath(harness.project);
    ASSERT_TRUE(scenePath.IsOk()) << scenePath.GetMessage();
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    ASSERT_TRUE(workbench.OnCloseRequested(harness.engine).IsOk());

    auto saved = workbench.CompletePendingClose(
        harness.engine, duct::editor::EditorPendingCloseAction::SaveAndClose);

    ASSERT_TRUE(saved.IsOk()) << saved.GetMessage();
    EXPECT_TRUE(std::filesystem::exists(scenePath.Unwrap()));
    EXPECT_TRUE(harness.applicationControl.quitRequested);
    EXPECT_FALSE(workbench.PendingClose().has_value());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, FailedSavePendingCloseKeepsPendingErrorAndDoesNotQuit) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_failed_save_close", true);
    const auto scenePath = duct::config::ResolveProjectDefaultScenePath(harness.project);
    ASSERT_TRUE(scenePath.IsOk()) << scenePath.GetMessage();
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();
    ASSERT_TRUE(workbench.OnCloseRequested(harness.engine).IsOk());
    std::filesystem::create_directory(scenePath.Unwrap());

    auto saved = workbench.CompletePendingClose(
        harness.engine, duct::editor::EditorPendingCloseAction::SaveAndClose);

    ASSERT_TRUE(saved.IsErr());
    EXPECT_FALSE(harness.applicationControl.quitRequested);
    ASSERT_TRUE(workbench.PendingClose().has_value());
    EXPECT_FALSE(workbench.PendingClose()->errorMessage.empty());

    workbench.Shutdown(harness.engine);
}

TEST(EditorWorkbench, DirtyOpenSceneCommandEntersDocumentActionGuard) {
    auto harness = ProjectWorkbenchHarness::Create("editor_workbench_dirty_open_scene", true);
    duct::editor::EditorWorkbench workbench;
    auto init = workbench.Initialize(harness.engine, duct::editor::EditorWorkbenchDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();

    auto services = workbench.Services();
    ASSERT_TRUE(services.IsOk()) << services.GetMessage();
    auto serviceValue = services.Unwrap();
    ASSERT_NE(serviceValue.commands, nullptr);
    auto command = serviceValue.commands->Find("duct.command.file.open_scene");
    ASSERT_TRUE(command.IsOk()) << command.GetMessage();
    duct::editor_framework::EditorCommandInvokeContext context{.services = &serviceValue};

    auto opened = serviceValue.commands->Execute(command.Unwrap(), context);

    ASSERT_TRUE(opened.IsOk()) << opened.GetMessage();
    ASSERT_TRUE(workbench.PendingDocumentAction().has_value());
    EXPECT_EQ(workbench.PendingDocumentAction()->kind,
              duct::editor::EditorPendingDocumentActionKind::OpenScene);

    workbench.Shutdown(harness.engine);
}
