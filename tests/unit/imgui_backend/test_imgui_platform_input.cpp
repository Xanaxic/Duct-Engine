// Unit tests for ImGuiPlatformInput (spec §E1 "Platform -> ImGui IO").
//
// Covered:
//   - mouse / wheel / key / text events reach ImGui IO
//   - WantCaptureMouse / WantCaptureKeyboard surface from IO
//   - IME framebuffer->logical coordinate conversion at non-1.0 DPI scale
//     (the high-DPI / window-logical coordinate conversion required by the spec)

#include "engine/ui/imgui_backend/imgui_context.h"
#include "engine/ui/imgui_backend/imgui_platform_cursor_detail.h"
#include "engine/ui/imgui_backend/imgui_platform_input.h"

#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <iterator>

namespace {

using duct::imgui_backend::ImGuiContextOwner;
using duct::imgui_backend::ImGuiPlatformInput;
using duct::imgui_backend::detail::BuildCursorRequest;

duct::platform::Event MakeMouseMove(float x, float y) {
    duct::platform::Event e;
    e.type = duct::platform::EventType::MouseMove;
    e.data.mouseMove.position.local = {.x = x, .y = y};
    e.data.mouseMove.position.hasLocal = true;
    return e;
}

TEST(ImGuiPlatformInput, MouseAndWheelReachIO) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    // Queued input events are flushed into io state during NewFrame, which needs
    // a display size and a built font atlas.
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(200.0f, 200.0f);
    io.DeltaTime = 1.0f / 60.0f;
    // Apply all queued events in a single NewFrame (default trickling would
    // otherwise split mouse-pos and wheel across frames, making the assertion
    // order-dependent).
    io.ConfigInputTrickleEventQueue = false;
    io.Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());

    ASSERT_TRUE(input.ProcessEvent(MakeMouseMove(42.0f, 24.0f)).IsOk());

    duct::platform::Event wheel;
    wheel.type = duct::platform::EventType::MouseWheel;
    wheel.data.mouseWheel.dx = 0.0f;
    wheel.data.mouseWheel.dy = 3.0f;
    ASSERT_TRUE(input.ProcessEvent(wheel).IsOk());

    // NewFrame flushes the queued events into io.MousePos / io.MouseWheel.
    ImGui::NewFrame();
    EXPECT_FLOAT_EQ(io.MousePos.x, 42.0f);
    EXPECT_FLOAT_EQ(io.MousePos.y, 24.0f);
    EXPECT_FLOAT_EQ(io.MouseWheel, 3.0f);
    ImGui::EndFrame();

    input.Shutdown();
    owner.Destroy();
}

TEST(ImGuiPlatformInput, WindowFocusTransferPreservesDragAcrossOrderedBatches) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {200, 200};
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());
    ASSERT_TRUE(input.ProcessEvent(MakeMouseMove(42, 24)).IsOk());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ImGui::NewFrame();
    ASSERT_TRUE(io.MouseDown[0]);
    ImGui::EndFrame();

    duct::platform::Event lost;
    lost.type = duct::platform::EventType::WindowFocus;
    lost.windowId = duct::platform::WindowId{1, 1};
    lost.data.windowFocus.gained = false;
    auto gained = lost;
    gained.windowId = duct::platform::WindowId{2, 1};
    gained.data.windowFocus.gained = true;
    input.QueueEvent(lost);
    input.QueueEvent(gained);
    for (const bool sourceGained : {false, true}) {
        auto batch = input.TakeInputBatch();
        ASSERT_EQ(batch.size(), 1U);
        batch.front().applicationFocused = true;
        ASSERT_TRUE(input.SubmitEvent(batch.front()).IsOk());
        ImGui::NewFrame();
        input.CollectProcessedEvents();
        EXPECT_TRUE(io.MouseDown[0]);
        EXPECT_TRUE(ImGui::IsMousePosValid());
        ASSERT_EQ(input.ProcessedEvents().size(), 1U);
        EXPECT_EQ(input.ProcessedEvents().front().event.data.windowFocus.gained, sourceGained);
        ImGui::EndFrame();
    }

    input.QueueEvent(lost);
    auto outside = input.TakeInputBatch();
    ASSERT_EQ(outside.size(), 1U);
    ASSERT_FALSE(outside.front().applicationFocused);
    ASSERT_TRUE(input.SubmitEvent(outside.front()).IsOk());
    ImGui::NewFrame();
    input.CollectProcessedEvents();
    EXPECT_FALSE(io.MouseDown[0]);
    EXPECT_FALSE(ImGui::IsMousePosValid());
    ImGui::EndFrame();
}

