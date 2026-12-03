#include "imgui_platform_input.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/input.h"
#include "engine/platform/window.h"
#include "imgui_platform_cursor_detail.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace duct::imgui_backend {

namespace {

// ImGuiMouseCursor_None is -1 and is not counted; Wait and Progress are covered
// by the 1.92.7 count below.
static_assert(ImGuiMouseCursor_COUNT == 11,
              "Update the ImGui-to-platform cursor mapping for the installed ImGui version");

// ── SDL3 keycode constants ──────────────────────────────────────────────────
// KeyData.key carries the raw SDL_Keycode value (the platform layer defines no
// keycode enum of its own).  These mirror SDL3/SDL_keycode.h; the backend must
// not include SDL headers, so the values are pinned here.  A static_assert in
// the .cpp would require the SDL header, so correctness is covered by the unit
// test that feeds known keycodes through the mapping.
enum : std::int32_t {
    kSdlkReturn = 0x0000000d,
    kSdlkEscape = 0x0000001b,
    kSdlkBackspace = 0x00000008,
    kSdlkTab = 0x00000009,
    kSdlkSpace = 0x00000020,
    kSdlkApostrophe = 0x00000027,
    kSdlkComma = 0x0000002c,
    kSdlkMinus = 0x0000002d,
    kSdlkPeriod = 0x0000002e,
    kSdlkSlash = 0x0000002f,
    kSdlk0 = 0x00000030,
    kSdlkSemicolon = 0x0000003b,
    kSdlkEquals = 0x0000003d,
    kSdlkLeftBracket = 0x0000005b,
    kSdlkBackslash = 0x0000005c,
    kSdlkRightBracket = 0x0000005d,
    kSdlkGrave = 0x00000060,
    kSdlkA = 0x00000061,
    kSdlkDelete = 0x0000007f,
    kSdlkCapsLock = 0x40000039,
    kSdlkF1 = 0x4000003a,
    kSdlkPrintScreen = 0x40000046,
    kSdlkScrollLock = 0x40000047,
    kSdlkPause = 0x40000048,
    kSdlkInsert = 0x40000049,
    kSdlkHome = 0x4000004a,
    kSdlkPageUp = 0x4000004b,
    kSdlkEnd = 0x4000004d,
    kSdlkPageDown = 0x4000004e,
    kSdlkRight = 0x4000004f,
    kSdlkLeft = 0x40000050,
    kSdlkDown = 0x40000051,
    kSdlkUp = 0x40000052,
    kSdlkKpEnter = 0x40000058,
    kSdlkKp1 = 0x40000059,
    kSdlkKp0 = 0x40000062,
    kSdlkLCtrl = 0x400000e0,
    kSdlkLShift = 0x400000e1,
    kSdlkLAlt = 0x400000e2,
    kSdlkLGui = 0x400000e3,
    kSdlkRCtrl = 0x400000e4,
    kSdlkRShift = 0x400000e5,
    kSdlkRAlt = 0x400000e6,
    kSdlkRGui = 0x400000e7,
};

// SDL3 key-modifier bitmask values (SDL_KMOD_*).
enum : std::uint16_t {
    kKmodLShift = 0x0001,
    kKmodRShift = 0x0002,
    kKmodLCtrl = 0x0040,
    kKmodRCtrl = 0x0080,
    kKmodLAlt = 0x0100,
    kKmodRAlt = 0x0200,
    kKmodLGui = 0x0400,
    kKmodRGui = 0x0800,
};

// SDL3 mouse button ids (SDL_BUTTON_*): LEFT=1, MIDDLE=2, RIGHT=3, X1=4, X2=5.
enum : std::uint8_t {
    kSdlButtonLeft = 1,
    kSdlButtonMiddle = 2,
    kSdlButtonRight = 3,
    kSdlButtonX1 = 4,
    kSdlButtonX2 = 5,
};

[[nodiscard]] auto MapKey(std::int32_t key) -> ImGuiKey {
    // Letters a..z -> ImGuiKey_A..Z (SDL letter keycodes are lowercase ascii).
    if (key >= kSdlkA && key < kSdlkA + 26) {
        return static_cast<ImGuiKey>(ImGuiKey_A + (key - kSdlkA));
    }
    // Digits 0..9 -> ImGuiKey_0..9.
    if (key >= kSdlk0 && key < kSdlk0 + 10) {
        return static_cast<ImGuiKey>(ImGuiKey_0 + (key - kSdlk0));
    }
    // Function keys F1..F12.
    if (key >= kSdlkF1 && key < kSdlkF1 + 12) {
        return static_cast<ImGuiKey>(ImGuiKey_F1 + (key - kSdlkF1));
    }
    // Keypad 1..9 then 0 (SDL lays KP_1..KP_9 contiguously, KP_0 after).
    if (key >= kSdlkKp1 && key < kSdlkKp1 + 9) {
        return static_cast<ImGuiKey>(ImGuiKey_Keypad1 + (key - kSdlkKp1));
    }

    switch (key) {
    case kSdlkReturn:
        return ImGuiKey_Enter;
    case kSdlkEscape:
        return ImGuiKey_Escape;
    case kSdlkBackspace:
        return ImGuiKey_Backspace;
    case kSdlkTab:
        return ImGuiKey_Tab;
    case kSdlkSpace:
        return ImGuiKey_Space;
    case kSdlkApostrophe:
        return ImGuiKey_Apostrophe;
    case kSdlkComma:
        return ImGuiKey_Comma;
    case kSdlkMinus:
        return ImGuiKey_Minus;
    case kSdlkPeriod:
        return ImGuiKey_Period;
    case kSdlkSlash:
        return ImGuiKey_Slash;
    case kSdlkSemicolon:
        return ImGuiKey_Semicolon;
    case kSdlkEquals:
        return ImGuiKey_Equal;
    case kSdlkLeftBracket:
        return ImGuiKey_LeftBracket;
    case kSdlkBackslash:
        return ImGuiKey_Backslash;
    case kSdlkRightBracket:
        return ImGuiKey_RightBracket;
    case kSdlkGrave:
        return ImGuiKey_GraveAccent;
    case kSdlkDelete:
        return ImGuiKey_Delete;
    case kSdlkCapsLock:
        return ImGuiKey_CapsLock;
    case kSdlkPrintScreen:
        return ImGuiKey_PrintScreen;
    case kSdlkScrollLock:
        return ImGuiKey_ScrollLock;
    case kSdlkPause:
        return ImGuiKey_Pause;
    case kSdlkInsert:
        return ImGuiKey_Insert;
    case kSdlkHome:
        return ImGuiKey_Home;
    case kSdlkPageUp:
        return ImGuiKey_PageUp;
    case kSdlkEnd:
        return ImGuiKey_End;
    case kSdlkPageDown:
        return ImGuiKey_PageDown;
    case kSdlkRight:
        return ImGuiKey_RightArrow;
    case kSdlkLeft:
        return ImGuiKey_LeftArrow;
    case kSdlkDown:
        return ImGuiKey_DownArrow;
    case kSdlkUp:
        return ImGuiKey_UpArrow;
    case kSdlkKpEnter:
        return ImGuiKey_KeypadEnter;
    case kSdlkKp0:
        return ImGuiKey_Keypad0;
    case kSdlkLCtrl:
        return ImGuiKey_LeftCtrl;
    case kSdlkLShift:
        return ImGuiKey_LeftShift;
    case kSdlkLAlt:
        return ImGuiKey_LeftAlt;
    case kSdlkLGui:
        return ImGuiKey_LeftSuper;
    case kSdlkRCtrl:
        return ImGuiKey_RightCtrl;
    case kSdlkRShift:
        return ImGuiKey_RightShift;
    case kSdlkRAlt:
        return ImGuiKey_RightAlt;
    case kSdlkRGui:
        return ImGuiKey_RightSuper;
    default:
        return ImGuiKey_None;
    }
}

[[nodiscard]] auto MapMouseButton(std::uint8_t button) -> int {
    switch (button) {
    case kSdlButtonLeft:
        return 0;
    case kSdlButtonRight:
        return 1;
    case kSdlButtonMiddle:
        return 2;
    case kSdlButtonX1:
        return 3;
    case kSdlButtonX2:
        return 4;
    default:
        return -1;
    }
}

void UpdateModifiers(std::uint16_t mods) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, (mods & (kKmodLCtrl | kKmodRCtrl)) != 0);
    io.AddKeyEvent(ImGuiMod_Shift, (mods & (kKmodLShift | kKmodRShift)) != 0);
    io.AddKeyEvent(ImGuiMod_Alt, (mods & (kKmodLAlt | kKmodRAlt)) != 0);
    io.AddKeyEvent(ImGuiMod_Super, (mods & (kKmodLGui | kKmodRGui)) != 0);
}

