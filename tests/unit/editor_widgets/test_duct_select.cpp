#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/editor_widgets/duct_select.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <utility>

namespace {

inline constexpr std::array<duct::editor_widgets::SelectOptionDesc, 2> kOptions{{
    {.id = {.value = "debug"}, .label = "Debug"},
    {.id = {.value = "release"}, .label = "Release"},
}};

[[nodiscard]] auto MakeDesc() -> duct::editor_widgets::SelectDesc {
    return {
        .id = {.value = "test.ordinary_select"},
        .rect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 180.0F, .y = 62.0F}},
        .options = kOptions,
        .selectedOption = {.value = "debug"},
    };
}

[[nodiscard]] auto DrawSelect(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                              const duct::editor_widgets::SelectDesc& desc)
    -> duct::Result<duct::editor_widgets::SelectResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary select", 320.0F, 220.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::SelectResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::SelectResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::Select(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::SelectResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto FindOpenPopup() noexcept -> const ImGuiWindow* {
    if (GImGui == nullptr) {
        return nullptr;
    }
    for (const ImGuiWindow* window : GImGui->Windows) {
        if ((window->Flags & ImGuiWindowFlags_Popup) != 0) {
            return window;
        }
    }
    return nullptr;
}

} // namespace

TEST(DuctSelect, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto empty = MakeDesc();
    empty.options = {};
    auto emptyResult = duct::editor_widgets::Select(inactiveContext, inactiveCanvas, empty);
    ASSERT_TRUE(emptyResult.IsErr());
    EXPECT_EQ(emptyResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missing = MakeDesc();
    missing.selectedOption = {.value = "missing"};
    auto missingResult = duct::editor_widgets::Select(inactiveContext, inactiveCanvas, missing);
    ASSERT_TRUE(missingResult.IsErr());
    EXPECT_EQ(missingResult.GetError().Code(), duct::ErrorCode::InvalidData);

    constexpr std::array<duct::editor_widgets::SelectOptionDesc, 2> duplicates{{
        {.id = {.value = "same"}, .label = "First"},
        {.id = {.value = "same"}, .label = "Second"},
    }};
    auto duplicate = MakeDesc();
    duplicate.options = duplicates;
    duplicate.selectedOption = {.value = "same"};
    auto duplicateResult = duct::editor_widgets::Select(inactiveContext, inactiveCanvas, duplicate);
    ASSERT_TRUE(duplicateResult.IsErr());
    EXPECT_EQ(duplicateResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctSelect, TriggerOpensPopupWithoutCyclingSelection) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const auto desc = MakeDesc();

    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawSelect(runtime, fixture, desc);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_TRUE(opened.Unwrap().popupVisible);
    EXPECT_FALSE(opened.Unwrap().committedOption.has_value());
}

TEST(DuctSelect, OptionCommitsBorrowedIdentityExactlyOnce) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const auto desc = MakeDesc();

    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    ASSERT_TRUE(opened.Unwrap().popupVisible);
    auto stabilized = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(stabilized.IsOk()) << stabilized.GetError().Message();
    ASSERT_TRUE(stabilized.Unwrap().popupVisible);

    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    ASSERT_TRUE(popup->DC.CursorMaxPos.y > popup->DC.CursorStartPos.y);
    const float secondOptionX = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float secondOptionY = popup->DC.CursorStartPos.y +
                                (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) * 0.75F;
    const float popupStartY = popup->DC.CursorStartPos.y;
    const float popupMaxY = popup->DC.CursorMaxPos.y;
    const float popupWorkMinX = popup->WorkRect.Min.x;
    const float popupWorkMaxX = popup->WorkRect.Max.x;

    duct::dgui::test::QueueMousePosition(secondOptionX, secondOptionY);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().popupVisible);
    duct::dgui::test::QueueMousePosition(secondOptionX, secondOptionY);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto committed = DrawSelect(runtime, fixture, desc);

    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    ASSERT_TRUE(committed.Unwrap().committedOption.has_value())
        << "click=(" << secondOptionX << ", " << secondOptionY << "), popup x=[" << popupWorkMinX
        << ", " << popupWorkMaxX << "], popup y=[" << popupStartY << ", " << popupMaxY
        << "], visible=" << committed.Unwrap().popupVisible;
    EXPECT_EQ(committed.Unwrap().committedOption->value, "release");
    EXPECT_FALSE(committed.Unwrap().popupVisible);

    auto followingFrame = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(followingFrame.IsOk()) << followingFrame.GetError().Message();
    EXPECT_FALSE(followingFrame.Unwrap().committedOption.has_value());
}

