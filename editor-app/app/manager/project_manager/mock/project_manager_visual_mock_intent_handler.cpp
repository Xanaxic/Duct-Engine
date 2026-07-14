#include "editor-app/app/manager/project_manager/mock/project_manager_visual_mock_intent_handler.h"

#include <utility>

namespace duct::editor {

auto ProjectManagerVisualMockIntentHandler::Handle(ProjectManagerVisualExternalIntent intent)
    -> ProjectManagerVisualMockIntentStatus {
    constexpr auto status = ProjectManagerVisualMockIntentStatus::Unavailable;
    lastOutcome_ = ProjectManagerVisualMockIntentOutcome{
        .intent = std::move(intent),
        .status = status,
    };
    return status;
}

auto ProjectManagerVisualMockIntentHandler::LastOutcome() const noexcept
    -> const std::optional<ProjectManagerVisualMockIntentOutcome>& {
    return lastOutcome_;
}

} // namespace duct::editor
