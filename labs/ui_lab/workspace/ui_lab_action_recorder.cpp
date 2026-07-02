#include "labs/ui_lab/workspace/ui_lab_action_recorder.h"

#include <cstddef>

namespace duct::ui_lab {

void UiLabActionRecorder::Record(std::string_view surface, std::string_view action,
                                 std::string_view detail) {
    records_.push_back(UiLabRecordedAction{
        .sequence = nextSequence_++,
        .surface = std::string(surface),
        .action = std::string(action),
        .detail = std::string(detail),
    });
    constexpr std::size_t kMaxRecords = 80;
    if (records_.size() > kMaxRecords) {
        records_.erase(records_.begin());
    }
}

void UiLabActionRecorder::Clear() noexcept {
    records_.clear();
}

} // namespace duct::ui_lab
