#include "editor_lighting_bake_internal.h"

#include "editor-app/app/product/editor_irradiance_bake_processor.h"
#include "editor-app/app/product/editor_lightmap_bake.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/math/packing.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/timer.h"
#include "engine/rendering/render_runtime/lighting_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
#include "engine/rendering/render_runtime/reflection_cube_encoder.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/scene_world.h"
#include "lightmap_bake_stream.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <unordered_set>
#include <utility>
#include <variant>

namespace duct::editor {

LightingBake::Impl::Snapshot::Snapshot(resource::Registry& registry) : resources(registry) {}

auto LightingBake::Impl::Processing(std::uint32_t size, std::uint32_t capacity)
    -> Result<render_runtime::LightingBakeGpuProcessor*> {
    if (!processingShader)
        return Result<render_runtime::LightingBakeGpuProcessor*>::Err(
            ErrorCode::NotInitialized, "Lighting bake shaders are not initialized",
            ErrorSubsystem::Rendering);
    for (auto& entry : processors)
        if (entry.size == size && entry.capacity == capacity) {
            DUCT_TRY(entry.owner->Restart());
            return Result<render_runtime::LightingBakeGpuProcessor*>::Ok(entry.owner.get());
        }
    DUCT_TRY_ASSIGN(auto owner, render_runtime::LightingBakeGpuProcessor::Create(
                                    gpu, *processingShader, size, capacity,
                                    processors.empty() ? nullptr : processors.front().owner.get()));
    auto* result = owner.get();
    processors.push_back({size, capacity, std::move(owner)});
    return Result<render_runtime::LightingBakeGpuProcessor*>::Ok(result);
}

auto LightingBake::Impl::CloseProcessors() -> Result<void> {
    for (auto& entry : processors)
        DUCT_TRY(entry.owner->Shutdown(lastSubmitted));
    processors.clear();
    closeProcessorsRequested = false;
    return Result<void>::Ok();
}

auto LightingBake::Impl::ReleaseLightmapWork() -> Result<void> {
    if (lightmapWork) {
        DUCT_TRY(lightmapWork->Shutdown());
        lightmapWork.reset();
    }
    if (rayBakeGpu) {
        DUCT_TRY(rayBakeGpu->Shutdown());
        rayBakeGpu.reset();
        rayReady = rayBuildPending = rayBuildRecorded = false;
    }
    rayPreparationMeshes.Release();
    return Result<void>::Ok();
}

auto LightingBake::Impl::RegisterSnapshot(std::vector<resource::ReflectionProbeData> descriptions,
                                          std::vector<resource::IrradianceVolumeData> irradiance,
                                          std::uint32_t samples)
    -> Result<std::shared_ptr<Snapshot>> {
    auto snapshot = std::make_shared<Snapshot>(resources);
    snapshot->samples = samples;
    snapshot->descriptions = std::move(descriptions);
    snapshot->irradiance = std::move(irradiance);
    const auto path =
        "/lighting_preview/" + std::to_string(serial) + "/" + std::to_string(++snapshotSequence);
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
        DUCT_TRY_ASSIGN(auto handle, resources.RegisterLoaded<resource::ReflectionProbeResource>(
                                         path + "/" + std::to_string(i),
                                         resource::ReflectionProbeResource{data}));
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

auto LightingBake::Impl::StartReflectionCapture() -> Result<void> {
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
    DUCT_TRY_ASSIGN(work->processor, Processing(request->quality.cubeSize, 1));
    render_runtime::CubeCaptureSchedule schedule;
    schedule.frozenMaterialTextures = true;
    if (reflectionInput)
        schedule.irradianceVolume = IrradiancePreview{reflectionInput, &*reflectionInput->volume};
    schedule.gpuFace = [work, samples = request->quality.sampleStages](
                           frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                           rhi::GpuRetirementToken rollback, std::size_t cube, std::uint32_t face,
                           frame_graph::ResourceHandle source) -> Result<void> {
        DUCT_TRY(work->processor->AppendFace(graph, frame, cube, face, source));
        if (face == 5)
            for (std::uint32_t tier = 0; tier < samples.size(); ++tier) {
                DUCT_TRY(work->processor->AppendProcess(
                    graph, frame, rollback,
                    {.cube = cube,
                     .probe = static_cast<std::uint32_t>(cube),
                     .samples = samples[tier],
                     .reflection = work->images->Targets(tier, cube)}));
            }
        return Result<void>::Ok();
    };
    schedule.readyForBatch = [work] { return work->processor->ReadyForBatch(); };
    schedule.strictLocalShadowBudget = request->mode != LightingBakeMode::Preview;
    schedule.inputRevision = requestInputs.reflections;
    DUCT_TRY_ASSIGN(capture,
                    render_runtime::HdrCubeCapture::Create(
                        gpu, renderer, frozen->RenderWorld(), positions, request->quality.cubeSize,
                        render::OutputId{"reflection_capture." + std::to_string(serial)}, .05F,
                        1000, std::move(schedule)));
    reflectionWork = std::move(work);
    status.phase = LightingBakePhase::Capturing;
    return Result<void>::Ok();
}

auto LightingBake::Impl::IrradianceMetadata() const
    -> std::vector<resource::IrradianceVolumeResourceDesc> {
    std::vector<resource::IrradianceVolumeResourceDesc> result;
    for (const auto& volume : frozen->IrradianceVolumes()) {
        resource::IrradianceVolumeResourceDesc data;
        data.volumeId = volume.entity;
        data.grid = volume.grid;
        data.maxDistance = data.grid.MaxDistance();
        data.sourceScene = sourceScene;
        data.sourceSceneRevision = revision;
        data.sourceAssets.assign(frozen->SourceAssets().begin(), frozen->SourceAssets().end());
        const auto layout =
            resource::MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(data.grid.ProbeCount()));
        data.irradiance.resize(layout.SlotCount() * 8 * 8 * 8);
        const auto geometry = resource::MakeIrradianceGeometryLayout(data.grid);
        data.geometry.resize(geometry.SlotCount() * resource::kIrradianceGeometryTileWidth *
                             resource::kIrradianceGeometryTileHeight * 4);
        data.probeData.resize(geometry.SlotCount() * 8);
        for (std::size_t i = 7; i < data.irradiance.size(); i += 8)
            data.irradiance[i] = std::byte{0x3c};
        result.push_back(std::move(data));
    }
    return result;
}

auto LightingBake::Impl::StartIrradianceTier() -> Result<void> {
    if (!rayReady)
        return Result<void>::Ok();
    const bool preview = status.stage == LightingBakeStage::IrradiancePreview;
    DUCT_ASSERT(shaderLibrary, "Lighting shaders are initialized before bake");
    DUCT_TRY_ASSIGN(
        const auto package,
        shaderLibrary->FindVariantStage(
            {.shader = {"render_runtime.irradiance_bake"},
             .variant = lightmapBackend == RayBakeBackend::Hardware ? "ray_query" : "default",
             .entryPoint = {"main"}},
            shader::Stage::Compute, gpu.GetDevice().GetBackend()));
    DUCT_TRY_ASSIGN(irradianceWork,
                    IrradianceBakeProcessor::Create(
                        *rayBakeGpu, package, rayOrigin, IrradianceMetadata(),
                        [scene = frozen.get()](math::float3 p) { return scene->IsInsideSolid(p); },
                        preview));
    status.completedProbes = 0;
    status.totalProbes = irradianceWork->Total();
    status.activeSamples = preview ? 128 : 1024;
    status.targetSamples = preview ? 512 : 2048;
    return Result<void>::Ok();
}

auto LightingBake::Impl::BeginFinal() -> Result<void> {
    DUCT_TRY(TimingStage("Irradiance final"));
    status.stage = LightingBakeStage::IrradianceFinal;
    status.completedProbes = status.totalProbes = 0;
    status.phase = LightingBakePhase::Capturing;
    return Result<void>::Ok();
}

auto LightingBake::Impl::PollIrradiance() -> Result<void> {
    if (!irradianceWork)
        return Result<void>::Ok();
    DUCT_TRY(irradianceWork->Poll());
    status.completedProbes = irradianceWork->Completed();
    if (!irradianceWork->IsComplete())
        return Result<void>::Ok();
    if (!cancelled) {
        DUCT_TRY_ASSIGN(auto data, irradianceWork->TakeData());
        DUCT_TRY_ASSIGN(uploading,
                        RegisterSnapshot(current ? current->descriptions
                                                 : std::vector<resource::ReflectionProbeData>{},
                                         std::move(data), current ? current->samples : 0));
        uploading->finalIrradiance = status.stage == LightingBakeStage::IrradianceFinal;
        if (current) {
            uploading->finalReflections = current->finalReflections;
            uploading->reflectionInputs = current->reflectionInputs;
        }
        status.phase = LightingBakePhase::Uploading;
    }
    DUCT_TRY(irradianceWork->Shutdown());
    irradianceWork.reset();
    return Result<void>::Ok();
}

auto LightingBake::Impl::ValidateAtlases(const FrozenLightingScene& scene) const -> Result<void> {
    std::vector<resource::IrradianceVolumeResourceDesc> members;
    for (const auto& volume : scene.IrradianceVolumes())
        members.push_back({.volumeId = volume.entity, .grid = volume.grid});
    return render_assets::ValidateIrradianceSetLayout(
        render_assets::MakeIrradianceSetLayout(members),
        std::min(gpu.GetDevice().GetFeatureProfile().limits.maxTexture2DDimension, 16384U));
}

auto LightingBake::Impl::StartFilter() -> Result<void> {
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

auto LightingBake::Impl::PollRayScene() -> Result<void> {
    if (!cancelled && rayBakeGpu && !rayBakeGpu->IsHardwarePrepared()) {
        DUCT_TRY_ASSIGN(const bool prepared, rayBakeGpu->PrepareHardwareStep());
        if (prepared)
            rayPreparationMeshes.Release();
    }
    if (rayBuildPending) {
        DUCT_TRY_ASSIGN(const bool complete, rayBakeGpu->PollHardwareBuild());
        rayBuildPending = !complete;
    }
    if (!lightmapPreparation || !jobs.IsComplete(lightmapPreparation->job))
        return Result<void>::Ok();
    auto preparation = std::move(lightmapPreparation);
    DUCT_TRY(jobs.Wait(preparation->job));
    if (cancelled)
        return Result<void>::Ok();
    std::optional<PackedRayBakeScene> probes;
    if (preparation->result) {
        DUCT_TRY_ASSIGN(lightmapInput, std::move(*preparation->result));
        lightmapInput->receiverMeshes = std::move(preparation->source.meshes);
    } else {
        DUCT_TRY_ASSIGN(probes, std::move(*preparation->rayResult));
    }
    const auto& input = probes ? *probes : lightmapInput->ray;
    std::uint64_t bytes = bakeIrradiance ? IrradianceBakeProcessor::WorkBytes() : 0;
    if (lightmapInput) {
        DUCT_TRY_ASSIGN(const auto core,
                        LightmapBakeStream::ChooseCore(gpu.GetDevice(), *lightmapInput));
        DUCT_TRY_ASSIGN(const auto lightmapBytes,
                        render_runtime::LightmapBakeGpuProcessor::RequiredWorkspace(
                            gpu.GetDevice(), core + 2 * kLightmapWorkHalo, core));
        bytes = std::max(bytes, lightmapBytes.deviceLocal);
    }
    rayOrigin = input.worldOrigin;
    if (lightmapBackend == RayBakeBackend::Software) {
        DUCT_TRY_ASSIGN(rayBakeGpu,
                        render_runtime::RayBakeGpuScene::Create(gpu, input.scene, input.maskAlpha));
        rayReady = true;
    } else {
        DUCT_TRY_ASSIGN(rayBakeGpu,
                        render_runtime::RayBakeGpuScene::CreateHardware(
                            gpu, renderer, input.scene, input.hardware, bytes, input.maskAlpha));
        if (probes)
            rayPreparationMeshes = std::move(preparation->source.meshes);
        rayReady = false;
    }
    ++status.raySceneBuilds;
    status.maskAlphaUploads += rayBakeGpu->MaskAlphaUploads();
    DUCT_LOG_INFO(log::Category{"LightingBake"},
                  "Bake ray scene: clones=%u builds=%u alpha_uploads=%u", status.worldClones,
                  status.raySceneBuilds, status.maskAlphaUploads);
    if (lightmapInput)
        lightmapInput->ray = {};
    return Result<void>::Ok();
}

auto LightingBake::Impl::AppendRayBuild(frame_graph::Graph& graph) -> Result<void> {
    if (!rayBakeGpu || !rayBakeGpu->IsHardwarePrepared() || rayReady || cancelled ||
        rayBuildRecorded || rayBuildPending)
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(rayBuildRecorded, rayBakeGpu->AppendHardwareBuild(graph.GetBuilder()));
    rayReady = !rayBuildRecorded;
    return Result<void>::Ok();
}

auto LightingBake::Impl::PollLightmaps() -> Result<void> {
    if (pendingLightmapMount && !cancelled) {
        const auto& pending = *pendingLightmapMount;
        const auto& mounted = pending.set;
        DUCT_TRY_ASSIGN(const bool ready, renderer.PrepareLightmap(mounted->atlas));
        if (!ready)
            return Result<void>::Ok();
        if (publishLightmaps) {
            DUCT_TRY_ASSIGN(const auto resource, resources.Get(mounted->atlas));
            pendingLightmapPublication = resource.get().GetDesc();
            provisionalLightmap =
                ProvisionalLightmapMount{request->world->ShareLightmaps(), mounted.get()};
        }
        DUCT_TRY(request->world->SetLightmaps(mounted));
        DUCT_TRY(AdoptMountedLightmap());
        if (observed)
            feedback = "Lightmap atlas ready";
        DUCT_LOG_INFO(
            log::Category{"LightingBake"}, "Lightmap atlas ready: %zu receivers, mount_ms=%.3f",
            mounted->surfaces.size(), (platform::ReadMonotonicTimeNs() - pending.startedNs) / 1e6);
        pendingLightmapMount.reset();
        status.phase = LightingBakePhase::Capturing;
        return Result<void>::Ok();
    }

    if (!lightmapWork && lightmapInput && rayReady &&
        status.stage == LightingBakeStage::Lightmaps &&
        status.phase == LightingBakePhase::Capturing) {
        if (!lightmapShader)
            return Result<void>::Err(ErrorCode::NotInitialized,
                                     "Lightmap bake shader is not initialized",
                                     ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(const auto core,
                        LightmapBakeStream::ChooseCore(gpu.GetDevice(), *lightmapInput));
        const auto& package =
            lightmapBackend == RayBakeBackend::Hardware ? *hardwareLightmapShader : *lightmapShader;
        DUCT_TRY_ASSIGN(lightmapWork,
                        LightmapBakeStream::Create(std::move(*lightmapInput), jobs, *rayBakeGpu,
                                                   package, lightmapFixedPairs, core, sourceScene,
                                                   requestInputs.lightmaps));
        lightmapInput.reset();
        DUCT_TRY(TimingStage("Surface lightmaps"));
        status.stage = LightingBakeStage::Lightmaps;
        status.phase = LightingBakePhase::Filtering;
        status.completedProbes = 0;
        status.totalProbes = lightmapWork->TotalTiles();
        status.targetSamples = status.activeSamples =
            2 * LightmapTracePairLimit(lightmapFixedPairs);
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
                    "Lightmap GPU: work_valid=%llu trace_dispatches=%u submitted_frames=%u "
                    "blas=%zu blas_ms=%.3f tlas_ms=%.3f trace_ms=%.3f denoise_export_ms=%.3f "
                    "filter_gpu_ms=%.3f readback_ms=%.3f",
                    static_cast<unsigned long long>(progress.traceTexels), progress.traceDispatches,
                    progress.submittedFrames, hardware.uniqueBlas, hardware.blasNs / 1e6,
                    hardware.tlasNs / 1e6, progress.traceNs / 1e6, progress.denoiseExportNs / 1e6,
                    progress.filterGpuNs / 1e6, progress.readbackNs / 1e6);
                const auto publishStarted = platform::ReadMonotonicTimeNs();
                DUCT_TRY_ASSIGN(auto mounted,
                                RegisterLightmapAtlas(resources, serial, lightmapWork->TakeResult(),
                                                      lightmapWork->TakeReceiverMeshes(),
                                                      lightmapSettings, lightmapFixedPairs));
                pendingLightmapMount = PendingLightmapMount{std::move(mounted), publishStarted};
                status.phase = LightingBakePhase::Uploading;
            }
            DUCT_TRY(ReleaseLightmapWork());
            lightmapInput.reset();
        }
    }
    return Result<void>::Ok();
}

