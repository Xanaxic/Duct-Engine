#include "hdr_cube_capture.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "engine/scene/components/light.h"

#include <algorithm>
#include <bit>
#include <string>

namespace duct::render_runtime {

struct HdrCubeCapture::PendingFace {
    rhi::FrameResourceContext frame{};
    std::optional<rhi::GpuRetirementToken> submitted;
    std::optional<render::ReflectionShadowCapture::Batch> shadowBatch;
    bool recorded = false;
    bool untrackable = false;
};

HdrCubeCapture::HdrCubeCapture(gpu_runtime::Runtime& gpu, Instance& renderer)
    : gpu_(gpu), renderer_(renderer) {}
HdrCubeCapture::~HdrCubeCapture() {
    auto closed = Shutdown();
    if (closed.IsErr())
        duct::Fatal("HdrCubeCapture", closed.GetError());
}

auto HdrCubeCapture::Create(gpu_runtime::Runtime& gpu, Instance& renderer,
                            const scene_renderer::RenderSceneWorldDesc& frozenWorld,
                            std::span<const math::float3> positions, std::uint32_t size,
                            const render::OutputId& outputPrefix, float nearPlane, float farPlane,
                            CubeCaptureSchedule schedule)
    -> Result<std::unique_ptr<HdrCubeCapture>> {
    if (positions.empty() || !std::has_single_bit(size) || outputPrefix.value.empty() ||
        schedule.viewsPerFrame == 0 || !schedule.gpuFace)
        return Result<std::unique_ptr<HdrCubeCapture>>::Err(
            ErrorCode::InvalidData,
            "HDR capture requires positions, a power-of-two size, output identity and GPU consumer",
            ErrorSubsystem::Rendering);
    auto result = std::make_unique<HdrCubeCapture>(gpu, renderer);
    DUCT_TRY_ASSIGN(result->projection_,
                    math::float4x4::TryPerspective(math::kPi / 2, 1, nearPlane, farPlane));
    result->prefix_ = outputPrefix;
    result->size_ = size;
    result->positions_.assign(positions.begin(), positions.end());
    result->schedule_ = std::move(schedule);
    DUCT_TRY_ASSIGN(result->world_, renderer.AttachWorld(frozenWorld));
    const auto canCast = [&]<class Light> {
        bool enabled = false;
        frozenWorld.world->ForEachEntityWith<const Light>(
            [&](auto, const Light& light) { enabled |= light.enabled && light.castsShadow; });
        return enabled;
    };
    if (canCast.operator()<scene::PointLight>() || canCast.operator()<scene::SpotLight>() ||
        canCast.operator()<scene::RectangleLight>()) {
        auto shadows = std::make_shared<render::ReflectionShadowCapture>();
        shadows->probeIndex = positions.size();
        shadows->projection = result->projection_;
        shadows->extent = {size, size};
        shadows->strictBudget = result->schedule_.strictLocalShadowBudget;
        shadows->inputRevision = std::move(result->schedule_.inputRevision);
        result->reflectionShadows_ = std::move(shadows);
    }
    return Result<std::unique_ptr<HdrCubeCapture>>::Ok(std::move(result));
}

auto HdrCubeCapture::NextViews(bool* waitingForBatch) const
    -> Result<std::vector<CubeCaptureView>> {
    std::vector<CubeCaptureView> views;
    if (waitingForBatch)
        *waitingForBatch = false;
    // The consumer gates scratch reuse; partial cubes can pipeline faces without CPU polling.
    if (cancelled_ || !planned_.empty())
        return Result<std::vector<CubeCaptureView>>::Ok(std::move(views));
    if (schedule_.readyForBatch && !schedule_.readyForBatch()) {
        if (waitingForBatch)
            *waitingForBatch = next_ < positions_.size() * 6;
        return Result<std::vector<CubeCaptureView>>::Ok(std::move(views));
    }
    auto end = std::min(next_ + schedule_.viewsPerFrame, positions_.size() * 6);
    if (reflectionShadows_ && next_ < end) {
        auto& shadows = *reflectionShadows_;
        const auto probe = next_ / 6;
        if (completed_ < probe * 6 ||
            std::ranges::any_of(
                pending_, [](const auto& p) { return p->shadowBatch.has_value(); })) {
            if (waitingForBatch)
                *waitingForBatch = true;
            return Result<std::vector<CubeCaptureView>>::Ok(std::move(views));
        }
        if (shadows.probeIndex != probe) {
            shadows.position = positions_[probe];
            for (std::size_t face = 0; face < 6; ++face) {
                DUCT_TRY_ASSIGN(const auto view, MakeView(probe * 6 + face));
                shadows.viewProjections[face] =
                    std::get<ViewExternalCamera>(view.request.camera).view.viewProjectionMatrix;
            }
            shadows.probeIndex = probe;
            shadows.submittedFaces = 0;
            shadows.prepared = false;
        }
        end = std::min(end, (probe + 1) * 6);
    }
    for (auto index = next_; index < end; ++index) {
        DUCT_TRY_ASSIGN(auto view, MakeView(index));
        views.push_back(std::move(view));
    }
    return Result<std::vector<CubeCaptureView>>::Ok(std::move(views));
}

auto HdrCubeCapture::MakeView(std::size_t index) const -> Result<CubeCaptureView> {
    const auto face = index % 6, cube = index / 6;
    const auto position = positions_[cube];
    DUCT_TRY_ASSIGN(
        auto view, math::float4x4::TryLookAt(position, position + render_assets::kCubeForward[face],
                                             -render_assets::kCubeUp[face]));
    const render::OutputId id{prefix_.value + "." + std::to_string(cube) + "." +
                              std::to_string(face)};
    CubeCaptureView result;
    result.output = {.outputId = id,
                     .kind = render::OutputKind::Capture,
                     .format = rhi::Format::B8G8R8A8_UNorm,
                     .extent = {size_, size_},
                     .extentPolicy = render::ViewportExtentPolicy::Fixed};
    result.request = {
        .outputId = id,
        .world = ViewAttachedWorld{world_},
        .camera = ViewExternalCamera{scene::CameraView{.hasActiveCamera = true,
                                                       .viewMatrix = view,
                                                       .projectionMatrix = projection_,
                                                       .viewProjectionMatrix = projection_ * view,
                                                       .cameraPosition = position}},
        .extent = {size_, size_},
        .displayNamePrefix = "Reflection capture",
        .captureReflectionRadiance = true,
        .materialTextureRole = schedule_.frozenMaterialTextures
                                   ? render::MaterialTextureViewRole::FrozenCapture
                                   : render::MaterialTextureViewRole::None,
        .reflectionShadows = reflectionShadows_,
        .irradianceVolume = schedule_.irradianceVolume};
    return Result<CubeCaptureView>::Ok(std::move(result));
}

auto HdrCubeCapture::AppendCommands(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                    rhi::GpuRetirementToken unsubmittedRetirementToken)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto views, NextViews());
    for (const auto& view : views) {
        DUCT_TRY_ASSIGN(const auto content, renderer_.GetOutputContent(view.request.outputId));
        if (content && content->completeness == render::OutputCompleteness::Loading)
            return Result<void>::Ok(); // Submit uploads, then retry the same faces.
    }
    if (!views.empty() && reflectionShadows_ && reflectionShadows_->recording) {
        auto record = std::make_shared<PendingFace>();
        record->frame = frame;
        record->shadowBatch = reflectionShadows_->recording;
        record->recorded = true;
        planned_.push_back(record);
        pending_.push_back(std::move(record));
        return Result<void>::Ok();
    }
    for (std::size_t i = 0; i < views.size(); ++i)
        DUCT_TRY(AppendViewCommands(graph, frame, unsubmittedRetirementToken, views[i], next_ + i));
    return Result<void>::Ok();
}

