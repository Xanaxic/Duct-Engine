#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

class EditorOutputLogStore;

inline constexpr std::string_view kEditorOutputAllChannelsId = "output:/all";

struct EditorOutputLogUiState {
    std::string activeChannelId{std::string(kEditorOutputAllChannelsId)};
    std::optional<EditorOutputLogSeverity> severity{};
    std::string search{};
    std::optional<std::uint64_t> expandedEntrySequence{};
    std::optional<std::uint64_t> openedEntrySequence{};
    std::optional<std::uint64_t> pauseAfterSequence{};
    std::uint64_t clearedThroughSequence = 0;
    float scroll = 0.0F;
    bool paused = false;
    bool autoScroll = true;
};

class EditorOutputLogProjection final {
  public:
    EditorOutputLogProjection() = default;
    EditorOutputLogProjection(const EditorOutputLogProjection&) = delete;
    auto operator=(const EditorOutputLogProjection&) -> EditorOutputLogProjection& = delete;
    EditorOutputLogProjection(EditorOutputLogProjection&&) = delete;
    auto operator=(EditorOutputLogProjection&&) -> EditorOutputLogProjection& = delete;

    [[nodiscard]] auto Model() const noexcept -> const EditorOutputLogModel&;
    [[nodiscard]] auto LatestSequence() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasChannel(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto ResolveEntry(std::string_view stableId) const -> Result<std::uint64_t>;
    [[nodiscard]] auto EntryAction(std::uint64_t sequence) const
        -> Result<EditorOutputLogEntryAction>;

  private:
    friend class EditorOutputLogStore;

    std::vector<EditorOutputLogChannelModel> channels_{};
    std::vector<EditorOutputLogEntryModel> entries_{};
    std::string activeChannelId_{};
    std::optional<EditorOutputLogSeverity> severity_{};
    std::string search_{};
    std::string expandedEntryId_{};
    std::string openedEntryId_{};
    EditorOutputLogCounts counts_{};
    std::uint64_t latestSequence_ = 0;
    float scroll_ = 0.0F;
    bool paused_ = false;
    bool autoScroll_ = true;
    bool cleared_ = false;
    EditorOutputLogModel model_{};
};

[[nodiscard]] auto ValidateEditorOutputLogUiState(const EditorOutputLogUiState& state)
    -> Result<void>;

} // namespace duct::editor
