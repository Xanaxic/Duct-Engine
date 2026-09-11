#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_scene_pane_providers.h"
#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_geometry.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <ranges>
#include <string_view>

namespace {

using namespace duct::editor;

struct WorkspaceFixture {
    ScenePaneFrameContext frameContext;
    std::optional<FrozenPaneRegistry> paneRegistry;
    std::optional<SceneWorkspacePaneKeys> paneKeys;
    std::optional<ProductLayout> productLayout;
    std::optional<::duct::editor::workspace::Session> session;
};

[[nodiscard]] auto MakeWorkspaceFixture() -> WorkspaceFixture {
    WorkspaceFixture result;
    PaneRegistry registry;
    result.paneKeys.emplace(
        std::move(RegisterScenePanes(registry, result.frameContext)).Unwrap());
    result.paneRegistry.emplace(std::move(registry.Freeze()).Unwrap());
    result.productLayout.emplace(
        std::move(ResolveProductLayout(1280.0F, 720.0F, duct::test::MakeLayoutScale()))
            .Unwrap());
    auto defaults =
        std::move(BuildDefaultSceneWorkspaceLayout(*result.paneRegistry, *result.paneKeys,
                                                   result.productLayout->workspaceMetrics))
            .Unwrap();
    ::duct::editor::workspace::AcceptedState accepted{
        .layout = std::move(defaults.layout),
        .anchors = defaults.anchors,
        .toolStation = ::duct::editor::workspace::ToolStationState{},
    };
    result.session.emplace(std::move(::duct::editor::workspace::Session::Create(
                                         std::move(accepted), *result.paneRegistry))
                               .Unwrap());
    return result;
}

TEST(EditorProductLayout, ResolvesWorkspaceAndSizeContractsFromProductChrome) {
    auto layout = ResolveProductLayout(1280.0F, 720.0F, duct::test::MakeLayoutScale());

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FLOAT_EQ(layout.Unwrap().workspace.x, 0.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().workspace.y, 112.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().workspace.width, 1280.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().workspace.height, 586.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().viewportSizeContract.usableMinimum.width, 640.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().viewportSizeContract.usableMinimum.height, 360.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().viewportSizeContract.emergencyMinimum.width, 480.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().viewportSizeContract.emergencyMinimum.height, 270.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().workspaceMetrics.toolStationUsableMinimum.width, 260.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().workspaceMetrics.splitterThickness, 4.0F);
}

TEST(EditorProductLayout, ScalesToolStationMetricsWithUiScale) {
    auto layout = ResolveProductLayout(
        1280.0F, 720.0F, duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent150));

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FLOAT_EQ(layout.Unwrap().workspaceMetrics.toolStationUsableMinimum.width, 390.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().workspaceMetrics.toolStationUsableMinimum.height, 480.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().workspaceMetrics.splitterThickness, 6.0F);
}

TEST(EditorProductLayout, PlacesEveryProductRegionAtDesktopOriginWithoutChangingExtents) {
    auto resolved = ResolveProductLayout(1280.0F, 720.0F, duct::test::MakeLayoutScale());
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();

    auto placed =
        PlaceProductLayout(std::move(resolved).Unwrap(), {.x = 240.0F, .y = 135.0F});

    ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
    const auto& layout = placed.Unwrap();
    EXPECT_FLOAT_EQ(layout.titleBar.x, 240.0F);
    EXPECT_FLOAT_EQ(layout.titleBar.y, 135.0F);
    EXPECT_FLOAT_EQ(layout.globalToolbar.x, 240.0F);
    EXPECT_FLOAT_EQ(layout.globalToolbar.y, 179.0F);
    EXPECT_FLOAT_EQ(layout.workspaceBackground.x, 240.0F);
    EXPECT_FLOAT_EQ(layout.workspaceBackground.y, 213.0F);
    EXPECT_FLOAT_EQ(layout.contextToolbar.x, 244.0F);
    EXPECT_FLOAT_EQ(layout.contextToolbar.y, 214.0F);
    EXPECT_FLOAT_EQ(layout.workspace.x, 240.0F);
    EXPECT_FLOAT_EQ(layout.workspace.y, 247.0F);
    EXPECT_FLOAT_EQ(layout.statusBar.x, 240.0F);
    EXPECT_FLOAT_EQ(layout.statusBar.y, 833.0F);
    EXPECT_FLOAT_EQ(layout.workspace.width, 1280.0F);
    EXPECT_FLOAT_EQ(layout.workspace.height, 586.0F);
    EXPECT_FLOAT_EQ(layout.workspaceMetrics.workspaceExtent.width, 1280.0F);
    EXPECT_FLOAT_EQ(layout.workspaceMetrics.workspaceExtent.height, 586.0F);
}

