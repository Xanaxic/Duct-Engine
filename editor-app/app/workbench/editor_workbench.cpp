#include "editor_workbench.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/bootstrap/editor_startup_gates.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/command/editor_shortcuts.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_pending_close_surface.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/settings/editor_settings_controller.h"
#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"

#include "engine/application/engine_context.h"
#include "engine/application/startup_transaction.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_dock_layout_service.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_framework/editor_shell.h"
#include "engine/ui/editor_framework/viewport_navigation_tool.h"
#include "engine/ui/editor_framework/viewport_panel.h"
#include "engine/ui/editor_panels/hierarchy_panel.h"
#include "engine/ui/editor_panels/inspector_panel.h"
#include "engine/ui/editor_panels/project_panel.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/rotate_tool.h"
#include "engine/ui/editor_tools/scale_tool.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <algorithm>
#include <array>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorWorkbench"};

[[nodiscard]] auto BeginStartupGate(app::StartupGateWriter* writer,
                                    const app::StartupGateSpec& gate) -> Result<void> {
    if (writer == nullptr) {
        return Result<void>::Ok();
    }
    return writer->BeginGate(gate.id);
}

[[nodiscard]] auto CompleteStartupGate(app::StartupGateWriter* writer) -> Result<void> {
    if (writer == nullptr) {
        return Result<void>::Ok();
    }
    return writer->CompleteGate();
}

