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

[[nodiscard]] auto Severity(log::Level level) noexcept -> EditorOutputLogSeverity {
    switch (level) {
    case log::Level::Fatal:
    case log::Level::Error:
        return EditorOutputLogSeverity::Error;
    case log::Level::Warn:
        return EditorOutputLogSeverity::Warning;
    case log::Level::Info:
        return EditorOutputLogSeverity::Info;
    case log::Level::Debug:
    case log::Level::Verbose:
        return EditorOutputLogSeverity::Debug;
    }
    return EditorOutputLogSeverity::Debug;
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

[[nodiscard]] auto FormatDetail(const log::OwnedLogEntry& entry) -> std::string {
    if (entry.file.empty()) {
        return {};
    }
    return entry.file + ':' + std::to_string(entry.line);
}

[[nodiscard]] auto SeveritySearchLabel(EditorOutputLogSeverity severity) noexcept
    -> std::string_view {
    switch (severity) {
    case EditorOutputLogSeverity::Error:
        return "ERROR";
    case EditorOutputLogSeverity::Warning:
        return "WARN";
    case EditorOutputLogSeverity::Info:
        return "INFO";
    case EditorOutputLogSeverity::Debug:
        return "DEBUG";
    }
    return {};
}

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

EditorOutputLogStore::EditorOutputLogStore() {
    ResetChannels();
}

void EditorOutputLogStore::ResetChannels() {
    channelStorage_.clear();
    channelStorage_.push_back(
        {.stableId = std::string(kEditorOutputAllChannelsId), .label = "All", .allChannels = true});
}

auto EditorOutputLogStore::Projection() const noexcept -> const EditorOutputLogProjection& {
    return projection_;
}

auto EditorOutputLogStore::LastSyncStats() const noexcept -> EditorOutputLogSyncStats {
    return stats_;
}

auto EditorOutputLogStore::MakeFilterKey(const EditorOutputLogUiState& state) const -> FilterKey {
    return FilterKey{
        .sourceRevision = sourceRevision_.value,
        .activeChannelId = state.activeChannelId,
        .severity = state.severity,
        .search = state.search,
        .paused = state.paused,
        .clearedThroughSequence = state.clearedThroughSequence,
        .pauseAfterSequence = state.pauseAfterSequence.value_or(lastSequence_),
    };
}

auto EditorOutputLogStore::VisibleInPauseClearWindow(const EntryStorage& entry,
                                                     const EditorOutputLogUiState& state) const
    -> bool {
    const std::uint64_t pauseLimit = state.pauseAfterSequence.value_or(lastSequence_);
    return entry.sequence > state.clearedThroughSequence && entry.sequence <= pauseLimit;
}

void EditorOutputLogStore::InternChannel(std::string_view category) {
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

void EditorOutputLogStore::EnsureActiveChannel(const EditorOutputLogUiState& state) {
    if (state.activeChannelId == kEditorOutputAllChannelsId ||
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

auto EditorOutputLogStore::AppendFormatted(const log::RecentLogEntry& source) -> Result<void> {
    if (source.sequence == 0 || source.entry.category.empty() || source.entry.message.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Recent log entries require ordered stable sequences",
                                 ErrorSubsystem::Editor);
    }
    if (!entryStorage_.empty() && source.sequence <= entryStorage_.back().sequence) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Recent log entries require ordered stable sequences",
                                 ErrorSubsystem::Editor);
    }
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
                             .action = EditorOutputLogEntryAction::None});
    stats_.formattedEntries = true;
    return Result<void>::Ok();
}

