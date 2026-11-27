#include "editor_lighting_bake_internal.h"

#include "editor-app/app/product/editor_irradiance_bake_processor.h"
#include "editor-app/app/product/editor_lightmap_bake.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/core/math/packing.h"
#include "engine/core/profiler/profiler.h"
#include "engine/ecs/world.h"
#include "engine/platform/timer.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_relocation.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "lightmap_bake_stream.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <map>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace duct::editor {

auto LightingBake::Impl::ClearSessionLightmaps() -> Result<void> {
    if (observed && observed->documentGeneration() == observedGeneration) {
        const auto* mounted = observed->world->GetLightmaps();
        if (mounted && mounted->artifactId.IsNull())
            return observed->world->SetLightmaps(nullptr);
    }
    return Result<void>::Ok();
}

auto LightingBake::Impl::PublishingLightmap() const noexcept -> bool {
    return publication && !targets.empty() &&
           targets.front().kind == resource::asset_kind_ids::kSurfaceLightmap;
}

auto LightingBake::Impl::PublicationReceipt() const noexcept -> const AssetOperationReceipt* {
    if (!publication)
        return nullptr;
    const auto* receipt =
        std::get_if<std::shared_ptr<const AssetOperationReceipt>>(&publication->stage);
    return receipt ? receipt->get() : nullptr;
}

auto LightingBake::Impl::IrradianceIdentity(std::span<const resource::IrradianceVolumeData> data)
    -> std::string {
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::string_view> identities;
    for (const auto& item : data) {
        const auto id = item->description.volumeId;
        identities.emplace(std::pair{id.hi, id.lo}, item->contentIdentity);
    }
    std::string result;
    for (const auto& [id, identity] : identities) {
        result += core::FormatGuid(core::SceneEntityId{id.first, id.second});
        result += ":";
        result += identity;
        result += ";";
    }
    return result;
}

void LightingBake::Impl::AdoptIrradiance(std::vector<resource::IrradianceVolumeData> data) {
    adoptedIrradiance = std::move(data);
    irradianceIdentity = IrradianceIdentity(adoptedIrradiance);
}

auto LightingBake::Impl::ReadInputs(const LightingBakeRequest& next) const
    -> Result<InputSnapshot> {
    DUCT_PROFILE_SCOPE("Read lighting bake inputs", duct::profiler::Owner::Editor);
    InputSnapshot input;
    auto inputStatus = Result<void>::Ok();
    next.world->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
        [&](auto entity, const auto& volume) {
            if (inputStatus.IsErr())
                return;
            const auto id = *next.world->GetSceneId(entity);
            resource::IrradianceVolumeData data;
            for (const auto& old : adoptedIrradiance)
                if (old->description.volumeId == id)
                    data = old;
            if (!volume.irradiance.IsNull()) {
                auto loaded =
                    scene_renderer::FindLoadedResourceRef(volume.irradiance, assets, resources);
                if (loaded.IsOk()) {
                    input.authored.push_back(loaded.Unwrap());
                    auto resource = resources.Get(loaded.Unwrap());
                    if (resource.IsErr()) {
                        inputStatus = Result<void>::Err(std::move(resource).TakeError());
                        return;
                    }
                    const auto& desc = resource.Unwrap().get().GetDesc();
                    if (!data)
                        data = desc.volumeId == id ? resource.Unwrap().get().GetData()
                                                   : resource::IrradianceVolumeData{};
                }
            }
            if (data)
                input.irradiance.push_back(std::move(data));
        });
    DUCT_TRY(std::move(inputStatus));
    input.irradianceIdentity = IrradianceIdentity(input.irradiance);
    std::optional<ReflectionLightmapInput> selectedLightmap;
    if (const auto* mounted = next.world->GetLightmaps();
        mounted && AdoptingLightmap(mounted->artifactId))
        selectedLightmap = requestInputs.reflectionLightmap;
    input.physical =
        CaptureLightingBakeInputs(*next.world, assets, resources, input.irradianceIdentity,
                                  next.environmentFallback, std::move(selectedLightmap));
    return Result<InputSnapshot>::Ok(std::move(input));
}

void LightingBake::Impl::AdoptInputs(InputSnapshot input) {
    inputs = std::move(input.physical);
    adoptedIrradiance = std::move(input.irradiance);
    authoredIrradiance = input.authored;
    irradianceIdentity = std::move(input.irradianceIdentity);
}

auto LightingBake::Impl::PublishedArtifact(core::AssetId id) const noexcept -> core::ArtifactId {
    const auto* receipt = PublicationReceipt();
    if (!receipt)
        return {};
    const auto found = std::ranges::find(receipt->artifacts, id, &resource::ManifestEntry::assetId);
    return found == receipt->artifacts.end() ? core::ArtifactId{} : found->artifactId;
}

auto LightingBake::Impl::PublishedLightmapArtifact() const noexcept -> core::ArtifactId {
    return PublishingLightmap() ? PublishedArtifact(targets.front().assetId) : core::ArtifactId{};
}

auto LightingBake::Impl::RegisteredArtifact(core::AssetId id) const -> core::ArtifactId {
    const auto artifact = assets.GetRegisteredArtifact(id);
    return artifact.IsOk() ? artifact.Unwrap() : core::ArtifactId{};
}

auto LightingBake::Impl::AdoptingLightmap(core::ArtifactId artifact) const noexcept -> bool {
    return !artifact.IsNull() && artifact == PublishedLightmapArtifact();
}

void LightingBake::Impl::SelectReflectionInputs(ReflectionLightmapInput selection) {
    inputs.SelectReflectionInputs(irradianceIdentity, selection);
    requestInputs.SelectReflectionInputs(irradianceIdentity, std::move(selection));
}