[[nodiscard]] auto ValidateRequiredServices(const editor_framework::EditorServices& services)
    -> Result<void> {
    if (services.theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.theme is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (services.reflection == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.reflection is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (services.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.editContext is null",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveToolActionIds(const editor_framework::EditorActionRegistry& registry)
    -> Result<EditorToolActionIds> {
    EditorToolActionIds ids{};

    const auto assign = [&](editor_framework::EditorActionId& slot,
                            const char* stableName) -> Result<void> {
        auto found = registry.Find(stableName);
        if (found.IsErr()) {
            return duct::PropagateError(std::move(found).TakeError(), "ResolveToolActionIds");
        }
        slot = found.Unwrap();
        return Result<void>::Ok();
    };

    if (auto result = assign(ids.selectTool, "duct.action.tool.select"); result.IsErr()) {
        return Result<EditorToolActionIds>::Err(std::move(result).TakeError());
    }
    if (auto result = assign(ids.translateTool, "duct.action.tool.translate"); result.IsErr()) {
        return Result<EditorToolActionIds>::Err(std::move(result).TakeError());
    }
    if (auto result = assign(ids.rotateTool, "duct.action.tool.rotate"); result.IsErr()) {
        return Result<EditorToolActionIds>::Err(std::move(result).TakeError());
    }
    if (auto result = assign(ids.scaleTool, "duct.action.tool.scale"); result.IsErr()) {
        return Result<EditorToolActionIds>::Err(std::move(result).TakeError());
    }

    return Result<EditorToolActionIds>::Ok(ids);
}

[[nodiscard]] auto RegisterDefaultTools(EditorToolManager& manager) -> Result<void> {
    if (auto result = manager.Register(std::make_unique<SelectTool>()); result.IsErr()) {
        return result;
    }
    if (auto result = manager.Register(std::make_unique<TranslateTool>()); result.IsErr()) {
        return result;
    }
    if (auto result = manager.Register(std::make_unique<RotateTool>()); result.IsErr()) {
        return result;
    }
    if (auto result = manager.Register(std::make_unique<ScaleTool>()); result.IsErr()) {
        return result;
    }
    return manager.Activate("select");
}

[[nodiscard]] auto
LayoutSourceName(editor_framework::EditorLayoutLoadReport::Source source) noexcept -> const char* {
    using Source = editor_framework::EditorLayoutLoadReport::Source;
    switch (source) {
    case Source::BuiltInDefault:
        return "built-in default";
    case Source::ProjectRecommended:
        return "project recommended";
    case Source::UserProject:
        return "user project";
    case Source::GlobalUser:
        return "global user";
    }
    return "unknown";
}

class ScopedSceneWorldBorrow {
  public:
    ScopedSceneWorldBorrow(editor_framework::EditContext& editContext,
                           scene::SceneWorld* sceneWorld) noexcept
        : editContext_(editContext), previous_(editContext.sceneWorld) {
        editContext_.sceneWorld = sceneWorld;
    }

    ~ScopedSceneWorldBorrow() { editContext_.sceneWorld = previous_; }

    ScopedSceneWorldBorrow(const ScopedSceneWorldBorrow&) = delete;
    auto operator=(const ScopedSceneWorldBorrow&) -> ScopedSceneWorldBorrow& = delete;

  private:
    editor_framework::EditContext& editContext_;
    scene::SceneWorld* previous_ = nullptr;
};

} // namespace

struct EditorWorkbench::Impl {
    EditorWorkbenchDesc desc{};
    bool initialized = false;
    std::uint64_t frameSerial = 0;

    std::optional<editor_framework::EditorReflectionContext> reflection;
    editor_framework::EditContext editContext{};
    editor_framework::EditorPanelRegistry panelRegistry{};
    editor_framework::EditorLayoutManager layoutManager{};
    dgui::DguiDockLayoutService dockLayoutService{};
    editor_framework::EditorShell shell{};
    editor_framework::ViewportPanel* viewportPanel = nullptr;

    std::optional<scene::SceneSerializer> sceneSerializer;
    EditorSceneBinding binding{};
    EditorViewportController viewportController{};
    EditorInputCaptureState inputCapture{};
    float frameDeltaSeconds = 1.0F / 60.0F;

    // Project session and document registry.
    EditorProjectSession projectSession{};
    editor_framework::EditorDocumentRegistry documentRegistry{};
    EditorDocumentController documentController{};
    std::uint64_t nextTransientDocumentHandle = 1;

    // Viewport fly-camera input and tuning persistence.
    // The action/binding registries and input system borrow each other by
    // pointer, so they live in this heap-allocated Impl (never relocated after
    // construction) and are built once in Initialize.
    editor_framework::EditorActionRegistry actionRegistry{};
    std::optional<editor_framework::EditorBindingRegistry> bindingRegistry;
    std::optional<editor_framework::EditorInputSystem> inputSystem;
    std::vector<editor_framework::EditorActionState> frameActionStates;
    editor_framework::EditorCommandRegistry commandRegistry{};
    editor_framework::EditorMenuRegistry menuRegistry{};
    EditorCommandRouter commandRouter{};
    editor_framework::ViewportNavIds navIds{};
    editor_framework::ViewportNavigationTool navTool{};
    EditorToolManager toolManager{};
    EditorViewportCameraTuning cameraTuning{};
    EditorSettingsController settingsController{};
    EditorChromeController chromeController{};
    std::filesystem::path globalLayoutPath;
    std::filesystem::path projectRecommendedLayoutPath;
    bool layoutLoaded = false;

    dgui::DguiFrame* dguiFrame = nullptr;
    ui_theme::UiThemeRuntimeStore* theme = nullptr;
    std::optional<editor_framework::EditorServices> frameServices;

    /// Persist editor_settings.toml (atomic). No-op when no settings path was
    /// resolved. Errors are logged, not fatal — a transient write failure must
    /// not abort the editor frame.
    void PersistEditorSettings(platform::Window* window) {
        auto saved = settingsController.Persist(window, cameraTuning, chromeController);
        if (saved.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Failed to persist editor_settings.toml: %s",
                          std::string(saved.GetError().Message()).c_str());
        }
    }

    /// Drive the RMB fly camera from this frame's input snapshot.
    /// Gated on: input present, ImGui not capturing keyboard text, and the
    /// viewport panel hovered (so navigation only starts over the 3D view).
    /// Tuning remains in memory until shutdown. Centralizing the only settings commit point lets
    /// StartupFailed teardown discard all state produced by a partial workspace lifetime.
    [[nodiscard]] auto TickViewportNavigation(const platform::Input& input, float deltaSeconds)
        -> Result<void> {
        if (!inputSystem.has_value()) {
            return Result<void>::Ok();
        }

        const bool viewportHovered =
            viewportPanel != nullptr && viewportPanel->ViewportImageInteraction().hovered;

        std::array<editor_framework::EditorInputContext, 3> contexts{
            editor_framework::EditorInputContext::Viewport,
            editor_framework::EditorInputContext::Panel,
            editor_framework::EditorInputContext::Global,
        };
        editor_framework::EditorInputFrameDesc inputDesc{
            .input = input,
            .activeContexts = contexts,
            .viewportHovered = viewportHovered,
            .imguiWantsTextInput = inputCapture.wantCaptureKeyboard,
        };

        auto resolved = inputSystem->ResolveFrame(inputDesc);
        if (resolved.IsErr()) {
            return duct::PropagateError(std::move(resolved).TakeError(),
                                        "Editor input resolve failed");
        }
        frameActionStates = std::move(resolved).Unwrap();

        // Mouse-look delta only counts while the viewport is the active surface.
        const auto [mouseDx, mouseDy] = input.GetMouseDelta();

        editor_framework::ViewportNavFrameDesc navDesc{};
        navDesc.ids = &navIds;
        navDesc.actionStates = frameActionStates;
        navDesc.mouseDeltaX = mouseDx;
        navDesc.mouseDeltaY = mouseDy;
        navDesc.deltaTimeSeconds = deltaSeconds;

        navTool.Tick(navDesc, viewportController.Camera(), cameraTuning);

        return Result<void>::Ok();
    }

    [[nodiscard]] auto TickViewportTools(float deltaSeconds) -> Result<void> {
        if (dguiFrame == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench viewport tools require an active DGUI frame",
                                     duct::ErrorSubsystem::Editor);
        }
        if (!viewportController.LastValidCameraSize().has_value()) {
            return Result<void>::Ok();
        }

        if (viewportPanel == nullptr) {
            return Result<void>::Ok();
        }
        const auto viewportRect = viewportPanel->ViewportRect();
        if (viewportRect.width <= 0.0F || viewportRect.height <= 0.0F) {
            return Result<void>::Ok();
        }

        auto cameraView = viewportController.BuildCurrentCameraView();
        if (cameraView.IsErr()) {
            return Result<void>::Err(std::move(cameraView).TakeError());
        }

        const auto view = std::move(cameraView).Unwrap();
        EditorToolFrameDesc toolDesc{};
        toolDesc.actionStates = frameActionStates;
        toolDesc.editContext = &editContext;
        toolDesc.activeDocument = documentRegistry.GetActiveDocument();
        toolDesc.viewportRect = &viewportRect;
        toolDesc.viewMatrix = &view.viewMatrix.m[0][0];
        toolDesc.projMatrix = &view.projectionMatrix.m[0][0];
        toolDesc.dguiContext = &dguiFrame->Context();
        toolDesc.deltaTimeSeconds = deltaSeconds;
        return toolManager.Tick(toolDesc);
    }

    [[nodiscard]] auto BuildServices(platform::Window* ownerWindow = nullptr)
        -> Result<editor_framework::EditorServices> {
        if (theme == nullptr) {
            return Result<editor_framework::EditorServices>::Err(
                ErrorCode::InvalidData, "EditorWorkbench services require an active UI theme",
                duct::ErrorSubsystem::Editor);
        }
        return Result<editor_framework::EditorServices>::Ok(editor_framework::EditorServices{
            .dguiFrame = dguiFrame,
            .theme = theme,
            .reflection = reflection.has_value() ? &*reflection : nullptr,
            .editContext = &editContext,
            .panels = &panelRegistry,
            .menus = &menuRegistry,
            .commands = &commandRegistry,
            .layout = &layoutManager,
            .dockLayout = &dockLayoutService,
            .input = inputSystem.has_value() ? &*inputSystem : nullptr,
            .tools = &toolManager,
            .activeToolName = toolManager.ActiveToolName(),
            .documents = &documentRegistry,
            .projectSession = &projectSession,
            .ownerWindow = ownerWindow,
            .chromeTopInset =
                chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome
                    ? static_cast<float>(chromeController.LayoutTokens().titleBarHeight)
                    : 0.0F,
        });
    }

    [[nodiscard]] auto BuildLayoutLoadDesc() const -> editor_framework::EditorLayoutLoadDesc {
        editor_framework::EditorLayoutLoadDesc loadDesc{};
        loadDesc.globalUserLayoutPath = globalLayoutPath;

        if (projectSession.HasProject()) {
            const auto& project = *projectSession.project;
            loadDesc.projectScope = editor_framework::EditorLayoutProjectScope{
                .projectId = project.id,
                .projectRoot = project.projectRoot,
                .projectRecommendedLayoutPath = projectRecommendedLayoutPath,
                .userProjectLayoutPath = projectSession.userLayoutPath,
            };
        }

        return loadDesc;
    }

    [[nodiscard]] auto LoadLayoutIfNeeded() -> Result<void> {
        if (layoutLoaded) {
            return Result<void>::Ok();
        }

        auto loaded = layoutManager.Load(BuildLayoutLoadDesc());
        if (loaded.IsErr()) {
            return duct::PropagateError(std::move(loaded).TakeError(),
                                        "EditorWorkbench layout load");
        }

        auto restored = layoutManager.RestoreLoadedLayout(dockLayoutService, panelRegistry);
        if (restored.IsErr()) {
            return duct::PropagateError(std::move(restored).TakeError(),
                                        "EditorWorkbench layout restore");
        }

        const auto report = loaded.Unwrap();
        if (report.recovered) {
            DUCT_LOG_INFO(kLogCategory, "Editor layout source: %s (recovered: %s)",
                          LayoutSourceName(report.source), report.message.c_str());
        } else {
            DUCT_LOG_INFO(kLogCategory, "Editor layout source: %s",
                          LayoutSourceName(report.source));
        }
        layoutLoaded = true;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto DrawCustomChrome(app::EngineContext& engine) -> Result<void> {
        if (!chromeController.IsInitialized() || engine.window == nullptr) {
            return Result<void>::Ok();
        }
        if (dguiFrame == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Editor custom chrome requires an active DGUI frame",
                                     duct::ErrorSubsystem::Editor);
        }
        return chromeController.SubmitCustomChromeFrame(*dguiFrame, *engine.window);
    }

    [[nodiscard]] auto RegisterPanels() -> Result<void> {
        auto viewport = std::make_unique<editor_framework::ViewportPanel>();
        viewportPanel = viewport.get();
        if (auto result = panelRegistry.Register(std::move(viewport)); result.IsErr()) {
            return duct::PropagateError(std::move(result).TakeError(), "EditorWorkbench panels");
        }
        if (auto result = panelRegistry.Register(std::make_unique<HierarchyPanel>());
            result.IsErr()) {
            return duct::PropagateError(std::move(result).TakeError(), "EditorWorkbench panels");
        }
        if (auto result = panelRegistry.Register(std::make_unique<InspectorPanel>());
            result.IsErr()) {
            return duct::PropagateError(std::move(result).TakeError(), "EditorWorkbench panels");
        }
        if (auto result = panelRegistry.Register(std::make_unique<ProjectPanel>());
            result.IsErr()) {
            return duct::PropagateError(std::move(result).TakeError(), "EditorWorkbench panels");
        }

        return Result<void>::Ok();
    }

    [[nodiscard]] auto CanSaveSceneNow() const noexcept -> bool {
        return documentController.CanSaveSceneNow();
    }

    [[nodiscard]] auto HasPendingDirtyDecision() const noexcept -> bool {
        return documentController.PendingClose().has_value() ||
               documentController.PendingDocumentAction().has_value();
    }

    [[nodiscard]] auto HasPendingInteraction() const noexcept -> bool {
        return HasPendingDirtyDecision() || documentController.HasPendingNativeDialog();
    }

    [[nodiscard]] auto HandlePendingInteractionEvent(app::EngineContext& engine,
                                                     const platform::Event& event)
        -> Result<app::EventRouteResult> {
        using ER = app::EventRouteResult;
        using ET = platform::EventType;

        if (documentController.HasPendingNativeDialog()) {
            return Result<ER>::Ok(ER::Consumed);
        }

        if (event.type == ET::KeyDown) {
            const auto key = static_cast<platform::KeyCode>(event.data.key.key);
            if (key == platform::KeyCode::Return) {
                auto completed = documentController.CompletePendingDirtyDecision(
                    engine, EditorDirtyDecisionAction::SaveAndContinue);
                if (completed.IsErr()) {
                    return Result<ER>::Err(std::move(completed).TakeError());
                }
                return Result<ER>::Ok(ER::Consumed);
            }
            if (key == platform::KeyCode::Escape) {
                auto completed = documentController.CompletePendingDirtyDecision(
                    engine, EditorDirtyDecisionAction::Cancel);
                if (completed.IsErr()) {
                    return Result<ER>::Err(std::move(completed).TakeError());
                }
                return Result<ER>::Ok(ER::Consumed);
            }
        }

        switch (event.type) {
        case ET::MouseMove:
        case ET::MouseButtonDown:
        case ET::MouseButtonUp:
        case ET::MouseWheel:
        case ET::KeyDown:
        case ET::KeyUp:
        case ET::TextInput:
            return Result<ER>::Ok(ER::Consumed);
        default:
            return Result<ER>::Ok(ER::PassThrough);
        }
    }

    [[nodiscard]] auto ExecuteCommandByName(std::string_view stableName, app::EngineContext& engine)
        -> Result<void> {
        auto servicesResult = BuildServices(engine.window);
        if (servicesResult.IsErr()) {
            return Result<void>::Err(std::move(servicesResult).TakeError());
        }
        auto services = servicesResult.Unwrap();
        return commandRouter.ExecuteByName(stableName, services);
    }
};

EditorWorkbench::EditorWorkbench() noexcept = default;
EditorWorkbench::~EditorWorkbench() = default;
EditorWorkbench::EditorWorkbench(EditorWorkbench&&) noexcept = default;
auto EditorWorkbench::operator=(EditorWorkbench&&) noexcept -> EditorWorkbench& = default;

auto EditorWorkbench::Initialize(app::EngineContext& engine, const EditorWorkbenchDesc& desc,
                                 app::StartupGateWriter* startupGates) -> Result<void> {
    if (impl_ && impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidState, "EditorWorkbench already initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Initialize: SceneWorld is required",
                                 duct::ErrorSubsystem::Editor);
    }

    auto next = std::make_unique<Impl>();
    next->desc = desc;

    auto documentGate = BeginStartupGate(startupGates, EditorInitializeDocumentServicesGate());
    if (documentGate.IsErr()) {
        return duct::PropagateError(std::move(documentGate).TakeError(),
                                    "EditorWorkbench document-services startup gate");
    }
    auto reflectionResult = editor_framework::EditorReflectionContext::Create();
    if (reflectionResult.IsErr()) {
        return duct::PropagateError(std::move(reflectionResult).TakeError(),
                                    "EditorWorkbench reflection");
    }
    next->reflection.emplace(std::move(reflectionResult).Unwrap());
    next->sceneSerializer.emplace(next->reflection->Types());

    auto documentComplete = CompleteStartupGate(startupGates);
    if (documentComplete.IsErr()) {
        return duct::PropagateError(std::move(documentComplete).TakeError(),
                                    "EditorWorkbench document-services startup completion");
    }

    auto sceneGate = BeginStartupGate(startupGates, EditorOpenStartupSceneGate());
    if (sceneGate.IsErr()) {
        return duct::PropagateError(std::move(sceneGate).TakeError(),
                                    "EditorWorkbench startup-scene gate");
    }
    auto openResult = OpenEditorStartupScene(engine, *next->sceneSerializer, next->binding);
    if (openResult.IsErr()) {
        return duct::PropagateError(std::move(openResult).TakeError(),
                                    "EditorWorkbench open scene");
    }

    if (startupGates != nullptr && engine.project != nullptr && next->binding.requiresInitialSave) {
        const Error diagnostic(ErrorCode::FileNotFound,
                               "Configured startup scene is missing; created an unsaved scene",
                               ErrorSubsystem::Editor);
        auto recovered = startupGates->RecoverGate(diagnostic);
        if (recovered.IsErr()) {
            return duct::PropagateError(std::move(recovered).TakeError(),
                                        "EditorWorkbench startup-scene recovery");
        }
    } else {
        auto sceneComplete = CompleteStartupGate(startupGates);
        if (sceneComplete.IsErr()) {
            return duct::PropagateError(std::move(sceneComplete).TakeError(),
                                        "EditorWorkbench startup-scene completion");
        }
    }

    auto workspaceGate = BeginStartupGate(startupGates, EditorInitializeWorkspaceModelGate());
    if (workspaceGate.IsErr()) {
        return duct::PropagateError(std::move(workspaceGate).TakeError(),
                                    "EditorWorkbench workspace-model startup gate");
    }

    // Build project session from the engine context project.
    if (engine.project != nullptr) {
        next->projectSession.project = *engine.project; // copy the Project value

        auto recommendedLayout = ResolveEditorProjectRecommendedLayoutPath(*engine.project);
        if (recommendedLayout.IsErr()) {
            return duct::PropagateError(std::move(recommendedLayout).TakeError(),
                                        "EditorWorkbench layout project path");
        }
        next->projectRecommendedLayoutPath = std::move(recommendedLayout).Unwrap();

        if (auto userProjectConfig = ResolveEditorUserProjectConfigDir(engine.project->id);
            userProjectConfig.IsOk()) {
            next->projectSession.userProjectConfigDir = std::move(userProjectConfig).Unwrap();
            next->projectSession.userLayoutPath =
                next->projectSession.userProjectConfigDir / "layout.ini";
            next->projectSession.userKeymapPath =
                next->projectSession.userProjectConfigDir / "keymap.json";
        } else {
            DUCT_LOG_INFO(kLogCategory,
                          "No user-config path for project editor layout/keymap (%s) - "
                          "using project/global/default layout sources only",
                          std::string(userProjectConfig.GetError().Message()).c_str());
        }
    }

    if (auto globalLayout = ResolveEditorGlobalLayoutPath(); globalLayout.IsOk()) {
        next->globalLayoutPath = std::move(globalLayout).Unwrap();
    } else {
        DUCT_LOG_INFO(kLogCategory,
                      "No user-config path for global editor layout (%s) - using project/default "
                      "layout sources only",
                      std::string(globalLayout.GetError().Message()).c_str());
    }

    EditorSceneDocumentSource sceneSource =
        EditorSceneDocumentSource::Unsaved("Untitled.ductscene");
    std::optional<std::filesystem::path> projectContentRoot;
    bool requiresInitialSave = true;
    if (engine.project != nullptr) {
        if (next->binding.scenePath.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench scene document: project scene path is empty",
                                     duct::ErrorSubsystem::Editor);
        }
        sceneSource = EditorSceneDocumentSource::ProjectSceneFile(next->binding.scenePath,
                                                                  engine.project->defaultScene);
        projectContentRoot = engine.project->contentRoot;
        requiresInitialSave = next->binding.requiresInitialSave;
    }

    const std::uint64_t transientHandle = sceneSource.kind == EditorSceneDocumentSourceKind::Unsaved
                                              ? next->nextTransientDocumentHandle++
                                              : 0;
    auto docResult = EditorSceneDocument::Create(
        std::move(sceneSource), *engine.sceneWorld, *next->sceneSerializer,
        next->editContext.commandStack, std::move(projectContentRoot), transientHandle,
        requiresInitialSave);
    if (docResult.IsErr()) {
        return duct::PropagateError(std::move(docResult).TakeError(),
                                    "EditorWorkbench scene document");
    }

    auto regResult = next->documentRegistry.Register(std::move(docResult).Unwrap());
    if (regResult.IsErr()) {
        return duct::PropagateError(std::move(regResult).TakeError(),
                                    "EditorWorkbench register document");
    }
    next->documentRegistry.SetActiveDocument(regResult.Unwrap());

    auto documentController = next->documentController.Initialize(EditorDocumentControllerDesc{
        .documents = &next->documentRegistry,
        .editContext = &next->editContext,
        .serializer = next->sceneSerializer.has_value() ? &*next->sceneSerializer : nullptr,
        .binding = &next->binding,
        .projectSession = &next->projectSession,
    });
    if (documentController.IsErr()) {
        return duct::PropagateError(std::move(documentController).TakeError(),
                                    "EditorWorkbench document controller");
    }

    // Build input action/binding registries, register built-ins, and pre-resolve
    // the action IDs consumed by navigation and tools.
    next->bindingRegistry.emplace(next->actionRegistry);
    auto builtinResult = editor_framework::RegisterBuiltinActionsAndBindings(
        next->actionRegistry, *next->bindingRegistry);
    if (builtinResult.IsErr()) {
        return duct::PropagateError(std::move(builtinResult).TakeError(),
                                    "EditorWorkbench builtin actions");
    }
    next->inputSystem.emplace(next->actionRegistry, *next->bindingRegistry);

    auto navIdsResult = editor_framework::ResolveViewportNavIds(next->actionRegistry);
    if (navIdsResult.IsErr()) {
        return duct::PropagateError(std::move(navIdsResult).TakeError(),
                                    "EditorWorkbench viewport nav ids");
    }
    next->navIds = navIdsResult.Unwrap();

    auto toolIdsResult = ResolveToolActionIds(next->actionRegistry);
    if (toolIdsResult.IsErr()) {
        return duct::PropagateError(std::move(toolIdsResult).TakeError(),
                                    "EditorWorkbench tool action ids");
    }
    next->toolManager.SetToolActionIds(toolIdsResult.Unwrap());
    if (auto toolsResult = RegisterDefaultTools(next->toolManager); toolsResult.IsErr()) {
        return duct::PropagateError(std::move(toolsResult).TakeError(), "EditorWorkbench tools");
    }
    auto commandRouter = next->commandRouter.Initialize(EditorCommandRouterDesc{
        .commands = &next->commandRegistry,
        .menus = &next->menuRegistry,
        .editContext = &next->editContext,
        .documents = &next->documentController,
        .layout = &next->layoutManager,
        .tools = &next->toolManager,
    });
    if (commandRouter.IsErr()) {
        return duct::PropagateError(std::move(commandRouter).TakeError(),
                                    "EditorWorkbench command router");
    }
    if (auto commandsResult = next->commandRouter.RegisterBuiltinCommandsAndMenus();
        commandsResult.IsErr()) {
        return duct::PropagateError(std::move(commandsResult).TakeError(),
                                    "EditorWorkbench commands");
    }
    if (auto panelResult = next->RegisterPanels(); panelResult.IsErr()) {
        return panelResult;
    }

    // Load persisted camera tuning/window settings. Missing or corrupted
    // settings are non-fatal startup diagnostics; no silent path fallback.
    auto settingsLoad = next->settingsController.Load();
    if (settingsLoad.IsErr()) {
        return duct::PropagateError(std::move(settingsLoad).TakeError(),
                                    "EditorWorkbench settings");
    }
    auto settingsReport = settingsLoad.Unwrap();
    switch (settingsReport.status) {
    case EditorSettingsLoadStatus::Loaded:
        next->cameraTuning = next->settingsController.Settings().viewportCamera;
        break;
    case EditorSettingsLoadStatus::DefaultsNoPath:
        DUCT_LOG_INFO(kLogCategory,
                      "No user-config path for editor_settings.toml (%s) - tuning not persisted",
                      settingsReport.message.c_str());
        break;
    case EditorSettingsLoadStatus::DefaultsLoadFailed:
        DUCT_LOG_WARN(kLogCategory,
                      "editor_settings.toml load failed (%s) - using default editor settings",
                      settingsReport.message.c_str());
        break;
    }
    editor::ClampCameraTuning(next->cameraTuning);

    if (engine.window != nullptr) {
        auto chrome = next->chromeController.Initialize(*engine.window,
                                                        next->settingsController.Settings().window);
        if (chrome.IsErr()) {
            return duct::PropagateError(std::move(chrome).TakeError(), "EditorWorkbench chrome");
        }
    } else {
        DUCT_LOG_INFO(kLogCategory,
                      "EditorWorkbench initialized without platform window; chrome controller is "
                      "disabled for this harness");
    }

    auto workspaceComplete = CompleteStartupGate(startupGates);
    if (workspaceComplete.IsErr()) {
        return duct::PropagateError(std::move(workspaceComplete).TakeError(),
                                    "EditorWorkbench workspace-model startup completion");
    }

    next->initialized = true;
    impl_ = std::move(next);
    DUCT_LOG_INFO(kLogCategory, "editor workbench initialized");
    return Result<void>::Ok();
}

