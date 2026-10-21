#include "editor-app/app/product/dispatch/editor_input_ownership.h"

#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_input_system.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace {

using namespace duct;
using namespace duct::editor;
using namespace duct::editor_framework;

TEST(EditorInputOwnership, ProfilerFocusLeavesOnlyGlobalCommandsAndPreservesTextAndModalPriority) {
    EXPECT_EQ(ActiveInputContexts({.profilerFocused = true}), std::vector{InputContext::Global});
    EXPECT_EQ(ActiveInputContexts({.profilerFocused = true, .textInputActive = true}),
              std::vector{InputContext::TextEditing});
    EXPECT_EQ(ActiveInputContexts({.profilerFocused = true, .modalOpen = true}),
              std::vector{InputContext::Modal});
}

[[nodiscard]] auto Contains(std::span<const InputContext> contexts, InputContext value) -> bool {
    for (const auto context : contexts) {
        if (context == value) {
            return true;
        }
    }
    return false;
}

TEST(EditorInputOwnership, CaptureExcludesToolShortcutContext) {
    const auto contexts = ActiveInputContexts({.navigationCaptured = true});
    EXPECT_TRUE(Contains(contexts, InputContext::Viewport));
    EXPECT_FALSE(Contains(contexts, InputContext::Global));
    EXPECT_FALSE(Contains(contexts, InputContext::Gizmo));
    EXPECT_FALSE(Contains(contexts, InputContext::Panel));
}

TEST(EditorInputOwnership, PlayPointerCaptureOverridesTextButNeverModal) {
    EXPECT_EQ(ActiveInputContexts({.textInputActive = true, .playPointerCaptured = true}),
              (std::vector{InputContext::Viewport}));
    EXPECT_EQ(ActiveInputContexts(
                  {.textInputActive = true, .modalOpen = true, .playPointerCaptured = true}),
              (std::vector{InputContext::Modal}));
}

TEST(EditorInputOwnership, ImportTargetsAssetBrowserWhileFolderActionsRetainPanelRouting) {
    EXPECT_EQ(ResolveActionHandler("duct.action.file.import_asset"), ActionHandler::AssetBrowser);
    for (const auto action : {"duct.action.folder.create", "duct.action.edit.rename",
                              "duct.action.folder.open", "duct.action.folder.parent"})
        EXPECT_EQ(ResolveActionHandler(action), ActionHandler::Panel) << action;
    EXPECT_EQ(ResolveActionHandler("duct.action.interaction.cancel"), ActionHandler::Cancel);
    for (const auto action : {"duct.action.save", "duct.action.create.empty",
                              "duct.action.edit.delete", "duct.action.edit.select_all"})
        EXPECT_EQ(ResolveActionHandler(action), ActionHandler::Command) << action;
}

TEST(EditorInputOwnership, AcceptedFocusSurvivesHoverLayoutChangesAndWindowLoss) {
    InputSession focus;
    const platform::WindowId window{1, 1};
    const PaneStableKey assets{"assets"};
    const PaneStableKey hierarchy{"hierarchy"};
    const std::vector<FocusLocation> locations{
        {ViewportFocus{}, window}, {assets, window}, {hierarchy, window}};
    focus.InitializeWindowFocus(window);
    const std::array request{FocusRequest{assets, window}};
    focus.Publish(locations, request);
    EXPECT_TRUE(focus.Owns(assets, window));
    platform::Event event;
    event.windowId = window;
    event.type = platform::EventType::MouseMove;
    focus.ObserveWindowEvent(event);
    focus.Publish(locations, {});
    EXPECT_TRUE(focus.Owns(assets, window));
    event.type = platform::EventType::WindowFocus;
    event.data.windowFocus.gained = false;
    focus.ObserveWindowEvent(event);
    EXPECT_FALSE(focus.Target(window));
    event.data.windowFocus.gained = true;
    focus.ObserveWindowEvent(event);
    EXPECT_TRUE(focus.Owns(assets, window));
    EXPECT_FALSE(focus.Target({2, 1}));
}

