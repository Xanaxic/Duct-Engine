#include "editor_domain_session.h"
#include "editor_project_assets.h"
#include "engine/ui/dgui/dgui_layout.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/bootstrap/editor_startup_gates.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"
#include "engine/ui/editor_framework/editor_command_registry.h"

#include "engine/application/engine_context.h"
#include "engine/application/startup_transaction.h"
#include "engine/camera/camera_component.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/log/log.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/picking.h"
#include "engine/platform/input.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"
#include "engine/ui/editor_framework/viewport_navigation_tool.h"
#include "engine/ui/editor_tools/create_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/rotate_tool.h"
#include "engine/ui/editor_tools/scale_tool.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"EditorDomainSession"};

[[nodiscard]] auto BeginStartupGate(app::StartupGateWriter* writer,
                                    const app::StartupGateSpec& gate) -> Result<void> {
    return writer == nullptr ? Result<void>::Ok() : writer->BeginGate(gate.id);
}

[[nodiscard]] auto CompleteStartupGate(app::StartupGateWriter* writer) -> Result<void> {
    return writer == nullptr ? Result<void>::Ok() : writer->CompleteGate();
}

[[nodiscard]] auto RegisterDefaultTools(EditorToolManager& manager) -> Result<void> {
    DUCT_TRY(manager.Register(std::make_unique<SelectTool>()));
    DUCT_TRY(manager.Register(std::make_unique<CreateTool>()));
    DUCT_TRY(manager.Register(std::make_unique<TranslateTool>()));
    DUCT_TRY(manager.Register(std::make_unique<RotateTool>()));
    DUCT_TRY(manager.Register(std::make_unique<ScaleTool>()));
    return manager.Activate("select");
}

