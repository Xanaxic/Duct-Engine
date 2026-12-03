#include "editor_domain_session.h"

#include "editor-app/app/product/editor_product_settings.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor_lighting_bake.h"
#include "editor_lightmap_bake.h"
#include "editor_project_assets.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/render_reflection_probes.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/systems/compute_world_transforms.h"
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
#include "engine/camera/camera_system.h"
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
#include <span>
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

[[nodiscard]] auto RegisterDefaultTools(ToolManager& manager) -> Result<void> {
    DUCT_TRY(manager.Register(std::make_unique<SelectTool>()));
    DUCT_TRY(manager.Register(std::make_unique<CreateTool>()));
    DUCT_TRY(manager.Register(std::make_unique<TranslateTool>()));
    DUCT_TRY(manager.Register(std::make_unique<RotateTool>()));
    DUCT_TRY(manager.Register(std::make_unique<ScaleTool>()));
    return manager.Activate("select");
}

[[nodiscard]] auto ValidateTriggerCommandRoutes(const editor_framework::ActionRegistry& actions,
                                                const editor_framework::BindingRegistry& bindings,
                                                const CommandRouter& commands) -> Result<void> {
    std::vector<editor_framework::ActionId> boundActions;
    bindings.ForEachBinding(
        [&](editor_framework::ActionId action, editor_framework::InputContext,
            const editor_framework::InputChord&) { boundActions.push_back(action); });

    for (const auto action : boundActions) {
        DUCT_TRY_ASSIGN(const auto descriptor, actions.Get(action));
        if (descriptor.kind != editor_framework::ActionKind::Trigger) {
            continue;
        }
        if (ResolveActionHandler(descriptor.stableName) != ActionHandler::Command) {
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
// LoadReport surfaces it at least once.
void LogSceneLoadReport(const scene::LoadReport& report) {
    if (report.migratedIrradianceVolumes != 0)
        DUCT_LOG_INFO(kLogCategory,
                      "Migrated %u irradiance volume record(s) in memory; save to persist",
                      report.migratedIrradianceVolumes);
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

struct DomainSession::Impl {

    ~Impl() {
        if (resources != nullptr) {
            if (resources->IsValid(editorBoxMaterial)) {
                (void)resources->Unload(editorBoxMaterial);
            }
            if (resources->IsValid(editorBoxMesh)) {
                (void)resources->Unload(editorBoxMesh);
            }
        }
        placementLease.Release();
    }

    bool initialized = false;
    bool frameActive = false;
    std::uint64_t frameSerial = 0;
    scene::World* sceneWorld = nullptr;
    const scene::World* frameWorld = nullptr;
    app::IApplicationControl* applicationControl = nullptr;
    std::shared_ptr<const app::StartupTransaction> startupTransaction;
    PlayMode playMode = PlayMode::Edit;
    std::optional<PlayMode> pendingPlayMode;
    std::optional<Error> playSessionError;
    std::string_view playSessionErrorTitle;

    std::optional<editor_framework::ReflectionContext> reflection;
    std::optional<scene::Serializer> sceneSerializer;
    editor_framework::EditContext editContext{};
    ::duct::editor::SceneBinding binding{};

    ::duct::editor::ProjectSession projectSession{};
    ::duct::editor::ProjectAssets projectAssets{};
    editor_framework::DocumentRegistry documentRegistry{};
    ::duct::editor::DocumentController documentController{};
    std::uint64_t nextTransientDocumentHandle = 1;

    editor_framework::ActionRegistry actionRegistry{};
    std::optional<editor_framework::BindingRegistry> bindingRegistry;
    std::optional<editor_framework::InputSystem> inputSystem;
    std::vector<editor_framework::ActionState> frameActionStates;
    std::size_t navigationSlot = 0;
    editor_framework::CommandRegistry commandRegistry{};
    ::duct::editor::CommandRouter commandRouter{};
    editor_framework::ViewportNavIds navIds{};
    std::array<editor_framework::ViewportNavigationTool, kViewportSlotCount> navTools{};
    std::optional<ViewportCameraState> playSpectatorCamera;
    editor_framework::ViewportNavigationTool spectatorNav;
    ToolManager toolManager{};
    SceneInteractionSession sceneInteraction{};
    SelectionController sceneSelection{};
    std::optional<SceneEditCoordinator> sceneEdit;
    ViewportCameraTuning cameraTuning{};
    ViewportController viewportController{};
    ViewportPicker viewportPicker{};
    resource::AssetRegistry* assets = nullptr;
    resource::Registry* resources = nullptr;
    resource::Handle<resource::MeshResource> editorBoxMesh{};
    resource::Handle<resource::MaterialResource> editorBoxMaterial{};
    ResourceLease placementLease{};
    std::uint64_t adoptedAssetRevision = 0;
    bool navigationCaptured = false;
    std::unique_ptr<LightingBake> lighting;
};

DomainSession::DomainSession() noexcept = default;
DomainSession::~DomainSession() {
    Shutdown();
}
auto DomainSession::Initialize(app::EngineContext& engine, app::StartupGateWriter* startupGates)
    -> Result<void> {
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

    DUCT_TRY(BeginStartupGate(startupGates, InitializeDocumentServicesGate()));
    DUCT_TRY_ASSIGN(next->editorBoxMesh, resource::LoadResourceNow<resource::MeshResource>(
                                             *next->resources, *next->assets,
                                             resource::LoadRequest::For<resource::MeshResource>(
                                                 scene_renderer::kEditorBoxMeshAssetId)));
    DUCT_TRY_ASSIGN(next->editorBoxMaterial,
                    resource::LoadResourceNow<resource::MaterialResource>(
                        *next->resources, *next->assets,
                        resource::LoadRequest::For<resource::MaterialResource>(
                            scene_renderer::kEditorBoxMaterialAssetId)));
    DUCT_TRY_ASSIGN(auto reflection, editor_framework::ReflectionContext::Create());
    next->reflection.emplace(std::move(reflection));
    next->sceneSerializer.emplace(next->reflection->Types());
    DUCT_TRY(CompleteStartupGate(startupGates));

    DUCT_TRY(next->sceneWorld->InitializeSnapshotCodecs());
    DUCT_TRY(camera::RegisterSceneSnapshot(*next->sceneWorld));

    DUCT_TRY(BeginStartupGate(startupGates, OpenStartupSceneGate()));
    DUCT_TRY_ASSIGN(auto startupReport,
                    OpenStartupScene(engine, *next->sceneSerializer, next->binding));
    LogSceneLoadReport(startupReport);
    if (startupGates != nullptr && engine.project != nullptr && next->binding.requiresInitialSave) {
        const Error diagnostic(ErrorCode::FileNotFound,
                               "Configured startup scene is missing; created an unsaved scene",
                               ErrorSubsystem::Editor);
        DUCT_TRY(startupGates->RecoverGate(diagnostic));
    } else {
        DUCT_TRY(CompleteStartupGate(startupGates));
    }

    DUCT_TRY(BeginStartupGate(startupGates, InitializeWorkspaceModelGate()));
    if (engine.project != nullptr) {
        next->projectSession.project = *engine.project;
        if (engine.jobSystem == nullptr) {
            return Result<void>::Err(ErrorCode::NotInitialized,
                                     "Project asset queries require the application JobSystem",
                                     ErrorSubsystem::Editor);
        }
        auto opened =
            next->projectAssets.Open(*engine.project, *engine.jobSystem, engine.assetRegistry,
                                     engine.vfs, &next->documentRegistry);
        if (opened.IsOk()) {
            opened = next->projectAssets.CompleteInitialQuery();
        }
        if (opened.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, opened.GetError());
        }
        auto userProjectConfig = ResolveUserProjectConfigDir(engine.project->id);
        if (userProjectConfig.IsOk()) {
            next->projectSession.userProjectConfigDir = std::move(userProjectConfig).Unwrap();
            DUCT_TRY_ASSIGN(next->projectSession.userWorkspacePath,
                            ResolveUserProjectWorkspacePath(engine.project->id));
            next->projectSession.userKeymapPath =
                next->projectSession.userProjectConfigDir / "keymap.json";
        } else {
            DUCT_LOG_INFO(kLogCategory, "No user-config path for project editor state (%s)",
                          std::string(userProjectConfig.GetError().Message()).c_str());
        }
    }

    SceneDocumentSource sceneSource = SceneDocumentSource::Unsaved("Untitled.ductscene");
    std::optional<std::filesystem::path> projectContentRoot;
    bool requiresInitialSave = true;
    if (engine.project != nullptr) {
        if (next->binding.scenePath.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "EditorDomainSession project scene path is empty",
                                     ErrorSubsystem::Editor);
        }
        sceneSource = SceneDocumentSource::ProjectSceneFile(next->binding.scenePath,
                                                            engine.project->defaultScene);
        projectContentRoot = engine.project->contentRoot;
        requiresInitialSave = next->binding.requiresInitialSave;
    }

    const std::uint64_t transientHandle = sceneSource.kind == SceneDocumentSourceKind::Unsaved
                                              ? next->nextTransientDocumentHandle++
                                              : 0;
    DUCT_TRY_ASSIGN(auto document,
                    SceneDocument::Create(
                        std::move(sceneSource), *engine.sceneWorld, *next->sceneSerializer,
                        next->editContext.commandStack, std::move(projectContentRoot),
                        transientHandle,
                        requiresInitialSave || startupReport.migratedIrradianceVolumes != 0,
                        engine.project ? std::optional{engine.project->projectRoot} : std::nullopt,
                        &next->projectAssets));
    DUCT_TRY_ASSIGN(auto documentId, next->documentRegistry.Register(std::move(document)));
    next->documentRegistry.SetActiveDocument(documentId);

    next->sceneEdit.emplace(next->editContext, next->sceneInteraction, next->sceneSelection);
    const auto fallback = ViewportController::BuildPreviewEnvironmentOverride();
    DUCT_TRY(next->documentController.Initialize(DocumentControllerDesc{
        .documents = &next->documentRegistry,
        .editContext = &next->editContext,
        .serializer = &*next->sceneSerializer,
        .binding = &next->binding,
        .projectSession = &next->projectSession,
        .sceneEdit = &*next->sceneEdit,
        .projectAssets = &next->projectAssets,
        .resources = next->resources,
        .assets = next->assets,
        .lightingEnvironmentFallback =
            scene_renderer::RenderSceneEnvironmentFallback{.environmentAssetId =
                                                               fallback.environmentAssetId,
                                                           .drawSkybox = fallback.drawSkybox},
    }));
    next->documentController.AcquireSceneResources(*next->sceneWorld);

    next->bindingRegistry.emplace(next->actionRegistry);
    DUCT_TRY(editor_framework::RegisterBuiltinActionsAndBindings(next->actionRegistry,
                                                                 *next->bindingRegistry));
    DUCT_TRY_ASSIGN([[maybe_unused]] auto releaseInputAction,
                    next->actionRegistry.Register({.stableName = kReleaseGameInputAction,
                                                   .displayName = "Release game input"}));
    DUCT_TRY(next->bindingRegistry->Bind(
        {.actionName = kReleaseGameInputAction,
         .context = editor_framework::InputContext::Viewport,
         .chord = {.key = platform::KeyCode::F1,
                   .modifiers = editor_framework::ModifierFlag::Shift}}));
    for (const auto& binding :
         std::array{editor_framework::ActionDesc{.stableName = kStartPlaySessionAction,
                                                 .displayName = "Play in Active Viewport"},
                    editor_framework::ActionDesc{.stableName = kStartSimulateSessionAction,
                                                 .displayName = "Simulate"}}) {
        DUCT_TRY_ASSIGN([[maybe_unused]] auto action, next->actionRegistry.Register(binding));
    }
    DUCT_TRY(
        next->bindingRegistry->Bind({.actionName = kStartSimulateSessionAction,
                                     .context = editor_framework::InputContext::Global,
                                     .chord = {.key = platform::KeyCode::S,
                                               .modifiers = editor_framework::ModifierFlag::Alt}}));
    DUCT_TRY(
        next->bindingRegistry->Bind({.actionName = kStartPlaySessionAction,
                                     .context = editor_framework::InputContext::Global,
                                     .chord = {.key = platform::KeyCode::G,
                                               .modifiers = editor_framework::ModifierFlag::Alt}}));
    DUCT_TRY_ASSIGN([[maybe_unused]] const auto preferencesAction,
                    next->actionRegistry.Register(
                        {.stableName = kOpenPreferencesAction, .displayName = "Preferences"}));
    DUCT_TRY(next->bindingRegistry->Bind(
        {.actionName = kOpenPreferencesAction,
         .context = editor_framework::InputContext::Global,
         .chord = {.key = platform::KeyCode::Comma,
                   .modifiers = editor_framework::ModifierFlag::Ctrl}}));
    next->inputSystem.emplace(next->actionRegistry, *next->bindingRegistry);
    DUCT_TRY_ASSIGN(next->navIds, editor_framework::ResolveViewportNavIds(next->actionRegistry));
    DUCT_TRY(RegisterDefaultTools(next->toolManager));

    next->sceneEdit->SetToolManager(&next->toolManager);

    DUCT_TRY(next->commandRouter.Initialize(CommandRouterDesc{
        .commands = &next->commandRegistry,
        .editContext = &next->editContext,
        .documents = &next->documentController,
        .tools = &next->toolManager,
        .sceneEdit = &*next->sceneEdit,
        .viewport = &next->viewportController,
        .assets = next->assets,
        .resources = next->resources,
        .navigationCaptured = &next->navigationCaptured,
        .playMode = &next->playMode,
        .pendingPlayMode = &next->pendingPlayMode,
        .frameWorld = &next->frameWorld,
        .lighting = this,
    }));
    DUCT_TRY(next->commandRouter.RegisterBuiltinCommands());
    DUCT_TRY(ValidateTriggerCommandRoutes(next->actionRegistry, *next->bindingRegistry,
                                          next->commandRouter));
    DUCT_TRY(CompleteStartupGate(startupGates));

    next->initialized = true;
    impl_ = std::move(next);
    return Validate();
}

auto DomainSession::Validate() const -> Result<void> {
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

void DomainSession::Shutdown() noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->sceneEdit.has_value()) {
        auto cancelled = impl_->sceneEdit->CancelActive(InteractionCancelReason::FrameAborted);
        if (cancelled.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "Failed to cancel scene edit session: %s",
                           std::string(cancelled.GetError().Message()).c_str());
        }
    }
    impl_->lighting.reset();
    if (impl_->sceneWorld)
        (void)impl_->sceneWorld->SetLightmaps(nullptr);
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

auto DomainSession::BeginFrame(const app::EngineContext& engine) -> Result<std::uint64_t> {
    DUCT_TRY(Validate());
    if (impl_->frameActive || engine.sceneWorld != impl_->sceneWorld ||
        impl_->frameSerial == std::numeric_limits<std::uint64_t>::max()) {
        return Result<std::uint64_t>::Err(
            ErrorCode::InvalidState,
            "EditorDomainSession cannot begin this frame or exhausted frame serials",
            ErrorSubsystem::Editor);
    }
    auto& sceneWorld = *engine.sceneWorld;
    auto assets = impl_->projectAssets.Poll();
    if (assets.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, assets.GetError());
    }
    if (const auto snapshot = impl_->projectAssets.Snapshot();
        snapshot && snapshot->revision != impl_->adoptedAssetRevision) {
        impl_->adoptedAssetRevision = snapshot->revision;
        if (!snapshot->reboundAssets.empty()) {
            impl_->placementLease.ReloadAssets(snapshot->reboundAssets, *impl_->assets);
            impl_->documentController.AcquireSceneResources(sceneWorld);
            if (impl_->lighting)
                impl_->lighting->NotifyAssetsChanged(snapshot->reboundAssets);
            DUCT_LOG_INFO(kLogCategory, "Rebound %zu asset(s) at revision %llu",
                          snapshot->reboundAssets.size(),
                          static_cast<unsigned long long>(snapshot->revision));
        }
    }
    DUCT_TRY(impl_->documentController.SyncBindingFromActiveDocument(&sceneWorld));
    impl_->frameWorld = engine.playWorld ? &engine.playWorld->sceneWorld.get() : &sceneWorld;
    ++impl_->frameSerial;
    impl_->frameActive = true;
    impl_->editContext.sceneWorld = &sceneWorld;
    impl_->documentController.SetFrameSerial(impl_->frameSerial);
    impl_->frameActionStates.clear();
    impl_->sceneEdit->SetActiveDocument(impl_->documentRegistry.GetActiveDocument());
    impl_->sceneEdit->BeginFrame();
    AdvanceLighting(/*useTrackedEdits=*/true);
    return Result<std::uint64_t>::Ok(impl_->frameSerial);
}

