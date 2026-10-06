// Unit tests for duct::platform::sdl3::ConvertEvent
//
// The converter produces 0..N platform::Event objects per SDL_Event.
// These tests construct SDL_Event structs directly — no SDL initialisation,
// no window, no GPU.  The only function under test is ConvertEvent().

#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/sdl3/sdl3_event_converter.h"
#include "engine/platform/window.h"

#include <SDL3/SDL_events.h>

#include <cmath>
#include <cstring>
#include <gtest/gtest.h>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using namespace duct::platform;
using namespace duct::platform::sdl3;

// ── Helpers ──────────────────────────────────────────────────────────────────

// Build an SDL_EVENT_TEXT_INPUT event with a given UTF-8 text pointer.
// SDL3's SDL_TextInputEvent::text is const char* (a pointer, not a char array).
static SDL_Event MakeSdlTextInputEvent(const char* text, SDL_WindowID windowId = 1) {
    SDL_Event e{};
    e.type = SDL_EVENT_TEXT_INPUT;
    e.text.windowID = windowId;
    e.text.text = text; // const char* pointer assignment — no copy needed
    return e;
}

static SDL_Event MakeSdlQuitEvent() {
    SDL_Event e{};
    e.type = SDL_EVENT_QUIT;
    return e;
}

constexpr WindowId kConvertedWindowId{.index = 17U, .generation = 3U};

[[nodiscard]] static auto
ConvertForTest(const SDL_Event& sdlEvent, std::vector<Event>& outEvents,
               std::optional<WindowLogicalPosition> desktopLogicalOrigin = std::nullopt)
    -> duct::Result<void> {
    EventWindowContext context{};
    context.nativeId = NativeWindowIdForEvent(sdlEvent);
    if (context.nativeId != 0) {
        context.id = kConvertedWindowId;
    }
    context.desktopLogicalOrigin = desktopLogicalOrigin;
    return ConvertEvent(sdlEvent, context, outEvents);
}

TEST(Sdl3EventConverter, MouseButtonPreservesClickCoordinates) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    sdl.button.windowID = 7;
    sdl.button.button = SDL_BUTTON_LEFT;
    sdl.button.x = 321.5F;
    sdl.button.y = 147.25F;

    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out, WindowLogicalPosition{.x = -640, .y = 24}).IsOk());
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].type, EventType::MouseButtonDown);
    EXPECT_EQ(out[0].windowId, kConvertedWindowId);
    EXPECT_EQ(out[0].data.mouseButton.button, SDL_BUTTON_LEFT);
    const auto& position = out[0].data.mouseButton.position;
    EXPECT_TRUE(position.hasLocal);
    EXPECT_FLOAT_EQ(position.local.x, 321.5F);
    EXPECT_FLOAT_EQ(position.local.y, 147.25F);
    EXPECT_TRUE(position.hasDesktop);
    EXPECT_FLOAT_EQ(position.desktop.x, -318.5F);
    EXPECT_FLOAT_EQ(position.desktop.y, 171.25F);
}

TEST(Sdl3EventConverter, RelativePointerModeReportsMotionDeltasWithoutAnyPosition) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_MOUSE_MOTION;
    sdl.motion.windowID = 7;
    // SDL keeps filling absolute coordinates in relative mode, but they describe the confinement
    // rather than the user's pointer, so the converter must not repeat them.
    sdl.motion.x = 640.0F;
    sdl.motion.y = 360.0F;
    sdl.motion.xrel = 18.0F;
    sdl.motion.yrel = -7.5F;

    std::vector<Event> out;
    ASSERT_TRUE(ConvertEvent(sdl,
                             EventWindowContext{
                                 .id = kConvertedWindowId,
                                 .nativeId = 7U,
                                 .desktopLogicalOrigin = WindowLogicalPosition{.x = 100, .y = 40},
                                 .relativePointerActive = true,
                             },
                             out)
                    .IsOk());
    ASSERT_EQ(out.size(), 1U);
    const auto& position = out[0].data.mouseMove.position;
    EXPECT_FALSE(position.hasLocal);
    EXPECT_FALSE(position.hasDesktop);
    EXPECT_FLOAT_EQ(out[0].data.mouseMove.dx, 18.0F);
    EXPECT_FLOAT_EQ(out[0].data.mouseMove.dy, -7.5F);
}