auto LightingBake::AppendEncoding(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                  rhi::GpuRetirementToken rollback) -> Result<void> {
    DUCT_TRY(impl_->AppendRayBuild(graph));
    if (impl_->lightmapWork)
        DUCT_TRY(impl_->lightmapWork->Append(graph, frame));
    if (impl_->irradianceWork)
        DUCT_TRY(impl_->irradianceWork->Append(graph, frame));
    if (impl_->reflectionWork && impl_->reflectionWork->processor)
        DUCT_TRY(impl_->reflectionWork->processor->AppendReadback(graph));
    if (impl_->reflectionWork)
        DUCT_TRY(impl_->reflectionWork->images->AppendExport(graph, frame, rollback));
    return impl_->encoder ? impl_->encoder->AppendCommands(graph, frame, rollback)
                          : Result<void>::Ok();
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
    if (!snapshot || (snapshot->irradiance.empty()))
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
    if (std::exchange(impl_->rayBuildRecorded, false) && submitted) {
        impl_->rayBakeGpu->RecordBuildSubmission(*submitted);
        impl_->rayBuildPending = true;
    }
    if (impl_->irradianceWork)
        finish(impl_->irradianceWork->FinishFrame(submitted));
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
    if (impl_->reflectionInput) {
        impl_->reflectionInput->lastUse = submitted;
        impl_->reflectionInput->lastFrame = frame;
    }
    for (auto& snapshot : impl_->retired)
        if (offered.get() == &snapshot->probes) {
            snapshot->lastUse = submitted;
            snapshot->lastFrame = frame;
        }
    if (impl_->current && offered.get() == &impl_->current->probes) {
        impl_->current->lastUse = submitted;
        impl_->current->lastFrame = frame;
    }
    if (failure) {
        if (impl_->uploading && offered.get() == &impl_->uploading->probes) {
            impl_->uploading->lastUse = submitted;
            impl_->uploading->lastFrame = frame;
        }
        return Result<void>::Err(std::move(*failure));
    }
    if (impl_->uploading && offered.get() == &impl_->uploading->probes) {
        // Native submission proves the whole Forward residency transaction succeeded.
        impl_->uploading->lastUse = submitted;
        impl_->uploading->lastFrame = frame;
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
                    Impl::CompletedPreview{impl_->current, impl_->requestInputs.irradiance});
                if (!(impl_->request->mode == LightingBakeMode::Preview))
                    return impl_->BeginFinal();
            } else {
                impl_->completedIrradiance = impl_->requestInputs.irradiance;
            }
            impl_->reflectionInput = impl_->current;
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
        impl_->reflectionInput.reset();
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
    if (impl_->rayBakeGpu)
        impl_->rayBakeGpu->NotifyUntrackableSubmission();
    if (impl_->irradianceWork)
        impl_->irradianceWork->NotifyUntrackableSubmission();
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
    if (impl_->irradianceWork) {
        DUCT_TRY(impl_->irradianceWork->Shutdown());
        impl_->irradianceWork.reset();
    }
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
    if (impl_->reflectionWork) {
        DUCT_TRY(impl_->reflectionWork->images->Shutdown());
        impl_->reflectionWork.reset();
    }
    if (impl_->untrackable && !impl_->gpu.GetDevice().IsDeviceLost())
        impl_->gpu.GetDevice().WaitIdle();
    if (!impl_->gpu.GetDevice().IsDeviceLost()) {
        if (impl_->reflectionInput && impl_->reflectionInput->lastUse)
            DUCT_TRY(
                impl_->gpu.GetDevice().WaitForFrameCompletion(impl_->reflectionInput->lastFrame));
        for (const auto& snapshot : impl_->retired)
            if (snapshot->lastUse)
                DUCT_TRY(impl_->gpu.GetDevice().WaitForFrameCompletion(snapshot->lastFrame));
        if (impl_->current && impl_->current->lastUse)
            DUCT_TRY(impl_->gpu.GetDevice().WaitForFrameCompletion(impl_->current->lastFrame));
    }
    impl_->retired.clear();
    impl_->reflectionInput.reset();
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

} // namespace duct::editor