auto DomainSession::EndFrame() -> Result<void> {
    if (!impl_ || !impl_->frameActive) {
        return Result<void>::Err(ErrorCode::InvalidState, "EditorDomainSession has no active frame",
                                 ErrorSubsystem::Editor);
    }
    auto ended = impl_->sceneEdit->EndFrame();
    impl_->viewportPicker.PruneUnloadedMeshes(*impl_->resources);
    impl_->frameWorld = nullptr;
    impl_->editContext.sceneWorld = nullptr;
    impl_->frameActive = false;
    return ended;
}

auto DomainSession::AbortFrame() -> Result<void> {
    if (!impl_ || !impl_->initialized) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "EditorDomainSession is not initialized", ErrorSubsystem::Editor);
    }
    Result<void> aborted = Result<void>::Ok();
    if (impl_->sceneEdit.has_value()) {
        aborted = impl_->sceneEdit->AbortFrame(InteractionCancelReason::FrameAborted);
    }
    impl_->frameActionStates.clear();
    impl_->frameWorld = nullptr;
    impl_->editContext.sceneWorld = nullptr;
    impl_->frameActive = false;
    return aborted;
}

auto DomainSession::FrameSerial() const noexcept -> std::uint64_t {
    return impl_ ? impl_->frameSerial : 0;
}

