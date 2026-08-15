#include "engine/ui/editor_widgets/duct_row.h"

#include "engine/ui/dgui/dgui_frame.h"

#include <gtest/gtest.h>

namespace {

TEST(DuctRow, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    duct::editor_widgets::DuctRowDesc missingId{
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 63.0F}},
        .kind = duct::editor_widgets::DuctRowKind::Tree,
    };
    auto missingIdResult =
        duct::editor_widgets::DuctRow(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = missingId;
    emptyRect.id = {.value = "test.tree.row"};
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult = duct::editor_widgets::DuctRow(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
