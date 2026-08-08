#include "editor_output_log_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <cmath>
#include <type_traits>
#include <utility>

namespace duct::editor {

auto DispatchEditorOutputLogIntents(EditorOutputLogUiState& state,
                                    const EditorOutputLogProjection& projection,
                                    std::span<const EditorOutputLogIntent> intents)
    -> Result<void> {
    EditorOutputLogUiState next = state;
    for (const auto& intent : intents) {
        auto applied = std::visit(
            [&](const auto& typed) -> Result<void> {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, EditorSetOutputLogChannelIntent>) {
                    if (!projection.HasChannel(typed.stableId)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Output Log channel is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    next.activeChannelId = typed.stableId;
                } else if constexpr (std::is_same_v<T, EditorSetOutputLogSeverityIntent>) {
                    if (typed.severity.has_value() &&
                        !IsValidEditorOutputLogSeverity(*typed.severity)) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Output Log severity is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.severity = typed.severity;
                } else if constexpr (std::is_same_v<T, EditorSetOutputLogSearchIntent>) {
                    next.search = typed.search;
                } else if constexpr (std::is_same_v<T, EditorSetOutputLogPausedIntent>) {
                    next.paused = typed.paused;
                    next.pauseAfterSequence =
                        typed.paused ? std::optional{projection.LatestSequence()} : std::nullopt;
                } else if constexpr (std::is_same_v<T, EditorSetOutputLogAutoScrollIntent>) {
                    next.autoScroll = typed.autoScroll;
                } else if constexpr (std::is_same_v<T, EditorClearOutputLogIntent>) {
                    next.clearedThroughSequence = projection.LatestSequence();
                    next.expandedEntrySequence.reset();
                    next.openedEntrySequence.reset();
                    next.scroll = 0.0F;
                } else if constexpr (std::is_same_v<T, EditorToggleOutputLogEntryIntent>) {
                    DUCT_TRY_ASSIGN(const auto sequence, projection.ResolveEntry(typed.stableId));
                    DUCT_TRY_ASSIGN(const auto action, projection.EntryAction(sequence));
                    if (action != EditorOutputLogEntryAction::OpenSource) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Output Log entry has no expandable source",
                                                 ErrorSubsystem::Editor);
                    }
                    next.expandedEntrySequence = next.expandedEntrySequence == sequence
                                                     ? std::optional<std::uint64_t>{}
                                                     : std::optional<std::uint64_t>{sequence};
                } else if constexpr (std::is_same_v<T, EditorRequestOutputLogEntryActionIntent>) {
                    DUCT_TRY_ASSIGN(const auto sequence, projection.ResolveEntry(typed.stableId));
                    DUCT_TRY_ASSIGN(const auto action, projection.EntryAction(sequence));
                    if (typed.action == EditorOutputLogEntryAction::None ||
                        typed.action != action) {
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Output Log entry action is unavailable",
                                                 ErrorSubsystem::Editor);
                    }
                    next.openedEntrySequence = sequence;
                } else if constexpr (std::is_same_v<T, EditorSetOutputLogScrollIntent>) {
                    if (!std::isfinite(typed.offset) || typed.offset < 0.0F) {
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Output Log scroll offset is invalid",
                                                 ErrorSubsystem::Editor);
                    }
                    next.scroll = typed.offset;
                }
                return Result<void>::Ok();
            },
            intent);
        if (applied.IsErr()) {
            return applied;
        }
    }
    DUCT_TRY(ValidateEditorOutputLogUiState(next));
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