auto DomainSession::IsFrameActive() const noexcept -> bool {
    return impl_ && impl_->frameActive;
}

void DomainSession::SetStartupTransaction(
    std::shared_ptr<const app::StartupTransaction> transaction) {
    impl_->startupTransaction = std::move(transaction);
}

auto DomainSession::SynchronizePlaySession(const app::EngineContext& engine) -> Result<void> {
    DUCT_TRY(Validate());
    const auto previousMode = impl_->playMode;
    // Application only supplies its control interface in the running frame context.
    impl_->applicationControl = engine.applicationControl;
    if (impl_->applicationControl) {
        if (auto error = impl_->applicationControl->TakePlaySessionError()) {
            ReportPlaySessionError(std::move(*error),
                                   impl_->pendingPlayMode.value_or(impl_->playMode));
            impl_->pendingPlayMode.reset();
        }
    }
    if (engine.playWorld) {
        if (impl_->pendingPlayMode && *impl_->pendingPlayMode != PlayMode::Edit) {
            impl_->playMode = *impl_->pendingPlayMode;
            impl_->pendingPlayMode.reset();
        }
        if (impl_->playMode == PlayMode::Edit) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Play world has no editor session mode",
                                     ErrorSubsystem::Editor);
        }
    } else if (!impl_->pendingPlayMode || *impl_->pendingPlayMode == PlayMode::Edit) {
        impl_->playMode = PlayMode::Edit;
        impl_->pendingPlayMode.reset();
    }
    impl_->viewportController.FreezeActiveSlot(impl_->playMode != PlayMode::Edit ||
                                               impl_->pendingPlayMode.has_value());
    if (previousMode != PlayMode::Play && impl_->playMode == PlayMode::Play &&
        !camera::FindActiveCamera(engine.playWorld->sceneWorld.get().GetWorld())) {
        BeginPlaySpectator(impl_->viewportController.DisplayActiveSlot());
    }
    if (impl_->playMode == PlayMode::Edit)
        EndPlaySpectator();
    return Result<void>::Ok();
}

auto DomainSession::CanRequestPlayMode(PlayMode mode) const noexcept -> bool {
    if (!impl_ || !impl_->initialized || !impl_->applicationControl || impl_->pendingPlayMode ||
        impl_->playSessionError)
        return false;
    if (mode == PlayMode::Edit)
        return impl_->playMode != PlayMode::Edit;
    return (mode == PlayMode::Play || mode == PlayMode::Simulate) &&
           impl_->playMode == PlayMode::Edit &&
           (!impl_->startupTransaction ||
            impl_->startupTransaction->State() == app::StartupTransactionState::Ready);
}

auto DomainSession::RequestPlayMode(PlayMode mode) -> Result<void> {
    DUCT_TRY(Validate());
    if (!CanRequestPlayMode(mode))
        return Result<void>::Err(ErrorCode::InvalidState, "Editor session request is unavailable",
                                 ErrorSubsystem::Editor);
    DUCT_TRY(impl_->sceneEdit->CancelActive(InteractionCancelReason::DocumentChanging));
    DUCT_TRY(impl_->applicationControl->RequestPlaySession(
        mode == PlayMode::Edit ? app::PlaySessionAction::Stop : app::PlaySessionAction::Start));
    impl_->pendingPlayMode = mode;
    impl_->viewportController.FreezeActiveSlot(true);
    return Result<void>::Ok();
}