[[nodiscard]] auto
ValidateTriggerDispatchClosure(const editor_framework::EditorActionRegistry& actions,
                               const editor_framework::EditorBindingRegistry& bindings,
                               const EditorCommandRouter& commands) -> Result<void> {
    std::vector<editor_framework::EditorActionId> boundActions;
    bindings.ForEachBinding(
        [&](editor_framework::EditorActionId action, editor_framework::EditorInputContext,
            const editor_framework::InputChord&) { boundActions.push_back(action); });

    for (const auto action : boundActions) {
        DUCT_TRY_ASSIGN(const auto descriptor, actions.Get(action));
        if (descriptor.kind != editor_framework::EditorActionKind::Trigger) {
            continue;
        }
        if (descriptor.stableName == "duct.action.interaction.cancel") {
            continue;
        }
        DUCT_TRY_ASSIGN(const auto command, commands.ResolveDefaultCommand(descriptor.stableName));
        if (!command.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Trigger action has no command route: " +
                                         std::string(descriptor.stableName),
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

// Load diagnostics must never be dropped: every entry that receives a
// SceneLoadReport surfaces it at least once.
void LogSceneLoadReport(const scene::SceneLoadReport& report) {
    if (!report.HasUnknownComponents()) {
        return;
    }
    for (const auto& unknown : report.unknownComponents) {
        DUCT_LOG_WARN(kLogCategory,
                      "Loaded scene has %u unknown component record(s) preserved verbatim: "
                      "typeHash=%llu schemaVersion=%u count=%u",
                      static_cast<unsigned>(unknown.count),
                      static_cast<unsigned long long>(unknown.typeHash), unknown.schemaVersion,
                      unknown.count);
    }
}

} // namespace

struct EditorDomainSession::Impl {
    ~Impl() {
        if (resources == nullptr) {
            return;
        }
        if (resources->IsValid(editorBoxMaterial)) {
            (void)resources->Unload(editorBoxMaterial);
        }
        if (resources->IsValid(editorBoxMesh)) {
            (void)resources->Unload(editorBoxMesh);
        }
    }

    bool initialized = false;
    bool frameActive = false;
    std::uint64_t frameSerial = 0;
    scene::SceneWorld* sceneWorld = nullptr;

    std::optional<editor_framework::EditorReflectionContext> reflection;
    std::optional<scene::SceneSerializer> sceneSerializer;
    editor_framework::EditContext editContext{};
    EditorSceneBinding binding{};

    EditorProjectSession projectSession{};
    EditorProjectAssets projectAssets{};
    editor_framework::EditorDocumentRegistry documentRegistry{};
    EditorDocumentController documentController{};
    std::uint64_t nextTransientDocumentHandle = 1;

    editor_framework::EditorActionRegistry actionRegistry{};
    std::optional<editor_framework::EditorBindingRegistry> bindingRegistry;
    std::optional<editor_framework::EditorInputSystem> inputSystem;
    std::vector<editor_framework::EditorActionState> frameActionStates;
    editor_framework::EditorCommandRegistry commandRegistry{};
    EditorCommandRouter commandRouter{};
    editor_framework::ViewportNavIds navIds{};
    editor_framework::ViewportNavigationTool navTool{};
    EditorToolManager toolManager{};
    EditorSceneInteractionSession sceneInteraction{};
    EditorSelectionController sceneSelection{};
    std::optional<EditorSceneEditCoordinator> sceneEdit;
    EditorViewportCameraTuning cameraTuning{};
    EditorViewportController viewportController{};
    EditorViewportPicker viewportPicker{};
    resource::AssetRegistry* assets = nullptr;
    resource::ResourceRegistry* resources = nullptr;
    resource::ResourceHandle<resource::MeshResource> editorBoxMesh{};
    resource::ResourceHandle<resource::MaterialResource> editorBoxMaterial{};
    bool navigationCaptured = false;
};

EditorDomainSession::EditorDomainSession() noexcept = default;
EditorDomainSession::~EditorDomainSession() {
    Shutdown();
}
EditorDomainSession::EditorDomainSession(EditorDomainSession&&) noexcept = default;
auto EditorDomainSession::operator=(EditorDomainSession&& other) noexcept -> EditorDomainSession& {
    if (this != &other) {
        Shutdown();
        impl_ = std::move(other.impl_);
    }
    return *this;
}

auto EditorDomainSession::Initialize(app::EngineContext& engine,
                                     app::StartupGateWriter* startupGates) -> Result<void> {
    if (impl_ && impl_->initialized) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorDomainSession is already initialized",
                                 ErrorSubsystem::Editor);
    }
    if (engine.sceneWorld == nullptr || engine.assetRegistry == nullptr ||
        engine.resourceRegistry == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorDomainSession requires SceneWorld, AssetRegistry, and ResourceRegistry",
            ErrorSubsystem::Editor);
    }

    auto next = std::make_unique<Impl>();
    next->sceneWorld = engine.sceneWorld;
    next->assets = engine.assetRegistry;
    next->resources = engine.resourceRegistry;

    DUCT_TRY(BeginStartupGate(startupGates, EditorInitializeDocumentServicesGate()));
    DUCT_TRY_ASSIGN(next->editorBoxMesh,
                    resource::LoadResourceNow<resource::MeshResource>(
                        *next->resources, *next->assets,
                        resource::ResourceLoadRequest::For<resource::MeshResource>(
                            scene_renderer::kEditorBoxMeshAssetId)));
    DUCT_TRY_ASSIGN(next->editorBoxMaterial,
                    resource::LoadResourceNow<resource::MaterialResource>(
                        *next->resources, *next->assets,
                        resource::ResourceLoadRequest::For<resource::MaterialResource>(
                            scene_renderer::kEditorBoxMaterialAssetId)));
    DUCT_TRY_ASSIGN(auto reflection, editor_framework::EditorReflectionContext::Create());
    next->reflection.emplace(std::move(reflection));
    next->sceneSerializer.emplace(next->reflection->Types());
    DUCT_TRY(CompleteStartupGate(startupGates));

    DUCT_TRY(next->sceneWorld->InitializeSnapshotCodecs());
    DUCT_TRY(camera::RegisterCameraSceneSnapshot(*next->sceneWorld));

    DUCT_TRY(BeginStartupGate(startupGates, EditorOpenStartupSceneGate()));
    DUCT_TRY_ASSIGN(auto startupReport,
                    OpenEditorStartupScene(engine, *next->sceneSerializer, next->binding));
    LogSceneLoadReport(startupReport);
    if (startupGates != nullptr && engine.project != nullptr && next->binding.requiresInitialSave) {
        const Error diagnostic(ErrorCode::FileNotFound,
                               "Configured startup scene is missing; created an unsaved scene",
                               ErrorSubsystem::Editor);
        DUCT_TRY(startupGates->RecoverGate(diagnostic));
    } else {
        DUCT_TRY(CompleteStartupGate(startupGates));
    }

    DUCT_TRY(BeginStartupGate(startupGates, EditorInitializeWorkspaceModelGate()));
    if (engine.project != nullptr) {
        next->projectSession.project = *engine.project;
        if (engine.jobSystem == nullptr) {
            return Result<void>::Err(ErrorCode::NotInitialized,
                                     "Project asset queries require the application JobSystem",
                                     ErrorSubsystem::Editor);
        }
        auto opened = next->projectAssets.Open(*engine.project, *engine.jobSystem,
                                               engine.assetRegistry, engine.vfs,
                                               &next->documentRegistry);
        if (opened.IsOk()) {
            opened = next->projectAssets.CompleteInitialQuery();
        }
        if (opened.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, opened.GetError());
        }
        auto userProjectConfig = ResolveEditorUserProjectConfigDir(engine.project->id);
        if (userProjectConfig.IsOk()) {
            next->projectSession.userProjectConfigDir = std::move(userProjectConfig).Unwrap();
            DUCT_TRY_ASSIGN(next->projectSession.userWorkspacePath,
                            ResolveEditorUserProjectWorkspacePath(engine.project->id));
            next->projectSession.userKeymapPath =
                next->projectSession.userProjectConfigDir / "keymap.json";
        } else {
            DUCT_LOG_INFO(kLogCategory, "No user-config path for project editor state (%s)",
                          std::string(userProjectConfig.GetError().Message()).c_str());
        }
    }

    EditorSceneDocumentSource sceneSource =
        EditorSceneDocumentSource::Unsaved("Untitled.ductscene");
    std::optional<std::filesystem::path> projectContentRoot;
    bool requiresInitialSave = true;
    if (engine.project != nullptr) {
        if (next->binding.scenePath.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorDomainSession project scene path is empty",
                                     ErrorSubsystem::Editor);
        }
        sceneSource = EditorSceneDocumentSource::ProjectSceneFile(next->binding.scenePath,
                                                                  engine.project->defaultScene);
        projectContentRoot = engine.project->contentRoot;
        requiresInitialSave = next->binding.requiresInitialSave;
    }

    const std::uint64_t transientHandle = sceneSource.kind == EditorSceneDocumentSourceKind::Unsaved
                                              ? next->nextTransientDocumentHandle++
                                              : 0;
    DUCT_TRY_ASSIGN(auto document,
                    EditorSceneDocument::Create(
                        std::move(sceneSource), *engine.sceneWorld, *next->sceneSerializer,
                        next->editContext.commandStack, std::move(projectContentRoot),
                        transientHandle, requiresInitialSave,
                        engine.project ? std::optional{engine.project->projectRoot} : std::nullopt,
                        &next->projectAssets));
    DUCT_TRY_ASSIGN(auto documentId, next->documentRegistry.Register(std::move(document)));
    next->documentRegistry.SetActiveDocument(documentId);

    next->sceneEdit.emplace(next->editContext, next->sceneInteraction, next->sceneSelection);
    DUCT_TRY(next->documentController.Initialize(EditorDocumentControllerDesc{
        .documents = &next->documentRegistry,
        .editContext = &next->editContext,
        .serializer = &*next->sceneSerializer,
        .binding = &next->binding,
        .projectSession = &next->projectSession,
        .sceneEdit = &*next->sceneEdit,
        .projectAssets = &next->projectAssets,
    }));

    next->bindingRegistry.emplace(next->actionRegistry);
    DUCT_TRY(editor_framework::RegisterBuiltinActionsAndBindings(next->actionRegistry,
                                                                 *next->bindingRegistry));
    next->inputSystem.emplace(next->actionRegistry, *next->bindingRegistry);
    DUCT_TRY_ASSIGN(next->navIds, editor_framework::ResolveViewportNavIds(next->actionRegistry));
    DUCT_TRY(RegisterDefaultTools(next->toolManager));

    next->sceneEdit->SetToolManager(&next->toolManager);

    DUCT_TRY(next->commandRouter.Initialize(EditorCommandRouterDesc{
        .commands = &next->commandRegistry,
        .editContext = &next->editContext,
        .documents = &next->documentController,
        .tools = &next->toolManager,
        .sceneEdit = &*next->sceneEdit,
    }));
    DUCT_TRY(next->commandRouter.RegisterBuiltinCommands());
    DUCT_TRY(ValidateTriggerDispatchClosure(next->actionRegistry, *next->bindingRegistry,
                                            next->commandRouter));
    DUCT_TRY(CompleteStartupGate(startupGates));

    next->initialized = true;
    impl_ = std::move(next);
    return Validate();
}

