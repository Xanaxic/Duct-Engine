#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

class OutputLogStore;

inline constexpr std::string_view kOutputAllChannelsId = "output:/all";

struct OutputLogUiState {
    std::string activeChannelId{std::string(kOutputAllChannelsId)};
    OutputLogSeverities severities = kDefaultOutputLogSeverities;
    std::string search{};
    std::optional<std::uint64_t> selectedEntrySequence{};
    std::optional<std::uint64_t> openedEntrySequence{};
    std::optional<std::uint64_t> pauseAfterSequence{};
    std::uint64_t clearedThroughSequence = 0;
    float scroll = 0.0F;
    bool paused = false;
    bool autoScroll = true;
    bool collapse = true;
    float detailScroll = 0.0F;
};

class OutputLogProjection final {
  public:
    OutputLogProjection() = default;
    OutputLogProjection(const OutputLogProjection&) = delete;
    auto operator=(const OutputLogProjection&) -> OutputLogProjection& = delete;
    OutputLogProjection(OutputLogProjection&&) = delete;
    auto operator=(OutputLogProjection&&) -> OutputLogProjection& = delete;

    [[nodiscard]] auto Model() const noexcept -> const OutputLogModel&;
    [[nodiscard]] auto LatestSequence() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasChannel(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto ResolveEntry(std::string_view stableId) const -> Result<std::uint64_t>;
    [[nodiscard]] auto EntryAction(std::uint64_t sequence) const -> Result<OutputLogEntryAction>;

  private:
    friend class OutputLogStore;

    std::vector<OutputLogChannelModel> channels_{};
    std::vector<OutputLogEntryModel> entries_{};
    std::string activeChannelId_{};
    std::string search_{};
    std::string selectedEntryId_{};
    std::string openedEntryId_{};
    OutputLogCounts counts_{};
    std::uint64_t latestSequence_ = 0;
    float scroll_ = 0.0F;
    bool paused_ = false;
    bool autoScroll_ = true;
    bool cleared_ = false;
    OutputLogModel model_{};
};

[[nodiscard]] auto ValidateOutputLogUiState(const OutputLogUiState& state) -> Result<void>;

} // namespace duct::editor