void ImeCallback(ImGuiContext* /*ctx*/, ImGuiViewport* /*viewport*/, ImGuiPlatformImeData* data);

[[nodiscard]] auto MapMouseCursor(ImGuiMouseCursor cursor) -> Result<platform::CursorShape> {
    switch (cursor) {
    case ImGuiMouseCursor_Arrow:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::Arrow);
    case ImGuiMouseCursor_TextInput:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::TextInput);
    case ImGuiMouseCursor_ResizeAll:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::ResizeAll);
    case ImGuiMouseCursor_ResizeNS:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::ResizeNS);
    case ImGuiMouseCursor_ResizeEW:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::ResizeEW);
    case ImGuiMouseCursor_ResizeNESW:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::ResizeNESW);
    case ImGuiMouseCursor_ResizeNWSE:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::ResizeNWSE);
    case ImGuiMouseCursor_Hand:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::Hand);
    case ImGuiMouseCursor_Wait:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::Wait);
    case ImGuiMouseCursor_Progress:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::Progress);
    case ImGuiMouseCursor_NotAllowed:
        return Result<platform::CursorShape>::Ok(platform::CursorShape::NotAllowed);
    default:
        return Result<platform::CursorShape>::Err(
            ErrorCode::InvalidData, "Unknown ImGui mouse cursor", duct::ErrorSubsystem::Editor);
    }
}

} // namespace