auto EditorWorkbench::LoadLayoutIfNeeded() -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->LoadLayoutIfNeeded();
}

auto EditorWorkbench::CaptureLayoutSnapshot() const
    -> Result<editor_framework::EditorLayoutSnapshot> {
    if (!impl_ || !impl_->initialized) {
        return Result<editor_framework::EditorLayoutSnapshot>::Err(
            ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
            duct::ErrorSubsystem::Editor);
    }
    return impl_->layoutManager.CaptureSnapshot(impl_->dockLayoutService, impl_->panelRegistry);
}

auto EditorWorkbench::RestoreLayoutSnapshot(const editor_framework::EditorLayoutSnapshot& snapshot)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    auto restored = impl_->layoutManager.RestoreSnapshot(snapshot, impl_->dockLayoutService,
                                                         impl_->panelRegistry);
    if (restored.IsErr()) {
        return duct::PropagateError(std::move(restored).TakeError(),
                                    "EditorWorkbench layout snapshot restore");
    }
    impl_->layoutLoaded = true;
    return Result<void>::Ok();
}

auto EditorWorkbench::PrepareScenePreviewFrame(render_runtime::RenderRuntimeInstance& scenePreview,
                                               std::uint32_t fallbackViewportWidth,
                                               std::uint32_t fallbackViewportHeight)
    -> Result<EditorViewportSize> {
    if (!impl_ || !impl_->initialized) {
        return Result<EditorViewportSize>::Err(ErrorCode::NotInitialized,
                                               "EditorWorkbench is not initialized",
                                               duct::ErrorSubsystem::Editor);
    }
    return impl_->viewportController.ApplyViewportRenderSize(scenePreview, fallbackViewportWidth,
                                                             fallbackViewportHeight);
}