TEST(EditorInputOwnership, ClosedFocusedTabFallsBackWithinItsGroupThenToViewport) {
    InputSession focus;
    const platform::WindowId window{1, 1};
    const PaneStableKey assets{"assets"};
    const PaneStableKey console{"console"};
    focus.InitializeWindowFocus(window);
    const std::array request{FocusRequest{assets, window}};
    focus.Publish({{ViewportFocus{}, window},
                   {assets, window, {assets, console}},
                   {console, window, {assets, console}, false}},
                  request);
    focus.Publish({{ViewportFocus{}, window}, {console, window, {console}}}, {});
    EXPECT_TRUE(focus.Owns(console, window));
    focus.Publish({{ViewportFocus{}, window}}, {});
    EXPECT_TRUE(focus.Owns(ViewportFocus{}, window));
    focus.Publish({}, {});
    EXPECT_FALSE(focus.Target(window));
}

TEST(EditorInputOwnership, HostTransferWaitsForRealWindowBindingAndFocus) {
    InputSession focus;
    const platform::WindowId main{1, 1}, floating{2, 1};
    const PaneStableKey assets{"assets"};
    focus.InitializeWindowFocus(main);
    const std::array request{FocusRequest{assets, main}};
    focus.Publish({{ViewportFocus{}, main}, {assets, main}}, request);
    focus.Publish({{ViewportFocus{}, main}, {assets, {}}}, {});
    EXPECT_TRUE(focus.Owns(ViewportFocus{}, main));
    EXPECT_FALSE(focus.Target(floating));
    focus.Publish({{ViewportFocus{}, main}, {assets, floating}}, {});
    EXPECT_FALSE(focus.Target(floating));
    platform::Event event;
    event.windowId = floating;
    event.type = platform::EventType::WindowFocus;
    event.data.windowFocus.gained = true;
    focus.ObserveWindowEvent(event);
    EXPECT_TRUE(focus.Owns(assets, floating));
    event.type = platform::EventType::WindowClose;
    focus.ObserveWindowEvent(event);
    EXPECT_FALSE(focus.Target(floating));
}

TEST(EditorInputOwnership, RejectedTargetAndFailedFrameCannotGrantInput) {
    InputSession focus;
    const platform::WindowId window{1, 1};
    const PaneStableKey assets{"assets"}, console{"console"};
    focus.InitializeWindowFocus(window);
    const std::array request{FocusRequest{assets, window}};
    const std::array rejected{FocusRequest{console, window}};
    const std::vector<FocusLocation> locations{{assets, window}, {console, window, {}, false}};
    focus.Publish(locations, request);
    focus.Publish(locations, rejected);
    EXPECT_TRUE(focus.Owns(assets, window));
    focus.Suspend();
    EXPECT_FALSE(focus.Target(window));
    focus.Publish(locations, {});
    EXPECT_TRUE(focus.Owns(assets, window));
}

TEST(EditorInputOwnership, IdleIncludesWorkspaceNotGizmo) {
    const auto contexts = ActiveInputContexts({});
    EXPECT_TRUE(Contains(contexts, InputContext::Panel));
    EXPECT_TRUE(Contains(contexts, InputContext::Workspace));
    EXPECT_TRUE(Contains(contexts, InputContext::Global));
    EXPECT_FALSE(Contains(contexts, InputContext::Gizmo));
    EXPECT_FALSE(Contains(contexts, InputContext::Viewport));
}