TEST(Sdl3EventConverter, MouseButtonReleaseMarksClickCoordinatesValid) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_MOUSE_BUTTON_UP;
    sdl.button.windowID = 9;
    sdl.button.button = SDL_BUTTON_RIGHT;
    sdl.button.x = 0.0F;
    sdl.button.y = 0.0F;

    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].type, EventType::MouseButtonUp);
    EXPECT_EQ(out[0].windowId, kConvertedWindowId);
    EXPECT_EQ(out[0].data.mouseButton.button, SDL_BUTTON_RIGHT);
    const auto& position = out[0].data.mouseButton.position;
    EXPECT_TRUE(position.hasLocal);
    EXPECT_FLOAT_EQ(position.local.x, 0.0F);
    EXPECT_FLOAT_EQ(position.local.y, 0.0F);
    EXPECT_FALSE(position.hasDesktop);
}

TEST(Sdl3EventConverter, MouseMotionPreservesLocalAndNegativeDesktopCoordinates) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_MOUSE_MOTION;
    sdl.motion.windowID = 13;
    sdl.motion.x = 20.5F;
    sdl.motion.y = -7.25F;
    sdl.motion.xrel = 3.0F;
    sdl.motion.yrel = -2.0F;

    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out, WindowLogicalPosition{.x = -1920, .y = 64}).IsOk());
    ASSERT_EQ(out.size(), 1U);
    const auto& motion = out[0].data.mouseMove;
    EXPECT_TRUE(motion.position.hasLocal);
    EXPECT_FLOAT_EQ(motion.position.local.x, 20.5F);
    EXPECT_FLOAT_EQ(motion.position.local.y, -7.25F);
    EXPECT_TRUE(motion.position.hasDesktop);
    EXPECT_FLOAT_EQ(motion.position.desktop.x, -1899.5F);
    EXPECT_FLOAT_EQ(motion.position.desktop.y, 56.75F);
    EXPECT_FLOAT_EQ(motion.dx, 3.0F);
    EXPECT_FLOAT_EQ(motion.dy, -2.0F);
}

TEST(Sdl3EventConverter, PointerEventRejectsNonFiniteLocalPosition) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_MOUSE_MOTION;
    sdl.motion.windowID = 13;
    sdl.motion.x = std::numeric_limits<float>::quiet_NaN();
    sdl.motion.y = 5.0F;

    std::vector<Event> out;
    auto result = ConvertForTest(sdl, out);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_TRUE(out.empty());
}

// ── TextInput basic ───────────────────────────────────────────────────────────

TEST(Sdl3EventConverter, TextInput_SimpleAscii) {
    // A short ASCII string fits in one TextInput event.
    SDL_Event sdl = MakeSdlTextInputEvent("hi");

    std::vector<Event> out;
    auto result = ConvertForTest(sdl, out);

    EXPECT_TRUE(result.IsOk()) << std::string(result.IsErr() ? result.GetError().Message() : "");
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].type, EventType::TextInput);
    EXPECT_EQ(out[0].windowId, kConvertedWindowId);
    EXPECT_EQ(out[0].data.textInput.length, 2u);
    EXPECT_EQ(out[0].data.textInput.utf8[0], 'h');
    EXPECT_EQ(out[0].data.textInput.utf8[1], 'i');
}

TEST(Sdl3EventConverter, TextInput_LengthFieldCorrect) {
    SDL_Event sdl = MakeSdlTextInputEvent("abc");
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].data.textInput.length, 3u);
}

TEST(Sdl3EventConverter, TextInput_EmptyProducesNoEvents) {
    SDL_Event sdl = MakeSdlTextInputEvent("");
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    EXPECT_TRUE(out.empty());
}