// Per-context IME state, keyed off the ImGui IO BackendPlatformUserData slot.
// The shared backend state has one explicit owner and no callback-only allocation.
namespace {
detail::ImGuiImeRequestState* GetImeState() {
    ImGuiIO& io = ImGui::GetIO();
    auto* state = static_cast<detail::ImGuiPlatformBackendUserData*>(io.BackendPlatformUserData);
    return state != nullptr ? &state->ime : nullptr;
}

void ImeCallback(ImGuiContext* /*ctx*/, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
    auto* state = GetImeState();
    if (state == nullptr || data == nullptr) {
        return;
    }
    state->wantVisible = data->WantVisible;
    state->wantTextInput = data->WantTextInput;
    state->inputPosX = data->InputPos.x;
    state->inputPosY = data->InputPos.y;
    state->inputLineHeight = data->InputLineHeight;
    state->viewportId = viewport != nullptr ? viewport->ID : 0;
}
} // namespace

auto ImGuiPlatformInput::Initialize(ImGuiContext* context,
                                    detail::ImGuiPlatformBackendUserData* sharedPlatformState,
                                    bool useDesktopMouseCoordinates) -> Result<void> {
    if (initialized_) {
        return Result<void>::Err(ErrorCode::InvalidState, "ImGuiPlatformInput already initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (context == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "ImGuiPlatformInput: null ImGui context",
                                 duct::ErrorSubsystem::Editor);
    }

    ImGui::SetCurrentContext(context);
    ImGuiIO& io = ImGui::GetIO();
    io.BackendPlatformName = "duct_platform";
    io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;

    if (io.BackendPlatformUserData != nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ImGuiPlatformInput: BackendPlatformUserData is already owned",
                                 duct::ErrorSubsystem::Editor);
    }
    ownsPlatformState_ = sharedPlatformState == nullptr;
    io.BackendPlatformUserData = ownsPlatformState_ ? &fallbackPlatformState_ : sharedPlatformState;
    ImGui::GetPlatformIO().Platform_SetImeDataFn = &ImeCallback;
    useDesktopMouseCoordinates_ = useDesktopMouseCoordinates;

    initialized_ = true;
    return Result<void>::Ok();
}