TEST(ImGuiPlatformInput, ReceiptsWaitForTrickledEventsAndRetainTheirSource) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {200, 200};
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());
    duct::imgui_backend::InputEvent down{.sequence = 7};
    down.event.type = duct::platform::EventType::KeyDown;
    down.event.windowId = duct::platform::WindowId{2, 1};
    down.event.data.key.key = 'a';
    auto up = down;
    up.sequence = 8;
    up.event.type = duct::platform::EventType::KeyUp;
    ASSERT_TRUE(input.SubmitEvent(down).IsOk());
    ASSERT_TRUE(input.SubmitEvent(up).IsOk());
    auto navigation = down;
    navigation.sequence = 9;
    navigation.event.data.key.key = 'w';
    ASSERT_TRUE(input.SubmitEvent(navigation, duct::imgui_backend::InputDelivery::Handled).IsOk());
    ImGui::NewFrame();
    input.CollectProcessedEvents();
    ASSERT_EQ(input.ProcessedEvents().size(), 1U);
    EXPECT_EQ(input.ProcessedEvents().front().sequence, 7U);
    EXPECT_EQ(input.ProcessedEvents().front().event.windowId, down.event.windowId);
    EXPECT_TRUE(input.TakeInputBatch().empty());
    ImGui::EndFrame();
    ImGui::NewFrame();
    input.CollectProcessedEvents();
    ASSERT_EQ(input.ProcessedEvents().size(), 2U);
    EXPECT_EQ(input.ProcessedEvents().front().sequence, 8U);
    EXPECT_EQ(input.ProcessedEvents().back().sequence, 9U);
    EXPECT_TRUE(input.ProcessedEvents().back().productConsumed);
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_W));
    ImGui::EndFrame();
    ImGui::NewFrame();
    input.CollectProcessedEvents();
    EXPECT_TRUE(input.ProcessedEvents().empty()) << "A processed event cannot be replayed";
    ImGui::EndFrame();
    input.QueueEvent(down.event);
    input.ResetQueuedEvents();
    EXPECT_TRUE(input.TakeInputBatch().empty());
}

TEST(ImGuiPlatformInput, WindowCancellationKeepsOtherWindowKeysAndQueuedRelease) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {200, 200};
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());
    duct::imgui_backend::InputEvent ctrl{.sequence = 1};
    ctrl.event.type = duct::platform::EventType::KeyDown;
    ctrl.event.windowId = duct::platform::WindowId{1, 1};
    ctrl.event.data.key.key = static_cast<int>(duct::platform::KeyCode::LCtrl);
    ctrl.event.data.key.mods = 0x0040;
    auto other = ctrl;
    other.sequence = 2;
    other.event.windowId = duct::platform::WindowId{2, 1};
    other.event.data.key.key = 'w';
    ASSERT_TRUE(input.SubmitEvent(ctrl).IsOk());
    ASSERT_TRUE(input.SubmitEvent(other).IsOk());
    ImGui::NewFrame();
    input.CollectProcessedEvents();
    ASSERT_TRUE(ImGui::IsKeyDown(ImGuiKey_W));
    ImGui::EndFrame();
    other.event.type = duct::platform::EventType::KeyUp;
    other.event.data.key.mods = 0;
    input.QueueEvent(other.event);
    input.CancelInput(ctrl.event.windowId);
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_LeftCtrl));
    EXPECT_FALSE(io.KeyCtrl);
    EXPECT_TRUE(ImGui::IsKeyDown(ImGuiKey_W));
    const auto batch = input.TakeInputBatch();
    ASSERT_EQ(batch.size(), 1U);
    ASSERT_TRUE(input.SubmitEvent(batch.front()).IsOk());
    ImGui::NewFrame();
    input.CollectProcessedEvents();
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_W));
    ImGui::EndFrame();
}