// ── TextInput UTF-8 multibyte ─────────────────────────────────────────────────

// Greek small letter alpha (U+03B1) — 2-byte UTF-8: 0xCE 0xB1
static const char kAlpha2Byte[] = "\xCE\xB1";
// Euro sign (U+20AC) — 3-byte UTF-8: 0xE2 0x82 0xAC
static const char kEuro3Byte[] = "\xE2\x82\xAC";
// Emoji pile of poo (U+1F4A9) — 4-byte UTF-8: 0xF0 0x9F 0x92 0xA9
static const char kPoo4Byte[] = "\xF0\x9F\x92\xA9";

TEST(Sdl3EventConverter, TextInput_2ByteCodePoint) {
    SDL_Event sdl = MakeSdlTextInputEvent(kAlpha2Byte);
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].data.textInput.length, 2u);
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[0]), 0xCEu);
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[1]), 0xB1u);
}

TEST(Sdl3EventConverter, TextInput_3ByteCodePoint) {
    SDL_Event sdl = MakeSdlTextInputEvent(kEuro3Byte);
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].data.textInput.length, 3u);
}

TEST(Sdl3EventConverter, TextInput_4ByteCodePoint) {
    SDL_Event sdl = MakeSdlTextInputEvent(kPoo4Byte);
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].data.textInput.length, 4u);
}

// ── TextInput split on code-point boundary ────────────────────────────────────

// Build a UTF-8 string that exceeds TextInputData::kMaxUtf8Bytes (32) by using
// 2-byte code points.  17 * 2 = 34 bytes.  The converter must emit two events:
// first 16 code points (32 bytes), then 1 code point (2 bytes).
TEST(Sdl3EventConverter, TextInput_SplitsIntoMultipleEvents) {
    // 17 Greek alpha characters = 34 bytes total.
    std::string longText;
    for (int i = 0; i < 17; ++i)
        longText += kAlpha2Byte;
    ASSERT_EQ(longText.size(), 34u);

    SDL_Event sdl = MakeSdlTextInputEvent(longText.c_str());
    std::vector<Event> out;
    auto result = ConvertForTest(sdl, out);
    ASSERT_TRUE(result.IsOk()) << std::string(result.IsErr() ? result.GetError().Message() : "");

    // Must have produced exactly 2 events.
    ASSERT_EQ(out.size(), 2u);

    // First event: 16 code points = 32 bytes.
    EXPECT_EQ(out[0].type, EventType::TextInput);
    EXPECT_EQ(out[0].data.textInput.length, 32u);

    // Second event: 1 code point = 2 bytes.
    EXPECT_EQ(out[1].type, EventType::TextInput);
    EXPECT_EQ(out[1].data.textInput.length, 2u);
}

// ── TextInput: no half code-point split ──────────────────────────────────────

TEST(Sdl3EventConverter, TextInput_NeverSplitsHalfCodePoint) {
    // A 3-byte code point must never be truncated or split.
    SDL_Event sdl = MakeSdlTextInputEvent(kEuro3Byte);
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].data.textInput.length, 3u);
    // Verify all three bytes are intact.
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[0]), 0xE2u);
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[1]), 0x82u);
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[2]), 0xACu);
}

TEST(Sdl3EventConverter, TextInput_4ByteCodePointIntact) {
    // 4-byte code point must arrive complete.
    SDL_Event sdl = MakeSdlTextInputEvent(kPoo4Byte);
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].data.textInput.length, 4u);
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[0]), 0xF0u);
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[1]), 0x9Fu);
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[2]), 0x92u);
    EXPECT_EQ(static_cast<std::uint8_t>(out[0].data.textInput.utf8[3]), 0xA9u);
}

