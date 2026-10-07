#include "engine/ui/editor_framework/editor_input_chord.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/input.h"

#include <gtest/gtest.h>

namespace {

using duct::ErrorCode;
using duct::editor_framework::FormatChord;
using duct::editor_framework::InputAxisSource;
using duct::editor_framework::InputChord;
using duct::editor_framework::InputTriggerKind;
using duct::editor_framework::ModifierFlag;
using duct::editor_framework::ParseChord;
using duct::platform::KeyCode;
using duct::platform::MouseButton;

} // namespace

// ---- FormatChord ----

TEST(FormatChord, SingleKey) {
    InputChord c{.kind = InputTriggerKind::Key, .key = KeyCode::A};
    auto r = FormatChord(c);
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_EQ(r.Unwrap(), "A");
}

TEST(FormatChord, CtrlS) {
    InputChord c{.kind = InputTriggerKind::Key, .key = KeyCode::S, .modifiers = ModifierFlag::Ctrl};
    auto r = FormatChord(c);
    ASSERT_TRUE(r.IsOk());
    EXPECT_EQ(r.Unwrap(), "Ctrl+S");
}

TEST(FormatChord, CtrlShiftZ) {
    InputChord c{.kind = InputTriggerKind::Key,
                 .key = KeyCode::Z,
                 .modifiers = ModifierFlag::Ctrl | ModifierFlag::Shift};
    auto r = FormatChord(c);
    ASSERT_TRUE(r.IsOk());
    EXPECT_EQ(r.Unwrap(), "Ctrl+Shift+Z");
}

TEST(FormatChord, MouseButton) {
    InputChord c{.kind = InputTriggerKind::MouseButton, .mouseButton = MouseButton::Right};
    auto r = FormatChord(c);
    ASSERT_TRUE(r.IsOk());
    EXPECT_EQ(r.Unwrap(), "MouseRight");
}

TEST(FormatChord, AxisWheelY) {
    InputChord c{.kind = InputTriggerKind::Axis, .axisSource = InputAxisSource::MouseWheelY};
    auto r = FormatChord(c);
    ASSERT_TRUE(r.IsOk());
    EXPECT_EQ(r.Unwrap(), "WheelY");
}

TEST(FormatChord, HeldMouseButtonGate) {
    InputChord c{.kind = InputTriggerKind::Key,
                 .key = KeyCode::LShift,
                 .modifiers = ModifierFlag::None,
                 .hasHeldMouseButton = true,
                 .heldMouseButton = MouseButton::Right};
    auto r = FormatChord(c);
    ASSERT_TRUE(r.IsOk());
    EXPECT_EQ(r.Unwrap(), "MouseRight+LShift");
}

TEST(FormatChord, UnknownKeyReturnsErr) {
    InputChord c{.kind = InputTriggerKind::Key, .key = KeyCode::Unknown};
    auto r = FormatChord(c);
    ASSERT_TRUE(r.IsErr());
}

// ---- ParseChord ----

TEST(ParseChord, SingleKey) {
    auto r = ParseChord("A");
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_EQ(r.Unwrap().kind, InputTriggerKind::Key);
    EXPECT_EQ(r.Unwrap().key, KeyCode::A);
}

TEST(ParseChord, HomeNavigationKey) {
    auto result = ParseChord("Home");
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().kind, InputTriggerKind::Key);
    EXPECT_EQ(result.Unwrap().key, KeyCode::Home);
    EXPECT_EQ(result.Unwrap().modifiers, ModifierFlag::None);
}

TEST(ParseChord, CtrlS) {
    auto r = ParseChord("Ctrl+S");
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_EQ(r.Unwrap().kind, InputTriggerKind::Key);
    EXPECT_EQ(r.Unwrap().key, KeyCode::S);
    EXPECT_EQ(static_cast<std::uint8_t>(r.Unwrap().modifiers),
              static_cast<std::uint8_t>(ModifierFlag::Ctrl));
}

TEST(ParseChord, CtrlShiftZ) {
    auto r = ParseChord("Ctrl+Shift+Z");
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_EQ(r.Unwrap().key, KeyCode::Z);
    EXPECT_TRUE(static_cast<bool>(r.Unwrap().modifiers & ModifierFlag::Ctrl));
    EXPECT_TRUE(static_cast<bool>(r.Unwrap().modifiers & ModifierFlag::Shift));
}

