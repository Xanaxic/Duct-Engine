#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"
#include "tests/unit/dgui/dgui_test_viewport.h"

#include "engine/ui/editor_widgets/duct_color_picker.h"

#include <gtest/gtest.h>

namespace {

class ColorPickerTest : public ::testing::Test {
  protected:
    void SetUp() override { ASSERT_TRUE(fixture.Initialize().IsOk()); }

    auto Draw() -> duct::editor_widgets::ColorPickerResult {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(hostPosition);
        ImGui::SetNextWindowSize({800, 600});
        ImGui::Begin("color picker");
        ownerViewport = ImGui::GetWindowViewport()->ID;
        auto frame = duct::dgui::test::BeginFrame(runtime, fixture.ui).Unwrap();
        auto canvas = duct::dgui::Canvas::Create(frame).Unwrap();
        auto result = duct::editor_widgets::ColorPicker(
            frame.Context(), canvas,
            {.id = {.value = "test.color"}, .rect = swatch, .value = value, .editing = editing},
            state);
        EXPECT_TRUE(result.IsOk()) << (result.IsErr() ? result.GetError().Message() : "");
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

    duct::dgui::test::ImGuiContextGuard guard{800, 600};
    duct::tests::ui_draw::Context fixture;
    duct::dgui::Runtime runtime;
    duct::editor_widgets::ColorPickerState state;
    duct::math::float3 value{2, 1, 0};
    duct::dgui::Rect swatch{{20, 30}, {180, 58}};
    bool editing = false;
    ImVec2 hostPosition{};
    ImGuiID ownerViewport = 0;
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

TEST_F(ColorPickerTest, RgbKeyboardEntryPreservesHdrAndEscapeCancelsWhileEditing) {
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
    auto cancelled = Draw();
    EXPECT_TRUE(cancelled.cancelled);
    EXPECT_FALSE(cancelled.applied);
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