// Verify split doesn't cut a 3-byte sequence.
// Build text = 10 alpha (20 bytes) + 1 euro (3 bytes) + 5 alpha (10 bytes) = 33 bytes.
// Buffer is 32, so first event must hold: 10 alpha + 1 euro = 23 bytes (fits), then
// the next alpha sequence.  Actually: 10*2 + 3 = 23 bytes in first event (< 32, fits).
// Then 5 more alpha = 10 bytes in second event.
TEST(Sdl3EventConverter, TextInput_SplitDoesNotCut3ByteCodePoint) {
    std::string text;
    for (int i = 0; i < 10; ++i)
        text += kAlpha2Byte; // 20 bytes
    text += kEuro3Byte;      // +3 = 23 bytes
    for (int i = 0; i < 5; ++i)
        text += kAlpha2Byte; // +10 = 33 bytes total

    SDL_Event sdl = MakeSdlTextInputEvent(text.c_str());
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());

    // Reconstruct and verify no bytes lost.
    std::string gathered;
    for (const auto& ev : out) {
        ASSERT_EQ(ev.type, EventType::TextInput);
        gathered.append(ev.data.textInput.utf8, ev.data.textInput.length);
    }
    EXPECT_EQ(gathered, text);

    // Check that the euro sign (0xE2 0x82 0xAC) appears intact in exactly one event.
    bool found = false;
    for (const auto& ev : out) {
        // Search for the euro sign bytes in this event's payload.
        const auto* p =
            static_cast<const std::uint8_t*>(static_cast<const void*>(ev.data.textInput.utf8));
        for (std::uint8_t i = 0; i + 2 < ev.data.textInput.length; ++i) {
            if (p[i] == 0xE2u && p[i + 1] == 0x82u && p[i + 2] == 0xACu) {
                found = true;
                break;
            }
        }
    }
    EXPECT_TRUE(found) << "Euro sign (3-byte codepoint) must appear intact in one event";
}

// ── TextInput: no silent truncation ──────────────────────────────────────────

TEST(Sdl3EventConverter, TextInput_NoSilentTruncation) {
    // All bytes of the source text must appear in the output.
    SDL_Event sdl = MakeSdlTextInputEvent("Hello");
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());

    std::string gathered;
    for (const auto& ev : out) {
        ASSERT_EQ(ev.type, EventType::TextInput);
        gathered.append(ev.data.textInput.utf8, ev.data.textInput.length);
    }
    EXPECT_EQ(gathered, "Hello");
}

TEST(Sdl3EventConverter, TextInput_MixedAsciiAndMultibyte_NoTruncation) {
    // "A" + euro + "B" = 1 + 3 + 1 = 5 bytes.
    std::string input = std::string("A") + kEuro3Byte + "B";
    SDL_Event sdl = MakeSdlTextInputEvent(input.c_str());
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    EXPECT_FALSE(out.empty());

    std::string gathered;
    for (const auto& ev : out) {
        gathered.append(ev.data.textInput.utf8, ev.data.textInput.length);
    }
    EXPECT_EQ(gathered, input);
}

// ── DisplayScale event ────────────────────────────────────────────────────────

// Note: SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED requires a valid SDL_WindowID to query the scale
// via SDL_GetWindowFromID / SDL_GetWindowDisplayScale.  In a headless test those calls will
// return nullptr / 0.0f, which the converter maps to an explicit Err.  We test that path here.

TEST(Sdl3EventConverter, DisplayScale_InvalidWindowYieldsErr) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED;
    sdl.window.windowID = 9999; // no SDL_Window exists with this ID in a headless test

    std::vector<Event> out;
    auto result = ConvertForTest(sdl, out);

    // The converter cannot get a valid scale (SDL returns 0.0f), so it must return Err.
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(out.empty()); // no event produced on error
}

// ── Unsupported events → zero output, not an error ───────────────────────────

TEST(Sdl3EventConverter, UnsupportedEvent_ProducesZeroOutputsNotAnError) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_USER; // arbitrary unsupported event type

    std::vector<Event> out;
    auto result = ConvertForTest(sdl, out);

    EXPECT_TRUE(result.IsOk());
    EXPECT_TRUE(out.empty());
}

