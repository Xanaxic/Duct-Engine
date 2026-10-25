#include "hdr_cube_capture.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/rendering/frame_graph/frame_graph.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <string>

namespace duct::render_runtime {

struct HdrCubeCapture::Readback {
    rhi::BufferHandle buffer{};
    gpu_runtime::ReadbackTicket ticket{};
    rhi::FrameResourceContext frame{};
    std::optional<rhi::GpuRetirementToken> submitted;
    rhi::GpuRetirementToken unsubmittedRetirementToken;
    std::uint32_t rowPitch = 0;
    std::size_t cube = 0, face = 0;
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
        schedule.viewsPerFrame == 0 || (schedule.gpuFace && schedule.completedCube))
        return Result<std::unique_ptr<HdrCubeCapture>>::Err(
            ErrorCode::InvalidData,
            "HDR capture requires positions, a power-of-two size and an output identity",
            ErrorSubsystem::Rendering);
    auto result = std::make_unique<HdrCubeCapture>(gpu, renderer);
    DUCT_TRY_ASSIGN(result->projection_,
                    math::float4x4::TryPerspective(math::kPi / 2, 1, nearPlane, farPlane));
    result->prefix_ = outputPrefix;
    result->size_ = size;
    result->positions_.assign(positions.begin(), positions.end());
    result->schedule_ = std::move(schedule);
    result->completedFaces_.resize(positions.size());
    if (!result->schedule_.gpuFace)
        result->cubes_.resize(positions.size());
    for (auto& cube : result->cubes_)
        cube.size = size;
    DUCT_TRY_ASSIGN(result->world_, renderer.AttachWorld(frozenWorld));
    return Result<std::unique_ptr<HdrCubeCapture>>::Ok(std::move(result));
}

auto HdrCubeCapture::NextViews(bool* waitingForBatch) const
    -> Result<std::vector<CubeCaptureView>> {
    std::vector<CubeCaptureView> views;
    if (waitingForBatch)
        *waitingForBatch = false;
    // CPU streaming batches wait for their readbacks. GPU consumers gate scratch reuse via
    // readyForBatch; partial cubes can pipeline faces without waiting for CPU retirement.
    if (cancelled_ || !planned_.empty() || (schedule_.completedCube && !pending_.empty()))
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

auto HdrCubeCapture::AppendReadback(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
                                    rhi::GpuRetirementToken unsubmittedRetirementToken)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto views, NextViews());
    for (std::size_t i = 0; i < views.size(); ++i)
        DUCT_TRY(AppendViewReadback(graph, frame, unsubmittedRetirementToken, views[i], next_ + i));
    return Result<void>::Ok();
}

