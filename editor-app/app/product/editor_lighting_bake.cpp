#include "editor_lighting_bake.h"
#include "editor_lighting_bake_timing.h"
#include "editor_lightmap_bake.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
#include "engine/platform/timer.h"
#include "engine/rendering/render_runtime/irradiance_bake_gpu_volume.h"
#include "engine/rendering/render_runtime/lightmap_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
#include "engine/rendering/render_runtime/reflection_cube_encoder.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_documents/scene_command_context.h"

#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/core/profiler/profiler.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_relocation.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <map>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace duct::editor {
namespace {
std::atomic_uint64_t nextResourceScope{0};
}
namespace {

auto StartupRayBakePreference() -> Result<RayBakeBackendPreference> {
#ifdef _WIN32
    char* raw = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&raw, &size, "DUCT_LIGHTMAP_TRACE_BACKEND") != 0) {
        return Result<RayBakeBackendPreference>::Err(ErrorCode::PlatformFailure,
                                                     "Could not read DUCT_LIGHTMAP_TRACE_BACKEND",
                                                     ErrorSubsystem::Editor);
    }
    const std::unique_ptr<char, decltype(&std::free)> entry(raw, &std::free);
    const auto* value = entry.get();
#else
    const auto* value = std::getenv("DUCT_LIGHTMAP_TRACE_BACKEND");
#endif
    const std::string_view preference = value ? value : "auto";
    if (preference == "software")
        return Result<RayBakeBackendPreference>::Ok(RayBakeBackendPreference::Software);
    if (preference == "auto")
        return Result<RayBakeBackendPreference>::Ok(RayBakeBackendPreference::Auto);
    if (preference == "hardware")
        return Result<RayBakeBackendPreference>::Ok(RayBakeBackendPreference::Hardware);
    return Result<RayBakeBackendPreference>::Err(
        ErrorCode::InvalidData, "DUCT_LIGHTMAP_TRACE_BACKEND must be auto, hardware or software",
        ErrorSubsystem::Editor);
}

} // namespace

struct LightingBake::Impl {
    struct Snapshot {
        explicit Snapshot(resource::Registry& registry) : resources(registry) {}
        ResourceLease resources;
        std::vector<resource::ReflectionProbeData> descriptions;
        std::vector<scene_renderer::RenderReflectionProbe> probes;
        std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> probeIds;
        std::optional<rhi::GpuRetirementToken> lastUse;
        rhi::FrameResourceContext lastFrame{};
        std::uint32_t samples = 0;
        std::vector<resource::IrradianceVolumeData> irradiance;
        std::optional<scene_renderer::RenderIrradianceVolume> volume;
        std::shared_ptr<render_runtime::IrradianceBakeGpuVolume> gpuVolume;
        bool finalIrradiance = false;
        bool finalReflections = false;
        std::string reflectionInputs;
    };
    struct ReflectionWork {
        render_runtime::LightingBakeGpuProcessor* processor = nullptr;
        std::unique_ptr<render_runtime::ReflectionBakeGpuImages> images;
        bool captured = false, exporting = false;
    };
    struct IrradianceWork {
        render_runtime::LightingBakeGpuProcessor* processor = nullptr;
        std::shared_ptr<render_runtime::IrradianceBakeGpuVolume> volume;
        bool captured = false, exporting = false;
    };

    resource::Registry& resources;
    const resource::AssetRegistry& assets;
    gpu_runtime::Runtime& gpu;
    render_runtime::Instance& renderer;
    jobs::JobSystem& jobs;
    DocumentController* documentResources = nullptr;
    std::shared_ptr<IrradianceWork> irradianceWork;
    std::vector<math::float3> probeOffsets;
    std::vector<std::uint8_t> probeValid;
    std::optional<shader::Package> processingShader;
    struct Processor {
        std::uint32_t size, capacity;
        render_runtime::LightingBakeGpuOperation operation;
        std::unique_ptr<render_runtime::LightingBakeGpuProcessor> owner;
    };
    std::vector<Processor> processors;
    std::optional<rhi::GpuRetirementToken> lastSubmitted;
    bool closeProcessorsRequested = false;
    auto Processing(std::uint32_t size, std::uint32_t capacity,
                    render_runtime::LightingBakeGpuOperation operation)
        -> Result<render_runtime::LightingBakeGpuProcessor*> {
        if (!processingShader)
            return Result<render_runtime::LightingBakeGpuProcessor*>::Err(
                ErrorCode::NotInitialized, "Lighting bake shaders are not initialized",
                ErrorSubsystem::Rendering);
        for (auto& entry : processors)
            if (entry.size == size && entry.capacity == capacity && entry.operation == operation) {
                DUCT_TRY(entry.owner->Restart());
                return Result<render_runtime::LightingBakeGpuProcessor*>::Ok(entry.owner.get());
            }
        DUCT_TRY_ASSIGN(auto owner,
                        render_runtime::LightingBakeGpuProcessor::Create(
                            gpu, *processingShader, size, capacity, operation,
                            processors.empty() ? nullptr : processors.front().owner.get()));
        auto* result = owner.get();
        processors.push_back({size, capacity, operation, std::move(owner)});
        return Result<render_runtime::LightingBakeGpuProcessor*>::Ok(result);
    }
    auto CloseProcessors() -> Result<void> {
        for (auto& entry : processors)
            DUCT_TRY(entry.owner->Shutdown(lastSubmitted));
        processors.clear();
        closeProcessorsRequested = false;
        return Result<void>::Ok();
    }

    enum class IrradianceStep { ProbeRelocation, SkyRelocation, SkyCapture, Transport };
    IrradianceStep irradianceStep = IrradianceStep::ProbeRelocation;
    std::uint32_t relocationIteration = 0;
    std::shared_ptr<Snapshot> previousRound;
    std::vector<resource::IrradianceVolumeData> reflectionIrradiance;
    std::size_t snapshotSequence = 0;
    LightingBakeStatus status;
    std::optional<LightingBakeRequest> request;
    std::uint64_t generation = 0, verifiedEditSequence = 0, serial = 0;
    std::string revision;
    core::AssetId sourceScene{};
    std::vector<std::pair<core::AssetId, std::string>> dependencies;
    std::shared_ptr<FrozenLightingScene> frozen;
    struct CompletedPreview {
        std::shared_ptr<Snapshot> snapshot;
        std::vector<math::float3> offsets;
        std::vector<std::uint8_t> valid;
        std::string irradianceInputs;
    };
    std::optional<CompletedPreview> completedPreview;
    std::unique_ptr<render_runtime::HdrCubeCapture> capture;
    std::optional<shader::Package> encoderShader;
    std::unique_ptr<render_runtime::ReflectionCubeEncoder> encoder;
    std::vector<resource::ReflectionProbeData> encoded;
    std::shared_ptr<ReflectionWork> reflectionWork;
    std::shared_ptr<Snapshot> current, uploading;
    std::vector<std::shared_ptr<Snapshot>> retired;
    std::size_t stage = 0;
    bool cancelled = false;
    bool untrackable = false;
    bool autoPreview = false, publishProbes = false, upToDateFeedback = false;
    std::optional<LightingBakeMode> queuedMode;
    bool autoPreviewPending = false;

    void Queue(LightingBakeMode mode) noexcept {
        queuedMode = mode;
        autoPreviewPending = false;
        failureReported = false;
        upToDateFeedback = false;
        status.phase = LightingBakePhase::Queued;
    }
    [[nodiscard]] auto InFlight() const noexcept -> bool {
        return capture || irradianceWork || lightmapPreparation || lightmapWork || uploading ||
               publication ||
               (reflectionWork &&
                (cancelled || !reflectionWork->captured || reflectionWork->exporting)) ||
               (encoder && !encoder->IsRetired());
    }
    [[nodiscard]] auto Active() const noexcept -> bool {
        return InFlight() || publishProbes || lightmapInput || pendingLightmapPublication ||
               status.phase == LightingBakePhase::Capturing ||
               status.phase == LightingBakePhase::Filtering ||
               status.phase == LightingBakePhase::Uploading || status.saving;
    }
    std::optional<resource::LightmapResourceDesc> pendingLightmapPublication;
    bool publishLightmaps = false;
    std::optional<shader::Package> lightmapShader;
    std::optional<shader::Package> hardwareLightmapShader;
    const shader::Library* shaderLibrary = nullptr;
    RayBakeBackendPreference startupRayPreference = RayBakeBackendPreference::Auto;
    RayBakeBackend lightmapBackend = RayBakeBackend::Software;
    struct LightmapPreparation {
        explicit LightmapPreparation(RayBakeScene input) : source(std::move(input)) {}
        RayBakeScene source;
        std::atomic_bool cancelled = false;
        jobs::JobCounter job;
        std::optional<Result<PackedLightmapScene>> result;
    };
    std::unique_ptr<LightmapPreparation> lightmapPreparation;
    std::optional<PackedLightmapScene> lightmapInput;
    std::unique_ptr<render_runtime::RayBakeGpuScene> rayBakeGpu;
    std::unique_ptr<render_runtime::LightmapBakeGpuProcessor> lightmapWork;
    auto ReleaseLightmapWork() -> Result<void> {
        if (lightmapWork) {
            DUCT_TRY(lightmapWork->Shutdown());
            lightmapWork.reset();
        }
        if (rayBakeGpu) {
            DUCT_TRY(rayBakeGpu->Shutdown());
            rayBakeGpu.reset();
        }
        return Result<void>::Ok();
    }
    auto ClearSessionLightmaps() -> Result<void> {
        if (observed && observed->documentGeneration() == observedGeneration) {
            const auto* mounted = observed->world->GetLightmaps();
            if (mounted && mounted->artifactId.IsNull())
                return observed->world->SetLightmaps(nullptr);
        }
        return Result<void>::Ok();
    }