TEST(Sdl3EventConverter, TargetedEventWithoutNativeOrTypedIdentityReturnsErr) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_WINDOW_RESIZED;

    std::vector<Event> out;
    auto result = ConvertEvent(sdl, EventWindowContext{}, out);

    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(out.empty());
}

TEST(Sdl3EventConverter, TargetedEventRejectsMismatchedResolvedNativeIdentity) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_WINDOW_RESIZED;
    sdl.window.windowID = 7U;

    std::vector<Event> out;
    auto result = ConvertEvent(sdl,
                               EventWindowContext{
                                   .id = kConvertedWindowId,
                                   .nativeId = 8U,
                               },
                               out);

    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(out.empty());
}

TEST(Sdl3EventConverter, WindowMovedPreservesNegativeVirtualDesktopPositionAndTarget) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_WINDOW_MOVED;
    sdl.window.windowID = 23U;
    sdl.window.data1 = -1920;
    sdl.window.data2 = 75;

    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0].type, EventType::WindowMoved);
    EXPECT_EQ(out[0].windowId, kConvertedWindowId);
    EXPECT_EQ(out[0].data.windowMoved.x, -1920);
    EXPECT_EQ(out[0].data.windowMoved.y, 75);
}

TEST(Sdl3EventConverter, WindowLifecycleFactsPreserveTheirTypedTarget) {
    struct LifecycleCase {
        Uint32 nativeType;
        EventType expectedType;
    };
    constexpr LifecycleCase kCases[] = {
        {SDL_EVENT_WINDOW_MOUSE_ENTER, EventType::WindowPointerEnter},
        {SDL_EVENT_WINDOW_MOUSE_LEAVE, EventType::WindowPointerLeave},
        {SDL_EVENT_WINDOW_MINIMIZED, EventType::WindowMinimized},
        {SDL_EVENT_WINDOW_RESTORED, EventType::WindowRestored},
    };

    for (const LifecycleCase& lifecycleCase : kCases) {
        SCOPED_TRACE(lifecycleCase.nativeType);
        SDL_Event sdl{};
        sdl.type = lifecycleCase.nativeType;
        sdl.window.windowID = 29U;

        std::vector<Event> out;
        ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
        ASSERT_EQ(out.size(), 1U);
        EXPECT_EQ(out[0].type, lifecycleCase.expectedType);
        EXPECT_EQ(out[0].windowId, kConvertedWindowId);
    }
}

// ── Standard events produce exactly one output ───────────────────────────────

TEST(Sdl3EventConverter, QuitEvent) {
    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(MakeSdlQuitEvent(), out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].type, EventType::Quit);
    EXPECT_FALSE(out[0].windowId.IsValid());
}

TEST(Sdl3EventConverter, KeyDownEvent) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_KEY_DOWN;
    sdl.key.windowID = 1;
    sdl.key.key = SDLK_A;
    sdl.key.mod = SDL_KMOD_NONE;
    sdl.key.repeat = false;

    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].type, EventType::KeyDown);
    EXPECT_EQ(out[0].data.key.key, static_cast<std::int32_t>(SDLK_A));
    EXPECT_FALSE(out[0].data.key.repeat);
}

TEST(Sdl3EventConverter, KeyDownNormalizesModifierFlags) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_KEY_DOWN;
    sdl.key.windowID = 1;
    sdl.key.key = SDLK_A;
    sdl.key.mod = SDL_KMOD_CTRL | SDL_KMOD_SHIFT;
    sdl.key.repeat = false;

    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_TRUE(out[0].data.key.modifiers.Has(KeyModifier::Ctrl));
    EXPECT_TRUE(out[0].data.key.modifiers.Has(KeyModifier::Shift));
    EXPECT_FALSE(out[0].data.key.modifiers.Has(KeyModifier::Alt));
    EXPECT_FALSE(out[0].data.key.modifiers.Has(KeyModifier::Gui));
}

