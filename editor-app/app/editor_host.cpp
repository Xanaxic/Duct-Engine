#include "editor_host.h"

#include "editor_grid_overlay.h"
#include "editor_project_paths.h"
#include "editor_scene_binding.h"
#include "editor_scene_file_io.h"
#include "editor_shortcuts.h"
#include "editor_viewport_camera.h"

#include "engine/application/engine_context.h"
#include "engine/application/scene_preview_render_path.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/scene_document.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_debug_draw_list.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_framework/viewport_navigation_tool.h"
#include "engine/ui/editor_framework/viewport_panel.h"
#include "engine/ui/editor_panels/hierarchy_panel.h"
#include "engine/ui/editor_panels/inspector_panel.h"
#include "engine/ui/editor_panels/project_panel.h"

#include <imgui.h>

#include <array>
#include <optional>
#include <string>

namespace duct::editor {

namespace {
constexpr log::Category kLogCategory{"EditorHost"};

[[nodiscard]] auto ValidateRequiredServices(const editor_framework::EditorServices& services)
    -> Result<void> {
    if (services.theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.theme is null");
    }
    if (services.reflection == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.reflection is null");
    }
    if (services.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorServices.editContext is null");
    }
    return Result<void>::Ok();
}

} // namespace

struct EditorHost::Impl {
    EditorHostDesc desc{};
    bool initialized = false;
    bool themeApplied = false;

    imgui_theme::EditorThemeRuntimeStore themeStore{};
    std::optional<editor_framework::EditorReflectionContext> reflection;
    editor_framework::EditContext editContext{};
    editor_framework::ViewportPanel viewportPanel{};
    HierarchyPanel hierarchyPanel{};
    InspectorPanel inspectorPanel{};
    ProjectPanel projectPanel{};

    std::optional<scene::SceneSerializer> sceneSerializer;
    EditorSceneBinding binding{};
    EditorViewportCameraState viewportCamera{};
    std::optional<EditorViewportSize> lastValidCameraSize;
    EditorInputCaptureState inputCapture{};

    // PR 6c: Project session + document registry
    EditorProjectSession projectSession{};
    editor_framework::EditorDocumentRegistry documentRegistry{};

    // PR 8 (E6.6): viewport fly-camera input + tuning persistence.
    // The action/binding registries and input system borrow each other by
    // pointer, so they live in this heap-allocated Impl (never relocated after
    // construction) and are built once in Initialize.
    editor_framework::EditorActionRegistry actionRegistry{};
    std::optional<editor_framework::EditorBindingRegistry> bindingRegistry;
    std::optional<editor_framework::EditorInputSystem> inputSystem;
    ViewportNavIds navIds{};
    ViewportNavigationTool navTool{};
    EditorViewportCameraTuning cameraTuning{};
    std::filesystem::path settingsPath;       // empty → no persistence target resolved
    bool settingsPathValid = false;

    // PR 8 (E6.7): editor grid floor overlay. Rebuilt each frame from theme-role
    // colours; the GPU overlay pass (when present) uploads + draws GetVertices().
    // This is editor-only — no SceneWorld entity, never serialized.
    editor::EditorDebugDrawList gridOverlay{};
    EditorGridConfig gridConfig{};

    /// Persist the current camera tuning to editor_settings.json (atomic).
    /// No-op when no settings path was resolved. Errors are logged, not fatal —
    /// a transient write failure must not abort the editor frame.
    void PersistCameraTuning() {
        if (!settingsPathValid) {
            return;
        }
        editor_framework::EditorSettings settings{};
        settings.viewportCamera = cameraTuning;
        if (auto saved = editor_framework::SaveEditorSettingsAtomic(settings, settingsPath);
            saved.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Failed to persist editor_settings.json: %s",
                          std::string(saved.GetMessage()).c_str());
        }
    }

    /// Drive the RMB fly camera from this frame's input snapshot.
    /// Gated on: input present, ImGui not capturing keyboard text, and the
    /// viewport panel hovered (so navigation only starts over the 3D view).
    /// Persists tuning when the wheel changed move speed this frame.
    void TickViewportNavigation(const platform::Input& input, float deltaSeconds) {
        if (!inputSystem.has_value()) {
            return;
        }

        const bool viewportHovered = viewportPanel.MouseInside();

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
            DUCT_LOG_WARN(kLogCategory, "Editor input resolve failed: %s",
                          std::string(resolved.GetMessage()).c_str());
            return;
        }
        const auto states = std::move(resolved).Unwrap();

        // Mouse-look delta only counts while the viewport is the active surface.
        const auto [mouseDx, mouseDy] = input.GetMouseDelta();