auto EditorDomainSession::Validate() const -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorDomainSession is not initialized", ErrorSubsystem::Editor);
    }
    if (impl_->sceneWorld == nullptr || impl_->assets == nullptr || impl_->resources == nullptr ||
        !impl_->resources->IsValid(impl_->editorBoxMesh) ||
        !impl_->resources->IsValid(impl_->editorBoxMaterial) || !impl_->reflection.has_value() ||
        !impl_->sceneSerializer.has_value() || !impl_->bindingRegistry.has_value() ||
        !impl_->inputSystem.has_value() || impl_->documentRegistry.DocumentCount() != 1 ||
        impl_->documentRegistry.GetActiveDocument() == nullptr ||
        impl_->toolManager.ActiveToolName().empty() || !impl_->sceneEdit.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorDomainSession required services are incomplete",
                                 ErrorSubsystem::Editor);
    }
    if (impl_->editContext.sceneWorld != nullptr &&
        impl_->editContext.sceneWorld != impl_->sceneWorld) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorDomainSession bound a foreign SceneWorld",
                                 ErrorSubsystem::Editor);
    }

    const auto& selection = impl_->editContext.selection;
    if (selection.primary.has_value() != !selection.selected.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorDomainSession selection has no consistent primary",
                                 ErrorSubsystem::Editor);
    }
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> selectedIds;
    bool primaryFound = !selection.primary.has_value();
    for (const auto entity : selection.selected) {
        const auto sceneId = impl_->sceneWorld->GetSceneId(entity);
        if (!sceneId.has_value() || !selectedIds.insert(*sceneId).second) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "EditorDomainSession selection contains stale or duplicate entities",
                ErrorSubsystem::Editor);
        }
        primaryFound = primaryFound || entity == *selection.primary;
    }
    if (!primaryFound) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorDomainSession primary selection is not selected",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

