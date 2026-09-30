#include "engine/ui/editor_widgets/duct_card.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

[[nodiscard]] auto DrawCard(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                            const duct::editor_widgets::CardDesc& desc)
    -> duct::Result<duct::editor_widgets::CardResult> {
    duct::dgui::test::ImGuiWindowScope window{"catalog card", 360.0F, 240.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::CardResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::CardResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::Card(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::CardResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctCard, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    duct::editor_widgets::CardDesc missingId{
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 300.0F, .y = 210.0F}},
        .scale = duct::test::MakeLayoutScale(),
    };
    const auto missingIdResult =
        duct::editor_widgets::Card(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = missingId;
    emptyRect.id = {.value = "test.template.card"};
    emptyRect.rect.max = emptyRect.rect.min;
    const auto emptyRectResult =
        duct::editor_widgets::Card(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctCard, ReportsTemplateCardPressWithoutOwningSelectionState) {
    duct::dgui::test::ImGuiContextGuard guard(360.0F, 240.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const duct::editor_widgets::CardDesc card{
        .id = {.value = "test.template.card"},
        .rect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 320.0F, .y = 210.0F}},
        .kind = duct::editor_widgets::CardKind::ProjectManagerTemplate,
        .scale = duct::test::MakeLayoutScale(),
    };

    auto initial = DrawCard(runtime, fixture, card);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    duct::dgui::test::QueueMousePosition(160.0F, 120.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto held = DrawCard(runtime, fixture, card);
    ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    duct::dgui::test::QueueMousePosition(160.0F, 120.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto pressed = DrawCard(runtime, fixture, card);

    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().interaction.pressed);
}
