#include "editor_document_controller.h"

#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/platform/native_dialog.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/material_texture_source.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"EditorDocumentController"};

// Load diagnostics must never be dropped: every entry that receives an
// OpenSceneDocumentResult surfaces its report here at least once.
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
                      "Opened scene has %u unknown component record(s) preserved verbatim: "
                      "typeHash=%llu schemaVersion=%u count=%u",
                      static_cast<unsigned>(unknown.count),
                      static_cast<unsigned long long>(unknown.typeHash), unknown.schemaVersion,
                      unknown.count);
    }
}

void LogSceneResourceFailure(Error error) {
    DUCT_LOG_ERROR_OBJECT(kLogCategory,
                          std::move(error).WithContext("Scene resource was not loaded"));
}

void CollectSceneResources(scene::World& world, resource::Registry& resources,
                           const resource::AssetRegistry& assets, ResourceLease& lease) {
    const auto holdLoaded =
        [&]<typename T>(const resource::Ref<T>& ref) -> std::optional<resource::Handle<T>> {
        if (ref.IsNull()) {
            return std::nullopt;
        }
        auto loaded = resource::LoadResourceNow<T>(resources, assets,
                                                   resource::LoadRequest::For<T>(ref.assetId));
        if (loaded.IsErr()) {
            LogSceneResourceFailure(std::move(loaded).TakeError());
            return std::nullopt;
        }
        auto handle = loaded.Unwrap();
        lease.Hold(ref.assetId, handle);
        return handle;
    };

    world.GetWorld().ForEachEntityWith<scene::MeshRenderer>(
        [&](ecs::EntityHandle, const scene::MeshRenderer& meshRenderer) {
            (void)holdLoaded(meshRenderer.meshRef);
            for (const auto& sceneMaterial : meshRenderer.materials) {
                auto materialHandle = holdLoaded(sceneMaterial);
                if (!materialHandle.has_value()) {
                    continue;
                }
                auto material = resources.Get<resource::MaterialResource>(*materialHandle);
                if (material.IsErr()) {
                    LogSceneResourceFailure(std::move(material).TakeError());
                    continue;
                }
                for (const auto& texture : material.Unwrap().get().TextureRefs()) {
                    const auto id = texture.binding->texture.assetId;
                    if (id.IsNull())
                        continue;
                    auto source = resource::AcquireMaterialTexture(resources, assets, id);
                    if (source.IsErr()) {
                        LogSceneResourceFailure(std::move(source).TakeError());
                        continue;
                    }
                    std::visit([&](auto handle) { lease.Hold(id, handle); }, source.Unwrap());
                }
            }
        });
    const auto refreshReference = [&](const auto& reference) {
        reference.InvalidateCache();
        if (auto handle = holdLoaded(reference))
            reference.CacheHandle(*handle);
    };
    world.GetWorld().ForEachEntityWith<const scene::EnvironmentComponent>(
        [&](auto, const auto& environment) { refreshReference(environment.environment); });
    world.GetWorld().ForEachEntityWith<const scene::ReflectionProbe>(
        [&](auto, const auto& probe) { refreshReference(probe.reflection); });
    world.GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
        [&](auto, const auto& volume) { refreshReference(volume.irradiance); });
}

[[nodiscard]] auto SceneFileFilter() -> platform::NativeDialogFilter {
    return platform::NativeDialogFilter{
        .name = "Duct Scene",
        .pattern = "ductscene",
    };
}

[[nodiscard]] auto ProjectSceneDirectory(const ProjectSession& projectSession)
    -> std::filesystem::path {
    if (!projectSession.HasProject()) {
        return {};
    }

    const auto& project = *projectSession.project;
    const auto sceneParent = project.defaultScene.parent_path();
    if (sceneParent.empty()) {
        return project.contentRoot;
    }
    return project.contentRoot / sceneParent;
}

[[nodiscard]] auto SceneDialogInitialDirectory(const SceneDocument& document,
                                               const ProjectSession& projectSession)
    -> std::filesystem::path {
    const auto sourcePath = document.SourcePath();
    if (sourcePath.has_value() && !sourcePath->empty()) {
        return sourcePath->parent_path();
    }
    return ProjectSceneDirectory(projectSession);
}

[[nodiscard]] auto SceneDialogDefaultFileName(const SceneDocument& document) -> std::string {
    const auto sourcePath = document.SourcePath();
    if (sourcePath.has_value() && !sourcePath->filename().empty()) {
        return sourcePath->filename().string();
    }
    const auto displayName = document.DisplayName();
    if (!displayName.empty()) {
        return std::string(displayName);
    }
    return "Untitled.ductscene";
}