auto HdrCubeCapture::AppendViewCommands(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                        rhi::GpuRetirementToken unsubmittedRetirementToken,
                                        const CubeCaptureView& view, std::size_t index)
    -> Result<void> {
    if (!unsubmittedRetirementToken.IsValid() ||
        !gpu_.GetDevice().IsGpuProgressRetired(unsubmittedRetirementToken.progress))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HDR capture requires a completed pre-batch rollback token",
                                 ErrorSubsystem::Rendering);
    const auto color = renderer_.GetPublishedSceneColor(view.request.outputId);
    DUCT_TRY_ASSIGN(auto content, renderer_.GetOutputContent(view.request.outputId));
    // A cube face may contain only clear/sky radiance. Zero visible meshes is valid here;
    // skipped source resources and failed outputs must never become a baked face.
    if (!content || content->completeness == render::OutputCompleteness::Failed ||
        content->completeness == render::OutputCompleteness::Loading ||
        content->skippedObjectCount != 0)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Reflection capture scene content is incomplete",
                                 ErrorSubsystem::Rendering);
    // Render lifecycle and RHI submission serials advance independently (for example, after
    // an unsubmitted UI frame). The graph scope proves this is the current graph's binding;
    // the RHI frame below owns the consumer's submission and retirement.
    if (!color || color->colorDomain != render::ColorDomain::SceneLinearHdr ||
        color->texture.format != rhi::Format::R16G16B16A16_SFloat ||
        color->texture.scope != graph.GetBuilder().GetScope())
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HDR capture requires this frame's pre-tonemap RGBA16F SceneColor",
                                 ErrorSubsystem::Rendering);
    auto record = std::make_shared<PendingFace>();
    record->frame = frame;
    planned_.push_back(record);
    pending_.push_back(record);
    DUCT_TRY(schedule_.gpuFace(graph, frame, unsubmittedRetirementToken, index / 6,
                               static_cast<std::uint32_t>(index % 6), color->texture.resource));
    record->recorded = true;
    return Result<void>::Ok();
}

