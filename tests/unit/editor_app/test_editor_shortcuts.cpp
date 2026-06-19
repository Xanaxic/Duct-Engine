#include "editor-app/app/editor_shortcuts.h"

#include "engine/platform/event.h"
#include "engine/platform/input.h"

#include <gtest/gtest.h>

#include <cstdint>

namespace {

constexpr std::uint16_t kCtrl = 0x0040;

[[nodiscard]] auto MakeKeyDown(duct::platform::KeyCode key, bool repeat = false)
    -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(key);
    event.data.key.mods = kCtrl;
    event.data.key.repeat = repeat;
    return event;
}

TEST(EditorShortcuts, WantCaptureKeyboardConsumesWithoutAction) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Z), true, true, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, RepeatUndoIsConsumedWithoutDrainingStack) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Z, true), false, true, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, CtrlZRequestsUndoWhenAvailable) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Z), false, true, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Undo);
}

TEST(EditorShortcuts, CtrlZWithEmptyUndoStillConsumes) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Z), false, false, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, CtrlYRequestsRedoWhenAvailable) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Y), false, false, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Redo);
}

TEST(EditorShortcuts, NonShortcutKeyboardEventPassesThrough) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::A), false, true, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::PassThrough);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, SystemEventPassesThrough) {
    duct::platform::Event event;
    event.type = duct::platform::EventType::WindowFramebufferResize;

    const auto decision = duct::editor::ResolveEditorShortcut(event, false, true, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::PassThrough);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

} // namespace