        ViewportNavFrameDesc navDesc{};
        navDesc.ids = &navIds;
        navDesc.actionStates = states;
        navDesc.mouseDeltaX = mouseDx;
        navDesc.mouseDeltaY = mouseDy;
        navDesc.deltaTimeSeconds = deltaSeconds;

        navTool.Tick(navDesc, viewportCamera, cameraTuning);

        if (navTool.IsSpeedDirty()) {
            PersistCameraTuning();
        }
    }

    [[nodiscard]] auto Services() noexcept -> editor_framework::EditorServices {
        return editor_framework::EditorServices{
            .theme = &themeStore,
            .reflection = reflection.has_value() ? &*reflection : nullptr,
            .editContext = &editContext,
            .documents = &documentRegistry,
            .projectSession = &projectSession,
        };
    }

    [[nodiscard]] auto ApplyThemeIfNeeded(const EditorFrameDesc& frame) -> Result<void> {
        if (themeApplied) {
            return Result<void>::Ok();
        }
        if (frame.fontResolver == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorHost theme apply requires a font resolver");
        }

        auto source = imgui_theme::MakeThemeSource(desc.themeId);
        if (source.IsErr()) {
            return Result<void>::Err(source.GetError(), "EditorHost theme source: " +
                                                            std::string(source.GetMessage()));
        }

        const float dpiScale = frame.dpiScale > 0.0F ? frame.dpiScale : desc.dpiScale;
        auto runtime =
            imgui_theme::ResolveThemeTokens(source.Unwrap(), *frame.fontResolver, dpiScale);
        if (runtime.IsErr()) {
            return Result<void>::Err(runtime.GetError(), "EditorHost theme resolve: " +
                                                             std::string(runtime.GetMessage()));
        }

        const auto& tokens = runtime.Unwrap();
        auto styleResult = imgui_theme::ApplyThemeToImGuiStyle(tokens);
        if (styleResult.IsErr()) {
            return Result<void>::Err(styleResult.GetError(),
                                     "EditorHost theme style: " +
                                         std::string(styleResult.GetMessage()));
        }

        auto storeResult = themeStore.Apply(tokens);
        if (storeResult.IsErr()) {
            return Result<void>::Err(storeResult.GetError(),
                                     "EditorHost theme store: " +
                                         std::string(storeResult.GetMessage()));
        }

        themeApplied = true;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto SubmitSceneCameraView(app::ScenePreviewRenderPath& scenePreview)
        -> Result<void> {
        if (!lastValidCameraSize.has_value()) {
            return scenePreview.SetExternalCameraView(scene::SceneCameraView{});
        }

        auto view = BuildEditorSceneCameraView(viewportCamera, lastValidCameraSize->width,
                                               lastValidCameraSize->height);
        if (view.IsErr()) {
            return Result<void>::Err(view.GetError(), std::string(view.GetMessage()));
        }
        return scenePreview.SetExternalCameraView(view.Unwrap());
    }

    [[nodiscard]] auto ApplyObservedViewportSize(app::ScenePreviewRenderPath& scenePreview)
        -> Result<void> {
        const std::uint32_t panelW = viewportPanel.ContentWidth();
        const std::uint32_t panelH = viewportPanel.ContentHeight();
        if (panelW == 0 || panelH == 0) {
            return Result<void>::Ok();
        }

        lastValidCameraSize = EditorViewportSize{.width = panelW, .height = panelH};
        return scenePreview.SetViewportRenderSize(panelW, panelH);
    }

    /// Save through the Document boundary (spec §9 anti-shortcut #4).
    [[nodiscard]] auto SaveSceneNow() -> Result<void> {
        auto* activeDoc = documentRegistry.GetActiveDocument();
        if (activeDoc == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "SaveSceneNow: no active document");
        }
        auto saved = activeDoc->Save();
        if (saved.IsErr()) {
            return saved;
        }
        // Sync the binding flag for UI state (legacy CanSaveEditorScene check).
        binding.requiresInitialSave = false;
        return Result<void>::Ok();
    }

    [[nodiscard]] auto UndoSceneEdit(app::EngineContext& engine) -> Result<void> {
        if (engine.sceneWorld == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData, "UndoSceneEdit: scene unavailable");
        }
        editor_documents::SceneCommandContext cmdCtx(*engine.sceneWorld);
        return editContext.commandStack.Undo(cmdCtx);
    }

    [[nodiscard]] auto RedoSceneEdit(app::EngineContext& engine) -> Result<void> {
        if (engine.sceneWorld == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData, "RedoSceneEdit: scene unavailable");
        }
        editor_documents::SceneCommandContext cmdCtx(*engine.sceneWorld);
        return editContext.commandStack.Redo(cmdCtx);
    }

    void DrawMainMenuBar(app::EngineContext& engine) {
        if (!ImGui::BeginMainMenuBar()) {
            return;
        }

        if (ImGui::BeginMenu("File")) {
            const auto* activeDoc = documentRegistry.GetActiveDocument();
            const bool sceneHasUnsavedChanges =
                (activeDoc != nullptr && activeDoc->IsDirty()) ||
                (activeDoc == nullptr &&
                 (binding.requiresInitialSave || editContext.commandStack.IsDirty()));
            const bool canSave =
                sceneHasUnsavedChanges && projectSession.HasProject() &&
                CanSaveEditorScene(engine, binding);
            if (ImGui::MenuItem("Save", "Ctrl+S", false, canSave)) {
                if (auto saved = SaveSceneNow(); saved.IsErr()) {
                    DUCT_LOG_ERROR(kLogCategory, "Save failed: %s",
                                   std::string(saved.GetMessage()).c_str());
                }
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Edit")) {
            if (ImGui::MenuItem("Undo", "Ctrl+Z", false, editContext.commandStack.CanUndo())) {
                if (auto undone = UndoSceneEdit(engine); undone.IsErr()) {
                    DUCT_LOG_ERROR(kLogCategory, "Undo failed: %s",
                                   std::string(undone.GetMessage()).c_str());
                }
            }
            if (ImGui::MenuItem("Redo", "Ctrl+Y", false, editContext.commandStack.CanRedo())) {
                if (auto redone = RedoSceneEdit(engine); redone.IsErr()) {
                    DUCT_LOG_ERROR(kLogCategory, "Redo failed: %s",
                                   std::string(redone.GetMessage()).c_str());
                }
            }
            ImGui::EndMenu();
        }

        ImGui::EndMainMenuBar();
    }
};

