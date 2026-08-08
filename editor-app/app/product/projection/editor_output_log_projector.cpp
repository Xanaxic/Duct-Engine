#include "editor_output_log_projector.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <unordered_set>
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

[[nodiscard]] auto IsChannelId(std::string_view value) noexcept -> bool {
    return value == kEditorOutputAllChannelsId || value.starts_with(kChannelPrefix);
}

} // namespace

auto ValidateEditorOutputLogUiState(const EditorOutputLogUiState& state) -> Result<void> {
    if (!IsChannelId(state.activeChannelId) || !std::isfinite(state.scroll) ||
        state.scroll < 0.0F ||
        (state.severity.has_value() && !IsValidEditorOutputLogSeverity(*state.severity)) ||
        (state.paused != state.pauseAfterSequence.has_value()) ||
        (state.expandedEntrySequence.has_value() && *state.expandedEntrySequence == 0) ||
        (state.openedEntrySequence.has_value() && *state.openedEntrySequence == 0)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Output Log UI state is inconsistent",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto EditorOutputLogProjection::Project(const log::RecentLogSnapshot& source,
                                        const EditorOutputLogUiState& state)
    -> Result<EditorOutputLogProjection> {
    DUCT_TRY(ValidateEditorOutputLogUiState(state));
    if (source.nextSequence == 0 || source.entries.size() > source.capacity ||
        (!source.entries.empty() && source.capacity == 0)) {
        return Result<EditorOutputLogProjection>::Err(
            ErrorCode::InvalidData, "Recent log snapshot is inconsistent", ErrorSubsystem::Editor);
    }

    EditorOutputLogProjection projection;
    projection.activeChannelId_ = state.activeChannelId;
    projection.severity_ = state.severity;
    projection.search_ = state.search;
    projection.scroll_ = state.scroll;
    projection.paused_ = state.paused;
    projection.autoScroll_ = state.autoScroll;
    projection.latestSequence_ = source.nextSequence - 1;

    std::vector<std::string> categories;
    categories.reserve(source.entries.size());
    std::uint64_t previousSequence = 0;
    for (const auto& sourceEntry : source.entries) {
        if (sourceEntry.sequence == 0 || sourceEntry.sequence >= source.nextSequence ||
            sourceEntry.sequence <= previousSequence || sourceEntry.entry.category.empty() ||
            sourceEntry.entry.message.empty()) {
            return Result<EditorOutputLogProjection>::Err(
                ErrorCode::InvalidData, "Recent log entries require ordered stable sequences",
                ErrorSubsystem::Editor);
        }
        previousSequence = sourceEntry.sequence;
        categories.push_back(sourceEntry.entry.category);
    }
    std::ranges::sort(categories);
    categories.erase(std::unique(categories.begin(), categories.end()), categories.end());

    projection.channelStorage_.push_back(
        {.stableId = std::string(kEditorOutputAllChannelsId), .label = "All", .allChannels = true});
    for (const auto& category : categories) {
        projection.channelStorage_.push_back(
            {.stableId = ChannelId(category), .label = category, .allChannels = false});
    }
    if (state.activeChannelId != kEditorOutputAllChannelsId &&
        !std::ranges::any_of(projection.channelStorage_, [&](const auto& channel) {
            return channel.stableId == state.activeChannelId;
        })) {
        projection.channelStorage_.push_back(
            {.stableId = state.activeChannelId,
             .label = state.activeChannelId.substr(kChannelPrefix.size()),
             .allChannels = false});
    }

    const std::uint64_t pauseLimit = state.pauseAfterSequence.value_or(projection.latestSequence_);
    for (const auto& sourceEntry : source.entries) {
        if (sourceEntry.sequence <= state.clearedThroughSequence ||
            sourceEntry.sequence > pauseLimit) {
            continue;
        }
        const auto severity = Severity(sourceEntry.entry.level);
        projection.counts_.messages += 1;
        projection.counts_.errors += severity == EditorOutputLogSeverity::Error ? 1U : 0U;
        projection.counts_.warnings += severity == EditorOutputLogSeverity::Warning ? 1U : 0U;
        projection.entryStorage_.push_back({.sequence = sourceEntry.sequence,
                                            .stableId = EntryId(sourceEntry.sequence),
                                            .time = FormatTime(sourceEntry.entry.timestamp),
                                            .severity = severity,
                                            .channelId = ChannelId(sourceEntry.entry.category),
                                            .message = sourceEntry.entry.message,
                                            .detail = FormatDetail(sourceEntry.entry),
                                            .action = EditorOutputLogEntryAction::None});
    }
    projection.cleared_ = state.clearedThroughSequence > 0 && projection.entryStorage_.empty();

    const auto resolveStateEntry = [&](std::optional<std::uint64_t> sequence,
                                       std::string& target) -> Result<void> {
        if (!sequence.has_value()) {
            target.clear();
            return Result<void>::Ok();
        }
        const auto found =
            std::ranges::find(projection.entryStorage_, *sequence, &EntryStorage::sequence);
        if (found == projection.entryStorage_.end() ||
            found->action != EditorOutputLogEntryAction::OpenSource) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Output Log expanded source is no longer actionable",
                                     ErrorSubsystem::Editor);
        }
        target = found->stableId;
        return Result<void>::Ok();
    };
    DUCT_TRY(resolveStateEntry(state.expandedEntrySequence, projection.expandedEntryId_));
    DUCT_TRY(resolveStateEntry(state.openedEntrySequence, projection.openedEntryId_));
    projection.RebuildModel();
    DUCT_TRY(ValidateEditorOutputLogModel(projection.model_));
    return Result<EditorOutputLogProjection>::Ok(std::move(projection));
}

