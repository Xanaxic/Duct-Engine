#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"
#include "tests/unit/dgui/dgui_test_viewport.h"

#include "engine/ui/editor_widgets/duct_color_picker.h"

#include <algorithm>
#include <gtest/gtest.h>

namespace {

class ColorPickerTest : public ::testing::Test {
  protected:
    void SetUp() override { ASSERT_TRUE(fixture.Initialize().IsOk()); }

    auto Draw() -> duct::editor_widgets::ColorPickerResult {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(hostPosition);
        ImGui::SetNextWindowSize(hostSize);
        ImGui::Begin("color picker");
        ownerViewport = ImGui::GetWindowViewport()->ID;
        auto frame = duct::dgui::test::BeginFrame(runtime, fixture.ui).Unwrap();
        if (observeApply) {
            EXPECT_TRUE(frame.ObserveSemanticTarget("test.color.popup.apply").IsOk());
        }
        auto canvas = duct::dgui::Canvas::Create(frame).Unwrap();
        auto result = duct::editor_widgets::ColorPicker(
            frame.Context(), canvas,
            {.id = {.value = "test.color"}, .rect = swatch, .value = value, .editing = editing},
            state);
        EXPECT_TRUE(result.IsOk()) << (result.IsErr() ? result.GetError().Message() : "");
        if (observeApply) {
            auto target = frame.ObservedSemanticTarget();
            applyRect = target.IsOk() ? std::optional{target.Unwrap().logicalRect} : std::nullopt;
        }
        EXPECT_TRUE(frame.End().IsOk());
        ImGui::End();
        ImGui::Render();
        if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
            ImGui::UpdatePlatformWindows();
        auto edit = result.Unwrap();
        if (edit.began)
            editing = true;
        if (edit.changed)
            value = edit.value;
        if (edit.applied || edit.cancelled)
            editing = false;
        return edit;
    }

    auto Click(float x, float y) -> duct::editor_widgets::ColorPickerResult {
        duct::dgui::test::QueueMousePosition(x, y);
        Draw();
        duct::dgui::test::QueuePrimaryMouseButton(true);
        Draw();
        duct::dgui::test::QueuePrimaryMouseButton(false);
        return Draw();
    }

    auto Open() -> ImVec2 {
        Draw();
        auto opened =
            Click((swatch.min.x + swatch.max.x) * 0.5F, (swatch.min.y + swatch.max.y) * 0.5F);
        EXPECT_TRUE(opened.began);
        EXPECT_TRUE(opened.visible);
        EXPECT_FALSE(opened.changed);
        const auto name = duct::dgui::test::OpenPopupWindowName();
        EXPECT_TRUE(name.has_value());
        if (!name)
            return {};
        auto* popup = ImGui::FindWindowByName(name->c_str());
        Draw();
        return popup->Pos;
    }

    void EnterNumber(ImVec2 origin, int component, const char* text) {
        Click(origin.x + (component < 3 ? 220 : 300),
              origin.y + 99 + static_cast<float>(component % 3) * 27);
        duct::dgui::test::QueueKey(ImGuiMod_Ctrl, true);
        duct::dgui::test::QueueKey(ImGuiKey_A, true);
        Draw();
        duct::dgui::test::QueueKey(ImGuiKey_A, false);
        duct::dgui::test::QueueKey(ImGuiMod_Ctrl, false);
        Draw();
        duct::dgui::test::QueueText(text);
        Draw();
        duct::dgui::test::QueueKey(ImGuiKey_Enter, true);
        Draw();
        duct::dgui::test::QueueKey(ImGuiKey_Enter, false);
        Draw();
    }