auto EditorWorkbench::BeginEditorFrame(app::EngineContext& engine, const EditorFrameDesc& frame)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench BeginEditorFrame: SceneWorld is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (frame.scenePreview == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench BeginEditorFrame: scene preview is required",
                                 duct::ErrorSubsystem::Editor);
    }

    if (frame.dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench requires an active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->dguiFrame != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench already has an active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (frame.theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench requires an active UI theme",
                                 duct::ErrorSubsystem::Editor);
    }
    impl_->dguiFrame = frame.dguiFrame;
    impl_->theme = frame.theme;

    const auto abortFrame = [&]() -> Result<void> {
        impl_->frameServices.reset();
        impl_->dguiFrame = nullptr;
        impl_->theme = nullptr;
        return Result<void>::Ok();
    };

    auto services = impl_->BuildServices(engine.window);
    if (services.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return Result<void>::Err(std::move(services).TakeError());
    }
    impl_->frameServices = std::move(services).Unwrap();
    auto servicesResult = ValidateRequiredServices(*impl_->frameServices);
    if (servicesResult.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return servicesResult;
    }

    ++impl_->frameSerial;
    impl_->documentController.SetFrameSerial(impl_->frameSerial);
    impl_->frameActionStates.clear();
    impl_->frameDeltaSeconds = frame.deltaSeconds > 0.0F ? frame.deltaSeconds : 1.0F / 60.0F;
    if (frame.input != nullptr) {
        if (auto navResult = impl_->TickViewportNavigation(*frame.input, impl_->frameDeltaSeconds);
            navResult.IsErr()) {
            auto aborted = abortFrame();
            if (aborted.IsErr()) {
                return Result<void>::Err(std::move(aborted).TakeError());
            }
            return navResult;
        }
    }

    impl_->editContext.sceneWorld = engine.sceneWorld;
    auto submitted = impl_->viewportController.SubmitSceneCameraView(*frame.scenePreview);
    if (submitted.IsErr()) {
        impl_->editContext.sceneWorld = nullptr;
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return submitted;
    }
    return Result<void>::Ok();
}

