#include "editor_workbench.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_style_sheet.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/command/editor_shortcuts.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_pending_close_surface.h"
#include "editor-app/app/workbench/settings/editor_settings_controller.h"
#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_dock_layout_service.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_framework/editor_shell.h"
#include "engine/ui/editor_framework/viewport_panel.h"
#include "engine/ui/editor_panels/hierarchy_panel.h"
#include "engine/ui/editor_panels/inspector_panel.h"
#include "engine/ui/editor_panels/project_panel.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorWorkbench"};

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
    EditorDomainSession domainSession{};
    editor_framework::EditorPanelRegistry panelRegistry{};
    editor_framework::EditorLayoutManager layoutManager{};
    dgui::DguiDockLayoutService dockLayoutService{};
    editor_framework::EditorShell shell{};
    editor_framework::ViewportPanel* viewportPanel = nullptr;

    EditorInputCaptureState inputCapture{};
    float frameDeltaSeconds = 1.0F / 60.0F;
    EditorSettingsController settingsController{};
    EditorChromeController chromeController{};
    std::filesystem::path globalLayoutPath;
    std::filesystem::path projectRecommendedLayoutPath;
    bool layoutLoaded = false;

    dgui::DguiFrame* dguiFrame = nullptr;
    ui_theme::UiThemeRuntimeStore* theme = nullptr;
    const platform::Input* frameInput = nullptr;
    std::optional<editor_framework::EditorServices> frameServices;
    std::optional<EditorProductFrameSnapshot> frameSnapshot;
    EditorProductStyleSheet styleSheet{};

    /// Persist editor_settings.toml (atomic). No-op when no settings path was
    /// resolved. Errors are logged, not fatal — a transient write failure must
    /// not abort the editor frame.
    void PersistEditorSettings(platform::Window* window) {
        auto saved =
            settingsController.Persist(window, domainSession.CameraTuning(), chromeController);
        if (saved.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Failed to persist editor_settings.toml: %s",
                          std::string(saved.GetError().Message()).c_str());
        }
    }

    [[nodiscard]] auto TickViewportTools(float deltaSeconds) -> Result<void> {
        if (dguiFrame == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorWorkbench viewport tools require an active DGUI frame",
                                     duct::ErrorSubsystem::Editor);
        }
        if (viewportPanel == nullptr) {
            return Result<void>::Ok();
        }
        const auto viewportRect = viewportPanel->ViewportRect();
        return domainSession.TickViewportTools(viewportRect, dguiFrame->Context(), deltaSeconds);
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
            .reflection = domainSession.Reflection(),
            .editContext = &domainSession.EditContext(),
            .panels = &panelRegistry,
            .menus = &domainSession.Menus(),
            .commands = &domainSession.Commands(),
            .layout = &layoutManager,
            .dockLayout = &dockLayoutService,
            .input = domainSession.InputSystem(),
            .tools = &domainSession.Tools(),
            .activeToolName = domainSession.Tools().ActiveToolName(),
            .documents = &domainSession.Documents(),
            .projectSession = &domainSession.ProjectSession(),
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

        if (domainSession.ProjectSession().HasProject()) {
            const auto& project = *domainSession.ProjectSession().project;
            loadDesc.projectScope = editor_framework::EditorLayoutProjectScope{
                .projectId = project.id,
                .projectRoot = project.projectRoot,
                .projectRecommendedLayoutPath = projectRecommendedLayoutPath,
                .userProjectLayoutPath = domainSession.ProjectSession().userLayoutPath,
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
        return domainSession.DocumentController().CanSaveSceneNow();
    }

    [[nodiscard]] auto HasPendingDirtyDecision() const noexcept -> bool {
        return domainSession.DocumentController().PendingClose().has_value() ||
               domainSession.DocumentController().PendingDocumentAction().has_value();
    }

    [[nodiscard]] auto HasPendingInteraction() const noexcept -> bool {
        return HasPendingDirtyDecision() ||
               domainSession.DocumentController().HasPendingNativeDialog();
    }

    [[nodiscard]] auto HandlePendingInteractionEvent(app::EngineContext& engine,
                                                     const platform::Event& event)
        -> Result<app::EventRouteResult> {
        using ER = app::EventRouteResult;
        using ET = platform::EventType;

        if (domainSession.DocumentController().HasPendingNativeDialog()) {
            return Result<ER>::Ok(ER::Consumed);
        }

        if (event.type == ET::KeyDown) {
            const auto key = static_cast<platform::KeyCode>(event.data.key.key);
            if (key == platform::KeyCode::Return) {
                auto completed = domainSession.DocumentController().CompletePendingDirtyDecision(
                    engine, EditorDirtyDecisionAction::SaveAndContinue);
                if (completed.IsErr()) {
                    return Result<ER>::Err(std::move(completed).TakeError());
                }
                return Result<ER>::Ok(ER::Consumed);
            }
            if (key == platform::KeyCode::Escape) {
                auto completed = domainSession.DocumentController().CompletePendingDirtyDecision(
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
        return domainSession.CommandRouter().ExecuteByName(stableName, services);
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

    auto domain = next->domainSession.Initialize(engine, next->layoutManager, startupGates);
    if (domain.IsErr()) {
        return duct::PropagateError(std::move(domain).TakeError(),
                                    "EditorWorkbench domain session");
    }

    if (engine.project != nullptr) {
        auto recommendedLayout = ResolveEditorProjectRecommendedLayoutPath(*engine.project);
        if (recommendedLayout.IsErr()) {
            return duct::PropagateError(std::move(recommendedLayout).TakeError(),
                                        "EditorWorkbench layout project path");
        }
        next->projectRecommendedLayoutPath = std::move(recommendedLayout).Unwrap();
    }

    if (auto globalLayout = ResolveEditorGlobalLayoutPath(); globalLayout.IsOk()) {
        next->globalLayoutPath = std::move(globalLayout).Unwrap();
    } else {
        DUCT_LOG_INFO(kLogCategory,
                      "No user-config path for global editor layout (%s) - using project/default "
                      "layout sources only",
                      std::string(globalLayout.GetError().Message()).c_str());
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
        next->domainSession.CameraTuning() = next->settingsController.Settings().viewportCamera;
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
    editor::ClampCameraTuning(next->domainSession.CameraTuning());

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
    return impl_->domainSession.Viewport().ApplyViewportRenderSize(
        scenePreview, fallbackViewportWidth, fallbackViewportHeight);
}

auto EditorWorkbench::SubmitScenePreviewCamera(render_runtime::RenderRuntimeInstance& scenePreview)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->domainSession.Viewport().SubmitSceneCameraView(scenePreview);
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
    impl_->frameInput = frame.input;
    impl_->domainSession.Viewport().BeginViewportLayoutFrame();

    const auto abortFrame = [&]() -> Result<void> {
        Result<void> domainAbort = Result<void>::Ok();
        if (impl_->domainSession.IsFrameActive()) {
            domainAbort = impl_->domainSession.AbortFrame();
        }
        impl_->frameSnapshot.reset();
        impl_->frameServices.reset();
        impl_->dguiFrame = nullptr;
        impl_->theme = nullptr;
        impl_->frameInput = nullptr;
        return domainAbort;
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

    const auto* ui = frame.dguiFrame->Context().Ui();
    if (ui == nullptr || ui->theme != frame.theme) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorWorkbench requires one consistent DGUI theme context",
                                 duct::ErrorSubsystem::Editor);
    }
    auto style = impl_->styleSheet.Resolve(EditorProductStyleSheetDesc{
        .theme = frame.theme,
        .fontResolver = ui->fontResolver,
        .dpiScale = ui->dpiScale,
        .dpiGeneration = frame.dguiFrame->Context().RuntimeGeneration(),
    });
    if (style.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(style).TakeError(), "EditorWorkbench product style");
    }

    auto domainFrame = impl_->domainSession.BeginFrame(*engine.sceneWorld);
    if (domainFrame.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(domainFrame).TakeError(),
                                    "EditorWorkbench domain frame");
    }
    impl_->frameDeltaSeconds = frame.deltaSeconds > 0.0F ? frame.deltaSeconds : 1.0F / 60.0F;
    auto snapshot = CaptureEditorProductFrameSnapshot(impl_->domainSession);
    if (snapshot.IsErr()) {
        auto aborted = abortFrame();
        if (aborted.IsErr()) {
            return Result<void>::Err(std::move(aborted).TakeError());
        }
        return duct::PropagateError(std::move(snapshot).TakeError(),
                                    "EditorWorkbench product frame snapshot");
    }
    impl_->frameSnapshot.emplace(std::move(snapshot).Unwrap());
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

    auto pendingNativeDialog =
        impl_->domainSession.DocumentController().AdvancePendingNativeDialog(engine);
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

    const auto& pendingClose = impl_->domainSession.DocumentController().PendingClose();
    const auto& pendingDocumentAction =
        impl_->domainSession.DocumentController().PendingDocumentAction();
    if (!impl_->domainSession.DocumentController().HasPendingNativeDialog() &&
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
            auto completed = impl_->domainSession.DocumentController().CompletePendingDirtyDecision(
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

    impl_->domainSession.Viewport().ObserveViewportPanelSize(impl_->viewportPanel);

    if (impl_->frameInput != nullptr) {
        DUCT_TRY(impl_->domainSession.TickViewportNavigation(
            *impl_->frameInput, impl_->frameDeltaSeconds,
            impl_->viewportPanel != nullptr &&
                impl_->viewportPanel->ViewportImageInteraction().hovered,
            impl_->inputCapture.wantCaptureKeyboard));
    }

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
    if (impl_->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench has no active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(impl_->domainSession.EndFrame());
    impl_->frameSnapshot.reset();
    impl_->frameServices.reset();
    impl_->dguiFrame = nullptr;
    impl_->theme = nullptr;
    impl_->frameInput = nullptr;
    return Result<void>::Ok();
}

auto EditorWorkbench::AbortEditorFrame(app::EngineContext& /*engine*/) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (impl_->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorWorkbench has no active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(impl_->domainSession.AbortFrame());
    impl_->frameSnapshot.reset();
    impl_->frameServices.reset();
    impl_->dguiFrame = nullptr;
    impl_->theme = nullptr;
    impl_->frameInput = nullptr;
    return Result<void>::Ok();
}

auto EditorWorkbench::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_ || !impl_->initialized || !impl_->inputCapture.imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }
    ScopedSceneWorldBorrow sceneWorldBorrow{impl_->domainSession.EditContext(), engine.sceneWorld};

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
                    impl_->domainSession.EditContext().commandStack.CanUndo(),
                    impl_->domainSession.EditContext().commandStack.CanRedo());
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
    return impl_->domainSession.DocumentController().RequestClose(
        EditorCloseRequestSource::PlatformClose);
}

auto EditorWorkbench::CompletePendingClose(app::EngineContext& engine,
                                           EditorPendingCloseAction action) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized, "EditorWorkbench is not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    return impl_->domainSession.DocumentController().CompletePendingClose(engine, action);
}

auto EditorWorkbench::PendingClose() const noexcept
    -> const std::optional<EditorPendingCloseState>& {
    static const std::optional<EditorPendingCloseState> kNoPendingClose;
    if (!impl_) {
        return kNoPendingClose;
    }
    return impl_->domainSession.DocumentController().PendingClose();
}

auto EditorWorkbench::PendingDocumentAction() const noexcept
    -> const std::optional<EditorPendingDocumentActionState>& {
    static const std::optional<EditorPendingDocumentActionState> kNoPendingDocumentAction;
    if (!impl_) {
        return kNoPendingDocumentAction;
    }
    return impl_->domainSession.DocumentController().PendingDocumentAction();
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
    impl_->frameSnapshot.reset();
    impl_->styleSheet.Reset();
    impl_->theme = nullptr;
    impl_->domainSession.Shutdown();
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
    return impl_->domainSession.Viewport().BuildAnalyticGridOverlayConfig(*impl_->theme);
}

void EditorWorkbench::RecordPreviewDeviceLost(std::string_view message) noexcept {
    if (!impl_) {
        return;
    }
    impl_->domainSession.Viewport().RecordPreviewDeviceLost(message);
}

} // namespace duct::editor