void EditorDomainSession::Shutdown() noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->sceneEdit.has_value()) {
        auto cancelled =
            impl_->sceneEdit->CancelActive(EditorInteractionCancelReason::FrameAborted);
        if (cancelled.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "Failed to cancel scene edit session: %s",
                           std::string(cancelled.GetError().Message()).c_str());
        }
    }
    impl_->projectAssets.Close();
    impl_->editContext.sceneWorld = nullptr;
    impl_->frameActive = false;
    impl_->inputSystem.reset();
    impl_->bindingRegistry.reset();
    impl_->reflection.reset();
    impl_->sceneSerializer.reset();
    impl_->initialized = false;
    impl_.reset();
}

auto EditorDomainSession::BeginFrame(scene::SceneWorld& sceneWorld) -> Result<std::uint64_t> {
    DUCT_TRY(Validate());
    if (impl_->frameActive || &sceneWorld != impl_->sceneWorld ||
        impl_->frameSerial == std::numeric_limits<std::uint64_t>::max()) {
        return Result<std::uint64_t>::Err(
            ErrorCode::InvalidState,
            "EditorDomainSession cannot begin this frame or exhausted frame serials",
            ErrorSubsystem::Editor);
    }
    auto assets = impl_->projectAssets.Poll();
    if (assets.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, assets.GetError());
    }
    auto synced = impl_->documentController.SyncBindingFromActiveDocument(&sceneWorld);
    if (synced.IsErr()) {
        return Result<std::uint64_t>::Err(std::move(synced).TakeError());
    }
    ++impl_->frameSerial;
    impl_->frameActive = true;
    impl_->editContext.sceneWorld = &sceneWorld;
    impl_->documentController.SetFrameSerial(impl_->frameSerial);
    impl_->frameActionStates.clear();
    impl_->sceneEdit->SetActiveDocument(impl_->documentRegistry.GetActiveDocument());
    DUCT_TRY(impl_->sceneEdit->BeginFrame());
    return Result<std::uint64_t>::Ok(impl_->frameSerial);
}

