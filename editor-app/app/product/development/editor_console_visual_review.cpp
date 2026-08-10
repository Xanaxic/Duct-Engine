#include "editor_console_visual_review.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace duct::editor {

namespace {

constexpr std::array kContexts{
    EditorConsoleContextModel{.stableId = "editor", .label = "Editor"},
    EditorConsoleContextModel{.stableId = "game", .label = "Game"},
    EditorConsoleContextModel{.stableId = "render", .label = "Render"},
};

constexpr std::size_t kMaximumTextLength = 1024;
constexpr std::size_t kMaximumTranscriptEntries = 64;

[[nodiscard]] auto IsKnownContext(std::string_view stableId) noexcept -> bool {
    return std::ranges::any_of(
        kContexts, [stableId](const auto& context) { return context.stableId == stableId; });
}

[[nodiscard]] auto ContextLabel(std::string_view stableId) noexcept -> std::string_view {
    const auto context =
        std::ranges::find(kContexts, stableId, &EditorConsoleContextModel::stableId);
    return context == kContexts.end() ? std::string_view{} : context->label;
}

[[nodiscard]] auto CommandResponse(std::string_view command) -> std::string {
    if (command == "help") {
        return "Commands: help, stats, reload.shaders, scene.entities";
    }
    if (command == "stats") {
        return "Frame 12482 | 60 FPS | 4.7 ms GPU | 2.1 GB";
    }
    if (command == "reload.shaders") {
        return "Shader packages reloaded: 18 succeeded, 0 failed";
    }
    if (command == "scene.entities") {
        return "Scene contains 42 entities (39 active, 3 disabled)";
    }
    return "Visual-review fixture accepted the command";
}

} // namespace

auto EditorConsoleVisualReview::Create() -> Result<EditorConsoleVisualReview> {
    EditorConsoleVisualReview review;
    review.transcript_ = {
        {.stableId = "console-review-1",
         .context = "Editor",
         .command = "help",
         .response = "Commands: help, stats, reload.shaders, scene.entities"},
        {.stableId = "console-review-2",
         .context = "Render",
         .command = "reload.shaders",
         .response = "Shader packages reloaded: 18 succeeded, 0 failed"},
        {.stableId = "console-review-3",
         .context = "Game",
         .command = "scene.entities",
         .response = "Scene contains 42 entities (39 active, 3 disabled)"},
        {.stableId = "console-review-4",
         .context = "Editor",
         .command = "stats",
         .response = "Frame 12482 | 60 FPS | 4.7 ms GPU | 2.1 GB"},
    };
    review.nextSequence_ = 5;
    DUCT_TRY(ValidateEditorConsoleModel(review.Model(review.BuildTranscriptModel())));
    return Result<EditorConsoleVisualReview>::Ok(std::move(review));
}

auto EditorConsoleVisualReview::BuildTranscriptModel() const
    -> std::vector<EditorConsoleTranscriptEntryModel> {
    std::vector<EditorConsoleTranscriptEntryModel> model;
    model.reserve(transcript_.size());
    for (const auto& entry : transcript_) {
        model.push_back({.stableId = entry.stableId,
                         .context = entry.context,
                         .command = entry.command,
                         .response = entry.response});
    }
    return model;
}

auto EditorConsoleVisualReview::Model(std::span<const EditorConsoleTranscriptEntryModel> transcript)
    const noexcept -> EditorConsoleModel {
    return {.contexts = kContexts,
            .transcript = transcript,
            .activeContextId = activeContextId_,
            .search = search_,
            .draft = draft_,
            .scroll = scroll_,
            .paused = paused_,
            .wrap = wrap_};
}

auto EditorConsoleVisualReview::Apply(std::span<const EditorConsoleIntent> intents)
    -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyOne(intent));
    }
    DUCT_TRY(ValidateEditorConsoleModel(next.Model(next.BuildTranscriptModel())));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto EditorConsoleVisualReview::ApplyOne(const EditorConsoleIntent& intent) -> Result<void> {
    return std::visit(
        [this](const auto& value) -> Result<void> {
            using Intent = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Intent, EditorSetConsoleContextIntent>) {
                if (!IsKnownContext(value.stableId)) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Console visual review received an unknown context",
                                             ErrorSubsystem::Editor);
                }
                activeContextId_ = value.stableId;
            } else if constexpr (std::is_same_v<Intent, EditorClearConsoleIntent>) {
                transcript_.clear();
                scroll_ = 0.0F;
            } else if constexpr (std::is_same_v<Intent, EditorSetConsolePausedIntent>) {
                paused_ = value.paused;
            } else if constexpr (std::is_same_v<Intent, EditorSetConsoleWrapIntent>) {
                wrap_ = value.wrap;
            } else if constexpr (std::is_same_v<Intent, EditorSetConsoleSearchIntent>) {
                if (value.search.size() > kMaximumTextLength) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Console visual-review search is too long",
                                             ErrorSubsystem::Editor);
                }
                search_ = value.search;
                scroll_ = 0.0F;
            } else if constexpr (std::is_same_v<Intent, EditorSetConsoleDraftIntent>) {
                if (value.draft.size() > kMaximumTextLength) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Console visual-review draft is too long",
                                             ErrorSubsystem::Editor);
                }
                draft_ = value.draft;
            } else if constexpr (std::is_same_v<Intent, EditorRequestConsoleHistoryIntent>) {
                if (value.direction != -1 && value.direction != 1) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Console history direction must be -1 or 1",
                                             ErrorSubsystem::Editor);
                }
                if (!transcript_.empty()) {
                    draft_ = value.direction < 0 ? transcript_.back().command : std::string{};
                }
            } else if constexpr (std::is_same_v<Intent, EditorRequestConsoleCompletionIntent>) {
                if (draft_.empty() || std::string_view{"help"}.starts_with(draft_)) {
                    draft_ = "help";
                } else if (std::string_view{"reload.shaders"}.starts_with(draft_)) {
                    draft_ = "reload.shaders";
                } else if (std::string_view{"scene.entities"}.starts_with(draft_)) {
                    draft_ = "scene.entities";
                } else if (std::string_view{"stats"}.starts_with(draft_)) {
                    draft_ = "stats";
                }
            } else if constexpr (std::is_same_v<Intent, EditorExecuteConsoleCommandIntent>) {
                DUCT_TRY(ExecuteDraft());
            } else if constexpr (std::is_same_v<Intent, EditorSetConsoleScrollIntent>) {
                if (!std::isfinite(value.offset) || value.offset < 0.0F) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Console visual-review scroll is invalid",
                                             ErrorSubsystem::Editor);
                }
                scroll_ = value.offset;
            }
            return Result<void>::Ok();
        },
        intent);
}

auto EditorConsoleVisualReview::ExecuteDraft() -> Result<void> {
    if (draft_.empty()) {
        return Result<void>::Ok();
    }
    const auto context = ContextLabel(activeContextId_);
    if (context.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Console visual review lost its active context",
                                 ErrorSubsystem::Editor);
    }
    if (transcript_.size() == kMaximumTranscriptEntries) {
        transcript_.erase(transcript_.begin());
    }
    transcript_.push_back({.stableId = "console-review-" + std::to_string(nextSequence_++),
                           .context = std::string(context),
                           .command = draft_,
                           .response = CommandResponse(draft_)});
    draft_.clear();
    scroll_ = 0.0F;
    return Result<void>::Ok();
}

} // namespace duct::editor
