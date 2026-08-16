#include "engine/ui/editor_widgets/duct_raised_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"

#include <gtest/gtest.h>

TEST(DuctInsetSurface, RejectsInvalidGeometryBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::editor_widgets::DuctInsetSurfaceDesc desc{
        .rect = {.min = {.x = 12.0F, .y = 18.0F}, .max = {.x = 12.0F, .y = 42.0F}},
        .rounding = 2.0F,
        .scale = 1.0F,
    };
    const duct::dgui::DguiFrame inactiveFrame;

    const auto result =
        duct::editor_widgets::DrawDuctInsetSurface(inactiveFrame.Context(), inactiveCanvas, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctInsetSurface, RejectsNonPositiveScaleBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::editor_widgets::DuctInsetSurfaceDesc desc{
        .rect = {.min = {.x = 12.0F, .y = 18.0F}, .max = {.x = 80.0F, .y = 42.0F}},
        .rounding = 2.0F,
        .scale = 0.0F,
    };
    const duct::dgui::DguiFrame inactiveFrame;

    const auto result =
        duct::editor_widgets::DrawDuctInsetSurface(inactiveFrame.Context(), inactiveCanvas, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
