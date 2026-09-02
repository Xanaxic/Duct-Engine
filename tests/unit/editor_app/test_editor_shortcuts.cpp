#include "editor-app/app/workbench/command/editor_shortcuts.h"

#include "engine/platform/event.h"
#include "engine/platform/input.h"

#include <gtest/gtest.h>

namespace {

constexpr duct::platform::KeyModifierFlags kCtrl{
    .bits = duct::platform::KeyModifierBit(duct::platform::KeyModifier::Ctrl)};

[[nodiscard]] auto MakeKeyDown(duct::platform::KeyCode key, bool repeat = false)
    -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(key);
    event.data.key.modifiers = kCtrl;
    event.data.key.repeat = repeat;
    return event;
}

[[nodiscard]] auto MakePlainKeyDown(duct::platform::KeyCode key, bool repeat = false)
    -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(key);
    event.data.key.repeat = repeat;
    return event;
}

[[nodiscard]] auto MakePlainKeyUp(duct::platform::KeyCode key) -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyUp;
    event.data.key.key = static_cast<std::int32_t>(key);
    return event;
}

TEST(EditorShortcuts, WantTextInputConsumesPlainKeyWithoutAction) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakePlainKeyDown(duct::platform::KeyCode::W), true, true, true, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, WantTextInputAllowsSaveShortcut) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::S), true, true, false, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Save);
}

TEST(EditorShortcuts, ToolKeyPassesThroughWhenNotEditingText) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakePlainKeyDown(duct::platform::KeyCode::W), false, true, true, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::PassThrough);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, KeyUpPassesThroughWhenNotEditingText) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakePlainKeyUp(duct::platform::KeyCode::W), false, true, true, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::PassThrough);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, RepeatUndoIsConsumedWithoutDrainingStack) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Z, true), false, true, true, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, CtrlZRequestsUndoWhenAvailable) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Z), false, true, true, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Undo);
}

TEST(EditorShortcuts, CtrlZWithEmptyUndoStillConsumes) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Z), false, true, false, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, CtrlZWithEmptyUndoDispatchesWhenGestureIsActive) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Z), false, true, false, false, false, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Undo);
}

TEST(EditorShortcuts, CtrlYWithEmptyRedoDispatchesWhenGestureIsActive) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Y), false, true, false, false, false, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Redo);
}

TEST(EditorShortcuts, CtrlYRequestsRedoWhenAvailable) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::Y), false, true, false, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Redo);
}

TEST(EditorShortcuts, CtrlSRequestsSaveWhenAvailable) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::S), false, true, false, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Save);
}

TEST(EditorShortcuts, CtrlSWithoutSaveTargetStillConsumes) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::S), false, false, false, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, DeleteRequestsDeleteWhenSelectionAvailable) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakePlainKeyDown(duct::platform::KeyCode::Delete), false, true, false, false, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::Delete);
}

TEST(EditorShortcuts, DeleteWithoutSelectionStillConsumes) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakePlainKeyDown(duct::platform::KeyCode::Delete), false, true, false, false, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, WantTextInputConsumesDeleteWithoutAction) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakePlainKeyDown(duct::platform::KeyCode::Delete), true, true, false, false, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, ActiveMergeGestureConsumesDeleteWithoutAction) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakePlainKeyDown(duct::platform::KeyCode::Delete), false, true, false, false, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, ActiveToolTransactionConsumesDeleteWithoutAction) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakePlainKeyDown(duct::platform::KeyCode::Delete), false, true, false, false, false);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, EscapeCancelsGesture) {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(duct::platform::KeyCode::Escape);

    const auto decision = duct::editor::ResolveEditorShortcut(event, false, true, true, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::CancelGesture);
}

TEST(EditorShortcuts, WantTextInputConsumesEscapeWithoutAction) {
    duct::platform::Event event;
    event.type = duct::platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(duct::platform::KeyCode::Escape);

    const auto decision = duct::editor::ResolveEditorShortcut(event, true, true, true, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::Consumed);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, NonShortcutKeyboardEventPassesThrough) {
    const auto decision = duct::editor::ResolveEditorShortcut(
        MakeKeyDown(duct::platform::KeyCode::A), false, true, true, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::PassThrough);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

TEST(EditorShortcuts, SystemEventPassesThrough) {
    duct::platform::Event event;
    event.type = duct::platform::EventType::WindowFramebufferResize;

    const auto decision = duct::editor::ResolveEditorShortcut(event, false, true, true, true);

    EXPECT_EQ(decision.route, duct::app::EventRouteResult::PassThrough);
    EXPECT_EQ(decision.action, duct::editor::EditorShortcutAction::None);
}

} // namespace