    LightingBakeInputs inputs, requestInputs;
    std::string completedIrradiance, completedReflections, irradianceIdentity;
    std::vector<resource::IrradianceVolumeData> adoptedIrradiance;
    std::vector<resource::Handle<resource::IrradianceVolumeResource>> authoredIrradiance;
    bool bakeIrradiance = false, bakeReflections = false;
    bool hadLinkedReflections = false;
    enum class Association : std::uint8_t { None, Required };
    struct EncodingPublication {};
    struct Publication {
        ProjectAssets* owner;
        std::variant<EncodingPublication, std::shared_ptr<const AssetOperationReceipt>> stage;
        Association association = Association::None;
    };
    std::optional<Publication> publication;
    auto PublishingLightmap() const noexcept -> bool {
        return publication && !targets.empty() &&
               targets.front().kind == resource::asset_kind_ids::kSurfaceLightmap;
    }
    auto PublicationReceipt() const noexcept -> const AssetOperationReceipt* {
        if (!publication)
            return nullptr;
        const auto* receipt =
            std::get_if<std::shared_ptr<const AssetOperationReceipt>>(&publication->stage);
        return receipt ? receipt->get() : nullptr;
    }
    bool failureReported = false, assetInputsChanged = false;
    bool lightmapAssetsChanged = false;
    bool volumeAssetsChanged = false, reflectionAssetsChanged = false;
    std::unordered_map<core::AssetId, core::ArtifactId, core::AssetIdHash> observedBakeArtifacts;
    std::optional<LightingBakeRequest> observed;
    std::uint64_t observedGeneration = 0;
    core::AssetId observedSourceScene{};
    struct ObservedInputsKey {
        std::uint64_t editSequence;
        std::uint64_t catalogRevision;
        core::AssetId fallback;
        bool drawFallbackSkybox;
        core::AssetId bakedLightmap;
        const scene::LightmapSet* mounted;
        core::ArtifactId mountedArtifact;
        decltype(scene::LightmapSet::atlas) mountedAtlas;
        auto operator==(const ObservedInputsKey&) const -> bool = default;
    };
    std::optional<ObservedInputsKey> observedInputsKey;
    bool observedGestureActive = false;
    bool hasLightmapReceivers = false;
    std::size_t validProbeCount = 0;
    std::vector<core::AssetId> associatedAssets;
    std::vector<asset_database::LightingBakeTarget> targets;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> publishedProbes;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> publishedVolumes;
    std::string feedback;
    LightingBakeTiming timing;
    auto LogTimingReports() -> Result<void> {
        const auto reports = timing.TakeReports();
        if (reports.empty())
            return Result<void>::Ok();
        for (const auto& report : reports) {
            const double seconds = static_cast<double>(report.endNs - report.startNs) / 1e9;
            if (report.frames) {
                const auto& frames = *report.frames;
                DUCT_LOG_INFO(log::Category{"LightingBake"},
                              "Bake timing: stage=%s frames=%zu seconds=%.6f mean_ms=%.6f "
                              "p99_ms=%.6f max_ms=%.6f",
                              report.stage.c_str(), frames.count, seconds, frames.meanMs,
                              frames.p99Ms, frames.maxMs);
            } else {
                DUCT_LOG_INFO(log::Category{"LightingBake"},
                              "Bake timing: stage=%s seconds=%.6f frame_timing=unavailable",
                              report.stage.c_str(), seconds);
            }
        }
        // FileSink is buffered; a stage boundary must also become visible on disk immediately.
        return log::Flush();
    }
    auto TimingStage(std::string_view next) -> Result<void> {
        timing.Stage(next, platform::ReadMonotonicTimeNs());
        return LogTimingReports();
    }
    void BeginTiming() { timing.Begin(platform::ReadMonotonicTimeNs()); }
    auto CompleteTiming() -> Result<void> {
        timing.Finish(platform::ReadMonotonicTimeNs());
        return LogTimingReports();
    }