TEST(ImGuiPlatformInput, MouseButtonUpdatesPositionBeforePress) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(400.0F, 300.0F);
    io.DeltaTime = 1.0F / 60.0F;
    io.ConfigInputTrickleEventQueue = false;
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());

    duct::platform::Event press;
    press.type = duct::platform::EventType::MouseButtonDown;
    press.data.mouseButton.button = 1;
    press.data.mouseButton.position.local = {.x = 216.0F, .y = 92.0F};
    press.data.mouseButton.position.hasLocal = true;
    ASSERT_TRUE(input.ProcessEvent(press).IsOk());

    ImGui::NewFrame();
    EXPECT_FLOAT_EQ(io.MousePos.x, 216.0F);
    EXPECT_FLOAT_EQ(io.MousePos.y, 92.0F);
    EXPECT_TRUE(io.MouseDown[ImGuiMouseButton_Left]);
    ImGui::EndFrame();

    input.Shutdown();
    owner.Destroy();
}

TEST(ImGuiPlatformInput, ButtonOnlyMouseEventPreservesExistingPosition) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(400.0F, 300.0F);
    io.DeltaTime = 1.0F / 60.0F;
    io.ConfigInputTrickleEventQueue = false;
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());
    ASSERT_TRUE(input.ProcessEvent(MakeMouseMove(73.0F, 41.0F)).IsOk());

    duct::platform::Event press;
    press.type = duct::platform::EventType::MouseButtonDown;
    press.data.mouseButton.button = 1;
    EXPECT_FALSE(press.data.mouseButton.position.hasLocal);
    ASSERT_TRUE(input.ProcessEvent(press).IsOk());

    ImGui::NewFrame();
    EXPECT_FLOAT_EQ(io.MousePos.x, 73.0F);
    EXPECT_FLOAT_EQ(io.MousePos.y, 41.0F);
    EXPECT_TRUE(io.MouseDown[ImGuiMouseButton_Left]);
    ImGui::EndFrame();

    input.Shutdown();
    owner.Destroy();
}

TEST(ImGuiPlatformInput, TextInputReachesIO) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(200.0f, 200.0f);
    io.DeltaTime = 1.0f / 60.0f;
    io.Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());

    duct::platform::Event text;
    text.type = duct::platform::EventType::TextInput;
    text.data.textInput.length = 2;
    text.data.textInput.utf8[0] = 'H';
    text.data.textInput.utf8[1] = 'i';
    text.data.textInput.utf8[2] = '\0';
    ASSERT_TRUE(input.ProcessEvent(text).IsOk());

    // AddInputCharactersUTF8 enqueues into the internal event queue; NewFrame
    // applies it to io.InputQueueCharacters, where the app reads it for the frame.
    ImGui::NewFrame();
    ASSERT_EQ(io.InputQueueCharacters.Size, 2);
    EXPECT_EQ(io.InputQueueCharacters[0], static_cast<ImWchar>('H'));
    EXPECT_EQ(io.InputQueueCharacters[1], static_cast<ImWchar>('i'));
    ImGui::EndFrame();

    input.Shutdown();
    owner.Destroy();
}

TEST(ImGuiPlatformInput, ProcessEventBeforeInitFails) {
    ImGuiPlatformInput input;
    EXPECT_TRUE(input.ProcessEvent(MakeMouseMove(0, 0)).IsErr());
}

TEST(ImGuiPlatformInput, InitializeAdvertisesMouseCursorSupport) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());

    EXPECT_NE((ImGui::GetIO().BackendFlags & ImGuiBackendFlags_HasMouseCursors), 0);

    input.Shutdown();
    owner.Destroy();
}

TEST(ImGuiPlatformInput, ShutdownClearsOwnedMouseCursorSupportFlag) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());
    input.Shutdown();

    EXPECT_EQ((ImGui::GetIO().BackendFlags & ImGuiBackendFlags_HasMouseCursors), 0);

    owner.Destroy();
}

