#include "editor_lighting_bake_internal.h"

#include "editor-app/app/product/editor_irradiance_bake_processor.h"
#include "editor-app/app/product/editor_lightmap_bake.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/math/packing.h"
#include "engine/core/profiler/profiler.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/timer.h"
#include "engine/rendering/render_runtime/lighting_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
#include "engine/rendering/render_runtime/reflection_cube_encoder.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "lightmap_bake_stream.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace duct::editor {

namespace {
std::atomic_uint64_t nextResourceScope{0};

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

void LightingBake::Impl::Queue(LightingBakeMode mode) noexcept {
    if (queuedMode || Active())
        return;
    queuedMode = mode;
    autoPreviewPending = false;
    failureReported = false;
    upToDateFeedback = false;
    status.phase = LightingBakePhase::Queued;
}

auto LightingBake::Impl::InFlight() const noexcept -> bool {
    return capture || irradianceWork || lightmapPreparation || lightmapWork ||
           pendingLightmapMount || rayBuildPending || (cancelled && rayBakeGpu) || uploading ||
           publication ||
           (reflectionWork &&
            (cancelled || !reflectionWork->captured || reflectionWork->exporting)) ||
           (encoder && !encoder->IsRetired());
}

auto LightingBake::Impl::Active() const noexcept -> bool {
    return InFlight() || publishProbes || lightmapInput || pendingLightmapPublication ||
           status.phase == LightingBakePhase::Capturing ||
           status.phase == LightingBakePhase::Filtering ||
           status.phase == LightingBakePhase::Uploading || status.saving;
}

LightingBake::Impl::LightmapPreparation::LightmapPreparation(RayBakeScene input)
    : source(std::move(input)) {}

auto LightingBake::Impl::LogTimingReports() -> Result<void> {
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
                          report.stage.c_str(), frames.count, seconds, frames.meanMs, frames.p99Ms,
                          frames.maxMs);
        } else {
            DUCT_LOG_INFO(log::Category{"LightingBake"},
                          "Bake timing: stage=%s seconds=%.6f frame_timing=unavailable",
                          report.stage.c_str(), seconds);
        }
    }
    // FileSink is buffered; a stage boundary must also become visible on disk immediately.
    return log::Flush();
}

auto LightingBake::Impl::TimingStage(std::string_view next) -> Result<void> {
    timing.Stage(next, platform::ReadMonotonicTimeNs());
    return LogTimingReports();
}

void LightingBake::Impl::BeginTiming() {
    timing.Begin(platform::ReadMonotonicTimeNs());
}

auto LightingBake::Impl::CompleteTiming() -> Result<void> {
    timing.Finish(platform::ReadMonotonicTimeNs());
    return LogTimingReports();
}

void LightingBake::Impl::Stop(LightingBakePhase phase) noexcept {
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
    if (irradianceWork)
        irradianceWork->Cancel();
    if (uploading)
        retired.push_back(std::move(uploading));
    if (lightmapPreparation)
        lightmapPreparation->cancelled.store(true, std::memory_order_relaxed);
    if (lightmapWork)
        lightmapWork->Cancel();
    if (provisionalLightmap && request && request->documentGeneration() == generation &&
        request->world->GetLightmaps() == provisionalLightmap->candidate) {
        // The previous set was already mounted and validated in this same World.
        const auto restored =
            request->world->SetLightmaps(std::move(provisionalLightmap->previous));
        DUCT_ASSERT(restored.IsOk(), "Previous lightmap mount became invalid");
    }
    provisionalLightmap.reset();
    pendingLightmapMount.reset();
    lightmapInput.reset();
    pendingLightmapPublication.reset();
    status.phase = phase;
    status.saving = false;
}