ImGuiPlatformInput::~ImGuiPlatformInput() {
    Shutdown();
}

void ImGuiPlatformInput::Shutdown() noexcept {
    if (!initialized_) {
        return;
    }
    // Reclaim native text input before this generation's context and window detach. The last
    // UpdateImeState may have enabled it and no later frame will reconcile it.
    if (textInputActive_ && textInputWindow_ != nullptr) {
        static_cast<void>(textInputWindow_->SetTextInputEnabled(false));
    }
    ImGuiIO& io = ImGui::GetIO();
    ImGui::GetPlatformIO().Platform_SetImeDataFn = nullptr;
    io.BackendPlatformUserData = nullptr;
    io.BackendPlatformName = nullptr;
    io.BackendFlags &= ~ImGuiBackendFlags_HasMouseCursors;
    fallbackPlatformState_ = {};
    ownsPlatformState_ = false;
    useDesktopMouseCoordinates_ = false;
    textInputActive_ = false;
    textInputWindow_ = nullptr;
    ResetQueuedEvents();
    heldInputs_.clear();
    initialized_ = false;
}

void ImGuiPlatformInput::QueueEvent(const platform::Event& event) {
    static std::atomic<std::uint64_t> nextSequence{1};
    queuedEvents_.push_back({
        .sequence = nextSequence.fetch_add(1, std::memory_order_relaxed),
        .event = event,
        .applicationFocused =
            event.type != platform::EventType::WindowFocus || event.data.windowFocus.gained,
    });
}

auto ImGuiPlatformInput::TakeInputBatch() -> std::vector<InputEvent> {
    std::vector<InputEvent> batch;
    if (!submittedEvents_.empty()) {
        return batch;
    }
    // SetKeyboardFocusHere and tab navigation complete native activation on a later NewFrame.
    // Do not deliver a queued edit while InputText is still initializing that activation.
    if (GImGui->NavNextActivateId != 0 ||
        (GImGui->NavMoveSubmitted && (GImGui->NavMoveFlags & ImGuiNavMoveFlags_FocusApi) != 0))
        return batch;
    using ET = platform::EventType;
    while (!queuedEvents_.empty()) {
        const auto source = queuedEvents_.front();
        const auto& event = source.event;
        // A pointer transition must not follow keyboard/text input in the same native frame.
        const bool pointerBoundary = event.type == ET::MouseButtonDown ||
                                     event.type == ET::MouseButtonUp ||
                                     event.type == ET::WindowFocus;
        if (pointerBoundary && !batch.empty()) {
            break;
        }
        queuedEvents_.pop_front();
        batch.push_back(source);
        if (pointerBoundary) {
            break;
        }
        if (event.type == ET::KeyDown && !event.data.key.repeat) {
            const auto key = static_cast<platform::KeyCode>(event.data.key.key);
            const bool modifier =
                key == platform::KeyCode::LCtrl || key == platform::KeyCode::RCtrl ||
                key == platform::KeyCode::LShift || key == platform::KeyCode::RShift ||
                key == platform::KeyCode::LAlt || key == platform::KeyCode::RAlt;
            const bool editingCharacter = WantTextInput() && key != platform::KeyCode::Return &&
                                          key != platform::KeyCode::Escape &&
                                          key != platform::KeyCode::Tab;
            if (!modifier && !editingCharacter) {
                break;
            }
        }
    }
    return batch;
}

void ImGuiPlatformInput::DeferInputBatch(std::span<const InputEvent> events) {
    queuedEvents_.insert(queuedEvents_.begin(), events.begin(), events.end());
}

