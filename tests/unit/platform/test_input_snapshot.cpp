#include "engine/platform/event.h"
#include "engine/platform/input.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <utility>

using namespace duct::platform;

// Helper: create a KeyDown event
static Event MakeKeyDown(std::int32_t key) {
    Event e{};
    e.type = EventType::KeyDown;
    e.data.key.key = key;
    e.data.key.repeat = false;
    return e;
}

// Helper: create a KeyUp event
static Event MakeKeyUp(std::int32_t key) {
    Event e{};
    e.type = EventType::KeyUp;
    e.data.key.key = key;
    e.data.key.repeat = false;
    return e;
}

// Helper: create a MouseMove event
static Event MakeMouseMove(float x, float y, float dx, float dy) {
    Event e{};
    e.type = EventType::MouseMove;
    e.data.mouseMove.position.local = {.x = x, .y = y};
    e.data.mouseMove.position.hasLocal = true;
    e.data.mouseMove.dx = dx;
    e.data.mouseMove.dy = dy;
    return e;
}

// Helper: create a MouseButtonDown event
static Event MakeMouseButtonDown(std::uint8_t button) {
    Event e{};
    e.type = EventType::MouseButtonDown;
    e.data.mouseButton.button = button;
    return e;
}

// Helper: create a MouseButtonUp event
static Event MakeMouseButtonUp(std::uint8_t button) {
    Event e{};
    e.type = EventType::MouseButtonUp;
    e.data.mouseButton.button = button;
    return e;
}

