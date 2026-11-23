#include "editor_output_log_store.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <ranges>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::string_view kChannelPrefix = "output:/channel/";
constexpr std::string_view kEntryPrefix = "output:/entry/";

[[nodiscard]] auto ChannelId(std::string_view category) -> std::string {
    return std::string(kChannelPrefix) + std::string(category);
}
[[nodiscard]] auto EntryId(std::uint64_t sequence) -> std::string {
    return std::string(kEntryPrefix) + std::to_string(sequence);
}

[[nodiscard]] auto Severity(log::Level level) noexcept -> OutputLogSeverity {
    switch (level) {
    case log::Level::Fatal:
    case log::Level::Error:
        return OutputLogSeverity::Error;
    case log::Level::Warn:
        return OutputLogSeverity::Warning;
    case log::Level::Info:
        return OutputLogSeverity::Info;
    case log::Level::Debug:
    case log::Level::Verbose:
        return OutputLogSeverity::Debug;
    }
    return OutputLogSeverity::Debug;
}

[[nodiscard]] auto FormatTime(std::chrono::system_clock::time_point timestamp) -> std::string {
    const std::time_t raw = std::chrono::system_clock::to_time_t(timestamp);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &raw);
#else
    localtime_r(&raw, &local);
#endif
    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(timestamp.time_since_epoch()) % 1000;
    std::ostringstream output;
    output << std::put_time(&local, "%H:%M:%S") << '.' << std::setfill('0') << std::setw(3)
           << milliseconds.count();
    return output.str();
}

[[nodiscard]] auto FormatDetail(const log::OwnedEntry& entry) -> std::string {
    std::string detail = entry.detail;
    if (!entry.file.empty()) {
        if (!detail.empty())
            detail += "\nLogged at ";
        detail += FormatDiagnosticPath(entry.file) + ':' + std::to_string(entry.line);
    }
    return detail;
}

struct CollapseKey {
    OutputLogSeverity severity;
    std::string_view channel;
    std::string_view message;

    auto operator==(const CollapseKey&) const -> bool = default;
};

struct CollapseHash {
    auto operator()(const CollapseKey& key) const noexcept -> std::size_t {
        const auto channel = std::hash<std::string_view>{}(key.channel);
        const auto message = std::hash<std::string_view>{}(key.message);
        return channel ^ (message + (channel << 6U) + (channel >> 2U)) ^
               static_cast<std::size_t>(key.severity);
    }
};

[[nodiscard]] auto ContainsCaseInsensitive(std::string_view value, std::string_view query) -> bool {
    if (query.empty()) {
        return true;
    }
    return std::search(value.begin(), value.end(), query.begin(), query.end(),
                       [](char left, char right) {
                           return std::tolower(static_cast<unsigned char>(left)) ==
                                  std::tolower(static_cast<unsigned char>(right));
                       }) != value.end();
}

} // namespace

OutputLogStore::OutputLogStore() {
    ResetChannels();
}

void OutputLogStore::ResetChannels() {
    channelStorage_.clear();
    channelStorage_.push_back(
        {.stableId = std::string(kOutputAllChannelsId), .label = "All", .allChannels = true});
}

auto OutputLogStore::Projection() const noexcept -> const OutputLogProjection& {
    return projection_;
}

auto OutputLogStore::LastSyncStats() const noexcept -> OutputLogSyncStats {
    return stats_;
}

auto OutputLogStore::MakeFilterKey(const OutputLogUiState& state) const -> FilterKey {
    return FilterKey{
        .sourceRevision = sourceRevision_.value,
        .activeChannelId = state.activeChannelId,
        .severities = state.severities,
        .collapse = state.collapse,
        .search = state.search,
        .paused = state.paused,
        .clearedThroughSequence = state.clearedThroughSequence,
        .pauseAfterSequence = state.pauseAfterSequence.value_or(lastSequence_),
    };
}

auto OutputLogStore::VisibleInPauseClearWindow(const EntryStorage& entry,
                                               const OutputLogUiState& state) const -> bool {
    const std::uint64_t pauseLimit = state.pauseAfterSequence.value_or(lastSequence_);
    return entry.sequence > state.clearedThroughSequence && entry.sequence <= pauseLimit;
}