auto EditorDomainSession::EndFrame() -> Result<void> {
    if (!impl_ || !impl_->frameActive) {
        return Result<void>::Err(ErrorCode::InvalidState, "EditorDomainSession has no active frame",
                                 ErrorSubsystem::Editor);
    }
    auto ended = impl_->sceneEdit->EndFrame();
    impl_->editContext.sceneWorld = nullptr;
    impl_->frameActive = false;
    return ended;
}

auto EditorDomainSession::AbortFrame() -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorDomainSession is not initialized", ErrorSubsystem::Editor);
    }
    Result<void> aborted = Result<void>::Ok();
    if (impl_->sceneEdit.has_value()) {
        aborted = impl_->sceneEdit->AbortFrame(EditorInteractionCancelReason::FrameAborted);
    }
    impl_->frameActionStates.clear();
    impl_->editContext.sceneWorld = nullptr;
    impl_->frameActive = false;
    return aborted;
}

auto EditorDomainSession::FrameSerial() const noexcept -> std::uint64_t {
    return impl_ ? impl_->frameSerial : 0;
}

auto EditorDomainSession::IsFrameActive() const noexcept -> bool {
    return impl_ && impl_->frameActive;
}

auto EditorDomainSession::ResolveEditorInput(const platform::Input& input,
                                             const EditorInputOwnershipFacts& ownership,
                                             bool viewportHovered, bool imguiWantsTextInput)
    -> Result<void> {
    if (!impl_ || !impl_->frameActive || !impl_->inputSystem.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor input resolve requires an active domain frame",
                                 ErrorSubsystem::Editor);
    }
    impl_->navigationCaptured = ownership.navigationCaptured;
    const auto contexts = ActiveEditorInputContexts(ownership);
    DUCT_TRY_ASSIGN(impl_->frameActionStates,
                    impl_->inputSystem->ResolveFrame(editor_framework::EditorInputFrameDesc{
                        .input = input,
                        .activeContexts = contexts,
                        .viewportHovered = viewportHovered,
                        .imguiWantsTextInput = imguiWantsTextInput,
                    }));

    return Result<void>::Ok();
}

auto EditorDomainSession::TickViewportNavigation(const platform::Input& input, float deltaSeconds)
    -> Result<void> {
    if (!impl_ || !impl_->frameActive || !impl_->inputSystem.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Viewport navigation requires an active domain frame",
                                 ErrorSubsystem::Editor);
    }
    const auto [mouseDx, mouseDy] = input.GetMouseDelta();
    impl_->navTool.Tick(
        editor_framework::ViewportNavFrameDesc{
            .ids = &impl_->navIds,
            .actionStates = impl_->frameActionStates,
            .mouseDeltaX = mouseDx,
            .mouseDeltaY = mouseDy,
            .deltaTimeSeconds = deltaSeconds,
        },
        impl_->viewportController.Camera(), impl_->cameraTuning);
    return Result<void>::Ok();
}

auto EditorDomainSession::DrawViewportOverlay(
    dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
    const editor_widgets::EditorViewportRect& viewportRect, float dpiScale, float deltaSeconds,
    EditorGizmoOwnerFacts ownerFacts) -> Result<void> {
    if (!impl_ || !impl_->frameActive) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Viewport overlay requires an active domain frame",
                                 ErrorSubsystem::Editor);
    }
    if (viewportRect.width <= 0.0F || viewportRect.height <= 0.0F) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto renderSize, EditorViewportController::MakeRenderSize(
                                         viewportRect.width, viewportRect.height, dpiScale));
    DUCT_TRY_ASSIGN(auto view, impl_->viewportController.BuildCameraView(renderSize));
    EditorToolFrameDesc desc{};
    desc.editContext = &impl_->editContext;
    desc.viewportRect = &viewportRect;
    desc.viewMatrix = &view.viewMatrix.m[0][0];
    desc.projMatrix = &view.projectionMatrix.m[0][0];
    desc.canvas = &canvas;
    desc.dguiContext = &dguiContext;
    desc.deltaTimeSeconds = deltaSeconds;
    ownerFacts.navigationCaptured = impl_->navigationCaptured;
    desc.activationAllowed =
        ResolveEditorGizmoActivationAllowed({.paneAllowsActivation = ownerFacts.activationAllowed,
                                             .navigationCaptured = ownerFacts.navigationCaptured});
    DUCT_TRY(impl_->toolManager.Tick(desc));
    impl_->sceneEdit->SetActiveDocument(impl_->documentRegistry.GetActiveDocument());
    return impl_->sceneEdit->ObserveGizmo(impl_->toolManager.LastGizmoObservation(), ownerFacts);
}