    duct::dgui::test::ImGuiContextGuard guard{800, 600};
    duct::tests::ui_draw::Context fixture;
    duct::dgui::Runtime runtime;
    duct::editor_widgets::ColorPickerState state;
    duct::math::float3 value{2, 1, 0};
    duct::dgui::Rect swatch{{20, 30}, {180, 58}};
    bool editing = false;
    ImVec2 hostPosition{};
    ImVec2 hostSize{800, 600};
    ImGuiID ownerViewport = 0;
    bool observeApply = false;
    std::optional<duct::dgui::Rect> applyRect;
};

TEST_F(ColorPickerTest, HueDragPreservesHdrMagnitudeUntilExplicitApply) {
    const auto origin = Open();
    EXPECT_EQ(value, (duct::math::float3{2, 1, 0}));
    EXPECT_EQ(state.original, value);
    duct::dgui::test::QueueMousePosition(origin.x + 92, origin.y + 183);
    Draw();
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto preview = Draw();
    EXPECT_TRUE(preview.changed);
    EXPECT_FALSE(preview.applied);
    EXPECT_NEAR(value.x, 1, 1e-5F);
    EXPECT_NEAR(value.y, 2, 1e-5F);
    EXPECT_NEAR(value.z, 0, 1e-5F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    EXPECT_TRUE(Draw().visible);
    auto applied = Click(origin.x + 300, origin.y + 226);
    EXPECT_TRUE(applied.applied);
    EXPECT_FALSE(applied.visible);
    EXPECT_TRUE(state.popupId.empty());
}

TEST_F(ColorPickerTest, ValueZeroRoundTripPreservesSaturation) {
    value = {1, 0, 0};
    const auto origin = Open();
    EnterNumber(origin, 5, "0");
    EXPECT_EQ(value, (duct::math::float3{}));
    Draw();
    EnterNumber(origin, 5, "1");
    EXPECT_EQ(value, (duct::math::float3{1, 0, 0}));
    EXPECT_TRUE(Click(origin.x + 300, origin.y + 226).applied);
}

TEST_F(ColorPickerTest, SaturationCanBeAuthoredWhileBlackAndResetsOnReopen) {
    value = {};
    const auto origin = Open();
    EnterNumber(origin, 4, "1");
    Draw();
    EnterNumber(origin, 5, "1");
    EXPECT_EQ(value, (duct::math::float3{1, 0, 0}));
    EXPECT_TRUE(Click(origin.x + 220, origin.y + 226).cancelled);
    value = state.original;
    EXPECT_EQ(value, (duct::math::float3{}));
    const auto reopened = Open();
    EnterNumber(reopened, 5, "1");
    EXPECT_EQ(value, (duct::math::float3{1, 1, 1}));
}

TEST_F(ColorPickerTest, SmallOwnerAndResizeKeepScrollableInputsAndApplyAccessible) {
    duct::dgui::test::PlatformViewportFixture platform;
    hostPosition = {1100, 100};
    observeApply = true;
    swatch = {{1120, 130}, {1280, 158}};
    for (const float userScale : {1.0F, 1.25F}) {
        fixture.ui.scale = duct::ui_runtime::MakeScaleEnvironment(1, userScale).Unwrap();
        for (const auto smallSize : {ImVec2{260, 150}, ImVec2{160, 120}}) {
            for (const bool shrinkAfterOpen : {false, true}) {
                SCOPED_TRACE(::testing::Message()
                             << userScale << ", resize=" << shrinkAfterOpen
                             << ", size=" << smallSize.x << "," << smallSize.y);
                value = {2, 1, 0};
                hostSize = shrinkAfterOpen ? ImVec2{800, 600} : smallSize;
                Draw();
                Draw();
                Open();
                hostSize = smallSize;
                Draw();
                Draw();
                Draw();
                const auto name = duct::dgui::test::OpenPopupWindowName();
                ASSERT_TRUE(name.has_value());
                auto* popup = ImGui::FindWindowByName(name->c_str());
                const auto* owner = ImGui::FindViewportByID(ownerViewport);
                ASSERT_NE(owner, nullptr);
                EXPECT_EQ(popup->Viewport->ID, owner->ID);
                EXPECT_GE(popup->Pos.x, owner->WorkPos.x);
                EXPECT_GE(popup->Pos.y, owner->WorkPos.y);
                EXPECT_LE(popup->Pos.x + popup->Size.x, owner->WorkPos.x + owner->WorkSize.x);
                EXPECT_LE(popup->Pos.y + popup->Size.y, owner->WorkPos.y + owner->WorkSize.y);
                ASSERT_GE(popup->DC.ChildWindows.Size, 1);
                auto* body = popup->DC.ChildWindows[0];
                EXPECT_GT(body->ScrollMax.x, 0);
                EXPECT_GT(body->ScrollMax.y, 0);
                EXPECT_GE(body->ContentSize.x, 360 * userScale - 1);
                EXPECT_GE(body->ContentSize.y, 200 * userScale - 1);
                // Scroll the native container to the fixed-position V field, then actually edit it.
                ImGui::SetScrollX(body, 300 * userScale - body->InnerRect.GetWidth() * 0.5F);
                ImGui::SetScrollY(body, 153 * userScale -
                                            (body->InnerRect.GetHeight() - body->ScrollbarSizes.y) *
                                                0.5F);
                Draw();
                Draw();
                const auto origin = body->DC.CursorStartPos;
                Click(origin.x + 300 * userScale, origin.y + 153 * userScale);
                duct::dgui::test::QueueKey(ImGuiMod_Ctrl, true);
                duct::dgui::test::QueueKey(ImGuiKey_A, true);
                Draw();
                duct::dgui::test::QueueKey(ImGuiMod_Ctrl, false);
                duct::dgui::test::QueueKey(ImGuiKey_A, false);
                Draw();
                duct::dgui::test::QueueText("3");
                Draw();
                duct::dgui::test::QueueKey(ImGuiKey_Enter, true);
                Draw();
                duct::dgui::test::QueueKey(ImGuiKey_Enter, false);
                Draw();
                EXPECT_NEAR(std::max({value.x, value.y, value.z}), 3, 1e-5F);
                if (popup->DC.ChildWindows.Size == 2) {
                    auto* footer = popup->DC.ChildWindows[1];
                    EXPECT_GT(footer->ScrollMax.x, 0);
                    ImGui::SetScrollX(footer, footer->ScrollMax.x);
                    Draw();
                    Draw();
                }
                ASSERT_TRUE(applyRect.has_value());
                const float applyX = (applyRect->min.x + applyRect->max.x) * 0.5F;
                const float applyY = (applyRect->min.y + applyRect->max.y) * 0.5F;
                EXPECT_GE(applyX, owner->WorkPos.x);
                EXPECT_LT(applyX, owner->WorkPos.x + owner->WorkSize.x);
                EXPECT_GE(applyY, owner->WorkPos.y);
                EXPECT_LT(applyY, owner->WorkPos.y + owner->WorkSize.y);
                EXPECT_TRUE(Click(applyX, applyY).applied);
                EXPECT_FALSE(editing);
            }
        }
    }
}

TEST_F(ColorPickerTest, SaturationSquareDoesNotActivateHueRing) {
    const auto origin = Open();
    const float hue = state.hue;
    Click(origin.x + 92, origin.y + 112);
    EXPECT_FLOAT_EQ(state.hue, hue);
    EXPECT_NEAR(value.x, 0.5F, 1e-5F);
    EXPECT_NEAR(value.y, 0.375F, 1e-5F);
    EXPECT_NEAR(value.z, 0.25F, 1e-5F);
    auto cancelled = Click(origin.x + 220, origin.y + 226);
    EXPECT_TRUE(cancelled.cancelled);
    EXPECT_FALSE(cancelled.applied);
    EXPECT_EQ(state.original, (duct::math::float3{2, 1, 0}));
}

TEST_F(ColorPickerTest, OutsideClickAndEscapeCancelTheSession) {
    Open();
    Click(700, 500);
    auto closed = Draw();
    EXPECT_FALSE(editing);
    EXPECT_FALSE(closed.visible);
    EXPECT_TRUE(state.popupId.empty());
    Open();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    Draw();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    Draw();
    EXPECT_FALSE(editing);
    EXPECT_TRUE(state.popupId.empty());
}

TEST_F(ColorPickerTest, RgbKeyboardEntryPreservesHdrAndEscapeCancelsFieldBeforePopup) {
    const auto origin = Open();
    Click(origin.x + 220, origin.y + 100);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_A, true);
    Draw();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_A, false);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    Draw();
    ImGui::GetIO().AddInputCharactersUTF8("6.5");
    auto edited = Draw();
    EXPECT_TRUE(edited.changed);
    EXPECT_FLOAT_EQ(value.x, 6.5F);
    EXPECT_FLOAT_EQ(value.y, 1);
    EXPECT_FLOAT_EQ(value.z, 0);
    EXPECT_EQ(state.original, (duct::math::float3{2, 1, 0}));
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    auto fieldCancelled = Draw();
    EXPECT_FALSE(fieldCancelled.cancelled);
    EXPECT_FALSE(fieldCancelled.applied);
    EXPECT_TRUE(editing);
    EXPECT_FLOAT_EQ(value.x, 2);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    Draw();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    const auto cancelled = Draw();
    EXPECT_TRUE(cancelled.cancelled);
    EXPECT_FALSE(editing);
}