TEST(EditorInputOwnership, WindowLossSuspendsWorkspaceActionsAndConsumedEventsDoNotReplay) {
    InputSession focus;
    const platform::WindowId window{1, 1};
    focus.InitializeWindowFocus(window);
    focus.Publish({{ViewportFocus{}, window}}, {});
    EXPECT_TRUE(focus.AcceptsInput(window));
    EXPECT_TRUE(focus.ConsumeEvent(7));
    focus.Suspend();
    EXPECT_FALSE(focus.AcceptsInput(window));
    focus.Publish({{ViewportFocus{}, window}}, {});
    EXPECT_FALSE(focus.ConsumeEvent(7));
    EXPECT_FALSE(focus.ConsumeEvent(6));
    EXPECT_TRUE(focus.ConsumeEvent(8));
    platform::Event event;
    event.type = platform::EventType::WindowFocus;
    event.windowId = window;
    event.data.windowFocus.gained = false;
    focus.ObserveWindowEvent(event);
    EXPECT_FALSE(focus.AcceptsInput(window));
    focus.Publish({{ViewportFocus{}, window}}, {});
    EXPECT_FALSE(focus.AcceptsInput(window));
}

TEST(EditorInputOwnership, ClosingAnotherTabPreservesFocusAndAcceptedActivationTransfersIt) {
    InputSession focus;
    const platform::WindowId window{1, 1};
    const PaneStableKey assets{"assets"}, console{"console"}, output{"output"};
    focus.InitializeWindowFocus(window);
    const std::array request{FocusRequest{assets, window}};
    focus.Publish({{assets, window, {assets, console, output}},
                   {console, window, {assets, console, output}, false},
                   {output, window, {assets, console, output}, false}},
                  request);
    focus.Publish(
        {{assets, window, {assets, console}}, {console, window, {assets, console}, false}}, {});
    EXPECT_TRUE(focus.Owns(assets, window));
    const std::array activate{FocusRequest{console, window}};
    focus.Publish(
        {{assets, window, {assets, console}, false}, {console, window, {assets, console}}},
        activate);
    EXPECT_TRUE(focus.Owns(console, window));
}

TEST(EditorInputOwnership, TextAndModalExcludeWorkspaceTools) {
    EXPECT_FALSE(Contains(ActiveInputContexts({.textInputActive = true}), InputContext::Workspace));
    EXPECT_FALSE(Contains(ActiveInputContexts({}), InputContext::Gizmo));
    EXPECT_FALSE(Contains(ActiveInputContexts({.navigationCaptured = true, .modalOpen = true}),
                          InputContext::Viewport));
    EXPECT_FALSE(Contains(ActiveInputContexts({.navigationCaptured = true, .modalOpen = true}),
                          InputContext::Workspace));
}

TEST(EditorInputOwnership, PanePermissionActivatesGizmoOutsideNavigation) {
    EXPECT_TRUE(ResolveGizmoActivationAllowed({.paneAllowsActivation = true}));
    EXPECT_FALSE(ResolveGizmoActivationAllowed({.paneAllowsActivation = false}));
}

TEST(EditorInputOwnership, NavigationCaptureDeniesGizmoActivation) {
    EXPECT_FALSE(
        ResolveGizmoActivationAllowed({.paneAllowsActivation = true, .navigationCaptured = true}));
    EXPECT_FALSE(
        ResolveGizmoActivationAllowed({.paneAllowsActivation = false, .navigationCaptured = true}));
}

void Feed(platform::Input& input, bool rmbDown, platform::KeyCode key) {
    input.BeginFrame();
    if (rmbDown) {
        platform::Event ev;
        ev.type = platform::EventType::MouseButtonDown;
        ev.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
        input.ApplyEvent(ev);
    }
    platform::Event keyEv;
    keyEv.type = platform::EventType::KeyDown;
    keyEv.data.key.key = static_cast<std::int32_t>(key);
    input.ApplyEvent(keyEv);
}

struct ActionProbe {
    ActionRegistry actions;
    BindingRegistry bindings;
    InputSystem inputSystem;
    ActionId select{};
    ActionId translate{};
    ActionId rotate{};
    ActionId scale{};
    ActionId forward{};
    ActionId up{};
    ActionId down{};

