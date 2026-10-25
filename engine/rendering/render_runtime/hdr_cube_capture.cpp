#include "hdr_cube_capture.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"

#include <algorithm>
#include <bit>
#include <string>

namespace duct::render_runtime {

struct HdrCubeCapture::PendingFace {
    rhi::FrameResourceContext frame{};
    std::optional<rhi::GpuRetirementToken> submitted;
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
    const auto end = std::min(next_ + schedule_.viewsPerFrame, positions_.size() * 6);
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
        .captureIrradiance = schedule_.captureIrradiance,
        .irradianceVolume = schedule_.irradianceVolume};
    if (schedule_.captureIrradiance) {
        result.request.clearColor.a = 65504;
        result.request.displayNamePrefix = "Irradiance capture";
    }
    return Result<CubeCaptureView>::Ok(std::move(result));
}

auto HdrCubeCapture::AppendCommands(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                    rhi::GpuRetirementToken unsubmittedRetirementToken)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto views, NextViews());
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
            if (record->recorded)
                ++next_;
            else
                incomplete = true;
        } else {
            std::erase(pending_, record);
        }
    }
    planned_.clear();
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
        if (!cancelled_)
            ++completed_;
        it = pending_.erase(it);
    }
    gpu_.CollectRetired();
    return Result<void>::Ok();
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
        }
        for (const auto& record : pending_)
            if (record->submitted &&
                !gpu_.GetDevice().IsGpuProgressRetired(record->submitted->progress))
                DUCT_TRY(gpu_.GetDevice().WaitForFrameCompletion(record->frame));
        DUCT_TRY(Poll());
    }
    if (world_ != render::WorldId{}) {
        DUCT_TRY(renderer_.DetachWorld(world_));
        world_ = {};
    }
    return Result<void>::Ok();
}

} // namespace duct::render_runtime