auto EditorWorkbench::Draw(app::EngineContext& engine, EditorDrawContext& drawContext)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Draw: SceneWorld is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (drawContext.scenePreview == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Draw: scene preview is required",
                                 duct::ErrorSubsystem::Editor);
    }

    if (!impl_->frameServices.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorWorkbench Draw requires active frame services",
                                 duct::ErrorSubsystem::Editor);
    }
    auto& servicesValue = *impl_->frameServices;

    auto pendingNativeDialog = impl_->documentController.AdvancePendingNativeDialog(engine);
    if (pendingNativeDialog.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Pending native dialog failed: %s",
                      std::string(pendingNativeDialog.GetError().Message()).c_str());
    }

    editor_framework::EditorShellDrawDesc shellDesc{
        .services = &servicesValue,
        .viewportTexture = drawContext.viewportTexture,
        .viewportTextureAvailable = drawContext.viewportTextureAvailable,
    };
    auto drawResult = impl_->shell.Draw(std::move(shellDesc));
    if (drawResult.IsErr()) {
        return drawResult;
    }

    const auto& pendingClose = impl_->documentController.PendingClose();
    const auto& pendingDocumentAction = impl_->documentController.PendingDocumentAction();
    if (!impl_->documentController.HasPendingNativeDialog() &&
        (pendingClose.has_value() || pendingDocumentAction.has_value())) {
        if (servicesValue.dguiFrame == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench pending-close modal requires a DGUI frame",
                                     duct::ErrorSubsystem::Editor);
        }
        auto anchorResult = dgui::DguiWindowScope::Begin(
            *servicesValue.dguiFrame,
            dgui::DguiWindowDesc{.stableId = "duct.editor.pending_close.modal_anchor",
                                 .title = "Pending Close Modal Anchor",
                                 .placement = dgui::DguiWindowPlacement::MainWorkArea,
                                 .noSavedState = true,
                                 .noBackground = true,
                                 .noTitleBar = true,
                                 .noCollapse = true,
                                 .noResize = true,
                                 .noMove = true,
                                 .noBringToFront = true,
                                 .noScrollbar = true,
                                 .noScrollWithMouse = true,
                                 .noWindowPadding = true});
        if (anchorResult.IsErr()) {
            return duct::PropagateError(std::move(anchorResult).TakeError(),
                                        "EditorWorkbench pending-close modal anchor");
        }
        auto anchor = std::move(anchorResult).Unwrap();
        auto pendingSurface = DrawEditorPendingCloseSurface(EditorPendingCloseSurfaceDesc{
            .dgui = &servicesValue.dguiFrame->Context(),
            .pendingClose = pendingClose.has_value() ? &*pendingClose : nullptr,
            .pendingDocumentAction =
                pendingDocumentAction.has_value() ? &*pendingDocumentAction : nullptr,
        });
        if (pendingSurface.IsErr()) {
            return Result<void>::Err(std::move(pendingSurface).TakeError());
        }
        const auto surfaceResult = pendingSurface.Unwrap();
        if (surfaceResult.action.has_value()) {
            auto completed = impl_->documentController.CompletePendingDirtyDecision(
                engine, *surfaceResult.action);
            if (completed.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Pending dirty decision failed: %s",
                              std::string(completed.GetError().Message()).c_str());
            } else {
                auto closed = dgui::CloseCurrentPopup(servicesValue.dguiFrame->Context());
                if (closed.IsErr()) {
                    return duct::PropagateError(std::move(closed).TakeError(),
                                                "EditorWorkbench pending-close modal close");
                }
            }
        }
        auto anchorEnd = anchor.End();
        if (anchorEnd.IsErr()) {
            return duct::PropagateError(std::move(anchorEnd).TakeError(),
                                        "EditorWorkbench pending-close modal anchor");
        }
    }

    auto chromeResult = impl_->DrawCustomChrome(engine);
    if (chromeResult.IsErr()) {
        return chromeResult;
    }

    impl_->viewportController.ObserveViewportPanelSize(impl_->viewportPanel);

    auto toolsResult = impl_->TickViewportTools(impl_->frameDeltaSeconds);
    if (toolsResult.IsErr()) {
        return toolsResult;
    }

    return Result<void>::Ok();
}

