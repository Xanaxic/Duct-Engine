#pragma once

#include "engine/core/error/result.h"
#include "engine/core/log/recent_log.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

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
    [[nodiscard]] static auto Project(const log::RecentLogSnapshot& source,
                                      const EditorOutputLogUiState& state)
        -> Result<EditorOutputLogProjection>;

    EditorOutputLogProjection(const EditorOutputLogProjection&) = delete;
    auto operator=(const EditorOutputLogProjection&) -> EditorOutputLogProjection& = delete;
    EditorOutputLogProjection(EditorOutputLogProjection&& other) noexcept;
    auto operator=(EditorOutputLogProjection&& other) noexcept -> EditorOutputLogProjection&;

    [[nodiscard]] auto Model() const noexcept -> const EditorOutputLogModel&;
    [[nodiscard]] auto LatestSequence() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasChannel(std::string_view stableId) const noexcept -> bool;
    [[nodiscard]] auto ResolveEntry(std::string_view stableId) const -> Result<std::uint64_t>;
    [[nodiscard]] auto EntryAction(std::uint64_t sequence) const
        -> Result<EditorOutputLogEntryAction>;

  private:
    struct ChannelStorage {
        std::string stableId{};
        std::string label{};
        bool allChannels = false;
    };
    struct EntryStorage {
        std::uint64_t sequence = 0;
        std::string stableId{};
        std::string time{};
        EditorOutputLogSeverity severity = EditorOutputLogSeverity::Info;
        std::string channelId{};
        std::string message{};
        std::string detail{};
        EditorOutputLogEntryAction action = EditorOutputLogEntryAction::None;
    };

    EditorOutputLogProjection() = default;
    void RebuildModel();

    std::vector<ChannelStorage> channelStorage_{};
    std::vector<EntryStorage> entryStorage_{};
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