auto LightingBake::Impl::DiscardPreview() -> Result<void> {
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

auto LightingBake::Impl::ContinueAfterIrradiance() -> Result<void> {
    if (lightmapPreparation || lightmapInput || lightmapWork || pendingLightmapMount ||
        pendingLightmapPublication || PublishingLightmap()) {
        status.stage = LightingBakeStage::Lightmaps;
        return Result<void>::Ok();
    }
    DUCT_TRY(ReleaseLightmapWork());
    if (bakeReflections && frozen)
        return StartReflectionCapture();
    closeProcessorsRequested = true;
    frozen.reset();
    status.phase = LightingBakePhase::Complete;
    return Result<void>::Ok();
}

auto LightingBake::Impl::Start(LightingBakeRequest next) -> Result<void> {
    auto& world = next.world->GetWorld();
    const bool preview = next.mode == LightingBakeMode::Preview;
    const bool onlyLightmaps = next.mode == LightingBakeMode::LightmapsOnly;
    const bool onlyIrradiance = next.mode == LightingBakeMode::IrradianceOnly;
    const bool incremental = next.mode == LightingBakeMode::Bake;
    DUCT_TRY_ASSIGN(auto resolved, ReadInputs(next));
    std::vector<core::SceneEntityId> volumes;
    std::vector<core::SceneEntityId> probes;
    if (!onlyLightmaps) {
        world.ForEachEntityWith<const scene::IrradianceVolume>(
            [&](auto entity, const auto&) { volumes.push_back(*next.world->GetSceneId(entity)); });
        scene::ComputeWorldTransforms(world).OnUpdate();
        if (!onlyIrradiance)
            world.ForEachEntityWith<const scene::ReflectionProbe, const scene::LocalToWorld>(
                [&](auto entity, const auto& probe, const auto& transform) {
                    if (scene::ComputeReflectionProbeVolume(probe, transform).invalid ==
                        scene::ReflectionProbeInvalidReason::None)
                        probes.push_back(*next.world->GetSceneId(entity));
                });
    }

    const bool hasReceivers =
        !preview && !onlyIrradiance && HasStaticLightmapReceivers(*next.world);
    const auto* mounted = next.world->GetLightmaps();
    const bool lightmapsFresh =
        mounted && mounted->bakeSettings == next.world->GetLightmapBakeSettings() &&
        mounted->samplePairs ==
            LightmapFixedPairs(next.world->GetLightmapBakeSettings(), next.quality.lightmapPairs) &&
        !resolved.physical.reflectionLightmap.revision.empty();
    const bool needLightmaps = hasReceivers && (!incremental || !lightmapsFresh);

    std::vector<resource::IrradianceVolumeData> finalGi;
    bool finalGiFresh = volumes.empty();
    bool reflectionsFresh = probes.empty();
    if (incremental) {
        if (!volumes.empty() && completedIrradiance == resolved.physical.irradiance) {
            const auto complete = [&](const auto& data) {
                return std::ranges::all_of(volumes, [&](const auto id) {
                    return std::ranges::any_of(
                        data, [&](const auto& item) { return item->description.volumeId == id; });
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
                    const auto loaded =
                        scene_renderer::FindLoadedResourceRef(probe.reflection, assets, resources);
                    if (loaded.IsErr())
                        return false;
                    const auto resource = resources.Get(loaded.Unwrap());
                    return resource.IsOk() && resource.Unwrap().get().GetDesc().probeId == id;
                });
        }
    }
    const bool needIrradiance = !volumes.empty() && (!incremental || !finalGiFresh);
    const bool reusePreview =
        completedPreview && (incremental || preview) && needIrradiance &&
        completedPreview->irradianceInputs == resolved.physical.irradiance &&
        (!preview || !current || current->reflectionInputs != resolved.physical.reflections);
    // A reused Preview can supply reflection capture immediately. A Bake still needs final GI.
    const bool traceIrradiance = needIrradiance && !(preview && reusePreview);
    const bool needReflections =
        !probes.empty() && (!incremental || needIrradiance || needLightmaps || !reflectionsFresh);
    if (!needIrradiance && !needReflections && !needLightmaps) {
        upToDateFeedback = incremental && (hasReceivers || !volumes.empty() || !probes.empty());
        status.phase = LightingBakePhase::Idle;
        status.diagnostic.clear();
        return Result<void>::Ok();
    }

    if (needLightmaps || traceIrradiance) {
        const auto preference = next.rayBakeBackend.value_or(startupRayPreference);
        const auto& profile = gpu.GetDevice().GetFeatureProfile();
        if (preference == RayBakeBackendPreference::Hardware && !profile.supportsInlineRayQuery) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Force Hardware bake requires inline ray query support",
                                     ErrorSubsystem::Rendering);
        }
        lightmapBackend =
            preference != RayBakeBackendPreference::Software && profile.supportsInlineRayQuery
                ? RayBakeBackend::Hardware
                : RayBakeBackend::Software;
        if (needLightmaps && lightmapBackend == RayBakeBackend::Hardware &&
            !hardwareLightmapShader) {
            if (!shaderLibrary) {
                return Result<void>::Err(ErrorCode::NotInitialized,
                                         "Lightmap shader library not initialized",
                                         ErrorSubsystem::Rendering);
            }
            DUCT_TRY_ASSIGN(hardwareLightmapShader, shaderLibrary->FindVariantStage(
                                                        {.shader = {"render_runtime.lightmap_bake"},
                                                         .variant = "ray_query",
                                                         .entryPoint = {"main"}},
                                                        shader::Stage::Compute, profile.backend));
        }
    }

    DUCT_TRY(CloseProcessors());
    BeginTiming();
    status.worldClones = status.raySceneBuilds = status.maskAlphaUploads = 0;
    AdoptInputs(std::move(resolved));
    request = std::move(next);
    lightmapSettings = request->world->GetLightmapBakeSettings();
    lightmapFixedPairs = LightmapFixedPairs(lightmapSettings, request->quality.lightmapPairs);
    generation = request->documentGeneration();
    verifiedEditSequence = request->document->CommandStack().SourceEditSequence();
    sourceScene = request->document->Source().sourceAssetId.value_or(core::AssetId{});
    DUCT_TRY_ASSIGN(revision, request->document->SourceRevision());
    failureReported = false;
    serial = nextResourceScope.fetch_add(1, std::memory_order_relaxed) + 1;
    dependencies.clear();
    bakeIrradiance = traceIrradiance;
    bakeReflections = needReflections;
    cancelled = false;
    status.diagnostic.clear();
    requestInputs = inputs;
    if (needLightmaps)
        DUCT_TRY(TimingStage("Prepare lightmaps"));
    std::unique_ptr<FrozenLightingScene> clone;
    std::optional<RayBakeScene> rays;
    if (bakeIrradiance || bakeReflections) {
        DUCT_TRY_ASSIGN(clone, FrozenLightingScene::Freeze(
                                   *request->world, assets, resources, request->environmentFallback,
                                   requestInputs.lightmaps,
                                   needLightmaps || traceIrradiance ? &rays : nullptr,
                                   traceIrradiance ? render_runtime::kRayBakeProbe
                                                   : render_runtime::kRayBakeLightmap));
    }
    status.worldClones += clone ? 1u : 0u;
    frozen = std::move(clone);
    if (needLightmaps || traceIrradiance) {
        if (!rays) {
            DUCT_TRY_ASSIGN(
                rays, FreezeLightmapBakeScene(*request->world, assets, resources,
                                              request->environmentFallback
                                                  ? request->environmentFallback->environmentAssetId
                                                  : core::AssetId{}));
            ++status.worldClones;
        }
        auto preparation = std::make_unique<LightmapPreparation>(std::move(*rays));
        const auto& limits = gpu.GetDevice().GetFeatureProfile().limits;
        const LightmapAtlasLimits atlasLimits{limits.maxTexture2DDimension,
                                              limits.maxTexture2DArrayLayers};
        DUCT_TRY_ASSIGN(
            preparation->job,
            jobs.Submit({.body =
                             [work = preparation.get(), backend = lightmapBackend, needLightmaps,
                              atlasLimits,
                              shell = traceIrradiance ? frozen.get() : nullptr](jobs::JobContext&) {
                                 if (needLightmaps)
                                     work->result.emplace(PackLightmapBakeScene(
                                         work->source, work->cancelled, backend, atlasLimits));
                                 else
                                     work->rayResult.emplace(
                                         PackRayBakeScene(work->source, work->cancelled, backend));
                                 if (shell && !work->cancelled.load())
                                     shell->BuildProjectedQueries(work->cancelled);
                             },
                         .debugName = "Editor.PrepareLightmaps"}));
        lightmapPreparation = std::move(preparation);
    }
    if (!bakeIrradiance && !bakeReflections) {
        status.phase = LightingBakePhase::Capturing;
        return ContinueAfterIrradiance();
    }

    if (bakeIrradiance)
        DUCT_TRY(ValidateAtlases(*frozen));
    for (auto id : frozen->SourceAssets()) {
        DUCT_TRY_ASSIGN(auto path, assets.GetPath(id));
        dependencies.emplace_back(id, path);
    }
    if (!reusePreview && bakeIrradiance)
        completedPreview.reset();
    reflectionIrradiance.clear();
    if (reflectionInput)
        retired.push_back(std::move(reflectionInput));
    reflectionWork.reset();
    encoded.clear();
    stage = 0;
    status.published = false;
    status.phase = LightingBakePhase::Capturing;
    status.activeSamples = request->quality.sampleStages.front();
    status.targetSamples = request->quality.sampleStages.back();
    if (reusePreview) {
        reflectionInput = completedPreview->snapshot;
        AdoptIrradiance(completedPreview->snapshot->irradiance);
        SelectReflectionInputs(requestInputs.reflectionLightmap);
        if (!preview)
            return BeginFinal();
        reflectionIrradiance = completedPreview->snapshot->irradiance;
    } else if (!bakeIrradiance && !finalGi.empty()) {
        AdoptIrradiance(std::move(finalGi));
        reflectionIrradiance = adoptedIrradiance;
        DUCT_TRY_ASSIGN(reflectionInput, RegisterSnapshot({}, reflectionIrradiance, 0));
        reflectionInput->finalIrradiance = true;
    }
    SelectReflectionInputs(requestInputs.reflectionLightmap);
    if (bakeIrradiance && !reusePreview) {
        const bool progressive = preview || request->mode == LightingBakeMode::Bake;
        DUCT_TRY(TimingStage(progressive ? "Irradiance preview" : "Irradiance final"));
        status.stage =
            progressive ? LightingBakeStage::IrradiancePreview : LightingBakeStage::IrradianceFinal;
        status.completedProbes = status.totalProbes = 0;
        return Result<void>::Ok();
    }
    return ContinueAfterIrradiance();
}