auto EditorDomainSession::ApplyViewportPointerSelection(
    const EditorViewportPointerSelectionRequest& request) -> Result<void> {
    if (!impl_ || !impl_->frameActive) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Viewport picking requires an active domain frame",
                                 ErrorSubsystem::Editor);
    }

    const std::string_view toolName = impl_->toolManager.ActiveToolName();
    const bool pointerInImage =
        std::isfinite(request.input.pointerPosition.x) &&
        std::isfinite(request.input.pointerPosition.y) && std::isfinite(request.imageRect.min.x) &&
        std::isfinite(request.imageRect.min.y) && std::isfinite(request.imageRect.max.x) &&
        std::isfinite(request.imageRect.max.y) &&
        request.input.pointerPosition.x >= request.imageRect.min.x &&
        request.input.pointerPosition.x < request.imageRect.max.x &&
        request.input.pointerPosition.y >= request.imageRect.min.y &&
        request.input.pointerPosition.y < request.imageRect.max.y;
    const EditorViewportLmbFacts facts{
        .interactionEnabled = request.interactionEnabled,
        .gizmoUsing = request.gizmoClaim.pointerActive || impl_->sceneEdit->HasActiveInteraction(),
        .gizmoHovered = request.gizmoClaim.pointerHovered,
        .chromeClaimed = request.chromeClaimed,
        .navigationCaptured = impl_->navigationCaptured,
        .createToolActive = EditorViewportToolPlacesOnClick(toolName),
        .pickToolActive = EditorViewportToolPicksOnClick(toolName),
        .scenePreviewAvailable = request.scenePreviewAvailable,
        .primaryPointerPressed = request.input.primaryPointerPressed,
        .pointerInImage = pointerInImage,
    };
    const auto owner = ResolveEditorViewportLmbOwner(facts);
    if (owner != EditorViewportLmbOwner::Picker && owner != EditorViewportLmbOwner::Create) {
        return Result<void>::Ok();
    }
    if (impl_->sceneWorld == nullptr || impl_->assets == nullptr || impl_->resources == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Viewport picking requires SceneWorld and resource registries",
                                 ErrorSubsystem::Editor);
    }

    const float logicalWidth = request.imageRect.Width();
    const float logicalHeight = request.imageRect.Height();
    DUCT_TRY_ASSIGN(auto renderSize, EditorViewportController::MakeRenderSize(
                                         logicalWidth, logicalHeight, request.dpiScale));
    DUCT_TRY_ASSIGN(auto view, impl_->viewportController.BuildCameraView(renderSize));
    auto inverseViewProjection = view.viewProjectionMatrix.TryInverse();
    if (inverseViewProjection.IsErr()) {
        return Result<void>::Err(std::move(inverseViewProjection)
                                     .TakeError()
                                     .WithContext("Viewport pick inverse view-projection"));
    }

    const float scaleX = static_cast<float>(renderSize.width) / logicalWidth;
    const float scaleY = static_cast<float>(renderSize.height) / logicalHeight;
    const EditorViewportPickRequest pickRequest{
        .pointerScreen =
            {
                .x = (request.input.pointerPosition.x - request.imageRect.min.x) * scaleX,
                .y = (request.input.pointerPosition.y - request.imageRect.min.y) * scaleY,
            },
        .imageRect =
            {
                .min = {},
                .max = {.x = static_cast<float>(renderSize.width),
                        .y = static_cast<float>(renderSize.height)},
            },
        .inverseViewProjection = std::move(inverseViewProjection).Unwrap(),
    };
    if (owner == EditorViewportLmbOwner::Create) {
        if (!impl_->resources->IsValid(impl_->editorBoxMesh) ||
            !impl_->resources->IsValid(impl_->editorBoxMaterial)) {
            return Result<void>::Err(ErrorCode::ResourceNotLoaded,
                                     "Editor Box resources are not ready", ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto ray, math::TryBuildPickingRay(pickRequest.pointerScreen.x,
                                                           pickRequest.pointerScreen.y,
                                                           pickRequest.inverseViewProjection,
                                                           pickRequest.imageRect.Width(),
                                                           pickRequest.imageRect.Height()));
        constexpr math::Plane kConstructionPlane{.normal = {0.0F, 1.0F, 0.0F}, .distance = 0.0F};
        float hitDistance = 0.0F;
        if (!math::IntersectRayPlane(ray, kConstructionPlane, hitDistance) ||
            !std::isfinite(hitDistance)) {
            return Result<void>::Ok();
        }
        const math::float3 worldPosition = ray.origin + ray.direction * hitDistance;
        if (!math::IsFinite(worldPosition)) {
            return Result<void>::Ok();
        }
        return impl_->sceneEdit->PlaceBox(
            EditorBoxPlacementRequest{.worldPosition = worldPosition});
    }

    DUCT_TRY_ASSIGN(auto picked, impl_->viewportPicker.Pick(pickRequest, *impl_->sceneWorld,
                                                            *impl_->assets, *impl_->resources));
    if (picked.unresolvedMesh.has_value()) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, *picked.unresolvedMesh);
    }

    std::optional<core::SceneEntityId> target;
    if (picked.hit.has_value()) {
        target = picked.hit->entityId;
    }
    return impl_->sceneEdit->RequestSelection(EditorSelectionRequest{
        .source = EditorSelectionSource::Viewport,
        .target = target,
    });
}