enum class PendingSaveFollowUp : std::uint8_t {
    Completed,
    Wait,
    SaveAsRequired,
    Cancelled,
    Failed,
};

[[nodiscard]] auto ClassifyPendingSaveStatus(SaveSceneDocumentStatus status)
    -> PendingSaveFollowUp {
    switch (status) {
    case SaveSceneDocumentStatus::Saved:
        return PendingSaveFollowUp::Completed;
    case SaveSceneDocumentStatus::Accepted:
    case SaveSceneDocumentStatus::Saving:
    case SaveSceneDocumentStatus::PendingNativeDialog:
        return PendingSaveFollowUp::Wait;
    case SaveSceneDocumentStatus::SaveAsRequired:
        return PendingSaveFollowUp::SaveAsRequired;
    case SaveSceneDocumentStatus::Cancelled:
        return PendingSaveFollowUp::Cancelled;
    case SaveSceneDocumentStatus::Failed:
        return PendingSaveFollowUp::Failed;
    }
    return PendingSaveFollowUp::Failed;
}

[[nodiscard]] auto IncompleteSaveMessage(SaveSceneDocumentStatus status) -> std::string {
    switch (status) {
    case SaveSceneDocumentStatus::Accepted:
        return "Scene save was accepted and is not committed";
    case SaveSceneDocumentStatus::Saving:
        return "Scene save is still committing";
    case SaveSceneDocumentStatus::Failed:
        return "Scene save failed";
    case SaveSceneDocumentStatus::Saved:
    case SaveSceneDocumentStatus::SaveAsRequired:
    case SaveSceneDocumentStatus::PendingNativeDialog:
    case SaveSceneDocumentStatus::Cancelled:
        return "Scene save did not complete";
    }
    return "Scene save did not complete";
}

} // namespace

auto DocumentController::Initialize(DocumentControllerDesc desc) -> Result<void> {
    desc_ = desc;
    return Validate();
}

void DocumentController::SetFrameSerial(std::uint64_t frameSerial) noexcept {
    frameSerial_ = frameSerial;
}

