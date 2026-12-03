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

TEST(DuctSelect, CompactInsetUsesInsetChromeAndPopupDrawsOptionSwatches) {
    using namespace duct;
    dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    auto options = kOptions;
    options[0].swatchColor = 0xFF5B8AD3U;
    auto desc = MakeDesc();
    desc.options = options;
    desc.rect.max.y = 50;
    desc.triggerStyle = editor_widgets::SelectTriggerStyle::CompactInset;
    const auto themeColor = [&](ui_theme::ColorRole role) {
        return dgui::PackColor(fixture.theme.Current()->colors[static_cast<std::size_t>(role)]);
    };
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    const auto trigger = dgui::test::WindowDrawListColors("ordinary select");
    EXPECT_NE(std::ranges::find(trigger, themeColor(ui_theme::ColorRole::SurfaceInset)),
              trigger.end());
    EXPECT_EQ(std::ranges::find(trigger, themeColor(ui_theme::ColorRole::BorderStrong)),
              trigger.end());

    dgui::test::QueueMousePosition(80, 40);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    const auto* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const auto vertices = dgui::test::WindowDrawListVertices(popup->Name);
    ASSERT_TRUE(vertices);
    const auto label = dgui::test::FindWindowGlyphRect(
        popup->Name, 'D',
        fixture.theme.Current()->fonts[static_cast<std::size_t>(ui_theme::FontRole::Ui)].sizePx);
    ASSERT_TRUE(label);
    EXPECT_TRUE(std::ranges::any_of(*vertices, [&](const auto& vertex) {
        return vertex.col == *options[0].swatchColor && vertex.pos.x < label->min.x;
    }));
}

TEST(DuctSelect, OptionCommitsBorrowedIdentityExactlyOnce) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto desc = MakeDesc();
    desc.inset = true;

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
    const auto colors = duct::dgui::test::WindowDrawListColors(popup->Name);
    const auto inset = duct::dgui::PackColor(
        fixture.theme.Current()
            ->colors[static_cast<std::size_t>(duct::ui_theme::ColorRole::SurfaceInset)]);
    EXPECT_NE(std::ranges::find(colors, inset), colors.end());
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

TEST(DuctSelect, DisabledOptionUsesDisabledColorsAndCannotCommit) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 220.0F);
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    auto options = kOptions;
    options[1].disabled = true;
    options[1].iconRole = duct::ui_theme::EditorIconRole::EditorCamera;
    auto desc = MakeDesc();
    desc.options = options;
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(80.0F, 46.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    ASSERT_TRUE(DrawSelect(runtime, fixture, desc).IsOk());
    const auto* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    const auto& theme = *fixture.theme.Current();
    const auto disabledColor = duct::dgui::PackColor(
        theme.colors[static_cast<std::size_t>(duct::ui_theme::ColorRole::TextDisabled)]);
    const auto records = duct::dgui::test::RecordWindowLabelDrawCommands(
        "Release", theme.fonts[static_cast<std::size_t>(desc.fontRole)].sizePx, popup->Name);
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records[0].textColor, disabledColor);
    EXPECT_NE(std::ranges::find(records[0].precedingColors, disabledColor),
              records[0].precedingColors.end());
    const float x = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float y = popup->DC.CursorStartPos.y +
                    (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) * 0.75F;
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(pressed.IsOk());
    EXPECT_FALSE(pressed.Unwrap().committedOption);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawSelect(runtime, fixture, desc);
    ASSERT_TRUE(released.IsOk());
    EXPECT_TRUE(released.Unwrap().popupVisible);
    EXPECT_FALSE(released.Unwrap().committedOption);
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