auto LightingBake::Impl::Poll() -> Result<void> {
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
    DUCT_TRY(PollRayScene());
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
                                                 request->quality.sampleStages[stage]));
                uploading->finalIrradiance =
                    !(request->mode == LightingBakeMode::Preview) && !reflectionIrradiance.empty();
                uploading->finalReflections = !(request->mode == LightingBakeMode::Preview);
                uploading->reflectionInputs = requestInputs.reflections;
                status.phase = LightingBakePhase::Uploading;
                reflectionWork->exporting = false;
            }
        } else
            DUCT_TRY(StartFilter());
    }
    if (cancelled && !capture && !reflectionWork && !irradianceWork && !lightmapWork &&
        !lightmapPreparation && !pendingLightmapMount && !rayBuildPending && !rayBuildRecorded &&
        (!encoder || encoder->IsRetired())) {
        DUCT_TRY(ReleaseLightmapWork());
        lightmapInput.reset();
        closeProcessorsRequested = true;
        frozen.reset();

        if (reflectionInput)
            retired.push_back(std::move(reflectionInput));
        reflectionIrradiance.clear();
    }
    return Result<void>::Ok();
}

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

auto LightingBake::RecordFrameTiming(const std::optional<app::FrameTiming>& frame) -> Result<void> {
    impl_->timing.RecordFrame(frame);
    return impl_->LogTimingReports();
}

auto LightingBake::BakeStartedNs() const noexcept -> std::optional<std::uint64_t> {
    return impl_->timing.StartedNs();
}

void LightingBake::Bake() noexcept {
    impl_->Queue(LightingBakeMode::Bake);
}
void LightingBake::BakeIrradianceOnly() noexcept {
    impl_->Queue(LightingBakeMode::IrradianceOnly);
}

void LightingBake::BakeLightmapsOnly() noexcept {
    impl_->Queue(LightingBakeMode::LightmapsOnly);
}
void LightingBake::RebuildAll() noexcept {
    impl_->Queue(LightingBakeMode::RebuildAll);
}
void LightingBake::Preview() noexcept {
    impl_->Queue(LightingBakeMode::Preview);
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

} // namespace duct::editor
