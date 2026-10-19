#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

namespace {

duct::editor_widgets::ToolbarDesc MakeAssetToolbarDesc() {
    return {
        .id = {.value = "test.toolbar.asset"},
        .rect = {.min = {.x = 8.0F, .y = 12.0F}, .max = {.x = 320.0F, .y = 41.0F}},
        .kind = duct::editor_widgets::ToolbarKind::AssetBrowser,
        .scale = duct::test::MakeLayoutScale(),
    };
}

duct::editor_widgets::ToolbarItemDesc MakeGlobalFileItemDesc() {
    return {
        .id = {.value = "test.toolbar.global.new"},
        .rect = {.min = {.x = 8.0F, .y = 12.0F}, .max = {.x = 36.0F, .y = 40.0F}},
        .kind = duct::editor_widgets::ToolbarItemKind::GlobalFileCommand,
        .iconRole = duct::ui_theme::EditorIconRole::EditorNew,
        .scale = duct::test::MakeLayoutScale(),
    };
}

} // namespace

TEST(DuctToolbar, RejectsInvalidCanvasContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeAssetToolbarDesc();
    missingId.id = {};
    const auto missingIdResult =
        duct::editor_widgets::Toolbar(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeAssetToolbarDesc();
    emptyRect.rect = {};
    const auto emptyRectResult =
        duct::editor_widgets::Toolbar(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidKind = MakeAssetToolbarDesc();
    invalidKind.kind = static_cast<duct::editor_widgets::ToolbarKind>(255);
    const auto invalidKindResult =
        duct::editor_widgets::Toolbar(inactiveContext, inactiveCanvas, invalidKind);
    ASSERT_TRUE(invalidKindResult.IsErr());
    EXPECT_EQ(invalidKindResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctToolbarItem, RejectsInvalidCanvasContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeGlobalFileItemDesc();
    missingId.id = {};
    const auto missingIdResult =
        duct::editor_widgets::ToolbarItem(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeGlobalFileItemDesc();
    emptyRect.rect = {};
    const auto emptyRectResult =
        duct::editor_widgets::ToolbarItem(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidKind = MakeGlobalFileItemDesc();
    invalidKind.kind = static_cast<duct::editor_widgets::ToolbarItemKind>(255);
    const auto invalidKindResult =
        duct::editor_widgets::ToolbarItem(inactiveContext, inactiveCanvas, invalidKind);
    ASSERT_TRUE(invalidKindResult.IsErr());
    EXPECT_EQ(invalidKindResult.GetError().Code(), duct::ErrorCode::InvalidData);

    duct::editor_widgets::ToolbarItemDesc missingText{
        .id = {.value = "test.toolbar.context.text"},
        .rect = {.min = {.x = 8.0F, .y = 12.0F}, .max = {.x = 51.0F, .y = 32.0F}},
        .kind = duct::editor_widgets::ToolbarItemKind::ContextText,
        .scale = duct::test::MakeLayoutScale(),
    };
    const auto missingTextResult =
        duct::editor_widgets::ToolbarItem(inactiveContext, inactiveCanvas, missingText);
    ASSERT_TRUE(missingTextResult.IsErr());
    EXPECT_EQ(missingTextResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctToolbarItem, DetailMaskSharesToggleGeometryAndDimsWhenDisabled) {
    duct::dgui::test::ImGuiContextGuard native;
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    duct::dgui::test::ImGuiWindowScope window{"toolbar-detail", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk());
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk());
    auto canvas = std::move(canvasResult).Unwrap();
    const auto detailTint =
        duct::dgui::PackColor(duct::ui_theme::MakeLinearColorFromSrgb8(156, 205, 221));
    const auto detail = fixture.icons.Icon(duct::ui_theme::EditorIconRole::EditorAngleSnapArc);
    ASSERT_TRUE(detail.IsOk());
    for (const bool disabled : {false, true}) {
        const auto drawn = duct::editor_widgets::ToolbarItem(
            frame.Context(), canvas,
            {.id = {.value = disabled ? "toolbar-detail-disabled" : "toolbar-detail-enabled"},
             .rect = {.min = {.x = 20.0F, .y = 50.0F}, .max = {.x = 47.0F, .y = 75.0F}},
             .kind = duct::editor_widgets::ToolbarItemKind::ContextToggleIcon,
             .iconRole = duct::ui_theme::EditorIconRole::EditorAngleSnap,
             .iconDetail =
                 duct::editor_widgets::ToolbarIconDetail{
                     .role = duct::ui_theme::EditorIconRole::EditorAngleSnapArc,
                     .tint = detailTint},
             .selected = true,
             .disabled = disabled,
             .scale = duct::test::MakeLayoutScale()});
        ASSERT_TRUE(drawn.IsOk());
        const auto& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
        ASSERT_GE(vertices.Size, 8);
        const int first = vertices.Size - 8;
        for (int corner = 0; corner < 4; ++corner) {
            const auto& base = vertices[first + corner];
            const auto& overlay = vertices[first + 4 + corner];
            EXPECT_FLOAT_EQ(base.pos.x, overlay.pos.x);
            EXPECT_FLOAT_EQ(base.pos.y, overlay.pos.y);
            EXPECT_EQ(overlay.col, disabled ? duct::dgui::WithAlpha(detailTint, 72) : detailTint);
        }
        EXPECT_FLOAT_EQ(vertices[first + 4].uv.x, detail.Unwrap().uv.u0);
        EXPECT_FLOAT_EQ(vertices[first + 4].uv.y, detail.Unwrap().uv.v0);
        EXPECT_FLOAT_EQ(vertices[first + 6].uv.x, detail.Unwrap().uv.u1);
        EXPECT_FLOAT_EQ(vertices[first + 6].uv.y, detail.Unwrap().uv.v1);
        if (disabled) {
            EXPECT_EQ(vertices[first].col >> 24U, 72U);
            EXPECT_FALSE(drawn.Unwrap().clicked);
        }
    }
    ASSERT_TRUE(frame.End().IsOk());
}

TEST(DuctToolbarItem, SessionIconsUseThemeTonesIncludingHoverPressAndDisabled) {
    using Tone = duct::editor_widgets::ToolbarItemTone;
    using Role = duct::ui_theme::ColorRole;
    struct State {
        Tone tone;
        bool hover;
        bool press;
        bool disabled;
        Role color;
    };
    constexpr std::array states{State{Tone::Success, false, false, false, Role::Success},
                                State{Tone::Success, true, false, false, Role::SuccessHovered},
                                State{Tone::Success, true, true, false, Role::SuccessActive},
                                State{Tone::Info, false, false, false, Role::Info},
                                State{Tone::Info, true, false, false, Role::InfoHovered},
                                State{Tone::Info, true, true, false, Role::InfoActive},
                                State{Tone::Danger, false, false, false, Role::Danger},
                                State{Tone::Danger, true, false, false, Role::DangerHovered},
                                State{Tone::Danger, true, true, false, Role::DangerActive},
                                State{Tone::Neutral, false, false, true, Role::TextDisabled}};
    for (const auto state : states) {
        duct::dgui::test::ImGuiContextGuard native;
        duct::tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        duct::dgui::Runtime runtime;
        for (int pass = 0; pass < 2; ++pass) {
            duct::dgui::test::QueueMousePosition(state.hover && pass == 1 ? 30.0F : 200.0F, 60.0F);
            duct::dgui::test::QueuePrimaryMouseButton(state.press && pass == 1);
            duct::dgui::test::ImGuiWindowScope window{"session tone", 320, 180};
            auto begun = duct::dgui::test::BeginFrame(runtime, fixture.ui);
            ASSERT_TRUE(begun.IsOk());
            auto frame = std::move(begun).Unwrap();
            auto created = duct::dgui::Canvas::Create(frame);
            ASSERT_TRUE(created.IsOk());
            auto canvas = std::move(created).Unwrap();
            const auto drawn = duct::editor_widgets::ToolbarItem(
                frame.Context(), canvas,
                {.id = {"session icon"},
                 .rect = {{20, 50}, {48, 78}},
                 .kind = duct::editor_widgets::ToolbarItemKind::GlobalSessionCommand,
                 .iconRole = duct::ui_theme::EditorIconRole::EditorPlay,
                 .tone = state.tone,
                 .disabled = state.disabled,
                 .scale = duct::test::MakeLayoutScale()});
            ASSERT_TRUE(drawn.IsOk());
            if (pass == 1) {
                const auto expected = duct::dgui::PackColor(
                    fixture.theme.Current()->colors[static_cast<std::size_t>(state.color)]);
                const auto& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
                ASSERT_GE(vertices.Size, 4);
                for (int vertex = vertices.Size - 4; vertex < vertices.Size; ++vertex)
                    EXPECT_EQ(vertices[vertex].col, expected);
                if (state.disabled) {
                    EXPECT_FALSE(drawn.Unwrap().clicked);
                }
            }
            ASSERT_TRUE(frame.End().IsOk());
        }
    }
}

TEST(DuctToolbarItem, ViewportDropdownStatesAreTranslucentAndDoNotChangeContextBar) {
    struct State {
        bool hovered;
        bool pressed;
        bool open;
        unsigned alpha;
    };
    constexpr std::array states{State{false, false, false, 0}, State{true, false, false, 31},
                                State{true, true, false, 51}, State{false, false, true, 51}};
    for (const auto state : states) {
        SCOPED_TRACE(state.alpha);
        duct::dgui::test::ImGuiContextGuard native;
        duct::tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        duct::dgui::Runtime runtime;
        const auto color = [&](duct::ui_theme::ColorRole role) {
            return duct::dgui::PackColor(
                fixture.theme.Current()->colors[static_cast<std::size_t>(role)]);
        };
        for (unsigned pass = 0; pass < 2; ++pass) {
            duct::dgui::test::QueueMousePosition(state.hovered && pass == 1 ? 30.0F : 250.0F,
                                                 state.hovered && pass == 1 ? 54.0F : 150.0F);
            duct::dgui::test::QueuePrimaryMouseButton(state.pressed && pass == 1);
            duct::dgui::test::ImGuiWindowScope window{"viewport dropdown states", 320, 180};
            auto begun = duct::dgui::test::BeginFrame(runtime, fixture.ui);
            ASSERT_TRUE(begun.IsOk());
            auto frame = std::move(begun).Unwrap();
            auto created = duct::dgui::Canvas::Create(frame);
            ASSERT_TRUE(created.IsOk());
            auto canvas = std::move(created).Unwrap();
            auto* list = ImGui::GetWindowDrawList();
            const int first = list->VtxBuffer.Size;
            const auto viewport = duct::editor_widgets::ToolbarItem(
                frame.Context(), canvas,
                {.id = {"viewport projection"},
                 .rect = {{20, 50}, {72, 68}},
                 .kind = duct::editor_widgets::ToolbarItemKind::ContextIconDropdown,
                 .label = "Top",
                 .dropdownRegion = duct::editor_widgets::ContextDropdownRegion::Viewport,
                 .selected = state.open && pass == 1,
                 .scale = duct::test::MakeLayoutScale()});
            ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
            std::vector<duct::dgui::Color> colors;
            for (int vertex = first; vertex < list->VtxBuffer.Size; ++vertex)
                colors.push_back(list->VtxBuffer[vertex].col);
            if (pass == 1) {
                EXPECT_EQ(viewport.Unwrap().interaction.hovered, state.hovered);
                EXPECT_EQ(viewport.Unwrap().interaction.active, state.pressed);
                EXPECT_EQ(std::ranges::find(colors, color(duct::ui_theme::ColorRole::Accent)),
                          colors.end());
                EXPECT_EQ(std::ranges::find(colors, color(duct::ui_theme::ColorRole::SurfaceInset)),
                          colors.end());
                EXPECT_EQ(
                    std::ranges::find(colors, color(duct::ui_theme::ColorRole::SurfaceSelected)),
                    colors.end());
                const auto fill =
                    duct::dgui::WithAlpha(color(duct::ui_theme::ColorRole::TextPrimary),
                                          static_cast<std::uint8_t>(state.alpha));
                if (state.alpha != 0)
                    EXPECT_NE(std::ranges::find(colors, fill), colors.end());
                else
                    EXPECT_TRUE(std::ranges::all_of(
                        colors, [](auto value) { return (value >> 24U) == 255; }));
            }
            const int contextFirst = list->VtxBuffer.Size;
            ASSERT_TRUE(duct::editor_widgets::ToolbarItem(
                            frame.Context(), canvas,
                            {.id = {"context pivot"},
                             .rect = {{100, 50}, {140, 75}},
                             .kind = duct::editor_widgets::ToolbarItemKind::ContextIconDropdown,
                             .iconRole = duct::ui_theme::EditorIconRole::EditorPivotMedian,
                             .selected = true,
                             .scale = duct::test::MakeLayoutScale()})
                            .IsOk());
            bool selected = false;
            bool marker = false;
            for (int vertex = contextFirst; vertex < list->VtxBuffer.Size; ++vertex) {
                selected |= list->VtxBuffer[vertex].col ==
                            color(duct::ui_theme::ColorRole::SurfaceSelected);
                marker |= list->VtxBuffer[vertex].col == color(duct::ui_theme::ColorRole::Accent);
            }
            EXPECT_TRUE(selected);
            EXPECT_TRUE(marker);
            ASSERT_TRUE(frame.End().IsOk());
        }
    }
}
