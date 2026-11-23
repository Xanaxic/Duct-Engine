#include "editor_output_log_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <type_traits>
#include <utility>

namespace duct::editor {

namespace {

void AppendFullEntry(std::string& text, const OutputLogEntryModel& entry) {
    text.append(entry.time)
        .append(" [")
        .append(OutputLogSeverityLabel(entry.severity))
        .append("] [")
        .append(entry.channelLabel)
        .append("] ")
        .append(entry.message);
    if (entry.repeatCount > 1)
        text.append("\nOccurrences: ").append(std::to_string(entry.repeatCount));
    if (!entry.detail.empty())
        text.append("\n").append(entry.detail);
}

} // namespace

auto DispatchOutputLogIntents(OutputLogUiState& state, const OutputLogProjection& projection,
                              std::span<const OutputLogIntent> intents)
    -> Result<std::optional<std::string>> {
    OutputLogUiState next = state;
    std::optional<std::string> clipboard;
    for (const auto& intent : intents) {
        auto applied = std::visit(
            [&](const auto& typed) -> Result<void> {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, SetOutputLogChannelIntent>) {
                    if (!projection.HasChannel(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Output Log channel is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    next.activeChannelId = typed.stableId;
                } else if constexpr (std::is_same_v<T, SetOutputLogSeverityIntent>) {
                    if (!IsValidOutputLogSeverity(typed.severity)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Output Log severity is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.severities[static_cast<std::size_t>(typed.severity)] = typed.enabled;
                } else if constexpr (std::is_same_v<T, SetOutputLogCollapseIntent>) {
                    next.collapse = typed.collapse;
                } else if constexpr (std::is_same_v<T, SetOutputLogSearchIntent>) {
                    next.search = typed.search;
                } else if constexpr (std::is_same_v<T, SetOutputLogPausedIntent>) {
                    next.paused = typed.paused;
                    next.pauseAfterSequence =
                        typed.paused ? std::optional{projection.LatestSequence()} : std::nullopt;
                } else if constexpr (std::is_same_v<T, SetOutputLogAutoScrollIntent>) {
                    next.autoScroll = typed.autoScroll;
                } else if constexpr (std::is_same_v<T, ClearOutputLogIntent>) {
                    next.clearedThroughSequence = projection.LatestSequence();
                    next.selectedEntrySequence.reset();
                    next.openedEntrySequence.reset();
                    next.scroll = 0.0F;
                    next.detailScroll = 0.0F;
                } else if constexpr (std::is_same_v<T, SelectOutputLogEntryIntent>) {
                    std::optional<std::uint64_t> selected;
                    if (!typed.stableId.empty()) {
                        DUCT_TRY_ASSIGN(const auto sequence,
                                        projection.ResolveEntry(typed.stableId));
                        selected = sequence;
                    }
                    if (next.selectedEntrySequence != selected)
                        next.detailScroll = 0.0F;
                    next.selectedEntrySequence = selected;
                } else if constexpr (std::is_same_v<T, CopyOutputLogIntent>) {
                    const auto entries = projection.Model().entries;
                    if (typed.kind == OutputLogCopy::AllVisible) {
                        if (!entries.empty()) {
                            auto& text = clipboard.emplace();
                            for (const auto& entry : entries) {
                                if (!text.empty())
                                    text += "\n\n";
                                AppendFullEntry(text, entry);
                            }
                        }
                    } else {
                        const auto entry = std::ranges::find(entries, typed.stableId,
                                                             &OutputLogEntryModel::stableId);
                        if (entry == entries.end())
                            return Result<void>::Err(ErrorCode::FileNotFound,
                                                     "Output Log entry does not exist",
                                                     ErrorSubsystem::Editor);
                        auto& text = clipboard.emplace();
                        if (typed.kind == OutputLogCopy::Message)
                            text = entry->message;
                        else
                            AppendFullEntry(text, *entry);
                    }
                } else if constexpr (std::is_same_v<T, RequestOutputLogEntryActionIntent>) {
                    DUCT_TRY_ASSIGN(const auto sequence, projection.ResolveEntry(typed.stableId));
                    DUCT_TRY_ASSIGN(const auto action, projection.EntryAction(sequence));
                    if (typed.action == OutputLogEntryAction::None || typed.action != action) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Output Log entry action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    next.openedEntrySequence = sequence;
                } else if constexpr (std::is_same_v<T, SetOutputLogScrollIntent>) {
                    if (!std::isfinite(typed.offset) || typed.offset < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Output Log scroll offset is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    (typed.detail ? next.detailScroll : next.scroll) = typed.offset;
                }
                return Result<void>::Ok();
            },
            intent);
        DUCT_TRY(std::move(applied));
    }
    DUCT_TRY(ValidateOutputLogUiState(next));
    state = std::move(next);
    return Result<std::optional<std::string>>::Ok(std::move(clipboard));
}

} // namespace duct::editor