void OutputLogStore::InternChannel(std::string_view category) {
    const auto stableId = ChannelId(category);
    if (std::ranges::any_of(channelStorage_,
                            [&](const auto& channel) { return channel.stableId == stableId; })) {
        return;
    }
    ChannelStorage channel{
        .stableId = stableId, .label = std::string(category), .allChannels = false};
    const auto insertAt =
        std::find_if(channelStorage_.begin() + 1, channelStorage_.end(),
                     [&](const auto& existing) { return existing.label > channel.label; });
    channelStorage_.insert(insertAt, std::move(channel));
}

void OutputLogStore::EnsureActiveChannel(const OutputLogUiState& state) {
    if (state.activeChannelId == kOutputAllChannelsId ||
        std::ranges::any_of(channelStorage_, [&](const auto& channel) {
            return channel.stableId == state.activeChannelId;
        })) {
        return;
    }
    std::string label{state.activeChannelId};
    if (label.starts_with(kChannelPrefix)) {
        label = label.substr(kChannelPrefix.size());
    }
    channelStorage_.push_back(
        {.stableId = state.activeChannelId, .label = std::move(label), .allChannels = false});
}

void OutputLogStore::AppendFormatted(const log::RecentEntry& source) {
    InternChannel(source.entry.category);
    const auto severity = Severity(source.entry.level);
    entryStorage_.push_back({.sequence = source.sequence,
                             .stableId = EntryId(source.sequence),
                             .time = FormatTime(source.entry.timestamp),
                             .severity = severity,
                             .channelId = ChannelId(source.entry.category),
                             .channelLabel = std::string(source.entry.category),
                             .message = source.entry.message,
                             .detail = FormatDetail(source.entry),
                             .action = OutputLogEntryAction::None});
    stats_.formattedEntries = true;
}

void OutputLogStore::TrimLivePrefix(std::uint64_t firstSequence) {
    if (firstSequence == 0 || entryStorage_.empty()) {
        return;
    }
    const auto firstKeep = std::ranges::find_if(
        entryStorage_, [&](const auto& entry) { return entry.sequence >= firstSequence; });
    if (firstKeep == entryStorage_.begin()) {
        return;
    }
    entryStorage_.erase(entryStorage_.begin(), firstKeep);
    filterDirty_ = true;
}

void OutputLogStore::RecomputeCounts(const OutputLogUiState& state) {
    projection_.counts_ = {};
    for (const auto& entry : entryStorage_) {
        if (!VisibleInPauseClearWindow(entry, state)) {
            continue;
        }
        projection_.counts_.messages += 1;
        projection_.counts_.errors += entry.severity == OutputLogSeverity::Error ? 1U : 0U;
        projection_.counts_.warnings += entry.severity == OutputLogSeverity::Warning ? 1U : 0U;
        projection_.counts_.infos += entry.severity == OutputLogSeverity::Info ? 1U : 0U;
        projection_.counts_.debug += entry.severity == OutputLogSeverity::Debug ? 1U : 0U;
    }
}

auto OutputLogStore::RebuildFilter(const OutputLogUiState& state) -> Result<void> {
    projection_.entries_.clear();
    const auto active =
        std::ranges::find(channelStorage_, state.activeChannelId, &ChannelStorage::stableId);
    if (active == channelStorage_.end()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Output Log active channel is missing",
                                 ErrorSubsystem::Editor);
    }
    std::unordered_map<CollapseKey, std::size_t, CollapseHash> groups;
    if (state.collapse)
        groups.reserve(entryStorage_.size());
    // Count from newest to oldest: keep the latest content and the oldest retained stable ID.
    for (const auto& entry : entryStorage_ | std::views::reverse) {
        if (!VisibleInPauseClearWindow(entry, state)) {
            continue;
        }
        if (!state.severities[static_cast<std::size_t>(entry.severity)]) {
            continue;
        }
        if (!active->allChannels && entry.channelId != active->stableId) {
            continue;
        }
        if (!(ContainsCaseInsensitive(entry.message, state.search) ||
              ContainsCaseInsensitive(entry.channelLabel, state.search) ||
              ContainsCaseInsensitive(OutputLogSeverityLabel(entry.severity), state.search) ||
              ContainsCaseInsensitive(entry.detail, state.search))) {
            continue;
        }
        if (state.collapse) {
            const auto [group, inserted] =
                groups.try_emplace(CollapseKey{entry.severity, entry.channelId, entry.message},
                                   projection_.entries_.size());
            if (!inserted) {
                auto& display = projection_.entries_[group->second];
                display.stableId = entry.stableId;
                ++display.repeatCount;
                continue;
            }
        }
        projection_.entries_.push_back({.stableId = entry.stableId,
                                        .time = entry.time,
                                        .severity = entry.severity,
                                        .channelId = entry.channelId,
                                        .channelLabel = entry.channelLabel,
                                        .message = entry.message,
                                        .detail = entry.detail,
                                        .action = entry.action});
    }
    std::ranges::reverse(projection_.entries_);
    stats_.rebuiltFilter = true;
    filterDirty_ = false;
    filterKey_ = MakeFilterKey(state);
    return Result<void>::Ok();
}

