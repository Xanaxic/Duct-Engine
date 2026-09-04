#pragma once

#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "engine/core/error/result.h"
#include "engine/core/log/recent_log.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

struct EditorOutputLogSyncStats {
    bool copiedDelta = false;
    bool formattedEntries = false;
    bool rebuiltFilter = false;
    bool reusedIdle = false;
};

class EditorOutputLogStore final {
  public:
    EditorOutputLogStore();

    [[nodiscard]] auto Sync(const EditorOutputLogUiState& state, bool paneOpen) -> Result<void>;
    [[nodiscard]] auto ApplySnapshot(const log::RecentLogSnapshot& source,
                                     const EditorOutputLogUiState& state, bool paneOpen)
        -> Result<void>;

    [[nodiscard]] auto Projection() const noexcept -> const EditorOutputLogProjection&;
    [[nodiscard]] auto LastSyncStats() const noexcept -> EditorOutputLogSyncStats;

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
        std::string channelLabel{};
        std::string message{};
        std::string detail{};
        EditorOutputLogEntryAction action = EditorOutputLogEntryAction::None;
    };
    struct FilterKey {
        std::uint64_t sourceRevision = 0;
        std::string activeChannelId{};
        std::optional<EditorOutputLogSeverity> severity{};
        std::string search{};
        bool paused = false;
        std::uint64_t clearedThroughSequence = 0;
        std::uint64_t pauseAfterSequence = 0;

        friend auto operator==(const FilterKey&, const FilterKey&) -> bool = default;
    };

    [[nodiscard]] auto ConsumeDelta(const log::RecentLogDelta& delta,
                                    const EditorOutputLogUiState& state, bool paneOpen)
        -> Result<void>;
    [[nodiscard]] auto AppendFormatted(const log::RecentLogEntry& source) -> Result<void>;
    void ResetChannels();
    void InternChannel(std::string_view category);
    void EnsureActiveChannel(const EditorOutputLogUiState& state);
    void TrimLivePrefix(std::uint64_t firstSequence);
    void RecomputeCounts(const EditorOutputLogUiState& state);
    [[nodiscard]] auto RebuildFilter(const EditorOutputLogUiState& state) -> Result<void>;
    void BindProjection(const EditorOutputLogUiState& state);
    void BindLayoutFields(const EditorOutputLogUiState& state);
    [[nodiscard]] auto MakeFilterKey(const EditorOutputLogUiState& state) const -> FilterKey;
    [[nodiscard]] auto VisibleInPauseClearWindow(const EntryStorage& entry,
                                                 const EditorOutputLogUiState& state) const -> bool;

    EditorOutputLogProjection projection_{};
    std::vector<ChannelStorage> channelStorage_{};
    std::vector<EntryStorage> entryStorage_{};
    FilterKey filterKey_{};
    EditorOutputLogSyncStats stats_{};
    log::RecentLogRevision sourceRevision_{};
    std::uint64_t lastSequence_ = 0;
    std::optional<std::uint64_t> boundExpandedSequence_{};
    std::optional<std::uint64_t> boundOpenedSequence_{};
    bool filterDirty_ = true;
    bool paneOpen_ = false;
};

} // namespace duct::editor