auto DocumentController::Validate() const -> Result<void> {
    if (desc_.documents == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: documents are required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: edit context is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.serializer == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: serializer is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.binding == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: scene binding is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.projectSession == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: project session is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.sceneEdit == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: scene edit coordinator is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.resources == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: resource registry is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc_.assets == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorDocumentController: asset registry is required",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

void DocumentController::AcquireSceneResources(scene::World& world) {
    DUCT_ASSERT(desc_.resources != nullptr && desc_.assets != nullptr,
                "AcquireSceneResources requires bound resource registries");
    ResourceLease next(*desc_.resources);
    CollectSceneResources(world, *desc_.resources, *desc_.assets, next);
    const auto id = world.GetBakedLightmapAssetId();
    if (!id.IsNull()) {
        auto loaded = desc_.assets->GetPath(id).AndThen([&](auto path) {
            using Handle = resource::Handle<resource::LightmapResource>;
            if (!desc_.resources->GetVFS().Exists(path))
                return Result<Handle>::Err(ErrorCode::ResourceNotFound,
                                           "Surface lightmap payload is unavailable",
                                           ErrorSubsystem::Editor);
            return resource::LoadResourceNow<resource::LightmapResource>(
                *desc_.resources, *desc_.assets,
                resource::LoadRequest::For<resource::LightmapResource>(id));
        });
        if (loaded.IsOk()) {
            next.Hold(id, loaded.Unwrap());
            RefreshSceneLightmap(world, scene_renderer::ComputeSceneLightmapInputRevision(
                                            world, *desc_.assets, *desc_.resources,
                                            desc_.lightingEnvironmentFallback));
        } else {
            ReportLightmapFailure(world, id, loaded.GetError());
        }
    } else
        lightmapFailure_.reset();
    sceneResources_ = std::move(next);
}

void DocumentController::RefreshSceneLightmap(scene::World& world,
                                              std::string_view currentRevision) {
    const auto id = world.GetBakedLightmapAssetId();
    if (id.IsNull())
        return;
    const auto mount = [&]() -> Result<void> {
        DUCT_TRY_ASSIGN(const auto handle, scene_renderer::FindLoadedResourceRef(
                                               resource::Ref<resource::LightmapResource>{id},
                                               *desc_.assets, *desc_.resources));
        DUCT_TRY_ASSIGN(const auto lightmap, desc_.resources->Get(handle));
        DUCT_TRY_ASSIGN(const auto artifact, desc_.assets->GetRegisteredArtifact(id));
        if (const auto* mounted = world.GetLightmaps();
            mounted && mounted->artifactId == artifact) {
            DUCT_TRY_ASSIGN(const bool compatible,
                            scene_renderer::SceneLightmapReceiversMatch(*mounted, *desc_.assets,
                                                                        *desc_.resources, world));
            return compatible ? Result<void>::Ok() : world.SetLightmaps(nullptr);
        }
        std::optional<scene::LightmapBakeSettings> settings;
        std::uint32_t fixedPairs = 0;
        if (const auto catalog = desc_.projectAssets ? desc_.projectAssets->Snapshot() : nullptr) {
            const auto quality = catalog->lightmapQuality.find(id);
            if (quality != catalog->lightmapQuality.end() && quality->second.qualityTier) {
                settings = scene::LightmapBakeSettings{
                    quality->second.texelsPerMeter, quality->second.pageEdge,
                    static_cast<scene::LightmapQuality>(*quality->second.qualityTier)};
                fixedPairs = quality->second.pilotPairs == 0 ? quality->second.samplePairs : 0;
            }
        }
        return scene_renderer::MountSceneLightmapAtRevision(
                   lightmap.get(), artifact, *desc_.assets, *desc_.resources, world,
                   currentRevision, scene_renderer::LightmapMountPolicy::AllowStaleLighting,
                   settings, fixedPairs)
            .Map([](auto) {});
    };
    if (auto mounted = mount(); mounted.IsErr())
        ReportLightmapFailure(world, id, mounted.GetError());
    else
        lightmapFailure_.reset();
}

void DocumentController::ReportLightmapFailure(scene::World& world, core::AssetId asset,
                                               const Error& error) {
    (void)world.SetLightmaps(nullptr);
    const LightmapFailure failure{asset, error.Code(), std::string(error.Message())};
    if (lightmapFailure_ == failure)
        return;
    lightmapFailure_ = failure;
    log::WriteErrorAt(log::Level::Warn, kLogCategory, __FILE__, __LINE__,
                      Error{error}.WithContext("Surface lightmap " + core::FormatGuid(asset) +
                                               " was not mounted"));
}

void DocumentController::SetLightingEnvironmentFallback(
    std::optional<scene_renderer::RenderSceneEnvironmentFallback> fallback) noexcept {
    desc_.lightingEnvironmentFallback = fallback;
}

auto DocumentController::LightingEnvironmentFallback() const noexcept
    -> std::optional<scene_renderer::RenderSceneEnvironmentFallback> {
    return desc_.lightingEnvironmentFallback;
}

auto DocumentController::ResolveSceneWorld(scene::World* sceneWorldOverride) const
    -> scene::World* {
    if (sceneWorldOverride != nullptr) {
        return sceneWorldOverride;
    }
    if (desc_.editContext == nullptr) {
        return nullptr;
    }
    return desc_.editContext->sceneWorld;
}

auto DocumentController::SyncBindingFromActiveDocument(scene::World* sceneWorldOverride)
    -> Result<void> {
    if (auto valid = Validate(); valid.IsErr()) {
        return valid;
    }
    auto* active = desc_.documents->GetActiveDocument();
    if (active == nullptr || dynamic_cast<SceneDocument*>(active) == nullptr) {
        return Result<void>::Ok();
    }
    return MakeSceneDocumentController(sceneWorldOverride).SyncBindingFromActiveDocument();
}

auto DocumentController::MakeSceneDocumentController(scene::World* sceneWorldOverride)
    -> SceneDocumentController {
    auto* editContext = desc_.editContext;
    return SceneDocumentController(SceneDocumentControllerDesc{
        .documents = desc_.documents,
        .sceneWorld = ResolveSceneWorld(sceneWorldOverride),
        .serializer = desc_.serializer,
        .commandStack = editContext != nullptr ? &editContext->commandStack : nullptr,
        .sceneEdit = desc_.sceneEdit,
        .binding = desc_.binding,
        .projectSession = desc_.projectSession,
        .projectAssets = desc_.projectAssets,
    });
}

auto DocumentController::ActiveSceneDocumentForDialog() const -> Result<SceneDocument*> {
    if (auto valid = Validate(); valid.IsErr()) {
        return Result<SceneDocument*>::Err(std::move(valid).TakeError());
    }
    auto* activeDoc = desc_.documents->GetActiveDocument();
    if (activeDoc == nullptr) {
        return Result<SceneDocument*>::Err(ErrorCode::InvalidState,
                                           "EditorDocumentController: no active document",
                                           duct::ErrorSubsystem::Editor);
    }
    auto* sceneDoc = dynamic_cast<SceneDocument*>(activeDoc);
    if (sceneDoc == nullptr) {
        return Result<SceneDocument*>::Err(
            ErrorCode::InvalidData, "EditorDocumentController: active document is not a scene",
            duct::ErrorSubsystem::Editor);
    }
    return Result<SceneDocument*>::Ok(sceneDoc);
}

auto DocumentController::BuildSaveSceneDialogDesc(platform::Window& ownerWindow)
    -> Result<platform::NativeFileDialogDesc> {
    auto sceneDoc = ActiveSceneDocumentForDialog();
    if (sceneDoc.IsErr()) {
        return Result<platform::NativeFileDialogDesc>::Err(std::move(sceneDoc).TakeError());
    }

    platform::NativeFileDialogDesc dialogDesc;
    dialogDesc.owner = &ownerWindow;
    dialogDesc.title = "Save Scene As";
    dialogDesc.filters.push_back(SceneFileFilter());
    dialogDesc.initialDirectory =
        SceneDialogInitialDirectory(*sceneDoc.Unwrap(), *desc_.projectSession);
    dialogDesc.defaultFileName = SceneDialogDefaultFileName(*sceneDoc.Unwrap());
    return Result<platform::NativeFileDialogDesc>::Ok(std::move(dialogDesc));
}

auto DocumentController::BuildOpenSceneDialogDesc(platform::Window& ownerWindow)
    -> Result<platform::NativeFileDialogDesc> {
    auto sceneDoc = ActiveSceneDocumentForDialog();
    if (sceneDoc.IsErr()) {
        return Result<platform::NativeFileDialogDesc>::Err(std::move(sceneDoc).TakeError());
    }

    platform::NativeFileDialogDesc dialogDesc;
    dialogDesc.owner = &ownerWindow;
    dialogDesc.title = "Open Scene";
    dialogDesc.filters.push_back(SceneFileFilter());
    dialogDesc.initialDirectory =
        SceneDialogInitialDirectory(*sceneDoc.Unwrap(), *desc_.projectSession);
    return Result<platform::NativeFileDialogDesc>::Ok(std::move(dialogDesc));
}

auto DocumentController::SaveSceneAsWithDialog(platform::Window* ownerWindow,
                                               scene::World* sceneWorldOverride)
    -> Result<SaveSceneDocumentStatus> {
    (void)sceneWorldOverride;
    DUCT_TRY(BeginSaveSceneAsDialog(ownerWindow, PendingNativeDialogContinuation::None));
    return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::PendingNativeDialog);
}

auto DocumentController::SaveSceneNow(platform::Window* ownerWindow,
                                      scene::World* sceneWorldOverride)
    -> Result<SaveSceneDocumentStatus> {
    auto saved = MakeSceneDocumentController(sceneWorldOverride).SaveActiveScene();
    if (saved.IsErr()) {
        return saved;
    }
    if (saved.Unwrap() == SaveSceneDocumentStatus::SaveAsRequired) {
        DUCT_TRY(BeginSaveSceneAsDialog(ownerWindow, PendingNativeDialogContinuation::None));
        return Result<SaveSceneDocumentStatus>::Ok(SaveSceneDocumentStatus::PendingNativeDialog);
    }
    return saved;
}

auto DocumentController::OpenSceneWithDialog(platform::Window* ownerWindow,
                                             OpenSceneDirtyPolicy dirtyPolicy,
                                             scene::World* sceneWorldOverride)
    -> Result<OpenSceneDocumentStatus> {
    if (ownerWindow == nullptr) {
        return Result<OpenSceneDocumentStatus>::Err(ErrorCode::InvalidData,
                                                    "Open Scene requires a platform window",
                                                    duct::ErrorSubsystem::Editor);
    }
    (void)sceneWorldOverride;
    DUCT_TRY(BeginOpenSceneDialog(ownerWindow, dirtyPolicy));
    return Result<OpenSceneDocumentStatus>::Ok(OpenSceneDocumentStatus::PendingNativeDialog);
}

auto DocumentController::RequestOpenScene(platform::Window* ownerWindow) -> Result<void> {
    if (HasUnsavedDocument()) {
        if (!pendingClose_.has_value() && !pendingDocumentAction_.has_value()) {
            pendingDocumentAction_ = PendingDocumentActionState{
                .kind = PendingDocumentActionKind::OpenScene,
                .requestedAtFrame = frameSerial_,
            };
        }
        return Result<void>::Ok();
    }

    auto opened = OpenSceneWithDialog(ownerWindow, OpenSceneDirtyPolicy::RequireClean);
    if (opened.IsErr()) {
        return Result<void>::Err(std::move(opened).TakeError());
    }
    return Result<void>::Ok();
}

auto DocumentController::BeginSaveSceneAsDialog(platform::Window* ownerWindow,
                                                PendingNativeDialogContinuation continuation)
    -> Result<void> {
    if (pendingNativeDialog_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "A native editor dialog is already open",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ownerWindow == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Save Scene As requires a platform window",
                                 duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(desc_.sceneEdit->NotifyModalOpening());
    auto descResult = BuildSaveSceneDialogDesc(*ownerWindow);
    if (descResult.IsErr()) {
        return Result<void>::Err(std::move(descResult).TakeError());
    }
    auto operation = platform::BeginSaveFileDialog(descResult.Unwrap());
    if (operation.IsErr()) {
        return Result<void>::Err(std::move(operation).TakeError());
    }

    pendingNativeDialog_ = PendingNativeDialogState{
        .kind = PendingNativeDialogKind::SaveSceneAs,
        .operation = operation.Unwrap(),
        .continuation = continuation,
        .requestedAtFrame = frameSerial_,
    };
    return Result<void>::Ok();
}

auto DocumentController::BeginOpenSceneDialog(platform::Window* ownerWindow,
                                              OpenSceneDirtyPolicy dirtyPolicy) -> Result<void> {
    if (pendingNativeDialog_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "A native editor dialog is already open",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ownerWindow == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "Open Scene requires a platform window",
                                 duct::ErrorSubsystem::Editor);
    }
    auto descResult = BuildOpenSceneDialogDesc(*ownerWindow);
    if (descResult.IsErr()) {
        return Result<void>::Err(std::move(descResult).TakeError());
    }
    auto operation = platform::BeginOpenFileDialog(descResult.Unwrap());
    if (operation.IsErr()) {
        return Result<void>::Err(std::move(operation).TakeError());
    }

    pendingNativeDialog_ = PendingNativeDialogState{
        .kind = PendingNativeDialogKind::OpenScene,
        .operation = operation.Unwrap(),
        .openPolicy = dirtyPolicy,
        .requestedAtFrame = frameSerial_,
    };
    return Result<void>::Ok();
}

auto DocumentController::HasUnsavedDocument() const noexcept -> bool {
    if (desc_.documents == nullptr) {
        return false;
    }
    for (const auto handle : desc_.documents->DocumentHandles()) {
        auto document = desc_.documents->Get(handle);
        if (document.IsOk() && document.Unwrap() != nullptr && document.Unwrap()->IsDirty()) {
            return true;
        }
    }
    return false;
}

bool DocumentController::HasPendingNativeDialog() const noexcept {
    return pendingNativeDialog_.has_value();
}

auto DocumentController::CanSaveSceneNow() const noexcept -> bool {
    if (desc_.documents == nullptr) {
        return false;
    }
    const auto* activeDoc = desc_.documents->GetActiveDocument();
    return activeDoc != nullptr && activeDoc->IsDirty();
}

void DocumentController::RecordPendingCloseError(std::string message) {
    if (pendingClose_.has_value()) {
        pendingClose_->errorMessage = std::move(message);
    }
}

void DocumentController::RecordPendingDocumentActionError(std::string message) {
    if (pendingDocumentAction_.has_value()) {
        pendingDocumentAction_->errorMessage = std::move(message);
    }
}

auto DocumentController::RequestApplicationQuit(app::EngineContext& engine, const char* operation)
    -> Result<void> {
    if (engine.applicationControl == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + ": application control is required",
                                 duct::ErrorSubsystem::Editor);
    }
    engine.applicationControl->RequestQuit();
    return Result<void>::Ok();
}

