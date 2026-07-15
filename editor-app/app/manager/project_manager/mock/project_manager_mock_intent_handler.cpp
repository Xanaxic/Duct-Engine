#include "editor-app/app/manager/project_manager/mock/project_manager_mock_intent_handler.h"

#include <utility>

namespace duct::editor {

auto ProjectManagerMockIntentHandler::Handle(ProjectManagerExternalIntent intent)
    -> ProjectManagerMockIntentStatus {
    constexpr auto status = ProjectManagerMockIntentStatus::Unavailable;
    lastOutcome_ = ProjectManagerMockIntentOutcome{
        .intent = std::move(intent),
        .status = status,
    };
    return status;
}

auto ProjectManagerMockIntentHandler::LastOutcome() const noexcept
    -> const std::optional<ProjectManagerMockIntentOutcome>& {
    return lastOutcome_;
}

} // namespace duct::editor