void OutputLogStore::BindLayoutFields(const OutputLogUiState& state) {
    boundSelectedSequence_ = state.selectedEntrySequence;
    boundOpenedSequence_ = state.openedEntrySequence;
    const auto visibleId = [&](std::optional<std::uint64_t> sequence) -> std::string {
        if (!sequence)
            return {};
        auto id = EntryId(*sequence);
        if (std::ranges::find(projection_.entries_, id, &OutputLogEntryModel::stableId) ==
            projection_.entries_.end())
            return {};
        return id;
    };
    projection_.selectedEntryId_ = visibleId(state.selectedEntrySequence);
    projection_.openedEntryId_ = visibleId(state.openedEntrySequence);
    projection_.latestSequence_ = lastSequence_;
    projection_.scroll_ = state.scroll;
    projection_.paused_ = state.paused;
    projection_.autoScroll_ = state.autoScroll;
    projection_.cleared_ = state.clearedThroughSequence > 0 && projection_.entries_.empty();
    projection_.model_.selectedEntryId = projection_.selectedEntryId_;
    projection_.model_.openedEntryId = projection_.openedEntryId_;
    projection_.model_.counts = projection_.counts_;
    projection_.model_.scroll = projection_.scroll_;
    projection_.model_.paused = projection_.paused_;
    projection_.model_.autoScroll = projection_.autoScroll_;
    projection_.model_.cleared = projection_.cleared_;
    projection_.model_.detailScroll = state.detailScroll;
}

void OutputLogStore::BindProjection(const OutputLogUiState& state) {
    projection_.channels_.clear();
    projection_.channels_.reserve(channelStorage_.size());
    for (const auto& channel : channelStorage_) {
        projection_.channels_.push_back({.stableId = channel.stableId,
                                         .label = channel.label,
                                         .allChannels = channel.allChannels});
    }
    if (projection_.activeChannelId_ != state.activeChannelId) {
        projection_.activeChannelId_ = state.activeChannelId;
    }
    if (projection_.search_ != state.search) {
        projection_.search_ = state.search;
    }
    BindLayoutFields(state);
    projection_.model_.channels = projection_.channels_;
    projection_.model_.entries = projection_.entries_;
    projection_.model_.activeChannelId = projection_.activeChannelId_;
    projection_.model_.severities = state.severities;
    projection_.model_.collapse = state.collapse;
    projection_.model_.search = projection_.search_;
}

