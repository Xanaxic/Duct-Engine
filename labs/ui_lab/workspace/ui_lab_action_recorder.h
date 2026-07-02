#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace duct::ui_lab {

struct UiLabRecordedAction {
    std::uint64_t sequence = 0;
    std::string surface;
    std::string action;
    std::string detail;
};

class UiLabActionRecorder {
  public:
    void Record(std::string_view surface, std::string_view action, std::string_view detail = {});
    void Clear() noexcept;

    [[nodiscard]] auto Records() const noexcept -> const std::vector<UiLabRecordedAction>& {
        return records_;
    }
    [[nodiscard]] auto NextSequence() const noexcept -> std::uint64_t { return nextSequence_; }

  private:
    std::uint64_t nextSequence_ = 1;
    std::vector<UiLabRecordedAction> records_;
};

} // namespace duct::ui_lab