auto EditorWorkbench::EndEditorFrame(app::EngineContext& /*engine*/) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    impl_->editContext.sceneWorld = nullptr;
    if (impl_->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench has no active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    impl_->frameServices.reset();
    impl_->dguiFrame = nullptr;
    impl_->theme = nullptr;
    return Result<void>::Ok();
}

auto EditorWorkbench::AbortEditorFrame(app::EngineContext& /*engine*/) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    impl_->editContext.sceneWorld = nullptr;
    if (impl_->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench has no active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    impl_->frameServices.reset();
    impl_->dguiFrame = nullptr;
    impl_->theme = nullptr;
    return Result<void>::Ok();
}

auto EditorWorkbench::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_ || !impl_->initialized || !impl_->inputCapture.imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    ScopedSceneWorldBorrow sceneWorldBorrow{impl_->editContext, engine.sceneWorld};

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowResize:
    case ET::WindowFramebufferResize:
    case ET::WindowFocus:
    case ET::WindowDisplayScaleChanged:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    if (impl_->HasPendingInteraction()) {
        return impl_->HandlePendingInteractionEvent(engine, event);
    }

    switch (event.type) {
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
        if (impl_->inputCapture.wantCaptureMouse) {
            return Result<ER>::Ok(ER::Consumed);
        }
        if (impl_->viewportPanel != nullptr &&
            impl_->viewportPanel->ViewportImageInteraction().hovered) {
            return Result<ER>::Ok(ER::PassThrough);
        }
        return Result<ER>::Ok(ER::PassThrough);

    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput:
        switch (const auto shortcut = ResolveEditorShortcut(
                    event, impl_->inputCapture.wantCaptureKeyboard, impl_->CanSaveSceneNow(),
                    impl_->editContext.commandStack.CanUndo(),
                    impl_->editContext.commandStack.CanRedo());
                shortcut.action) {
        case EditorShortcutAction::Save:
            if (auto saved = impl_->ExecuteCommandByName("duct.command.file.save", engine);
                saved.IsErr()) {
                return Result<ER>::Err(std::move(saved).TakeError());
            }
            return Result<ER>::Ok(ER::Consumed);
        case EditorShortcutAction::Undo:
            if (auto undone = impl_->ExecuteCommandByName("duct.command.edit.undo", engine);
                undone.IsErr()) {
                return Result<ER>::Err(std::move(undone).TakeError());
            }
            return Result<ER>::Ok(ER::Consumed);
        case EditorShortcutAction::Redo:
            if (auto redone = impl_->ExecuteCommandByName("duct.command.edit.redo", engine);
                redone.IsErr()) {
                return Result<ER>::Err(std::move(redone).TakeError());
            }
            return Result<ER>::Ok(ER::Consumed);
        case EditorShortcutAction::None:
            return Result<ER>::Ok(shortcut.route);
        }
        return Result<ER>::Ok(ER::PassThrough);

    default:
        return Result<ER>::Ok(ER::PassThrough);
    }
}