auto EditorDomainSession::PlaceAsset(const EditorAssetDragPayload& payload,
                                     math::float3 worldPosition) -> Result<void> {
    if (!impl_ || !impl_->frameActive || !impl_->resources || impl_->navigationCaptured ||
        impl_->sceneEdit->HasActiveInteraction() || !math::IsFinite(worldPosition))
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Asset placement requires an active, idle Scene frame and finite position",
            ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(auto assets,
                    impl_->projectAssets.PrepareMeshPlacement(payload, *impl_->resources));
    return impl_->sceneEdit->PlaceMesh(
        {worldPosition, assets.meshId, assets.materialId, std::move(assets.name)});
}

auto EditorDomainSession::PlaceAssetAtViewport(const EditorDropAssetIntoSceneIntent& drop)
    -> Result<void> {
    if (!impl_ || !impl_->frameActive || !dgui::IsFiniteNonEmptyRect(drop.imageRect) ||
        !std::isfinite(drop.pointerPosition.x) || !std::isfinite(drop.pointerPosition.y) ||
        drop.pointerPosition.x < drop.imageRect.min.x ||
        drop.pointerPosition.x >= drop.imageRect.max.x ||
        drop.pointerPosition.y < drop.imageRect.min.y ||
        drop.pointerPosition.y >= drop.imageRect.max.y)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset drop is outside the active viewport",
                                 ErrorSubsystem::Editor);
    DUCT_TRY_ASSIGN(auto size, EditorViewportController::MakeRenderSize(
                                   drop.imageRect.Width(), drop.imageRect.Height(), drop.dpiScale));
    DUCT_TRY_ASSIGN(auto view, impl_->viewportController.BuildCameraView(size));
    DUCT_TRY_ASSIGN(auto inverse, view.viewProjectionMatrix.TryInverse());
    DUCT_TRY_ASSIGN(auto ray,
                    math::TryBuildPickingRay(
                        (drop.pointerPosition.x - drop.imageRect.min.x) *
                            static_cast<float>(size.width) / drop.imageRect.Width(),
                        (drop.pointerPosition.y - drop.imageRect.min.y) *
                            static_cast<float>(size.height) / drop.imageRect.Height(),
                        inverse, static_cast<float>(size.width), static_cast<float>(size.height)));
    constexpr math::Plane constructionPlane{.normal = {0.0F, 1.0F, 0.0F}, .distance = 0.0F};
    float distance = 0.0F;
    if (!math::IntersectRayPlane(ray, constructionPlane, distance) || !std::isfinite(distance))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset drop ray does not intersect the construction plane",
                                 ErrorSubsystem::Editor);
    return PlaceAsset(drop.payload, ray.origin + ray.direction * distance);
}