TEST(ParseChord, MouseRight) {
    auto r = ParseChord("MouseRight");
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_EQ(r.Unwrap().kind, InputTriggerKind::MouseButton);
    EXPECT_EQ(r.Unwrap().mouseButton, MouseButton::Right);
}

TEST(ParseChord, RmbAlias) {
    auto r = ParseChord("RMB");
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_EQ(r.Unwrap().kind, InputTriggerKind::MouseButton);
    EXPECT_EQ(r.Unwrap().mouseButton, MouseButton::Right);
}

TEST(ParseChord, WheelY) {
    auto r = ParseChord("WheelY");
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_EQ(r.Unwrap().kind, InputTriggerKind::Axis);
    EXPECT_EQ(r.Unwrap().axisSource, InputAxisSource::MouseWheelY);
}

TEST(ParseChord, WheelAlias) {
    auto r = ParseChord("Wheel");
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_EQ(r.Unwrap().kind, InputTriggerKind::Axis);
}

TEST(ParseChord, HeldMouseButtonGate) {
    auto r = ParseChord("RMB+LShift");
    ASSERT_TRUE(r.IsOk()) << r.GetError().Message();
    EXPECT_TRUE(r.Unwrap().hasHeldMouseButton);
    EXPECT_EQ(r.Unwrap().heldMouseButton, MouseButton::Right);
    EXPECT_EQ(r.Unwrap().kind, InputTriggerKind::Key);
    EXPECT_EQ(r.Unwrap().key, KeyCode::LShift);
}

TEST(ParseChord, UnknownTriggerReturnsErr) {
    auto r = ParseChord("FooBar");
    ASSERT_TRUE(r.IsErr());
    EXPECT_EQ(r.GetError().Code(), ErrorCode::InvalidData);
}

TEST(ParseChord, EmptyReturnsErr) {
    auto r = ParseChord("");
    ASSERT_TRUE(r.IsErr());
}

TEST(ParseChord, UnknownModifierReturnsErr) {
    auto r = ParseChord("Baz+S");
    ASSERT_TRUE(r.IsErr());
}

// ---- Round-trip ----

TEST(ChordRoundTrip, CtrlS) {
    InputChord original{
        .kind = InputTriggerKind::Key, .key = KeyCode::S, .modifiers = ModifierFlag::Ctrl};
    auto formatted = FormatChord(original);
    ASSERT_TRUE(formatted.IsOk());
    auto parsed = ParseChord(formatted.Unwrap());
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(parsed.Unwrap(), original);
}

TEST(ChordRoundTrip, CtrlShiftY) {
    InputChord original{.kind = InputTriggerKind::Key,
                        .key = KeyCode::Y,
                        .modifiers = ModifierFlag::Ctrl | ModifierFlag::Shift};
    auto formatted = FormatChord(original);
    ASSERT_TRUE(formatted.IsOk());
    auto parsed = ParseChord(formatted.Unwrap());
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(parsed.Unwrap(), original);
}

TEST(ChordRoundTrip, Axis) {
    InputChord original{.kind = InputTriggerKind::Axis, .axisSource = InputAxisSource::MouseWheelX};
    auto formatted = FormatChord(original);
    ASSERT_TRUE(formatted.IsOk());
    auto parsed = ParseChord(formatted.Unwrap());
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(parsed.Unwrap(), original);
}

TEST(ChordRoundTrip, MouseButtonWithGate) {
    InputChord original{.kind = InputTriggerKind::Key,
                        .key = KeyCode::LShift,
                        .hasHeldMouseButton = true,
                        .heldMouseButton = MouseButton::Right};
    auto formatted = FormatChord(original);
    ASSERT_TRUE(formatted.IsOk());
    auto parsed = ParseChord(formatted.Unwrap());
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(parsed.Unwrap(), original);
}

TEST(ChordRoundTrip, F1) {
    InputChord original{.kind = InputTriggerKind::Key, .key = KeyCode::F1};
    auto formatted = FormatChord(original);
    ASSERT_TRUE(formatted.IsOk());
    auto parsed = ParseChord(formatted.Unwrap());
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(parsed.Unwrap(), original);
}

TEST(ChordRoundTrip, IsolateSlash) {
    const InputChord original{.kind = InputTriggerKind::Key, .key = KeyCode::Slash};
    const auto formatted = FormatChord(original);
    ASSERT_TRUE(formatted.IsOk());
    EXPECT_EQ(formatted.Unwrap(), "/");
    const auto parsed = ParseChord("/");
    ASSERT_TRUE(parsed.IsOk());
    EXPECT_EQ(parsed.Unwrap(), original);
}