auto LightingBake::Impl::AdoptMountedLightmap() -> Result<void> {
    auto mounted = request->world->ShareLightmaps();
    auto selection = ReflectionLightmapInput::From(mounted.get(), requestInputs.lightmaps);
    if (frozen)
        DUCT_TRY(frozen->SetMountedLightmap(std::move(mounted)));
    SelectReflectionInputs(std::move(selection));
    return Result<void>::Ok();
}

auto LightingBake::Impl::Current(bool irradianceOnly) -> bool {
    if (!request || request->documentGeneration() != generation)
        return false;
    if (request->document->Source().sourceAssetId.value_or(core::AssetId{}) != sourceScene)
        return false;
    for (const auto& [id, path] : dependencies) {
        auto now = assets.GetPath(id);
        if (now.IsErr() || now.Unwrap() != path)
            return false;
    }
    const bool checkingLightmap =
        !irradianceOnly &&
        (bakeReflections || lightmapPreparation || lightmapInput || lightmapWork ||
         pendingLightmapMount || pendingLightmapPublication || PublishingLightmap());
    if (checkingLightmap) {
        const auto selection =
            ReflectionLightmapInput::From(request->world->GetLightmaps(), requestInputs.lightmaps);
        if (selection != requestInputs.reflectionLightmap && !AdoptingLightmap(selection.artifact))
            return false;
    }
    const auto edited = request->document->CommandStack().SourceEditSequence();
    if (edited != verifiedEditSequence) {
        auto currentInputs = ReadInputs(*request);
        if (currentInputs.IsErr())
            return false;
        const auto& input = currentInputs.Unwrap();
        if (((irradianceOnly || bakeIrradiance || bakeReflections) &&
             input.physical.irradiance != requestInputs.irradiance) ||
            (!irradianceOnly && bakeReflections &&
             input.physical.reflections != requestInputs.reflections) ||
            (checkingLightmap && input.physical.lightmaps != requestInputs.lightmaps))
            return false;
        if (!irradianceOnly)
            verifiedEditSequence = edited;
    }
    return true;
}

auto LightingBake::Impl::CheckPublication() const -> Result<bool> {
    const auto* completed = PublicationReceipt();
    if (!completed || !completed->terminal)
        return Result<bool>::Ok(false);
    const auto& receipt = *completed;
    const auto snapshot = publication->owner->Snapshot();
    if (receipt.catalogState != AssetCatalogState::Published ||
        receipt.commitState != AssetCommitState::Committed || receipt.catalogRevision == 0 ||
        !snapshot || receipt.sessionEpoch != snapshot->sessionEpoch) {
        const auto error =
            receipt.catalogError ? *receipt.catalogError
            : receipt.writeError
                ? *receipt.writeError
                : Error{ErrorCode::InvalidState, "Bake publication did not reach runtime adoption",
                        ErrorSubsystem::Editor};
        return Result<bool>::Err(Error{error});
    }
    for (const auto& target : targets) {
        const auto expected =
            std::ranges::find(receipt.artifacts, target.assetId, &resource::ManifestEntry::assetId);
        const auto adopted = std::ranges::find_if(snapshot->catalog.assets, [&](const auto& item) {
            return item.assetId == target.assetId;
        });
        if (expected == receipt.artifacts.end() || adopted == snapshot->catalog.assets.end() ||
            !adopted->artifact || adopted->artifact->artifactId != expected->artifactId ||
            adopted->artifact->latestOutputPath != expected->path)
            return Result<bool>::Err(ErrorCode::InvalidState,
                                     "Bake adoption no longer matches its publication",
                                     ErrorSubsystem::Editor);
    }
    return Result<bool>::Ok(true);
}

void LightingBake::Impl::AcceptPublication() {
    for (const auto& target : targets) {
        observedBakeArtifacts[target.assetId] = PublishedArtifact(target.assetId);
        if (target.kind == resource::asset_kind_ids::kIrradianceVolume)
            publishedVolumes.insert(target.entity);
        else if (target.kind == resource::asset_kind_ids::kReflectionProbe)
            publishedProbes.insert(target.entity);
    }
    status.published = current &&
                       std::ranges::all_of(current->probes,
                                           [&](const auto& probe) {
                                               return publishedProbes.contains(probe.sceneEntity);
                                           }) &&
                       std::ranges::all_of(current->irradiance, [&](const auto& data) {
                           return publishedVolumes.contains(data->description.volumeId);
                       });
    status.saving = false;
    publication.reset();
}

class LightingBake::ReferencesCommand final : public editor_framework::ICommand {
  public:
    struct Entry {
        core::SceneEntityId entity;
        core::AssetId before, after;
        resource::AssetKindId kind = resource::asset_kind_ids::kReflectionProbe;
    };
    ReferencesCommand(std::vector<Entry> entries, DocumentController& resources,
                      LightingBake* clearPreview = nullptr)
        : entries_(std::move(entries)), resources_(resources), clearPreview_(clearPreview) {}
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override {
        return Set(ctx, false);
    }
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override {
        return Set(ctx, true);
    }
    auto Label() const -> std::string_view override {
        return clearPreview_ ? "Clear Baked Lighting" : "Bake Lighting";
    }
    auto ChangesSourceInputs() const noexcept -> bool override { return false; }