auto EditorWorkbench::OnCloseRequested(app::EngineContext& /*engine*/)
    -> Result<app::CloseDecision> {
    if (!impl_ || !impl_->initialized) {
        return Result<app::CloseDecision>::Err(ErrorCode::NotInitialized,
                                               "EditorWorkbench is not initialized",
                                               duct::ErrorSubsystem::Editor);
    }
    return impl_->documentController.RequestClose(EditorCloseRequestSource::PlatformClose);
}

auto EditorWorkbench::CompletePendingClose(app::EngineContext& engine,
                                           EditorPendingCloseAction action) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->documentController.CompletePendingClose(engine, action);
}

auto EditorWorkbench::PendingClose() const noexcept
    -> const std::optional<EditorPendingCloseState>& {
    static const std::optional<EditorPendingCloseState> kNoPendingClose;
    if (!impl_) {
        return kNoPendingClose;
    }
    return impl_->documentController.PendingClose();
}

auto EditorWorkbench::PendingDocumentAction() const noexcept
    -> const std::optional<EditorPendingDocumentActionState>& {
    static const std::optional<EditorPendingDocumentActionState> kNoPendingDocumentAction;
    if (!impl_) {
        return kNoPendingDocumentAction;
    }
    return impl_->documentController.PendingDocumentAction();
}