auto DocumentController::RequestClose(CloseRequestSource source) -> app::CloseDecision {
    if (pendingNativeDialog_.has_value()) {
        closeDeferredByNativeDialog_ = source;
        return app::CloseDecision::Defer;
    }
    if (!HasUnsavedDocument()) {
        pendingClose_.reset();
        return app::CloseDecision::Proceed;
    }

    if (!pendingClose_.has_value()) {
        pendingDocumentAction_.reset();
        pendingClose_ = PendingCloseState{
            .source = source,
            .requestedAtFrame = frameSerial_,
        };
    }
    return app::CloseDecision::Defer;
}

auto DocumentController::RequestOperatingSystemShutdown(app::EngineContext& engine)
    -> app::CloseDecision {
    if (!HasUnsavedDocument()) {
        pendingClose_.reset();
        return app::CloseDecision::Proceed;
    }

    auto saved = MakeSceneDocumentController(engine.sceneWorld).SaveActiveScene();
    if (saved.IsErr()) {
        DUCT_LOG_WARN(kLogCategory,
                      "Operating system shutdown: unsaved scene could not be saved: %s",
                      std::string(saved.GetError().Message()).c_str());
        return app::CloseDecision::Proceed;
    }

    switch (ClassifyPendingSaveStatus(saved.Unwrap())) {
    case PendingSaveFollowUp::Completed:
        return app::CloseDecision::Proceed;
    case PendingSaveFollowUp::Wait:
        return app::CloseDecision::Defer;
    case PendingSaveFollowUp::SaveAsRequired:
    case PendingSaveFollowUp::Cancelled:
    case PendingSaveFollowUp::Failed:
        DUCT_LOG_WARN(kLogCategory,
                      "Operating system shutdown: discarding unsaved scene changes: %s",
                      IncompleteSaveMessage(saved.Unwrap()).c_str());
        return app::CloseDecision::Proceed;
    }
    return app::CloseDecision::Proceed;
}

