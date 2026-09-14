#include "project_manager_finalized_action_queue.h"

#include "engine/core/error/error_code.h"

#include <utility>

namespace duct::editor::project_manager {

auto FinalizedActionQueue::BeginFrame() -> Result<void> {
    if (state_ != State::Idle) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager action frame can only begin from idle",
                                 ErrorSubsystem::Editor);
    }
    intents_.clear();
    state_ = State::Collecting;
    return Result<void>::Ok();
}

auto FinalizedActionQueue::Stage(ExternalIntent intent) -> Result<void> {
    if (state_ != State::Collecting) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager actions can only be staged while collecting",
                                 ErrorSubsystem::Editor);
    }
    intents_.push_back(std::move(intent));
    return Result<void>::Ok();
}

auto FinalizedActionQueue::AbortFrame() -> Result<void> {
    if (state_ != State::Collecting) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager action frame can only abort while collecting",
                                 ErrorSubsystem::Editor);
    }
    intents_.clear();
    state_ = State::Idle;
    return Result<void>::Ok();
}

auto FinalizedActionQueue::FinalizeFrame() -> Result<void> {
    if (state_ != State::Collecting) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager action frame can only finalize while collecting",
                                 ErrorSubsystem::Editor);
    }
    state_ = State::Finalized;
    return Result<void>::Ok();
}

auto FinalizedActionQueue::ConsumeFinalized() -> Result<std::vector<ExternalIntent>> {
    if (state_ != State::Finalized) {
        return Result<std::vector<ExternalIntent>>::Err(
            ErrorCode::InvalidData,
            "ProjectManager actions can only be consumed after frame finalization",
            ErrorSubsystem::Editor);
    }
    auto intents = std::move(intents_);
    intents_.clear();
    state_ = State::Idle;
    return Result<std::vector<ExternalIntent>>::Ok(std::move(intents));
}

} // namespace duct::editor::project_manager