auto DomainSession::CurrentPlayMode() const noexcept -> PlayMode {
    return impl_->playMode;
}
auto DomainSession::HasPendingPlayRequest() const noexcept -> bool {
    return impl_->pendingPlayMode.has_value();
}
auto DomainSession::PlaySessionError() const noexcept -> const std::optional<Error>& {
    return impl_->playSessionError;
}
auto DomainSession::PlaySessionErrorTitle() const noexcept -> std::string_view {
    return impl_->playSessionErrorTitle;
}
void DomainSession::ReportPlaySessionError(Error error, PlayMode requestedMode) {
    impl_->playSessionErrorTitle = requestedMode == PlayMode::Edit       ? "Stop failed"
                                   : requestedMode == PlayMode::Simulate ? "Simulate session failed"
                                                                         : "Play session failed";
    impl_->playSessionError = std::move(error);
}
void DomainSession::DismissPlaySessionError() noexcept {
    impl_->playSessionError.reset();
}

void DomainSession::BeginPlaySpectator(std::size_t slot) {
    impl_->playSpectatorCamera = impl_->viewportController.Camera(slot);
    impl_->spectatorNav.Reset();
}

void DomainSession::EndPlaySpectator() noexcept {
    impl_->playSpectatorCamera.reset();
    impl_->spectatorNav.Reset();
}

auto DomainSession::PlaySpectatorCamera() const noexcept
    -> const std::optional<ViewportCameraState>& {
    return impl_->playSpectatorCamera;
}

auto DomainSession::ResolveInput(std::size_t navigationSlot, const platform::Input& input,
                                 const InputOwnershipFacts& ownership, bool viewportHovered,
                                 bool imguiWantsTextInput) -> Result<void> {
    if (!impl_ || !impl_->frameActive || !impl_->inputSystem.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor input resolve requires an active domain frame",
                                 ErrorSubsystem::Editor);
    }
    impl_->navigationCaptured = ownership.navigationCaptured;
    impl_->navigationSlot = navigationSlot;
    const auto contexts = ActiveInputContexts(ownership);
    DUCT_TRY_ASSIGN(impl_->frameActionStates,
                    impl_->inputSystem->ResolveFrame(editor_framework::InputFrameDesc{
                        .input = input,
                        .activeContexts = contexts,
                        .viewportHovered = viewportHovered,
                        .imguiWantsTextInput = imguiWantsTextInput,
                        .pointerCaptured = ownership.playPointerCaptured,
                    }));

    return Result<void>::Ok();
}

auto DomainSession::TickViewportNavigation(std::size_t slot, const platform::Input& input,
                                           float deltaSeconds, bool pointerCaptured)
    -> Result<void> {
    if (!impl_ || !impl_->frameActive || !impl_->inputSystem.has_value() ||
        slot >= impl_->viewportController.ViewCount()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Viewport navigation requires an active domain frame",
                                 ErrorSubsystem::Editor);
    }
    const auto [mouseDx, mouseDy] = input.GetMouseDelta();
    const auto [wheelDx, wheelDy] = input.GetMouseWheelDelta();
    const auto& pane = impl_->viewportController.Pane(slot);
    const editor_framework::ViewportNavFrameDesc desc{
        .ids = &impl_->navIds,
        .actionStates =
            slot == impl_->navigationSlot
                ? std::span<const editor_framework::ActionState>{impl_->frameActionStates}
                : std::span<const editor_framework::ActionState>{},
        .mouseDeltaX = mouseDx,
        .mouseDeltaY = mouseDy,
        .deltaTimeSeconds = deltaSeconds,
        // Workbench supplies only events accepted by the viewport input router.
        .wheelDelta = wheelDy,
        .viewportHeight = pane ? pane->geometry.imageRect.Height() : 1.0F,
        .pointerCaptured = pointerCaptured,
    };
    if (slot == impl_->viewportController.DisplayActiveSlot() && impl_->playSpectatorCamera) {
        if (pointerCaptured)
            impl_->spectatorNav.Tick(desc, *impl_->playSpectatorCamera, impl_->cameraTuning);
        else
            impl_->spectatorNav.Reset();
        return Result<void>::Ok();
    }
    auto camera = impl_->viewportController.Camera(slot);
    impl_->navTools[slot].Tick(desc, camera, impl_->cameraTuning);
    return impl_->viewportController.SetCamera(slot, camera);
}

auto DomainSession::DrawViewportOverlay(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                        const editor_widgets::ViewportRect& viewportRect,
                                        float dpiScale, float deltaSeconds,
                                        GizmoOwnerFacts ownerFacts) -> Result<void> {
    if (!impl_ || !impl_->frameActive) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Viewport overlay requires an active domain frame",
                                 ErrorSubsystem::Editor);
    }
    if (viewportRect.width <= 0.0F || viewportRect.height <= 0.0F) {
        return Result<void>::Ok();
    }
    if (!impl_->commandRouter.CanExecute().executable) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto renderSize, ViewportController::MakeRenderSize(
                                         viewportRect.width, viewportRect.height, dpiScale));
    DUCT_TRY_ASSIGN(auto view, impl_->viewportController.BuildCameraView(
                                   impl_->viewportController.DisplayActiveSlot(), renderSize));
    ToolFrameDesc desc{};
    desc.editContext = &impl_->editContext;
    desc.viewportRect = &viewportRect;
    desc.viewMatrix = &view.viewMatrix.m[0][0];
    desc.projMatrix = &view.projectionMatrix.m[0][0];
    desc.orthographic =
        impl_->viewportController.ActiveCamera().projection != ViewportProjection::Perspective;
    desc.canvas = &canvas;
    desc.dguiContext = &dguiContext;
    desc.deltaTimeSeconds = deltaSeconds;
    desc.gizmoSettings = impl_->sceneEdit->GizmoToolSettings();
    const bool gizmoAllowed = impl_->sceneEdit->CanTransformSelection();
    if (gizmoAllowed && ViewportToolDrawsGizmo(impl_->toolManager.ActiveToolName())) {
        DUCT_TRY_ASSIGN(desc.gizmoTransform, impl_->sceneEdit->GizmoTransform());
    }
    ownerFacts.navigationCaptured = impl_->navigationCaptured;
    desc.activationAllowed = ResolveGizmoActivationAllowed(
        {.paneAllowsActivation = ownerFacts.activationAllowed && gizmoAllowed,
         .navigationCaptured = ownerFacts.navigationCaptured});
    DUCT_TRY(impl_->toolManager.Tick(desc));
    impl_->sceneEdit->SetActiveDocument(impl_->documentRegistry.GetActiveDocument());
    return impl_->sceneEdit->ObserveGizmo(impl_->toolManager.LastGizmoObservation(), ownerFacts);
}