  private:
    auto Set(editor_framework::ICommandContext& ctx, bool before) -> Result<void> {
        auto* scene = dynamic_cast<editor_documents::SceneCommandContext*>(&ctx);
        DUCT_ASSERT(scene, "Lighting association requires the Scene command context");
        using Target =
            std::variant<scene::ReflectionProbe*, scene::IrradianceVolume*, scene::World*>;
        std::vector<Target> targets;
        for (const auto& entry : entries_) {
            if (entry.kind == resource::asset_kind_ids::kSurfaceLightmap) {
                targets.emplace_back(&scene->World());
                continue;
            }
            const auto entity = scene->World().FindBySceneId(entry.entity);
            if (!entity)
                return Result<void>::Err(ErrorCode::EntityNotFound,
                                         "Lighting association target no longer exists",
                                         ErrorSubsystem::Editor);
            auto& world = scene->World().GetWorld();
            if (entry.kind == resource::asset_kind_ids::kIrradianceVolume) {
                auto* volume = world.TryGetComponent<scene::IrradianceVolume>(*entity);
                if (!volume)
                    return Result<void>::Err(ErrorCode::EntityNotFound,
                                             "Lighting association target no longer exists",
                                             ErrorSubsystem::Editor);
                targets.emplace_back(volume);
            } else {
                auto* probe = world.TryGetComponent<scene::ReflectionProbe>(*entity);
                if (!probe)
                    return Result<void>::Err(ErrorCode::EntityNotFound,
                                             "Lighting association target no longer exists",
                                             ErrorSubsystem::Editor);
                targets.emplace_back(probe);
            }
        }
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            const auto assign = [&](auto& ref) {
                ref = {};
                ref.assetId = before ? entries_[i].before : entries_[i].after;
            };
            std::visit(
                [&](auto* component) {
                    if constexpr (std::is_same_v<std::remove_pointer_t<decltype(component)>,
                                                 scene::ReflectionProbe>)
                        assign(component->reflection);
                    else if constexpr (std::is_same_v<std::remove_pointer_t<decltype(component)>,
                                                      scene::IrradianceVolume>)
                        assign(component->irradiance);
                    else {
                        const auto id = before ? entries_[i].before : entries_[i].after;
                        component->SetBakedLightmapAssetId(id);
                        if (id.IsNull())
                            (void)component->SetLightmaps(nullptr);
                    }
                },
                targets[i]);
        }
        resources_.AcquireSceneResources(scene->World());
        if (clearPreview_)
            DUCT_TRY(clearPreview_->impl_->DiscardPreview());
        return Result<void>::Ok();
    }
    std::vector<Entry> entries_;
    DocumentController& resources_;
    LightingBake* clearPreview_;
};

auto LightingBake::Publish(ProjectAssets& assets,
                           std::span<const asset_database::LightingBakeTarget> targets)
    -> Result<void> {
    DUCT_TRY(impl_->TimingStage("Publication"));
    std::vector<asset_database::LightingBakeTarget> stageTargets(targets.begin(), targets.end());
    for (auto& target : stageTargets)
        target.inputRevision = target.kind == resource::asset_kind_ids::kIrradianceVolume
                                   ? impl_->completedIrradiance
                                   : impl_->completedReflections;
    targets = stageTargets;
    const auto data = CompleteResources();
    const bool fresh = impl_->Current();
    const bool publishIrradiance = std::ranges::any_of(targets, [](const auto& target) {
        return target.kind == resource::asset_kind_ids::kIrradianceVolume;
    });
    auto gi = publishIrradiance && impl_->current && impl_->current->finalIrradiance
                  ? impl_->current->irradiance
                  : std::vector<resource::IrradianceVolumeData>{};
    const bool encode = std::ranges::any_of(targets, [](const auto& target) {
        return target.kind == resource::asset_kind_ids::kReflectionProbe;
    });
    if (!fresh || impl_->status.phase != LightingBakePhase::Complete ||
        (impl_->request && (impl_->request->mode == LightingBakeMode::Preview)) ||
        (publishIrradiance && gi.empty()) ||
        (encode && (!impl_->bakeReflections || data.empty() || !impl_->current->finalReflections ||
                    impl_->current->reflectionInputs != impl_->requestInputs.reflections)))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Only a current final complete snapshot may be published",
                                 ErrorSubsystem::Editor);
    if (encode) {
        if (!impl_->encoderShader)
            return Result<void>::Err(ErrorCode::NotInitialized,
                                     "Reflection publication requires GPU encoding initialization",
                                     ErrorSubsystem::Editor);
        if (!impl_->encoder) {
            DUCT_TRY_ASSIGN(impl_->encoder, render_runtime::ReflectionCubeEncoder::Create(
                                                impl_->gpu, *impl_->encoderShader));
        }
        if (impl_->encoded.empty()) {
            if (impl_->encoder->IsRetired()) {
                if (!impl_->reflectionWork || !impl_->reflectionWork->captured)
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Complete GPU reflection tier is unavailable for publication",
                        ErrorSubsystem::Editor);
                auto sources = impl_->reflectionWork->images->Sources(
                    static_cast<std::uint32_t>(impl_->request->quality.sampleStages.size() - 1));
                std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> selected;
                for (const auto& target : targets)
                    if (target.kind == resource::asset_kind_ids::kReflectionProbe)
                        selected.insert(target.entity);
                std::erase_if(sources, [&](const auto& source) {
                    return !selected.contains(source.metadata->probeId);
                });
                DUCT_TRY(impl_->encoder->StartGpu(sources));
            }
            impl_->targets.assign(targets.begin(), targets.end());
            impl_->publication.emplace(Impl::Publication{&assets, Impl::EncodingPublication{}});
            impl_->status.saving = true;
            return Result<void>::Ok();
        }
    }
    std::vector<resource::ReflectionProbeData> selected;
    for (const auto& target : targets) {
        if (target.kind != resource::asset_kind_ids::kReflectionProbe)
            continue;
        const auto probe = std::ranges::find_if(
            impl_->encoded, [&](const auto& value) { return value->probeId == target.entity; });
        if (probe == impl_->encoded.end())
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Bake target is not in the complete snapshot",
                                     ErrorSubsystem::Editor);
        selected.push_back(*probe);
    }
    DUCT_TRY_ASSIGN(auto receipt, assets.PublishLightingBake(
                                      {targets.begin(), targets.end()}, std::move(selected),
                                      impl_->status.samples, {}, std::move(gi)));
    impl_->targets.assign(targets.begin(), targets.end());
    impl_->publication.emplace(Impl::Publication{&assets, std::move(receipt)});
    impl_->status.saving = true;
    return Result<void>::Ok();
}

