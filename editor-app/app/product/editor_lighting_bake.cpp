#include "editor_lighting_bake.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/log.h"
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
#include "engine/ecs/world.h"
#include "engine/rendering/render_assets/environment/cube_prefilter.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_convolution.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>

namespace duct::editor {
namespace {
std::atomic_uint64_t nextResourceScope{0};
}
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
        resource::IrradianceVolumeData irradiance;
        scene_renderer::RenderIrradianceVolume volume;
        bool finalIrradiance = false;
    };
    struct Filter {
        std::atomic_bool cancelled = false;
        std::vector<resource::ReflectionProbeResourceDesc> descriptions;
        std::vector<Result<void>> results;
        jobs::JobCounter counter;
    };
    using IrradianceOutput = std::variant<render_assets::IrradianceProbeTile, math::float3>;
    struct IrradianceTask {
        std::uint32_t index = 0;
        std::optional<Result<IrradianceOutput>> result;
        jobs::JobCounter counter;
    };
    struct IrradianceWork {
        std::atomic_bool cancelled{false};
        resource::IrradianceVolumeResourceDesc next;
        std::vector<std::shared_ptr<IrradianceTask>> tasks;
    };

    resource::Registry& resources;
    const resource::AssetRegistry& assets;
    jobs::JobSystem& jobs;
    gpu_runtime::Runtime& gpu;
    render_runtime::Instance& renderer;
    DocumentController* documentResources = nullptr;
    std::shared_ptr<IrradianceWork> irradianceWork;
    std::vector<math::float3> probeOffsets;
    enum class IrradianceStep { ProbeRelocation, SkyRelocation, SkyCapture, Transport };
    IrradianceStep irradianceStep = IrradianceStep::ProbeRelocation;
    std::uint32_t relocationIteration = 0;
    std::shared_ptr<Snapshot> previousRound;
    resource::IrradianceVolumeData finalIrradiance;
    std::size_t snapshotSequence = 0;
    LightingBakeStatus status;
    struct Pending {
        LightingBakeRequest request;
        std::uint64_t documentGeneration = 0;
    };
    std::optional<LightingBakeRequest> request;
    std::optional<Pending> pending;
    std::uint64_t generation = 0, sequence = 0, serial = 0;
    std::string revision;
    core::AssetId sourceScene{};
    std::vector<std::pair<core::AssetId, std::string>> dependencies;
    std::unique_ptr<FrozenLightingScene> frozen;
    std::unique_ptr<render_runtime::HdrCubeCapture> capture;
    std::optional<shader::Package> encoderShader;
    std::unique_ptr<render_runtime::ReflectionCubeEncoder> encoder;
    std::vector<resource::ReflectionProbeData> encoded;
    bool encodingStarted = false;
    std::shared_ptr<const std::vector<render_assets::CubeRadiance>> cubes;
    std::shared_ptr<Filter> filter;
    std::shared_ptr<Snapshot> current, uploading;
    std::vector<std::shared_ptr<Snapshot>> retired;
    std::size_t stage = 0;
    bool cancelled = false;
    bool untrackable = false;
    bool autoBake = false, saveIntent = false, needsRequest = false;
    bool publishedAssociated = false;
    LightingBakeInputs inputs, requestInputs;
    std::string completedIrradiance, completedReflections, irradianceIdentity;
    resource::IrradianceVolumeData adoptedIrradiance;
    resource::Handle<resource::IrradianceVolumeResource> authoredIrradiance;
    bool bakeIrradiance = false, bakeReflections = false;
    bool hadLinkedReflections = false;
    std::shared_ptr<const AssetOperationReceipt> publication;
    ProjectAssets* publicationOwner = nullptr;
    bool associatePublication = false;
    bool failureReported = false, assetInputsChanged = false;
    std::optional<LightingBakeRequest> observed;
    std::uint64_t observedGeneration = 0;
    core::AssetId observedSourceScene{};
    std::vector<asset_database::LightingBakeTarget> targets;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> publishedProbes;
    std::optional<core::SceneEntityId> publishedVolume;
    std::string feedback;
    std::chrono::steady_clock::time_point startedAt{}, capturedAt{}, encodingAt{}, commitAt{};

    auto AdoptIrradiance(resource::IrradianceVolumeData data) -> Result<void> {
        if (adoptedIrradiance == data)
            return Result<void>::Ok();
        irradianceIdentity.clear();
        if (data) {
            DUCT_TRY_ASSIGN(auto bytes, resource::WriteIrradianceVolumeToBytes(
                                            resource::IrradianceVolumeResource{data}));
            irradianceIdentity = core::FormatSha256Hex(core::Sha256(bytes));
        }
        adoptedIrradiance = std::move(data);
        return Result<void>::Ok();
    }
    auto ReadInputs(const LightingBakeRequest& next) -> Result<LightingBakeInputs> {
        auto result = Result<void>::Ok();
        next.world->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
            [&](auto, const auto& volume) {
                if (volume.irradiance.IsNull())
                    return;
                auto loaded =
                    scene_renderer::FindLoadedResourceRef(volume.irradiance, assets, resources);
                if (loaded.IsErr() || loaded.Unwrap() == authoredIrradiance)
                    return;
                authoredIrradiance = loaded.Unwrap();
                const auto resource = resources.Get(authoredIrradiance);
                if (resource.IsOk())
                    result = AdoptIrradiance(
                        std::make_shared<const resource::IrradianceVolumeResourceDesc>(
                            resource.Unwrap().get().GetDesc()));
            });
        DUCT_TRY(std::move(result));
        return Result<LightingBakeInputs>::Ok(CaptureLightingBakeInputs(
            *next.world, assets, resources, irradianceIdentity, next.environmentFallback));
    }
    auto Current() const -> bool {
        if (!request || request->documentGeneration() != generation)
            return false;
        if (request->document->Source().sourceAssetId.value_or(core::AssetId{}) != sourceScene)
            return false;
        if (request->document->CommandStack().SourceEditSequence() != sequence)
            return false;
        for (const auto& [id, path] : dependencies) {
            auto now = assets.GetPath(id);
            if (now.IsErr() || now.Unwrap() != path)
                return false;
        }
        return true;
    }
    auto CheckPublication() const -> Result<bool> {
        if (!publication || !publication->terminal)
            return Result<bool>::Ok(false);
        const auto& receipt = *publication;
        const auto snapshot = publicationOwner->Snapshot();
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
        status.timing.commitSeconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - commitAt).count();
        for (const auto& target : targets) {
            if (target.kind == resource::asset_kind_ids::kIrradianceVolume)
                publishedVolume = target.entity;
            else
                publishedProbes.insert(target.entity);
        }
        status.published =
            current &&
            std::ranges::all_of(
                current->probes,
                [&](const auto& probe) { return publishedProbes.contains(probe.sceneEntity); }) &&
            (!current->irradiance || publishedVolume == current->irradiance->volumeId);
        status.saving = false;
        publication.reset();
        publicationOwner = nullptr;
    }
    void Stop(LightingBakePhase phase) noexcept {
        if (publication && publicationOwner)
            publicationOwner->CancelOperation(publication->operationId);
        publication.reset();
        publicationOwner = nullptr;
        cancelled = true;
        encoded.clear();
        encodingStarted = false;
        if (encoder)
            encoder->Cancel();
        if (capture)
            capture->Cancel();
        if (filter)
            filter->cancelled.store(true);
        if (irradianceWork)
            irradianceWork->cancelled.store(true);
        if (uploading)
            retired.push_back(std::move(uploading));
        status.phase = phase;
        status.saving = false;
    }
    void DiscardPreview() noexcept {
        pending.reset();
        Stop(LightingBakePhase::Idle);
        if (current)
            retired.push_back(std::move(current));
        request.reset();
        adoptedIrradiance.reset();
        irradianceIdentity.clear();
        authoredIrradiance = {};
        saveIntent = false;
        needsRequest = false;
        publication.reset();
        publicationOwner = nullptr;
        targets.clear();
        status.preview = LightingPreviewValidity::NotBaked;
        status.samples = 0;
        status.published = false;
        status.diagnostic.clear();
    }
    auto RegisterSnapshot(std::vector<resource::ReflectionProbeData> descriptions,
                          resource::IrradianceVolumeData irradiance, std::uint32_t samples)
        -> Result<std::shared_ptr<Snapshot>> {
        auto snapshot = std::make_shared<Snapshot>(resources);
        snapshot->samples = samples;
        snapshot->descriptions = std::move(descriptions);
        snapshot->irradiance = std::move(irradiance);
        const auto path = "/lighting_preview/" + std::to_string(serial) + "/" +
                          std::to_string(++snapshotSequence);
        if (snapshot->irradiance) {
            DUCT_TRY_ASSIGN(snapshot->volume.resource,
                            resources.RegisterLoaded<resource::IrradianceVolumeResource>(
                                path + "/irradiance",
                                resource::IrradianceVolumeResource{snapshot->irradiance}));
            snapshot->resources.Hold({}, snapshot->volume.resource);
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
        status.stage = LightingBakeStage::Reflections;
        status.completedProbes = 0;
        status.totalProbes = static_cast<std::uint32_t>(frozen->Probes().size());
        if (!bakeReflections || frozen->Probes().empty()) {
            frozen.reset();
            status.phase = LightingBakePhase::Complete;
            return Result<void>::Ok();
        }
        std::vector<math::float3> positions;
        for (const auto& probe : frozen->Probes())
            positions.push_back(probe.capturePosition);
        render_runtime::CubeCaptureSchedule schedule;
        if (previousRound)
            schedule.irradianceVolume = IrradiancePreview{previousRound, &previousRound->volume};
        DUCT_TRY_ASSIGN(
            capture, render_runtime::HdrCubeCapture::Create(
                         gpu, renderer, frozen->RenderWorld(), positions, request->quality.cubeSize,
                         render::OutputId{"reflection_capture." + std::to_string(serial)}, .05F,
                         1000, std::move(schedule)));
        status.phase = LightingBakePhase::Capturing;
        return Result<void>::Ok();
    }
    auto IrradianceMetadata() const -> resource::IrradianceVolumeResourceDesc {
        const auto& volume = *frozen->Irradiance();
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
        for (std::uint32_t i = 0; i < data.grid.SkyProbeCount(); ++i)
            WriteProbeData(data, i, true);
        return data;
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
                        bool valid) const {
        const auto offset = probeOffsets[index];
        const auto geometry = resource::MakeIrradianceGeometryLayout(data.grid);
        const std::array pixel{math::FloatToHalfBits(offset.x), math::FloatToHalfBits(offset.y),
                               math::FloatToHalfBits(offset.z),
                               math::FloatToHalfBits(valid ? 1.0F : 0.0F)};
        WriteTile(data.probeData, pixel, 1, 1, 4, index, geometry.columns);
    }
    auto StartIrradianceCapture() -> Result<void> {
        const auto& grid = frozen->Irradiance()->grid;
        const auto step = irradianceStep;
        const bool relocating =
            step == IrradianceStep::ProbeRelocation || step == IrradianceStep::SkyRelocation;
        const bool boundary =
            step == IrradianceStep::SkyRelocation || step == IrradianceStep::SkyCapture;
        const bool preview = status.stage == LightingBakeStage::IrradiancePreview;
        const bool previewCapture = preview && step != IrradianceStep::SkyCapture;
        const bool geometry = status.round == 1;
        const auto spacing = grid.Spacing();
        const auto maxDistance = grid.MaxDistance();
        auto work = std::make_shared<IrradianceWork>();
        if (step == IrradianceStep::SkyCapture)
            work->next = IrradianceMetadata();
        else if (step == IrradianceStep::Transport)
            work->next = *previousRound->irradiance;
        std::vector<math::float3> positions;
        std::vector<std::uint32_t> indices;
        for (std::uint32_t i = 0; i < grid.SkyProbeCount(); ++i) {
            if (grid.IrradianceIndex(i).has_value() == boundary)
                continue;
            indices.push_back(i);
            positions.push_back(grid.SkyPosition(i) + probeOffsets[i]);
        }
        render_runtime::CubeCaptureSchedule schedule{
            .viewsPerFrame = relocating ? 72U : (previewCapture ? 36U : 12U),
            .captureIrradiance = true,
            .completedCube = [this, work, indices = std::move(indices), step, relocating, boundary,
                              geometry, spacing,
                              maxDistance](std::size_t index,
                                           render_assets::CubeRadiance cube) -> Result<void> {
                auto task = std::make_shared<IrradianceTask>();
                task->index = indices[index];
                const auto offset = probeOffsets[task->index];
                DUCT_TRY_ASSIGN(
                    task->counter,
                    jobs.Submit(
                        {.body =
                             [task, work, cube = std::move(cube), step, relocating, geometry,
                              spacing, maxDistance, offset](jobs::JobContext&) mutable {
                                 if (relocating)
                                     task->result = render_assets::RelocateIrradianceProbe(
                                                        cube, spacing, offset, work->cancelled)
                                                        .Map([](auto moved) {
                                                            return IrradianceOutput{moved};
                                                        });
                                 else {
                                     auto tile =
                                         step == IrradianceStep::SkyCapture
                                             ? render_assets::ConvolveSkyVisibility(
                                                   cube, maxDistance, work->cancelled)
                                             : render_assets::ConvolveIrradianceProbe(
                                                   cube, maxDistance, geometry, work->cancelled);
                                     task->result = std::move(tile).Map([](auto value) {
                                         return IrradianceOutput{std::move(value)};
                                     });
                                 }
                                 cube = {};
                             },
                         .debugName = relocating ? "irradiance_probe_relocation"
                                      : boundary ? "sky_visibility_convolution"
                                                 : "irradiance_probe_convolution"}));
                work->tasks.push_back(std::move(task));
                return Result<void>::Ok();
            },
            .readyForBatch = [work] { return work->tasks.empty(); }};
        if (step == IrradianceStep::Transport)
            schedule.irradianceVolume = IrradiancePreview{previousRound, &previousRound->volume};
        DUCT_TRY_ASSIGN(capture,
                        render_runtime::HdrCubeCapture::Create(
                            gpu, renderer, frozen->RenderWorld(), positions,
                            relocating ? 16U : (previewCapture ? 32U : 64U),
                            render::OutputId{"irradiance_capture." + std::to_string(serial) + "." +
                                             std::to_string(static_cast<unsigned>(status.stage)) +
                                             "." + std::to_string(static_cast<unsigned>(step)) +
                                             "." + std::to_string(status.round) + "." +
                                             std::to_string(relocationIteration)},
                            .05F, 1000, std::move(schedule)));
        irradianceWork = std::move(work);
        status.completedProbes = 0;
        status.totalProbes = static_cast<std::uint32_t>(positions.size());
        status.phase = LightingBakePhase::Capturing;
        return Result<void>::Ok();
    }
    auto StartIrradianceTier() -> Result<void> {
        const auto& grid = frozen->Irradiance()->grid;
        if (status.stage == LightingBakeStage::IrradianceFinal) {
            // Frozen geometry and the 64x64 boundary capture are shared across tiers. Only
            // irradiance transport restarts; its relocation and zero-E initial value remain
            // independent.
            for (std::uint32_t i = 0; i < grid.ProbeCount(); ++i)
                probeOffsets[grid.SkyIndex(i)] = {};
        } else {
            probeOffsets.assign(grid.SkyProbeCount(), {});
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
    auto PollIrradiance() -> Result<void> {
        if (!irradianceWork)
            return Result<void>::Ok();
        auto& work = *irradianceWork;
        const bool relocating = relocationIteration != 0;
        const auto& grid = frozen->Irradiance()->grid;
        const auto layout =
            resource::MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(grid.ProbeCount()));
        const auto geometry = resource::MakeIrradianceGeometryLayout(grid);
        for (auto it = work.tasks.begin(); it != work.tasks.end();) {
            const auto task = *it;
            if (!jobs.IsComplete(task->counter)) {
                ++it;
                continue;
            }
            DUCT_TRY(jobs.Wait(task->counter));
            if (!cancelled) {
                DUCT_ASSERT(task->result, "Completed convolution returns its tile or error");
                DUCT_TRY_ASSIGN(auto output, std::move(*task->result));
                if (relocating) {
                    const auto offset = std::get<math::float3>(output);
                    // Capture at the exact FP16 offsets that runtime sampling will consume.
                    probeOffsets[task->index] = {
                        math::HalfBitsToFloat(math::FloatToHalfBits(offset.x)),
                        math::HalfBitsToFloat(math::FloatToHalfBits(offset.y)),
                        math::HalfBitsToFloat(math::FloatToHalfBits(offset.z))};
                } else {
                    const auto& tile = std::get<render_assets::IrradianceProbeTile>(output);
                    if (irradianceStep == IrradianceStep::Transport) {
                        const auto index = grid.IrradianceIndex(task->index);
                        DUCT_ASSERT(index, "Transport captures only authored irradiance probes");
                        WriteTile(work.next.irradiance, tile.irradiance, 8, 8, 4, *index,
                                  layout.columns);
                    }
                    if (irradianceStep == IrradianceStep::SkyCapture || status.round == 1) {
                        WriteTile(work.next.geometry, tile.geometry,
                                  resource::kIrradianceGeometryTileWidth,
                                  resource::kIrradianceGeometryTileHeight, 2, task->index,
                                  geometry.columns);
                        WriteProbeData(work.next, task->index, tile.IsValid());
                    }
                }
                ++status.completedProbes;
            }
            it = work.tasks.erase(it);
        }
        if (cancelled) {
            if (work.tasks.empty())
                irradianceWork.reset();
            return Result<void>::Ok();
        }
        if (capture && capture->IsComplete() && work.tasks.empty()) {
            DUCT_TRY(capture->Shutdown());
            capture.reset();
            if (relocating) {
                irradianceWork.reset();
                if (++relocationIteration <= 2)
                    return StartIrradianceCapture();
                if (irradianceStep == IrradianceStep::ProbeRelocation) {
                    if (status.stage == LightingBakeStage::IrradianceFinal) {
                        auto zero = *previousRound->irradiance;
                        for (std::size_t i = 0; i < zero.irradiance.size(); i += 8)
                            std::fill_n(zero.irradiance.begin() + i, 6, std::byte{0});
                        for (std::uint32_t i = 0; i < grid.ProbeCount(); ++i)
                            WriteProbeData(zero, grid.SkyIndex(i), true);
                        retired.push_back(std::move(previousRound));
                        DUCT_TRY_ASSIGN(
                            previousRound,
                            RegisterSnapshot(
                                {},
                                std::make_shared<const resource::IrradianceVolumeResourceDesc>(
                                    std::move(zero)),
                                0));
                        relocationIteration = 0;
                        return StartIrradianceRound();
                    }
                    irradianceStep = IrradianceStep::SkyRelocation;
                    relocationIteration = 1;
                } else {
                    irradianceStep = IrradianceStep::SkyCapture;
                    relocationIteration = 0;
                }
                return StartIrradianceCapture();
            }
            if (previousRound)
                retired.push_back(std::move(previousRound));
            auto data = std::make_shared<const resource::IrradianceVolumeResourceDesc>(
                std::move(work.next));
            DUCT_TRY_ASSIGN(previousRound, RegisterSnapshot({}, data, 0));
            irradianceWork.reset();
            if (irradianceStep == IrradianceStep::SkyCapture)
                return StartIrradianceRound();
            if (status.round < status.rounds) {
                ++status.round;
                return StartIrradianceRound();
            }
            DUCT_TRY_ASSIGN(uploading,
                            RegisterSnapshot(current ? current->descriptions
                                                     : std::vector<resource::ReflectionProbeData>{},
                                             std::move(data), current ? current->samples : 0));
            uploading->finalIrradiance = status.stage == LightingBakeStage::IrradianceFinal;
            status.phase = LightingBakePhase::Uploading;
        }
        return Result<void>::Ok();
    }

    auto Start(LightingBakeRequest next) -> Result<void> {
        if (!next.world->GetWorld().HasEntitiesWith<const scene::ReflectionProbe>() &&
            !next.world->GetWorld().HasEntitiesWith<const scene::IrradianceVolume>()) {
            if (current)
                retired.push_back(std::move(current));
            status = {};
            request.reset();
            return Result<void>::Ok();
        }
        const bool retainedCurrent =
            current && request && request->document == next.document && Current();
        const auto previousRevision = revision;
        request = std::move(next);
        generation = request->documentGeneration();
        sequence = request->document->CommandStack().SourceEditSequence();
        sourceScene = request->document->Source().sourceAssetId.value_or(core::AssetId{});
        DUCT_TRY_ASSIGN(revision, request->document->SourceRevision());
        publishedAssociated = false;
        publication.reset();
        publicationOwner = nullptr;
        failureReported = false;
        startedAt = std::chrono::steady_clock::now();
        status.timing = {};
        serial = nextResourceScope.fetch_add(1, std::memory_order_relaxed) + 1;
        const auto scope = std::to_string(serial);
        DUCT_TRY_ASSIGN(auto clone, FrozenLightingScene::Freeze(*request->world, assets, resources,
                                                                request->environmentFallback));
        status.invalidProbes.clear();
        for (const auto& invalid : clone->InvalidProbes())
            status.invalidProbes.emplace(invalid.entity, invalid.reason);
        if (clone->Probes().empty() && !clone->Irradiance()) {
            if (current)
                retired.push_back(std::move(current));
            status.phase = LightingBakePhase::Idle;
            status.preview = LightingPreviewValidity::NotBaked;
            status.diagnostic.clear();
            request.reset();
            return Result<void>::Ok();
        }
        dependencies.clear();
        for (auto id : clone->SourceAssets()) {
            DUCT_TRY_ASSIGN(auto path, assets.GetPath(id));
            dependencies.emplace_back(id, path);
        }
        DUCT_TRY_ASSIGN(inputs, ReadInputs(*request));
        requestInputs = inputs;
        bakeIrradiance =
            clone->Irradiance() && (!adoptedIrradiance || completedIrradiance != inputs.irradiance);
        const bool haveReflections = std::ranges::all_of(clone->Probes(), [&](const auto& probe) {
            if (current && current->probeIds.contains(probe.probeId))
                return true;
            const auto entity = request->world->FindBySceneId(probe.probeId);
            return entity && !request->world->GetWorld()
                                  .TryGetComponent<scene::ReflectionProbe>(*entity)
                                  ->reflection.IsNull();
        });
        bakeReflections =
            !clone->Probes().empty() &&
            (!haveReflections || completedReflections != inputs.reflections || bakeIrradiance);
        // A manual request on an entirely fresh scene explicitly re-bakes every available stage.
        if (!bakeIrradiance && !bakeReflections) {
            bakeIrradiance = clone->Irradiance().has_value();
            bakeReflections = !clone->Probes().empty();
        }
        frozen = std::move(clone);
        finalIrradiance.reset();
        if (previousRound)
            retired.push_back(std::move(previousRound));
        cubes.reset();
        stage = 0;
        cancelled = false;
        status.phase = LightingBakePhase::Capturing;
        status.activeSamples = request->quality.sampleStages.front();
        status.targetSamples = request->quality.sampleStages.back();
        status.diagnostic.clear();
        if (!bakeIrradiance && adoptedIrradiance) {
            finalIrradiance = adoptedIrradiance;
            DUCT_TRY_ASSIGN(previousRound, RegisterSnapshot({}, finalIrradiance, 0));
            previousRound->finalIrradiance = true;
        }
        if (bakeIrradiance) {
            status.stage = LightingBakeStage::IrradiancePreview;
            status.round = 1;
            status.rounds = 2;
            DUCT_TRY(StartIrradianceTier());
        } else
            DUCT_TRY(StartReflectionCapture());
        if (current)
            status.preview = retainedCurrent && revision == previousRevision
                                 ? LightingPreviewValidity::Current
                                 : LightingPreviewValidity::Stale;
        return Result<void>::Ok();
    }
    auto StartFilter() -> Result<void> {
        auto task = std::make_shared<Filter>();
        auto input = cubes;
        std::vector<resource::ReflectionProbeResourceDesc> metadata(frozen->Probes().begin(),
                                                                    frozen->Probes().end());
        for (auto& probe : metadata) {
            probe.sourceScene = sourceScene;
            probe.sourceSceneRevision = revision;
            probe.sourceAssets.assign(frozen->SourceAssets().begin(), frozen->SourceAssets().end());
        }
        const auto samples = request->quality.sampleStages[stage];
        for (std::size_t i = 0; i < metadata.size(); ++i) {
            DUCT_TRY_ASSIGN(auto prepared, render_assets::PrepareCubePrefilter((*input)[i]));
            auto& probe = metadata[i];
            probe.size = prepared.size;
            probe.mipLevels = prepared.mipLevels;
            probe.pixels = std::move(prepared.pixels);
            DUCT_TRY(resource::ValidateReflectionProbe(probe));
            task->descriptions.push_back(std::move(probe));
        }
        const auto count = static_cast<std::uint32_t>(metadata.size() * 6);
        task->results.resize(count, Result<void>::Ok());
        DUCT_TRY_ASSIGN(
            task->counter,
            jobs.ParallelFor({.count = count,
                              .body =
                                  [task, input, samples](jobs::JobContext&, std::uint32_t begin,
                                                         std::uint32_t end) {
                                      for (auto index = begin; index < end; ++index)
                                          task->results[index] = render_assets::PrefilterCubeFace(
                                              (*input)[index / 6], index % 6,
                                              task->descriptions[index / 6].pixels, samples,
                                              task->cancelled);
                                  },
                              .grainSize = 1,
                              .debugName = "reflection_cube_prefilter"}));
        status.activeSamples = samples;
        filter = std::move(task);
        status.phase = LightingBakePhase::Filtering;
        return Result<void>::Ok();
    }
    auto Poll() -> Result<void> {
        std::erase_if(retired, [&](const auto& snapshot) {
            return !snapshot->lastUse ||
                   gpu.GetDevice().IsGpuProgressRetired(snapshot->lastUse->progress);
        });
        if (request && !Current()) {
            if (!cancelled)
                Stop(pending ? LightingBakePhase::Queued : LightingBakePhase::Idle);
            if (current)
                status.preview = LightingPreviewValidity::Stale;
            status.diagnostic = "Source changed; previous complete preview retained";
        }
        if (encoder) {
            DUCT_TRY(encoder->Poll());
            auto completed = encoder->TakeResults();
            if (!cancelled && Current() && !completed.empty()) {
                status.timing.encodeSeconds =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - encodingAt)
                        .count();
                encoded = std::move(completed);
            }
        }
        if (capture) {
            DUCT_TRY(capture->Poll());
            if (status.stage == LightingBakeStage::Reflections)
                status.completedProbes = capture->CompletedCubeCount();
            if (cancelled && capture->IsRetired()) {
                DUCT_TRY(capture->Shutdown());
                capture.reset();
            } else if (!irradianceWork && capture->IsComplete()) {
                capturedAt = std::chrono::steady_clock::now();
                status.timing.captureSeconds =
                    std::chrono::duration<double>(capturedAt - startedAt).count();
                cubes = std::make_shared<const std::vector<render_assets::CubeRadiance>>(
                    std::move(*capture->TakeCubes()));
                DUCT_TRY(capture->Shutdown());
                capture.reset();
            }
        }
        DUCT_TRY(PollIrradiance());
        if (!cancelled && !capture && !irradianceWork && !uploading && frozen &&
            status.phase == LightingBakePhase::Capturing) {
            if (status.stage != LightingBakeStage::Reflections)
                DUCT_TRY(StartIrradianceTier());
            else if (!cubes)
                DUCT_TRY(StartReflectionCapture());
        }
        if (!cancelled && !capture && !filter && !uploading && cubes && frozen)
            DUCT_TRY(StartFilter());
        if (filter && jobs.IsComplete(filter->counter)) {
            auto completed = std::move(filter);
            DUCT_TRY(jobs.Wait(completed->counter));
            if (!cancelled) {
                const bool fresh = Current();
                if (!fresh) {
                    Stop(pending ? LightingBakePhase::Queued : LightingBakePhase::Idle);
                    status.preview = current ? LightingPreviewValidity::Stale
                                             : LightingPreviewValidity::NotBaked;
                } else {
                    for (auto& face : completed->results)
                        DUCT_TRY(std::move(face));
                    std::vector<resource::ReflectionProbeData> descriptions;
                    for (auto& desc : completed->descriptions)
                        descriptions.push_back(
                            std::make_shared<const resource::ReflectionProbeResourceDesc>(
                                std::move(desc)));
                    DUCT_TRY_ASSIGN(uploading,
                                    RegisterSnapshot(std::move(descriptions), finalIrradiance,
                                                     request->quality.sampleStages[stage]));
                    uploading->finalIrradiance = finalIrradiance != nullptr;
                    status.phase = LightingBakePhase::Uploading;
                }
            }
        }
        if (cancelled && !capture && !filter && !irradianceWork &&
            (!encoder || encoder->IsRetired())) {
            frozen.reset();
            cubes.reset();
            if (previousRound)
                retired.push_back(std::move(previousRound));
            finalIrradiance.reset();
            if (pending) {
                auto next = std::move(*pending);
                pending.reset();
                if (next.request.documentGeneration() != next.documentGeneration) {
                    status.phase = LightingBakePhase::Idle;
                    request.reset();
                    status.diagnostic = "Queued document changed; request discarded";
                    return Result<void>::Ok();
                }
                return Start(std::move(next.request));
            }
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
        using Target = std::variant<scene::ReflectionProbe*, scene::IrradianceVolume*>;
        std::vector<Target> targets;
        for (const auto& entry : entries_) {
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
                    else
                        assign(component->irradiance);
                },
                targets[i]);
        }
        resources_.AcquireSceneResources(scene->World());
        if (clearPreview_) {
            clearPreview_->impl_->DiscardPreview();
            // Clear and its Undo change result association, not author inputs. Adopt the new
            // result identity here so Observe cannot mistake it for an automatic bake request.
            if (clearPreview_->impl_->observed) {
                DUCT_TRY_ASSIGN(clearPreview_->impl_->inputs,
                                clearPreview_->impl_->ReadInputs(*clearPreview_->impl_->observed));
            }
        }
        return Result<void>::Ok();
    }
    std::vector<Entry> entries_;
    DocumentController& resources_;
    LightingBake* clearPreview_;
};