void EditorOutputLogStore::TrimLivePrefix(std::uint64_t firstSequence) {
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

void EditorOutputLogStore::RecomputeCounts(const EditorOutputLogUiState& state) {
    projection_.counts_ = {};
    for (const auto& entry : entryStorage_) {
        if (!VisibleInPauseClearWindow(entry, state)) {
            continue;
        }
        projection_.counts_.messages += 1;
        projection_.counts_.errors += entry.severity == EditorOutputLogSeverity::Error ? 1U : 0U;
        projection_.counts_.warnings +=
            entry.severity == EditorOutputLogSeverity::Warning ? 1U : 0U;
    }
}

auto EditorOutputLogStore::RebuildFilter(const EditorOutputLogUiState& state) -> Result<void> {
    projection_.entries_.clear();
    const auto active =
        std::ranges::find(channelStorage_, state.activeChannelId, &ChannelStorage::stableId);
    if (active == channelStorage_.end()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Output Log active channel is missing",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& entry : entryStorage_) {
        if (!VisibleInPauseClearWindow(entry, state)) {
            continue;
        }
        if (state.severity.has_value() && entry.severity != *state.severity) {
            continue;
        }
        if (!active->allChannels && entry.channelId != active->stableId) {
            continue;
        }
        if (!(ContainsCaseInsensitive(entry.message, state.search) ||
              ContainsCaseInsensitive(entry.channelLabel, state.search) ||
              ContainsCaseInsensitive(SeveritySearchLabel(entry.severity), state.search) ||
              ContainsCaseInsensitive(entry.detail, state.search))) {
            continue;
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
    stats_.rebuiltFilter = true;
    filterDirty_ = false;
    filterKey_ = MakeFilterKey(state);
    return Result<void>::Ok();
}

void EditorOutputLogStore::BindLayoutFields(const EditorOutputLogUiState& state) {
    if (boundExpandedSequence_ != state.expandedEntrySequence) {
        boundExpandedSequence_ = state.expandedEntrySequence;
        projection_.expandedEntryId_ = state.expandedEntrySequence.has_value()
                                           ? EntryId(*state.expandedEntrySequence)
                                           : std::string{};
    }
    if (boundOpenedSequence_ != state.openedEntrySequence) {
        boundOpenedSequence_ = state.openedEntrySequence;
        projection_.openedEntryId_ = state.openedEntrySequence.has_value()
                                         ? EntryId(*state.openedEntrySequence)
                                         : std::string{};
    }
    projection_.latestSequence_ = lastSequence_;
    projection_.scroll_ = state.scroll;
    projection_.paused_ = state.paused;
    projection_.autoScroll_ = state.autoScroll;
    projection_.cleared_ = state.clearedThroughSequence > 0 && projection_.entries_.empty();
    projection_.model_.expandedEntryId = projection_.expandedEntryId_;
    projection_.model_.openedEntryId = projection_.openedEntryId_;
    projection_.model_.counts = projection_.counts_;
    projection_.model_.scroll = projection_.scroll_;
    projection_.model_.paused = projection_.paused_;
    projection_.model_.autoScroll = projection_.autoScroll_;
    projection_.model_.cleared = projection_.cleared_;
}

void EditorOutputLogStore::BindProjection(const EditorOutputLogUiState& state) {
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
    projection_.severity_ = state.severity;
    if (projection_.search_ != state.search) {
        projection_.search_ = state.search;
    }
    BindLayoutFields(state);
    projection_.model_.channels = projection_.channels_;
    projection_.model_.entries = projection_.entries_;
    projection_.model_.activeChannelId = projection_.activeChannelId_;
    projection_.model_.severity = projection_.severity_;
    projection_.model_.search = projection_.search_;
}

auto EditorOutputLogStore::ConsumeDelta(const log::RecentLogDelta& delta,
                                        const EditorOutputLogUiState& state, bool paneOpen)
    -> Result<void> {
    if (delta.resetRequired) {
        entryStorage_.clear();
        ResetChannels();
        filterDirty_ = true;
    } else {
        TrimLivePrefix(delta.firstSequence);
    }
    std::uint64_t previousSequence = entryStorage_.empty() ? 0 : entryStorage_.back().sequence;
    for (const auto& sourceEntry : delta.entries) {
        if (sourceEntry.sequence == 0 || sourceEntry.sequence >= delta.nextSequence ||
            sourceEntry.sequence <= previousSequence) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Recent log entries require ordered stable sequences",
                                     ErrorSubsystem::Editor);
        }
        previousSequence = sourceEntry.sequence;
        DUCT_TRY(AppendFormatted(sourceEntry));
    }
    lastSequence_ = delta.nextSequence == 0 ? 0 : delta.nextSequence - 1;
    EnsureActiveChannel(state);
    RecomputeCounts(state);
    if (paneOpen) {
        DUCT_TRY(RebuildFilter(state));
    } else {
        filterDirty_ = true;
    }
    return Result<void>::Ok();
}

auto EditorOutputLogStore::ApplySnapshot(const log::RecentLogSnapshot& source,
                                         const EditorOutputLogUiState& state, bool paneOpen)
    -> Result<void> {
    stats_ = {};
    DUCT_TRY(ValidateEditorOutputLogUiState(state));
    log::RecentLogDelta delta{
        .entries = source.entries,
        .firstSequence = source.entries.empty() ? 0 : source.entries.front().sequence,
        .nextSequence = source.nextSequence,
        .evictedEntryCount = source.evictedEntryCount,
        .capacity = source.capacity,
        .resetRequired = true,
    };
    stats_.copiedDelta = true;
    sourceRevision_.value += 1;
    DUCT_TRY(ConsumeDelta(delta, state, paneOpen));
    paneOpen_ = paneOpen;
    BindProjection(state);
    if (paneOpen) {
        DUCT_TRY(ValidateEditorOutputLogModel(projection_.model_));
    }
    return Result<void>::Ok();
}

auto EditorOutputLogStore::Sync(const EditorOutputLogUiState& state, bool paneOpen)
    -> Result<void> {
    stats_ = {};
    DUCT_TRY(ValidateEditorOutputLogUiState(state));
    const auto revision = log::QueryRecentLogRevision();
    const auto nextKey = FilterKey{
        .sourceRevision = revision.value,
        .activeChannelId = state.activeChannelId,
        .severity = state.severity,
        .search = state.search,
        .paused = state.paused,
        .clearedThroughSequence = state.clearedThroughSequence,
        .pauseAfterSequence = state.pauseAfterSequence.value_or(lastSequence_),
    };
    const bool sourceUnchanged = revision.value == sourceRevision_.value;
    const bool filterUnchanged = nextKey == filterKey_ && !filterDirty_;
    const bool layoutUnchanged = projection_.scroll_ == state.scroll &&
                                 projection_.paused_ == state.paused &&
                                 projection_.autoScroll_ == state.autoScroll &&
                                 boundExpandedSequence_ == state.expandedEntrySequence &&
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
        const auto delta = log::ReadRecentLogDelta(lastSequence_);
        stats_.copiedDelta = true;
        sourceRevision_ = revision;
        DUCT_TRY(ConsumeDelta(delta, state, paneOpen));
    } else {
        EnsureActiveChannel(state);
        RecomputeCounts(state);
        if (paneOpen && (!filterUnchanged || filterDirty_)) {
            DUCT_TRY(RebuildFilter(state));
        } else if (!paneOpen) {
            filterDirty_ = true;
        }
    }
    paneOpen_ = paneOpen;
    BindProjection(state);
    if (paneOpen) {
        DUCT_TRY(ValidateEditorOutputLogModel(projection_.model_));
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
