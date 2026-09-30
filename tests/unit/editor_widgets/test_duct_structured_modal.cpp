#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

[[nodiscard]] auto MakeDesc() -> duct::editor_widgets::StructuredModalDesc {
    return {
        .id = {.value = "test.structured_modal"},
        .title = "Settings",
        .titleFontRole = duct::ui_theme::FontRole::PanelTitleStrong,
        .modalRect = {.min = {.x = 20.0F, .y = 20.0F}, .max = {.x = 400.0F, .y = 280.0F}},
        .headerRect = {.min = {.x = 20.0F, .y = 20.0F}, .max = {.x = 400.0F, .y = 78.0F}},
        .bodyRect = {.min = {.x = 20.0F, .y = 78.0F}, .max = {.x = 400.0F, .y = 220.0F}},
        .footerRect = {.min = {.x = 20.0F, .y = 220.0F}, .max = {.x = 400.0F, .y = 280.0F}},
        .sidebarRect =
            duct::dgui::Rect{.min = {.x = 20.0F, .y = 78.0F}, .max = {.x = 132.0F, .y = 220.0F}},
        .sidebarInsetRect =
            duct::dgui::Rect{.min = {.x = 28.0F, .y = 86.0F}, .max = {.x = 124.0F, .y = 212.0F}},
    };
}

[[nodiscard]] auto DrawModal(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                             const duct::editor_widgets::StructuredModalDesc& desc)
    -> duct::Result<duct::editor_widgets::StructuredModalResult> {
    duct::dgui::test::ImGuiWindowScope window{"structured modal", 440.0F, 320.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::StructuredModalResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::StructuredModalResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::StructuredModal(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::StructuredModalResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctStructuredModal, TilesHeaderBodyFooterAndRejectsInvalidBands) {
    const duct::dgui::Rect modal{.min = {.x = 100.0F, .y = 80.0F},
                                 .max = {.x = 500.0F, .y = 264.0F}};
    const auto regions = duct::editor_widgets::ResolveStructuredModalRegions(modal, 48.0F, 56.0F);
    ASSERT_TRUE(regions.IsOk()) << regions.GetError().Message();
    EXPECT_FLOAT_EQ(regions.Unwrap().headerRect.min.x, 100.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().headerRect.min.y, 80.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().headerRect.max.y, 128.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().bodyRect.min.y, 128.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().bodyRect.max.y, 208.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().footerRect.min.y, 208.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().footerRect.max.y, 264.0F);

    const auto shortHeader =
        duct::editor_widgets::ResolveStructuredModalRegions(modal, 24.0F, 56.0F);
    ASSERT_TRUE(shortHeader.IsErr());
    EXPECT_EQ(shortHeader.GetError().Code(), duct::ErrorCode::InvalidData);

    const auto noBody = duct::editor_widgets::ResolveStructuredModalRegions(modal, 80.0F, 120.0F);
    ASSERT_TRUE(noBody.IsErr());
    EXPECT_EQ(noBody.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctStructuredModal, ResolvesCatalogHeaderAndCloseGeometry) {
    const auto geometry = duct::editor_widgets::ResolveStructuredModalGeometry(MakeDesc());
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().titleRect.min.x, 40.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().titleRect.max.x, 344.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().closeButtonRect.min.x, 352.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().closeButtonRect.min.y, 31.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().closeButtonRect.max.x, 388.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().closeButtonRect.max.y, 67.0F);
}

TEST(DuctStructuredModal, RejectsUntiledRegionsAndOrphanSidebarInset) {
    auto untiled = MakeDesc();
    untiled.bodyRect.min.y += 1.0F;
    const auto untiledResult = duct::editor_widgets::ResolveStructuredModalGeometry(untiled);
    ASSERT_TRUE(untiledResult.IsErr());
    EXPECT_EQ(untiledResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto orphanInset = MakeDesc();
    orphanInset.sidebarRect.reset();
    const auto orphanResult = duct::editor_widgets::ResolveStructuredModalGeometry(orphanInset);
    ASSERT_TRUE(orphanResult.IsErr());
    EXPECT_EQ(orphanResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctStructuredModal, DrawsOptionalSidebarAndReturnsCloseClick) {
    duct::dgui::test::ImGuiContextGuard guard(440.0F, 320.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const auto desc = MakeDesc();

    auto initial = DrawModal(runtime, fixture, desc);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    EXPECT_FALSE(initial.Unwrap().closeClicked);

    duct::dgui::test::QueueMousePosition(370.0F, 49.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawModal(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(370.0F, 49.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto clicked = DrawModal(runtime, fixture, desc);

    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    EXPECT_TRUE(clicked.Unwrap().closeClicked);
}
