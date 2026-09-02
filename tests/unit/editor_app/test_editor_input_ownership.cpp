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

[[nodiscard]] auto Contains(std::span<const EditorInputContext> contexts, EditorInputContext value)
    -> bool {
    for (const auto context : contexts) {
        if (context == value) {
            return true;
        }
    }
    return false;
}

TEST(EditorInputOwnership, CaptureExcludesToolShortcutContext) {
    const auto contexts = ActiveEditorInputContexts({.navigationCaptured = true});
    EXPECT_TRUE(Contains(contexts, EditorInputContext::Viewport));
    EXPECT_TRUE(Contains(contexts, EditorInputContext::Global));
    EXPECT_FALSE(Contains(contexts, EditorInputContext::Gizmo));
    EXPECT_FALSE(Contains(contexts, EditorInputContext::Panel));
}

TEST(EditorInputOwnership, ViewportKeyboardOwnerIncludesGizmo) {
    const auto contexts = ActiveEditorInputContexts({.viewportImageFocused = true});
    EXPECT_TRUE(Contains(contexts, EditorInputContext::Gizmo));
    EXPECT_TRUE(Contains(contexts, EditorInputContext::Viewport));
}

TEST(EditorInputOwnership, TextAndOtherPaneAndModalExcludeGizmo) {
    EXPECT_FALSE(Contains(ActiveEditorInputContexts({.viewportImageFocused = true,
                                                     .textInputActive = true}),
                          EditorInputContext::Gizmo));
    EXPECT_FALSE(Contains(ActiveEditorInputContexts({}), EditorInputContext::Gizmo));
    EXPECT_FALSE(Contains(ActiveEditorInputContexts({.navigationCaptured = true, .modalOpen = true}),
                          EditorInputContext::Viewport));
    EXPECT_FALSE(Contains(ActiveEditorInputContexts({.navigationCaptured = true, .modalOpen = true}),
                          EditorInputContext::Gizmo));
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
    EditorActionRegistry actions;
    EditorBindingRegistry bindings;
    EditorInputSystem inputSystem;
    EditorActionId select{};
    EditorActionId translate{};
    EditorActionId rotate{};
    EditorActionId scale{};
    EditorActionId forward{};
    EditorActionId up{};
    EditorActionId down{};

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

    [[nodiscard]] auto Resolve(const platform::Input& input, const EditorInputOwnershipFacts& facts,
                               bool hovered = true) -> std::vector<EditorActionState> {
        const auto contexts = ActiveEditorInputContexts(facts);
        auto resolved = inputSystem.ResolveFrame({
            .input = input,
            .activeContexts = contexts,
            .viewportHovered = hovered,
            .imguiWantsTextInput = facts.textInputActive,
        });
        EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
        return resolved.IsOk() ? std::move(resolved).Unwrap() : std::vector<EditorActionState>{};
    }
};

[[nodiscard]] auto Pressed(const std::vector<EditorActionState>& states, EditorActionId id) -> bool {
    for (const auto& state : states) {
        if (state.action == id && state.pressed) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto Held(const std::vector<EditorActionState>& states, EditorActionId id) -> bool {
    for (const auto& state : states) {
        if (state.action == id && state.held) {
            return true;
        }
    }
    return false;
}

TEST(EditorInputOwnership, ViewportFocusedSwitchesToolsWithoutNavigating) {
    ActionProbe probe;
    const EditorInputOwnershipFacts focused{.viewportImageFocused = true};

    platform::Input w;
    Feed(w, false, platform::KeyCode::W);
    auto wStates = probe.Resolve(w, focused);
    EXPECT_TRUE(Pressed(wStates, probe.translate));
    EXPECT_FALSE(Held(wStates, probe.forward));

    platform::Input e;
    Feed(e, false, platform::KeyCode::E);
    auto eStates = probe.Resolve(e, focused);
    EXPECT_TRUE(Pressed(eStates, probe.rotate));
    EXPECT_FALSE(Held(eStates, probe.up));

    platform::Input q;
    Feed(q, false, platform::KeyCode::Q);
    auto qStates = probe.Resolve(q, focused);
    EXPECT_TRUE(Pressed(qStates, probe.select));
    EXPECT_FALSE(Held(qStates, probe.down));

    platform::Input r;
    Feed(r, false, platform::KeyCode::R);
    auto rStates = probe.Resolve(r, focused);
    EXPECT_TRUE(Pressed(rStates, probe.scale));
}

TEST(EditorInputOwnership, RmbCaptureNavigatesWithoutSwitchingTools) {
    ActionProbe probe;
    const EditorInputOwnershipFacts captured{.navigationCaptured = true,
                                             .viewportImageFocused = true};

    platform::Input w;
    Feed(w, true, platform::KeyCode::W);
    auto wStates = probe.Resolve(w, captured);
    EXPECT_TRUE(Held(wStates, probe.forward));
    EXPECT_FALSE(Pressed(wStates, probe.translate));

    platform::Input e;
    Feed(e, true, platform::KeyCode::E);
    auto eStates = probe.Resolve(e, captured);
    EXPECT_TRUE(Held(eStates, probe.up));
    EXPECT_FALSE(Pressed(eStates, probe.rotate));

    platform::Input q;
    Feed(q, true, platform::KeyCode::Q);
    auto qStates = probe.Resolve(q, captured);
    EXPECT_TRUE(Held(qStates, probe.down));
    EXPECT_FALSE(Pressed(qStates, probe.select));

    platform::Input r;
    Feed(r, true, platform::KeyCode::R);
    auto rStates = probe.Resolve(r, captured);
    EXPECT_FALSE(Pressed(rStates, probe.scale));
}

TEST(EditorInputOwnership, TextHierarchyAndModalDoNotSwitchTools) {
    ActionProbe probe;

    platform::Input w;
    Feed(w, false, platform::KeyCode::W);
    EXPECT_FALSE(Pressed(probe.Resolve(w, {.viewportImageFocused = true, .textInputActive = true}),
                         probe.translate));
    EXPECT_FALSE(Pressed(probe.Resolve(w, {}), probe.translate));
    EXPECT_FALSE(Pressed(probe.Resolve(w, {.viewportImageFocused = true, .modalOpen = true}),
                         probe.translate));

    platform::Input q;
    Feed(q, false, platform::KeyCode::Q);
    EXPECT_FALSE(Pressed(probe.Resolve(q, {}), probe.select));
}

} // namespace
