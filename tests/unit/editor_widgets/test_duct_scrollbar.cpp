#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"

#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

[[nodiscard]] auto MakeDesc() -> duct::editor_widgets::ScrollbarDesc {
    return {
        .id = {.value = "test.scrollbar"},
        .rect = {.min = {.x = 20.0F, .y = 20.0F}, .max = {.x = 31.0F, .y = 70.0F}},
        .kind = duct::editor_widgets::ScrollbarKind::WorkTray,
        .contentHeight = 100.0F,
        .offset = 0.0F,
        .scale = duct::test::MakeLayoutScale(),
    };
}

[[nodiscard]] auto DrawScrollbar(duct::dgui::Runtime& runtime,
                                 duct::tests::ui_draw::Context& fixture,
                                 const duct::editor_widgets::ScrollbarDesc& desc)
    -> duct::Result<duct::editor_widgets::ScrollbarResult> {
    duct::dgui::test::ImGuiWindowScope window{"duct scrollbar", 220.0F, 160.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::ScrollbarResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::ScrollbarResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::Scrollbar(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::ScrollbarResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctScrollbar, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeDesc();
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::Scrollbar(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidDomain = MakeDesc();
    invalidDomain.rect.max.y = invalidDomain.rect.min.y;
    auto invalidDomainResult =
        duct::editor_widgets::Scrollbar(inactiveContext, inactiveCanvas, invalidDomain);
    ASSERT_TRUE(invalidDomainResult.IsErr());
    EXPECT_EQ(invalidDomainResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctScrollbar, FittingContentProducesNoVisibleScrollbar) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto desc = MakeDesc();
    desc.contentHeight = desc.rect.Height();

    auto result = DrawScrollbar(runtime, fixture, desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().visible);
    EXPECT_FALSE(result.Unwrap().offsetChanged);
    EXPECT_FLOAT_EQ(result.Unwrap().offset, 0.0F);
}

TEST(DuctScrollbar, DrawsApprovedWorkTrayAndInspectorKinds) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto workTray = MakeDesc();

    auto workTrayResult = DrawScrollbar(runtime, fixture, workTray);
    ASSERT_TRUE(workTrayResult.IsOk()) << workTrayResult.GetError().Message();
    EXPECT_TRUE(workTrayResult.Unwrap().visible);

    auto inspector = MakeDesc();
    inspector.id = {.value = "test.inspector.scrollbar"};
    inspector.kind = duct::editor_widgets::ScrollbarKind::Inspector;
    inspector.scale = duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent125);
    inspector.rect.max.x = inspector.rect.min.x + 11.0F * inspector.scale.Value();
    auto inspectorResult = DrawScrollbar(runtime, fixture, inspector);
    ASSERT_TRUE(inspectorResult.IsOk()) << inspectorResult.GetError().Message();
    EXPECT_TRUE(inspectorResult.Unwrap().visible);
}

TEST(DuctScrollbar, DrawsApprovedHierarchyKind) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto hierarchy = MakeDesc();
    hierarchy.id = {.value = "test.hierarchy.scrollbar"};
    hierarchy.kind = duct::editor_widgets::ScrollbarKind::Hierarchy;

    auto result = DrawScrollbar(runtime, fixture, hierarchy);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().visible);
}

TEST(DuctScrollbar, DrawsApprovedAssetBrowserKind) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto assetBrowser = MakeDesc();
    assetBrowser.id = {.value = "test.asset_browser.scrollbar.thumb"};
    assetBrowser.kind = duct::editor_widgets::ScrollbarKind::AssetBrowser;

    auto result = DrawScrollbar(runtime, fixture, assetBrowser);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().visible);
}

TEST(DuctScrollbar, ActiveThumbDragReturnsClampedPhysicalOffset) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto desc = MakeDesc();

    ASSERT_TRUE(DrawScrollbar(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(25.0F, 35.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawScrollbar(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(25.0F, 45.0F);
    desc.dragDeltaY = 10.0F;
    auto dragged = DrawScrollbar(runtime, fixture, desc);

    ASSERT_TRUE(dragged.IsOk()) << dragged.GetError().Message();
    EXPECT_TRUE(dragged.Unwrap().interaction.active);
    EXPECT_TRUE(dragged.Unwrap().offsetChanged);
    EXPECT_FLOAT_EQ(dragged.Unwrap().offset, 20.0F);

    duct::dgui::test::QueuePrimaryMouseButton(false);
}
