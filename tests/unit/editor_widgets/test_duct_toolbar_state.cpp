#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_frame.h"

#include <gtest/gtest.h>

namespace {

duct::editor_widgets::DuctToolbarDesc MakeAssetToolbarDesc() {
    return {
        .id = {.value = "test.toolbar.asset"},
        .rect = {.min = {.x = 8.0F, .y = 12.0F}, .max = {.x = 320.0F, .y = 41.0F}},
        .kind = duct::editor_widgets::DuctToolbarKind::AssetBrowser,
        .scale = duct::test::MakeUiLayoutScale(),
    };
}

duct::editor_widgets::DuctToolbarItemDesc MakeGlobalFileItemDesc() {
    return {
        .id = {.value = "test.toolbar.global.new"},
        .rect = {.min = {.x = 8.0F, .y = 12.0F}, .max = {.x = 36.0F, .y = 40.0F}},
        .kind = duct::editor_widgets::DuctToolbarItemKind::GlobalFileCommand,
        .iconRole = duct::ui_theme::EditorIconRole::EditorNew,
        .scale = duct::test::MakeUiLayoutScale(),
    };
}

} // namespace

TEST(DuctToolbar, RejectsInvalidCanvasContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeAssetToolbarDesc();
    missingId.id = {};
    const auto missingIdResult =
        duct::editor_widgets::DuctToolbar(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeAssetToolbarDesc();
    emptyRect.rect = {};
    const auto emptyRectResult =
        duct::editor_widgets::DuctToolbar(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidKind = MakeAssetToolbarDesc();
    invalidKind.kind = static_cast<duct::editor_widgets::DuctToolbarKind>(255);
    const auto invalidKindResult =
        duct::editor_widgets::DuctToolbar(inactiveContext, inactiveCanvas, invalidKind);
    ASSERT_TRUE(invalidKindResult.IsErr());
    EXPECT_EQ(invalidKindResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctToolbarItem, RejectsInvalidCanvasContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeGlobalFileItemDesc();
    missingId.id = {};
    const auto missingIdResult =
        duct::editor_widgets::DuctToolbarItem(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeGlobalFileItemDesc();
    emptyRect.rect = {};
    const auto emptyRectResult =
        duct::editor_widgets::DuctToolbarItem(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidKind = MakeGlobalFileItemDesc();
    invalidKind.kind = static_cast<duct::editor_widgets::DuctToolbarItemKind>(255);
    const auto invalidKindResult =
        duct::editor_widgets::DuctToolbarItem(inactiveContext, inactiveCanvas, invalidKind);
    ASSERT_TRUE(invalidKindResult.IsErr());
    EXPECT_EQ(invalidKindResult.GetError().Code(), duct::ErrorCode::InvalidData);

    duct::editor_widgets::DuctToolbarItemDesc missingText{
        .id = {.value = "test.toolbar.context.text"},
        .rect = {.min = {.x = 8.0F, .y = 12.0F}, .max = {.x = 51.0F, .y = 32.0F}},
        .kind = duct::editor_widgets::DuctToolbarItemKind::ContextText,
        .scale = duct::test::MakeUiLayoutScale(),
    };
    const auto missingTextResult =
        duct::editor_widgets::DuctToolbarItem(inactiveContext, inactiveCanvas, missingText);
    ASSERT_TRUE(missingTextResult.IsErr());
    EXPECT_EQ(missingTextResult.GetError().Code(), duct::ErrorCode::InvalidData);
}