auto ImGuiPlatformInput::SubmitEvent(const InputEvent& event, InputDelivery delivery)
    -> Result<void> {
    if (delivery == InputDelivery::Deferred)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Deferred input must return to the source queue",
                                 ErrorSubsystem::Editor);
    const auto firstNative = GImGui->InputEventsNextEventId;
    auto nativeEvent = event.event;
    if (nativeEvent.type == platform::EventType::WindowFocus) {
        nativeEvent.data.windowFocus.gained = event.applicationFocused;
    }
    auto processed =
        delivery == InputDelivery::Native ? ProcessEvent(nativeEvent) : Result<void>::Ok();
    if (processed.IsErr()) {
        return processed;
    }
    const auto& nativeQueue = GImGui->InputEventsQueue;
    submittedEvents_.push_back(
        {event,
         nativeQueue.empty() ? std::nullopt
                             : std::optional<std::uint32_t>{nativeQueue.back().EventId},
         firstNative != GImGui->InputEventsNextEventId ? std::optional{firstNative}
                                                       : std::nullopt});
    submittedEvents_.back().source.popupOpen = event.popupOpen || !GImGui->OpenPopupStack.empty();
    submittedEvents_.back().source.productConsumed = delivery == InputDelivery::Handled;
    return Result<void>::Ok();
}

void ImGuiPlatformInput::CollectProcessedEvents() {
    processedEvents_.clear();
    const auto& nativeQueue = GImGui->InputEventsQueue;
    while (!submittedEvents_.empty()) {
        const auto& submitted = submittedEvents_.front();
        if (submitted.nativeFence &&
            std::any_of(nativeQueue.begin(), nativeQueue.end(), [&](const auto& event) {
                return event.EventId == *submitted.nativeFence;
            })) {
            break;
        }
        const auto& source = submitted.source;
        if (!source.productConsumed) {
            const auto& event = source.event;
            using ET = platform::EventType;
            const bool key = event.type == ET::KeyDown || event.type == ET::KeyUp;
            const bool mouse = event.type == ET::MouseButtonDown || event.type == ET::MouseButtonUp;
            if (key || mouse) {
                std::erase_if(heldInputs_, [&](const auto& held) {
                    return key ? held.type == ET::KeyDown && held.data.key.key == event.data.key.key
                               : held.type == ET::MouseButtonDown &&
                                     held.data.mouseButton.button == event.data.mouseButton.button;
                });
                if (event.type == ET::KeyDown || event.type == ET::MouseButtonDown)
                    heldInputs_.push_back(event);
            }
        }
        processedEvents_.push_back(submitted.source);
        processedEvents_.back().textEditing =
            GImGui->ActiveId != 0 && GImGui->InputTextState.ID == GImGui->ActiveId;
        submittedEvents_.pop_front();
    }
}

void ImGuiPlatformInput::CaptureKeyboardClaims() {
    for (auto& source : processedEvents_) {
        if (source.productConsumed || source.event.type != platform::EventType::KeyDown) {
            continue;
        }
        source.popupOpen = source.popupOpen || !GImGui->OpenPopupStack.empty();
        const auto key = MapKey(source.event.data.key.key);
        source.textEditing = source.textEditing || (GImGui->ActiveId != 0 &&
                                                    GImGui->InputTextState.ID == GImGui->ActiveId);
        source.keyboardClaimed =
            key != ImGuiKey_None && ImGui::GetKeyOwner(key) != ImGuiKeyOwner_NoOwner;
    }
}