EditorHost::EditorHost() noexcept = default;
EditorHost::~EditorHost() = default;
EditorHost::EditorHost(EditorHost&&) noexcept = default;
auto EditorHost::operator=(EditorHost&&) noexcept -> EditorHost& = default;

auto EditorHost::Initialize(app::EngineContext& engine, const EditorHostDesc& desc)
    -> Result<void> {
    if (impl_ && impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorHost already initialized");
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorHost Initialize: SceneWorld is required");
    }

    auto next = std::make_unique<Impl>();
    next->desc = desc;

    auto reflectionResult = editor_framework::EditorReflectionContext::Create();
    if (reflectionResult.IsErr()) {
        return Result<void>::Err(reflectionResult.GetError(),
                                 "EditorHost reflection: " +
                                     std::string(reflectionResult.GetMessage()));
    }
    next->reflection.emplace(std::move(reflectionResult).Unwrap());
    next->sceneSerializer.emplace(next->reflection->Types());

    auto openResult = OpenEditorStartupScene(engine, *next->sceneSerializer, next->binding);
    if (openResult.IsErr()) {
        return Result<void>::Err(openResult.GetError(),
                                 "EditorHost open scene: " + std::string(openResult.GetMessage()));
    }

    // PR 6c: Build project session from the engine context project.
    if (engine.project != nullptr) {
        next->projectSession.project = *engine.project;  // copy the Project value
    }

    // PR 6c: Create and register SceneDocument if we have a project and a scene path.
    if (engine.project != nullptr && !next->binding.scenePath.empty()) {
        // Compute the project-relative path for the document identity.
        const std::string relPath =
            engine.project->defaultScene.generic_string();

        auto docResult = editor_documents::SceneDocument::Create(
            relPath, next->binding.scenePath, *engine.sceneWorld, *next->sceneSerializer,
            next->editContext.commandStack, next->binding.requiresInitialSave);
        if (docResult.IsErr()) {
            return Result<void>::Err(docResult.GetError(),
                                     "EditorHost scene document: " +
                                         std::string(docResult.GetMessage()));
        }

        auto regResult = next->documentRegistry.Register(std::move(docResult).Unwrap());
        if (regResult.IsErr()) {
            return Result<void>::Err(regResult.GetError(),
                                     "EditorHost register document: " +
                                         std::string(regResult.GetMessage()));
        }
        next->documentRegistry.SetActiveDocument(regResult.Unwrap());
    }

    // PR 8 (E6.6): build input action/binding registries + input system, register
    // the built-in actions/bindings (PR 7b), and pre-resolve viewport nav IDs.
    next->bindingRegistry.emplace(next->actionRegistry);
    auto builtinResult = editor_framework::RegisterBuiltinActionsAndBindings(
        next->actionRegistry, *next->bindingRegistry);
    if (builtinResult.IsErr()) {
        return Result<void>::Err(builtinResult.GetError(),
                                 "EditorHost builtin actions: " +
                                     std::string(builtinResult.GetMessage()));
    }
    next->inputSystem.emplace(next->actionRegistry, *next->bindingRegistry);
    next->navIds = ResolveViewportNavIds(next->actionRegistry);

    // Load persisted camera tuning. Missing file → defaults (no error). A
    // corrupted file is non-fatal: log and keep struct defaults so the editor
    // still starts. The resolved path is also the save target for wheel-adjust.
    if (auto pathResult = ResolveEditorSettingsPath(); pathResult.IsOk()) {
        next->settingsPath = std::move(pathResult).Unwrap();
        next->settingsPathValid = true;
        if (auto loaded = editor_framework::LoadEditorSettings(next->settingsPath); loaded.IsOk()) {
            next->cameraTuning = loaded.Unwrap().viewportCamera;
        } else {
            DUCT_LOG_WARN(kLogCategory,
                          "editor_settings.json load failed (%s) — using default tuning",
                          std::string(loaded.GetMessage()).c_str());
        }
    } else {
        DUCT_LOG_INFO(kLogCategory,
                      "No user-config path for editor_settings.json (%s) — tuning not persisted",
                      std::string(pathResult.GetMessage()).c_str());
    }
    editor::ClampCameraTuning(next->cameraTuning);

    auto serviceResult = ValidateRequiredServices(next->Services());
    if (serviceResult.IsErr()) {
        return serviceResult;
    }

    next->initialized = true;
    impl_ = std::move(next);
    DUCT_LOG_INFO(kLogCategory, "Editor host initialized");
    return Result<void>::Ok();
}