TEST(DuctSelect, ViewportPopupKeepsTheSceneVisibleWithCompactRowsAndRegionAnchors) {
    using duct::editor_widgets::SelectOptionDesc;
    using duct::editor_widgets::SelectPopupRegion;
    using duct::ui_theme::EditorIconRole;
    constexpr std::array projections{
        SelectOptionDesc{{"Perspective"}, "Perspective"}, SelectOptionDesc{{"Top"}, "Top"},
        SelectOptionDesc{{"Front"}, "Front"}, SelectOptionDesc{{"Left"}, "Left"},
        SelectOptionDesc{{"Right"}, "Right"}};
    constexpr std::array layouts{
        SelectOptionDesc{{"Single"}, "1 View", EditorIconRole::ViewportLayoutSingle, true},
        SelectOptionDesc{
            {"TwoColumns"}, "2 Views · Columns", EditorIconRole::ViewportLayoutColumns, true},
        SelectOptionDesc{{"TwoRows"}, "2 Views · Rows", EditorIconRole::ViewportLayoutRows, true},
        SelectOptionDesc{{"Three"}, "3 Views", EditorIconRole::ViewportLayoutThree, true},
        SelectOptionDesc{{"Four"}, "4 Views", EditorIconRole::ViewportLayoutFour, true}};
    for (const float scale : {1.0F, 1.5F}) {
        for (const auto region :
             {SelectPopupRegion::ViewportText, SelectPopupRegion::ViewportLayout}) {
            SCOPED_TRACE(scale);
            SCOPED_TRACE(static_cast<int>(region));
            duct::dgui::test::ImGuiContextGuard native{640, 480};
            duct::tests::ui_draw::Context fixture;
            ASSERT_TRUE(
                fixture
                    .Initialize({.themeUserScale = scale,
                                 .drawScale = {.userScale = scale, .fontRasterScale = scale}})
                    .IsOk());
            duct::dgui::Runtime runtime;
            const bool layout = region == SelectPopupRegion::ViewportLayout;
            const duct::editor_widgets::SelectPopupDesc desc{
                .id = {"viewport.popup"},
                .anchor = {{200 * scale, 30 * scale}, {240 * scale, 48 * scale}},
                .options = layout ? std::span<const SelectOptionDesc>{layouts}
                                  : std::span<const SelectOptionDesc>{projections},
                .selectedOption = layout ? duct::dgui::Id{"Single"} : duct::dgui::Id{"Perspective"},
                .fontRole = duct::ui_theme::FontRole::Body,
                .region = region,
                .openRequested = true};
            const auto draw = [&]() -> duct::Result<duct::editor_widgets::SelectPopupResult> {
                duct::dgui::test::ImGuiWindowScope window{"viewport menu", 640, 480};
                DUCT_TRY_ASSIGN(auto frame, duct::dgui::test::BeginFrame(runtime, fixture.ui));
                DUCT_TRY_ASSIGN(auto canvas, duct::dgui::Canvas::Create(frame));
                auto result = duct::editor_widgets::SelectPopup(frame.Context(), canvas, desc);
                DUCT_TRY_ASSIGN([[maybe_unused]] auto rendered, frame.End());
                return result;
            };
            ASSERT_TRUE(draw().IsOk());
            ASSERT_TRUE(draw().IsOk());
            const auto* popup = FindOpenPopup();
            ASSERT_NE(popup, nullptr);
            EXPECT_FLOAT_EQ(popup->Size.y, (5 * 24.0F + 8.0F) * scale);
            EXPECT_FLOAT_EQ(popup->Pos.y, desc.anchor.max.y + 4.0F * scale);
            if (layout) {
                EXPECT_FLOAT_EQ(popup->Size.x, 64.0F * scale);
                EXPECT_FLOAT_EQ(popup->Pos.x + popup->Size.x, desc.anchor.max.x);
            } else {
                EXPECT_GE(popup->Size.x, 112.0F * scale);
                EXPECT_FLOAT_EQ(popup->Pos.x, desc.anchor.min.x);
            }
            const auto color = [&](duct::ui_theme::ColorRole role) {
                return duct::dgui::PackColor(
                    fixture.theme.Current()->colors[static_cast<std::size_t>(role)]);
            };
            auto colors = duct::dgui::test::WindowDrawListColors(popup->Name);
            EXPECT_NE(std::ranges::find(
                          colors, duct::dgui::WithAlpha(
                                      color(duct::ui_theme::ColorRole::SurfaceSelected), 153)),
                      colors.end());
            EXPECT_NE(
                std::ranges::find(colors, duct::dgui::WithAlpha(
                                              color(duct::ui_theme::ColorRole::BorderStrong), 56)),
                colors.end());
            EXPECT_EQ(std::ranges::find(colors, color(duct::ui_theme::ColorRole::SurfacePopup)),
                      colors.end());
            EXPECT_EQ(std::ranges::find(colors, color(duct::ui_theme::ColorRole::SurfaceSelected)),
                      colors.end());
            for (const bool pressed : {false, true}) {
                duct::dgui::test::QueueMousePosition(popup->Pos.x + popup->Size.x * 0.5F,
                                                     popup->Pos.y + (4 + 1.5F * 24) * scale);
                duct::dgui::test::QueuePrimaryMouseButton(pressed);
                ASSERT_TRUE(draw().IsOk());
                colors = duct::dgui::test::WindowDrawListColors(popup->Name);
                EXPECT_NE(
                    std::ranges::find(
                        colors, duct::dgui::WithAlpha(color(duct::ui_theme::ColorRole::TextPrimary),
                                                      pressed ? 51 : 31)),
                    colors.end());
            }
            if (layout) {
                for (std::size_t option = 0; option < layouts.size(); ++option) {
                    SCOPED_TRACE(option);
                    duct::dgui::test::QueuePrimaryMouseButton(false);
                    duct::dgui::test::QueueMousePosition(
                        popup->Pos.x + popup->Size.x * 0.5F,
                        popup->Pos.y + (4 + (static_cast<float>(option) + 0.5F) * 24) * scale);
                    ASSERT_TRUE(draw().IsOk());
                    ASSERT_TRUE(draw().IsOk());
                    const auto records = duct::dgui::test::RecordWindowLabelDrawCommands(
                        "1 View", 11.0F * scale, popup->Name);
                    EXPECT_TRUE(records.empty());
                    colors = duct::dgui::test::WindowDrawListColors(popup->Name);
                    EXPECT_EQ(std::ranges::find(
                                  colors, duct::dgui::WithAlpha(
                                              color(duct::ui_theme::ColorRole::SurfacePopup), 248)),
                              colors.end());
                }
            }
        }
    }
}