    ActionProbe() : bindings(actions), inputSystem(actions, bindings) {
        EXPECT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
        select = actions.Find("duct.action.tool.select").Unwrap();
        translate = actions.Find("duct.action.tool.translate").Unwrap();
        rotate = actions.Find("duct.action.tool.rotate").Unwrap();
        scale = actions.Find("duct.action.tool.scale").Unwrap();
        forward = actions.Find("duct.action.viewport.move_forward").Unwrap();
        up = actions.Find("duct.action.viewport.move_up").Unwrap();
        down = actions.Find("duct.action.viewport.move_down").Unwrap();
    }

    [[nodiscard]] auto Resolve(const platform::Input& input, const InputOwnershipFacts& facts,
                               bool hovered = true) -> std::vector<ActionState> {
        const auto contexts = ActiveInputContexts(facts);
        auto resolved = inputSystem.ResolveFrame({
            .input = input,
            .activeContexts = contexts,
            .viewportHovered = hovered,
            .imguiWantsTextInput = facts.textInputActive,
        });
        EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
        return std::move(resolved).UnwrapOr(std::vector<ActionState>{});
    }

    [[nodiscard]] auto ResolveTrigger(platform::KeyCode key, const InputOwnershipFacts& facts)
        -> TriggerEventResolution {
        platform::Event event;
        event.type = platform::EventType::KeyDown;
        event.data.key.key = static_cast<std::int32_t>(key);
        const auto contexts = ActiveInputContexts(facts);
        auto resolved =
            inputSystem.ResolveTriggerEvent({.event = event, .activeContexts = contexts});
        EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
        return std::move(resolved).UnwrapOr(TriggerEventResolution{});
    }
};

TEST(EditorInputOwnership, ViewportCreationChordDoesNotResolveAssetFolderAction) {
    ActionProbe probe;
    platform::Event event;
    event.type = platform::EventType::KeyDown;
    event.data.key = {.key = static_cast<std::int32_t>(platform::KeyCode::N),
                      .modifiers = platform::KeyModifier::Ctrl | platform::KeyModifier::Shift};
    for (const bool viewportFocused : {true, false}) {
        const auto contexts = ActiveInputContexts({.viewportFocused = viewportFocused});
        auto resolved =
            probe.inputSystem.ResolveTriggerEvent({.event = event, .activeContexts = contexts});
        ASSERT_TRUE(resolved.IsOk());
        ASSERT_TRUE(resolved.Unwrap().pressedAction);
        const auto action = probe.actions.Get(*resolved.Unwrap().pressedAction);
        ASSERT_TRUE(action.IsOk());
        EXPECT_EQ(action.Unwrap().stableName,
                  viewportFocused ? "duct.action.create.empty" : "duct.action.folder.create");
    }
    EXPECT_EQ(ActiveInputContexts({.textInputActive = true, .viewportFocused = true}),
              std::vector{InputContext::TextEditing});
    EXPECT_EQ(ActiveInputContexts({.modalOpen = true, .viewportFocused = true}),
              std::vector{InputContext::Modal});
    EXPECT_EQ(ActiveInputContexts({.navigationCaptured = true, .viewportFocused = true}),
              std::vector{InputContext::Viewport});
}

[[nodiscard]] auto Held(const std::vector<ActionState>& states, ActionId id) -> bool {
    for (const auto& state : states) {
        if (state.action == id && state.held) {
            return true;
        }
    }
    return false;
}

TEST(EditorInputOwnership, IdleSwitchesToolsWithoutNavigating) {
    ActionProbe probe;
    const InputOwnershipFacts idle{};

    EXPECT_EQ(probe.ResolveTrigger(platform::KeyCode::W, idle).pressedAction, probe.translate);
    EXPECT_EQ(probe.ResolveTrigger(platform::KeyCode::E, idle).pressedAction, probe.rotate);
    EXPECT_EQ(probe.ResolveTrigger(platform::KeyCode::Q, idle).pressedAction, probe.select);
    EXPECT_EQ(probe.ResolveTrigger(platform::KeyCode::R, idle).pressedAction, probe.scale);
}