auto EditorHost::BeginEditorFrame(app::EngineContext& engine, const EditorFrameDesc& frame)
    -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorHost is not initialized");
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorHost BeginEditorFrame: SceneWorld is required");
    }
    if (frame.scenePreview == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorHost BeginEditorFrame: scene preview is required");
    }

    auto services = impl_->Services();
    auto servicesResult = ValidateRequiredServices(services);
    if (servicesResult.IsErr()) {
        return servicesResult;
    }

    auto themeResult = impl_->ApplyThemeIfNeeded(frame);
    if (themeResult.IsErr()) {
        return themeResult;
    }

    // PR 8 (E6.6): drive the RMB fly camera before submitting the camera view so
    // the scene preview renders from this frame's navigated transform. Gated on a
    // present input snapshot; viewport-hover + text-capture gating live inside.
    if (frame.input != nullptr) {
        impl_->TickViewportNavigation(*frame.input, frame.deltaSeconds);
    }

    // PR 8 (E6.7): rebuild the grid floor overlay from theme-role colours. The
    // theme is guaranteed applied above. A build failure (no theme) is non-fatal:
    // the overlay is simply left empty this frame (no hardcoded fallback colours).
    if (auto grid = BuildEditorGridOverlay(impl_->themeStore, impl_->gridConfig,
                                           impl_->gridOverlay);
        grid.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Grid overlay build skipped: %s",
                      std::string(grid.GetMessage()).c_str());
    }

    impl_->editContext.sceneWorld = engine.sceneWorld;
    return impl_->SubmitSceneCameraView(*frame.scenePreview);
}

auto EditorHost::Draw(app::EngineContext& engine, EditorDrawContext& drawContext) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorHost is not initialized");
    }
    if (engine.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorHost Draw: SceneWorld is required");
    }
    if (drawContext.scenePreview == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorHost Draw: scene preview is required");
    }

    auto services = impl_->Services();
    auto servicesResult = ValidateRequiredServices(services);
    if (servicesResult.IsErr()) {
        return servicesResult;
    }

    ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport());
    if (drawContext.viewportTextureAvailable) {
        // FOV viewport slider (spec §2.3): direct UI setter on the camera FOV,
        // clamped to [20°, 90°]. Adjusted ONLY here — never via the mouse wheel
        // or the action map. Drawn as a small overlay inside the viewport.
        auto fovOverlay = [this]() {
            float fovDegrees = math::RadiansToDegrees(impl_->viewportCamera.verticalFovRadians);
            ImGui::SetNextItemWidth(140.0F);
            if (ImGui::SliderFloat("FOV", &fovDegrees, 20.0F, 90.0F, "%.0f deg")) {
                fovDegrees = math::Clamp(fovDegrees, 20.0F, 90.0F);
                impl_->viewportCamera.verticalFovRadians = math::DegreesToRadians(fovDegrees);
                ClampCameraState(impl_->viewportCamera);
            }
        };
        auto drawResult = impl_->viewportPanel.Draw(drawContext.viewportTexture, fovOverlay);
        if (drawResult.IsErr()) {
            return drawResult;
        }

        auto sizeResult = impl_->ApplyObservedViewportSize(*drawContext.scenePreview);
        if (sizeResult.IsErr()) {
            return sizeResult;
        }
    }

    auto hierResult = impl_->hierarchyPanel.Draw(impl_->editContext);
    if (hierResult.IsErr()) {
        return hierResult;
    }
    auto inspResult = impl_->inspectorPanel.Draw(impl_->editContext, *impl_->reflection);
    if (inspResult.IsErr()) {
        return inspResult;
    }

    // PR 6c: draw Project Panel
    editor_framework::EditorPanelContext panelCtx{.services = &services};
    auto projResult = impl_->projectPanel.Draw(panelCtx);
    if (projResult.IsErr()) {
        return projResult;
    }

    impl_->DrawMainMenuBar(engine);
    return Result<void>::Ok();
}