auto DocumentController::CompletePendingClose(app::EngineContext& engine, PendingCloseAction action)
    -> Result<void> {
    if (!pendingClose_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "No pending editor close request",
                                 duct::ErrorSubsystem::Editor);
    }

    switch (action) {
    case PendingCloseAction::Cancel:
        pendingClose_.reset();
        return Result<void>::Ok();

    case PendingCloseAction::DiscardChanges: {
        auto quit = RequestApplicationQuit(engine, "DiscardChanges close");
        if (quit.IsErr()) {
            RecordPendingCloseError(std::string(quit.GetError().Message()));
            return quit;
        }
        pendingClose_.reset();
        return Result<void>::Ok();
    }

    case PendingCloseAction::SaveAndClose: {
        auto saved = MakeSceneDocumentController(engine.sceneWorld).SaveActiveScene();
        if (saved.IsErr()) {
            const std::string message =
                "Save before close failed: " + std::string(saved.GetError().Message());
            RecordPendingCloseError(message);
            return Result<void>::Err(std::move(saved).TakeError().Code(), message,
                                     duct::ErrorSubsystem::Editor);
        }
        switch (ClassifyPendingSaveStatus(saved.Unwrap())) {
        case PendingSaveFollowUp::Cancelled:
            RecordPendingCloseError({});
            return Result<void>::Ok();
        case PendingSaveFollowUp::SaveAsRequired: {
            auto begun = BeginSaveSceneAsDialog(engine.window,
                                                PendingNativeDialogContinuation::CloseAfterSave);
            if (begun.IsErr()) {
                const std::string message =
                    "Save before close failed: " + std::string(begun.GetError().Message());
                RecordPendingCloseError(message);
                return Result<void>::Err(std::move(begun).TakeError().Code(), message,
                                         duct::ErrorSubsystem::Editor);
            }
            return Result<void>::Ok();
        }
        case PendingSaveFollowUp::Wait:
            return Result<void>::Ok();
        case PendingSaveFollowUp::Failed: {
            const std::string message =
                "Save before close failed: " + IncompleteSaveMessage(saved.Unwrap());
            RecordPendingCloseError(message);
            return Result<void>::Err(ErrorCode::InvalidState, message,
                                     duct::ErrorSubsystem::Editor);
        }
        case PendingSaveFollowUp::Completed:
            break;
        }
        auto quit = RequestApplicationQuit(engine, "SaveAndClose close");
        if (quit.IsErr()) {
            RecordPendingCloseError(std::string(quit.GetError().Message()));
            return quit;
        }
        pendingClose_.reset();
        return Result<void>::Ok();
    }
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown pending close action",
                             duct::ErrorSubsystem::Editor);
}