    static auto IrradianceIdentity(std::span<const resource::IrradianceVolumeData> data)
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
    void AdoptIrradiance(std::vector<resource::IrradianceVolumeData> data) {
        adoptedIrradiance = std::move(data);
        irradianceIdentity = IrradianceIdentity(adoptedIrradiance);
    }
    struct InputSnapshot {
        LightingBakeInputs physical;
        std::vector<resource::IrradianceVolumeData> irradiance;
        std::vector<resource::Handle<resource::IrradianceVolumeResource>> authored;
        std::string irradianceIdentity;
    };
    auto ReadInputs(const LightingBakeRequest& next) const -> Result<InputSnapshot> {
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
    void AdoptInputs(InputSnapshot input) {
        inputs = std::move(input.physical);
        adoptedIrradiance = std::move(input.irradiance);
        authoredIrradiance = input.authored;
        irradianceIdentity = std::move(input.irradianceIdentity);
    }
    auto PublishedArtifact(core::AssetId id) const noexcept -> core::ArtifactId {
        const auto* receipt = PublicationReceipt();
        if (!receipt)
            return {};
        const auto found =
            std::ranges::find(receipt->artifacts, id, &resource::ManifestEntry::assetId);
        return found == receipt->artifacts.end() ? core::ArtifactId{} : found->artifactId;
    }
    auto PublishedLightmapArtifact() const noexcept -> core::ArtifactId {
        return PublishingLightmap() ? PublishedArtifact(targets.front().assetId)
                                    : core::ArtifactId{};
    }
    auto RegisteredArtifact(core::AssetId id) const -> core::ArtifactId {
        const auto artifact = assets.GetRegisteredArtifact(id);
        return artifact.IsOk() ? artifact.Unwrap() : core::ArtifactId{};
    }
    // Catalog rebinding may attach this operation's artifact before its receipt is processed.
    auto AdoptingLightmap(core::ArtifactId artifact) const noexcept -> bool {
        return !artifact.IsNull() && artifact == PublishedLightmapArtifact();
    }
    void SelectReflectionInputs(ReflectionLightmapInput selection) {
        inputs.SelectReflectionInputs(irradianceIdentity, selection);
        requestInputs.SelectReflectionInputs(irradianceIdentity, std::move(selection));
    }
    auto AdoptMountedLightmap() -> Result<void> {
        auto mounted = request->world->ShareLightmaps();
        auto selection = ReflectionLightmapInput::From(mounted.get(), requestInputs.lightmaps);
        if (frozen)
            DUCT_TRY(frozen->SetMountedLightmap(std::move(mounted)));
        SelectReflectionInputs(std::move(selection));
        return Result<void>::Ok();
    }
    auto Current(bool irradianceOnly = false) -> bool {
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
            !irradianceOnly && (bakeReflections || lightmapPreparation || lightmapInput ||
                                lightmapWork || pendingLightmapPublication || PublishingLightmap());
        if (checkingLightmap) {
            const auto selection = ReflectionLightmapInput::From(request->world->GetLightmaps(),
                                                                 requestInputs.lightmaps);
            if (selection != requestInputs.reflectionLightmap &&
                !AdoptingLightmap(selection.artifact))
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
    auto CheckPublication() const -> Result<bool> {
        const auto* completed = PublicationReceipt();
        if (!completed || !completed->terminal)
            return Result<bool>::Ok(false);
        const auto& receipt = *completed;
        const auto snapshot = publication->owner->Snapshot();
        if (receipt.catalogState != AssetCatalogState::Published ||
            receipt.commitState != AssetCommitState::Committed || receipt.catalogRevision == 0 ||
            !snapshot || receipt.sessionEpoch != snapshot->sessionEpoch) {
            const auto error = receipt.catalogError ? *receipt.catalogError
                               : receipt.writeError
                                   ? *receipt.writeError
                                   : Error{ErrorCode::InvalidState,
                                           "Bake publication did not reach runtime adoption",
                                           ErrorSubsystem::Editor};
            return Result<bool>::Err(Error{error});
        }
        for (const auto& target : targets) {
            const auto expected = std::ranges::find(receipt.artifacts, target.assetId,
                                                    &resource::ManifestEntry::assetId);
            const auto adopted =
                std::ranges::find_if(snapshot->catalog.assets, [&](const auto& item) {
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
    void AcceptPublication() {
        for (const auto& target : targets) {
            observedBakeArtifacts[target.assetId] = PublishedArtifact(target.assetId);
            if (target.kind == resource::asset_kind_ids::kIrradianceVolume)
                publishedVolumes.insert(target.entity);
            else if (target.kind == resource::asset_kind_ids::kReflectionProbe)
                publishedProbes.insert(target.entity);
        }
        status.published =
            current &&
            std::ranges::all_of(
                current->probes,
                [&](const auto& probe) { return publishedProbes.contains(probe.sceneEntity); }) &&
            std::ranges::all_of(current->irradiance, [&](const auto& data) {
                return publishedVolumes.contains(data->description.volumeId);
            });
        status.saving = false;
        publication.reset();
    }
    void Stop(LightingBakePhase phase) noexcept {
        if (const auto* receipt = PublicationReceipt())
            publication->owner->CancelOperation(receipt->operationId);
        publication.reset();
        publishProbes = false;
        publishLightmaps = false;
        cancelled = true;
        timing.Cancel();
        encoded.clear();
        if (encoder)
            encoder->Cancel();
        if (capture)
            capture->Cancel();
        if (reflectionWork) {
            if (reflectionWork->processor)
                reflectionWork->processor->Cancel();
            reflectionWork->images->Cancel();
        }
        if (irradianceWork) {
            if (irradianceWork->processor)
                irradianceWork->processor->Cancel();
            if (irradianceWork->volume)
                irradianceWork->volume->Cancel();
        }
        if (uploading)
            retired.push_back(std::move(uploading));
        if (lightmapPreparation)
            lightmapPreparation->cancelled.store(true, std::memory_order_relaxed);
        if (lightmapWork)
            lightmapWork->Cancel();
        lightmapInput.reset();
        pendingLightmapPublication.reset();
        status.phase = phase;
        status.saving = false;
    }
    auto DiscardPreview() -> Result<void> {
        completedPreview.reset();
        queuedMode.reset();
        autoPreviewPending = false;
        upToDateFeedback = false;
        Stop(LightingBakePhase::Idle);
        if (current)
            retired.push_back(std::move(current));
        request.reset();
        DUCT_TRY(ClearSessionLightmaps());
        adoptedIrradiance.clear();
        irradianceIdentity.clear();
        authoredIrradiance = {};
        publication.reset();
        targets.clear();
        status.preview = LightingPreviewValidity::NotBaked;
        status.samples = 0;
        status.published = false;
        status.diagnostic.clear();
        // Clear and its Undo change result association, not author inputs. Rebase the result
        // identity for both referenced and memory-only results so Auto Preview stays idle.
        if (observed) {
            DUCT_TRY_ASSIGN(auto input, ReadInputs(*observed));
            AdoptInputs(std::move(input));
        }
        return Result<void>::Ok();
    }
    auto RegisterSnapshot(std::vector<resource::ReflectionProbeData> descriptions,
                          std::vector<resource::IrradianceVolumeData> irradiance,
                          std::uint32_t samples,
                          std::shared_ptr<render_runtime::IrradianceBakeGpuVolume> gpuVolume = {})
        -> Result<std::shared_ptr<Snapshot>> {
        auto snapshot = std::make_shared<Snapshot>(resources);
        snapshot->samples = samples;
        snapshot->descriptions = std::move(descriptions);
        snapshot->irradiance = std::move(irradiance);
        const auto path = "/lighting_preview/" + std::to_string(serial) + "/" +
                          std::to_string(++snapshotSequence);
        snapshot->gpuVolume = std::move(gpuVolume);
        if (snapshot->gpuVolume && snapshot->irradiance.empty())
            snapshot->volume = std::shared_ptr<const scene_renderer::GpuIrradianceVolume>(
                snapshot->gpuVolume, &snapshot->gpuVolume->View());
        if (!snapshot->irradiance.empty()) {
            auto set = std::make_shared<scene_renderer::IrradianceVolumeSet>();
            for (std::size_t i = 0; i < snapshot->irradiance.size(); ++i) {
                const auto& data = snapshot->irradiance[i];
                DUCT_TRY_ASSIGN(auto handle,
                                resources.RegisterLoaded<resource::IrradianceVolumeResource>(
                                    path + "/irradiance/" + std::to_string(i),
                                    resource::IrradianceVolumeResource{data}));
                snapshot->resources.Hold({}, handle);
                set->regions.push_back({data->description.volumeId, data->description.grid,
                                        scene_renderer::RenderIrradianceVolume{handle}});
            }
            // Both forms enter the same renderer/residency set path; retain single-source API use.
            snapshot->volume =
                set->regions.size() == 1
                    ? *set->regions[0].source
                    : scene_renderer::RenderIrradianceVolume{
                          std::shared_ptr<const scene_renderer::IrradianceVolumeSet>{set}};
        }
        for (std::size_t i = 0; i < snapshot->descriptions.size(); ++i) {
            const auto& data = snapshot->descriptions[i];
            const auto& desc = *data;
            DUCT_TRY_ASSIGN(
                auto handle,
                resources.RegisterLoaded<resource::ReflectionProbeResource>(
                    path + "/" + std::to_string(i), resource::ReflectionProbeResource{data}));
            snapshot->resources.Hold({}, handle);
            snapshot->probeIds.insert(desc.probeId);
            snapshot->probes.push_back({.sceneEntity = desc.probeId,
                                        .capturePosition = desc.capturePosition,
                                        .worldBounds = {desc.boxMin, desc.boxMax},
                                        .priority = desc.priority,
                                        .blendDistance = desc.blendDistance,
                                        .status = scene_renderer::ReflectionProbeStatus::Ready,
                                        .resource = handle});
        }
        return Result<std::shared_ptr<Snapshot>>::Ok(std::move(snapshot));
    }
    auto StartReflectionCapture() -> Result<void> {
        DUCT_TRY(TimingStage("Reflections"));
        status.stage = LightingBakeStage::Reflections;
        status.completedProbes = 0;
        status.totalProbes = static_cast<std::uint32_t>(frozen->Probes().size());
        status.activeSamples = request->quality.sampleStages.front();
        status.targetSamples = request->quality.sampleStages.back();
        auto work = std::make_shared<ReflectionWork>();
        std::vector<resource::ReflectionProbeResourceDesc> metadata(frozen->Probes().begin(),
                                                                    frozen->Probes().end());
        std::vector<math::float3> positions;
        for (auto& probe : metadata) {
            probe.sourceScene = sourceScene;
            probe.sourceSceneRevision = revision;
            probe.sourceAssets.assign(frozen->SourceAssets().begin(), frozen->SourceAssets().end());
            positions.push_back(probe.capturePosition);
        }
        DUCT_TRY_ASSIGN(work->images,
                        render_runtime::ReflectionBakeGpuImages::Create(
                            gpu, metadata, request->quality.cubeSize,
                            static_cast<std::uint32_t>(request->quality.sampleStages.size())));
        DUCT_TRY_ASSIGN(work->processor,
                        Processing(request->quality.cubeSize, 1,
                                   render_runtime::LightingBakeGpuOperation::Reflection));
        render_runtime::CubeCaptureSchedule schedule;
        if (previousRound)
            schedule.irradianceVolume = IrradiancePreview{previousRound, &*previousRound->volume};
        schedule.gpuFace = [work, samples = request->quality.sampleStages](
                               frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                               rhi::GpuRetirementToken rollback, std::size_t cube,
                               std::uint32_t face,
                               frame_graph::ResourceHandle source) -> Result<void> {
            DUCT_TRY(work->processor->AppendFace(graph, frame, cube, face, source));
            if (face == 5)
                for (std::uint32_t tier = 0; tier < samples.size(); ++tier) {
                    DUCT_TRY(work->processor->AppendProcess(
                        graph, frame, rollback,
                        {.operation = render_runtime::LightingBakeGpuOperation::Reflection,
                         .cube = cube,
                         .probe = static_cast<std::uint32_t>(cube),
                         .samples = samples[tier],
                         .reflection = work->images->Targets(tier, cube)}));
                }
            return Result<void>::Ok();
        };
        schedule.readyForBatch = [work] { return work->processor->ReadyForBatch(); };
        schedule.strictLocalShadowBudget = request->mode != LightingBakeMode::Preview;
        schedule.inputRevision = requestInputs.reflections;
        DUCT_TRY_ASSIGN(
            capture, render_runtime::HdrCubeCapture::Create(
                         gpu, renderer, frozen->RenderWorld(), positions, request->quality.cubeSize,
                         render::OutputId{"reflection_capture." + std::to_string(serial)}, .05F,
                         1000, std::move(schedule)));
        reflectionWork = std::move(work);
        status.phase = LightingBakePhase::Capturing;
        return Result<void>::Ok();
    }
    auto ContinueAfterIrradiance() -> Result<void> {
        if (lightmapPreparation || lightmapInput || lightmapWork || pendingLightmapPublication ||
            PublishingLightmap()) {
            status.stage = LightingBakeStage::Lightmaps;
            return Result<void>::Ok();
        }
        if (bakeReflections && frozen)
            return StartReflectionCapture();
        closeProcessorsRequested = true;
        frozen.reset();
        status.phase = LightingBakePhase::Complete;
        return Result<void>::Ok();
    }
    auto IrradianceMetadata() const -> std::vector<resource::IrradianceVolumeResourceDesc> {
        std::vector<resource::IrradianceVolumeResourceDesc> result;
        std::uint32_t start = 0;
        for (const auto& volume : frozen->IrradianceVolumes()) {
            resource::IrradianceVolumeResourceDesc data;
            data.volumeId = volume.entity;
            data.grid = volume.grid;
            data.maxDistance = data.grid.MaxDistance();
            data.sourceScene = sourceScene;
            data.sourceSceneRevision = revision;
            data.sourceAssets.assign(frozen->SourceAssets().begin(), frozen->SourceAssets().end());
            const auto layout = resource::MakeIrradianceAtlasLayout(
                static_cast<std::uint32_t>(data.grid.ProbeCount()));
            data.irradiance.resize(layout.SlotCount() * 8 * 8 * 8);
            const auto geometry = resource::MakeIrradianceGeometryLayout(data.grid);
            data.geometry.resize(geometry.SlotCount() * resource::kIrradianceGeometryTileWidth *
                                 resource::kIrradianceGeometryTileHeight * 4);
            data.probeData.resize(geometry.SlotCount() * 8);
            for (std::size_t i = 7; i < data.irradiance.size(); i += 8)
                data.irradiance[i] = std::byte{0x3c};
            for (std::uint32_t i = 0; i < data.grid.SkyProbeCount(); ++i)
                WriteProbeData(data, i, start + i,
                               probeValid.empty() || probeValid[start + i] != 0);
            result.push_back(std::move(data));
            start += volume.grid.SkyProbeCount();
        }
        return result;
    }
    static void WriteTile(std::span<std::byte> atlas, std::span<const std::uint16_t> tile,
                          std::uint32_t width, std::uint32_t height, std::uint32_t channels,
                          std::uint32_t index, std::uint32_t columns) {
        const auto tx = index % columns, ty = index / columns;
        for (std::uint32_t y = 0; y < height; ++y)
            for (std::uint32_t x = 0; x < width; ++x)
                for (std::uint32_t c = 0; c < channels; ++c) {
                    const auto offset =
                        (((ty * height + y) * columns * width + tx * width + x) * channels + c) * 2;
                    const auto bits = tile[(y * width + x) * channels + c];
                    atlas[offset] = static_cast<std::byte>(bits & 255);
                    atlas[offset + 1] = static_cast<std::byte>(bits >> 8);
                }
    }
    void WriteProbeData(resource::IrradianceVolumeResourceDesc& data, std::uint32_t index,
                        std::uint32_t globalIndex, bool valid) const {
        const auto offset = probeOffsets[globalIndex];
        const auto geometry = resource::MakeIrradianceGeometryLayout(data.grid);
        const std::array pixel{math::FloatToHalfBits(offset.x), math::FloatToHalfBits(offset.y),
                               math::FloatToHalfBits(offset.z),
                               math::FloatToHalfBits(valid ? 1.0F : 0.0F)};
        WriteTile(data.probeData, pixel, 1, 1, 4, index, geometry.columns);
    }
    auto StartIrradianceCapture() -> Result<void> {
        const auto step = irradianceStep;
        const bool relocating =
            step == IrradianceStep::ProbeRelocation || step == IrradianceStep::SkyRelocation;
        const bool boundary =
            step == IrradianceStep::SkyRelocation || step == IrradianceStep::SkyCapture;
        const bool preview = status.stage == LightingBakeStage::IrradiancePreview &&
                             step != IrradianceStep::SkyCapture;
        const auto faces = relocating ? 24U : (preview ? 18U : 12U);
        const auto size = relocating ? 16U : (preview ? 32U : 64U);
        auto work = std::make_shared<IrradianceWork>();
        if (step == IrradianceStep::SkyCapture) {
            DUCT_TRY_ASSIGN(work->volume, render_runtime::IrradianceBakeGpuVolume::Create(
                                              gpu, IrradianceMetadata()));
        } else if (step == IrradianceStep::Transport) {
            DUCT_TRY_ASSIGN(work->volume, render_runtime::IrradianceBakeGpuVolume::Clone(
                                              previousRound->gpuVolume));
        }
        std::vector<math::float3> positions;
        std::vector<std::uint32_t> indices;
        for (std::uint32_t i = 0; i < frozen->SkyProbeCount(); ++i) {
            const auto location = frozen->LocateProbe(i);
            const auto& grid = location.volume.grid;
            if (grid.IrradianceIndex(location.index).has_value() == boundary)
                continue;
            if (step == IrradianceStep::Transport && probeValid[i] == 0)
                continue;
            indices.push_back(i);
            const auto position = grid.SkyPosition(location.index) + probeOffsets[i];
            positions.push_back(position);
        }
        status.completedProbes = 0;
        status.totalProbes = static_cast<std::uint32_t>(positions.size());
        status.phase = LightingBakePhase::Capturing;
        if (positions.empty()) {
            work->captured = true;
            irradianceWork = std::move(work);
            return Result<void>::Ok();
        }
        DUCT_TRY_ASSIGN(
            work->processor,
            Processing(size, faces / 6,
                       relocating ? render_runtime::LightingBakeGpuOperation::Relocation
                                  : (step == IrradianceStep::SkyCapture
                                         ? render_runtime::LightingBakeGpuOperation::SkyVisibility
                                         : render_runtime::LightingBakeGpuOperation::Irradiance)));
        render_runtime::CubeCaptureSchedule schedule;
        schedule.viewsPerFrame = faces;
        schedule.captureIrradiance = true;
        schedule.gpuFace = [this, work, indices = std::move(indices), step, relocating,
                            geometry = status.round == 1](
                               frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                               rhi::GpuRetirementToken rollback, std::size_t cube,
                               std::uint32_t face,
                               frame_graph::ResourceHandle source) -> Result<void> {
            if (work->volume)
                DUCT_TRY(work->volume->AppendPrepare(graph));
            DUCT_TRY(work->processor->AppendFace(graph, frame, cube, face, source));
            if (face != 5)
                return Result<void>::Ok();
            const auto index = indices[cube];
            render_runtime::LightingBakeGpuRequest task{
                .operation = relocating
                                 ? render_runtime::LightingBakeGpuOperation::Relocation
                                 : (step == IrradianceStep::SkyCapture
                                        ? render_runtime::LightingBakeGpuOperation::SkyVisibility
                                        : render_runtime::LightingBakeGpuOperation::Irradiance),
                .cube = cube,
                .probe = index,
                .maxDistance = frozen->LocateProbe(index).volume.grid.MaxDistance(),
                .offset = probeOffsets[index],
                .includeGeometry = geometry,
                .invalidProbe = probeValid[index] == 0};
            if (work->volume)
                task.irradiance = work->volume->Tiles(graph, index);
            return work->processor->AppendProcess(graph, frame, rollback, task);
        };
        schedule.readyForBatch = [work] { return work->processor->ReadyForBatch(); };
        if (step == IrradianceStep::Transport)
            schedule.irradianceVolume = IrradiancePreview{previousRound, &*previousRound->volume};
        float nearPlane = .05F;
        for (const auto& volume : frozen->IrradianceVolumes()) {
            const auto spacing = volume.grid.Spacing();
            nearPlane = std::min(nearPlane, .1F * std::min({spacing.x, spacing.y, spacing.z}));
        }
        DUCT_TRY_ASSIGN(capture,
                        render_runtime::HdrCubeCapture::Create(
                            gpu, renderer, frozen->RenderWorld(), positions, size,
                            render::OutputId{"irradiance_capture." + std::to_string(serial) + "." +
                                             std::to_string(static_cast<unsigned>(status.stage)) +
                                             "." + std::to_string(static_cast<unsigned>(step)) +
                                             "." + std::to_string(status.round) + "." +
                                             std::to_string(relocationIteration)},
                            nearPlane, 1000, std::move(schedule)));
        irradianceWork = std::move(work);
        status.completedProbes = 0;
        status.totalProbes = static_cast<std::uint32_t>(positions.size());
        status.phase = LightingBakePhase::Capturing;
        return Result<void>::Ok();
    }
    auto StartIrradianceTier() -> Result<void> {
        if (status.stage == LightingBakeStage::IrradianceFinal) {
            relocationIteration = 0;
            return StartIrradianceRound();
        } else {
            probeOffsets.assign(frozen->SkyProbeCount(), {});
            probeValid.assign(frozen->SkyProbeCount(), 1);
            if (previousRound)
                retired.push_back(std::move(previousRound));
        }
        irradianceStep = IrradianceStep::ProbeRelocation;
        relocationIteration = 1;
        return StartIrradianceCapture();
    }
    auto StartIrradianceRound() -> Result<void> {
        irradianceStep = IrradianceStep::Transport;
        return StartIrradianceCapture();
    }
    auto BeginFinal() -> Result<void> {
        DUCT_TRY(TimingStage("Irradiance final"));
        status.stage = LightingBakeStage::IrradianceFinal;
        status.round = status.rounds = 1;
        status.completedProbes = status.totalProbes = 0;
        irradianceStep = IrradianceStep::Transport;
        relocationIteration = 0;
        status.phase = LightingBakePhase::Capturing;
        return Result<void>::Ok();
    }
    auto GpuSnapshot(std::shared_ptr<render_runtime::IrradianceBakeGpuVolume> volume)
        -> std::shared_ptr<Snapshot> {
        auto snapshot = std::make_shared<Snapshot>(resources);
        snapshot->gpuVolume = std::move(volume);
        snapshot->volume = std::shared_ptr<const scene_renderer::GpuIrradianceVolume>(
            snapshot->gpuVolume, &snapshot->gpuVolume->View());
        return snapshot;
    }
    auto PollIrradiance() -> Result<void> {
        if (!irradianceWork)
            return Result<void>::Ok();
        auto& work = *irradianceWork;
        const bool relocating = relocationIteration != 0;
        if (work.processor) {
            DUCT_TRY_ASSIGN(auto results, work.processor->Poll());
            if (!cancelled)
                for (const auto& result : results) {
                    const auto location = frozen->LocateProbe(result.probe);
                    const auto& grid = location.volume.grid;
                    if (relocating) {
                        auto& offset = probeOffsets[result.probe];
                        const bool insideSolid =
                            frozen->IsInsideSolid(grid.SkyPosition(location.index) + offset);
                        if (relocationIteration == 1) {
                            const auto moved = render_assets::RelocateIrradianceProbe(
                                result.visibility, grid.Spacing(), offset, insideSolid);
                            offset = {math::HalfBitsToFloat(math::FloatToHalfBits(moved.x)),
                                      math::HalfBitsToFloat(math::FloatToHalfBits(moved.y)),
                                      math::HalfBitsToFloat(math::FloatToHalfBits(moved.z))};
                        } else {
                            probeValid[result.probe] =
                                !(insideSolid || result.visibility.backfaceFraction >=
                                                     render_assets::kIrradianceBackfaceThreshold);
                        }
                    }
                    ++status.completedProbes;
                }
        }
        if (work.volume)
            DUCT_TRY(work.volume->Poll());
        if (cancelled) {
            if (!capture && (!work.processor || work.processor->IsComplete()))
                irradianceWork.reset();
            return Result<void>::Ok();
        }
        if (work.exporting) {
            if (auto data = work.volume->TakeExports(); !data.empty()) {
                DUCT_TRY_ASSIGN(
                    uploading,
                    RegisterSnapshot(current ? current->descriptions
                                             : std::vector<resource::ReflectionProbeData>{},
                                     std::move(data), current ? current->samples : 0, work.volume));
                uploading->finalIrradiance = status.stage == LightingBakeStage::IrradianceFinal;
                if (current) {
                    uploading->finalReflections = current->finalReflections;
                    uploading->reflectionInputs = current->reflectionInputs;
                }
                irradianceWork.reset();
                status.phase = LightingBakePhase::Uploading;
            }
            return Result<void>::Ok();
        }
        if (work.captured || (capture && capture->IsComplete() && work.processor->IsComplete())) {
            if (capture) {
                DUCT_TRY(capture->Shutdown());
                capture.reset();
            }
            work.processor = nullptr;
            if (relocating) {
                irradianceWork.reset();
                if (++relocationIteration <= 2)
                    return StartIrradianceCapture();
                if (irradianceStep == IrradianceStep::ProbeRelocation) {
                    irradianceStep = IrradianceStep::SkyRelocation;
                    relocationIteration = 1;
                } else {
                    irradianceStep = IrradianceStep::SkyCapture;
                    relocationIteration = 0;
                }
                return StartIrradianceCapture();
            }
            auto volume = work.volume;
            if (previousRound)
                retired.push_back(std::move(previousRound));
            previousRound = GpuSnapshot(volume);
            if (irradianceStep == IrradianceStep::SkyCapture) {
                irradianceWork.reset();
                return StartIrradianceRound();
            }
            if (status.round < status.rounds) {
                irradianceWork.reset();
                ++status.round;
                return StartIrradianceRound();
            }
            work.exporting = true;
            volume->RequestExport();
        }
        return Result<void>::Ok();
    }

    auto ValidateAtlases(const FrozenLightingScene& scene) const -> Result<void> {
        std::vector<resource::IrradianceVolumeResourceDesc> members;
        for (const auto& volume : scene.IrradianceVolumes())
            members.push_back({.volumeId = volume.entity, .grid = volume.grid});
        return render_assets::ValidateIrradianceSetLayout(
            render_assets::MakeIrradianceSetLayout(members),
            std::min(gpu.GetDevice().GetFeatureProfile().limits.maxTexture2DDimension, 16384U));
    }
    auto Start(LightingBakeRequest next) -> Result<void> {
        auto& world = next.world->GetWorld();
        const bool preview = next.mode == LightingBakeMode::Preview;
        const bool onlyLightmaps = next.mode == LightingBakeMode::LightmapsOnly;
        const bool incremental = next.mode == LightingBakeMode::Bake;
        DUCT_TRY_ASSIGN(auto resolved, ReadInputs(next));
        std::vector<core::SceneEntityId> volumes;
        std::vector<core::SceneEntityId> probes;
        if (!onlyLightmaps) {
            world.ForEachEntityWith<const scene::IrradianceVolume>([&](auto entity, const auto&) {
                volumes.push_back(*next.world->GetSceneId(entity));
            });
            scene::ComputeWorldTransforms(world).OnUpdate();
            world.ForEachEntityWith<const scene::ReflectionProbe, const scene::LocalToWorld>(
                [&](auto entity, const auto& probe, const auto& transform) {
                    if (scene::ComputeReflectionProbeVolume(probe, transform).invalid ==
                        scene::ReflectionProbeInvalidReason::None)
                        probes.push_back(*next.world->GetSceneId(entity));
                });
        }

        const bool hasReceivers = !preview && HasStaticLightmapReceivers(*next.world);
        const bool lightmapsFresh = !resolved.physical.reflectionLightmap.revision.empty();
        const bool needLightmaps = hasReceivers && (!incremental || !lightmapsFresh);

        std::vector<resource::IrradianceVolumeData> finalGi;
        bool finalGiFresh = volumes.empty();
        bool reflectionsFresh = probes.empty();
        if (incremental) {
            if (!volumes.empty() && completedIrradiance == resolved.physical.irradiance) {
                const auto complete = [&](const auto& data) {
                    return std::ranges::all_of(volumes, [&](const auto id) {
                        return std::ranges::any_of(data, [&](const auto& item) {
                            return item->description.volumeId == id;
                        });
                    });
                };
                if (current && current->finalIrradiance && complete(current->irradiance)) {
                    finalGi = current->irradiance;
                } else {
                    for (const auto handle : resolved.authored) {
                        DUCT_TRY_ASSIGN(auto volume, resources.Get(handle));
                        finalGi.push_back(volume.get().GetData());
                    }
                }
                finalGiFresh = complete(finalGi);
                if (!finalGiFresh)
                    finalGi.clear();
            }
            if (!probes.empty()) {
                auto finalInputs = resolved.physical;
                if (finalGiFresh)
                    finalInputs.SelectReflectionInputs(IrradianceIdentity(finalGi),
                                                       resolved.physical.reflectionLightmap);
                reflectionsFresh =
                    completedReflections == finalInputs.reflections &&
                    std::ranges::all_of(probes, [&](const auto id) {
                        if (current && current->finalReflections &&
                            current->reflectionInputs == finalInputs.reflections &&
                            current->probeIds.contains(id))
                            return true;
                        const auto entity = next.world->FindBySceneId(id);
                        const auto& probe = *world.TryGetComponent<scene::ReflectionProbe>(*entity);
                        if (probe.reflection.IsNull())
                            return false;
                        const auto loaded = scene_renderer::FindLoadedResourceRef(
                            probe.reflection, assets, resources);
                        if (loaded.IsErr())
                            return false;
                        const auto resource = resources.Get(loaded.Unwrap());
                        return resource.IsOk() && resource.Unwrap().get().GetDesc().probeId == id;
                    });
            }
        }
        const bool needIrradiance = !volumes.empty() && (!incremental || !finalGiFresh);
        const bool needReflections = !probes.empty() && (!incremental || needIrradiance ||
                                                         needLightmaps || !reflectionsFresh);
        if (!needIrradiance && !needReflections && !needLightmaps) {
            upToDateFeedback = incremental && (hasReceivers || !volumes.empty() || !probes.empty());
            status.phase = LightingBakePhase::Idle;
            status.diagnostic.clear();
            return Result<void>::Ok();
        }

        if (needLightmaps) {
            const auto preference = next.rayBakeBackend.value_or(startupRayPreference);
            const auto& profile = gpu.GetDevice().GetFeatureProfile();
            if (preference == RayBakeBackendPreference::Hardware &&
                !profile.supportsInlineRayQuery) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Force Hardware Lightmap requires inline ray query support",
                    ErrorSubsystem::Rendering);
            }
            lightmapBackend =
                preference != RayBakeBackendPreference::Software && profile.supportsInlineRayQuery
                    ? RayBakeBackend::Hardware
                    : RayBakeBackend::Software;
            if (lightmapBackend == RayBakeBackend::Hardware && !hardwareLightmapShader) {
                if (!shaderLibrary) {
                    return Result<void>::Err(ErrorCode::NotInitialized,
                                             "Lightmap shader library not initialized",
                                             ErrorSubsystem::Rendering);
                }
                DUCT_TRY_ASSIGN(
                    hardwareLightmapShader,
                    shaderLibrary->FindVariantStage({.shader = {"render_runtime.lightmap_bake"},
                                                     .variant = "ray_query",
                                                     .entryPoint = {"main"}},
                                                    shader::Stage::Compute, profile.backend));
            }
        }

        DUCT_TRY(CloseProcessors());
        BeginTiming();
        const bool reusePreview =
            completedPreview && (incremental || preview) && needIrradiance &&
            completedPreview->irradianceInputs == resolved.physical.irradiance &&
            (!preview || !current || current->reflectionInputs != resolved.physical.reflections);
        AdoptInputs(std::move(resolved));
        request = std::move(next);
        generation = request->documentGeneration();
        verifiedEditSequence = request->document->CommandStack().SourceEditSequence();
        sourceScene = request->document->Source().sourceAssetId.value_or(core::AssetId{});
        DUCT_TRY_ASSIGN(revision, request->document->SourceRevision());
        failureReported = false;
        serial = nextResourceScope.fetch_add(1, std::memory_order_relaxed) + 1;
        dependencies.clear();
        bakeIrradiance = needIrradiance;
        bakeReflections = needReflections;
        cancelled = false;
        status.diagnostic.clear();
        requestInputs = inputs;
        if (needLightmaps) {
            DUCT_TRY(TimingStage("Prepare lightmaps"));
            DUCT_TRY_ASSIGN(auto source, FreezeLightmapBakeScene(
                                             *request->world, assets, resources,
                                             request->environmentFallback
                                                 ? request->environmentFallback->environmentAssetId
                                                 : core::AssetId{}));
            auto preparation = std::make_unique<LightmapPreparation>(std::move(source));
            DUCT_TRY_ASSIGN(preparation->job,
                            jobs.Submit({.body =
                                             [work = preparation.get(),
                                              backend = lightmapBackend](jobs::JobContext&) {
                                                 work->result.emplace(PackLightmapBakeScene(
                                                     work->source, work->cancelled, backend));
                                             },
                                         .debugName = "Editor.PrepareLightmaps"}));
            lightmapPreparation = std::move(preparation);
        }
        if (!bakeIrradiance && !bakeReflections) {
            status.phase = LightingBakePhase::Capturing;
            return ContinueAfterIrradiance();
        }

        DUCT_TRY_ASSIGN(auto clone, FrozenLightingScene::Freeze(*request->world, assets, resources,
                                                                request->environmentFallback,
                                                                requestInputs.lightmaps));
        if (bakeIrradiance)
            DUCT_TRY(ValidateAtlases(*clone));
        for (auto id : clone->SourceAssets()) {
            DUCT_TRY_ASSIGN(auto path, assets.GetPath(id));
            dependencies.emplace_back(id, path);
        }
        if (!reusePreview && bakeIrradiance)
            completedPreview.reset();
        frozen = std::move(clone);
        reflectionIrradiance.clear();
        if (previousRound)
            retired.push_back(std::move(previousRound));
        reflectionWork.reset();
        encoded.clear();
        stage = 0;
        status.published = false;
        status.phase = LightingBakePhase::Capturing;
        status.activeSamples = request->quality.sampleStages.front();
        status.targetSamples = request->quality.sampleStages.back();
        if (reusePreview) {
            probeOffsets = completedPreview->offsets;
            probeValid = completedPreview->valid;
            previousRound = GpuSnapshot(completedPreview->snapshot->gpuVolume);
            AdoptIrradiance(completedPreview->snapshot->irradiance);
            SelectReflectionInputs(requestInputs.reflectionLightmap);
            if (!preview)
                return BeginFinal();
            reflectionIrradiance = completedPreview->snapshot->irradiance;
        } else if (!bakeIrradiance && !finalGi.empty()) {
            AdoptIrradiance(std::move(finalGi));
            reflectionIrradiance = adoptedIrradiance;
            DUCT_TRY_ASSIGN(previousRound, RegisterSnapshot({}, reflectionIrradiance, 0));
            previousRound->finalIrradiance = true;
        }
        SelectReflectionInputs(requestInputs.reflectionLightmap);
        if (bakeIrradiance && !reusePreview) {
            DUCT_TRY(TimingStage("Irradiance preview"));
            status.stage = LightingBakeStage::IrradiancePreview;
            status.round = 1;
            status.rounds = 2;
            return StartIrradianceTier();
        }
        return ContinueAfterIrradiance();
    }
    auto StartFilter() -> Result<void> {
        if (!reflectionWork || !reflectionWork->captured || reflectionWork->exporting)
            return Result<void>::Ok();
        status.activeSamples = request->quality.sampleStages[stage];
        status.phase = LightingBakePhase::Filtering;
        // The complete FP16 preview is a separate existing consumer, including after cancellation
        // of final encoding. Publication encodes the retained GPU tier, not this exported copy.
        DUCT_TRY(reflectionWork->images->RequestExport(static_cast<std::uint32_t>(stage)));
        reflectionWork->exporting = true;
        return Result<void>::Ok();
    }
    auto PollLightmaps() -> Result<void> {
        if (lightmapPreparation && jobs.IsComplete(lightmapPreparation->job)) {
            auto preparation = std::move(lightmapPreparation);
            DUCT_TRY(jobs.Wait(preparation->job));
            if (!cancelled) {
                DUCT_TRY_ASSIGN(lightmapInput, std::move(*preparation->result));
                lightmapInput->receiverMeshes = std::move(preparation->source.meshes);
            }
        }
        if (!lightmapWork && lightmapInput && status.stage == LightingBakeStage::Lightmaps &&
            status.phase == LightingBakePhase::Capturing) {
            if (!lightmapShader)
                return Result<void>::Err(ErrorCode::NotInitialized,
                                         "Lightmap bake shader is not initialized",
                                         ErrorSubsystem::Rendering);
            auto& input = *lightmapInput;
            std::vector<render_runtime::LightmapBakeTile> tiles;
            for (const auto& receiver : input.receivers)
                tiles.push_back({receiver.x, receiver.y, receiver.size});
            const auto covered = std::ranges::count_if(
                input.texels, [](const auto& texel) { return texel.sample[1] != 0; });
            const auto uploadStarted = platform::ReadMonotonicTimeNs();
            auto createScene = [&]() -> Result<std::unique_ptr<render_runtime::RayBakeGpuScene>> {
                if (lightmapBackend == RayBakeBackend::Software)
                    return render_runtime::RayBakeGpuScene::Create(gpu, input.ray.scene,
                                                                   input.ray.maskAlpha);
                DUCT_TRY_ASSIGN(const auto workBytes,
                                render_runtime::LightmapBakeGpuProcessor::RequiredWorkBytes(
                                    gpu.GetDevice().GetFeatureProfile().limits, tiles));
                return render_runtime::RayBakeGpuScene::CreateHardware(
                    gpu, renderer, input.ray.scene, input.ray.hardware, workBytes,
                    input.ray.maskAlpha);
            };
            DUCT_TRY_ASSIGN(auto scene, createScene());
            const auto& package = lightmapBackend == RayBakeBackend::Hardware
                                      ? *hardwareLightmapShader
                                      : *lightmapShader;
            DUCT_TRY_ASSIGN(lightmapWork,
                            render_runtime::LightmapBakeGpuProcessor::Create(
                                *scene, package, std::as_bytes(std::span{input.texels}),
                                input.width, input.height, tiles, request->quality.lightmapPairs));
            rayBakeGpu = std::move(scene);
            DUCT_LOG_INFO(log::Category{"LightingBake"},
                          "Lightmap upload: mode=%s pairs=%u covered_texels=%zu ms=%.3f",
                          lightmapBackend == RayBakeBackend::Hardware ? "hardware" : "software",
                          request->quality.lightmapPairs, static_cast<std::size_t>(covered),
                          (platform::ReadMonotonicTimeNs() - uploadStarted) / 1e6);
            input.ray.scene = std::vector<BakeUint4>{};
            input.ray.maskAlpha = std::vector<std::uint32_t>{};
            input.ray.hardware.clear();
            input.texels = std::vector<TexelWorkItem>{};
            DUCT_TRY(TimingStage("Surface lightmaps"));
            status.stage = LightingBakeStage::Lightmaps;
            status.phase = LightingBakePhase::Filtering;
            status.completedProbes = 0;
            status.totalProbes = static_cast<std::uint32_t>(tiles.size());
            status.targetSamples = status.activeSamples = 2 * request->quality.lightmapPairs;
        }
        if (lightmapWork) {
            DUCT_TRY(lightmapWork->Poll());
            status.completedProbes = lightmapWork->CompletedTiles();
            if (lightmapWork->IsComplete()) {
                if (!cancelled) {
                    const auto progress = lightmapWork->Progress();
                    const auto hardware = rayBakeGpu->HardwareBuildStats();
                    DUCT_LOG_INFO(
                        log::Category{"LightingBake"},
                        "Lightmap GPU: skipped_tiles=%u total_tiles=%u submitted_frames=%u "
                        "blas=%zu blas_ms=%.3f tlas_ms=%.3f trace_ms=%.3f denoise_export_ms=%.3f",
                        progress.skippedTraceTiles, progress.totalTraceTiles,
                        progress.submittedFrames, hardware.uniqueBlas, hardware.blasNs / 1e6,
                        hardware.tlasNs / 1e6, progress.traceNs / 1e6,
                        progress.denoiseExportNs / 1e6);
                    const auto publishStarted = platform::ReadMonotonicTimeNs();
                    auto& input = *lightmapInput;
                    auto pixels = lightmapWork->TakePixels();
                    if (publishLightmaps) {
                        pendingLightmapPublication.emplace(resource::LightmapResourceDesc{
                            .sourceScene = sourceScene,
                            .width = input.width,
                            .height = input.height,
                            .inputRevision = requestInputs.lightmaps,
                            .dependencies = std::move(input.dependencies),
                            .pixels = pixels});
                        for (const auto& receiver : input.receivers)
                            pendingLightmapPublication->surfaces.push_back(
                                {receiver.entity, receiver.surface.mesh, receiver.surface.artifact,
                                 receiver.surface.uvScaleBias});
                    }
                    DUCT_TRY_ASSIGN(auto mounted,
                                    RegisterLightmapAtlas(
                                        resources, serial, input.width, input.height,
                                        input.receivers, std::move(pixels),
                                        std::move(input.receiverMeshes), requestInputs.lightmaps,
                                        request->quality.lightmapPairs));
                    DUCT_TRY(request->world->SetLightmaps(std::move(mounted)));
                    DUCT_TRY(AdoptMountedLightmap());
                    if (observed)
                        feedback = "Lightmaps baked in memory";
                    DUCT_LOG_INFO(log::Category{"LightingBake"},
                                  "Lightmaps baked in memory: %zu receivers, publish_ms=%.3f",
                                  input.receivers.size(),
                                  (platform::ReadMonotonicTimeNs() - publishStarted) / 1e6);
                    status.phase = LightingBakePhase::Capturing;
                }
                DUCT_TRY(ReleaseLightmapWork());
                lightmapInput.reset();
            }
        }
        return Result<void>::Ok();
    }
    auto Poll() -> Result<void> {
        std::erase_if(retired, [&](const auto& snapshot) {
            return !snapshot->lastUse ||
                   gpu.GetDevice().IsGpuProgressRetired(snapshot->lastUse->progress);
        });
        if (request && Active() && !cancelled && !Current()) {
            if (!Current(true))
                completedPreview.reset();
            Stop(LightingBakePhase::Idle);
            if (current)
                status.preview = LightingPreviewValidity::Stale;
            status.diagnostic = "Source changed; previous complete preview retained";
        }
        if (encoder) {
            DUCT_TRY(encoder->Poll());
            auto completed = encoder->TakeResults();
            if (!cancelled && Current() && !completed.empty()) {
                encoded = std::move(completed);
            }
        }
        if (reflectionWork) {
            if (reflectionWork->processor) {
                DUCT_TRY_ASSIGN(auto completed, reflectionWork->processor->Poll());
                (void)completed;
            }
            DUCT_TRY(reflectionWork->images->Poll());
        }
        if (capture) {
            DUCT_TRY(capture->Poll());
            if (status.stage == LightingBakeStage::Reflections)
                status.completedProbes = capture->CompletedCubeCount();
            if (cancelled && capture->IsRetired()) {
                DUCT_TRY(capture->Shutdown());
                capture.reset();
            } else if (reflectionWork && capture->IsComplete() &&
                       reflectionWork->processor->IsComplete()) {
                DUCT_TRY(capture->Shutdown());
                capture.reset();
                reflectionWork->processor = nullptr;
                reflectionWork->captured = true;
                status.phase = LightingBakePhase::Filtering;
            }
        }
        if (cancelled && reflectionWork && !capture &&
            (!reflectionWork->processor || reflectionWork->processor->IsComplete()) &&
            (!encoder || encoder->IsRetired()))
            reflectionWork.reset();
        DUCT_TRY(PollIrradiance());
        DUCT_TRY(PollLightmaps());
        if (!cancelled && !capture && !irradianceWork && !uploading &&
            status.phase == LightingBakePhase::Capturing) {
            if (status.stage == LightingBakeStage::IrradiancePreview ||
                status.stage == LightingBakeStage::IrradianceFinal)
                DUCT_TRY(StartIrradianceTier());
            else if (!reflectionWork)
                DUCT_TRY(ContinueAfterIrradiance());
        }
        if (!cancelled && !capture && reflectionWork && reflectionWork->captured && !uploading &&
            frozen && status.phase == LightingBakePhase::Filtering) {
            if (reflectionWork->exporting) {
                auto descriptions = reflectionWork->images->TakeExport();
                if (!descriptions.empty()) {
                    DUCT_TRY_ASSIGN(uploading,
                                    RegisterSnapshot(std::move(descriptions), reflectionIrradiance,
                                                     request->quality.sampleStages[stage],
                                                     (request->mode == LightingBakeMode::Preview) &&
                                                             completedPreview
                                                         ? completedPreview->snapshot->gpuVolume
                                                         : nullptr));
                    uploading->finalIrradiance = !(request->mode == LightingBakeMode::Preview) &&
                                                 !reflectionIrradiance.empty();
                    uploading->finalReflections = !(request->mode == LightingBakeMode::Preview);
                    uploading->reflectionInputs = requestInputs.reflections;
                    status.phase = LightingBakePhase::Uploading;
                    reflectionWork->exporting = false;
                }
            } else
                DUCT_TRY(StartFilter());
        }
        if (cancelled && !capture && !reflectionWork && !irradianceWork && !lightmapWork &&
            (!encoder || encoder->IsRetired())) {
            closeProcessorsRequested = true;
            frozen.reset();

            if (previousRound)
                retired.push_back(std::move(previousRound));
            reflectionIrradiance.clear();
        }
        return Result<void>::Ok();
    }
};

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

LightingBake::LightingBake(resource::Registry& resources, const resource::AssetRegistry& assets,
                           gpu_runtime::Runtime& gpu, render_runtime::Instance& renderer,
                           jobs::JobSystem& jobs, DocumentController* documentResources)
    : impl_(std::make_unique<Impl>(resources, assets, gpu, renderer, jobs, documentResources)) {}
LightingBake::~LightingBake() {
    auto closed = Shutdown();
    if (closed.IsErr())
        duct::Fatal("LightingBake", closed.GetError());
}
auto LightingBake::InitializeShaders(const shader::Library& shaders) -> Result<void> {
    if (impl_->processingShader && impl_->encoderShader && impl_->lightmapShader)
        return Result<void>::Ok();
    const auto backend = impl_->gpu.GetDevice().GetBackend();
    DUCT_TRY_ASSIGN(auto processing,
                    shaders.FindVariantStage(
                        {.shader = {"render_runtime.lighting_bake"}, .entryPoint = {"main"}},
                        shader::Stage::Compute, backend));
    DUCT_TRY_ASSIGN(auto encoding,
                    shaders.FindVariantStage({.shader = {"render_runtime.reflection_cube_encode"},
                                              .entryPoint = {"main"}},
                                             shader::Stage::Compute, backend));
    DUCT_TRY_ASSIGN(auto lightmap,
                    shaders.FindVariantStage(
                        {.shader = {"render_runtime.lightmap_bake"}, .entryPoint = {"main"}},
                        shader::Stage::Compute, backend));
    impl_->processingShader = std::move(processing);
    impl_->encoderShader = std::move(encoding);
    DUCT_TRY_ASSIGN(impl_->startupRayPreference, StartupRayBakePreference());
    impl_->shaderLibrary = &shaders;
    impl_->lightmapShader = std::move(lightmap);
    return Result<void>::Ok();
}
auto LightingBake::AppendEncoding(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                  rhi::GpuRetirementToken rollback) -> Result<void> {
    if (impl_->lightmapWork)
        DUCT_TRY(impl_->lightmapWork->Append(graph, frame));
    if (impl_->irradianceWork && impl_->irradianceWork->processor)
        DUCT_TRY(impl_->irradianceWork->processor->AppendReadback(graph));
    if (impl_->reflectionWork && impl_->reflectionWork->processor)
        DUCT_TRY(impl_->reflectionWork->processor->AppendReadback(graph));
    if (impl_->irradianceWork && impl_->irradianceWork->volume) {
        DUCT_TRY(impl_->irradianceWork->volume->AppendPrepare(graph));
        DUCT_TRY(impl_->irradianceWork->volume->AppendExport(graph, frame, rollback));
    }
    if (impl_->reflectionWork)
        DUCT_TRY(impl_->reflectionWork->images->AppendExport(graph, frame, rollback));
    return impl_->encoder ? impl_->encoder->AppendCommands(graph, frame, rollback)
                          : Result<void>::Ok();
}
auto LightingBake::Request(LightingBakeRequest request) -> Result<void> {
    if (!request.world || !request.document || !request.documentGeneration ||
        !std::has_single_bit(request.quality.cubeSize) || request.quality.sampleStages.empty() ||
        request.quality.sampleStages.front() == 0 ||
        !std::ranges::is_sorted(request.quality.sampleStages) ||
        std::adjacent_find(request.quality.sampleStages.begin(),
                           request.quality.sampleStages.end()) !=
            request.quality.sampleStages.end())
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Lighting bake requires an author document and increasing sample stages",
            ErrorSubsystem::Editor);
    if (HasWork())
        return Result<void>::Err(ErrorCode::InvalidState, "Cancel the bake first",
                                 ErrorSubsystem::Editor);
    impl_->upToDateFeedback = false;
    auto started = impl_->Start(std::move(request));
    if (started.IsErr())
        Fail(started.GetError());
    return started;
}
void LightingBake::Cancel() noexcept {
    impl_->targets.clear();
    if (impl_->observed)
        impl_->feedback = "Lighting bake cancelled";
    impl_->queuedMode.reset();
    impl_->autoPreviewPending = false;
    if (impl_->completedPreview && impl_->Current()) {
        if (impl_->current != impl_->completedPreview->snapshot) {
            if (impl_->current)
                impl_->retired.push_back(std::move(impl_->current));
            impl_->current = impl_->completedPreview->snapshot;
        }
        impl_->AdoptIrradiance(impl_->current->irradiance);
        impl_->SelectReflectionInputs(impl_->requestInputs.reflectionLightmap);
        impl_->status.preview = LightingPreviewValidity::Current;
    }
    impl_->Stop(LightingBakePhase::Cancelled);
}
void LightingBake::Invalidate(bool queued) noexcept {
    if (impl_->completedPreview &&
        impl_->completedPreview->irradianceInputs != impl_->inputs.irradiance)
        impl_->completedPreview.reset();
    impl_->Stop(queued ? LightingBakePhase::Queued : LightingBakePhase::Idle);
    if (impl_->current)
        impl_->status.preview = LightingPreviewValidity::Stale;
}
void LightingBake::Fail(const Error& error) {
    impl_->queuedMode.reset();
    impl_->autoPreviewPending = false;
    if (impl_->publishProbes) {
        if (impl_->bakeIrradiance)
            impl_->completedIrradiance.clear();
        if (impl_->bakeReflections)
            impl_->completedReflections.clear();
    }
    impl_->Stop(LightingBakePhase::Failed);
    impl_->status.diagnostic = std::string(error.Message());
    if (!impl_->failureReported) {
        impl_->failureReported = true;
        if (impl_->observed)
            impl_->feedback = "Lighting bake failed: " + impl_->status.diagnostic;
        log::WriteErrorAt(
            log::Level::Warn, log::Category{"LightingBake"}, __FILE__, __LINE__,
            Error{error}.WithContext("Lighting bake request " + std::to_string(impl_->serial)));
    }
}
auto LightingBake::Poll() -> Result<void> {
    auto polled = [&]() -> Result<void> {
        DUCT_TRY(impl_->Poll());
        if (impl_->publication &&
            std::holds_alternative<Impl::EncodingPublication>(impl_->publication->stage) &&
            impl_->publication->association == Impl::Association::None && impl_->Current()) {
            const auto targets = impl_->targets;
            DUCT_TRY(Publish(*impl_->publication->owner, targets));
        }
        if (impl_->PublicationReceipt() &&
            impl_->publication->association == Impl::Association::None) {
            DUCT_TRY_ASSIGN(auto complete, impl_->CheckPublication());
            if (complete) {
                if (impl_->Current())
                    impl_->AcceptPublication();
                else
                    Invalidate(false);
            }
        }
        return Result<void>::Ok();
    }();
    if (polled.IsErr())
        Fail(polled.GetError());
    return polled;
}
auto LightingBake::Capture() noexcept -> render_runtime::HdrCubeCapture* {
    return impl_->capture.get();
}
auto LightingBake::CanSubmitPreview(const LightingPreview& offered) const -> bool {
    if (!offered || (impl_->current && offered.get() == &impl_->current->probes))
        return true; // A stale, previously accepted complete preview remains usable.
    return impl_->uploading && offered.get() == &impl_->uploading->probes && !impl_->cancelled &&
           impl_->Current();
}
auto LightingBake::PreviewForFrame() -> Result<LightingPreview> {
    if (impl_->uploading) {
        const bool fresh = impl_->Current();
        if (!fresh) {
            impl_->Stop(LightingBakePhase::Idle);
            if (impl_->current)
                impl_->status.preview = LightingPreviewValidity::Stale;
        }
    }
    auto snapshot = impl_->uploading ? impl_->uploading : impl_->current;
    return Result<LightingPreview>::Ok(snapshot ? LightingPreview{snapshot, &snapshot->probes}
                                                : LightingPreview{});
}
auto LightingBake::IrradianceForFrame() -> IrradiancePreview {
    const auto snapshot = impl_->uploading ? impl_->uploading : impl_->current;
    if (!snapshot || (snapshot->irradiance.empty() && !snapshot->gpuVolume))
        return {};
    const auto* context = impl_->request    ? &*impl_->request
                          : impl_->observed ? &*impl_->observed
                                            : nullptr;
    const auto generation = impl_->request ? impl_->generation : impl_->observedGeneration;
    const auto source = impl_->request ? impl_->sourceScene : impl_->observedSourceScene;
    if (!context || context->documentGeneration() != generation ||
        context->document->Source().sourceAssetId.value_or(core::AssetId{}) != source)
        return {};
    std::vector<core::SceneEntityId> ids;
    if (snapshot->gpuVolume)
        for (const auto& region : snapshot->gpuVolume->View().layout.regions)
            ids.push_back(region.volumeId);
    else
        for (const auto& data : snapshot->irradiance)
            ids.push_back(data->description.volumeId);
    std::size_t authors = 0;
    context->world->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
        [&](auto, const auto&) { ++authors; });
    if (authors != ids.size())
        return {};
    for (const auto id : ids) {
        const auto entity = context->world->FindBySceneId(id);
        if (!entity || !context->world->GetWorld().HasComponent<scene::IrradianceVolume>(*entity))
            return {};
    }
    return IrradiancePreview{snapshot, &*snapshot->volume};
}

auto LightingBake::FinishFrame(rhi::FrameResourceContext frame,
                               std::optional<rhi::GpuRetirementToken> submitted,
                               LightingPreview offered) -> Result<void> {
    if (submitted)
        impl_->lastSubmitted = submitted;
    std::optional<Error> failure;
    const auto finish = [&](Result<void> result) {
        if (result.IsErr()) {
            auto error = std::move(result).TakeError();
            failure =
                failure ? std::move(*failure).WithRelated(std::move(error)) : std::move(error);
        }
    };
    if (impl_->capture)
        finish(impl_->capture->FinishFrame(submitted));
    if (impl_->encoder)
        finish(impl_->encoder->FinishFrame(submitted));
    if (impl_->lightmapWork)
        finish(impl_->lightmapWork->FinishFrame(submitted));
    if (impl_->irradianceWork) {
        if (impl_->irradianceWork->processor)
            finish(impl_->irradianceWork->processor->FinishFrame(submitted));
        if (impl_->irradianceWork->volume)
            finish(impl_->irradianceWork->volume->FinishFrame(frame, submitted));
    }
    if (impl_->reflectionWork) {
        if (impl_->reflectionWork->processor)
            finish(impl_->reflectionWork->processor->FinishFrame(submitted));
        if (submitted &&
            (impl_->reflectionWork->processor || (impl_->encoder && !impl_->encoder->IsRetired())))
            impl_->reflectionWork->images->MarkUsed(frame, *submitted);
        finish(impl_->reflectionWork->images->FinishFrame(frame, submitted));
    }
    if (!submitted)
        return failure ? Result<void>::Err(std::move(*failure)) : Result<void>::Ok();
    if (impl_->previousRound) {
        impl_->previousRound->lastUse = submitted;
        impl_->previousRound->lastFrame = frame;
        if (impl_->previousRound->gpuVolume)
            impl_->previousRound->gpuVolume->MarkUsed(frame, *submitted);
    }
    for (auto& snapshot : impl_->retired)
        if (offered.get() == &snapshot->probes) {
            snapshot->lastUse = submitted;
            snapshot->lastFrame = frame;
            if (snapshot->gpuVolume)
                snapshot->gpuVolume->MarkUsed(frame, *submitted);
        }
    if (impl_->current && offered.get() == &impl_->current->probes) {
        impl_->current->lastUse = submitted;
        impl_->current->lastFrame = frame;
        if (impl_->current->gpuVolume)
            impl_->current->gpuVolume->MarkUsed(frame, *submitted);
    }
    if (failure) {
        if (impl_->uploading && offered.get() == &impl_->uploading->probes) {
            impl_->uploading->lastUse = submitted;
            impl_->uploading->lastFrame = frame;
            if (impl_->uploading->gpuVolume)
                impl_->uploading->gpuVolume->MarkUsed(frame, *submitted);
        }
        return Result<void>::Err(std::move(*failure));
    }
    if (impl_->uploading && offered.get() == &impl_->uploading->probes) {
        // Native submission proves the whole Forward residency transaction succeeded.
        impl_->uploading->lastUse = submitted;
        impl_->uploading->lastFrame = frame;
        if (impl_->uploading->gpuVolume)
            impl_->uploading->gpuVolume->MarkUsed(frame, *submitted);
        if (!impl_->Current()) {
            impl_->retired.push_back(std::move(impl_->uploading));
            impl_->Stop(LightingBakePhase::Idle);
            if (impl_->current)
                impl_->status.preview = LightingPreviewValidity::Stale;
            return Result<void>::Ok();
        }
        if (impl_->current)
            impl_->retired.push_back(std::move(impl_->current));
        impl_->current = std::move(impl_->uploading);
        if (impl_->status.stage == LightingBakeStage::Reflections)
            impl_->publishedProbes.clear();
        else
            impl_->publishedVolumes.clear();
        impl_->status.samples = impl_->current->samples;
        impl_->status.published = false;
        impl_->status.preview = LightingPreviewValidity::Current;
        if (impl_->status.stage != LightingBakeStage::Reflections) {
            if (impl_->status.stage == LightingBakeStage::IrradiancePreview) {
                impl_->completedPreview.emplace(
                    Impl::CompletedPreview{impl_->current, impl_->probeOffsets, impl_->probeValid,
                                           impl_->requestInputs.irradiance});
                if (!(impl_->request->mode == LightingBakeMode::Preview))
                    return impl_->BeginFinal();
            } else {
                impl_->completedIrradiance = impl_->requestInputs.irradiance;
            }
            impl_->reflectionIrradiance = impl_->current->irradiance;
            impl_->AdoptIrradiance(impl_->reflectionIrradiance);
            impl_->SelectReflectionInputs(impl_->requestInputs.reflectionLightmap);
            impl_->status.stage = impl_->lightmapPreparation || impl_->lightmapInput
                                      ? LightingBakeStage::Lightmaps
                                      : LightingBakeStage::Reflections;
            impl_->status.phase = LightingBakePhase::Capturing;
            return Result<void>::Ok();
        }
        if ((impl_->request->mode == LightingBakeMode::Preview) && impl_->completedPreview)
            impl_->completedPreview->snapshot = impl_->current;
        if (++impl_->stage < impl_->request->quality.sampleStages.size()) {
            impl_->status.phase = LightingBakePhase::Filtering;
            return Result<void>::Ok();
        }
        impl_->closeProcessorsRequested = true;
        if (!(impl_->request->mode == LightingBakeMode::Preview))
            impl_->completedReflections = impl_->requestInputs.reflections;
        impl_->status.phase = LightingBakePhase::Complete;
        impl_->encoded.clear();
        impl_->frozen.reset();
    }
    return Result<void>::Ok();
}
void LightingBake::NotifyUntrackableSubmission() noexcept {
    impl_->untrackable = true;
    if (impl_->encoder)
        impl_->encoder->NotifyUntrackableSubmission();
    if (impl_->lightmapWork)
        impl_->lightmapWork->NotifyUntrackableSubmission();
    if (impl_->capture)
        impl_->capture->NotifyUntrackableSubmission();
    if (impl_->irradianceWork) {
        if (impl_->irradianceWork->processor)
            impl_->irradianceWork->processor->NotifyUntrackableSubmission();
        if (impl_->irradianceWork->volume)
            impl_->irradianceWork->volume->NotifyUntrackableSubmission();
    }
    if (impl_->reflectionWork) {
        if (impl_->reflectionWork->processor)
            impl_->reflectionWork->processor->NotifyUntrackableSubmission();
        impl_->reflectionWork->images->NotifyUntrackableSubmission();
    }
    impl_->Stop(LightingBakePhase::Idle);
}
auto LightingBake::Shutdown() -> Result<void> {
    DUCT_TRY(impl_->ClearSessionLightmaps());
    impl_->upToDateFeedback = false;
    impl_->queuedMode.reset();
    impl_->autoPreviewPending = false;
    impl_->Stop(LightingBakePhase::Idle);
    if (impl_->lightmapPreparation) {
        auto preparation = std::move(impl_->lightmapPreparation);
        DUCT_TRY(impl_->jobs.Wait(preparation->job));
    }
    // An exiting caller cannot supply the last completed main frame.
    impl_->timing.RecordFrame(std::nullopt);
    DUCT_TRY(impl_->ReleaseLightmapWork());
    if (impl_->encoder) {
        DUCT_TRY(impl_->encoder->Shutdown());
        impl_->encoder.reset();
    }
    if (impl_->capture) {
        DUCT_TRY(impl_->capture->Shutdown());
        impl_->capture.reset();
    }
    DUCT_TRY(impl_->CloseProcessors());
    if (impl_->irradianceWork) {
        if (impl_->irradianceWork->volume)
            DUCT_TRY(impl_->irradianceWork->volume->Shutdown());
        impl_->irradianceWork.reset();
    }
    if (impl_->reflectionWork) {
        DUCT_TRY(impl_->reflectionWork->images->Shutdown());
        impl_->reflectionWork.reset();
    }
    if (impl_->untrackable && !impl_->gpu.GetDevice().IsDeviceLost())
        impl_->gpu.GetDevice().WaitIdle();
    if (!impl_->gpu.GetDevice().IsDeviceLost()) {
        if (impl_->previousRound && impl_->previousRound->lastUse)
            DUCT_TRY(
                impl_->gpu.GetDevice().WaitForFrameCompletion(impl_->previousRound->lastFrame));
        for (const auto& snapshot : impl_->retired)
            if (snapshot->lastUse)
                DUCT_TRY(impl_->gpu.GetDevice().WaitForFrameCompletion(snapshot->lastFrame));
        if (impl_->current && impl_->current->lastUse)
            DUCT_TRY(impl_->gpu.GetDevice().WaitForFrameCompletion(impl_->current->lastFrame));
    }
    impl_->retired.clear();
    impl_->previousRound.reset();
    impl_->reflectionIrradiance.clear();
    impl_->current.reset();
    impl_->uploading.reset();
    impl_->completedPreview.reset();
    impl_->frozen.reset();

    impl_->request.reset();
    impl_->observed.reset();
    impl_->observedInputsKey.reset();
    return impl_->LogTimingReports();
}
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

auto LightingBake::RecordFrameTiming(const std::optional<app::FrameTiming>& frame) -> Result<void> {
    impl_->timing.RecordFrame(frame);
    return impl_->LogTimingReports();
}

auto LightingBake::BakeStartedNs() const noexcept -> std::optional<std::uint64_t> {
    return impl_->timing.StartedNs();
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
             (giChanged && (impl_->bakeIrradiance || impl_->bakeReflections)) ||
             (reflectionsChanged && impl_->bakeReflections) ||
             (lightmapsChanged &&
              (impl_->lightmapPreparation || impl_->lightmapInput || impl_->lightmapWork ||
               impl_->pendingLightmapPublication || impl_->PublishingLightmap())));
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
        const bool wantsPublication =
            mode == LightingBakeMode::Bake || mode == LightingBakeMode::RebuildAll;
        const bool registered = wantsPublication && project.FindLightingBakeScene(sourceScene);
        const bool wantsLightmapPublication = receivers && mode != LightingBakeMode::Preview;
        const bool registeredLightmap =
            wantsLightmapPublication && project.FindLightingBakeScene(sourceScene);
        if ((wantsPublication || wantsLightmapPublication) && !sourceScene.IsNull() &&
            project.IsScanning() && !registered && !registeredLightmap) {
            // The first catalog adoption decides whether this document can publish.
        } else if (wantsPublication && !registered && !receivers) {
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
               !impl_->pendingLightmapPublication && !impl_->publication &&
               impl_->timing.Active()) {
        DUCT_TRY(impl_->CompleteTiming());
    }
    return Result<void>::Ok();
}
void LightingBake::Bake() noexcept {
    if (HasWork())
        return;
    impl_->Queue(LightingBakeMode::Bake);
}
void LightingBake::BakeLightmapsOnly() noexcept {
    if (HasWork())
        return;
    impl_->Queue(LightingBakeMode::LightmapsOnly);
}
void LightingBake::RebuildAll() noexcept {
    if (HasWork())
        return;
    impl_->Queue(LightingBakeMode::RebuildAll);
}
void LightingBake::Preview() noexcept {
    if (HasWork())
        return;
    impl_->Queue(LightingBakeMode::Preview);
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
void LightingBake::SetAutoPreview(bool enabled) noexcept {
    impl_->autoPreview = enabled;
    if (!enabled)
        impl_->autoPreviewPending = false;
}

auto LightingBake::AutoPreview() const noexcept -> bool {
    return impl_->autoPreview;
}
auto LightingBake::HasWork() const noexcept -> bool {
    return impl_->queuedMode || impl_->Active();
}
auto LightingBake::HasPreview() const noexcept -> bool {
    return impl_->current || impl_->completedPreview;
}
auto FormatLightingCount(std::uint64_t value) -> std::string {
    auto text = std::to_string(value);
    for (auto i = static_cast<std::ptrdiff_t>(text.size()) - 3; i > 0; i -= 3)
        text.insert(static_cast<std::size_t>(i), ",");
    return text;
}
namespace {
auto Activity(const LightingBakeStatus& status) -> std::string {
    if (status.saving)
        return "Saving";
    switch (status.phase) {
    case LightingBakePhase::Queued:
        return "Queued";
    case LightingBakePhase::Capturing:
    case LightingBakePhase::Filtering:
    case LightingBakePhase::Uploading:
        if (status.stage != LightingBakeStage::Reflections)
            return "Baking " + FormatLightingCount(status.completedProbes) + "/" +
                   FormatLightingCount(status.totalProbes);
        return "Baking " + FormatLightingCount(status.activeSamples) + "/" +
               FormatLightingCount(status.targetSamples);
    case LightingBakePhase::Cancelled:
        return "Cancelled";
    case LightingBakePhase::Failed:
        return "Failed";
    default:
        return {};
    }
}
} // namespace
auto FormatLightingProbeState(LightingProbeState state, std::string_view activity) -> std::string {
    if (state.invalid != scene::ReflectionProbeInvalidReason::None) {
        switch (state.invalid) {
        case scene::ReflectionProbeInvalidReason::BoxSize:
            return "Box size must be positive";
        case scene::ReflectionProbeInvalidReason::CaptureOutside:
            return "Capture point outside box";
        default:
            return "Invalid value";
        }
    }
    std::string text;
    switch (state.validity) {
    case LightingProbeValidity::NotBaked:
        text = "Not baked";
        break;
    case LightingProbeValidity::OutOfDate:
        text = "Out of date";
        break;
    case LightingProbeValidity::Preview:
        text = "Preview";
        break;
    case LightingProbeValidity::NotSaved:
        text = "Not saved";
        break;
    case LightingProbeValidity::Baked:
        text = "Baked";
        break;
    }
    if (!activity.empty())
        text += " · " + std::string(activity);
    return text;
}

auto LightingBake::ProbeState(core::SceneEntityId id) const -> LightingProbeState {
    const auto invalid = impl_->status.invalidProbes.find(id);
    if (invalid != impl_->status.invalidProbes.end())
        return {.invalid = invalid->second};
    bool linked = false;
    if (impl_->observed) {
        const auto entity = impl_->observed->world->FindBySceneId(id);
        if (entity)
            if (const auto* probe =
                    impl_->observed->world->GetWorld().TryGetComponent<scene::ReflectionProbe>(
                        *entity))
                linked = !probe->reflection.IsNull();
    }
    const bool preview = impl_->current && impl_->current->probeIds.contains(id);
    if (preview && impl_->current->reflectionInputs == impl_->inputs.reflections &&
        impl_->status.preview == LightingPreviewValidity::Current) {
        if (!impl_->current->finalReflections)
            return {.validity = LightingProbeValidity::Preview};
        return {.validity = linked && impl_->publishedProbes.contains(id)
                                ? LightingProbeValidity::Baked
                                : LightingProbeValidity::NotSaved};
    }
    return {.validity = linked && impl_->completedReflections == impl_->inputs.reflections
                            ? LightingProbeValidity::Baked
                        : preview || linked ? LightingProbeValidity::OutOfDate
                                            : LightingProbeValidity::NotBaked};
}

auto LightingBake::ProbeText(core::SceneEntityId id) const -> std::string {
    return FormatLightingProbeState(ProbeState(id), ActivityText());
}

auto LightingBake::VolumeState(core::SceneEntityId id) const -> LightingVolumeState {
    const resource::IrradianceVolumeResourceDesc* data = nullptr;
    if (impl_->current)
        for (const auto& volume : impl_->current->irradiance)
            if (volume->description.volumeId == id)
                data = &volume->description;
    const bool preview = data != nullptr;
    bool linked = false;
    if (impl_->observed) {
        const auto entity = impl_->observed->world->FindBySceneId(id);
        const auto* volume =
            entity ? impl_->observed->world->GetWorld().TryGetComponent<scene::IrradianceVolume>(
                         *entity)
                   : nullptr;
        if (volume && !volume->irradiance.IsNull()) {
            auto loaded = scene_renderer::FindLoadedResourceRef(volume->irradiance, impl_->assets,
                                                                impl_->resources);
            if (loaded.IsOk()) {
                auto resource = impl_->resources.Get(loaded.Unwrap());
                if (resource.IsOk()) {
                    linked = true;
                    if (!data)
                        data = &resource.Unwrap().get().GetDesc();
                }
            }
        }
    }
    LightingVolumeState state;
    if (preview && (impl_->current->finalIrradiance
                        ? impl_->completedIrradiance == impl_->inputs.irradiance
                        : impl_->completedPreview && impl_->completedPreview->irradianceInputs ==
                                                         impl_->inputs.irradiance)) {
        state.validity = !impl_->current->finalIrradiance ? LightingProbeValidity::Preview
                         : linked && impl_->publishedVolumes.contains(id)
                             ? LightingProbeValidity::Baked
                             : LightingProbeValidity::NotSaved;
    } else {
        state.validity = linked && impl_->completedIrradiance == impl_->inputs.irradiance
                             ? LightingProbeValidity::Baked
                         : preview || linked ? LightingProbeValidity::OutOfDate
                                             : LightingProbeValidity::NotBaked;
    }
    if (data) {
        state.probeCount = static_cast<std::uint32_t>(data->grid.ProbeCount());
        for (std::uint32_t i = 0; i < state.probeCount; ++i) {
            std::uint16_t valid;
            std::memcpy(&valid, data->probeData.data() + data->grid.SkyIndex(i) * 8 + 6,
                        sizeof(valid));
            state.invalidProbes += math::HalfBitsToFloat(valid) == 0 ? 1U : 0U;
        }
    }
    if (impl_->status.stage != LightingBakeStage::Reflections ||
        (impl_->status.saving && impl_->bakeIrradiance) ||
        (impl_->status.phase == LightingBakePhase::Queued &&
         state.validity != LightingProbeValidity::Baked))
        state.activity = Activity(impl_->status);
    return state;
}

auto LightingBake::VolumeText(core::SceneEntityId id) const -> std::string {
    const auto state = VolumeState(id);
    return FormatLightingProbeState({state.validity}, state.activity);
}

auto LightingBake::ActivityText() const -> std::string {
    if (impl_->status.stage != LightingBakeStage::Reflections)
        return HasWork() && impl_->bakeReflections ? "Queued" : "";
    return Activity(impl_->status);
}
auto LightingBake::LightmapsNeedRebake() const noexcept -> bool {
    if (!impl_->observed || impl_->observed->documentGeneration() != impl_->observedGeneration)
        return false;
    const auto& world = *impl_->observed->world;
    const auto* mounted = world.GetLightmaps();
    return mounted ? mounted->inputRevision != impl_->inputs.lightmaps
                   : !world.GetBakedLightmapAssetId().IsNull();
}
auto LightingBake::StatusText() const -> std::string {
    if (impl_->upToDateFeedback)
        return "Up to date.";
    const auto phase = impl_->status.phase;
    const bool baking = phase == LightingBakePhase::Capturing ||
                        phase == LightingBakePhase::Filtering ||
                        phase == LightingBakePhase::Uploading;
    if (impl_->status.stage == LightingBakeStage::Lightmaps && impl_->lightmapPreparation)
        return "Preparing lightmaps\xE2\x80\xA6";
    if (impl_->pendingLightmapPublication || impl_->PublishingLightmap())
        return "Saving";
    if (baking) {
        if (impl_->status.stage == LightingBakeStage::Reflections && impl_->capture) {
            if (const auto shadow = impl_->capture->ShadowPreparation())
                return "Preparing reflection shadows " + FormatLightingCount(shadow->faces) + "/" +
                       FormatLightingCount(shadow->totalFaces);
        }
        const auto progress = FormatLightingCount(impl_->status.completedProbes) + "/" +
                              FormatLightingCount(impl_->status.totalProbes);
        if (impl_->status.stage == LightingBakeStage::Lightmaps && impl_->lightmapWork)
            return "Lightmaps " + std::to_string(impl_->lightmapWork->Progress().percent) + "%";
        if (impl_->status.stage != LightingBakeStage::Reflections) {
            if (impl_->status.stage == LightingBakeStage::IrradianceFinal)
                return "Irradiance " + progress;
            if (impl_->irradianceStep == Impl::IrradianceStep::SkyRelocation)
                return "Placing sky samples " + progress;
            if (impl_->irradianceStep == Impl::IrradianceStep::SkyCapture)
                return "Sky visibility " + progress;
            if (impl_->relocationIteration != 0)
                return "Placing probes " + progress;
            const std::string stage = impl_->status.stage == LightingBakeStage::IrradiancePreview
                                          ? "Irradiance preview"
                                          : "Irradiance";
            return stage + " · Bounce " + FormatLightingCount(impl_->status.round) + "/" +
                   FormatLightingCount(impl_->status.rounds) + " · " + progress;
        }
        if (impl_->status.totalProbes != 0)
            return "Reflections " + progress;
    }
    if (!impl_->observed)
        return {};
    using Validity = LightingProbeValidity;
    struct Layer {
        std::string_view name;
        Validity validity = Validity::Baked;
    };
    std::array layers{Layer{"GI"}, Layer{"Lightmaps"}, Layer{"Reflections"}};
    const auto add = [](Layer& layer, Validity state) {
        if (state == Validity::OutOfDate || layer.validity == Validity::OutOfDate)
            layer.validity = Validity::OutOfDate;
        else
            layer.validity = std::min(layer.validity, state);
    };
    const auto& scene = *impl_->observed->world;
    const auto& world = scene.GetWorld();
    world.ForEachEntityWith<const scene::IrradianceVolume>([&](auto entity, const auto&) {
        add(layers[0], VolumeState(*scene.GetSceneId(entity)).validity);
    });
    if (impl_->hasLightmapReceivers) {
        if (LightmapsNeedRebake())
            layers[1].validity = Validity::OutOfDate;
        else if (!scene.GetLightmaps())
            layers[1].validity = Validity::NotBaked;
    }
    world.ForEachEntityWith<const scene::ReflectionProbe>([&](auto entity, const auto&) {
        const auto state = ProbeState(*scene.GetSceneId(entity));
        if (state.invalid == scene::ReflectionProbeInvalidReason::None)
            add(layers[2], state.validity);
    });
    const auto describe = [&](Validity validity, std::string_view suffix) {
        std::string names;
        for (const auto& layer : layers) {
            if (layer.validity != validity)
                continue;
            if (!names.empty())
                names += ", ";
            names += layer.name;
        }
        if (!names.empty())
            names += suffix;
        return names;
    };
    if (auto stale = describe(Validity::OutOfDate, " out of date"); !stale.empty())
        return stale;
    std::string remaining;
    for (const auto& [validity, suffix] : {std::pair{Validity::NotBaked, " not baked"},
                                           {Validity::Preview, " preview"},
                                           {Validity::NotSaved, " not saved"}}) {
        auto text = describe(validity, suffix);
        if (text.empty())
            continue;
        if (!remaining.empty())
            remaining += " · ";
        remaining += text;
    }
    return remaining;
}

auto LightingBake::TakeFeedback() -> std::string {
    return std::exchange(impl_->feedback, {});
}

auto LightingBake::Status() const noexcept -> const LightingBakeStatus& {
    return impl_->status;
}
auto LightingBake::CompleteResources() const noexcept
    -> std::span<const resource::ReflectionProbeData> {
    if (!impl_->current || impl_->status.phase != LightingBakePhase::Complete ||
        impl_->status.preview != LightingPreviewValidity::Current)
        return {};
    return impl_->current->descriptions;
}
} // namespace duct::editor