TEST(EditorInputOwnership, RmbCaptureNavigatesWithoutSwitchingTools) {
    ActionProbe probe;
    const InputOwnershipFacts captured{.navigationCaptured = true};

    platform::Input w;
    Feed(w, true, platform::KeyCode::W);
    auto wStates = probe.Resolve(w, captured);
    EXPECT_TRUE(Held(wStates, probe.forward));
    EXPECT_FALSE(probe.ResolveTrigger(platform::KeyCode::W, captured).claimed);

    platform::Input e;
    Feed(e, true, platform::KeyCode::E);
    auto eStates = probe.Resolve(e, captured);
    EXPECT_TRUE(Held(eStates, probe.up));
    EXPECT_FALSE(probe.ResolveTrigger(platform::KeyCode::E, captured).claimed);

    platform::Input q;
    Feed(q, true, platform::KeyCode::Q);
    auto qStates = probe.Resolve(q, captured);
    EXPECT_TRUE(Held(qStates, probe.down));
    EXPECT_FALSE(probe.ResolveTrigger(platform::KeyCode::Q, captured).claimed);

    platform::Input r;
    Feed(r, true, platform::KeyCode::R);
    (void)probe.Resolve(r, captured);
    EXPECT_FALSE(probe.ResolveTrigger(platform::KeyCode::R, captured).claimed);
}

TEST(EditorInputOwnership, TextAndModalDoNotSwitchTools) {
    ActionProbe probe;

    EXPECT_FALSE(probe.ResolveTrigger(platform::KeyCode::W, {.textInputActive = true}).claimed);
    EXPECT_TRUE(probe.ResolveTrigger(platform::KeyCode::W, {}).claimed);
    EXPECT_FALSE(probe.ResolveTrigger(platform::KeyCode::W, {.modalOpen = true}).claimed);
    EXPECT_TRUE(probe.ResolveTrigger(platform::KeyCode::Q, {}).claimed);
}

TEST(EditorInputOwnership, TextCaptureExcludesWorkspaceSelectAllTrigger) {
    ActionProbe probe;
    platform::Event event;
    event.type = platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(platform::KeyCode::A);
    event.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl;
    const auto contexts = ActiveInputContexts({.textInputActive = true});
    const auto result =
        probe.inputSystem.ResolveTriggerEvent({.event = event, .activeContexts = contexts});
    ASSERT_TRUE(result.IsOk());
    EXPECT_FALSE(result.Unwrap().pressedAction.has_value());
    EXPECT_FALSE(result.Unwrap().claimed);
}

TEST(EditorInputOwnership, ClipboardBindingsAreDistinctWorkspaceCommandsAndShareDeleteOwnership) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    const auto registered = RegisterBuiltinActionsAndBindings(actions, bindings);
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    const std::array<std::pair<std::string_view, platform::KeyCode>, 4> expected{
        {{kCopyAction, platform::KeyCode::C},
         {kCutAction, platform::KeyCode::X},
         {kPasteAction, platform::KeyCode::V},
         {kDuplicateAction, platform::KeyCode::D}}};
    for (const auto& [action, key] : expected) {
        const auto chord = bindings.FindChord(action).Unwrap();
        ASSERT_TRUE(chord);
        EXPECT_EQ(chord->key, key);
        EXPECT_EQ(chord->modifiers, ModifierFlag::Ctrl);
        EXPECT_EQ(ResolveActionHandler(action), ActionHandler::Command);
        EXPECT_TRUE(IsSceneSelectionAction(action));
    }
    EXPECT_TRUE(IsSceneSelectionAction("duct.action.edit.delete"));
    EXPECT_FALSE(IsSceneSelectionAction(kRenameAction));
    EXPECT_FALSE(IsSceneSelectionAction(kImportAssetAction));
    const auto textContexts = ActiveInputContexts({.textInputActive = true});
    EXPECT_FALSE(Contains(textContexts, InputContext::Workspace));
}

} // namespace