TEST(InputSnapshot, MigratedCases) {
    // Test 1: KeyDown event → IsKeyDown true, WasKeyPressed true
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));

        EXPECT_TRUE(input.IsKeyDown(KeyCode::A));
        EXPECT_TRUE(input.WasKeyPressed(KeyCode::A));
        EXPECT_TRUE(!input.WasKeyReleased(KeyCode::A));
    }

    // Test 2: Same frame, same key → WasKeyPressed false, IsKeyDown still true
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));

        // Key is down, pressed this frame
        EXPECT_TRUE(input.IsKeyDown(KeyCode::A));
        EXPECT_TRUE(input.WasKeyPressed(KeyCode::A));
        // Second KeyDown for same key (e.g. repeat) — pressed should not re-trigger
        Event repeatEvent = MakeKeyDown(static_cast<std::int32_t>(KeyCode::A));
        repeatEvent.data.key.repeat = true;
        input.ApplyEvent(repeatEvent);

        EXPECT_TRUE(input.IsKeyDown(KeyCode::A));
        // WasKeyPressed was set on first press, still true
        EXPECT_TRUE(input.WasKeyPressed(KeyCode::A));
    }

    // Test 3: BeginFrame → WasKeyPressed/Released cleared
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));
        EXPECT_TRUE(input.WasKeyPressed(KeyCode::A));
        // New frame
        input.BeginFrame();
        EXPECT_TRUE(input.IsKeyDown(KeyCode::A));       // still held
        EXPECT_TRUE(!input.WasKeyPressed(KeyCode::A));  // cleared
        EXPECT_TRUE(!input.WasKeyReleased(KeyCode::A)); // cleared
    }

    // Test 4: KeyUp → IsKeyDown false, WasKeyReleased true
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::Space)));
        EXPECT_TRUE(input.IsKeyDown(KeyCode::Space));
        input.BeginFrame();
        input.ApplyEvent(MakeKeyUp(static_cast<std::int32_t>(KeyCode::Space)));

        EXPECT_TRUE(!input.IsKeyDown(KeyCode::Space));
        EXPECT_TRUE(input.WasKeyReleased(KeyCode::Space));
        EXPECT_TRUE(!input.WasKeyPressed(KeyCode::Space));
    }

    // Test 5: MouseMove → GetMousePosition updated
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeMouseMove(100.0f, 200.0f, 5.0f, -3.0f));

        auto [x, y] = input.GetMousePosition();
        EXPECT_TRUE(x == 100.0f);
        EXPECT_TRUE(y == 200.0f);
        auto [dx, dy] = input.GetMouseDelta();
        EXPECT_TRUE(dx == 5.0f);
        EXPECT_TRUE(dy == -3.0f);
    }

    // Test 6: MouseButton down/up → IsMouseButtonDown transitions
    {
        Input input;
        input.BeginFrame();

        // Press left button
        input.ApplyEvent(MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Left)));
        EXPECT_TRUE(input.IsMouseButtonDown(MouseButton::Left));
        EXPECT_TRUE(!input.IsMouseButtonDown(MouseButton::Right));
        // Release left button
        input.ApplyEvent(MakeMouseButtonUp(static_cast<std::uint8_t>(MouseButton::Left)));
        EXPECT_TRUE(!input.IsMouseButtonDown(MouseButton::Left));
        // Press right button
        input.ApplyEvent(MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Right)));
        EXPECT_TRUE(input.IsMouseButtonDown(MouseButton::Right));
    }

    // Test 7: BeginFrame → mouse delta zeroed
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeMouseMove(100.0f, 200.0f, 5.0f, -3.0f));

        auto [dx1, dy1] = input.GetMouseDelta();
        EXPECT_TRUE(dx1 == 5.0f);
        EXPECT_TRUE(dy1 == -3.0f);
        // New frame — delta should be zeroed
        input.BeginFrame();
        auto [dx2, dy2] = input.GetMouseDelta();
        EXPECT_TRUE(dx2 == 0.0f);
        EXPECT_TRUE(dy2 == 0.0f);
        // Position persists across frames
        auto [x, y] = input.GetMousePosition();
        EXPECT_TRUE(x == 100.0f);
        EXPECT_TRUE(y == 200.0f);
    }

    // Test 8: Multiple mouse moves accumulate delta
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeMouseMove(10.0f, 20.0f, 2.0f, 3.0f));
        input.ApplyEvent(MakeMouseMove(15.0f, 25.0f, 5.0f, 5.0f));

        auto [dx, dy] = input.GetMouseDelta();
        EXPECT_TRUE(dx == 7.0f); // 2 + 5
        EXPECT_TRUE(dy == 8.0f); // 3 + 5
        auto [x, y] = input.GetMousePosition();
        EXPECT_TRUE(x == 15.0f); // last position
        EXPECT_TRUE(y == 25.0f);
    }

    // Test 9: Full key press/release cycle across frames
    {
        Input input;

        // Frame 1: Press A
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));
        EXPECT_TRUE(input.IsKeyDown(KeyCode::A));
        EXPECT_TRUE(input.WasKeyPressed(KeyCode::A));
        EXPECT_TRUE(!input.WasKeyReleased(KeyCode::A));
        // Frame 2: A is held
        input.BeginFrame();
        EXPECT_TRUE(input.IsKeyDown(KeyCode::A));
        EXPECT_TRUE(!input.WasKeyPressed(KeyCode::A));
        EXPECT_TRUE(!input.WasKeyReleased(KeyCode::A));
        // Frame 3: Release A
        input.BeginFrame();
        input.ApplyEvent(MakeKeyUp(static_cast<std::int32_t>(KeyCode::A)));
        EXPECT_TRUE(!input.IsKeyDown(KeyCode::A));
        EXPECT_TRUE(!input.WasKeyPressed(KeyCode::A));
        EXPECT_TRUE(input.WasKeyReleased(KeyCode::A));
        // Frame 4: Everything cleared
        input.BeginFrame();
        EXPECT_TRUE(!input.IsKeyDown(KeyCode::A));
        EXPECT_TRUE(!input.WasKeyPressed(KeyCode::A));
        EXPECT_TRUE(!input.WasKeyReleased(KeyCode::A));
    }

    // Test 10: Unknown key code returns false
    {
        Input input;
        input.BeginFrame();
        EXPECT_TRUE(!input.IsKeyDown(KeyCode::Unknown));
        EXPECT_TRUE(!input.WasKeyPressed(KeyCode::Unknown));
        EXPECT_TRUE(!input.WasKeyReleased(KeyCode::Unknown));
    }

    // Test 11: Multiple keys simultaneously
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::W)));
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::S)));
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::D)));

        EXPECT_TRUE(input.IsKeyDown(KeyCode::W));
        EXPECT_TRUE(input.IsKeyDown(KeyCode::A));
        EXPECT_TRUE(input.IsKeyDown(KeyCode::S));
        EXPECT_TRUE(input.IsKeyDown(KeyCode::D));
        EXPECT_TRUE(input.WasKeyPressed(KeyCode::W));
        EXPECT_TRUE(input.WasKeyPressed(KeyCode::D));
    }
}

// ============ PI-1: Mouse wheel accumulation ============

static Event MakeMouseWheel(float dx, float dy) {
    Event e{};
    e.type = EventType::MouseWheel;
    e.data.mouseWheel.dx = dx;
    e.data.mouseWheel.dy = dy;
    return e;
}

TEST(InputSnapshot, WheelDeltaAccumulatesAcrossEvents) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(MakeMouseWheel(0.0f, 1.0f));
    input.ApplyEvent(MakeMouseWheel(0.0f, 2.0f));
    auto [dx, dy] = input.GetMouseWheelDelta();
    EXPECT_FLOAT_EQ(dx, 0.0f);
    EXPECT_FLOAT_EQ(dy, 3.0f);
}

TEST(InputSnapshot, WheelDeltaClearsOnBeginFrame) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(MakeMouseWheel(0.0f, 5.0f));
    input.BeginFrame();
    auto [dx, dy] = input.GetMouseWheelDelta();
    EXPECT_FLOAT_EQ(dx, 0.0f);
    EXPECT_FLOAT_EQ(dy, 0.0f);
}