TEST(Sdl3EventConverter, MouseWheelEvent) {
    SDL_Event sdl{};
    sdl.type = SDL_EVENT_MOUSE_WHEEL;
    sdl.wheel.windowID = 1;
    sdl.wheel.x = 0.0f;
    sdl.wheel.y = 3.0f;
    sdl.wheel.mouse_x = 18.0F;
    sdl.wheel.mouse_y = 12.5F;

    std::vector<Event> out;
    ASSERT_TRUE(ConvertForTest(sdl, out, WindowLogicalPosition{.x = -100, .y = 40}).IsOk());
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].type, EventType::MouseWheel);
    EXPECT_FLOAT_EQ(out[0].data.mouseWheel.dy, 3.0f);
    EXPECT_TRUE(out[0].data.mouseWheel.position.hasLocal);
    EXPECT_FLOAT_EQ(out[0].data.mouseWheel.position.local.x, 18.0F);
    EXPECT_FLOAT_EQ(out[0].data.mouseWheel.position.local.y, 12.5F);
    EXPECT_TRUE(out[0].data.mouseWheel.position.hasDesktop);
    EXPECT_FLOAT_EQ(out[0].data.mouseWheel.position.desktop.x, -82.0F);
    EXPECT_FLOAT_EQ(out[0].data.mouseWheel.position.desktop.y, 52.5F);
}

TEST(Sdl3EventConverter, ZeroWindowFocusInputsAreClassifiedAsExpectedUnownedInput) {
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    EXPECT_TRUE(IsUnownedInputEvent(motion));

    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    EXPECT_TRUE(IsUnownedInputEvent(button));

    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    EXPECT_TRUE(IsUnownedInputEvent(wheel));

    motion.motion.windowID = 7;
    EXPECT_FALSE(IsUnownedInputEvent(motion));

    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    EXPECT_TRUE(IsUnownedInputEvent(key));
    key.type = SDL_EVENT_KEY_UP;
    EXPECT_TRUE(IsUnownedInputEvent(key));
    key.key.windowID = 7;
    EXPECT_FALSE(IsUnownedInputEvent(key));

    SDL_Event resize{};
    resize.type = SDL_EVENT_WINDOW_RESIZED;
    EXPECT_FALSE(IsUnownedInputEvent(resize));
}

TEST(Sdl3EventConverter, UnexpectedZeroWindowTargetIncludesEventTypeDiagnostic) {
    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    std::vector<Event> out;

    auto converted = ConvertForTest(key, out);

    ASSERT_TRUE(converted.IsErr());
    EXPECT_NE(std::string(converted.GetError().Message()).find("key-down"), std::string::npos);
}

// ── Queue overflow becomes explicit Err ──────────────────────────────────────
// Verifies the converter→queue-push overflow propagation path:
//   ConvertEvent produces events, they are pushed into a bounded EventQueue,
//   and when the queue is full the next PushCoalescing returns an explicit Result::Err.
// This mirrors exactly the loop in Platform::PollEvents (platform.cpp):
//   auto pushResult = impl_->eventQueue_.PushCoalescing(event);
//   if (pushResult.IsErr()) { hadError = true; ... }
// test_event_queue.cpp Test 5 verifies Push isolation only; this test verifies
// the full converter→queue integration path, as required by the E1 spec.

