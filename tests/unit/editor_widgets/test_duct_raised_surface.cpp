#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"

#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>

namespace {} // namespace

TEST(DuctInsetSurface, RejectsInvalidGeometryBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::editor_widgets::InsetSurfaceDesc desc{
        .rect = {.min = {.x = 12.0F, .y = 18.0F}, .max = {.x = 12.0F, .y = 42.0F}},
        .rounding = 2.0F,
        .scale = duct::test::MakeLayoutScale(),
    };
    const duct::dgui::Frame inactiveFrame;

    const auto result =
        duct::editor_widgets::DrawInsetSurface(inactiveFrame.Context(), inactiveCanvas, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctInsetSurface, DrawsWithActiveThemeAtSupportedScales) {
    duct::dgui::test::ImGuiContextGuard guard(200.0F, 140.0F);
    duct::dgui::test::ImGuiWindowScope window{"inset surface", 200.0F, 140.0F};
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    const duct::editor_widgets::InsetSurfaceDesc scaleOneDesc{
        .rect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 120.0F, .y = 70.0F}},
        .rounding = 0.0F,
        .scale = duct::test::MakeLayoutScale(),
    };

    const auto scaleOneDrawn =
        duct::editor_widgets::DrawInsetSurface(frame.Context(), canvas, scaleOneDesc);
    ASSERT_TRUE(scaleOneDrawn.IsOk()) << scaleOneDrawn.GetError().Message();
    auto largerScaleDesc = scaleOneDesc;
    largerScaleDesc.scale = duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent150);
    const auto largerScaleDrawn =
        duct::editor_widgets::DrawInsetSurface(frame.Context(), canvas, largerScaleDesc);
    ASSERT_TRUE(largerScaleDrawn.IsOk()) << largerScaleDrawn.GetError().Message();
    EXPECT_TRUE(frame.End().IsOk());
}