TEST(InputSnapshot, WheelHorizontalAccumulates) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(MakeMouseWheel(1.5f, 0.0f));
    input.ApplyEvent(MakeMouseWheel(2.5f, 0.0f));
    auto [dx, dy] = input.GetMouseWheelDelta();
    EXPECT_FLOAT_EQ(dx, 4.0f);
    EXPECT_FLOAT_EQ(dy, 0.0f);
}

TEST(InputSnapshot, MouseButtonEdgesAreVisibleInTheEventFrame) {
    Input input;

    input.BeginFrame();
    input.ApplyEvent(MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Left)));
    EXPECT_TRUE(input.IsMouseButtonDown(MouseButton::Left));
    EXPECT_TRUE(input.WasMouseButtonPressed(MouseButton::Left));
    EXPECT_FALSE(input.WasMouseButtonReleased(MouseButton::Left));

    input.BeginFrame();
    EXPECT_TRUE(input.IsMouseButtonDown(MouseButton::Left));
    EXPECT_FALSE(input.WasMouseButtonPressed(MouseButton::Left));
    EXPECT_FALSE(input.WasMouseButtonReleased(MouseButton::Left));

    input.ApplyEvent(MakeMouseButtonUp(static_cast<std::uint8_t>(MouseButton::Left)));
    EXPECT_FALSE(input.IsMouseButtonDown(MouseButton::Left));
    EXPECT_FALSE(input.WasMouseButtonPressed(MouseButton::Left));
    EXPECT_TRUE(input.WasMouseButtonReleased(MouseButton::Left));
}

TEST(InputSnapshot, MouseButtonCoordinatesUpdatePositionWithoutMotionEvent) {
    duct::platform::Input input;
    auto pressed = MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Left));
    pressed.data.mouseButton.position.local = {.x = 219.0F, .y = 87.0F};
    pressed.data.mouseButton.position.hasLocal = true;

    input.ApplyEvent(pressed);

    const auto [x, y] = input.GetMousePosition();
    EXPECT_FLOAT_EQ(x, 219.0F);
    EXPECT_FLOAT_EQ(y, 87.0F);
}

TEST(InputSnapshot, ButtonOnlyMouseEventPreservesExistingPosition) {
    duct::platform::Input input;
    input.ApplyEvent(MakeMouseMove(73.0F, 41.0F, 0.0F, 0.0F));

    const auto pressed = MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Left));
    EXPECT_FALSE(pressed.data.mouseButton.position.hasLocal);
    input.ApplyEvent(pressed);

    const auto [x, y] = input.GetMousePosition();
    EXPECT_FLOAT_EQ(x, 73.0F);
    EXPECT_FLOAT_EQ(y, 41.0F);
    EXPECT_TRUE(input.IsMouseButtonDown(MouseButton::Left));

    const auto released = MakeMouseButtonUp(static_cast<std::uint8_t>(MouseButton::Left));
    EXPECT_FALSE(released.data.mouseButton.position.hasLocal);
    input.ApplyEvent(released);

    const auto [releasedX, releasedY] = input.GetMousePosition();
    EXPECT_FLOAT_EQ(releasedX, 73.0F);
    EXPECT_FLOAT_EQ(releasedY, 41.0F);
    EXPECT_FALSE(input.IsMouseButtonDown(MouseButton::Left));
}

TEST(InputSnapshot, PositionedMouseEventAcceptsOriginCoordinates) {
    duct::platform::Input input;
    input.ApplyEvent(MakeMouseMove(73.0F, 41.0F, 0.0F, 0.0F));

    auto pressed = MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Left));
    pressed.data.mouseButton.position.local = {.x = 0.0F, .y = 0.0F};
    pressed.data.mouseButton.position.hasLocal = true;
    input.ApplyEvent(pressed);

    const auto [x, y] = input.GetMousePosition();
    EXPECT_FLOAT_EQ(x, 0.0F);
    EXPECT_FLOAT_EQ(y, 0.0F);
}

TEST(InputSnapshot, DesktopPointerPositionNeverOverridesWindowLocalInputState) {
    duct::platform::Input input;
    auto motion = MakeMouseMove(73.0F, 41.0F, 2.0F, -1.0F);
    motion.data.mouseMove.position.desktop = {.x = -1527.0F, .y = 121.0F};
    motion.data.mouseMove.position.hasDesktop = true;

    input.ApplyEvent(motion);

    const auto [x, y] = input.GetMousePosition();
    EXPECT_FLOAT_EQ(x, 73.0F);
    EXPECT_FLOAT_EQ(y, 41.0F);
    const auto [dx, dy] = input.GetMouseDelta();
    EXPECT_FLOAT_EQ(dx, 2.0F);
    EXPECT_FLOAT_EQ(dy, -1.0F);
}