auto DomainSession::ApplyViewportPointerSelection(const ViewportPointerSelectionRequest& request)
    -> Result<void> {
    if (!impl_ || !impl_->frameActive) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Viewport picking requires an active domain frame",
                                 ErrorSubsystem::Editor);
    }
    if (!impl_->commandRouter.CanExecute().executable) {
        return Result<void>::Ok();
    }

    const std::string_view toolName = impl_->toolManager.ActiveToolName();
    const ViewportLmbFacts facts{
        .interactionEnabled = request.interactionEnabled,
        .gizmoUsing = request.gizmoClaim.pointerActive || impl_->sceneEdit->HasActiveInteraction(),
        .gizmoHovered = request.gizmoClaim.pointerHovered,
        .chromeClaimed = request.chromeClaimed,
        .navigationCaptured = impl_->navigationCaptured,
        .createToolActive = ViewportToolPlacesOnClick(toolName),
        .pickToolActive = ViewportToolPicksOnClick(toolName),
        .scenePreviewAvailable = request.scenePreviewAvailable,
        .primaryPointerPressed = request.input.primaryPointerPressed,
        .pointerInImage = request.pointerOwned,
    };
    const auto owner = ResolveViewportLmbOwner(facts);
    if (owner != ViewportLmbOwner::Picker && owner != ViewportLmbOwner::Create) {
        return Result<void>::Ok();
    }
    if (impl_->sceneWorld == nullptr || impl_->assets == nullptr || impl_->resources == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Viewport picking requires SceneWorld and resource registries",
                                 ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto pickRequest, BuildViewportPickRequest(request));
    if (owner == ViewportLmbOwner::Create) {
        if (!impl_->resources->IsValid(impl_->editorBoxMesh) ||
            !impl_->resources->IsValid(impl_->editorBoxMaterial)) {
            return Result<void>::Err(ErrorCode::ResourceNotLoaded,
                                     "Editor Box resources are not ready", ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto position, ViewportConstructionPoint(pickRequest, request.slot));
        if (!position) {
            return Result<void>::Ok();
        }
        return impl_->sceneEdit->PlaceBox(BoxPlacementRequest{.worldPosition = *position});
    }

    DUCT_TRY_ASSIGN(auto picked, impl_->viewportPicker.Pick(pickRequest, *impl_->sceneWorld,
                                                            *impl_->assets, *impl_->resources));
    if (picked.unresolvedMesh.has_value()) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, *picked.unresolvedMesh);
    }

    SelectionRequest selectionRequest{
        .source = SelectionSource::Viewport,
        .mode = SelectionModeFromModifiers(request.input.ctrlDown, request.input.shiftDown),
    };
    if (picked.hit.has_value()) {
        selectionRequest.targets.push_back(picked.hit->entityId);
    }
    return impl_->sceneEdit->RequestSelection(selectionRequest);
}

auto DomainSession::ViewportNavigationCaptured() const noexcept -> bool {
    return impl_ && impl_->navigationCaptured;
}

auto DomainSession::BuildViewportPickRequest(const ViewportPointerSelectionRequest& request)
    -> Result<ViewportPickRequest> {
    if (request.slot >= impl_->viewportController.ViewCount()) {
        return Result<ViewportPickRequest>::Err(ErrorCode::InvalidData,
                                                "Viewport picking requires a visible slot",
                                                ErrorSubsystem::Editor);
    }
    const float logicalWidth = request.imageRect.Width();
    const float logicalHeight = request.imageRect.Height();
    DUCT_TRY_ASSIGN(auto renderSize, ViewportController::MakeRenderSize(logicalWidth, logicalHeight,
                                                                        request.dpiScale));
    DUCT_TRY_ASSIGN(auto view, impl_->viewportController.BuildCameraView(request.slot, renderSize));
    auto inverseViewProjection = view.viewProjectionMatrix.TryInverse();
    if (inverseViewProjection.IsErr()) {
        return Result<ViewportPickRequest>::Err(
            std::move(inverseViewProjection)
                .TakeError()
                .WithContext("Viewport pick inverse view-projection"));
    }

    std::vector<core::SceneEntityId> previews;
    if (!impl_->viewportController.PrimaryOnly()) {
        DUCT_TRY_ASSIGN(previews, ReflectionProbePreviews(request.slot));
    }
    const float scaleX = static_cast<float>(renderSize.width) / logicalWidth;
    const float scaleY = static_cast<float>(renderSize.height) / logicalHeight;
    return Result<ViewportPickRequest>::Ok({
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
        .iconsVisible = !impl_->viewportController.PrimaryOnly() &&
                        impl_->viewportController.IconsVisible(request.slot),
        .reflectionProbePreviews = std::move(previews),
        .cameraPosition = view.cameraPosition,
        .iconScale = request.iconScale * scaleX,
        .hidden = &impl_->sceneEdit->EffectiveHiddenSceneIds(),
        .locked = &impl_->sceneEdit->EffectiveLockedSceneIds(),
    });
}

auto DomainSession::ViewportConstructionPoint(const ViewportPickRequest& request, std::size_t slot)
    -> Result<std::optional<math::float3>> {
    DUCT_TRY_ASSIGN(
        auto ray, math::TryBuildPickingRay(request.pointerScreen.x, request.pointerScreen.y,
                                           request.inverseViewProjection, request.imageRect.Width(),
                                           request.imageRect.Height()));
    const auto constructionPlane = impl_->viewportController.ConstructionPlane(slot);
    float distance = 0;
    if (!math::IntersectRayPlane(ray, constructionPlane, distance) || !std::isfinite(distance)) {
        return Result<std::optional<math::float3>>::Ok(std::nullopt);
    }
    const auto point = ray.origin + ray.direction * distance;
    return Result<std::optional<math::float3>>::Ok(math::IsFinite(point) ? std::optional{point}
                                                                         : std::nullopt);
}

auto DomainSession::ApplyViewportContextSelection(const ViewportPointerSelectionRequest& request)
    -> Result<ViewportContextSelection> {
    if (!impl_ || !impl_->frameActive || impl_->sceneWorld == nullptr || impl_->assets == nullptr ||
        impl_->resources == nullptr) {
        return Result<ViewportContextSelection>::Err(
            ErrorCode::InvalidState, "Viewport context picking requires an active scene frame",
            ErrorSubsystem::Editor);
    }
    if (!impl_->commandRouter.CanExecute().executable) {
        return Result<ViewportContextSelection>::Ok({});
    }
    DUCT_TRY_ASSIGN(auto pickRequest, BuildViewportPickRequest(request));
    DUCT_TRY_ASSIGN(auto picked, impl_->viewportPicker.Pick(pickRequest, *impl_->sceneWorld,
                                                            *impl_->assets, *impl_->resources));
    if (picked.unresolvedMesh) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, *picked.unresolvedMesh);
    }
    ViewportLightPlacement placement{.slot = request.slot,
                                     .slotGeneration =
                                         impl_->viewportController.SlotGeneration(request.slot),
                                     .documentGeneration = impl_->sceneEdit->DocumentGeneration()};
    if (!picked.hit) {
        DUCT_TRY_ASSIGN(auto position, ViewportConstructionPoint(pickRequest, request.slot));
        if (!position)
            return Result<ViewportContextSelection>::Ok({});
        placement.position = *position;
        return Result<ViewportContextSelection>::Ok(
            {.pastePosition = position, .lightPlacement = placement});
    }
    const auto selected = impl_->sceneWorld->FindBySceneId(picked.hit->entityId);
    if (!selected || !impl_->editContext.selection.Contains(*selected)) {
        DUCT_TRY(impl_->sceneEdit->RequestSelection({.source = SelectionSource::Viewport,
                                                     .mode = SelectionMode::Replace,
                                                     .targets = {picked.hit->entityId}}));
    }
    const auto& hit = *picked.hit;
    ViewportContextSelection result{.pastePosition = hit.worldPosition};
    if (hit.kind == ViewportPickKind::Mesh && hit.worldNormal && selected) {
        placement.targetId = hit.entityId;
        placement.target = selected;
        placement.position = hit.worldPosition;
        placement.surfaceNormal = hit.worldNormal;
        result.lightPlacement = placement;
    }
    return Result<ViewportContextSelection>::Ok(result);
}

