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
class EditorConsoleVisualReview final {
  public:
    [[nodiscard]] static auto Create() -> Result<EditorConsoleVisualReview>;

    [[nodiscard]] auto BuildTranscriptModel() const
        -> std::vector<EditorConsoleTranscriptEntryModel>;
    [[nodiscard]] auto
    Model(std::span<const EditorConsoleTranscriptEntryModel> transcript) const noexcept
        -> EditorConsoleModel;
    [[nodiscard]] auto Apply(std::span<const EditorConsoleIntent> intents) -> Result<void>;

  private:
    struct TranscriptEntry {
        std::string stableId;
        std::string context;
        std::string command;
        std::string response;
    };

    [[nodiscard]] auto ApplyOne(const EditorConsoleIntent& intent) -> Result<void>;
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
