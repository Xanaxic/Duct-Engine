#include "editor_lighting_bake.h"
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
#include "engine/ecs/world.h"
#include "engine/rendering/render_assets/environment/cube_prefilter.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <unordered_set>
#include <utility>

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
    };
    struct Filter {
        std::atomic_bool cancelled = false;
        std::vector<resource::ReflectionProbeResourceDesc> descriptions;
        std::vector<Result<void>> results;
        jobs::JobCounter counter;
    };
    resource::Registry& resources;
    const resource::AssetRegistry& assets;
    jobs::JobSystem& jobs;
    gpu_runtime::Runtime& gpu;
    render_runtime::Instance& renderer;
    DocumentController* documentResources = nullptr;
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
    bool autoBake = true, saveIntent = false, needsRequest = false;
    bool editedSinceOpen = false, publishedAssociated = false;
    std::shared_ptr<const AssetOperationReceipt> publication;
    ProjectAssets* publicationOwner = nullptr;
    bool associatePublication = false;
    bool failureReported = false, assetInputsChanged = false;
    std::optional<LightingBakeRequest> observed;
    std::uint64_t observedGeneration = 0, observedSequence = 0;
    core::AssetId observedSourceScene{};
    std::vector<asset_database::ReflectionBakeTarget> targets;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> publishedProbes;
    std::string feedback;
    std::chrono::steady_clock::time_point startedAt{}, capturedAt{}, encodingAt{}, commitAt{};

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
        for (const auto& target : targets)
            publishedProbes.insert(target.probeId);
        status.published = current && publishedProbes.size() == current->probes.size();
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
    auto Start(LightingBakeRequest next) -> Result<void> {
        if (!next.world->GetWorld().HasEntitiesWith<const scene::ReflectionProbe>()) {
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
        if (clone->Probes().empty()) {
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
        std::vector<math::float3> positions;
        for (const auto& probe : clone->Probes())
            positions.push_back(probe.capturePosition);
        DUCT_TRY_ASSIGN(auto producer, render_runtime::HdrCubeCapture::Create(
                                           gpu, renderer, clone->RenderWorld(), positions,
                                           request->quality.cubeSize,
                                           render::OutputId{"reflection_capture." + scope}));
        frozen = std::move(clone);
        capture = std::move(producer);
        cubes.reset();
        stage = 0;
        cancelled = false;
        status.phase = LightingBakePhase::Capturing;
        status.activeSamples = request->quality.sampleStages.front();
        status.targetSamples = request->quality.sampleStages.back();
        status.diagnostic.clear();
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
            if (cancelled && capture->IsRetired()) {
                DUCT_TRY(capture->Shutdown());
                capture.reset();
            } else if (capture->IsComplete()) {
                capturedAt = std::chrono::steady_clock::now();
                status.timing.captureSeconds =
                    std::chrono::duration<double>(capturedAt - startedAt).count();
                cubes = std::make_shared<const std::vector<render_assets::CubeRadiance>>(
                    std::move(*capture->TakeCubes()));
                DUCT_TRY(capture->Shutdown());
                capture.reset();
            }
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
                    auto snapshot = std::make_shared<Snapshot>(resources);
                    for (auto& desc : completed->descriptions)
                        snapshot->descriptions.push_back(
                            std::make_shared<const resource::ReflectionProbeResourceDesc>(
                                std::move(desc)));
                    snapshot->samples = request->quality.sampleStages[stage];
                    for (std::size_t i = 0; i < snapshot->descriptions.size(); ++i) {
                        const auto& data = snapshot->descriptions[i];
                        const auto& desc = *data;
                        DUCT_TRY_ASSIGN(auto handle,
                                        resources.RegisterLoaded<resource::ReflectionProbeResource>(
                                            "/reflection_preview/" + std::to_string(serial) + "/" +
                                                std::to_string(stage) + "/" + std::to_string(i),
                                            resource::ReflectionProbeResource{data}));
                        snapshot->resources.Hold({}, handle);
                        snapshot->probeIds.insert(desc.probeId);
                        snapshot->probes.push_back(
                            {.sceneEntity = desc.probeId,
                             .capturePosition = desc.capturePosition,
                             .worldBounds = {desc.boxMin, desc.boxMax},
                             .priority = desc.priority,
                             .blendDistance = desc.blendDistance,
                             .status = scene_renderer::ReflectionProbeStatus::Ready,
                             .resource = handle});
                    }
                    uploading = std::move(snapshot);
                    status.phase = LightingBakePhase::Uploading;
                }
            }
        }
        if (cancelled && !capture && !filter && (!encoder || encoder->IsRetired())) {
            frozen.reset();
            cubes.reset();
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
        std::vector<scene::ReflectionProbe*> probes;
        for (const auto& entry : entries_) {
            const auto entity = scene->World().FindBySceneId(entry.entity);
            auto* probe =
                entity ? scene->World().GetWorld().TryGetComponent<scene::ReflectionProbe>(*entity)
                       : nullptr;
            if (!probe)
                return Result<void>::Err(ErrorCode::EntityNotFound,
                                         "Lighting association target no longer exists",
                                         ErrorSubsystem::Editor);
            probes.push_back(probe);
        }
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            probes[i]->reflection = {};
            probes[i]->reflection.assetId = before ? entries_[i].before : entries_[i].after;
        }
        resources_.AcquireSceneResources(scene->World());
        if (clearPreview_)
            clearPreview_->impl_->DiscardPreview();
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
    if (impl_->capture || impl_->filter || impl_->uploading || impl_->publication ||
        (impl_->encoder && !impl_->encoder->IsRetired())) {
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
            Error{error}.WithContext("Reflection bake request " + std::to_string(impl_->serial)));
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
auto LightingBake::FinishFrame(rhi::FrameResourceContext frame,
                               std::optional<rhi::GpuRetirementToken> submitted,
                               LightingPreview offered) -> Result<void> {
    if (impl_->capture)
        DUCT_TRY(impl_->capture->FinishFrame(submitted));
    if (impl_->encoder)
        DUCT_TRY(impl_->encoder->FinishFrame(submitted));
    if (!submitted)
        return Result<void>::Ok();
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
        if (++impl_->stage < impl_->request->quality.sampleStages.size()) {
            impl_->status.phase = LightingBakePhase::Filtering;
            return Result<void>::Ok();
        }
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
        for (const auto& snapshot : impl_->retired)
            if (snapshot->lastUse)
                DUCT_TRY(impl_->gpu.GetDevice().WaitForFrameCompletion(snapshot->lastFrame));
        if (impl_->current && impl_->current->lastUse)
            DUCT_TRY(impl_->gpu.GetDevice().WaitForFrameCompletion(impl_->current->lastFrame));
    }
    impl_->retired.clear();
    impl_->current.reset();
    impl_->uploading.reset();
    impl_->frozen.reset();
    impl_->cubes.reset();
    impl_->request.reset();
    impl_->observed.reset();
    return Result<void>::Ok();
}
auto LightingBake::Publish(ProjectAssets& assets,
                           std::span<const asset_database::ReflectionBakeTarget> targets)
    -> Result<void> {
    const auto data = CompleteResources();
    const bool fresh = impl_->Current();
    if (!fresh || data.empty())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Only a current final complete snapshot may be published",
                                 ErrorSubsystem::Editor);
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
    std::vector<resource::ReflectionProbeData> selected;
    for (const auto& target : targets) {
        const auto probe = std::ranges::find_if(
            impl_->encoded, [&](const auto& value) { return value->probeId == target.probeId; });
        if (probe == impl_->encoded.end())
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Bake target is not in the complete snapshot",
                                     ErrorSubsystem::Editor);
        selected.push_back(*probe);
    }
    impl_->commitAt = std::chrono::steady_clock::now();
    DUCT_TRY_ASSIGN(auto receipt,
                    assets.PublishReflectionBake({targets.begin(), targets.end()},
                                                 std::move(selected), impl_->status.samples));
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
    const auto sequence = next.document->CommandStack().SourceEditSequence();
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
        impl_->editedSinceOpen = false;
        impl_->assetInputsChanged = false;
    }
    const bool assetInputsChanged = std::exchange(impl_->assetInputsChanged, false);
    const bool changed = !opening && (assetInputsChanged || sequence != impl_->observedSequence ||
                                      (impl_->request && !impl_->cancelled && !impl_->Current()));
    impl_->observed = next;
    impl_->observedGeneration = generation;
    impl_->observedSequence = sequence;
    impl_->observedSourceScene = sourceScene;
    if (changed) {
        impl_->editedSinceOpen = true;
        impl_->publishedProbes.clear();
        impl_->needsRequest = impl_->autoBake || impl_->saveIntent;
        Invalidate(false);
    }
    if (next.world->GetWorld().HasEntitiesWith<const scene::ReflectionProbe>())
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
    if (count == 0 || valid == 0) {
        impl_->pending.reset();
        impl_->needsRequest = false;
        Invalidate(false);
        if (impl_->current)
            impl_->retired.push_back(std::move(impl_->current));
        impl_->status.preview = LightingPreviewValidity::NotBaked;
    } else if (!gestureActive && impl_->needsRequest) {
        const bool publicationRequired = impl_->saveIntent || hasLinked;
        if (publicationRequired && !project.FindReflectionBakeScene(sourceScene)) {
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
                const auto entity = next.world->FindBySceneId(target.probeId);
                if (!entity)
                    continue;
                const auto* probe =
                    next.world->GetWorld().TryGetComponent<scene::ReflectionProbe>(*entity);
                if (probe && probe->reflection.assetId != target.assetId)
                    entries.push_back({target.probeId, probe->reflection.assetId, target.assetId});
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
        if (gestureActive || CompleteResources().empty() || project.IsScanning())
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
        for (const auto& data : CompleteResources()) {
            const auto entity = next.world->FindBySceneId(data->probeId);
            DUCT_ASSERT(entity, "Current snapshot probe still exists");
            const auto& probe =
                *next.world->GetWorld().TryGetComponent<scene::ReflectionProbe>(*entity);
            if (!probe.reflection.IsNull() || impl_->saveIntent)
                probes.push_back(data->probeId);
        }
        if (!probes.empty()) {
            DUCT_TRY_ASSIGN(auto targets,
                            project.PrepareReflectionBakeTargets(sourceScene, probes));
            DUCT_TRY(Publish(project, targets));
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
    if (!working && impl_->current && impl_->Current() &&
        impl_->status.preview == LightingPreviewValidity::Current &&
        impl_->current->samples == impl_->status.targetSamples) {
        impl_->status.phase = LightingBakePhase::Complete;
        impl_->status.saving = true;
        impl_->status.diagnostic.clear();
    }
    if (!working && CompleteResources().empty())
        impl_->needsRequest = true;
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
        return "Baking " + std::to_string(status.activeSamples) + "/" +
               std::to_string(status.targetSamples);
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
    return {.validity = linked && (!impl_->editedSinceOpen || impl_->publishedProbes.contains(id))
                            ? LightingProbeValidity::Baked
                        : preview && impl_->status.preview == LightingPreviewValidity::Current
                            ? LightingProbeValidity::NotSaved
                        : preview || linked ? LightingProbeValidity::OutOfDate
                                            : LightingProbeValidity::NotBaked};
}

auto LightingBake::ProbeText(core::SceneEntityId id) const -> std::string {
    return FormatLightingProbeState(ProbeState(id), Activity(impl_->status));
}

auto LightingBake::ActivityText() const -> std::string {
    return Activity(impl_->status);
}
auto LightingBake::StatusText() const -> std::string {
    if (!impl_->observed ||
        !impl_->observed->world->GetWorld().HasEntitiesWith<const scene::ReflectionProbe>())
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
    if (validCount == 0)
        return {};
    if (auto activity = Activity(impl_->status); !activity.empty())
        return activity;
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
