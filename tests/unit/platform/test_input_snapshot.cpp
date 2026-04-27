#include "engine/platform/input.h"
#include "engine/platform/event.h"

#include <cassert>
#include <cstdint>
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
    e.data.mouseMove.x = x;
    e.data.mouseMove.y = y;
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

int main() {
    // Test 1: KeyDown event → IsKeyDown true, WasKeyPressed true
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));

        assert(input.IsKeyDown(KeyCode::A));
        assert(input.WasKeyPressed(KeyCode::A));
        assert(!input.WasKeyReleased(KeyCode::A));
    }

    // Test 2: Same frame, same key → WasKeyPressed false, IsKeyDown still true
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));

        // Key is down, pressed this frame
        assert(input.IsKeyDown(KeyCode::A));
        assert(input.WasKeyPressed(KeyCode::A));

        // Second KeyDown for same key (e.g. repeat) — pressed should not re-trigger
        Event repeatEvent = MakeKeyDown(static_cast<std::int32_t>(KeyCode::A));
        repeatEvent.data.key.repeat = true;
        input.ApplyEvent(repeatEvent);

        assert(input.IsKeyDown(KeyCode::A));
        // WasKeyPressed was set on first press, still true
        assert(input.WasKeyPressed(KeyCode::A));
    }

    // Test 3: BeginFrame → WasKeyPressed/Released cleared
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));
        assert(input.WasKeyPressed(KeyCode::A));

        // New frame
        input.BeginFrame();
        assert(input.IsKeyDown(KeyCode::A)); // still held
        assert(!input.WasKeyPressed(KeyCode::A)); // cleared
        assert(!input.WasKeyReleased(KeyCode::A)); // cleared
    }

    // Test 4: KeyUp → IsKeyDown false, WasKeyReleased true
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::Space)));
        assert(input.IsKeyDown(KeyCode::Space));

        input.BeginFrame();
        input.ApplyEvent(MakeKeyUp(static_cast<std::int32_t>(KeyCode::Space)));

        assert(!input.IsKeyDown(KeyCode::Space));
        assert(input.WasKeyReleased(KeyCode::Space));
        assert(!input.WasKeyPressed(KeyCode::Space));
    }

    // Test 5: MouseMove → GetMousePosition updated
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeMouseMove(100.0f, 200.0f, 5.0f, -3.0f));

        auto [x, y] = input.GetMousePosition();
        assert(x == 100.0f);
        assert(y == 200.0f);

        auto [dx, dy] = input.GetMouseDelta();
        assert(dx == 5.0f);
        assert(dy == -3.0f);
    }

    // Test 6: MouseButton down/up → IsMouseButtonDown transitions
    {
        Input input;
        input.BeginFrame();

        // Press left button
        input.ApplyEvent(MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Left)));
        assert(input.IsMouseButtonDown(MouseButton::Left));
        assert(!input.IsMouseButtonDown(MouseButton::Right));

        // Release left button
        input.ApplyEvent(MakeMouseButtonUp(static_cast<std::uint8_t>(MouseButton::Left)));
        assert(!input.IsMouseButtonDown(MouseButton::Left));

        // Press right button
        input.ApplyEvent(MakeMouseButtonDown(static_cast<std::uint8_t>(MouseButton::Right)));
        assert(input.IsMouseButtonDown(MouseButton::Right));
    }

    // Test 7: BeginFrame → mouse delta zeroed
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeMouseMove(100.0f, 200.0f, 5.0f, -3.0f));

        auto [dx1, dy1] = input.GetMouseDelta();
        assert(dx1 == 5.0f);
        assert(dy1 == -3.0f);

        // New frame — delta should be zeroed
        input.BeginFrame();
        auto [dx2, dy2] = input.GetMouseDelta();
        assert(dx2 == 0.0f);
        assert(dy2 == 0.0f);

        // Position persists across frames
        auto [x, y] = input.GetMousePosition();
        assert(x == 100.0f);
        assert(y == 200.0f);
    }

    // Test 8: Multiple mouse moves accumulate delta
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeMouseMove(10.0f, 20.0f, 2.0f, 3.0f));
        input.ApplyEvent(MakeMouseMove(15.0f, 25.0f, 5.0f, 5.0f));

        auto [dx, dy] = input.GetMouseDelta();
        assert(dx == 7.0f); // 2 + 5
        assert(dy == 8.0f); // 3 + 5

        auto [x, y] = input.GetMousePosition();
        assert(x == 15.0f); // last position
        assert(y == 25.0f);
    }

    // Test 9: Full key press/release cycle across frames
    {
        Input input;

        // Frame 1: Press A
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));
        assert(input.IsKeyDown(KeyCode::A));
        assert(input.WasKeyPressed(KeyCode::A));
        assert(!input.WasKeyReleased(KeyCode::A));

        // Frame 2: A is held
        input.BeginFrame();
        assert(input.IsKeyDown(KeyCode::A));
        assert(!input.WasKeyPressed(KeyCode::A));
        assert(!input.WasKeyReleased(KeyCode::A));

        // Frame 3: Release A
        input.BeginFrame();
        input.ApplyEvent(MakeKeyUp(static_cast<std::int32_t>(KeyCode::A)));
        assert(!input.IsKeyDown(KeyCode::A));
        assert(!input.WasKeyPressed(KeyCode::A));
        assert(input.WasKeyReleased(KeyCode::A));

        // Frame 4: Everything cleared
        input.BeginFrame();
        assert(!input.IsKeyDown(KeyCode::A));
        assert(!input.WasKeyPressed(KeyCode::A));
        assert(!input.WasKeyReleased(KeyCode::A));
    }

    // Test 10: Unknown key code returns false
    {
        Input input;
        input.BeginFrame();
        assert(!input.IsKeyDown(KeyCode::Unknown));
        assert(!input.WasKeyPressed(KeyCode::Unknown));
        assert(!input.WasKeyReleased(KeyCode::Unknown));
    }

    // Test 11: Multiple keys simultaneously
    {
        Input input;
        input.BeginFrame();
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::W)));
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::A)));
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::S)));
        input.ApplyEvent(MakeKeyDown(static_cast<std::int32_t>(KeyCode::D)));

        assert(input.IsKeyDown(KeyCode::W));
        assert(input.IsKeyDown(KeyCode::A));
        assert(input.IsKeyDown(KeyCode::S));
        assert(input.IsKeyDown(KeyCode::D));
        assert(input.WasKeyPressed(KeyCode::W));
        assert(input.WasKeyPressed(KeyCode::D));
    }

    return 0;
}
