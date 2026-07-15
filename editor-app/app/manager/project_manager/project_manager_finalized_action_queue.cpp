#include "project_manager_finalized_action_queue.h"

#include "engine/core/error/error_code.h"

#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto InvalidTransition(const char* message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, message, ErrorSubsystem::Editor);
}

} // namespace

auto ProjectManagerFinalizedActionQueue::BeginFrame() -> Result<void> {
    if (state_ != State::Idle) {
        return InvalidTransition("ProjectManager action frame can only begin from idle");
    }
    intents_.clear();
    state_ = State::Collecting;
    return Result<void>::Ok();
}

auto ProjectManagerFinalizedActionQueue::Stage(ProjectManagerExternalIntent intent)
    -> Result<void> {
    if (state_ != State::Collecting) {
        return InvalidTransition("ProjectManager actions can only be staged while collecting");
    }
    intents_.push_back(std::move(intent));
    return Result<void>::Ok();
}

auto ProjectManagerFinalizedActionQueue::AbortFrame() -> Result<void> {
    if (state_ != State::Collecting) {
        return InvalidTransition("ProjectManager action frame can only abort while collecting");
    }
    intents_.clear();
    state_ = State::Idle;
    return Result<void>::Ok();
}

auto ProjectManagerFinalizedActionQueue::FinalizeFrame() -> Result<void> {
    if (state_ != State::Collecting) {
        return InvalidTransition("ProjectManager action frame can only finalize while collecting");
    }
    state_ = State::Finalized;
    return Result<void>::Ok();
}

auto ProjectManagerFinalizedActionQueue::ConsumeFinalized()
    -> Result<std::vector<ProjectManagerExternalIntent>> {
    if (state_ != State::Finalized) {
        return Result<std::vector<ProjectManagerExternalIntent>>::Err(
            ErrorCode::InvalidData,
            "ProjectManager actions can only be consumed after frame finalization",
            ErrorSubsystem::Editor);
    }
    auto intents = std::move(intents_);
    intents_.clear();
    state_ = State::Idle;
    return Result<std::vector<ProjectManagerExternalIntent>>::Ok(std::move(intents));
}

} // namespace duct::editor
