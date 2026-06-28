#include "forward_pipeline_frame_state.h"

#include "engine/core/error/error_code.h"

namespace duct::render_pipeline_forward {

namespace {

[[nodiscard]] auto RejectShutDown() -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, "Forward pipeline instance is shut down");
}

} // namespace

auto ForwardPipelineFrameStateMachine::BeginFrame() -> Result<void> {
    if (state_ == ForwardPipelineFrameState::ShutDown) {
        return RejectShutDown();
    }
    if (state_ != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline BeginFrame called with an active frame");
    }
    state_ = ForwardPipelineFrameState::FrameBegun;
    return Result<void>::Ok();
}

auto ForwardPipelineFrameStateMachine::BeginExtract() const -> Result<void> {
    if (state_ == ForwardPipelineFrameState::ShutDown) {
        return RejectShutDown();
    }
    if (state_ != ForwardPipelineFrameState::FrameBegun) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline Extract called before BeginFrame");
    }
    return Result<void>::Ok();
}

auto ForwardPipelineFrameStateMachine::CompleteExtract() -> Result<void> {
    auto begin = BeginExtract();
    if (begin.IsErr()) {
        return begin;
    }
    state_ = ForwardPipelineFrameState::Extracted;
    return Result<void>::Ok();
}

auto ForwardPipelineFrameStateMachine::BeginBuildGraph() const -> Result<void> {
    if (state_ == ForwardPipelineFrameState::ShutDown) {
        return RejectShutDown();
    }
    if (state_ != ForwardPipelineFrameState::Extracted) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline BuildGraph called before Extract");
    }
    return Result<void>::Ok();
}

auto ForwardPipelineFrameStateMachine::CompleteBuildGraph() -> Result<void> {
    auto begin = BeginBuildGraph();
    if (begin.IsErr()) {
        return begin;
    }
    state_ = ForwardPipelineFrameState::GraphBuilt;
    return Result<void>::Ok();
}

auto ForwardPipelineFrameStateMachine::EndFrame(bool submitted) -> Result<void> {
    if (state_ == ForwardPipelineFrameState::ShutDown) {
        return RejectShutDown();
    }
    if (state_ == ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline EndFrame called without an active frame");
    }
    if (submitted && state_ != ForwardPipelineFrameState::GraphBuilt) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward pipeline submitted without BuildGraph");
    }
    state_ = ForwardPipelineFrameState::Ready;
    return Result<void>::Ok();
}

void ForwardPipelineFrameStateMachine::Shutdown() noexcept {
    state_ = ForwardPipelineFrameState::ShutDown;
}

} // namespace duct::render_pipeline_forward
