#include "editor-app/app/manager/project_manager/mock/project_manager_mock_intent_handler.h"

#include <utility>

namespace duct::editor::project_manager {

auto MockIntentHandler::Handle(ExternalIntent intent) -> MockIntentStatus {
    constexpr auto status = MockIntentStatus::Unavailable;
    lastOutcome_ = MockIntentOutcome{
        .intent = std::move(intent),
        .status = status,
    };
    return status;
}

auto MockIntentHandler::LastOutcome() const noexcept -> const std::optional<MockIntentOutcome>& {
    return lastOutcome_;
}

} // namespace duct::editor::project_manager