LightingBake::LightingBake(resource::Registry& resources, const resource::AssetRegistry& assets,
                           jobs::JobSystem& jobs, gpu_runtime::Runtime& gpu,
                           render_runtime::Instance& renderer,
                           DocumentController* documentResources)
    : impl_(std::make_unique<Impl>(resources, assets, jobs, gpu, renderer, documentResources)) {}
LightingBake::~LightingBake() {
    auto closed = Shutdown();
    if (closed.IsErr())
        duct::Fatal("LightingBake", closed.GetError());
}
auto LightingBake::InitializeEncoding(const shader::Library& shaders) -> Result<void> {
    if (!impl_->encoderShader) {
        DUCT_TRY_ASSIGN(
            impl_->encoderShader,
            shaders.FindVariantStage(
                {.shader = {"render_runtime.reflection_cube_encode"}, .entryPoint = {"main"}},
                shader::Stage::Compute, impl_->gpu.GetDevice().GetBackend()));
    }
    return Result<void>::Ok();
}
auto LightingBake::AppendEncoding(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                  rhi::GpuRetirementToken rollback) -> Result<void> {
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
    if (impl_->capture || impl_->filter || impl_->irradianceWork || impl_->uploading ||
        impl_->publication || (impl_->encoder && !impl_->encoder->IsRetired())) {
        const auto generation = request.documentGeneration();
        impl_->pending = Impl::Pending{std::move(request), generation};
        impl_->Stop(LightingBakePhase::Queued);
        return Result<void>::Ok();
    }
    auto started = impl_->Start(std::move(request));
    if (started.IsErr()) {
        impl_->status.preview =
            impl_->current ? LightingPreviewValidity::Stale : LightingPreviewValidity::NotBaked;
        Fail(started.GetError());
    }
    return started;
}
void LightingBake::Cancel() noexcept {
    impl_->saveIntent = false;
    impl_->needsRequest = false;
    impl_->targets.clear();
    if (impl_->observed)
        impl_->feedback = "Lighting bake cancelled";
    impl_->pending.reset();
    impl_->Stop(LightingBakePhase::Cancelled);
}
void LightingBake::Invalidate(bool queued) noexcept {
    impl_->Stop(queued ? LightingBakePhase::Queued : LightingBakePhase::Idle);
    if (impl_->current)
        impl_->status.preview = LightingPreviewValidity::Stale;
}
void LightingBake::Fail(const Error& error) {
    impl_->pending.reset();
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
        if (!impl_->publication && impl_->publicationOwner && !impl_->associatePublication &&
            impl_->Current()) {
            const auto targets = impl_->targets;
            DUCT_TRY(Publish(*impl_->publicationOwner, targets));
        }
        if (impl_->publication && !impl_->associatePublication) {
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
    return snapshot && snapshot->irradiance ? IrradiancePreview{snapshot, &snapshot->volume}
                                            : IrradiancePreview{};
}

auto LightingBake::FinishFrame(rhi::FrameResourceContext frame,
                               std::optional<rhi::GpuRetirementToken> submitted,
                               LightingPreview offered) -> Result<void> {
    if (impl_->capture)
        DUCT_TRY(impl_->capture->FinishFrame(submitted));
    if (impl_->encoder)
        DUCT_TRY(impl_->encoder->FinishFrame(submitted));
    if (!submitted)
        return Result<void>::Ok();
    if (impl_->previousRound) {
        impl_->previousRound->lastUse = submitted;
        impl_->previousRound->lastFrame = frame;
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
        impl_->status.samples = impl_->current->samples;
        impl_->status.published = false;
        impl_->status.preview = LightingPreviewValidity::Current;
        if (impl_->status.stage != LightingBakeStage::Reflections) {
            if (impl_->status.stage == LightingBakeStage::IrradiancePreview) {
                impl_->status.stage = LightingBakeStage::IrradianceFinal;
                impl_->status.round = 1;
                impl_->status.rounds = 3;
            } else {
                impl_->finalIrradiance = impl_->current->irradiance;
                impl_->completedIrradiance = impl_->requestInputs.irradiance;
                DUCT_TRY(impl_->AdoptIrradiance(impl_->finalIrradiance));
                impl_->inputs = CaptureLightingBakeInputs(
                    *impl_->request->world, impl_->assets, impl_->resources,
                    impl_->irradianceIdentity, impl_->request->environmentFallback);
                impl_->requestInputs.reflections = impl_->inputs.reflections;
                impl_->status.stage = LightingBakeStage::Reflections;
            }
            impl_->status.phase = LightingBakePhase::Capturing;
            return Result<void>::Ok();
        }
        if (++impl_->stage < impl_->request->quality.sampleStages.size()) {
            impl_->status.phase = LightingBakePhase::Filtering;
            return Result<void>::Ok();
        }
        impl_->completedReflections = impl_->requestInputs.reflections;
        impl_->status.phase = LightingBakePhase::Complete;
        impl_->status.timing.filterSeconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - impl_->capturedAt)
                .count();
        impl_->encoded.clear();
        impl_->encodingStarted = false;
        impl_->frozen.reset();
        impl_->cubes.reset();
    }
    return Result<void>::Ok();
}
void LightingBake::NotifyUntrackableSubmission() noexcept {
    impl_->untrackable = true;
    if (impl_->encoder)
        impl_->encoder->NotifyUntrackableSubmission();
    if (impl_->capture)
        impl_->capture->NotifyUntrackableSubmission();
    impl_->Stop(LightingBakePhase::Idle);
}
auto LightingBake::Shutdown() -> Result<void> {
    impl_->pending.reset();
    impl_->Stop(LightingBakePhase::Idle);
    if (impl_->encoder) {
        DUCT_TRY(impl_->encoder->Shutdown());
        impl_->encoder.reset();
    }
    if (impl_->irradianceWork) {
        for (const auto& task : impl_->irradianceWork->tasks)
            DUCT_TRY(impl_->jobs.Wait(task->counter));
        impl_->irradianceWork.reset();
    }
    if (impl_->filter) {
        DUCT_TRY(impl_->jobs.Wait(impl_->filter->counter));
        impl_->filter.reset();
    }
    if (impl_->capture) {
        DUCT_TRY(impl_->capture->Shutdown());
        impl_->capture.reset();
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
    impl_->finalIrradiance.reset();
    impl_->current.reset();
    impl_->uploading.reset();
    impl_->frozen.reset();
    impl_->cubes.reset();
    impl_->request.reset();
    impl_->observed.reset();
    return Result<void>::Ok();
}
auto LightingBake::Publish(ProjectAssets& assets,
                           std::span<const asset_database::LightingBakeTarget> targets)
    -> Result<void> {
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
                  : resource::IrradianceVolumeData{};
    const bool encode = std::ranges::any_of(targets, [](const auto& target) {
        return target.kind == resource::asset_kind_ids::kReflectionProbe;
    });
    if (!fresh || impl_->status.phase != LightingBakePhase::Complete ||
        (publishIrradiance && !gi) || (encode && data.empty()))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Only a current final complete snapshot may be published",
                                 ErrorSubsystem::Editor);
    if (encode) {
        if (!impl_->encoderShader)
            return Result<void>::Err(ErrorCode::NotInitialized,
                                     "Reflection publication requires GPU encoding initialization",
                                     ErrorSubsystem::Editor);
        if (!impl_->encodingStarted)
            impl_->encodingAt = std::chrono::steady_clock::now();
        if (!impl_->encoder) {
            DUCT_TRY_ASSIGN(impl_->encoder, render_runtime::ReflectionCubeEncoder::Create(
                                                impl_->gpu, *impl_->encoderShader));
        }
        if (impl_->encoded.empty()) {
            if (!impl_->encodingStarted && impl_->encoder->IsRetired()) {
                DUCT_TRY(impl_->encoder->Start(data));
                impl_->encodingStarted = true;
            }
            impl_->targets.assign(targets.begin(), targets.end());
            impl_->publicationOwner = &assets;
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
    impl_->commitAt = std::chrono::steady_clock::now();
    DUCT_TRY_ASSIGN(auto receipt, assets.PublishLightingBake(
                                      {targets.begin(), targets.end()}, std::move(selected),
                                      impl_->status.samples, {}, std::move(gi)));
    impl_->targets.assign(targets.begin(), targets.end());
    impl_->publication = std::move(receipt);
    impl_->publicationOwner = &assets;
    impl_->associatePublication = false;
    impl_->status.saving = true;
    return Result<void>::Ok();
}

auto LightingBake::Observe(LightingBakeRequest next, bool gestureActive, ProjectAssets& project)
    -> Result<void> {
    const auto generation = next.documentGeneration();
    const auto sourceScene = next.document->Source().sourceAssetId.value_or(core::AssetId{});
    const bool opening = !impl_->observed || generation != impl_->observedGeneration ||
                         next.document != impl_->observed->document ||
                         sourceScene != impl_->observedSourceScene;
    if (opening) {
        DUCT_TRY(Shutdown());
        impl_->status = {};
        impl_->saveIntent = false;
        impl_->needsRequest = false;
        impl_->targets.clear();
        impl_->publishedProbes.clear();
        impl_->publishedVolume.reset();
        impl_->inputs = {};
        impl_->hadLinkedReflections = false;
        impl_->completedIrradiance.clear();
        impl_->completedReflections.clear();
        impl_->authoredIrradiance = {};
        DUCT_TRY(impl_->AdoptIrradiance({}));
        impl_->assetInputsChanged = false;
    }
    const bool assetInputsChanged = std::exchange(impl_->assetInputsChanged, false);
    DUCT_TRY_ASSIGN(auto inputs, impl_->ReadInputs(next));
    bool linkedReflections = false;
    next.world->GetWorld().ForEachEntityWith<const scene::ReflectionProbe>(
        [&](auto, const auto& probe) { linkedReflections |= !probe.reflection.IsNull(); });
    const bool externalAdoption = linkedReflections && !impl_->hadLinkedReflections &&
                                  !impl_->request && !project.FindLightingBakeScene(sourceScene);
    impl_->hadLinkedReflections = linkedReflections;
    const bool giChanged =
        !opening && (assetInputsChanged || inputs.irradiance != impl_->inputs.irradiance);
    const bool reflectionsChanged =
        !opening && (giChanged || inputs.reflections != impl_->inputs.reflections);
    const bool interrupted = !opening && impl_->request && !impl_->cancelled && !impl_->Current();
    impl_->observed = next;
    impl_->observedGeneration = generation;
    impl_->observedSourceScene = sourceScene;
    impl_->inputs = std::move(inputs);
    if (opening) {
        // Linked external resources keep their original in-session contract. Project recipes
        // additionally remember the exact physical stage inputs across close/reopen.
        impl_->completedIrradiance = impl_->inputs.irradiance;
        impl_->completedReflections = impl_->inputs.reflections;
        if (project.FindLightingBakeScene(sourceScene)) {
            DUCT_TRY_ASSIGN(auto recipes, project.ReadLightingBakeTargets(sourceScene));
            for (const auto& target : recipes) {
                const auto entity = next.world->FindBySceneId(target.entity);
                if (!entity)
                    continue;
                if (target.kind == resource::asset_kind_ids::kIrradianceVolume) {
                    const auto* volume =
                        next.world->GetWorld().TryGetComponent<scene::IrradianceVolume>(*entity);
                    if (volume && volume->irradiance.assetId == target.assetId)
                        impl_->completedIrradiance = target.inputRevision;
                } else {
                    const auto* probe =
                        next.world->GetWorld().TryGetComponent<scene::ReflectionProbe>(*entity);
                    if (probe && probe->reflection.assetId == target.assetId &&
                        target.inputRevision != impl_->inputs.reflections)
                        impl_->completedReflections.clear();
                }
            }
        }
    }
    if (assetInputsChanged) {
        impl_->completedIrradiance.clear();
        impl_->completedReflections.clear();
    }
    if (giChanged) {
        impl_->publishedVolume.reset();
    }
    if (reflectionsChanged) {
        impl_->publishedProbes.clear();
    }
    if (externalAdoption)
        impl_->completedReflections = impl_->inputs.reflections;
    if (giChanged || reflectionsChanged || interrupted) {
        impl_->needsRequest =
            ((giChanged || reflectionsChanged) && impl_->autoBake) || impl_->saveIntent;
        Invalidate(false);
    }
    if (next.world->GetWorld().HasEntitiesWith<const scene::ReflectionProbe>() ||
        next.world->GetWorld().HasEntitiesWith<const scene::IrradianceVolume>())
        scene::ComputeWorldTransforms(next.world->GetWorld()).OnUpdate();
    impl_->status.invalidProbes.clear();
    std::size_t count = 0, valid = 0;
    bool hasLinked = false;
    next.world->GetWorld()
        .ForEachEntityWith<const scene::ReflectionProbe, const scene::LocalToWorld>(
            [&](auto entity, const auto& probe, const auto& transform) {
                ++count;
                const auto volume = scene::ComputeReflectionProbeVolume(probe, transform);
                if (volume.invalid == scene::ReflectionProbeInvalidReason::None) {
                    ++valid;
                    hasLinked |= !probe.reflection.IsNull();
                } else
                    impl_->status.invalidProbes.emplace(*next.world->GetSceneId(entity),
                                                        volume.invalid);
            });
    next.world->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
        [&](auto, const auto& volume) {
            ++count;
            ++valid;
            hasLinked |= !volume.irradiance.IsNull();
        });
    if (count == 0 || valid == 0) {
        impl_->pending.reset();
        impl_->needsRequest = false;
        Invalidate(false);
        if (impl_->current)
            impl_->retired.push_back(std::move(impl_->current));
        impl_->status.preview = LightingPreviewValidity::NotBaked;
    } else if (!gestureActive && impl_->needsRequest) {
        const bool publicationRequired = impl_->saveIntent || hasLinked;
        if (publicationRequired && !project.FindLightingBakeScene(sourceScene)) {
            if (project.IsScanning() && !sourceScene.IsNull()) {
                impl_->status.phase = LightingBakePhase::Queued;
            } else {
                impl_->needsRequest = false;
                const auto& receipt = project.OperationReceipt();
                return Result<void>::Err(
                    receipt.catalogError ? Error{*receipt.catalogError}
                                         : Error{ErrorCode::InvalidData,
                                                 "Bake source is not a registered project Scene",
                                                 ErrorSubsystem::Editor});
            }
        } else {
            impl_->needsRequest = false;
            DUCT_TRY(Request(next));
        }
    }
    DUCT_TRY(Poll());
    const auto publish = [&]() -> Result<void> {
        if (impl_->publication) {
            DUCT_TRY_ASSIGN(auto complete, impl_->CheckPublication());
            if (!complete)
                return Result<void>::Ok();
            if (!impl_->Current()) {
                Invalidate(false);
                return Result<void>::Ok();
            }
            std::vector<ReferencesCommand::Entry> entries;
            for (const auto& target : impl_->targets) {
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
            if (!entries.empty()) {
                // Publication may finish after a different Inspector edit has begun.
                if (gestureActive)
                    return Result<void>::Ok();
                if (!impl_->documentResources)
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Lighting association requires a document resource owner",
                        ErrorSubsystem::Editor);
                DUCT_TRY(next.document->CommandStack().Execute(
                    std::make_unique<ReferencesCommand>(std::move(entries),
                                                        *impl_->documentResources),
                    next.document->CommandContext()));
            }
            impl_->AcceptPublication();
            impl_->saveIntent = false;
            impl_->feedback = "Lighting baked";
            DUCT_LOG_INFO(
                log::Category{"LightingBake"},
                "Lighting baked: probes=%zu samples=%u cube=%u elapsed=%.3fs "
                "capture=%.3fs filter=%.3fs encode=%.3fs commit=%.3fs",
                impl_->targets.size(), impl_->status.samples, next.quality.cubeSize,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - impl_->startedAt)
                    .count(),
                impl_->status.timing.captureSeconds, impl_->status.timing.filterSeconds,
                impl_->status.timing.encodeSeconds, impl_->status.timing.commitSeconds);
            return Result<void>::Ok();
        }
        if (gestureActive || impl_->status.phase != LightingBakePhase::Complete ||
            !impl_->current || project.IsScanning())
            return Result<void>::Ok();
        if (!impl_->saveIntent && impl_->publishedAssociated)
            return Result<void>::Ok();
        impl_->status.saving = impl_->saveIntent;
        if (!impl_->saveIntent && !hasLinked) {
            impl_->publishedAssociated = true;
            return Result<void>::Ok();
        }
        DUCT_TRY(project.ValidateWriteAdmission());
        std::vector<core::SceneEntityId> probes;
        if (impl_->bakeReflections)
            for (const auto& data : CompleteResources()) {
                const auto entity = next.world->FindBySceneId(data->probeId);
                DUCT_ASSERT(entity, "Current snapshot probe still exists");
                const auto& probe =
                    *next.world->GetWorld().TryGetComponent<scene::ReflectionProbe>(*entity);
                if (!probe.reflection.IsNull() || impl_->saveIntent)
                    probes.push_back(data->probeId);
            }
        std::vector<asset_database::LightingBakeTarget> allTargets;
        if (!probes.empty()) {
            DUCT_TRY_ASSIGN(allTargets, project.PrepareLightingBakeTargets(sourceScene, probes));
        }
        if (impl_->bakeIrradiance && impl_->current->irradiance &&
            impl_->current->finalIrradiance) {
            const auto id = impl_->current->irradiance->volumeId;
            const auto entity = next.world->FindBySceneId(id);
            const auto* volume =
                entity ? next.world->GetWorld().TryGetComponent<scene::IrradianceVolume>(*entity)
                       : nullptr;
            if (volume && (impl_->saveIntent || !volume->irradiance.IsNull())) {
                const std::array ids{id};
                DUCT_TRY_ASSIGN(auto giTargets,
                                project.PrepareLightingBakeTargets(
                                    sourceScene, ids, resource::asset_kind_ids::kIrradianceVolume));
                allTargets.insert(allTargets.end(), giTargets.begin(), giTargets.end());
            }
        }
        if (!allTargets.empty()) {
            DUCT_TRY(Publish(project, allTargets));
            impl_->associatePublication = true;
        }
        impl_->publishedAssociated = impl_->publication != nullptr;
        return Result<void>::Ok();
    };
    auto published = publish();
    if (published.IsErr())
        Fail(published.GetError());
    return Result<void>::Ok();
}
void LightingBake::Bake() noexcept {
    const bool working = HasWork();
    impl_->saveIntent = true;
    impl_->failureReported = false;
    if (!working) {
        impl_->needsRequest = true;
        impl_->status.phase = LightingBakePhase::Queued;
    }
}
auto LightingBake::Clear() -> Result<void> {
    if (HasWork())
        return Result<void>::Err(ErrorCode::InvalidState, "Cancel the bake first",
                                 ErrorSubsystem::Editor);
    if (!impl_->observed || !impl_->documentResources)
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Clearing baked lighting requires an observed scene document",
                                 ErrorSubsystem::Editor);
    auto& request = *impl_->observed;
    std::vector<ReferencesCommand::Entry> entries;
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
    if (entries.empty())
        return Result<void>::Err(ErrorCode::InvalidState, "No baked lighting in this scene",
                                 ErrorSubsystem::Editor);
    DUCT_TRY(request.document->CommandStack().Execute(
        std::make_unique<ReferencesCommand>(std::move(entries), *impl_->documentResources, this),
        request.document->CommandContext()));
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
    // Also cover recovery from a failed freeze, which may not yet have a dependency list.
    auto& world = impl_->observed->world->GetWorld();
    world.ForEachEntityWith<const scene::MeshRenderer>([&](auto, const auto& mesh) {
        if (!mesh.visible)
            return;
        impl_->assetInputsChanged |= matches(mesh.meshRef.assetId);
        for (const auto& material : mesh.materials) {
            impl_->assetInputsChanged |= matches(material.assetId);
            const auto path = impl_->assets.GetPath(material.assetId);
            if (path.IsErr())
                continue;
            const auto handle =
                impl_->resources.FindLoaded<resource::MaterialResource>(path.Unwrap());
            if (handle.IsErr())
                continue;
            const auto resource = impl_->resources.Get(handle.Unwrap());
            if (resource.IsOk())
                for (const auto& texture : resource.Unwrap().get().TextureRefs())
                    impl_->assetInputsChanged |= matches(texture.binding->texture.assetId);
        }
    });
    world.ForEachEntityWith<const scene::EnvironmentComponent>([&](auto, const auto& environment) {
        if (environment.isActive)
            impl_->assetInputsChanged |= matches(environment.environment.assetId);
    });
    if (impl_->observed->environmentFallback)
        impl_->assetInputsChanged |=
            matches(impl_->observed->environmentFallback->environmentAssetId);
}
void LightingBake::SetAutoBake(bool enabled) noexcept {
    impl_->autoBake = enabled;
    if (!enabled && !impl_->saveIntent)
        impl_->needsRequest = false;
}

