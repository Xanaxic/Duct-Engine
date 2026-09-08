#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::editor {

// App-private deterministic state used only by the explicit Console visual-review launch mode.
// It is not a command service and must never be used to report product Console readiness.
class ConsoleVisualReview final {
  public:
    [[nodiscard]] static auto Create() -> Result<ConsoleVisualReview>;

    [[nodiscard]] auto BuildTranscriptModel() const
        -> std::vector<ConsoleTranscriptEntryModel>;
    [[nodiscard]] auto
    Model(std::span<const ConsoleTranscriptEntryModel> transcript) const noexcept
        -> ConsoleModel;
    [[nodiscard]] auto Apply(std::span<const ConsoleIntent> intents) -> Result<void>;

  private:
    struct TranscriptEntry {
        std::string stableId;
        std::string context;
        std::string command;
        std::string response;
    };

    [[nodiscard]] auto ApplyOne(const ConsoleIntent& intent) -> Result<void>;
    [[nodiscard]] auto ExecuteDraft() -> Result<void>;

    std::vector<TranscriptEntry> transcript_;
    std::string activeContextId_ = "editor";
    std::string search_;
    std::string draft_;
    float scroll_ = 0.0F;
    bool paused_ = false;
    bool wrap_ = true;
    std::uint64_t nextSequence_ = 1;
};

} // namespace duct::editor
