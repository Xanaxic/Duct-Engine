#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/editor_product_settings.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"

#include <algorithm>
#include <utility>

namespace duct::editor {

auto IsSceneSelectionAction(std::string_view action) noexcept -> bool {
    return action == editor_framework::kDeleteAction || action == editor_framework::kCopyAction ||
           action == editor_framework::kCutAction || action == editor_framework::kPasteAction ||
           action == editor_framework::kDuplicateAction;
}

auto ResolveActionHandler(std::string_view action) noexcept -> ActionHandler {
    if (action == kReleaseGameInputAction || action == kStartPlaySessionAction ||
        action == kStartSimulateSessionAction)
        return ActionHandler::PlayInput;
    if (action == kOpenPreferencesAction)
        return ActionHandler::Preferences;
    if (action == editor_framework::kImportAssetAction)
        return ActionHandler::AssetBrowser;
    if (action == editor_framework::kCancelInteractionAction)
        return ActionHandler::Cancel;
    if (action == "duct.action.folder.create" || action == editor_framework::kRenameAction ||
        action == "duct.action.folder.open" || action == "duct.action.folder.parent")
        return ActionHandler::Panel;
    return ActionHandler::Command;
}

void InputSession::Remember(platform::WindowId window, FocusTarget target) {
    auto found = std::ranges::find(remembered_, window, &WindowFocus::window);
    if (found == remembered_.end()) {
        remembered_.push_back({window, std::move(target)});
    } else {
        found->target = std::move(target);
    }
}

void InputSession::Publish(std::vector<FocusLocation> locations,
                           std::span<const FocusRequest> requests) {
    // Preserve identity through host transfer before finding a fallback in the old host.
    std::vector<FocusRequest> transfers;
    for (auto& focus : remembered_) {
        if (!focus.target)
            continue;
        auto same = std::ranges::find(locations, *focus.target, &FocusLocation::target);
        if (same != locations.end() && same->active && same->window != focus.window) {
            transfers.push_back({same->target, same->window});
        }
        if (same != locations.end() && same->active && same->window == focus.window)
            continue;
        const auto previous = std::ranges::find(locations_, *focus.target, &FocusLocation::target);
        std::optional<FocusTarget> replacement;
        if (previous != locations_.end()) {
            for (const auto& candidate : locations) {
                const auto* pane = std::get_if<PaneStableKey>(&candidate.target);
                if (candidate.window == focus.window && candidate.active && pane &&
                    std::ranges::find(previous->tabs, *pane) != previous->tabs.end()) {
                    replacement = candidate.target;
                    break;
                }
            }
        }
        if (!replacement) {
            for (const auto& candidate : locations) {
                if (candidate.window == focus.window && candidate.active &&
                    std::holds_alternative<ViewportFocus>(candidate.target)) {
                    replacement = candidate.target;
                    break;
                }
            }
        }
        focus.target = std::move(replacement);
    }
    locations_ = std::move(locations);
    for (const auto& transfer : transfers)
        Remember(transfer.window, transfer.target);
    for (const auto& request : requests) {
        const auto location = std::ranges::find(locations_, request.target, &FocusLocation::target);
        if (location != locations_.end() && location->active && location->window == request.window)
            Remember(request.window, request.target);
    }
    std::erase_if(remembered_, [&](const auto& focus) {
        return std::ranges::none_of(
            locations_, [&](const auto& location) { return location.window == focus.window; });
    });
    ready_ = true;
}

void InputSession::InitializeWindowFocus(platform::WindowId window) {
    if (!initializedWindowFocus_) {
        activeWindow_ = window;
        initializedWindowFocus_ = true;
    }
}

void InputSession::ObserveWindowEvent(const platform::Event& event) {
    using ET = platform::EventType;
    if (event.type == ET::Quit) {
        locations_.clear();
        remembered_.clear();
        activeWindow_ = {};
        ready_ = false;
    } else if (event.type == ET::WindowFocus) {
        initializedWindowFocus_ = true;
        if (event.data.windowFocus.gained)
            activeWindow_ = event.windowId;
        else if (event.windowId == activeWindow_)
            activeWindow_ = {};
    } else if (event.type == ET::WindowClose || event.type == ET::WindowMinimized) {
        if (event.windowId == activeWindow_)
            activeWindow_ = {};
        if (event.type == ET::WindowClose) {
            std::erase_if(remembered_,
                          [&](const auto& focus) { return focus.window == event.windowId; });
            std::erase_if(locations_,
                          [&](const auto& location) { return location.window == event.windowId; });
        }
    } else if (event.type == ET::MouseButtonDown && event.windowId.IsValid()) {
        activeWindow_ = event.windowId;
    }
}

void InputSession::Suspend() noexcept {
    ready_ = false;
}

auto InputSession::ConsumeEvent(std::uint64_t sequence) noexcept -> bool {
    if (sequence <= lastConsumedSequence_)
        return false;
    lastConsumedSequence_ = sequence;
    return true;
}

auto InputSession::AcceptsInput(platform::WindowId window) const noexcept -> bool {
    return ready_ && window.IsValid() && window == activeWindow_;
}

auto InputSession::Target(platform::WindowId window) const -> std::optional<FocusTarget> {
    if (!AcceptsInput(window))
        return std::nullopt;
    const auto found = std::ranges::find(remembered_, window, &WindowFocus::window);
    return found == remembered_.end() ? std::nullopt : found->target;
}

auto InputSession::Owns(const FocusTarget& target, platform::WindowId window) const -> bool {
    return Target(window) == target;
}

auto InputSession::FocusedPane(platform::WindowId window) const -> std::optional<PaneStableKey> {
    const auto target = Target(window);
    if (target) {
        if (const auto* pane = std::get_if<PaneStableKey>(&*target))
            return *pane;
    }
    return std::nullopt;
}

auto ActiveInputContexts(const InputOwnershipFacts& facts)
    -> std::vector<editor_framework::InputContext> {
    using Ctx = editor_framework::InputContext;

    if (facts.modalOpen) {
        return {Ctx::Modal};
    }
    if (facts.playPointerCaptured) {
        return {Ctx::Viewport};
    }
    if (facts.textInputActive) {
        return {Ctx::TextEditing};
    }
    if (facts.navigationCaptured) {
        return {Ctx::Viewport};
    }
    if (facts.profilerFocused)
        return {Ctx::Global};
    if (facts.viewportFocused)
        return {Ctx::Workspace, Ctx::Global};
    return {Ctx::Panel, Ctx::Workspace, Ctx::Global};
}

auto ResolveGizmoActivationAllowed(const GizmoActivationFacts& facts) noexcept -> bool {
    return facts.paneAllowsActivation && !facts.navigationCaptured;
}

} // namespace duct::editor