TEST(InputSnapshot, UnknownKeyEventsNeverSetKeyState) {
    Input input;

    input.BeginFrame();
    input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::Unknown)));
    EXPECT_FALSE(input.IsKeyDown(KeyCode::Unknown));
    EXPECT_FALSE(input.WasKeyPressed(KeyCode::Unknown));

    input.ApplyEvent(MakeKeyUp(static_cast<std::int32_t>(KeyCode::Unknown)));
    EXPECT_FALSE(input.WasKeyReleased(KeyCode::Unknown));
}

// ============ PI-2: Modifier key queries ============

static Event MakeKeyDownWithModifiers(std::int32_t key, KeyModifierFlags modifiers,
                                      std::uint16_t rawMods = 0) {
    Event e{};
    e.type = EventType::KeyDown;
    e.data.key.key = key;
    e.data.key.modifiers = modifiers;
    e.data.key.mods = rawMods;
    return e;
}

TEST(InputSnapshot, ModifierCtrlDetectedFromKeyEvent) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(
        MakeKeyDownWithModifiers(static_cast<std::int32_t>(KeyCode::A),
                                 KeyModifierFlags{.bits = KeyModifierBit(KeyModifier::Ctrl)}));
    EXPECT_TRUE(input.IsCtrlDown());
    EXPECT_FALSE(input.IsShiftDown());
    EXPECT_FALSE(input.IsAltDown());
    EXPECT_FALSE(input.IsGuiDown());
}

TEST(InputSnapshot, ModifierShiftDetectedFromKeyEvent) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(
        MakeKeyDownWithModifiers(static_cast<std::int32_t>(KeyCode::A),
                                 KeyModifierFlags{.bits = KeyModifierBit(KeyModifier::Shift)}));
    EXPECT_FALSE(input.IsCtrlDown());
    EXPECT_TRUE(input.IsShiftDown());
}

TEST(InputSnapshot, ModifierAltDetectedFromKeyEvent) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(
        MakeKeyDownWithModifiers(static_cast<std::int32_t>(KeyCode::A),
                                 KeyModifierFlags{.bits = KeyModifierBit(KeyModifier::Alt)}));
    EXPECT_TRUE(input.IsAltDown());
}

TEST(InputSnapshot, ModifierGuiDetectedFromKeyEvent) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(
        MakeKeyDownWithModifiers(static_cast<std::int32_t>(KeyCode::A),
                                 KeyModifierFlags{.bits = KeyModifierBit(KeyModifier::Gui)}));
    EXPECT_TRUE(input.IsGuiDown());
}

TEST(InputSnapshot, NoModifiersWhenMaskIsZero) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(
        MakeKeyDownWithModifiers(static_cast<std::int32_t>(KeyCode::A), KeyModifierFlags{}));
    EXPECT_FALSE(input.IsCtrlDown());
    EXPECT_FALSE(input.IsShiftDown());
    EXPECT_FALSE(input.IsAltDown());
    EXPECT_FALSE(input.IsGuiDown());
    EXPECT_EQ(input.GetModifierMask(), 0);
}

TEST(InputSnapshot, RawModifierMaskAccessible) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(MakeKeyDownWithModifiers(static_cast<std::int32_t>(KeyCode::A),
                                              KeyModifierFlags{}, 0x00C3u));
    EXPECT_EQ(input.GetModifierMask(), 0x00C3u);
}

TEST(InputSnapshot, FocusLossReleasesHeldKeysButtonsAndModifiersInCurrentFrame) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(MakeKeyDownWithModifiers(
        static_cast<std::int32_t>(KeyCode::A),
        KeyModifierFlags{.bits = KeyModifierBit(KeyModifier::Ctrl)}, 0x0040u));
    input.ApplyEvent(MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Left)));

    input.ReleaseAllForFocusLoss();

    EXPECT_FALSE(input.IsKeyDown(KeyCode::A));
    EXPECT_TRUE(input.WasKeyReleased(KeyCode::A));
    EXPECT_FALSE(input.IsMouseButtonDown(MouseButton::Left));
    EXPECT_TRUE(input.WasMouseButtonReleased(MouseButton::Left));
    EXPECT_FALSE(input.IsCtrlDown());
    EXPECT_EQ(input.GetModifierMask(), 0U);
}

TEST(InputSnapshot, FocusLossDoesNotInventReleaseEdgesForControlsThatWereUp) {
    Input input;
    input.BeginFrame();

    input.ReleaseAllForFocusLoss();

    EXPECT_FALSE(input.WasKeyReleased(KeyCode::A));
    EXPECT_FALSE(input.WasMouseButtonReleased(MouseButton::Left));
}