void ImGuiPlatformInput::CancelInput(std::optional<platform::WindowId> window) noexcept {
    auto& io = ImGui::GetIO();
    if (!window) {
        ResetQueuedEvents();
        heldInputs_.clear();
        io.ClearEventsQueue();
        io.ClearInputKeys();
        io.ClearInputMouse();
        ImGui::ClearActiveID();
        GImGui->MovingWindow = nullptr;
        return;
    }
    const auto fromWindow = [&](const InputEvent& source) {
        return source.event.windowId == *window;
    };
    std::erase_if(queuedEvents_, fromWindow);
    std::erase_if(processedEvents_, fromWindow);
    // Remove only this source window's native translations, including a queued release.
    for (const auto& submitted : submittedEvents_) {
        if (!fromWindow(submitted.source) || !submitted.nativeFirst)
            continue;
        auto& queue = GImGui->InputEventsQueue;
        for (int i = queue.Size - 1; i >= 0; --i) {
            if (queue[i].EventId - *submitted.nativeFirst <=
                *submitted.nativeFence - *submitted.nativeFirst)
                queue.erase(queue.begin() + i);
        }
    }
    std::erase_if(submittedEvents_,
                  [&](const auto& submitted) { return fromWindow(submitted.source); });
    const auto releaseKey = [](ImGuiKey key) {
        if (key == ImGuiKey_None)
            return;
        auto* state = ImGui::GetKeyData(key);
        state->Down = false;
        state->AnalogValue = 0;
        state->DownDuration = state->DownDurationPrev = -1;
    };
    for (const auto& held : heldInputs_) {
        if (held.windowId != *window)
            continue;
        if (held.type == platform::EventType::KeyDown) {
            releaseKey(MapKey(held.data.key.key));
        } else {
            const int button = MapMouseButton(held.data.mouseButton.button);
            if (button >= 0) {
                io.MouseDown[button] = io.MouseClicked[button] = io.MouseReleased[button] = false;
                io.MouseDownDuration[button] = io.MouseDownDurationPrev[button] = -1;
                releaseKey(static_cast<ImGuiKey>(ImGuiKey_MouseLeft + button));
            }
        }
    }
    std::erase_if(heldInputs_, [&](const auto& held) { return held.windowId == *window; });
    // Modifier aliases derive from the remaining left/right keys, never from an unrelated window.
    io.KeyCtrl = ImGui::IsKeyDown(ImGuiKey_LeftCtrl) || ImGui::IsKeyDown(ImGuiKey_RightCtrl);
    io.KeyShift = ImGui::IsKeyDown(ImGuiKey_LeftShift) || ImGui::IsKeyDown(ImGuiKey_RightShift);
    io.KeyAlt = ImGui::IsKeyDown(ImGuiKey_LeftAlt) || ImGui::IsKeyDown(ImGuiKey_RightAlt);
    io.KeySuper = ImGui::IsKeyDown(ImGuiKey_LeftSuper) || ImGui::IsKeyDown(ImGuiKey_RightSuper);
    io.KeyMods = (io.KeyCtrl ? ImGuiMod_Ctrl : 0) | (io.KeyShift ? ImGuiMod_Shift : 0) |
                 (io.KeyAlt ? ImGuiMod_Alt : 0) | (io.KeySuper ? ImGuiMod_Super : 0);
    for (const auto mod : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt, ImGuiMod_Super}) {
        if ((io.KeyMods & mod) == 0)
            releaseKey(static_cast<ImGuiKey>(mod));
    }
    const auto belongs = [&](ImGuiWindow* native) {
        const auto* host =
            native ? static_cast<platform::Window*>(native->Viewport->PlatformHandle) : nullptr;
        return host && host->Id() == *window;
    };
    if (belongs(GImGui->ActiveIdWindow))
        ImGui::ClearActiveID();
    if (belongs(GImGui->MovingWindow))
        GImGui->MovingWindow = nullptr;
}

void ImGuiPlatformInput::ResetQueuedEvents() noexcept {
    queuedEvents_.clear();
    submittedEvents_.clear();
    processedEvents_.clear();
}