TEST_F(ColorPickerTest, EdgeSwatchKeepsEntirePaletteInsideViewport) {
    swatch = {{620, 532}, {780, 560}};
    const auto origin = Open();
    EXPECT_GE(origin.x, 0);
    EXPECT_GE(origin.y, 0);
    EXPECT_LE(origin.x + 360, 800);
    EXPECT_LE(origin.y + 252, 600);
}

TEST_F(ColorPickerTest, MultiViewportPaletteStaysInsideItsOwningWindow) {
    duct::dgui::test::PlatformViewportFixture platform;
    for (const float userScale : {1.0F, 1.25F}) {
        fixture.ui.scale = duct::ui_runtime::MakeScaleEnvironment(1.0F, userScale).Unwrap();
        SCOPED_TRACE(::testing::Message() << "scale=" << userScale);
        for (const auto position :
             {ImVec2{0, 0}, ImVec2{120, 80}, ImVec2{1100, 100}, ImVec2{-900, 80}}) {
            SCOPED_TRACE(::testing::Message() << position.x << "," << position.y);
            hostPosition = position;
            for (const auto corner :
                 {ImVec2{10, 40}, ImVec2{620, 40}, ImVec2{10, 532}, ImVec2{620, 532}}) {
                swatch = {{position.x + corner.x, position.y + corner.y},
                          {position.x + corner.x + 160, position.y + corner.y + 28}};
                Draw();
                Draw();
                const int viewportCount = ImGui::GetPlatformIO().Viewports.Size;
                Open();
                const auto name = duct::dgui::test::OpenPopupWindowName();
                ASSERT_TRUE(name.has_value());
                const auto* popup = ImGui::FindWindowByName(name->c_str());
                const auto* owner = ImGui::FindViewportByID(ownerViewport);
                ASSERT_NE(owner, nullptr);
                EXPECT_EQ(popup->Viewport->ID, owner->ID);
                EXPECT_EQ(ImGui::GetPlatformIO().Viewports.Size, viewportCount);
                EXPECT_GE(popup->Pos.x, owner->WorkPos.x);
                EXPECT_GE(popup->Pos.y, owner->WorkPos.y);
                EXPECT_LE(popup->Pos.x + popup->Size.x, owner->WorkPos.x + owner->WorkSize.x);
                EXPECT_LE(popup->Pos.y + popup->Size.y, owner->WorkPos.y + owner->WorkSize.y);
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
                Draw();
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
                Draw();
                ASSERT_FALSE(editing);
            }
        }
    }
}

} // namespace