void EditorWorkbench::Shutdown(app::EngineContext& engine,
                               EditorWorkbenchShutdownPolicy policy) noexcept {
    if (!impl_) {
        return;
    }
    switch (policy) {
    case EditorWorkbenchShutdownPolicy::PersistUserState:
        impl_->PersistEditorSettings(engine.window);
        break;
    case EditorWorkbenchShutdownPolicy::DiscardTransientState:
        break;
    default:
        DUCT_LOG_FATAL(kLogCategory, "EditorWorkbench shutdown policy is invalid");
        std::terminate();
    }
    if (impl_->dguiFrame != nullptr) {
        DUCT_LOG_FATAL(kLogCategory, "EditorWorkbench shutdown with an active DGUI frame");
        impl_->frameServices.reset();
        impl_->dguiFrame = nullptr;
        std::terminate();
    }
    if (impl_->toolManager.Transaction().IsActive()) {
        if (auto cancel = impl_->toolManager.Transaction().Cancel(); cancel.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "Failed to cancel active editor transaction: %s",
                           std::string(cancel.GetError().Message()).c_str());
        }
    }
    impl_->editContext.sceneWorld = nullptr;
    impl_->theme = nullptr;
    // Tear down input borrowers before the registries they point at.
    impl_->inputSystem.reset();
    impl_->bindingRegistry.reset();
    impl_->reflection.reset();
    impl_->sceneSerializer.reset();
    impl_->initialized = false;
    impl_.reset();
    DUCT_LOG_INFO(kLogCategory, "editor workbench shut down");
}

void EditorWorkbench::SetInputCaptureState(EditorInputCaptureState state) noexcept {
    if (!impl_) {
        return;
    }
    impl_->inputCapture = state;
}

auto EditorWorkbench::Services() -> Result<editor_framework::EditorServices> {
    if (!impl_) {
        return Result<editor_framework::EditorServices>::Err(ErrorCode::NotInitialized,
                                                             "EditorWorkbench is not initialized",
                                                             duct::ErrorSubsystem::Editor);
    }
    if (impl_->frameServices.has_value()) {
        return Result<editor_framework::EditorServices>::Ok(*impl_->frameServices);
    }
    return impl_->BuildServices();
}

auto EditorWorkbench::BuildAnalyticGridOverlayConfig() const
    -> Result<render_overlays::AnalyticGridOverlayConfig> {
    if (!impl_ || !impl_->initialized) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
            duct::ErrorSubsystem::Editor);
    }

    if (impl_->theme == nullptr) {
        return Result<render_overlays::AnalyticGridOverlayConfig>::Err(
            ErrorCode::InvalidData, "EditorWorkbench grid config requires an active UI theme",
            duct::ErrorSubsystem::Editor);
    }
    return impl_->viewportController.BuildAnalyticGridOverlayConfig(*impl_->theme);
}

void EditorWorkbench::RecordPreviewDeviceLost(std::string_view message) noexcept {
    if (!impl_) {
        return;
    }
    impl_->viewportController.RecordPreviewDeviceLost(message);
}

} // namespace duct::editor