auto LightingBake::Observe(LightingBakeRequest next, bool gestureActive, ProjectAssets& project,
                           std::optional<std::uint64_t> authorEditSequence) -> Result<void> {
    if (impl_->closeProcessorsRequested)
        DUCT_TRY(impl_->CloseProcessors());
    const auto generation = next.documentGeneration();
    const auto sourceScene = next.document->Source().sourceAssetId.value_or(core::AssetId{});
    const bool opening = !impl_->observed || generation != impl_->observedGeneration ||
                         next.document != impl_->observed->document ||
                         next.world != impl_->observed->world ||
                         sourceScene != impl_->observedSourceScene;
    if (opening) {
        DUCT_TRY(Shutdown());
        impl_->status = {};
        impl_->targets.clear();
        impl_->publishedProbes.clear();
        impl_->publishedVolumes.clear();
        impl_->inputs = {};
        impl_->hadLinkedReflections = false;
        impl_->completedIrradiance.clear();
        impl_->completedReflections.clear();
        impl_->authoredIrradiance = {};
        impl_->AdoptIrradiance({});
        impl_->assetInputsChanged = false;
        impl_->lightmapAssetsChanged = false;
        impl_->volumeAssetsChanged = false;
        impl_->reflectionAssetsChanged = false;
        impl_->observedBakeArtifacts.clear();
    }
    const auto inputKey = [&]() -> std::optional<Impl::ObservedInputsKey> {
        if (!authorEditSequence)
            return std::nullopt;
        const auto* mounted = next.world->GetLightmaps();
        return Impl::ObservedInputsKey{
            .editSequence = *authorEditSequence,
            .catalogRevision = project.Snapshot() ? project.Snapshot()->revision : 0,
            .fallback = next.environmentFallback ? next.environmentFallback->environmentAssetId
                                                 : core::AssetId{},
            .drawFallbackSkybox = next.environmentFallback && next.environmentFallback->drawSkybox,
            .bakedLightmap = next.world->GetBakedLightmapAssetId(),
            .mounted = mounted,
            .mountedArtifact = mounted ? mounted->artifactId : core::ArtifactId{},
            .mountedAtlas = mounted ? mounted->atlas : decltype(scene::LightmapSet::atlas){}};
    };
    const auto key = inputKey();
    const bool refresh = opening || !key || key != impl_->observedInputsKey || gestureActive ||
                         impl_->observedGestureActive || impl_->assetInputsChanged ||
                         impl_->lightmapAssetsChanged || impl_->volumeAssetsChanged ||
                         impl_->reflectionAssetsChanged;
    if (refresh) {
        const auto validateMount = [&]() -> Result<void> {
            const auto* mounted = next.world->GetLightmaps();
            if (!mounted)
                return Result<void>::Ok();
            auto compatible = scene_renderer::SceneLightmapReceiversMatch(
                *mounted, impl_->assets, impl_->resources, *next.world);
            if (compatible.IsOk() && compatible.Unwrap())
                return Result<void>::Ok();
            DUCT_TRY(next.world->SetLightmaps(nullptr));
            if (compatible.IsErr())
                return Result<void>::Err(std::move(compatible).TakeError());
            return Result<void>::Ok();
        };
        auto read = impl_->ReadInputs(next);
        if (read.IsErr()) {
            impl_->upToDateFeedback = false;
            impl_->observedInputsKey.reset();
            auto error = std::move(read).TakeError();
            auto valid = validateMount();
            if (valid.IsErr())
                error = std::move(error).WithRelated(std::move(valid).TakeError());
            return Result<void>::Err(std::move(error));
        }
        const bool assetInputsChanged = std::exchange(impl_->assetInputsChanged, false);
        const bool lightmapAssetsChanged = std::exchange(impl_->lightmapAssetsChanged, false);
        const bool volumeAssetsChanged = std::exchange(impl_->volumeAssetsChanged, false);
        const bool reflectionAssetsChanged = std::exchange(impl_->reflectionAssetsChanged, false);
        auto resolvedInputs = std::move(read).Unwrap();
        const auto& inputs = resolvedInputs.physical;
        const bool lightmapsChanged =
            !opening && (lightmapAssetsChanged || inputs.lightmaps != impl_->inputs.lightmaps);
        const auto* mounted = next.world->GetLightmaps();
        const bool hadMounted = mounted != nullptr;
        if (mounted &&
            (lightmapsChanged || (opening && mounted->inputRevision != inputs.lightmaps)))
            DUCT_TRY(validateMount());
        const bool lightmapLinkChanged =
            key && impl_->observedInputsKey &&
            key->bakedLightmap != impl_->observedInputsKey->bakedLightmap;
        bool remounted = false;
        if (impl_->documentResources) {
            const auto id = next.world->GetBakedLightmapAssetId();
            const auto* live = next.world->GetLightmaps();
            const bool replacedArtifact = lightmapAssetsChanged && live &&
                                          !live->artifactId.IsNull() &&
                                          live->artifactId != impl_->RegisteredArtifact(id);
            if (lightmapLinkChanged || replacedArtifact || (lightmapsChanged && !hadMounted)) {
                impl_->documentResources->RefreshSceneLightmap(*next.world, inputs.lightmaps);
                remounted = true;
            }
        }
        if (remounted || (hadMounted && !next.world->GetLightmaps())) {
            resolvedInputs.physical.SelectReflectionInputs(
                resolvedInputs.irradianceIdentity,
                ReflectionLightmapInput::From(next.world->GetLightmaps(), inputs.lightmaps));
        }
        bool linkedReflections = false;
        auto& associated = impl_->associatedAssets;
        associated.clear();
        next.world->GetWorld().ForEachEntityWith<const scene::ReflectionProbe>(
            [&](auto, const auto& probe) {
                if (!probe.reflection.IsNull()) {
                    linkedReflections = true;
                    associated.push_back(probe.reflection.assetId);
                }
            });
        next.world->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
            [&](auto, const auto& volume) {
                if (!volume.irradiance.IsNull())
                    associated.push_back(volume.irradiance.assetId);
            });
        const bool externalAdoption = linkedReflections && !impl_->hadLinkedReflections &&
                                      !impl_->request &&
                                      !project.FindLightingBakeScene(sourceScene);
        impl_->hadLinkedReflections = linkedReflections;
        impl_->observedBakeArtifacts.clear();
        for (const auto id : associated)
            impl_->observedBakeArtifacts[id] = impl_->RegisteredArtifact(id);
        if (const auto id = next.world->GetBakedLightmapAssetId(); !id.IsNull())
            impl_->observedBakeArtifacts[id] = impl_->RegisteredArtifact(id);
        const bool giChanged = !opening && (assetInputsChanged || volumeAssetsChanged ||
                                            inputs.irradiance != impl_->inputs.irradiance);
        const bool reflectionsChanged =
            !opening && (giChanged || reflectionAssetsChanged ||
                         inputs.reflections != impl_->inputs.reflections);
        if (giChanged || reflectionsChanged || lightmapsChanged)
            impl_->upToDateFeedback = false;
        const bool running = impl_->Active();
        const bool interrupted =
            !opening && running && impl_->request && !impl_->cancelled &&
            (!impl_->Current() ||
             (impl_->lightmapSettings != next.world->GetLightmapBakeSettings() &&
              (impl_->lightmapPreparation || impl_->lightmapInput || impl_->lightmapWork ||
               impl_->pendingLightmapMount || impl_->pendingLightmapPublication ||
               impl_->PublishingLightmap())) ||
             (giChanged && (impl_->bakeIrradiance || impl_->bakeReflections)) ||
             (reflectionsChanged && impl_->bakeReflections) ||
             (lightmapsChanged &&
              (impl_->lightmapPreparation || impl_->lightmapInput || impl_->lightmapWork ||
               impl_->pendingLightmapMount || impl_->pendingLightmapPublication ||
               impl_->PublishingLightmap())));
        impl_->observed = next;
        impl_->observedGeneration = generation;
        impl_->observedSourceScene = sourceScene;
        impl_->AdoptInputs(std::move(resolvedInputs));
        if (opening) {
            // Linked external resources keep their original in-session contract. Project recipes
            // additionally remember the exact physical stage inputs across close/reopen.
            impl_->completedIrradiance = impl_->inputs.irradiance;
            impl_->completedReflections = impl_->inputs.reflections;
            if (!associated.empty() && project.FindLightingBakeScene(sourceScene)) {
                DUCT_TRY_ASSIGN(auto recipes,
                                project.ReadLightingBakeTargets(sourceScene, associated));
                const auto matches = [&](auto entity, auto asset, auto kind, const auto& revision) {
                    return std::ranges::any_of(recipes, [&](const auto& target) {
                        return target.entity == entity && target.assetId == asset &&
                               target.kind == kind && target.inputRevision == revision;
                    });
                };
                const auto& world = next.world->GetWorld();
                world.ForEachEntityWith<const scene::IrradianceVolume>(
                    [&](auto entity, const auto& volume) {
                        if (!volume.irradiance.IsNull() &&
                            !matches(*next.world->GetSceneId(entity), volume.irradiance.assetId,
                                     resource::asset_kind_ids::kIrradianceVolume,
                                     impl_->inputs.irradiance))
                            impl_->completedIrradiance.clear();
                    });
                world.ForEachEntityWith<const scene::ReflectionProbe>(
                    [&](auto entity, const auto& probe) {
                        if (!probe.reflection.IsNull() &&
                            !matches(*next.world->GetSceneId(entity), probe.reflection.assetId,
                                     resource::asset_kind_ids::kReflectionProbe,
                                     impl_->inputs.reflections))
                            impl_->completedReflections.clear();
                    });
            }
        }
        if (assetInputsChanged || volumeAssetsChanged)
            impl_->completedIrradiance.clear();
        if (assetInputsChanged || volumeAssetsChanged || reflectionAssetsChanged)
            impl_->completedReflections.clear();
        if (giChanged) {
            impl_->completedPreview.reset();
            impl_->publishedVolumes.clear();
        }
        if (reflectionsChanged) {
            impl_->publishedProbes.clear();
        }
        if (externalAdoption)
            impl_->completedReflections = impl_->inputs.reflections;
        const bool retiring = impl_->cancelled;
        if (interrupted)
            Invalidate(false);
        else if ((giChanged || reflectionsChanged) && impl_->current)
            impl_->status.preview = LightingPreviewValidity::Stale;
        if ((giChanged || reflectionsChanged) && impl_->autoPreview && !impl_->queuedMode &&
            (!running || retiring ||
             (interrupted && impl_->request->mode == LightingBakeMode::Preview))) {
            impl_->autoPreviewPending = true;
            if (!running)
                impl_->status.phase = LightingBakePhase::Idle;
        }
        if (next.world->GetWorld().HasEntitiesWith<const scene::ReflectionProbe>() ||
            next.world->GetWorld().HasEntitiesWith<const scene::IrradianceVolume>())
            scene::ComputeWorldTransforms(next.world->GetWorld()).OnUpdate();
        impl_->status.invalidProbes.clear();
        std::size_t valid = 0;
        next.world->GetWorld()
            .ForEachEntityWith<const scene::ReflectionProbe, const scene::LocalToWorld>(
                [&](auto entity, const auto& probe, const auto& transform) {
                    const auto volume = scene::ComputeReflectionProbeVolume(probe, transform);
                    if (volume.invalid == scene::ReflectionProbeInvalidReason::None) {
                        ++valid;
                    } else
                        impl_->status.invalidProbes.emplace(*next.world->GetSceneId(entity),
                                                            volume.invalid);
                });
        next.world->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
            [&](auto, const auto&) { ++valid; });
        impl_->validProbeCount = valid;
        impl_->hasLightmapReceivers = HasStaticLightmapReceivers(*next.world);
        impl_->observedInputsKey = inputKey();
        impl_->observedGestureActive = gestureActive;
    } else if (!impl_->Active() && !impl_->queuedMode && !impl_->autoPreviewPending &&
               !impl_->timing.Active()) {
        return Poll();
    }
    const bool receivers = impl_->hasLightmapReceivers;
    const auto& associated = impl_->associatedAssets;
    if (impl_->cancelled && impl_->InFlight())
        DUCT_TRY(Poll());
    if (impl_->validProbeCount == 0 && !receivers) {
        impl_->queuedMode.reset();
        impl_->autoPreviewPending = false;
        Invalidate(false);
        if (impl_->current)
            impl_->retired.push_back(std::move(impl_->current));
        impl_->status.preview = LightingPreviewValidity::NotBaked;
    } else if (!gestureActive && (impl_->queuedMode || impl_->autoPreviewPending) &&
               !impl_->InFlight()) {
        const auto mode = impl_->queuedMode.value_or(LightingBakeMode::Preview);
        const bool wantsPublication = mode == LightingBakeMode::Bake ||
                                      mode == LightingBakeMode::RebuildAll ||
                                      mode == LightingBakeMode::IrradianceOnly;
        const bool registered = wantsPublication && project.FindLightingBakeScene(sourceScene);
        const bool wantsLightmapPublication = receivers && mode != LightingBakeMode::Preview &&
                                              mode != LightingBakeMode::IrradianceOnly;
        const bool registeredLightmap =
            wantsLightmapPublication && project.FindLightingBakeScene(sourceScene);
        if ((wantsPublication || wantsLightmapPublication) && !sourceScene.IsNull() &&
            project.IsScanning() && !registered && !registeredLightmap) {
            // The first catalog adoption decides whether this document can publish.
        } else if (wantsPublication && !registered &&
                   (!receivers || mode == LightingBakeMode::IrradianceOnly)) {
            if (!project.IsScanning() || sourceScene.IsNull()) {
                impl_->queuedMode.reset();
                const auto& receipt = project.OperationReceipt();
                return Result<void>::Err(
                    receipt.catalogError ? Error{*receipt.catalogError}
                                         : Error{ErrorCode::InvalidData,
                                                 "Bake source is not a registered project Scene",
                                                 ErrorSubsystem::Editor});
            }
        } else {
            impl_->queuedMode.reset();
            impl_->autoPreviewPending = false;
            next.mode = mode;
            DUCT_TRY(Request(next));
            impl_->publishProbes = registered && !impl_->upToDateFeedback &&
                                   (impl_->bakeIrradiance || impl_->bakeReflections);
            impl_->publishLightmaps = registeredLightmap && impl_->lightmapPreparation;
        }
    }
    DUCT_TRY(Poll());
    const auto publish = [&]() -> Result<void> {
        if (impl_->PublicationReceipt()) {
            DUCT_TRY_ASSIGN(auto complete, impl_->CheckPublication());
            if (!complete)
                return Result<void>::Ok();
            if (!impl_->Current()) {
                Invalidate(false);
                return Result<void>::Ok();
            }
            const bool surface = impl_->PublishingLightmap();
            std::vector<ReferencesCommand::Entry> entries;
            for (const auto& target : impl_->targets) {
                if (target.kind == resource::asset_kind_ids::kSurfaceLightmap) {
                    const auto old = next.world->GetBakedLightmapAssetId();
                    if (old != target.assetId)
                        entries.push_back({{}, old, target.assetId, target.kind});
                    continue;
                }
                const auto entity = next.world->FindBySceneId(target.entity);
                if (!entity)
                    continue;
                if (target.kind == resource::asset_kind_ids::kIrradianceVolume) {
                    const auto* volume =
                        next.world->GetWorld().TryGetComponent<scene::IrradianceVolume>(*entity);
                    if (volume && volume->irradiance.assetId != target.assetId)
                        entries.push_back({target.entity, volume->irradiance.assetId,
                                           target.assetId, target.kind});
                } else {
                    const auto* probe =
                        next.world->GetWorld().TryGetComponent<scene::ReflectionProbe>(*entity);
                    if (probe && probe->reflection.assetId != target.assetId)
                        entries.push_back({target.entity, probe->reflection.assetId, target.assetId,
                                           target.kind});
                }
            }
            if (!entries.empty() || surface) {
                // Publication may finish after a different Inspector edit has begun.
                if (gestureActive)
                    return Result<void>::Ok();
                if (!impl_->documentResources)
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Lighting association requires a document resource owner",
                        ErrorSubsystem::Editor);
                if (entries.empty()) {
                    impl_->documentResources->AcquireSceneResources(*next.world);
                } else {
                    DUCT_TRY(next.document->CommandStack().Execute(
                        std::make_unique<ReferencesCommand>(std::move(entries),
                                                            *impl_->documentResources),
                        next.document->CommandContext()));
                }
            }
            if (surface) {
                const auto* mounted = next.world->GetLightmaps();
                if (!mounted || mounted->artifactId.IsNull() ||
                    mounted->artifactId != impl_->PublishedLightmapArtifact() ||
                    mounted->inputRevision != impl_->requestInputs.lightmaps)
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Published surface lightmap was not mounted",
                                             ErrorSubsystem::Editor);
                DUCT_TRY(impl_->AdoptMountedLightmap());
                impl_->provisionalLightmap.reset();
                impl_->publishLightmaps = false;
            }
            impl_->AcceptPublication();
            if (surface) {
                DUCT_TRY(impl_->ContinueAfterIrradiance());
                if (impl_->publishProbes)
                    return Result<void>::Ok();
            }
            impl_->publishProbes = false;
            impl_->feedback = surface && (impl_->request->mode == LightingBakeMode::LightmapsOnly ||
                                          !StatusText().empty())
                                  ? "Lightmaps baked"
                                  : "Lighting baked";
            return Result<void>::Ok();
        }
        if (gestureActive || project.IsScanning() ||
            (impl_->status.phase != LightingBakePhase::Complete &&
             !impl_->pendingLightmapPublication))
            return Result<void>::Ok();
        if (impl_->pendingLightmapPublication) {
            const std::array sceneTarget{core::SceneEntityId{}};
            const std::array linked{next.world->GetBakedLightmapAssetId()};
            DUCT_TRY_ASSIGN(auto targets, project.PrepareLightingBakeTargets(
                                              sourceScene, sceneTarget,
                                              resource::asset_kind_ids::kSurfaceLightmap, linked));
            targets.front().inputRevision = impl_->requestInputs.lightmaps;
            targets.front().lightmapQuality = asset_database::LightmapRecipeQuality{
                impl_->lightmapSettings.texelsPerMeter, impl_->lightmapSettings.preferredPageEdge,
                impl_->lightmapFixedPairs != 0 ? impl_->lightmapFixedPairs
                                               : DUCT_LM_FINAL_MAX_PAIRS,
                static_cast<std::uint32_t>(impl_->lightmapSettings.quality),
                impl_->lightmapFixedPairs != 0 ? 0 : DUCT_LM_PILOT_PAIRS};
            DUCT_TRY(impl_->TimingStage("Publication"));
            DUCT_TRY_ASSIGN(auto receipt,
                            project.PublishLightingBake(
                                targets, {}, 0, {}, {},
                                std::move(impl_->pendingLightmapPublication), impl_->revision));
            impl_->pendingLightmapPublication.reset();
            impl_->targets = std::move(targets);
            impl_->publication.emplace(
                Impl::Publication{&project, std::move(receipt), Impl::Association::Required});
            impl_->status.saving = true;
            return Result<void>::Ok();
        }
        if (!impl_->publishProbes || !impl_->current)
            return Result<void>::Ok();
        impl_->status.saving = true;
        DUCT_TRY(project.ValidateWriteAdmission());
        std::vector<core::SceneEntityId> probes;
        if (impl_->bakeReflections)
            for (const auto& data : CompleteResources())
                probes.push_back(data->probeId);
        std::vector<asset_database::LightingBakeTarget> allTargets;
        if (!probes.empty()) {
            DUCT_TRY_ASSIGN(
                allTargets,
                project.PrepareLightingBakeTargets(
                    sourceScene, probes, resource::asset_kind_ids::kReflectionProbe, associated));
        }
        if (impl_->bakeIrradiance && !impl_->current->irradiance.empty() &&
            impl_->current->finalIrradiance) {
            std::vector<core::SceneEntityId> ids;
            for (const auto& data : impl_->current->irradiance) {
                const auto id = data->description.volumeId;
                const auto entity = next.world->FindBySceneId(id);
                const auto* volume =
                    entity
                        ? next.world->GetWorld().TryGetComponent<scene::IrradianceVolume>(*entity)
                        : nullptr;
                if (volume)
                    ids.push_back(id);
            }
            if (!ids.empty()) {
                DUCT_TRY_ASSIGN(
                    auto giTargets,
                    project.PrepareLightingBakeTargets(
                        sourceScene, ids, resource::asset_kind_ids::kIrradianceVolume, associated));
                allTargets.insert(allTargets.end(), giTargets.begin(), giTargets.end());
            }
        }
        if (!allTargets.empty()) {
            DUCT_TRY(Publish(project, allTargets));
            impl_->publication->association = Impl::Association::Required;
        }
        return Result<void>::Ok();
    };
    auto published = publish();
    if (published.IsErr()) {
        Fail(published.GetError());
        DUCT_TRY(impl_->Poll());
    } else if (impl_->status.phase == LightingBakePhase::Complete && !impl_->publishProbes &&
               !impl_->lightmapPreparation && !impl_->lightmapInput &&
               !impl_->pendingLightmapMount && !impl_->pendingLightmapPublication &&
               !impl_->publication && impl_->timing.Active()) {
        DUCT_TRY(impl_->CompleteTiming());
    }
    return Result<void>::Ok();
}