TEST(Sdl3EventConverter, QueueOverflow_ExplicitError) {
    // Create a queue with capacity 2 — small enough to overflow in this test
    // using events that ConvertEvent produces, no SDL_Init required.
    EventQueue q(2);

    // Convert three separate quit events (SDL_EVENT_QUIT → one Quit event each).
    // The first two pushes must succeed; the third must return Err(PoolExhausted).
    SDL_Event sdlQuit = MakeSdlQuitEvent();

    std::vector<Event> out1;
    ASSERT_TRUE(ConvertForTest(sdlQuit, out1).IsOk());
    ASSERT_EQ(out1.size(), 1u);

    std::vector<Event> out2;
    ASSERT_TRUE(ConvertForTest(sdlQuit, out2).IsOk());
    ASSERT_EQ(out2.size(), 1u);

    std::vector<Event> out3;
    ASSERT_TRUE(ConvertForTest(sdlQuit, out3).IsOk());
    ASSERT_EQ(out3.size(), 1u);

    // Push first two events — must succeed.
    auto r1 = q.PushCoalescing(out1[0]);
    EXPECT_TRUE(r1.IsOk()) << "First push should succeed";

    auto r2 = q.PushCoalescing(out2[0]);
    EXPECT_TRUE(r2.IsOk()) << "Second push should succeed";

    // Queue is now full (count == capacity == 2).
    EXPECT_EQ(q.GetCount(), 2u);
    EXPECT_EQ(q.GetCapacity(), 2u);

    // Third push — queue overflow must return explicit Err, not silently drop.
    auto r3 = q.PushCoalescing(out3[0]);
    EXPECT_TRUE(r3.IsErr()) << "Overflow push must return Err";

    // The queue count must remain 2 — overflow event was not added.
    EXPECT_EQ(q.GetCount(), 2u);
}

// ── Window text-input lifecycle (unit-testable paths) ────────────────────────
// The Window is backed by SDL_Window*.  A default-constructed Window has no
// impl, so all fallible operations must return Err (not crash, not return Ok).

TEST(WindowTextInput, UninitializedWindow_SetEnabledReturnsErr) {
    duct::platform::Window win;
    EXPECT_TRUE(win.SetTextInputEnabled(true).IsErr());
    EXPECT_TRUE(win.SetTextInputEnabled(false).IsErr());
}

TEST(WindowTextInput, UninitializedWindow_IsTextInputEnabledReturnsErr) {
    duct::platform::Window win;
    EXPECT_TRUE(win.IsTextInputEnabled().IsErr());
}

TEST(WindowTextInput, UninitializedWindow_SetTextInputAreaReturnsErr) {
    duct::platform::Window win;
    duct::platform::TextInputRect rect{0, 0, 100, 20};
    EXPECT_TRUE(win.SetTextInputArea(rect, 0).IsErr());
}

TEST(WindowTextInput, UninitializedWindow_GetDisplayScaleReturnsErr) {
    // An uninitialised Window must return Err — NOT silently return 1.0f.
    duct::platform::Window win;
    auto result = win.GetDisplayScale();
    EXPECT_TRUE(result.IsErr());
}

TEST(WindowTextInput, UninitializedWindow_GetPixelDensityReturnsErr) {
    duct::platform::Window win;

    auto result = win.GetPixelDensity();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::NotInitialized);
}

// Note on SDL lifecycle tests (start/stop success path and SDL failure mapping):
// SDL_StartTextInput / SDL_StopTextInput / SDL_SetTextInputArea require a real
// SDL_Window*, which requires SDL_Init + SDL_CreateWindow.  These functions
// depend on a running OS display server and cannot run deterministically in
// headless CI on Windows without a virtual display.  The tests below open a real
// window via Platform::CreateWindow and GTEST_SKIP() when no display is
// available, mirroring the rendering integration suite (test_vulkan_clear).
//
// IME area high-DPI / logical-coordinate conversion is intentionally NOT tested
// here: the platform layer forwards the rect to SDL_SetTextInputArea in logical
// (window) coordinates verbatim (see platform.cpp Window::SetTextInputArea).
// Framebuffer->logical conversion belongs to the ImGui backend (E1), which
// receives framebuffer coords from ImGui and must convert before calling
// SetTextInputArea; that conversion is tested with the backend, not here.

namespace {

// Bring up a real Platform + Window for success-path lifecycle tests.
// Returns false (and leaves out-params untouched) when no display server is
// available, so callers GTEST_SKIP.  Platform is never default-constructed here
// (its defaulted default ctor would require the complete pimpl Impl in this TU);
// it is only ever move-constructed out of Platform::Create.
[[nodiscard]] static bool TryCreateLiveWindow(std::optional<duct::platform::Platform>& outPlatform,
                                              std::optional<duct::platform::Window>& outWindow) {
    auto platformResult = duct::platform::Platform::Create(duct::platform::InitDesc{});
    if (platformResult.IsErr())
        return false; // headless: no display server

    outPlatform.emplace(std::move(platformResult).Unwrap());

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "TextInputLifecycleTest";
    windowDesc.width = 320;
    windowDesc.height = 240;
    auto windowResult = outPlatform->CreateWindow(windowDesc);
    if (windowResult.IsErr())
        return false;

    outWindow.emplace(std::move(windowResult).Unwrap());
    return true;
}

} // namespace