auto HdrCubeCapture::FinishFrame(std::optional<rhi::GpuRetirementToken> submitted) -> Result<void> {
    bool incomplete = false;
    for (const auto& record : planned_) {
        if (submitted) {
            record->submitted = submitted;
            if (reflectionShadows_ && reflectionShadows_->atlas.IsValid())
                lastAtlasUse_ = submitted;
            if (record->shadowBatch) {
                auto& shadows = *reflectionShadows_;
                shadows.atlasInitialized = true;
                if (shadows.submittedFaces == 0)
                    plannedShadowFaces_ += record->shadowBatch->totalFaces;
                shadows.submittedFaces += record->shadowBatch->faces;
                shadows.prepared = shadows.submittedFaces == record->shadowBatch->totalFaces;
            } else if (record->recorded) {
                ++next_;
                if (reflectionShadows_)
                    reflectionShadows_->prepared = true;
            } else
                incomplete = true;
        } else {
            std::erase(pending_, record);
        }
    }
    planned_.clear();
    if (reflectionShadows_)
        reflectionShadows_->recording.reset();
    if (incomplete) {
        cancelled_ = true;
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Submitted capture did not record its consumer commands",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto HdrCubeCapture::Poll() -> Result<void> {
    if (gpu_.GetDevice().IsDeviceLost())
        return Result<void>::Err(ErrorCode::DeviceLost, "HDR capture device lost",
                                 ErrorSubsystem::Rendering);
    for (auto it = pending_.begin(); it != pending_.end();) {
        auto& record = **it;
        if (!record.submitted ||
            !gpu_.GetDevice().IsGpuProgressRetired(record.submitted->progress)) {
            ++it;
            continue;
        }
        if (!cancelled_) {
            if (record.shadowBatch) {
                retiredShadowFaces_ += record.shadowBatch->faces;
                auto& device = gpu_.GetDevice();
                const auto& limits = device.GetFeatureProfile().limits;
                if (reflectionShadows_->timer.IsValid()) {
                    std::array<std::uint64_t, 2> ticks{};
                    DUCT_TRY_ASSIGN(const auto ready,
                                    device.ReadTimestamps(reflectionShadows_->timer, 0, 2, ticks));
                    if (ready &&
                        rhi::TimestampDeltaNs(ticks[0], ticks[1], limits.timestampValidBits,
                                              limits.timestampPeriodNs) > 4e6)
                        reflectionShadows_->batchLimit = 1;
                }
            } else {
                ++completed_;
            }
        }
        it = pending_.erase(it);
    }
    gpu_.CollectRetired();
    return Result<void>::Ok();
}

auto HdrCubeCapture::ShadowPreparation() const noexcept
    -> std::optional<render::ReflectionShadowCapture::Batch> {
    if (retiredShadowFaces_ < plannedShadowFaces_)
        return render::ReflectionShadowCapture::Batch{retiredShadowFaces_, plannedShadowFaces_};
    return std::nullopt;
}

void HdrCubeCapture::NotifyUntrackableSubmission() noexcept {
    Cancel();
    for (auto& record : planned_)
        record->untrackable = true;
    planned_.clear();
}

auto HdrCubeCapture::IsComplete() const noexcept -> bool {
    return !cancelled_ && completed_ == positions_.size() * 6;
}
auto HdrCubeCapture::IsRetired() const noexcept -> bool {
    return pending_.empty();
}
auto HdrCubeCapture::Shutdown() -> Result<void> {
    Cancel();
    if (gpu_.GetDevice().IsDeviceLost()) {
        pending_.clear();
        planned_.clear();
    } else {
        DUCT_TRY(FinishFrame(std::nullopt));
        if (std::ranges::any_of(pending_, [](const auto& record) { return record->untrackable; })) {
            // Existing RHI terminal-safety contract: healthy but untrackable submissions need
            // an independent idle proof. This is failure teardown, never ordinary cancellation.
            gpu_.GetDevice().WaitIdle();
            if (gpu_.GetDevice().IsDeviceLost())
                return Shutdown();
            DUCT_TRY_ASSIGN(auto token,
                            gpu_.GetDevice().IssueCompletedRetirementToken(
                                rhi::GpuQueueClass::Graphics, "reflection_capture_untrackable"));
            for (auto& record : pending_)
                if (record->untrackable) {
                    record->submitted = token;
                    record->untrackable = false;
                }
            lastAtlasUse_ = token;
        }
        for (const auto& record : pending_)
            if (record->submitted &&
                !gpu_.GetDevice().IsGpuProgressRetired(record->submitted->progress))
                DUCT_TRY(gpu_.GetDevice().WaitForFrameCompletion(record->frame));
        DUCT_TRY(Poll());
    }
    if (reflectionShadows_) {
        auto& shadows = *reflectionShadows_;
        auto& device = gpu_.GetDevice();
        if (shadows.atlas.IsValid() && !device.IsDeviceLost()) {
            auto token = lastAtlasUse_;
            if (!token) {
                DUCT_TRY_ASSIGN(
                    token, device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                                "reflection_shadow_atlas_unused"));
            }
            DUCT_TRY(gpu_.RetireTexture(shadows.atlas, *token));
        }
        if (shadows.timer.IsValid())
            device.DestroyTimestampQueryPool(shadows.timer);
        reflectionShadows_.reset();
        gpu_.CollectRetired();
    }
    if (world_ != render::WorldId{}) {
        DUCT_TRY(renderer_.DetachWorld(world_));
        world_ = {};
    }
    return Result<void>::Ok();
}

} // namespace duct::render_runtime
