#include "engine/ui/editor_widgets/duct_checkbox.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace {

[[nodiscard]] auto CheckboxRect(float x, float y, duct::ui_runtime::LayoutScale scale)
    -> duct::dgui::Rect {
    const float extent = 18.0F * scale.Value();
    return {.min = {.x = x, .y = y}, .max = {.x = x + extent, .y = y + extent}};
}

[[nodiscard]] auto QuadBounds(const ImDrawList& drawList, int firstVertex) -> duct::dgui::Rect {
    const auto* vertices = drawList.VtxBuffer.Data + firstVertex;
    float minX = vertices[0].pos.x;
    float minY = vertices[0].pos.y;
    float maxX = minX;
    float maxY = minY;
    for (int index = 1; index < 4; ++index) {
        minX = std::min(minX, vertices[index].pos.x);
        minY = std::min(minY, vertices[index].pos.y);
        maxX = std::max(maxX, vertices[index].pos.x);
        maxY = std::max(maxY, vertices[index].pos.y);
    }
    return {.min = {.x = minX, .y = minY}, .max = {.x = maxX, .y = maxY}};
}

} // namespace

TEST(DuctCheckbox, RejectsGeometryOutsideTheCatalogContract) {
    const duct::dgui::Frame inactiveFrame;
    duct::dgui::Canvas inactiveCanvas;
    const auto scale = duct::test::MakeLayoutScale();
    const duct::editor_widgets::CheckboxDesc desc{
        .rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 27.0F, .y = 28.0F}},
        .state = duct::editor_widgets::CheckboxState::Unchecked,
        .scale = scale,
    };

    const auto result =
        duct::editor_widgets::DrawCheckbox(inactiveFrame.Context(), inactiveCanvas, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctCheckbox, CheckedMarkUsesPixelAlignedIconGeometryAtSupportedScales) {
    duct::dgui::test::ImGuiContextGuard guard(360.0F, 220.0F);
    duct::dgui::test::ImGuiWindowScope window{"checkbox checked", 360.0F, 220.0F};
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
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ASSERT_NE(drawList, nullptr);
    const auto accent = frame.Context().ResolveColor(duct::ui_theme::ColorRole::Accent);
    ASSERT_TRUE(accent.IsOk()) << accent.GetError().Message();
    const std::array scales{
        duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent100),
        duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent125),
        duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent150),
    };

    float y = 20.25F;
    for (const auto scale : scales) {
        const auto result = duct::editor_widgets::DrawCheckbox(
            frame.Context(), canvas,
            {.rect = CheckboxRect(20.25F, y, scale),
             .state = duct::editor_widgets::CheckboxState::Checked,
             .scale = scale});
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        ASSERT_GE(drawList->VtxBuffer.Size, 4);
        const auto mark = QuadBounds(*drawList, drawList->VtxBuffer.Size - 4);
        const float expectedExtent = std::round(12.0F * scale.Value());
        EXPECT_FLOAT_EQ(mark.Width(), expectedExtent);
        EXPECT_FLOAT_EQ(mark.Height(), expectedExtent);
        EXPECT_FLOAT_EQ(mark.min.x, std::round(mark.min.x));
        EXPECT_FLOAT_EQ(mark.min.y, std::round(mark.min.y));
        EXPECT_FLOAT_EQ(mark.max.x, std::round(mark.max.x));
        EXPECT_FLOAT_EQ(mark.max.y, std::round(mark.max.y));
        const auto* markVertices = drawList->VtxBuffer.Data + drawList->VtxBuffer.Size - 4;
        EXPECT_NE(markVertices[0].uv.x, markVertices[1].uv.x);
        EXPECT_NE(markVertices[0].uv.y, markVertices[3].uv.y);
        for (int index = 0; index < 4; ++index) {
            EXPECT_EQ(markVertices[index].col, accent.Unwrap());
        }
        y += 50.0F;
    }

    EXPECT_TRUE(frame.End().IsOk());
}

TEST(DuctCheckbox, IndeterminateStateDrawsCenteredPixelAlignedAccentBar) {
    duct::dgui::test::ImGuiContextGuard guard(200.0F, 120.0F);
    duct::dgui::test::ImGuiWindowScope window{"checkbox indeterminate", 200.0F, 120.0F};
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
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    ASSERT_NE(drawList, nullptr);
    const auto accent = frame.Context().ResolveColor(duct::ui_theme::ColorRole::Accent);
    ASSERT_TRUE(accent.IsOk()) << accent.GetError().Message();
    const auto scale = duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent125);

    const auto result = duct::editor_widgets::DrawCheckbox(
        frame.Context(), canvas,
        {.rect = CheckboxRect(20.25F, 20.25F, scale),
         .state = duct::editor_widgets::CheckboxState::Indeterminate,
         .scale = scale});

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_GE(drawList->VtxBuffer.Size, 4);
    const auto mark = QuadBounds(*drawList, drawList->VtxBuffer.Size - 4);
    EXPECT_FLOAT_EQ(mark.Width(), std::round(8.0F * scale.Value()));
    EXPECT_FLOAT_EQ(mark.Height(), std::round(2.0F * scale.Value()));
    EXPECT_FLOAT_EQ(mark.min.x, std::round(mark.min.x));
    EXPECT_FLOAT_EQ(mark.min.y, std::round(mark.min.y));
    EXPECT_FLOAT_EQ(mark.max.x, std::round(mark.max.x));
    EXPECT_FLOAT_EQ(mark.max.y, std::round(mark.max.y));
    const auto* markVertices = drawList->VtxBuffer.Data + drawList->VtxBuffer.Size - 4;
    for (int index = 0; index < 4; ++index) {
        EXPECT_EQ(markVertices[index].col, accent.Unwrap());
    }
    EXPECT_TRUE(frame.End().IsOk());
}