TEST(DuctSelect, ViewportSectionHeadingsCannotSelectOrShiftOptionIdentity) {
    using namespace duct::editor_widgets;
    for (const float scale : {1.0F, 1.5F}) {
        SCOPED_TRACE(scale);
        duct::dgui::test::ImGuiContextGuard native{640, 480};
        duct::tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture
                        .Initialize({.themeUserScale = scale,
                                     .drawScale = {.userScale = scale, .fontRasterScale = scale}})
                        .IsOk());
        duct::dgui::Runtime runtime;
        const std::array options{
            SelectOptionDesc{.id = {"Lit"}, .label = "Lit", .sectionLabel = "SHADING"},
            SelectOptionDesc{.id = {"Wireframe"}, .label = "Wireframe"},
            SelectOptionDesc{
                .id = {"Direct Lighting"}, .label = "Direct Lighting", .sectionLabel = "LIGHTING"}};
        SelectPopupDesc desc{.id = {"viewport.sections"},
                             .anchor = {{20, 20}, {80, 38}},
                             .options = options,
                             .selectedOption = {"Lit"},
                             .fontRole = duct::ui_theme::FontRole::Body,
                             .region = SelectPopupRegion::ViewportText,
                             .openRequested = true};
        float headingHeight = 0;
        const auto draw = [&]() -> duct::Result<SelectPopupResult> {
            duct::dgui::test::ImGuiWindowScope window{"viewport sections", 640, 480};
            DUCT_TRY_ASSIGN(auto frame, duct::dgui::test::BeginFrame(runtime, fixture.ui));
            DUCT_TRY_ASSIGN(auto canvas, duct::dgui::Canvas::Create(frame));
            DUCT_TRY_ASSIGN(auto annotation,
                            frame.Context().ResolveFont(duct::ui_theme::FontRole::Annotation));
            headingHeight = annotation.sizePx + 8.0F * scale;
            auto result = SelectPopup(frame.Context(), canvas, desc);
            DUCT_TRY_ASSIGN([[maybe_unused]] auto rendered, frame.End());
            return result;
        };
        ASSERT_TRUE(draw().IsOk());
        desc.openRequested = false;
        ASSERT_TRUE(draw().IsOk());
        const auto* popup = FindOpenPopup();
        ASSERT_NE(popup, nullptr);
        EXPECT_FLOAT_EQ(popup->Size.y, std::ceil(84.0F * scale + 2.0F * headingHeight));
        const float x = popup->Pos.x + popup->Size.x * 0.5F;
        const float firstHeading = popup->Pos.y + 4.0F * scale;
        const float secondHeading = firstHeading + headingHeight + 52.0F * scale;
        for (const auto heading : {firstHeading, secondHeading}) {
            duct::dgui::test::QueueMousePosition(x, heading + headingHeight * 0.5F);
            duct::dgui::test::QueuePrimaryMouseButton(true);
            auto pressed = draw();
            ASSERT_TRUE(pressed.IsOk());
            EXPECT_FALSE(pressed.Unwrap().committedOption.has_value());
            duct::dgui::test::QueuePrimaryMouseButton(false);
            auto released = draw();
            ASSERT_TRUE(released.IsOk());
            EXPECT_FALSE(released.Unwrap().committedOption.has_value());
            EXPECT_TRUE(released.Unwrap().visible);
        }
        duct::dgui::test::QueueMousePosition(x, secondHeading + headingHeight + 12.0F * scale);
        duct::dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        duct::dgui::test::QueuePrimaryMouseButton(false);
        auto chosen = draw();
        ASSERT_TRUE(chosen.IsOk());
        ASSERT_TRUE(chosen.Unwrap().committedOption.has_value());
        EXPECT_EQ(chosen.Unwrap().committedOption->value, "Direct Lighting");
        auto next = draw();
        ASSERT_TRUE(next.IsOk());
        EXPECT_FALSE(next.Unwrap().committedOption.has_value());
    }
}