auto LightingBake::AutoBake() const noexcept -> bool {
    return impl_->autoBake;
}
auto LightingBake::HasWork() const noexcept -> bool {
    return impl_->pending.has_value() || (impl_->needsRequest && impl_->saveIntent) ||
           impl_->status.phase == LightingBakePhase::Queued ||
           impl_->status.phase == LightingBakePhase::Capturing ||
           impl_->status.phase == LightingBakePhase::Filtering ||
           impl_->status.phase == LightingBakePhase::Uploading || impl_->status.saving;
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
    return {.validity = linked && impl_->completedReflections == impl_->inputs.reflections
                            ? LightingProbeValidity::Baked
                        : preview &&
                                impl_->requestInputs.reflections == impl_->inputs.reflections &&
                                impl_->status.preview == LightingPreviewValidity::Current
                            ? LightingProbeValidity::NotSaved
                        : preview || linked ? LightingProbeValidity::OutOfDate
                                            : LightingProbeValidity::NotBaked};
}

auto LightingBake::ProbeText(core::SceneEntityId id) const -> std::string {
    return FormatLightingProbeState(ProbeState(id), ActivityText());
}

auto LightingBake::VolumeState(core::SceneEntityId id) const -> LightingVolumeState {
    const bool preview =
        impl_->current && impl_->current->irradiance && impl_->current->irradiance->volumeId == id;
    const resource::IrradianceVolumeResourceDesc* data =
        preview ? impl_->current->irradiance.get() : nullptr;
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
    LightingVolumeState state{
        .validity = linked && impl_->completedIrradiance == impl_->inputs.irradiance
                        ? LightingProbeValidity::Baked
                    : preview && (impl_->completedIrradiance == impl_->inputs.irradiance ||
                                  (impl_->requestInputs.irradiance == impl_->inputs.irradiance &&
                                   impl_->status.preview == LightingPreviewValidity::Current))
                        ? LightingProbeValidity::NotSaved
                    : preview || linked ? LightingProbeValidity::OutOfDate
                                        : LightingProbeValidity::NotBaked};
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
auto LightingBake::StatusText() const -> std::string {
    const auto phase = impl_->status.phase;
    const bool baking = phase == LightingBakePhase::Capturing ||
                        phase == LightingBakePhase::Filtering ||
                        phase == LightingBakePhase::Uploading;
    if (baking) {
        const auto progress = FormatLightingCount(impl_->status.completedProbes) + "/" +
                              FormatLightingCount(impl_->status.totalProbes);
        if (impl_->status.stage != LightingBakeStage::Reflections) {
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
    std::size_t validCount = 0;
    auto worst = LightingProbeValidity::Baked;
    impl_->observed->world->GetWorld().ForEachEntityWith<const scene::ReflectionProbe>(
        [&](auto entity, const auto&) {
            const auto state = ProbeState(*impl_->observed->world->GetSceneId(entity));
            if (state.invalid != scene::ReflectionProbeInvalidReason::None)
                return;
            ++validCount;
            worst = std::min(worst, state.validity);
        });
    impl_->observed->world->GetWorld().ForEachEntityWith<const scene::IrradianceVolume>(
        [&](auto entity, const auto&) {
            ++validCount;
            const auto id = *impl_->observed->world->GetSceneId(entity);
            worst = std::min(worst, VolumeState(id).validity);
        });
    if (validCount == 0)
        return {};
    return worst == LightingProbeValidity::Baked ? std::string{}
                                                 : FormatLightingProbeState({worst});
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
