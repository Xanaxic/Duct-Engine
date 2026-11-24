#include "engine/ui/editor_widgets/duct_row.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace {

[[nodiscard]] auto DrawRow(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                           const duct::editor_widgets::RowDesc& desc)
    -> duct::Result<duct::editor_widgets::RowResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary row", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::RowResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::RowResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::Row(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::RowResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

TEST(DuctRow, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    duct::editor_widgets::RowDesc missingId{
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 63.0F}},
        .kind = duct::editor_widgets::RowKind::Tree,
        .scale = duct::test::MakeLayoutScale(),
    };
    auto missingIdResult = duct::editor_widgets::Row(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = missingId;
    emptyRect.id = {.value = "test.tree.row"};
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult = duct::editor_widgets::Row(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctRow, AcceptsLogSemanticKindBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    const duct::editor_widgets::RowDesc logRow{
        .id = {.value = "test.log.row"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 67.0F}},
        .primaryActionRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 67.0F}},
        .kind = duct::editor_widgets::RowKind::Log,
        .scale = duct::test::MakeLayoutScale(),
    };

    const auto result = duct::editor_widgets::Row(inactiveContext, inactiveCanvas, logRow);
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("active DGUI context"), std::string::npos);
}

TEST(DuctRow, AcceptsProjectManagerProjectKindBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    const duct::editor_widgets::RowDesc projectRow{
        .id = {.value = "test.project-manager.project-row"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 280.0F, .y = 160.0F}},
        .primaryActionRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 280.0F, .y = 160.0F}},
        .kind = duct::editor_widgets::RowKind::ProjectManagerProject,
        .scale = duct::test::MakeLayoutScale(),
    };

    const auto result = duct::editor_widgets::Row(inactiveContext, inactiveCanvas, projectRow);
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("active DGUI context"), std::string::npos);
}

TEST(DuctRow, PropertyHitReportsPressedWithoutOwningPropertyState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const duct::editor_widgets::RowDesc propertyRow{
        .id = {.value = "test.property.row"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 67.0F}},
        .primaryActionRect = {.min = {.x = 120.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 67.0F}},
        .kind = duct::editor_widgets::RowKind::Property,
        .scale = duct::test::MakeLayoutScale(),
    };

    auto initial = DrawRow(runtime, fixture, propertyRow);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    duct::dgui::test::QueueMousePosition(160.0F, 52.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto held = DrawRow(runtime, fixture, propertyRow);
    ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    duct::dgui::test::QueueMousePosition(160.0F, 52.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto pressed = DrawRow(runtime, fixture, propertyRow);

    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().interaction.pressed);
}

} // namespace

TEST(DuctRow, NavigationAccentIsInsetFromBothEnds) {
    using namespace duct;
    dgui::test::ImGuiContextGuard guard(320, 180);
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    const dgui::Rect rect{{20, 40}, {180, 70}};
    ASSERT_TRUE(DrawRow(runtime, fixture,
                        {.id = {"navigation.test"},
                         .rect = rect,
                         .primaryActionRect = rect,
                         .kind = editor_widgets::RowKind::Navigation,
                         .selected = true,
                         .scale = test::MakeLayoutScale()})
                    .IsOk());
    const auto accent = dgui::PackColor(
        fixture.theme.Current()->colors[static_cast<std::size_t>(ui_theme::ColorRole::Accent)]);
    const auto* window = ImGui::FindWindowByName("ordinary row");
    ASSERT_NE(window, nullptr);
    float top = rect.max.y, bottom = rect.min.y;
    for (const auto& v : window->DrawList->VtxBuffer) {
        if ((v.col & 0x00ffffffU) != (accent & 0x00ffffffU) || (v.col >> 24) == 0)
            continue;
        top = std::min(top, v.pos.y);
        bottom = std::max(bottom, v.pos.y);
    }
    EXPECT_NEAR(top, rect.min.y + 4, 1);
    EXPECT_NEAR(bottom, rect.max.y - 4, 1);
}