auto EditorDomainSession::Reflection() noexcept -> editor_framework::EditorReflectionContext* {
    return impl_ && impl_->reflection ? &*impl_->reflection : nullptr;
}
auto EditorDomainSession::Reflection() const noexcept
    -> const editor_framework::EditorReflectionContext* {
    return impl_ && impl_->reflection ? &*impl_->reflection : nullptr;
}
auto EditorDomainSession::EditContext() noexcept -> editor_framework::EditContext& {
    return impl_->editContext;
}
auto EditorDomainSession::EditContext() const noexcept -> const editor_framework::EditContext& {
    return impl_->editContext;
}
auto EditorDomainSession::Documents() noexcept -> editor_framework::EditorDocumentRegistry& {
    return impl_->documentRegistry;
}
auto EditorDomainSession::Documents() const noexcept
    -> const editor_framework::EditorDocumentRegistry& {
    return impl_->documentRegistry;
}
auto EditorDomainSession::DocumentController() noexcept -> EditorDocumentController& {
    return impl_->documentController;
}
auto EditorDomainSession::DocumentController() const noexcept -> const EditorDocumentController& {
    return impl_->documentController;
}
auto EditorDomainSession::ProjectAssets() noexcept -> EditorProjectAssets& {
    return impl_->projectAssets;
}
auto EditorDomainSession::ProjectAssets() const noexcept -> const EditorProjectAssets& {
    return impl_->projectAssets;
}

auto EditorDomainSession::ProjectSession() noexcept -> EditorProjectSession& {
    return impl_->projectSession;
}
auto EditorDomainSession::ProjectSession() const noexcept -> const EditorProjectSession& {
    return impl_->projectSession;
}
auto EditorDomainSession::SceneBinding() noexcept -> EditorSceneBinding& {
    return impl_->binding;
}
auto EditorDomainSession::SceneBinding() const noexcept -> const EditorSceneBinding& {
    return impl_->binding;
}
auto EditorDomainSession::CommandRouter() noexcept -> EditorCommandRouter& {
    return impl_->commandRouter;
}
auto EditorDomainSession::Actions() const noexcept
    -> const editor_framework::EditorActionRegistry& {
    return impl_->actionRegistry;
}
auto EditorDomainSession::InputSystem() noexcept -> editor_framework::EditorInputSystem* {
    return impl_ && impl_->inputSystem ? &*impl_->inputSystem : nullptr;
}
auto EditorDomainSession::Tools() noexcept -> EditorToolManager& {
    return impl_->toolManager;
}
auto EditorDomainSession::Tools() const noexcept -> const EditorToolManager& {
    return impl_->toolManager;
}
auto EditorDomainSession::SceneEdit() noexcept -> EditorSceneEditCoordinator& {
    return *impl_->sceneEdit;
}
auto EditorDomainSession::SceneEdit() const noexcept -> const EditorSceneEditCoordinator& {
    return *impl_->sceneEdit;
}
auto EditorDomainSession::Viewport() noexcept -> EditorViewportController& {
    return impl_->viewportController;
}
auto EditorDomainSession::Viewport() const noexcept -> const EditorViewportController& {
    return impl_->viewportController;
}
auto EditorDomainSession::CameraTuning() noexcept -> EditorViewportCameraTuning& {
    return impl_->cameraTuning;
}
auto EditorDomainSession::CameraTuning() const noexcept -> const EditorViewportCameraTuning& {
    return impl_->cameraTuning;
}
auto EditorDomainSession::SceneWorld() noexcept -> scene::SceneWorld* {
    return impl_ ? impl_->sceneWorld : nullptr;
}
auto EditorDomainSession::SceneWorld() const noexcept -> const scene::SceneWorld* {
    return impl_ ? impl_->sceneWorld : nullptr;
}

} // namespace duct::editor
