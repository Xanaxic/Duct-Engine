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
