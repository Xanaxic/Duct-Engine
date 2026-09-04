#include "editor_output_log_projector.h"

#include "engine/core/error/error_code.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>

namespace duct::editor {

namespace {

constexpr std::string_view kOutputLogEntryPrefix = "output:/entry/";

[[nodiscard]] auto IsChannelId(std::string_view value) noexcept -> bool {
    return value == kEditorOutputAllChannelsId || value.starts_with("output:/channel/");
}

[[nodiscard]] auto ParseEntrySequence(std::string_view stableId) noexcept
    -> std::optional<std::uint64_t> {
    if (!stableId.starts_with(kOutputLogEntryPrefix) ||
        stableId.size() == kOutputLogEntryPrefix.size()) {
        return std::nullopt;
    }
    std::uint64_t sequence = 0;
    for (const char character : stableId.substr(kOutputLogEntryPrefix.size())) {
        if (character < '0' || character > '9') {
            return std::nullopt;
        }
        sequence = sequence * 10U + static_cast<std::uint64_t>(character - '0');
    }
    return sequence;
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

auto EditorOutputLogProjection::Model() const noexcept -> const EditorOutputLogModel& {
    return model_;
}
auto EditorOutputLogProjection::LatestSequence() const noexcept -> std::uint64_t {
    return latestSequence_;
}
auto EditorOutputLogProjection::HasChannel(std::string_view stableId) const noexcept -> bool {
    return std::ranges::any_of(
        channels_, [stableId](const auto& channel) { return channel.stableId == stableId; });
}
auto EditorOutputLogProjection::ResolveEntry(std::string_view stableId) const
    -> Result<std::uint64_t> {
    const auto entry = std::ranges::find(entries_, stableId, &EditorOutputLogEntryModel::stableId);
    const auto sequence = ParseEntrySequence(stableId);
    if (entry == entries_.end() || !sequence.has_value()) {
        return Result<std::uint64_t>::Err(
            ErrorCode::FileNotFound, "Output Log entry does not exist", ErrorSubsystem::Editor);
    }
    return Result<std::uint64_t>::Ok(*sequence);
}
auto EditorOutputLogProjection::EntryAction(std::uint64_t sequence) const
    -> Result<EditorOutputLogEntryAction> {
    const auto entry = std::ranges::find_if(entries_, [sequence](const auto& candidate) {
        const auto parsed = ParseEntrySequence(candidate.stableId);
        return parsed.has_value() && *parsed == sequence;
    });
    if (entry == entries_.end()) {
        return Result<EditorOutputLogEntryAction>::Err(
            ErrorCode::FileNotFound, "Output Log entry does not exist", ErrorSubsystem::Editor);
    }
    return Result<EditorOutputLogEntryAction>::Ok(entry->action);
}

} // namespace duct::editor