auto LightingBake::Clear() -> Result<void> {
    if (HasWork())
        return Result<void>::Err(ErrorCode::InvalidState, "Cancel the bake first",
                                 ErrorSubsystem::Editor);
    impl_->upToDateFeedback = false;
    if (!impl_->observed || !impl_->documentResources)
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Clearing baked lighting requires an observed scene document",
                                 ErrorSubsystem::Editor);
    auto& request = *impl_->observed;
    std::vector<ReferencesCommand::Entry> entries;
    if (const auto id = request.world->GetBakedLightmapAssetId(); !id.IsNull())
        entries.push_back({{}, id, {}, resource::asset_kind_ids::kSurfaceLightmap});
    request.world->GetWorld().ForEachEntityWith<const scene::ReflectionProbe>(
        [&](auto entity, const auto& probe) {
            if (!probe.reflection.IsNull())
                entries.push_back(
                    {*request.world->GetSceneId(entity), probe.reflection.assetId, {}});
        });
    request.world->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
        [&](auto entity, const auto& volume) {
            if (!volume.irradiance.IsNull())
                entries.push_back({*request.world->GetSceneId(entity),
                                   volume.irradiance.assetId,
                                   {},
                                   resource::asset_kind_ids::kIrradianceVolume});
        });
    if (entries.empty()) {
        if (!HasPreview() && !request.world->GetLightmaps())
            return Result<void>::Err(ErrorCode::InvalidState, "No baked lighting in this scene",
                                     ErrorSubsystem::Editor);
        DUCT_TRY(impl_->DiscardPreview());
    } else {
        DUCT_TRY(request.document->CommandStack().Execute(
            std::make_unique<ReferencesCommand>(std::move(entries), *impl_->documentResources,
                                                this),
            request.document->CommandContext()));
    }
    impl_->feedback = "Baked lighting cleared";
    DUCT_LOG_INFO(log::Category{"LightingBake"}, "Baked lighting cleared");
    return Result<void>::Ok();
}
void LightingBake::NotifyAssetsChanged(std::span<const core::AssetId> changed) {
    if (!impl_->observed || changed.empty())
        return;
    const auto matches = [&](core::AssetId id) {
        return !id.IsNull() && std::ranges::find(changed, id) != changed.end();
    };
    for (const auto& [id, path] : impl_->dependencies) {
        (void)path;
        impl_->assetInputsChanged |= matches(id);
    }
    const auto changedOutput = [&](core::AssetId id) {
        if (!matches(id))
            return false;
        const auto registered = impl_->RegisteredArtifact(id);
        if (!registered.IsNull() && registered == impl_->PublishedArtifact(id))
            return false;
        const auto observed = impl_->observedBakeArtifacts.find(id);
        return observed != impl_->observedBakeArtifacts.end() && registered != observed->second;
    };
    const auto& scene = *impl_->observed->world;
    impl_->lightmapAssetsChanged |= changedOutput(scene.GetBakedLightmapAssetId());
    const auto& world = scene.GetWorld();
    world.ForEachEntityWith<const scene::ReflectionProbe>([&](auto, const auto& probe) {
        impl_->reflectionAssetsChanged |= changedOutput(probe.reflection.assetId);
    });
    world.ForEachEntityWith<const scene::IrradianceVolume>([&](auto, const auto& volume) {
        impl_->volumeAssetsChanged |= changedOutput(volume.irradiance.assetId);
    });
    // Also cover recovery from a failed freeze, which may not yet have a dependency list.
    world.ForEachEntityWith<const scene::MeshRenderer>([&](auto, const auto& mesh) {
        if (!mesh.visible)
            return;
        impl_->assetInputsChanged |= matches(mesh.meshRef.assetId);
        const bool staticReceiver = mesh.mobility == scene::MeshMobility::Static;
        impl_->lightmapAssetsChanged |= staticReceiver && matches(mesh.meshRef.assetId);
        for (const auto& material : mesh.materials) {
            impl_->assetInputsChanged |= matches(material.assetId);
            impl_->lightmapAssetsChanged |= staticReceiver && matches(material.assetId);
            const auto path = impl_->assets.GetPath(material.assetId);
            if (path.IsErr())
                continue;
            const auto handle =
                impl_->resources.FindLoaded<resource::MaterialResource>(path.Unwrap());
            if (handle.IsErr())
                continue;
            const auto resource = impl_->resources.Get(handle.Unwrap());
            if (resource.IsOk()) {
                for (const auto& texture : resource.Unwrap().get().TextureRefs()) {
                    impl_->assetInputsChanged |= matches(texture.binding->texture.assetId);
                    impl_->lightmapAssetsChanged |=
                        staticReceiver && matches(texture.binding->texture.assetId);
                }
            }
        }
    });
    bool activeEnvironment = false;
    world.ForEachEntityWith<const scene::EnvironmentComponent>([&](auto, const auto& environment) {
        if (environment.isActive) {
            activeEnvironment = true;
            impl_->assetInputsChanged |= matches(environment.environment.assetId);
            impl_->lightmapAssetsChanged |= matches(environment.environment.assetId);
        }
    });
    if (impl_->observed->environmentFallback)
        impl_->assetInputsChanged |=
            matches(impl_->observed->environmentFallback->environmentAssetId);
    if (!activeEnvironment && impl_->observed->environmentFallback)
        impl_->lightmapAssetsChanged |=
            matches(impl_->observed->environmentFallback->environmentAssetId);
}

} // namespace duct::editor