auto EditorHost::EndEditorFrame(app::EngineContext& /*engine*/) -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorHost is not initialized");
    }
    impl_->editContext.sceneWorld = nullptr;
    return Result<void>::Ok();
}

auto EditorHost::HandleEvent(app::EngineContext& engine, const platform::Event& event)
    -> Result<app::EventRouteResult> {
    using ET = platform::EventType;
    using ER = app::EventRouteResult;

    if (!impl_ || !impl_->initialized || !impl_->inputCapture.imguiInitialized) {
        return Result<ER>::Ok(ER::PassThrough);
    }

    switch (event.type) {
    case ET::Quit:
    case ET::WindowClose:
    case ET::WindowFramebufferResize:
        return Result<ER>::Ok(ER::PassThrough);
    default:
        break;
    }

    switch (event.type) {
    case ET::MouseMove:
    case ET::MouseButtonDown:
    case ET::MouseButtonUp:
    case ET::MouseWheel:
        if (impl_->inputCapture.wantCaptureMouse) {
            return Result<ER>::Ok(ER::Consumed);
        }
        if (impl_->viewportPanel.MouseInside()) {
            return Result<ER>::Ok(ER::PassThrough);
        }
        return Result<ER>::Ok(ER::PassThrough);

    case ET::KeyDown:
    case ET::KeyUp:
    case ET::TextInput:
        switch (const auto shortcut =
                    ResolveEditorShortcut(event, impl_->inputCapture.wantCaptureKeyboard,
                                          impl_->editContext.commandStack.CanUndo(),
                                          impl_->editContext.commandStack.CanRedo());
                shortcut.action) {
        case EditorShortcutAction::Undo:
            if (auto undone = impl_->UndoSceneEdit(engine); undone.IsErr()) {
                return Result<ER>::Err(undone.GetError(), std::string(undone.GetMessage()));
            }
            return Result<ER>::Ok(ER::Consumed);
        case EditorShortcutAction::Redo:
            if (auto redone = impl_->RedoSceneEdit(engine); redone.IsErr()) {
                return Result<ER>::Err(redone.GetError(), std::string(redone.GetMessage()));
            }
            return Result<ER>::Ok(ER::Consumed);
        case EditorShortcutAction::None:
            return Result<ER>::Ok(shortcut.route);
        }

    default:
        return Result<ER>::Ok(ER::PassThrough);
    }
}

void EditorHost::Shutdown(app::EngineContext& /*engine*/) noexcept {
    if (!impl_) {
        return;
    }
    impl_->editContext.sceneWorld = nullptr;
    // Tear down input borrowers before the registries they point at.
    impl_->inputSystem.reset();
    impl_->bindingRegistry.reset();
    impl_->reflection.reset();
    impl_->sceneSerializer.reset();
    impl_->initialized = false;
    impl_.reset();
    DUCT_LOG_INFO(kLogCategory, "Editor host shut down");
}

void EditorHost::SetInputCaptureState(EditorInputCaptureState state) noexcept {
    if (!impl_) {
        return;
    }
    impl_->inputCapture = state;
}

auto EditorHost::Services() noexcept -> editor_framework::EditorServices {
    if (!impl_) {
        return editor_framework::EditorServices{};
    }
    return impl_->Services();
}

auto EditorHost::GridOverlay() const noexcept -> const EditorDebugDrawList* {
    if (!impl_) {
        return nullptr;
    }
    return &impl_->gridOverlay;
}

} // namespace duct::editor