auto DomainSession::LocalLightPlacementAvailability(
    const std::optional<ViewportLightPlacement>& placement) const
    -> editor_framework::CommandAvailability {
    if (impl_->sceneEdit->HasActiveInteraction())
        return {.reason = "Finish the current interaction first"};
    const auto editing = impl_->commandRouter.CanExecute();
    if (!editing.executable)
        return editing;
    if (!impl_->sceneEdit->CanCreateEmpty())
        return {.reason = "Scene action is unavailable"};
    // The original handle's ECS generation also distinguishes delete + Undo with the same ID.
    if (!placement || placement->documentGeneration != impl_->sceneEdit->DocumentGeneration() ||
        placement->slot >= impl_->viewportController.ViewCount() ||
        placement->slotGeneration != impl_->viewportController.SlotGeneration(placement->slot) ||
        (placement->target &&
         impl_->sceneWorld->FindBySceneId(placement->targetId) != placement->target))
        return {.reason = "No placement point"};
    return {.executable = true};
}

auto DomainSession::PlaceLocalLight(editor_documents::LocalLightKind kind,
                                    const std::optional<ViewportLightPlacement>& placement)
    -> Result<void> {
    if (!LocalLightPlacementAvailability(placement).executable)
        return Result<void>::Ok();
    auto position = placement->position;
    auto axis = math::float3{0, -1, 0};
    if (placement->surfaceNormal) {
        axis = *placement->surfaceNormal;
        const float offset = kind == editor_documents::LocalLightKind::Point ? 0.75F : 0.10F;
        position += axis * offset;
    }
    return impl_->sceneEdit->CreateLocalLight(kind, position, axis);
}

auto DomainSession::AssignEnvironmentAsset(const InspectorPropertyAddress& target,
                                           core::AssetId asset,
                                           const std::optional<AssetDragPayload>& drop)
    -> Result<void> {
    DUCT_TRY(Validate());
    if (!impl_->commandRouter.CanExecute().executable ||
        target.componentTypeHash != scene::EnvironmentComponent::StaticTypeHash() ||
        target.propertyName != "environment")
        return Result<void>::Err(ErrorCode::InvalidState, "HDRI target is no longer editable",
                                 ErrorSubsystem::Editor);
    const auto snapshot = impl_->projectAssets.Snapshot();
    if (drop && (!snapshot || drop->projectId != snapshot->projectId ||
                 drop->sessionEpoch != snapshot->sessionEpoch || drop->assetId != asset ||
                 drop->kind != AssetDragKind::Environment || asset.IsNull()))
        return Result<void>::Err(ErrorCode::InvalidData, "HDRI drop is from another asset session",
                                 ErrorSubsystem::Editor);
    if (!asset.IsNull()) {
        using namespace asset_database;
        if (!snapshot || !std::ranges::any_of(snapshot->catalog.assets, [&](const auto& row) {
                return row.assetId == asset && row.identity == AssetIdentityState::Valid &&
                       row.presence == AssetSourcePresence::Present &&
                       row.artifactState == AssetArtifactState::Recorded && row.artifact &&
                       row.artifact->kind == resource::asset_kind_ids::kEnvironmentMap;
            }))
            return Result<void>::Err(ErrorCode::AssetNotFound, "HDRI asset is no longer available",
                                     ErrorSubsystem::Editor);
        DUCT_TRY_ASSIGN(auto type, impl_->assets->GetRegisteredTypeHash(asset));
        if (type != resource::Traits<resource::EnvironmentResource>::GetTypeHash())
            return Result<void>::Err(ErrorCode::ResourceTypeMismatch,
                                     "Inspector assignment requires an EnvironmentResource",
                                     ErrorSubsystem::Editor);
    }
    return impl_->sceneEdit->AssignEnvironmentAsset(target.entity, asset, *Reflection());
}

auto DomainSession::PlaceAsset(const AssetDragPayload& payload, math::float3 worldPosition)
    -> Result<void> {
    if (!impl_ || !impl_->frameActive || !impl_->resources || impl_->navigationCaptured ||
        impl_->sceneEdit->HasActiveInteraction() || !math::IsFinite(worldPosition))
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Asset placement requires an active, idle Scene frame and finite position",
            ErrorSubsystem::Editor);
    if (!impl_->commandRouter.CanExecute().executable) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto assets,
                    impl_->projectAssets.PrepareMeshPlacement(payload, *impl_->resources));
    auto placed = impl_->sceneEdit->PlaceMesh(
        {worldPosition, assets.meshId, assets.materialIds, std::move(assets.name)});
    if (placed.IsErr()) {
        return Result<void>::Err(std::move(placed).TakeError());
    }
    impl_->placementLease.Adopt(std::move(assets.lease));
    return Result<void>::Ok();
}

auto DomainSession::PlaceAssetAtViewport(const scene_viewport::DropAssetIntoSceneIntent& drop)
    -> Result<void> {
    if (!impl_ || !impl_->frameActive || !dgui::ContainsPoint(drop.imageRect, drop.pointerPosition))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset drop is outside the active viewport",
                                 ErrorSubsystem::Editor);
    if (!impl_->commandRouter.CanExecute().executable) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto request,
                    BuildViewportPickRequest({.imageRect = drop.imageRect,
                                              .dpiScale = drop.dpiScale,
                                              .input = {.pointerPosition = drop.pointerPosition},
                                              .slot = drop.slot}));
    DUCT_TRY_ASSIGN(auto position, ViewportConstructionPoint(request, drop.slot));
    if (!position) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Asset drop ray does not intersect the construction plane",
                                 ErrorSubsystem::Editor);
    }
    return PlaceAsset(drop.payload, *position);
}

auto DomainSession::EnsureLighting(app::EngineContext& engine, render_runtime::Instance& renderer,
                                   const shader::Library& shaders,
                                   std::optional<render_runtime::EnvironmentOverride> fallback)
    -> Result<void> {
    impl_->documentController.SetLightingEnvironmentFallback(
        fallback ? std::optional{scene_renderer::RenderSceneEnvironmentFallback{
                       .environmentAssetId = fallback->environmentAssetId,
                       .drawSkybox = fallback->drawSkybox}}
                 : std::nullopt);
    if (!impl_->lighting) {
        if (!engine.jobSystem)
            return Result<void>::Err(ErrorCode::NotInitialized, "Lighting bake requires jobs",
                                     ErrorSubsystem::Editor);
        impl_->lighting =
            std::make_unique<LightingBake>(*impl_->resources, *impl_->assets, *engine.gpuRuntime,
                                           renderer, *engine.jobSystem, &impl_->documentController);
        DUCT_TRY(impl_->lighting->InitializeShaders(shaders));
        AdvanceLighting();
    }
    return Result<void>::Ok();
}
void DomainSession::AdvanceLighting(bool useTrackedEdits) {
    if (!impl_->lighting)
        return;
    auto* document = dynamic_cast<SceneDocument*>(impl_->documentRegistry.GetActiveDocument());
    if (!document) {
        auto shutdown = impl_->lighting->Shutdown();
        if (shutdown.IsErr())
            impl_->lighting->Fail(shutdown.GetError());
        return;
    }
    auto observed = impl_->lighting->Observe(
        {.world = impl_->sceneWorld,
         .document = document,
         .documentGeneration = [this] { return impl_->sceneEdit->DocumentGeneration(); },
         .environmentFallback = impl_->documentController.LightingEnvironmentFallback()},
        impl_->sceneEdit->HasActiveInteraction() || document->CommandStack().IsMergeGestureActive(),
        impl_->projectAssets,
        useTrackedEdits ? std::optional{document->CommandStack().EditSequence()} : std::nullopt);
    if (observed.IsErr())
        impl_->lighting->Fail(observed.GetError());
}

