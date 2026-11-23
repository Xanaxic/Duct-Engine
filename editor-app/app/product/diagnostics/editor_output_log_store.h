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

struct OutputLogSyncStats {
    bool copiedDelta = false;
    bool formattedEntries = false;
    bool rebuiltFilter = false;
    bool reusedIdle = false;
};

class OutputLogStore final {
  public:
    OutputLogStore();

    [[nodiscard]] auto Sync(const OutputLogUiState& state, bool paneOpen) -> Result<void>;
    [[nodiscard]] auto ApplySnapshot(const log::RecentSnapshot& source,
                                     const OutputLogUiState& state, bool paneOpen) -> Result<void>;

    [[nodiscard]] auto Projection() const noexcept -> const OutputLogProjection&;
    [[nodiscard]] auto LastSyncStats() const noexcept -> OutputLogSyncStats;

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
        OutputLogSeverity severity = OutputLogSeverity::Info;
        std::string channelId{};
        std::string channelLabel{};
        std::string message{};
        std::string detail{};
        OutputLogEntryAction action = OutputLogEntryAction::None;
    };
    struct FilterKey {
        std::uint64_t sourceRevision = 0;
        std::string activeChannelId{};
        OutputLogSeverities severities = kDefaultOutputLogSeverities;
        bool collapse = true;
        std::string search{};
        bool paused = false;
        std::uint64_t clearedThroughSequence = 0;
        std::uint64_t pauseAfterSequence = 0;

        friend auto operator==(const FilterKey&, const FilterKey&) -> bool = default;
    };

    [[nodiscard]] auto ConsumeDelta(const log::RecentDelta& delta, const OutputLogUiState& state,
                                    bool paneOpen) -> Result<void>;
    void AppendFormatted(const log::RecentEntry& source);
    void ResetChannels();
    void InternChannel(std::string_view category);
    void EnsureActiveChannel(const OutputLogUiState& state);
    void TrimLivePrefix(std::uint64_t firstSequence);
    void RecomputeCounts(const OutputLogUiState& state);
    [[nodiscard]] auto RebuildFilter(const OutputLogUiState& state) -> Result<void>;
    void BindProjection(const OutputLogUiState& state);
    void BindLayoutFields(const OutputLogUiState& state);
    [[nodiscard]] auto MakeFilterKey(const OutputLogUiState& state) const -> FilterKey;
    [[nodiscard]] auto VisibleInPauseClearWindow(const EntryStorage& entry,
                                                 const OutputLogUiState& state) const -> bool;

    OutputLogProjection projection_{};
    std::vector<ChannelStorage> channelStorage_{};
    std::vector<EntryStorage> entryStorage_{};
    FilterKey filterKey_{};
    OutputLogSyncStats stats_{};
    log::RecentRevision sourceRevision_{};
    std::uint64_t lastSequence_ = 0;
    std::optional<std::uint64_t> boundSelectedSequence_{};
    std::optional<std::uint64_t> boundOpenedSequence_{};
    bool filterDirty_ = true;
    bool paneOpen_ = false;
};

} // namespace duct::editor