auto OutputLogStore::ConsumeDelta(const log::RecentDelta& delta, const OutputLogUiState& state,
                                  bool paneOpen) -> Result<void> {
    // Validate the whole delta before changing storage. A rejected entry must not leave
    // an appended prefix behind the unchanged cursor for the next Sync to replay.
    std::uint64_t previousSequence =
        delta.resetRequired || entryStorage_.empty() ? 0 : entryStorage_.back().sequence;
    for (const auto& sourceEntry : delta.entries) {
        if (sourceEntry.sequence == 0 || sourceEntry.sequence >= delta.nextSequence ||
            sourceEntry.sequence <= previousSequence) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Recent log entries require ordered stable sequences",
                                     ErrorSubsystem::Editor);
        }
        if (sourceEntry.entry.category.empty() || sourceEntry.entry.message.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Recent log entries require a category and message",
                                     ErrorSubsystem::Editor);
        }
        previousSequence = sourceEntry.sequence;
    }
    if (delta.resetRequired) {
        entryStorage_.clear();
        ResetChannels();
        filterDirty_ = true;
    } else {
        TrimLivePrefix(delta.firstSequence);
    }
    for (const auto& sourceEntry : delta.entries) {
        AppendFormatted(sourceEntry);
    }
    lastSequence_ = delta.nextSequence == 0 ? 0 : delta.nextSequence - 1;
    EnsureActiveChannel(state);
    RecomputeCounts(state);
    if (paneOpen) {
        DUCT_TRY(RebuildFilter(state));
    } else {
        projection_.entries_.clear();
        filterDirty_ = true;
    }
    return Result<void>::Ok();
}

auto OutputLogStore::ApplySnapshot(const log::RecentSnapshot& source, const OutputLogUiState& state,
                                   bool paneOpen) -> Result<void> {
    stats_ = {};
    DUCT_TRY(ValidateOutputLogUiState(state));
    log::RecentDelta delta{
        .entries = source.entries,
        .firstSequence = source.entries.empty() ? 0 : source.entries.front().sequence,
        .nextSequence = source.nextSequence,
        .evictedEntryCount = source.evictedEntryCount,
        .capacity = source.capacity,
        .resetRequired = true,
    };
    stats_.copiedDelta = true;
    DUCT_TRY(ConsumeDelta(delta, state, paneOpen));
    sourceRevision_.value += 1;
    filterKey_.sourceRevision = sourceRevision_.value;
    paneOpen_ = paneOpen;
    BindProjection(state);
    if (paneOpen) {
        DUCT_TRY(ValidateOutputLogModel(projection_.model_));
    }
    return Result<void>::Ok();
}

auto OutputLogStore::Sync(const OutputLogUiState& state, bool paneOpen) -> Result<void> {
    stats_ = {};
    DUCT_TRY(ValidateOutputLogUiState(state));
    const auto revision = log::GetRecentRevision();
    auto nextKey = MakeFilterKey(state);
    nextKey.sourceRevision = revision.value;
    const bool sourceUnchanged = revision.value == sourceRevision_.value;
    const bool filterUnchanged = nextKey == filterKey_ && !filterDirty_;
    const bool layoutUnchanged = projection_.scroll_ == state.scroll &&
                                 projection_.paused_ == state.paused &&
                                 projection_.autoScroll_ == state.autoScroll &&
                                 projection_.model_.detailScroll == state.detailScroll &&
                                 boundSelectedSequence_ == state.selectedEntrySequence &&
                                 boundOpenedSequence_ == state.openedEntrySequence;
    if (sourceUnchanged && filterUnchanged && paneOpen == paneOpen_ && layoutUnchanged) {
        stats_.reusedIdle = true;
        return Result<void>::Ok();
    }
    if (sourceUnchanged && filterUnchanged && paneOpen == paneOpen_) {
        stats_.reusedIdle = true;
        BindLayoutFields(state);
        return Result<void>::Ok();
    }
    if (sourceUnchanged && !paneOpen && paneOpen_ == paneOpen) {
        stats_.reusedIdle = true;
        filterKey_ = nextKey;
        return Result<void>::Ok();
    }
    if (!sourceUnchanged) {
        const auto delta = log::ReadRecentDelta(lastSequence_);
        stats_.copiedDelta = true;
        DUCT_TRY(ConsumeDelta(delta, state, paneOpen));
        sourceRevision_ = revision;
        filterKey_.sourceRevision = revision.value;
    } else {
        EnsureActiveChannel(state);
        RecomputeCounts(state);
        if (paneOpen && (!filterUnchanged || filterDirty_)) {
            DUCT_TRY(RebuildFilter(state));
        } else if (!paneOpen) {
            projection_.entries_.clear();
            filterDirty_ = true;
        }
    }
    paneOpen_ = paneOpen;
    BindProjection(state);
    if (paneOpen) {
        DUCT_TRY(ValidateOutputLogModel(projection_.model_));
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