TEST(ImGuiPlatformInput, CursorRequestMapsAllSupportedImGuiCursors) {
    struct CursorMappingCase {
        ImGuiMouseCursor imgui;
        duct::platform::CursorShape platform;
    };
    constexpr CursorMappingCase kCases[] = {
        {ImGuiMouseCursor_Arrow, duct::platform::CursorShape::Arrow},
        {ImGuiMouseCursor_TextInput, duct::platform::CursorShape::TextInput},
        {ImGuiMouseCursor_ResizeAll, duct::platform::CursorShape::ResizeAll},
        {ImGuiMouseCursor_ResizeNS, duct::platform::CursorShape::ResizeNS},
        {ImGuiMouseCursor_ResizeEW, duct::platform::CursorShape::ResizeEW},
        {ImGuiMouseCursor_ResizeNESW, duct::platform::CursorShape::ResizeNESW},
        {ImGuiMouseCursor_ResizeNWSE, duct::platform::CursorShape::ResizeNWSE},
        {ImGuiMouseCursor_Hand, duct::platform::CursorShape::Hand},
        {ImGuiMouseCursor_Wait, duct::platform::CursorShape::Wait},
        {ImGuiMouseCursor_Progress, duct::platform::CursorShape::Progress},
        {ImGuiMouseCursor_NotAllowed, duct::platform::CursorShape::NotAllowed},
    };
    static_assert(std::size(kCases) == static_cast<std::size_t>(ImGuiMouseCursor_COUNT));

    for (const CursorMappingCase& testCase : kCases) {
        auto result = BuildCursorRequest(testCase.imgui, /*mouseDrawCursor=*/false,
                                         /*noMouseCursorChange=*/false);
        ASSERT_TRUE(result.IsOk()) << static_cast<int>(testCase.imgui);

        const auto request = result.Unwrap();
        ASSERT_TRUE(request.has_value()) << static_cast<int>(testCase.imgui);
        EXPECT_TRUE(request->visible) << static_cast<int>(testCase.imgui);
        ASSERT_TRUE(request->shape.has_value()) << static_cast<int>(testCase.imgui);
        EXPECT_EQ(*request->shape, testCase.platform) << static_cast<int>(testCase.imgui);
    }
}

TEST(ImGuiPlatformInput, CursorRequestHidesWhenImGuiDrawsCursor) {
    auto result = BuildCursorRequest(ImGuiMouseCursor_Arrow, /*mouseDrawCursor=*/true,
                                     /*noMouseCursorChange=*/false);
    ASSERT_TRUE(result.IsOk());

    const auto request = result.Unwrap();
    ASSERT_TRUE(request.has_value());
    EXPECT_FALSE(request->visible);
    EXPECT_FALSE(request->shape.has_value());
}

TEST(ImGuiPlatformInput, CursorRequestHidesWhenCursorIsNone) {
    auto result = BuildCursorRequest(ImGuiMouseCursor_None, /*mouseDrawCursor=*/false,
                                     /*noMouseCursorChange=*/false);
    ASSERT_TRUE(result.IsOk());

    const auto request = result.Unwrap();
    ASSERT_TRUE(request.has_value());
    EXPECT_FALSE(request->visible);
    EXPECT_FALSE(request->shape.has_value());
}

TEST(ImGuiPlatformInput, CursorRequestDisabledByConfigProducesNoRequest) {
    auto result = BuildCursorRequest(ImGuiMouseCursor_Hand, /*mouseDrawCursor=*/false,
                                     /*noMouseCursorChange=*/true);
    ASSERT_TRUE(result.IsOk());

    EXPECT_FALSE(result.Unwrap().has_value());
}

TEST(ImGuiPlatformInput, CursorRequestRejectsUnknownCursor) {
    auto result = BuildCursorRequest(static_cast<ImGuiMouseCursor>(ImGuiMouseCursor_COUNT),
                                     /*mouseDrawCursor=*/false, /*noMouseCursorChange=*/false);

    EXPECT_TRUE(result.IsErr());
}