EditorOutputLogProjection::EditorOutputLogProjection(EditorOutputLogProjection&& other) noexcept
    : channelStorage_(std::move(other.channelStorage_)),
      entryStorage_(std::move(other.entryStorage_)),
      activeChannelId_(std::move(other.activeChannelId_)), severity_(other.severity_),
      search_(std::move(other.search_)), expandedEntryId_(std::move(other.expandedEntryId_)),
      openedEntryId_(std::move(other.openedEntryId_)), counts_(other.counts_),
      latestSequence_(other.latestSequence_), scroll_(other.scroll_), paused_(other.paused_),
      autoScroll_(other.autoScroll_), cleared_(other.cleared_) {
    RebuildModel();
}

auto EditorOutputLogProjection::operator=(EditorOutputLogProjection&& other) noexcept
    -> EditorOutputLogProjection& {
    if (this != &other) {
        channelStorage_ = std::move(other.channelStorage_);
        entryStorage_ = std::move(other.entryStorage_);
        activeChannelId_ = std::move(other.activeChannelId_);
        severity_ = other.severity_;
        search_ = std::move(other.search_);
        expandedEntryId_ = std::move(other.expandedEntryId_);
        openedEntryId_ = std::move(other.openedEntryId_);
        counts_ = other.counts_;
        latestSequence_ = other.latestSequence_;
        scroll_ = other.scroll_;
        paused_ = other.paused_;
        autoScroll_ = other.autoScroll_;
        cleared_ = other.cleared_;
        RebuildModel();
    }
    return *this;
}

void EditorOutputLogProjection::RebuildModel() {
    channels_.clear();
    channels_.reserve(channelStorage_.size());
    for (const auto& channel : channelStorage_) {
        channels_.push_back({.stableId = channel.stableId,
                             .label = channel.label,
                             .allChannels = channel.allChannels});
    }
    entries_.clear();
    entries_.reserve(entryStorage_.size());
    for (const auto& entry : entryStorage_) {
        entries_.push_back({.stableId = entry.stableId,
                            .time = entry.time,
                            .severity = entry.severity,
                            .channelId = entry.channelId,
                            .message = entry.message,
                            .detail = entry.detail,
                            .action = entry.action});
    }
    model_ = {.channels = channels_,
              .entries = entries_,
              .activeChannelId = activeChannelId_,
              .severity = severity_,
              .search = search_,
              .expandedEntryId = expandedEntryId_,
              .openedEntryId = openedEntryId_,
              .counts = counts_,
              .scroll = scroll_,
              .paused = paused_,
              .autoScroll = autoScroll_,
              .cleared = cleared_};
}

auto EditorOutputLogProjection::Model() const noexcept -> const EditorOutputLogModel& {
    return model_;
}
auto EditorOutputLogProjection::LatestSequence() const noexcept -> std::uint64_t {
    return latestSequence_;
}
auto EditorOutputLogProjection::HasChannel(std::string_view stableId) const noexcept -> bool {
    return std::ranges::any_of(
        channelStorage_, [stableId](const auto& channel) { return channel.stableId == stableId; });
}
auto EditorOutputLogProjection::ResolveEntry(std::string_view stableId) const
    -> Result<std::uint64_t> {
    const auto entry = std::ranges::find(entryStorage_, stableId, &EntryStorage::stableId);
    if (entry == entryStorage_.end()) {
        return Result<std::uint64_t>::Err(
            ErrorCode::FileNotFound, "Output Log entry does not exist", ErrorSubsystem::Editor);
    }
    return Result<std::uint64_t>::Ok(entry->sequence);
}
auto EditorOutputLogProjection::EntryAction(std::uint64_t sequence) const
    -> Result<EditorOutputLogEntryAction> {
    const auto entry = std::ranges::find(entryStorage_, sequence, &EntryStorage::sequence);
    if (entry == entryStorage_.end()) {
        return Result<EditorOutputLogEntryAction>::Err(
            ErrorCode::FileNotFound, "Output Log entry does not exist", ErrorSubsystem::Editor);
    }
    return Result<EditorOutputLogEntryAction>::Ok(entry->action);
}

} // namespace duct::editor