auto DocumentController::CompletePendingDocumentAction(platform::Window* ownerWindow,
                                                       DirtyDecisionAction action) -> Result<void> {
    if (!pendingDocumentAction_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState, "No pending editor document action",
                                 duct::ErrorSubsystem::Editor);
    }

    switch (action) {
    case DirtyDecisionAction::Cancel:
        pendingDocumentAction_.reset();
        return Result<void>::Ok();

    case DirtyDecisionAction::DiscardChanges: {
        auto begun = BeginOpenSceneDialog(ownerWindow, OpenSceneDirtyPolicy::ReplaceDirty);
        if (begun.IsErr()) {
            RecordPendingDocumentActionError(std::string(begun.GetError().Message()));
            return Result<void>::Err(std::move(begun).TakeError());
        }
        return Result<void>::Ok();
    }

    case DirtyDecisionAction::SaveAndContinue: {
        auto saved = MakeSceneDocumentController().SaveActiveScene();
        if (saved.IsErr()) {
            const std::string message =
                "Save before opening scene failed: " + std::string(saved.GetError().Message());
            RecordPendingDocumentActionError(message);
            return Result<void>::Err(std::move(saved).TakeError().Code(), message,
                                     duct::ErrorSubsystem::Editor);
        }
        switch (ClassifyPendingSaveStatus(saved.Unwrap())) {
        case PendingSaveFollowUp::Cancelled:
            RecordPendingDocumentActionError({});
            return Result<void>::Ok();
        case PendingSaveFollowUp::SaveAsRequired: {
            auto begun = BeginSaveSceneAsDialog(
                ownerWindow, PendingNativeDialogContinuation::OpenSceneAfterSave);
            if (begun.IsErr()) {
                const std::string message =
                    "Save before opening scene failed: " + std::string(begun.GetError().Message());
                RecordPendingDocumentActionError(message);
                return Result<void>::Err(std::move(begun).TakeError().Code(), message,
                                         duct::ErrorSubsystem::Editor);
            }
            return Result<void>::Ok();
        }
        case PendingSaveFollowUp::Wait:
            return Result<void>::Ok();
        case PendingSaveFollowUp::Failed: {
            const std::string message =
                "Save before opening scene failed: " + IncompleteSaveMessage(saved.Unwrap());
            RecordPendingDocumentActionError(message);
            return Result<void>::Err(ErrorCode::InvalidState, message,
                                     duct::ErrorSubsystem::Editor);
        }
        case PendingSaveFollowUp::Completed:
            break;
        }

        auto begun = BeginOpenSceneDialog(ownerWindow, OpenSceneDirtyPolicy::RequireClean);
        if (begun.IsErr()) {
            RecordPendingDocumentActionError(std::string(begun.GetError().Message()));
            return Result<void>::Err(std::move(begun).TakeError());
        }
        return Result<void>::Ok();
    }
    }

    return Result<void>::Err(ErrorCode::InvalidData, "Unknown pending document action",
                             duct::ErrorSubsystem::Editor);
}