auto ImGuiPlatformInput::ProcessEvent(const platform::Event& event) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiPlatformInput not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGuiIO& io = ImGui::GetIO();

    switch (event.type) {
    case platform::EventType::MouseMove:
        if (useDesktopMouseCoordinates_ && event.data.mouseMove.position.hasDesktop) {
            io.AddMousePosEvent(event.data.mouseMove.position.desktop.x,
                                event.data.mouseMove.position.desktop.y);
        } else if (!useDesktopMouseCoordinates_ && event.data.mouseMove.position.hasLocal) {
            io.AddMousePosEvent(event.data.mouseMove.position.local.x,
                                event.data.mouseMove.position.local.y);
        }
        break;
    case platform::EventType::MouseButtonDown:
    case platform::EventType::MouseButtonUp: {
        const int button = MapMouseButton(event.data.mouseButton.button);
        if (button >= 0) {
            if (useDesktopMouseCoordinates_ && event.data.mouseButton.position.hasDesktop) {
                io.AddMousePosEvent(event.data.mouseButton.position.desktop.x,
                                    event.data.mouseButton.position.desktop.y);
            } else if (!useDesktopMouseCoordinates_ && event.data.mouseButton.position.hasLocal) {
                io.AddMousePosEvent(event.data.mouseButton.position.local.x,
                                    event.data.mouseButton.position.local.y);
            }
            io.AddMouseButtonEvent(button, event.type == platform::EventType::MouseButtonDown);
        }
        break;
    }
    case platform::EventType::MouseWheel:
        if (useDesktopMouseCoordinates_ && event.data.mouseWheel.position.hasDesktop) {
            io.AddMousePosEvent(event.data.mouseWheel.position.desktop.x,
                                event.data.mouseWheel.position.desktop.y);
        } else if (!useDesktopMouseCoordinates_ && event.data.mouseWheel.position.hasLocal) {
            io.AddMousePosEvent(event.data.mouseWheel.position.local.x,
                                event.data.mouseWheel.position.local.y);
        }
        io.AddMouseWheelEvent(event.data.mouseWheel.dx, event.data.mouseWheel.dy);
        break;
    case platform::EventType::KeyDown:
    case platform::EventType::KeyUp: {
        UpdateModifiers(event.data.key.mods);
        const ImGuiKey key = MapKey(event.data.key.key);
        if (key != ImGuiKey_None) {
            io.AddKeyEvent(key, event.type == platform::EventType::KeyDown);
        }
        break;
    }
    case platform::EventType::TextInput:
        // utf8 is guaranteed NUL-terminated by the converter.
        io.AddInputCharactersUTF8(event.data.textInput.utf8);
        break;
    case platform::EventType::WindowFocus:
        io.AddFocusEvent(event.data.windowFocus.gained);
        break;
    default:
        // Quit/Resize/DisplayScale etc. are not ImGui IO input events.
        break;
    }
    return Result<void>::Ok();
}

auto ImGuiPlatformInput::NewFrame(platform::Window& window, float deltaSeconds) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiPlatformInput not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!(deltaSeconds > 0.0f)) {
        return Result<void>::Err(ErrorCode::InvalidData, "NewFrame: deltaSeconds must be > 0",
                                 duct::ErrorSubsystem::Editor);
    }

    auto logicalResult = window.GetLogicalSize();
    if (logicalResult.IsErr()) {
        return Result<void>::Err(std::move(logicalResult).TakeError());
    }
    auto framebufferResult = window.GetFramebufferSize();
    if (framebufferResult.IsErr()) {
        return Result<void>::Err(std::move(framebufferResult).TakeError());
    }

    const auto [logicalW, logicalH] = logicalResult.Unwrap();
    const auto [fbW, fbH] = framebufferResult.Unwrap();

    ImGuiIO& io = ImGui::GetIO();
    io.DeltaTime = deltaSeconds;
    io.DisplaySize = ImVec2(static_cast<float>(logicalW), static_cast<float>(logicalH));

    if (logicalW > 0 && logicalH > 0) {
        const float scaleX = static_cast<float>(fbW) / static_cast<float>(logicalW);
        const float scaleY = static_cast<float>(fbH) / static_cast<float>(logicalH);
        io.DisplayFramebufferScale = ImVec2(scaleX, scaleY);
    } else {
        io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    }

    // Query display/content scale purely as a failure sentinel: a query error is
    // a hard error, never silently treated as 1.0 (spec §1.7).  The returned
    // content scale is intentionally NOT applied here — ImGui's framebuffer scale
    // is derived above from logical/framebuffer size, and font/style DPI scaling
    // is a later batch's concern.  Do not assume DPI scale feeds fonts or style.
    auto scaleResult = window.GetDisplayScale();
    if (scaleResult.IsErr()) {
        return Result<void>::Err(std::move(scaleResult).TakeError());
    }

    return Result<void>::Ok();
}

auto ImGuiPlatformInput::DesktopImeRectToWindowLogical(float inputPosX, float inputPosY,
                                                       float inputLineHeight, float viewportPosX,
                                                       float viewportPosY) -> LogicalRect {
    LogicalRect rect{};
    rect.x = static_cast<std::int32_t>(std::lround(inputPosX - viewportPosX));
    rect.y = static_cast<std::int32_t>(std::lround(inputPosY - viewportPosY));
    rect.w = 1;
    rect.h = (std::max)(static_cast<std::int32_t>(std::lround(inputLineHeight)), 1);
    return rect;
}

