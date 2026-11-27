#include "engine/rendering/pipelines/forward/forward_pipeline_frame_state.h"

#include "engine/core/error/error_code.h"

namespace duct::render_pipeline_forward {

namespace {

[[nodiscard]] auto RejectShutDown() -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidState, "Forward pipeline instance is shut down",
                             duct::ErrorSubsystem::Rendering);
}

} // namespace

auto PipelineFrameStateMachine::BeginFrame() -> Result<void> {
    if (state_ == PipelineFrameState::ShutDown) {
        return RejectShutDown();
    }
    if (state_ != PipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline BeginFrame called with an active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    state_ = PipelineFrameState::FrameBegun;
    return Result<void>::Ok();
}

auto PipelineFrameStateMachine::BeginExtract() const -> Result<void> {
    if (state_ == PipelineFrameState::ShutDown) {
        return RejectShutDown();
    }
    if (state_ != PipelineFrameState::FrameBegun) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline Extract called before BeginFrame",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto PipelineFrameStateMachine::CompleteExtract() -> Result<void> {
    auto begin = BeginExtract();
    if (begin.IsErr()) {
        return begin;
    }
    state_ = PipelineFrameState::Extracted;
    return Result<void>::Ok();
}

auto PipelineFrameStateMachine::BeginBuildGraph() const -> Result<void> {
    if (state_ == PipelineFrameState::ShutDown) {
        return RejectShutDown();
    }
    if (state_ != PipelineFrameState::Extracted) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline BuildGraph called before Extract",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto PipelineFrameStateMachine::CompleteBuildGraph() -> Result<void> {
    auto begin = BeginBuildGraph();
    if (begin.IsErr()) {
        return begin;
    }
    state_ = PipelineFrameState::GraphBuilt;
    return Result<void>::Ok();
}

auto PipelineFrameStateMachine::EndFrame(bool submitted) -> Result<void> {
    if (state_ == PipelineFrameState::ShutDown) {
        return RejectShutDown();
    }
    if (state_ == PipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward pipeline EndFrame called without an active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (submitted && state_ != PipelineFrameState::GraphBuilt) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline submitted without BuildGraph",
                                 duct::ErrorSubsystem::Rendering);
    }
    state_ = PipelineFrameState::Ready;
    return Result<void>::Ok();
}

void PipelineFrameStateMachine::Shutdown() noexcept {
    state_ = PipelineFrameState::ShutDown;
}

} // namespace duct::render_pipeline_forward