auto DocumentController::CompletePendingDirtyDecision(app::EngineContext& engine,
                                                      DirtyDecisionAction action) -> Result<void> {
    if (pendingClose_.has_value()) {
        switch (action) {
        case DirtyDecisionAction::Cancel:
            return CompletePendingClose(engine, PendingCloseAction::Cancel);
        case DirtyDecisionAction::DiscardChanges:
            return CompletePendingClose(engine, PendingCloseAction::DiscardChanges);
        case DirtyDecisionAction::SaveAndContinue:
            return CompletePendingClose(engine, PendingCloseAction::SaveAndClose);
        }
    }
    if (pendingDocumentAction_.has_value()) {
        return CompletePendingDocumentAction(engine.window, action);
    }
    return Result<void>::Ok();
}

auto DocumentController::AdvancePendingNativeDialog(app::EngineContext& engine) -> Result<void> {
    if (!pendingNativeDialog_.has_value()) {
        return Result<void>::Ok();
    }

    auto processDeferredClose = [this, &engine]() -> Result<void> {
        if (!closeDeferredByNativeDialog_.has_value()) {
            return Result<void>::Ok();
        }

        const auto source = *closeDeferredByNativeDialog_;
        closeDeferredByNativeDialog_.reset();
        if (HasUnsavedDocument()) {
            pendingClose_ = PendingCloseState{
                .source = source,
                .requestedAtFrame = frameSerial_,
            };
            return Result<void>::Ok();
        }
        return RequestApplicationQuit(engine, "deferred close after native dialog");
    };

    auto polled = pendingNativeDialog_->operation.Poll();
    if (polled.IsErr()) {
        const std::string message = std::string(polled.GetError().Message());
        if (pendingClose_.has_value()) {
            RecordPendingCloseError(message);
        } else if (pendingDocumentAction_.has_value()) {
            RecordPendingDocumentActionError(message);
        } else {
            pendingNativeDialog_.reset();
            return Result<void>::Err(std::move(polled).TakeError().Code(), message,
                                     duct::ErrorSubsystem::Editor);
        }
        pendingNativeDialog_.reset();
        return Result<void>::Ok();
    }

    const auto pollValue = polled.Unwrap();
    if (pollValue.status == platform::NativeDialogOperationStatus::Pending) {
        return Result<void>::Ok();
    }

    const auto state = *pendingNativeDialog_;
    pendingNativeDialog_.reset();

    if (state.kind == PendingNativeDialogKind::SaveSceneAs) {
        auto saved =
            MakeSceneDocumentController(engine.sceneWorld).SaveActiveSceneAs(pollValue.path);
        if (saved.IsErr()) {
            const std::string message = std::string(saved.GetError().Message());
            if (pendingClose_.has_value()) {
                RecordPendingCloseError(message);
            } else if (pendingDocumentAction_.has_value()) {
                RecordPendingDocumentActionError(message);
            } else {
                return Result<void>::Err(std::move(saved).TakeError().Code(), message,
                                         duct::ErrorSubsystem::Editor);
            }
            return Result<void>::Ok();
        }

        if (saved.Unwrap() == SaveSceneDocumentStatus::Cancelled) {
            if (pendingClose_.has_value()) {
                RecordPendingCloseError({});
            } else if (pendingDocumentAction_.has_value()) {
                RecordPendingDocumentActionError({});
            }
            return processDeferredClose();
        }

        const auto followUp = ClassifyPendingSaveStatus(saved.Unwrap());
        if (followUp == PendingSaveFollowUp::Wait) {
            return Result<void>::Ok();
        }
        if (followUp != PendingSaveFollowUp::Completed) {
            const std::string message = IncompleteSaveMessage(saved.Unwrap());
            if (pendingClose_.has_value()) {
                RecordPendingCloseError(message);
            } else if (pendingDocumentAction_.has_value()) {
                RecordPendingDocumentActionError(message);
            } else {
                return Result<void>::Err(ErrorCode::InvalidState, message,
                                         duct::ErrorSubsystem::Editor);
            }
            return Result<void>::Ok();
        }

        if (state.continuation == PendingNativeDialogContinuation::CloseAfterSave) {
            auto quit = RequestApplicationQuit(engine, "SaveAs continuation close");
            if (quit.IsErr()) {
                RecordPendingCloseError(std::string(quit.GetError().Message()));
                return quit;
            }
            pendingClose_.reset();
        } else if (state.continuation == PendingNativeDialogContinuation::OpenSceneAfterSave) {
            auto begun = BeginOpenSceneDialog(engine.window, OpenSceneDirtyPolicy::RequireClean);
            if (begun.IsErr()) {
                RecordPendingDocumentActionError(std::string(begun.GetError().Message()));
                return Result<void>::Err(std::move(begun).TakeError());
            }
            return Result<void>::Ok();
        }
    } else {
        auto opened = MakeSceneDocumentController(engine.sceneWorld)
                          .OpenScene(pollValue.path, state.openPolicy);
        if (opened.IsErr()) {
            const std::string message = std::string(opened.GetError().Message());
            if (pendingDocumentAction_.has_value()) {
                RecordPendingDocumentActionError(message);
                return Result<void>::Ok();
            }
            return Result<void>::Err(std::move(opened).TakeError().Code(), message,
                                     duct::ErrorSubsystem::Editor);
        }
        LogSceneLoadReport(opened.Unwrap().report);
        DUCT_ASSERT(engine.sceneWorld != nullptr, "Open scene resource load requires a SceneWorld");
        AcquireSceneResources(*engine.sceneWorld);
        pendingDocumentAction_.reset();
    }
    return processDeferredClose();
}

auto DocumentController::PendingClose() const noexcept -> const std::optional<PendingCloseState>& {
    return pendingClose_;
}

auto DocumentController::PendingDocumentAction() const noexcept
    -> const std::optional<PendingDocumentActionState>& {
    return pendingDocumentAction_;
}

} // namespace duct::editor
