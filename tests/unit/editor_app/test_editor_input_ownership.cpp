#include "editor-app/app/product/dispatch/editor_input_ownership.h"

#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_input_system.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <span>
#include <vector>

namespace {

using namespace duct;
using namespace duct::editor;
using namespace duct::editor_framework;

[[nodiscard]] auto Contains(std::span<const InputContext> contexts, InputContext value)
    -> bool {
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

TEST(EditorInputOwnership, IdleIncludesWorkspaceNotGizmo) {
    const auto contexts = ActiveInputContexts({});
    EXPECT_TRUE(Contains(contexts, InputContext::Panel));
    EXPECT_TRUE(Contains(contexts, InputContext::Workspace));
    EXPECT_TRUE(Contains(contexts, InputContext::Global));
    EXPECT_FALSE(Contains(contexts, InputContext::Gizmo));
    EXPECT_FALSE(Contains(contexts, InputContext::Viewport));
}

TEST(EditorInputOwnership, TextAndModalExcludeWorkspaceTools) {
    EXPECT_FALSE(Contains(ActiveInputContexts({.textInputActive = true}),
                          InputContext::Workspace));
    EXPECT_FALSE(Contains(ActiveInputContexts({}), InputContext::Gizmo));
    EXPECT_FALSE(
        Contains(ActiveInputContexts({.navigationCaptured = true, .modalOpen = true}),
                 InputContext::Viewport));
    EXPECT_FALSE(
        Contains(ActiveInputContexts({.navigationCaptured = true, .modalOpen = true}),
                 InputContext::Workspace));
}

TEST(EditorInputOwnership, PanePermissionActivatesGizmoOutsideNavigation) {
    EXPECT_TRUE(ResolveGizmoActivationAllowed({.paneAllowsActivation = true}));
    EXPECT_FALSE(ResolveGizmoActivationAllowed({.paneAllowsActivation = false}));
}

TEST(EditorInputOwnership, NavigationCaptureDeniesGizmoActivation) {
    EXPECT_FALSE(ResolveGizmoActivationAllowed(
        {.paneAllowsActivation = true, .navigationCaptured = true}));
    EXPECT_FALSE(ResolveGizmoActivationAllowed(
        {.paneAllowsActivation = false, .navigationCaptured = true}));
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
        return resolved.IsOk() ? std::move(resolved).Unwrap() : std::vector<ActionState>{};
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
        return resolved.IsOk() ? resolved.Unwrap() : TriggerEventResolution{};
    }
};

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

} // namespace
