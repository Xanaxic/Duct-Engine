#include "editor-app/app/product/diagnostics/editor_console_session.h"

#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <type_traits>
#include <utility>

namespace duct::editor {
namespace {

constexpr std::size_t kVisibleCandidates = 8;

auto Candidates(ConsoleUiState& ui, const ConsoleService& service,
                const ConsoleExecutionContext& context, bool presenting = false)
    -> ConsolePopupCandidates& {
    auto& cached = ui.popupCandidates;
    const bool sameInput =
        cached.mode == ui.popup && cached.scope == ui.scope && cached.draft == ui.draft;
    // An indexed input intent belongs to the list that was drawn. Observe source changes on
    // the next projection, not between drawing a candidate and accepting it.
    if (sameInput && !presenting)
        return cached;

    const bool reverse = ui.popup == ConsolePopupMode::Reverse;
    const auto* world = !reverse && context.domain ? context.domain->SceneWorld() : nullptr;
    const auto revision = world ? world->EntityHierarchyRevision() : 0;
    const auto document = world ? context.domain->SceneEdit().DocumentGeneration() : 0;
    const auto history = reverse ? service.History().size() : 0;
    if (sameInput && cached.world == world && cached.hierarchyRevision == revision &&
        cached.documentGeneration == document && cached.historySize == history)
        return cached;

    cached.mode = ui.popup;
    cached.scope = ui.scope;
    cached.draft = ui.draft;
    cached.world = world;
    cached.hierarchyRevision = revision;
    cached.documentGeneration = document;
    cached.historySize = history;
    ++cached.refreshCount;
    if (reverse) {
        cached.reverse = service.ReverseHistory(ui.draft);
    } else {
        const auto scope = static_cast<ConsoleScope>(ui.scope);
        cached.completion = service.Complete(ui.draft, scope, context);
        if (ui.draft.empty() && scope != ConsoleScope::All) {
            std::erase_if(cached.completion.items,
                          [scope](const auto& item) { return item.scope != scope; });
        }
    }
    const auto count = reverse ? cached.reverse.size() : cached.completion.items.size();
    ui.active = count == 0 ? 0 : (std::min)(ui.active, count - 1);
    ui.first = (std::min)(ui.first, count > kVisibleCandidates ? count - kVisibleCandidates : 0);
    return cached;
}

auto Badge(ConsoleCompletionKind kind) -> std::string_view {
    switch (kind) {
    case ConsoleCompletionKind::Command:
        return "CMD";
    case ConsoleCompletionKind::CVar:
        return "CVAR";
    case ConsoleCompletionKind::Argument:
        return "ARG";
    }
    return {};
}

void OpenPopup(ConsoleUiState& ui, ConsolePopupMode mode) {
    if (ui.popup != mode)
        ui.popupCandidates.mode = ConsolePopupMode::Closed;
    ui.popup = mode;
    ui.active = ui.first = 0;
    ui.popupNavigated = false;
}

void Dismiss(ConsoleUiState& ui) {
    if (ui.popup == ConsolePopupMode::Reverse)
        ui.draft = std::move(ui.reverseDraft);
    OpenPopup(ui, ConsolePopupMode::Closed);
}

void SetDraft(ConsoleUiState& ui, ConsoleService& service, const ConsoleExecutionContext& context,
              std::string draft, bool complete) {
    service.ResetHistoryWalk();
    ui.draft = std::move(draft);
    OpenPopup(ui, complete && !ui.draft.empty() ? ConsolePopupMode::Completion
                                                : ConsolePopupMode::Closed);
    if (ui.popup == ConsolePopupMode::Completion &&
        Candidates(ui, service, context).completion.items.empty())
        OpenPopup(ui, ConsolePopupMode::Closed);
}

void Follow(ConsoleUiState& ui) {
    ui.following = true;
    ui.scroll = 0;
}

void Clear(ConsoleUiState& ui, ConsoleService& service) {
    service.ClearTranscript();
    ui.selectedId = ui.horizontalRow = 0;
    ui.searchCollapsed.clear();
    ui.horizontalScroll = 0;
    Follow(ui);
}

void Run(ConsoleUiState& ui, ConsoleService& service, const ConsoleExecutionContext& context,
         std::string_view line) {
    const auto entries = service.Execute(line, context);
    ui.reverseDraft.clear();
    SetDraft(ui, service, context, {}, false);
    ui.focusInputRequested = true;
    if (entries.Empty()) {
        if (service.Transcript().empty())
            Clear(ui, service);
        return;
    }
    const auto conflicts = service.RelaxFiltersForEntries(
        entries, {static_cast<ConsoleScope>(ui.scope), ui.errorsOnly, ui.search});
    if (conflicts.scope)
        ui.scope = ConsolePaneScope::All;
    if (conflicts.errorsOnly)
        ui.errorsOnly = false;
    if (conflicts.search) {
        ui.search.clear();
        ui.searchCollapsed.clear();
    }
    if (conflicts.scope || conflicts.errorsOnly || conflicts.search)
        Follow(ui);
}

void Accept(ConsoleUiState& ui, ConsoleService& service, const ConsoleExecutionContext& context,
            std::size_t index, bool executeHistory = false) {
    if (ui.popup == ConsolePopupMode::Reverse) {
        const auto& matches = Candidates(ui, service, context).reverse;
        if (index >= matches.size())
            return;
        if (executeHistory)
            Run(ui, service, context, matches[index].line);
        else
            SetDraft(ui, service, context, matches[index].line, false);
        ui.reverseDraft.clear();
    } else if (ui.popup == ConsolePopupMode::Completion) {
        const auto& completion = Candidates(ui, service, context).completion;
        if (index >= completion.items.size())
            return;
        auto draft = ApplyCompletion(ui.draft, completion, index);
        const auto& item = completion.items[index];
        const bool needsArgument = !completion.isArgument &&
                                   item.kind == ConsoleCompletionKind::Command &&
                                   item.signatureOrValue.starts_with('<');
        if (needsArgument && completion.replaceEnd == ui.draft.size())
            draft += ' ';
        SetDraft(ui, service, context, std::move(draft), needsArgument);
    } else {
        return;
    }
    ui.focusInputRequested = true;
}

void MoveCandidate(ConsoleUiState& ui, int step, std::size_t count) {
    if (count <= 1)
        return;
    ui.active = step < 0 ? (ui.active == 0 ? count - 1 : ui.active - 1) : (ui.active + 1) % count;
    ui.popupNavigated = true;
    if (ui.active < ui.first)
        ui.first = ui.active;
    else if (ui.active >= ui.first + kVisibleCandidates)
        ui.first = ui.active + 1 - kVisibleCandidates;
}

void ApplyKey(ConsoleUiState& ui, ConsoleService& service, const ConsoleExecutionContext& context,
              ConsoleKey key) {
    switch (key) {
    case ConsoleKey::Reverse:
        if (ui.popup == ConsolePopupMode::Reverse) {
            MoveCandidate(ui, 1, Candidates(ui, service, context).reverse.size());
        } else {
            ui.reverseDraft = std::move(ui.draft);
            ui.draft.clear();
            OpenPopup(ui, ConsolePopupMode::Reverse);
            ui.focusInputRequested = true;
        }
        break;
    case ConsoleKey::Enter:
        if (ui.popup == ConsolePopupMode::Reverse)
            Accept(ui, service, context, ui.active, true);
        else if (ui.popup == ConsolePopupMode::Completion && ui.popupNavigated)
            Accept(ui, service, context, ui.active);
        else
            Run(ui, service, context, ui.draft);
        break;
    case ConsoleKey::Tab:
        if (ui.popup == ConsolePopupMode::Closed)
            OpenPopup(ui, ConsolePopupMode::Completion);
        else
            Accept(ui, service, context, ui.active);
        break;
    case ConsoleKey::Right:
        Accept(ui, service, context, ui.active);
        break;
    case ConsoleKey::Up:
    case ConsoleKey::Down: {
        const int step = key == ConsoleKey::Up ? -1 : 1;
        if (ui.popup == ConsolePopupMode::Closed) {
            if (auto line = service.WalkHistory(step, ui.draft)) {
                ui.draft = std::move(*line);
                ui.focusInputRequested = true;
            }
        } else {
            const auto& cached = Candidates(ui, service, context);
            const auto count = ui.popup == ConsolePopupMode::Reverse
                                   ? cached.reverse.size()
                                   : cached.completion.items.size();
            MoveCandidate(ui, step, count);
        }
        break;
    }
    case ConsoleKey::Escape:
        if (ui.popup == ConsolePopupMode::Closed)
            SetDraft(ui, service, context, {}, false);
        else
            Dismiss(ui);
        ui.focusInputRequested = true;
        break;
    }
}

void ApplyEntry(ConsoleUiState& ui, ConsoleService& service, const ConsoleExecutionContext& context,
                platform::Platform* platform, ConsoleEntryActionIntent action) {
    const auto entries = service.Transcript();
    const auto it = std::ranges::find(entries, action.id, &ConsoleTranscriptEntry::id);
    if (it == entries.end())
        return;
    switch (action.action) {
    case ConsoleRowAction::Run:
        Run(ui, service, context, it->command);
        return;
    case ConsoleRowAction::Suggest:
    case ConsoleRowAction::Fill:
        SetDraft(ui, service, context,
                 action.action == ConsoleRowAction::Suggest ? it->suggestedLine : it->command,
                 false);
        ui.focusInputRequested = true;
        return;
    case ConsoleRowAction::Fold:
        service.SetExpanded(action.id, action.foldExpanded);
        if (action.foldExpanded) {
            std::erase(ui.searchCollapsed, action.id);
        } else if (!ui.search.empty()) {
            ui.searchCollapsed.push_back(action.id);
        }
        return;
    default:
        break;
    }
    if (!platform)
        return;
    std::string clipboard;
    switch (action.action) {
    case ConsoleRowAction::CopyCommand:
        clipboard = it->command;
        break;
    case ConsoleRowAction::CopyOutput:
        clipboard = it->output;
        break;
    case ConsoleRowAction::CopyAll:
        clipboard = "> " + it->command + "\n" + it->output;
        if (!it->suggestedCommand.empty())
            clipboard += "\nDid you mean: " + it->suggestedCommand;
        break;
    default:
        return;
    }
    auto copied = platform->SetClipboardText(clipboard);
    if (copied.IsErr()) {
        log::WriteErrorAt(log::Level::Warn, {"Console"}, __FILE__, __LINE__,
                          std::move(copied).TakeError().WithContext("Copying Console record"));
        return;
    }
    ui.toast = "Copied";
    ui.toastSeconds = 1.2F;
}

} // namespace

auto ConsolePaneProjection::Build(ConsoleUiState& ui, const ConsoleService& service,
                                  const ConsoleExecutionContext& context) -> ConsoleModel {
    transcript_.clear();
    candidates_.clear();
    ghost_.clear();
    for (const auto& item : service.Transcript()) {
        transcript_.push_back({.id = item.id,
                               .command = item.command,
                               .output = item.output,
                               .time = item.time,
                               .suggestion = item.suggestedCommand,
                               .scope = static_cast<ConsolePaneScope>(item.scope),
                               .level = static_cast<ConsolePaneLevel>(item.level),
                               .durationMs = item.durationMs,
                               .expanded = item.expanded,
                               .searchCollapsed = std::ranges::find(ui.searchCollapsed, item.id) !=
                                                  ui.searchCollapsed.end()});
    }
    if (ui.popup == ConsolePopupMode::Completion) {
        auto& completion = Candidates(ui, service, context, true).completion;
        service.RefreshCompletionValues(completion, context);
        for (const auto& item : completion.items)
            candidates_.push_back({Badge(item.kind), item.name, item.signatureOrValue,
                                   item.description, item.matchIndices});
        if (ui.active < candidates_.size())
            ghost_ = ComputeGhostSuffix(ui.draft, completion, ui.active);
    } else if (ui.popup == ConsolePopupMode::Reverse) {
        for (const auto& match : Candidates(ui, service, context, true).reverse)
            candidates_.push_back({{}, match.line, {}, {}, match.matchIndices});
    }
    return {.transcript = transcript_,
            .candidates = candidates_,
            .scope = ui.scope,
            .search = ui.search,
            .draft = ui.draft,
            .ghost = ghost_,
            .toast = ui.toast,
            .toastSeconds = ui.toastSeconds,
            .scroll = ui.scroll,
            .horizontalScroll = ui.horizontalScroll,
            .selectedId = ui.selectedId,
            .horizontalRow = ui.horizontalRow,
            .popup = ui.popup,
            .popupActive = ui.active,
            .popupFirst = ui.first,
            .following = ui.following,
            .errorsOnly = ui.errorsOnly,
            .wrap = ui.wrap,
            .focusInputRequested = ui.focusInputRequested};
}

void ApplyConsoleIntents(ConsoleUiState& ui, ConsoleService& service,
                         const ConsoleExecutionContext& context, platform::Platform* platform,
                         std::span<const ConsoleIntent> intents) {
    for (const auto& intent : intents) {
        std::visit(
            [&]<typename T>(const T& value) {
                if constexpr (std::is_same_v<T, SetConsoleScopeIntent>) {
                    ui.scope = value.scope;
                    ui.errorsOnly = false;
                    if (ui.popup == ConsolePopupMode::Completion)
                        OpenPopup(ui, ui.popup);
                    Follow(ui);
                } else if constexpr (std::is_same_v<T, ClearConsoleIntent>) {
                    Clear(ui, service);
                } else if constexpr (std::is_same_v<T, ToggleConsoleErrorsIntent>) {
                    ui.errorsOnly = !ui.errorsOnly;
                    Follow(ui);
                } else if constexpr (std::is_same_v<T, SetConsoleWrapIntent>) {
                    ui.wrap = value.wrap;
                } else if constexpr (std::is_same_v<T, SetConsoleSearchIntent>) {
                    ui.search = value.search;
                    ui.searchCollapsed.clear();
                    Follow(ui);
                } else if constexpr (std::is_same_v<T, SetConsoleDraftIntent>) {
                    if (ui.popup == ConsolePopupMode::Reverse) {
                        ui.draft = value.draft;
                        OpenPopup(ui, ConsolePopupMode::Reverse);
                    } else {
                        SetDraft(ui, service, context, value.draft, true);
                    }
                } else if constexpr (std::is_same_v<T, ConsoleKeyIntent>) {
                    ApplyKey(ui, service, context, value.key);
                } else if constexpr (std::is_same_v<T, ExecuteConsoleCommandIntent>) {
                    Run(ui, service, context, value.command ? *value.command : ui.draft);
                } else if constexpr (std::is_same_v<T, SetConsoleScrollIntent>) {
                    ui.scroll = value.offset;
                    ui.following = value.following;
                } else if constexpr (std::is_same_v<T, SetConsoleHorizontalIntent>) {
                    ui.horizontalRow = value.id;
                    ui.horizontalScroll = value.offset;
                } else if constexpr (std::is_same_v<T, SelectConsoleEntryIntent>) {
                    ui.selectedId = value.id;
                } else if constexpr (std::is_same_v<T, ConsoleEntryActionIntent>) {
                    ApplyEntry(ui, service, context, platform, value);
                } else if constexpr (std::is_same_v<T, SelectConsoleCandidateIntent>) {
                    Accept(ui, service, context, value.index);
                } else if constexpr (std::is_same_v<T, ScrollConsoleCandidatesIntent>) {
                    ui.first = value.first;
                } else if constexpr (std::is_same_v<T, DismissConsolePopupIntent>) {
                    Dismiss(ui);
                } else if constexpr (std::is_same_v<T, AcknowledgeConsoleFocusIntent>) {
                    ui.focusPane = true;
                    ui.focusInputRequested = false;
                }
            },
            intent);
    }
}

} // namespace duct::editor