TEST(DuctSelect, OpenTriggerClosesPopupWithoutCommitting) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const auto desc = MakeDesc();

    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    ASSERT_TRUE(opened.Unwrap().popupVisible);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());

    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto closed = DrawSelect(runtime, fixture, desc);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_FALSE(closed.Unwrap().popupVisible);
    EXPECT_FALSE(closed.Unwrap().committedOption.has_value());
}

TEST(DuctSelect, DisabledTriggerNeverOpensOrCommits) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto desc = MakeDesc();
    desc.disabled = true;

    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawSelect(runtime, fixture, desc);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    EXPECT_FALSE(released.Unwrap().popupVisible);
    EXPECT_FALSE(released.Unwrap().committedOption.has_value());
}

TEST(DuctSelect, PopupUsesThemeSelectionBorderTextAndScaledRowsWithoutNativeHeaderColors) {
    for (const float scale : {1.0F, 1.25F}) {
        duct::dgui::test::ImGuiContextGuard guard(640.0F, 480.0F);
        duct::tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture
                        .Initialize({.themeUserScale = scale,
                                     .drawScale = {.userScale = scale, .fontRasterScale = scale}})
                        .IsOk());
        duct::dgui::Runtime runtime;
        auto desc = MakeDesc();
        desc.rect = {{20.0F * scale, 30.0F * scale}, {50.0F * scale, 62.0F * scale}};
        desc.fontRole = duct::ui_theme::FontRole::Body;
        ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
        duct::dgui::test::QueueMousePosition(35.0F * scale, 46.0F * scale);
        duct::dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
        duct::dgui::test::QueuePrimaryMouseButton(false);
        ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
        ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
        const auto* popup = FindOpenPopup();
        ASSERT_NE(popup, nullptr);
        const auto& theme = *fixture.theme.Current();
        const auto color = [&](duct::ui_theme::ColorRole role) {
            return duct::dgui::PackColor(theme.colors[static_cast<std::size_t>(role)]);
        };
        const float fontSize = theme.fonts[static_cast<std::size_t>(desc.fontRole)].sizePx;
        const auto colors = duct::dgui::test::WindowDrawListColors(popup->Name);
        for (const auto role : {ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive}) {
            EXPECT_EQ(std::ranges::find(colors, ImGui::GetColorU32(role)), colors.end());
        }
        const auto records =
            duct::dgui::test::RecordWindowLabelDrawCommands("Debug", fontSize, popup->Name);
        ASSERT_EQ(records.size(), 1U);
        const auto& record = records[0];
        EXPECT_NE(std::ranges::find(record.precedingColors,
                                    color(duct::ui_theme::ColorRole::SurfaceSelected)),
                  record.precedingColors.end());
        EXPECT_NE(std::ranges::find(record.precedingColors,
                                    color(duct::ui_theme::ColorRole::SurfacePopupBorder)),
                  record.precedingColors.end());
        EXPECT_EQ(record.textColor, color(duct::ui_theme::ColorRole::TextPrimary));
        EXPECT_FLOAT_EQ(record.clipRect[3] - record.clipRect[1], 24.0F * scale);
        auto* nativeFont = ImGui::GetIO().Fonts->Fonts[0];
        const float labelWidth =
            nativeFont->CalcTextSizeA(nativeFont->LegacySize, FLT_MAX, 0.0F, "Release").x *
            fontSize / nativeFont->LegacySize;
        EXPECT_FLOAT_EQ(popup->Size.x,
                        std::ceil(std::max(desc.rect.Width(), labelWidth + 24.0F * scale)));
        EXPECT_FLOAT_EQ(popup->Size.y, 56.0F * scale);
    }
}