TEST(WindowTextInputLive, StartStopSuccessPath) {
    std::optional<duct::platform::Platform> platform;
    std::optional<duct::platform::Window> window;
    if (!TryCreateLiveWindow(platform, window))
        GTEST_SKIP() << "No display server (headless); cannot create real SDL_Window.";

    // Enable text input — success path returns Ok and IsTextInputEnabled() flips true.
    auto enableResult = window->SetTextInputEnabled(true);
    EXPECT_TRUE(enableResult.IsOk())
        << (enableResult.IsErr() ? std::string(enableResult.GetError().Message()) : "");
    auto enabled = window->IsTextInputEnabled();
    ASSERT_TRUE(enabled.IsOk()) << enabled.GetError().Message();
    EXPECT_TRUE(enabled.Unwrap());

    // Disable text input — success path returns Ok and IsTextInputEnabled() flips false.
    auto disableResult = window->SetTextInputEnabled(false);
    EXPECT_TRUE(disableResult.IsOk())
        << (disableResult.IsErr() ? std::string(disableResult.GetError().Message()) : "");
    enabled = window->IsTextInputEnabled();
    ASSERT_TRUE(enabled.IsOk()) << enabled.GetError().Message();
    EXPECT_FALSE(enabled.Unwrap());
}

TEST(WindowTextInputLive, SetTextInputAreaSuccessPath) {
    std::optional<duct::platform::Platform> platform;
    std::optional<duct::platform::Window> window;
    if (!TryCreateLiveWindow(platform, window))
        GTEST_SKIP() << "No display server (headless); cannot create real SDL_Window.";

    // SetTextInputArea requires text input to be active first.
    ASSERT_TRUE(window->SetTextInputEnabled(true).IsOk());

    duct::platform::TextInputRect rect{10, 20, 120, 24};
    auto areaResult = window->SetTextInputArea(rect, /*cursorPos=*/5);
    EXPECT_TRUE(areaResult.IsOk())
        << (areaResult.IsErr() ? std::string(areaResult.GetError().Message()) : "");

    EXPECT_TRUE(window->SetTextInputEnabled(false).IsOk());
}

TEST(WindowTextInputLive, DisplayScaleSuccessPath) {
    std::optional<duct::platform::Platform> platform;
    std::optional<duct::platform::Window> window;
    if (!TryCreateLiveWindow(platform, window))
        GTEST_SKIP() << "No display server (headless); cannot create real SDL_Window.";

    // A real window on a real display must report a positive, finite scale —
    // never the 0.0f sentinel that maps to Err.
    auto scaleResult = window->GetDisplayScale();
    EXPECT_TRUE(scaleResult.IsOk())
        << (scaleResult.IsErr() ? std::string(scaleResult.GetError().Message()) : "");
    if (scaleResult.IsOk()) {
        EXPECT_GT(scaleResult.Unwrap(), 0.0f);
    }
}

TEST(WindowTextInputLive, PixelDensitySuccessPath) {
    std::optional<duct::platform::Platform> platform;
    std::optional<duct::platform::Window> window;
    if (!TryCreateLiveWindow(platform, window))
        GTEST_SKIP() << "No display server (headless); cannot create real SDL_Window.";

    auto density = window->GetPixelDensity();

    ASSERT_TRUE(density.IsOk()) << density.GetError().Message();
    EXPECT_GT(density.Unwrap(), 0.0F);
    EXPECT_TRUE(std::isfinite(density.Unwrap()));
}
