#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

[[nodiscard]] auto MakeBasicDesc() -> duct::editor_widgets::TabDesc {
    return {
        .id = {.value = "test.hierarchy.tab.scene"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 82.0F, .y = 67.0F}},
        .label = "Scene",
        .kind = duct::editor_widgets::TabKind::Basic,
        .fontRole = duct::ui_theme::FontRole::Annotation,
        .scale = duct::test::MakeLayoutScale(),
    };
}

[[nodiscard]] auto DrawTab(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture,
                           const duct::editor_widgets::TabDesc& desc)
    -> duct::Result<duct::editor_widgets::TabResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary tab", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::TabResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::TabResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::Tab(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::TabResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctTab, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeBasicDesc();
    missingId.id = {};
    auto missingIdResult = duct::editor_widgets::Tab(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyLabel = MakeBasicDesc();
    emptyLabel.label = {};
    auto emptyLabelResult = duct::editor_widgets::Tab(inactiveContext, inactiveCanvas, emptyLabel);
    ASSERT_TRUE(emptyLabelResult.IsErr());
    EXPECT_EQ(emptyLabelResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeBasicDesc();
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult = duct::editor_widgets::Tab(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctTab, SelectedBasicTabDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto desc = MakeBasicDesc();
    desc.selected = true;

    auto result = DrawTab(runtime, fixture, desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::ButtonInteractionState::Selected);
    EXPECT_FALSE(result.Unwrap().interaction.pressed);
}

TEST(DuctTab, PressedHitReportsInteractionWithoutMutatingCallerSelection) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto desc = MakeBasicDesc();

    ASSERT_TRUE(DrawTab(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(50.0F, 52.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawTab(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(50.0F, 52.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto pressed = DrawTab(runtime, fixture, desc);

    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().interaction.pressed);
    EXPECT_NE(pressed.Unwrap().interactionState, duct::dgui::ButtonInteractionState::Selected);
    EXPECT_FALSE(desc.selected);
}

TEST(DuctTab, WorkspaceKindDrawsIdleChromeWithoutDragOrOverflow) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const duct::editor_widgets::TabDesc desc{
        .id = {.value = "workspace-tab-1"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 152.0F, .y = 74.0F}},
        .label = "Scene",
        .kind = duct::editor_widgets::TabKind::Workspace,
        .fontRole = duct::ui_theme::FontRole::Ui,
        .scale = duct::test::MakeLayoutScale(),
    };

    auto result = DrawTab(runtime, fixture, desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::ButtonInteractionState::Idle);
}

TEST(DuctTab, BasicIconTabDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const duct::editor_widgets::TabDesc desc{
        .id = {.value = "editor.work_tray.tab.0"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 132.0F, .y = 67.0F}},
        .label = "Asset Browser",
        .kind = duct::editor_widgets::TabKind::Basic,
        .fontRole = duct::ui_theme::FontRole::Body,
        .icon = duct::ui_theme::EditorIconRole::EditorAssetBrowser,
        .selected = true,
        .scale = duct::test::MakeLayoutScale(),
    };

    auto result = DrawTab(runtime, fixture, desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::ButtonInteractionState::Selected);
    EXPECT_FALSE(result.Unwrap().interaction.pressed);
}

TEST(DuctTab, PaneKindDrawsCompactIconTabAndReportsSelectedState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    const duct::editor_widgets::TabDesc desc{
        .id = {.value = "editor.workspace.pane_tab.asset_browser"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 109.0F, .y = 59.0F}},
        .label = "Asset Browser",
        .kind = duct::editor_widgets::TabKind::Pane,
        .fontRole = duct::ui_theme::FontRole::Body,
        .icon = duct::ui_theme::EditorIconRole::EditorAssetBrowser,
        .selected = true,
        .scale = duct::test::MakeLayoutScale(),
    };

    auto result = DrawTab(runtime, fixture, desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::ButtonInteractionState::Selected);
}