auto DomainSession::Lighting() noexcept -> LightingBake* {
    return impl_ ? impl_->lighting.get() : nullptr;
}
auto DomainSession::Lighting() const noexcept -> const LightingBake* {
    return impl_ ? impl_->lighting.get() : nullptr;
}
auto DomainSession::BakeAvailability() const -> editor_framework::CommandAvailability {
    return LightingAvailability(false);
}
auto DomainSession::BakeLightmapsAvailability() const -> editor_framework::CommandAvailability {
    return LightingAvailability(false, true);
}
auto DomainSession::BakeIrradianceAvailability() const -> editor_framework::CommandAvailability {
    return LightingAvailability(false, false, true);
}
auto DomainSession::PreviewAvailability() const -> editor_framework::CommandAvailability {
    return LightingAvailability(true);
}
auto DomainSession::LightingAvailability(bool preview, bool lightmapsOnly,
                                         bool irradianceOnly) const
    -> editor_framework::CommandAvailability {
    if (impl_->playMode != PlayMode::Edit || impl_->pendingPlayMode)
        return {.executable = false, .reason = "Stop Play first"};
    if (impl_->lighting && impl_->lighting->HasWork())
        return {.executable = false, .reason = "Cancel the bake first"};
    if (lightmapsOnly) {
        const bool receivers = HasStaticLightmapReceivers(*impl_->sceneWorld);
        return {.executable = receivers,
                .reason = receivers ? "" : "No static lightmap receivers in this scene"};
    }
    const auto& world = impl_->sceneWorld->GetWorld();
    if (irradianceOnly && !world.HasEntitiesWith<const scene::IrradianceVolume>())
        return {.executable = false, .reason = "No irradiance volumes in this scene"};
    const bool probes = world.HasEntitiesWith<const scene::IrradianceVolume>() ||
                        world.HasEntitiesWith<const scene::ReflectionProbe>();
    const bool lightmaps =
        !preview && !irradianceOnly && HasStaticLightmapReceivers(*impl_->sceneWorld);
    if (!probes && !lightmaps)
        return {.executable = false,
                .reason = preview ? "No reflection probes in this scene"
                                  : "No probes or static lightmap receivers in this scene"};
    if (preview)
        return {.executable = true};
    if (lightmaps)
        return {.executable = true};
    const auto* document =
        dynamic_cast<const SceneDocument*>(impl_->documentRegistry.GetActiveDocument());
    if (!document || !document->SourcePath())
        return {.executable = false, .reason = "Save the scene first"};
    const auto& source = document->Source();
    if (source.kind != SceneDocumentSourceKind::ProjectSceneFile || !source.sourceAssetId ||
        source.sourceAssetId->IsNull())
        return {.executable = false, .reason = "Save the scene in this project first"};
    if (!impl_->projectAssets.FindLightingBakeScene(*source.sourceAssetId)) {
        if (impl_->projectAssets.IsScanning())
            return {.executable = false, .reason = "Waiting for scene registration"};
        const auto& receipt = impl_->projectAssets.OperationReceipt();
        return {.executable = false,
                .reason = receipt.catalogError ? "Scene registration failed"
                                               : "Scene is not registered in this project"};
    }
    return {.executable = true};
}

auto DomainSession::ClearBakedAvailability() const -> editor_framework::CommandAvailability {
    if (impl_->playMode != PlayMode::Edit || impl_->pendingPlayMode)
        return {.executable = false, .reason = "Stop Play first"};
    if (impl_->lighting && impl_->lighting->HasWork())
        return {.executable = false, .reason = "Cancel the bake first"};
    bool hasBaked = !impl_->sceneWorld->GetBakedLightmapAssetId().IsNull() ||
                    impl_->sceneWorld->GetLightmaps() != nullptr ||
                    (impl_->lighting && impl_->lighting->HasPreview());
    impl_->sceneWorld->GetWorld().ForEachEntityWith<const scene::ReflectionProbe>(
        [&](auto, const auto& probe) { hasBaked |= !probe.reflection.IsNull(); });
    impl_->sceneWorld->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
        [&](auto, const auto& volume) { hasBaked |= !volume.irradiance.IsNull(); });
    return {.executable = hasBaked, .reason = hasBaked ? "" : "No baked lighting in this scene"};
}
auto DomainSession::ClearBakedLighting() -> Result<void> {
    const auto available = ClearBakedAvailability();
    if (!available.executable)
        return Result<void>::Err(ErrorCode::InvalidState, std::string(available.reason),
                                 ErrorSubsystem::Editor);
    DUCT_TRY(impl_->sceneEdit->CancelActive(InteractionCancelReason::DocumentChanging));
    AdvanceLighting();
    if (!impl_->lighting)
        return Result<void>::Err(ErrorCode::NotInitialized, "Lighting owner is unavailable",
                                 ErrorSubsystem::Editor);
    return impl_->lighting->Clear();
}

auto DomainSession::FitIrradianceVolume(core::SceneEntityId id) -> Result<void> {
    scene::ComputeWorldTransforms(impl_->sceneWorld->GetWorld()).OnUpdate();
    std::optional<math::AABB> bounds;
    auto result = Result<void>::Ok();
    impl_->sceneWorld->GetWorld()
        .ForEachEntityWith<const scene::MeshRenderer, const scene::LocalToWorld>(
            [&](auto, const auto& renderer, const auto& transform) {
                if (result.IsErr() || !renderer.visible || renderer.meshRef.IsNull())
                    return;
                auto loaded = scene_renderer::FindLoadedResourceRef(
                    renderer.meshRef, *impl_->assets, *impl_->resources);
                if (loaded.IsErr()) {
                    result = Result<void>::Err(std::move(loaded).TakeError());
                    return;
                }
                auto mesh = impl_->resources->Get(loaded.Unwrap());
                if (mesh.IsErr()) {
                    result = Result<void>::Err(std::move(mesh).TakeError());
                    return;
                }
                const auto box =
                    math::TransformAABB(transform.matrix, mesh.Unwrap().get().GetBoundingBox());
                bounds = bounds ? math::Union(*bounds, box) : box;
            });
    DUCT_TRY(std::move(result));
    if (!bounds)
        return Result<void>::Err(ErrorCode::InvalidState, "Scene has no renderable bounds",
                                 ErrorSubsystem::Editor);
    return impl_->sceneEdit->FitIrradianceVolume(id, *bounds);
}

auto DomainSession::IrradianceVolumePreview(std::size_t slot) const -> core::SceneEntityId {
    if (impl_->playMode != PlayMode::Edit ||
        !impl_->viewportController.IrradianceVolumesVisible(slot))
        return {};
    const auto id = impl_->sceneEdit->PrimarySceneEntity();
    if (!id || impl_->sceneEdit->EffectiveHiddenSceneIds().contains(*id))
        return {};
    const auto entity = impl_->sceneWorld->FindBySceneId(*id);
    return entity && impl_->sceneWorld->GetWorld().HasComponent<scene::IrradianceVolume>(*entity)
               ? *id
               : core::SceneEntityId{};
}