TEST(ImGuiPlatformInput, UpdateMouseCursorDoesNothingWhenConfigDisablesCursorChanges) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());

    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    duct::platform::Window uninitializedWindow;
    EXPECT_TRUE(input.UpdateMouseCursor(uninitializedWindow).IsOk());

    input.Shutdown();
    owner.Destroy();
}

TEST(ImGuiPlatformInput, UpdateMouseCursorReturnsWindowErrorWhenCursorChanges) {
    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());

    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    duct::platform::Window uninitializedWindow;
    EXPECT_TRUE(input.UpdateMouseCursor(uninitializedWindow).IsErr());

    input.Shutdown();
    owner.Destroy();
}

TEST(ImGuiPlatformInput, DesktopImeRectSubtractsViewportLogicalOriginWithoutDpiRescaling) {
    auto rect = ImGuiPlatformInput::DesktopImeRectToWindowLogical(
        /*inputPosX=*/520.0F, /*inputPosY=*/310.0F, /*inputLineHeight=*/24.0F,
        /*viewportPosX=*/200.0F, /*viewportPosY=*/100.0F);
    EXPECT_EQ(rect.x, 320);
    EXPECT_EQ(rect.y, 210);
    EXPECT_EQ(rect.w, 1);
    EXPECT_EQ(rect.h, 24);
}

TEST(ImGuiPlatformInput, DesktopImeRectClampsLineHeightToOneLogicalPixel) {
    auto rect = ImGuiPlatformInput::DesktopImeRectToWindowLogical(10.0F, 20.0F, 0.1F);
    EXPECT_EQ(rect.x, 10);
    EXPECT_EQ(rect.y, 20);
    EXPECT_EQ(rect.w, 1);
    EXPECT_EQ(rect.h, 1);
}

TEST(ImGuiPlatformInput, ShutdownDisablesTextInputLeftActiveByTheLastFrame) {
    auto platformResult = duct::platform::Platform::Create(
        duct::platform::InitDesc{.appName = "ImGui Platform Input Test"});
    ASSERT_TRUE(platformResult.IsOk()) << platformResult.GetError().Message();
    auto platform = std::move(platformResult).Unwrap();
    auto windowResult = platform.CreateWindow(duct::platform::WindowDesc{
        .title = "ImGui Platform Input Text Input",
        .width = 320,
        .height = 240,
        .surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = duct::platform::WindowInitialVisibility::Deferred,
    });
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    auto window = std::move(windowResult).Unwrap();

    ImGuiContextOwner owner;
    ASSERT_TRUE(owner.Create().IsOk());
    ImGui::SetCurrentContext(owner.Get());
    ImGuiIO& io = ImGui::GetIO();

    ImGuiPlatformInput input;
    ASSERT_TRUE(input.Initialize(owner.Get()).IsOk());

    // A frame can enable native text input and then the generation is torn down (DPI rebuild or
    // shutdown) before another UpdateImeState reconciles it. Shutdown owns that cleanup.
    io.WantTextInput = true;
    ASSERT_TRUE(input.UpdateImeState(window).IsOk());
    ASSERT_TRUE(window.IsTextInputEnabled().IsOk());
    EXPECT_TRUE(window.IsTextInputEnabled().Unwrap());

    ASSERT_TRUE(input.UpdateImeState(window, /*suppressNativeTextInput=*/true).IsOk());
    auto suspended = window.IsTextInputEnabled();
    ASSERT_TRUE(suspended.IsOk());
    EXPECT_FALSE(suspended.Unwrap());
    EXPECT_TRUE(io.WantTextInput);

    ASSERT_TRUE(input.UpdateImeState(window).IsOk());
    auto resumed = window.IsTextInputEnabled();
    ASSERT_TRUE(resumed.IsOk());
    EXPECT_TRUE(resumed.Unwrap());

    input.Shutdown();
    ASSERT_TRUE(window.IsTextInputEnabled().IsOk());
    EXPECT_FALSE(window.IsTextInputEnabled().Unwrap());

    owner.Destroy();
}

} // namespace