auto ImGuiPlatformInput::UpdateImeState(platform::Window& window, bool suppressNativeTextInput)
    -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiPlatformInput not initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGuiIO& io = ImGui::GetIO();

    const bool wantText = !suppressNativeTextInput && io.WantTextInput;
    if (wantText != textInputActive_) {
        auto enableResult = window.SetTextInputEnabled(wantText);
        if (enableResult.IsErr()) {
            return enableResult;
        }
        textInputActive_ = wantText;
        textInputWindow_ = wantText ? &window : nullptr;
    }

    if (!wantText) {
        return Result<void>::Ok();
    }

    const auto* platformState =
        static_cast<const detail::ImGuiPlatformBackendUserData*>(io.BackendPlatformUserData);
    const auto* state = platformState != nullptr ? &platformState->ime : nullptr;
    if (state == nullptr || !state->wantVisible) {
        return Result<void>::Ok();
    }

    const LogicalRect rect =
        DesktopImeRectToWindowLogical(state->inputPosX, state->inputPosY, state->inputLineHeight);
    platform::TextInputRect area{};
    area.x = rect.x;
    area.y = rect.y;
    area.width = std::max(rect.w, 1);
    area.height = std::max(rect.h, 1);
    return window.SetTextInputArea(area, /*cursorPos=*/0);
}

auto detail::BuildCursorRequest(int imguiMouseCursor, bool mouseDrawCursor,
                                bool noMouseCursorChange) -> Result<OptionalPlatformCursorRequest> {
    if (noMouseCursorChange) {
        return Result<OptionalPlatformCursorRequest>::Ok(std::nullopt);
    }

    PlatformCursorRequest request{};
    const auto cursor = static_cast<ImGuiMouseCursor>(imguiMouseCursor);
    if (mouseDrawCursor || cursor == ImGuiMouseCursor_None) {
        request.visible = false;
        request.shape = std::nullopt;
        return Result<OptionalPlatformCursorRequest>::Ok(request);
    }

    auto shapeResult = MapMouseCursor(cursor);
    if (shapeResult.IsErr()) {
        return Result<OptionalPlatformCursorRequest>::Err(std::move(shapeResult).TakeError());
    }

    request.visible = true;
    request.shape = shapeResult.Unwrap();
    return Result<OptionalPlatformCursorRequest>::Ok(request);
}

auto ImGuiPlatformInput::UpdateMouseCursor(platform::Window& window) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "ImGuiPlatformInput not initialized",
                                 duct::ErrorSubsystem::Editor);
    }

    ImGuiIO& io = ImGui::GetIO();
    const bool noMouseCursorChange = (io.ConfigFlags & ImGuiConfigFlags_NoMouseCursorChange) != 0;
    auto requestResult = detail::BuildCursorRequest(ImGui::GetMouseCursor(), io.MouseDrawCursor,
                                                    noMouseCursorChange);
    if (requestResult.IsErr()) {
        return Result<void>::Err(std::move(requestResult).TakeError());
    }

    const detail::OptionalPlatformCursorRequest request = requestResult.Unwrap();
    if (!request.has_value()) {
        return Result<void>::Ok();
    }

    if (!request->visible) {
        return window.SetCursorVisible(false);
    }

    if (request->shape.has_value()) {
        auto shapeResult = window.SetCursorShape(*request->shape);
        if (shapeResult.IsErr()) {
            return shapeResult;
        }
    }
    return window.SetCursorVisible(true);
}

bool ImGuiPlatformInput::WantCaptureMouse() const noexcept {
    if (!initialized_) {
        return false;
    }
    return ImGui::GetIO().WantCaptureMouse;
}

bool ImGuiPlatformInput::WantCaptureKeyboard() const noexcept {
    if (!initialized_) {
        return false;
    }
    return ImGui::GetIO().WantCaptureKeyboard;
}

bool ImGuiPlatformInput::WantTextInput() const noexcept {
    if (!initialized_) {
        return false;
    }
    return ImGui::GetIO().WantTextInput;
}

} // namespace duct::imgui_backend