auto HdrCubeCapture::AppendViewReadback(frame_graph::Graph& graph, rhi::FrameResourceContext frame,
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
    // the RHI frame below owns only the readback's submission and retirement.
    if (!color || color->colorDomain != render::ColorDomain::SceneLinearHdr ||
        color->texture.format != rhi::Format::R16G16B16A16_SFloat ||
        color->texture.scope != graph.GetBuilder().GetScope())
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HDR capture requires this frame's pre-tonemap RGBA16F SceneColor",
                                 ErrorSubsystem::Rendering);
    if (schedule_.gpuFace) {
        auto record = std::make_shared<Readback>();
        record->frame = frame;
        record->unsubmittedRetirementToken = unsubmittedRetirementToken;
        record->cube = index / 6;
        record->face = index % 6;
        planned_.push_back(record);
        pending_.push_back(record);
        DUCT_TRY(schedule_.gpuFace(graph, frame, unsubmittedRetirementToken, record->cube,
                                   static_cast<std::uint32_t>(record->face),
                                   color->texture.resource));
        record->recorded = true;
        return Result<void>::Ok();
    }
    const auto alignment = std::max<std::uint64_t>(
        1, gpu_.GetDevice().GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto pitch =
        (static_cast<std::uint64_t>(size_) * 8 + alignment - 1) / alignment * alignment;
    auto record = std::make_shared<Readback>();
    record->frame = frame;
    record->unsubmittedRetirementToken = unsubmittedRetirementToken;
    record->cube = index / 6;
    record->face = index % 6;
    record->rowPitch = static_cast<std::uint32_t>(pitch);
    DUCT_TRY_ASSIGN(record->buffer, gpu_.CreateBuffer({.size = pitch * size_,
                                                       .usage = rhi::BufferUsage::TransferDst,
                                                       .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                                                       .debugName = "reflection_hdr_readback"}));
    planned_.push_back(record);
    pending_.push_back(record);
    DUCT_TRY_ASSIGN(record->ticket, gpu_.EnqueueReadback({.size = pitch * size_,
                                                          .debugName = "reflection_hdr_readback",
                                                          .buffer = record->buffer}));
    auto& builder = graph.GetBuilder();
    const auto buffer = builder.ImportBuffer(
        "Reflection HDR readback", record->buffer,
        {.sizeBytes = pitch * size_,
         .usage = rhi::BufferUsage::TransferDst,
         .memoryUsage = rhi::MemoryUsage::GpuToCpu,
         .initialState = rhi::ResourceState::CopyDst,
         .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
         .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
    const auto image = color->texture.resource;
    DUCT_TRY(builder.BeginPass(
        "reflection_hdr_readback/" + view.request.outputId.value, frame_graph::PassType::Copy,
        [record, image, buffer](frame_graph::ExecuteContext& context) -> Result<void> {
            DUCT_TRY_ASSIGN(auto source,
                            context.ResolveTexture(image, frame_graph::FrameAccessIntent::Read));
            DUCT_TRY_ASSIGN(auto target,
                            context.ResolveBuffer(buffer, frame_graph::FrameAccessIntent::Write));
            DUCT_TRY(context.commandList.CopyTextureToBuffer(source, target, record->rowPitch));
            record->recorded = true;
            return Result<void>::Ok();
        },
        {.hasSideEffects = true}));
    DUCT_TRY(builder.Read(image, rhi::ResourceState::CopySrc,
                          frame_graph::FrameAccessStage::Transfer,
                          frame_graph::FrameQueueIntent::Graphics));
    return builder.Write(buffer, rhi::ResourceState::CopyDst,
                         frame_graph::FrameAccessStage::Transfer,
                         frame_graph::FrameQueueIntent::Graphics);
}

auto HdrCubeCapture::FinishFrame(std::optional<rhi::GpuRetirementToken> submitted) -> Result<void> {
    std::optional<Error> failure;
    // Attempt every independent readback cleanup even when another one fails.
    for (auto it = planned_.begin(); it != planned_.end();) {
        const auto record = *it;
        auto finish = [&]() -> Result<void> {
            if (submitted) {
                if (record->ticket.IsValid())
                    DUCT_TRY(gpu_.SubmitReadback(record->ticket, *submitted));
                record->submitted = submitted;
                if (!record->recorded) {
                    cancelled_ = true;
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Submitted capture did not record its copy",
                                             ErrorSubsystem::Rendering);
                }
                ++next_;
            } else {
                if (record->ticket.IsValid()) {
                    DUCT_TRY(gpu_.AbortReadback(record->ticket));
                    record->ticket = {};
                }
                if (record->buffer.IsValid())
                    DUCT_TRY(gpu_.RetireBuffer(record->buffer, record->unsubmittedRetirementToken));
                record->buffer.Reset();
                std::erase(pending_, record);
            }
            return Result<void>::Ok();
        }();
        if (finish.IsErr()) {
            auto error = std::move(finish).TakeError();
            failure =
                failure ? std::move(*failure).WithRelated(std::move(error)) : std::move(error);
            if (record->submitted)
                it = planned_.erase(it);
            else
                ++it;
        } else {
            it = planned_.erase(it);
        }
    }
    return failure ? Result<void>::Err(std::move(*failure)) : Result<void>::Ok();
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
        if (schedule_.gpuFace) {
            if (!cancelled_)
                ++completed_;
            it = pending_.erase(it);
            continue;
        }
        DUCT_TRY_ASSIGN(auto state, gpu_.GetReadbackState(record.ticket));
        if (state != gpu_runtime::TicketState::Ready)
            DUCT_TRY(gpu_.MarkReadbackReady(record.ticket));
        auto read = Result<void>::Ok();
        if (cancelled_) {
            read = gpu_.ConsumeReadback(record.ticket);
        } else {
            std::vector<std::byte> bytes(static_cast<std::size_t>(record.rowPitch) * size_);
            read = gpu_.ReadReadback(record.ticket, bytes);
            if (read.IsOk()) {
                auto& pixels = cubes_[record.cube].faces[record.face];
                pixels.resize(static_cast<std::size_t>(size_) * size_);
                for (std::uint32_t y = 0; y < size_; ++y)
                    for (std::uint32_t x = 0; x < size_; ++x) {
                        std::array<std::uint16_t, 4> bits;
                        std::memcpy(bits.data(),
                                    bytes.data() + static_cast<std::size_t>(y) * record.rowPitch +
                                        x * 8,
                                    8);
                        // RH cameras use the opposite face up; reverse rows into the cube
                        // convention.
                        pixels[static_cast<std::size_t>(size_ - 1 - y) * size_ + x] = {
                            math::HalfBitsToFloat(bits[0]), math::HalfBitsToFloat(bits[1]),
                            math::HalfBitsToFloat(bits[2]), math::HalfBitsToFloat(bits[3])};
                    }
                ++completed_;
                ++completedFaces_[record.cube];
            }
        }
        auto retired = gpu_.RetireBuffer(record.buffer, *record.submitted);
        const bool retirementSucceeded = retired.IsOk();
        if (read.IsErr()) {
            auto error = std::move(read).TakeError();
            if (retired.IsErr())
                error = std::move(error).WithRelated(std::move(retired).TakeError());
            if (retirementSucceeded) {
                record.buffer.Reset();
                it = pending_.erase(it);
            }
            return Result<void>::Err(std::move(error));
        }
        DUCT_TRY(std::move(retired));
        record.buffer.Reset();
        const auto cube = record.cube;
        it = pending_.erase(it);
        if (!cancelled_ && schedule_.completedCube && completedFaces_[cube] == 6) {
            completedFaces_[cube] = 0;
            DUCT_TRY(schedule_.completedCube(cube, std::move(cubes_[cube])));
            cubes_[cube] = {};
        }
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
auto HdrCubeCapture::TakeCubes() -> std::optional<std::vector<render_assets::CubeRadiance>> {
    if (!IsComplete() || cubes_.empty() || schedule_.completedCube || schedule_.gpuFace)
        return std::nullopt;
    return std::move(cubes_);
}
auto HdrCubeCapture::Shutdown() -> Result<void> {
    Cancel();
    if (gpu_.GetDevice().IsDeviceLost()) {
        for (auto& record : pending_)
            if (record->ticket.IsValid())
                DUCT_TRY(gpu_.AbortReadback(record->ticket));
        // Native buffers remain owned by the lost GPU Runtime generation, never reused here.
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
                    if (record->ticket.IsValid())
                        DUCT_TRY(gpu_.SubmitReadback(record->ticket, token));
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