TEST(EditorProductLayout, ResolvesResetConfirmationRegionsFromAuthoredGeometry) {
    auto layout =
        ResolveResetConfirmationLayout(100.0F, 80.0F, duct::test::MakeLayoutScale());

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FLOAT_EQ(layout.Unwrap().modal.x, 100.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().modal.y, 80.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().modal.width, 400.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().modal.height, 184.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().header.y, 80.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().header.height, 48.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().body.y, 128.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().body.height, 80.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().footer.y, 208.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().footer.height, 56.0F);
}

TEST(EditorProductMainMenu, ProjectsStablePaneKeysFromRegistryAndAcceptedState) {
    auto fixture = MakeWorkspaceFixture();
    auto geometry =
        std::move(
            ::duct::editor::workspace::SolveGeometry({
                .layout = fixture.session->AcceptedState().layout,
                .paneRegistry = *fixture.paneRegistry,
                .anchors = fixture.session->AcceptedState().anchors,
                .toolStation = fixture.session->AcceptedState().toolStation,
                .workspaceRect = fixture.productLayout->workspace,
                .viewportSizeContract = fixture.productLayout->viewportSizeContract,
                .splitterThickness = fixture.productLayout->workspaceMetrics.splitterThickness,
                .uiScale = duct::test::MakeLayoutScale(),
                .paneTabHeight = 19.0F,
            }))
            .Unwrap();
    ASSERT_TRUE(
        fixture.session
            ->ClosePane(
                {.pane = fixture.paneKeys->output, .baseRevision = 0U, .geometryGeneration = 1U},
                geometry)
            .IsOk());

    auto model =
        BuildMainMenuModel(*fixture.paneRegistry, fixture.session->AcceptedState());

    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    ASSERT_TRUE(model.Unwrap().workspace.has_value());
    const auto& workspace = *model.Unwrap().workspace;
    ASSERT_EQ(workspace.panels.size(), 2U);
    ASSERT_EQ(workspace.utilities.size(), 3U);
    EXPECT_EQ(workspace.panels[0].pane.value, "scene.hierarchy");
    EXPECT_EQ(workspace.panels[1].pane.value, "scene.inspector");
    const auto output =
        std::ranges::find(workspace.utilities, std::string_view{"scene.output_log"},
                          [](const auto& item) { return std::string_view{item.pane.value}; });
    ASSERT_NE(output, workspace.utilities.end());
    EXPECT_FALSE(output->open);
}

TEST(EditorViewportController, ObservesProductViewportWindowAndGeometry) {
    ViewportController viewport;
    viewport.BeginViewportLayoutFrame();
    const ::duct::editor::scene_viewport::PaneGeometry geometry{
        .paneRect = {.min = {0.0F, 0.0F}, .max = {800.0F, 600.0F}},
        .imageRect = {.min = {8.0F, 32.0F}, .max = {792.0F, 592.0F}},
        .dpiScale = 1.25F,
        .visible = true,
        .paneFocused = true,
    };

    const duct::platform::WindowId window{.index = 7U, .generation = 1U};
    auto observed = viewport.ObserveViewportPane(window, geometry);

    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    ASSERT_TRUE(viewport.CurrentPane().has_value());
    EXPECT_EQ(viewport.CurrentPane()->window, window);
    EXPECT_EQ(viewport.CurrentPane()->renderSize.width, 980U);
    EXPECT_EQ(viewport.CurrentPane()->renderSize.height, 700U);
}

} // namespace