auto DomainSession::ReflectionProbePreviews(std::size_t slot)
    -> Result<std::vector<core::SceneEntityId>> {
    std::vector<core::SceneEntityId> result;
    const auto& viewport = impl_->viewportController;
    if (impl_->playMode != PlayMode::Edit || !viewport.ReflectionProbesVisible(slot) ||
        viewport.State().renderModes[slot] == ViewportRenderMode::Wireframe ||
        viewport.IndirectLightingView(slot, false) == render::IndirectLightingView::AOOnly)
        return Result<std::vector<core::SceneEntityId>>::Ok(std::move(result));
    // Marker visibility is independent of bake/resource validity. The renderer resolves the
    // requested identities against its immutable frame and chooses cubemap or placeholder shading.
    const auto& hidden = impl_->sceneEdit->EffectiveHiddenSceneIds();
    impl_->sceneWorld->GetWorld().ForEachEntityWith<const scene::ReflectionProbe>(
        [&](auto entity, const auto&) {
            const auto id = impl_->sceneWorld->GetSceneId(entity);
            if (id && !hidden.contains(*id))
                result.push_back(*id);
        });
    std::ranges::sort(result,
                      [](auto a, auto b) { return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo; });
    return Result<std::vector<core::SceneEntityId>>::Ok(std::move(result));
}

auto DomainSession::VolumeBounds(std::size_t slot) const -> std::vector<VolumeBoundsBox> {
    std::vector<VolumeBoundsBox> bounds;
    const auto& viewport = impl_->viewportController;
    if (impl_->playMode != PlayMode::Edit || viewport.PrimaryOnly() ||
        !viewport.VolumeBoundsVisible(slot))
        return bounds;
    const auto& world = impl_->sceneWorld->GetWorld();
    const auto& hidden = impl_->sceneEdit->EffectiveHiddenSceneIds();
    for (const auto id : impl_->sceneEdit->SelectedSceneIds()) {
        if (hidden.contains(id))
            continue;
        const auto entity = impl_->sceneWorld->FindBySceneId(id);
        if (!entity)
            continue;
        const auto* transform = world.TryGetComponent<scene::LocalToWorld>(*entity);
        if (!transform)
            continue;
        if (viewport.IrradianceVolumesVisible(slot)) {
            const auto* volume = world.TryGetComponent<scene::IrradianceVolume>(*entity);
            if (volume) {
                const auto grid = scene::ComputeIrradianceGrid(*volume, *transform);
                if (grid.IsOk())
                    bounds.push_back({.bounds = grid.Unwrap().bounds});
            }
        }
        const auto* probe = world.TryGetComponent<scene::ReflectionProbe>(*entity);
        if (!probe)
            continue;
        const auto volume = scene::ComputeReflectionProbeVolume(*probe, *transform);
        if (volume.invalid != scene::ReflectionProbeInvalidReason::None)
            continue;
        bounds.push_back({.bounds = volume.bounds});
        const math::float3 inset{probe->blendDistance, probe->blendDistance, probe->blendDistance};
        const auto lo = volume.bounds.min + inset;
        const auto hi = volume.bounds.max - inset;
        if (probe->blendDistance > 0 && lo.x < hi.x && lo.y < hi.y && lo.z < hi.z)
            bounds.push_back({.bounds = {lo, hi}, .isBlend = true});
    }
    return bounds;
}

auto DomainSession::Reflection() noexcept -> editor_framework::ReflectionContext* {
    return impl_ && impl_->reflection ? &*impl_->reflection : nullptr;
}
auto DomainSession::Reflection() const noexcept -> const editor_framework::ReflectionContext* {
    return impl_ && impl_->reflection ? &*impl_->reflection : nullptr;
}
auto DomainSession::EditContext() noexcept -> editor_framework::EditContext& {
    return impl_->editContext;
}
auto DomainSession::EditContext() const noexcept -> const editor_framework::EditContext& {
    return impl_->editContext;
}
auto DomainSession::Documents() noexcept -> editor_framework::DocumentRegistry& {
    return impl_->documentRegistry;
}
auto DomainSession::Documents() const noexcept -> const editor_framework::DocumentRegistry& {
    return impl_->documentRegistry;
}
auto DomainSession::DocumentController() noexcept -> ::duct::editor::DocumentController& {
    return impl_->documentController;
}
auto DomainSession::DocumentController() const noexcept
    -> const ::duct::editor::DocumentController& {
    return impl_->documentController;
}
auto DomainSession::ProjectAssets() noexcept -> ::duct::editor::ProjectAssets& {
    return impl_->projectAssets;
}
auto DomainSession::ProjectAssets() const noexcept -> const ::duct::editor::ProjectAssets& {
    return impl_->projectAssets;
}

auto DomainSession::ProjectSession() noexcept -> ::duct::editor::ProjectSession& {
    return impl_->projectSession;
}
auto DomainSession::ProjectSession() const noexcept -> const ::duct::editor::ProjectSession& {
    return impl_->projectSession;
}
auto DomainSession::SceneBinding() noexcept -> ::duct::editor::SceneBinding& {
    return impl_->binding;
}
auto DomainSession::SceneBinding() const noexcept -> const ::duct::editor::SceneBinding& {
    return impl_->binding;
}
auto DomainSession::CommandRouter() noexcept -> ::duct::editor::CommandRouter& {
    return impl_->commandRouter;
}
auto DomainSession::CommandRouter() const noexcept -> const ::duct::editor::CommandRouter& {
    return impl_->commandRouter;
}
auto DomainSession::Actions() const noexcept -> const editor_framework::ActionRegistry& {
    return impl_->actionRegistry;
}

auto DomainSession::Commands() const noexcept -> const editor_framework::CommandRegistry& {
    return impl_->commandRegistry;
}

auto DomainSession::Bindings() const noexcept -> const editor_framework::BindingRegistry& {
    return *impl_->bindingRegistry;
}

auto DomainSession::InputSystem() noexcept -> editor_framework::InputSystem* {
    return impl_ && impl_->inputSystem ? &*impl_->inputSystem : nullptr;
}
auto DomainSession::Tools() noexcept -> ToolManager& {
    return impl_->toolManager;
}
auto DomainSession::Tools() const noexcept -> const ToolManager& {
    return impl_->toolManager;
}
auto DomainSession::SceneEdit() noexcept -> SceneEditCoordinator& {
    return *impl_->sceneEdit;
}
auto DomainSession::SceneEdit() const noexcept -> const SceneEditCoordinator& {
    return *impl_->sceneEdit;
}
auto DomainSession::Viewport() noexcept -> ViewportController& {
    return impl_->viewportController;
}
auto DomainSession::Viewport() const noexcept -> const ViewportController& {
    return impl_->viewportController;
}
auto DomainSession::CameraTuning() noexcept -> ViewportCameraTuning& {
    return impl_->cameraTuning;
}
auto DomainSession::CameraTuning() const noexcept -> const ViewportCameraTuning& {
    return impl_->cameraTuning;
}
auto DomainSession::SceneWorld() noexcept -> scene::World* {
    return impl_ ? impl_->sceneWorld : nullptr;
}
auto DomainSession::SceneWorld() const noexcept -> const scene::World* {
    return impl_ ? impl_->sceneWorld : nullptr;
}

} // namespace duct::editor
