#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>

namespace {

using namespace duct::editor;

constexpr std::array kViewportCells{
    ::duct::editor::scene_viewport::CellModel{"perspective", "Perspective"},
    ::duct::editor::scene_viewport::CellModel{"top", "Top"},
    ::duct::editor::scene_viewport::CellModel{"front", "Front"},
    ::duct::editor::scene_viewport::CellModel{"side", "Side"},
};
constexpr std::array<std::string_view, 3> kStats{"144 FPS", "2.84 M tris", "1,126 draws"};

TEST(EditorPaneSurfaceContracts, ToolboxOwnsExpandedAndRailOnlyGeometry) {
    ToolboxSurfaceDesc desc{
        .contentRect = {{0.0F, 0.0F}, {320.0F, 700.0F}},
        .model = {.selectedTool = SceneTool::Select,
                  .contextDeckOpen = true,
                  .contextDecks = MakeDefaultSceneContextDeckModels()},
        .uiScale = duct::test::MakeLayoutScale(),
    };
    EXPECT_TRUE(ValidateToolbox(desc).IsOk());

    desc.model.contextDeckOpen = false;
    desc.contentRect.max.x = 40.0F;
    EXPECT_TRUE(ValidateToolbox(desc).IsOk());

    desc.contentRect.max.x = 32.5F;
    EXPECT_TRUE(ValidateToolbox(desc).IsOk());

    desc.contentRect.max.x = 31.9F;
    EXPECT_TRUE(ValidateToolbox(desc).IsOk());

    // An expanded deck can be requested before native docking has materialized its preferred
    // width. The draw path keeps the rail and skips deck controls until this minimum is reached.
    desc.model.contextDeckOpen = true;
    EXPECT_TRUE(ValidateToolbox(desc).IsOk());

    desc.metrics.minimumContextDeckWidth = 0.0F;
    EXPECT_TRUE(ValidateToolbox(desc).IsErr());
}

TEST(EditorPaneSurfaceContracts, ToolboxRailColumnStaysPutWhenTheContextDeckOpens) {
    ToolboxSurfaceDesc desc{
        .contentRect = {{12.0F, 8.0F}, {52.0F, 708.0F}},
        .model = {.selectedTool = SceneTool::Select,
                  .contextDeckOpen = false,
                  .contextDecks = MakeDefaultSceneContextDeckModels()},
        .uiScale = duct::test::MakeLayoutScale(),
    };
    const auto collapsedRail = ToolboxToolRailRect(desc);
    EXPECT_FLOAT_EQ(collapsedRail.min.x, 12.0F);
    EXPECT_FLOAT_EQ(collapsedRail.max.x, 52.0F);

    desc.model.contextDeckOpen = true;
    desc.contentRect.max.x = 332.0F;
    const auto expandedRail = ToolboxToolRailRect(desc);
    EXPECT_FLOAT_EQ(expandedRail.min.x, collapsedRail.min.x);
    EXPECT_FLOAT_EQ(expandedRail.max.x, collapsedRail.max.x);
    EXPECT_FLOAT_EQ(ToolboxContextDeckRect(desc).min.x, expandedRail.max.x);

    desc.uiScale = duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent150);
    const auto scaledRail = ToolboxToolRailRect(desc);
    EXPECT_FLOAT_EQ(scaledRail.min.x, 12.0F);
    EXPECT_FLOAT_EQ(scaledRail.max.x, 72.0F);
}

TEST(EditorPaneSurfaceContracts, ExpandedDeckUsesProjectedToolShortcut) {
    duct::dgui::test::ImGuiContextGuard native{800, 700};
    duct::tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    duct::dgui::Runtime runtime;
    duct::dgui::test::ImGuiWindowScope window{"toolbox shortcut", 800, 700};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk());
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk());
    auto canvas = std::move(canvasResult).Unwrap();
    auto foregroundResult = duct::dgui::Canvas::Create(frame, duct::dgui::CanvasLayer::Foreground);
    ASSERT_TRUE(foregroundResult.IsOk());
    auto foreground = std::move(foregroundResult).Unwrap();
    const auto& fonts = fixture.theme.Current()->fonts;
    const auto font = [&](duct::ui_theme::FontRole role) {
        return fonts[static_cast<std::size_t>(role)];
    };
    ToolboxSurfaceDesc desc{
        .contentRect = {{0, 0}, {320, 700}},
        .model = {.selectedTool = SceneTool::Move,
                  .contextDeckOpen = true,
                  .contextDecks = MakeDefaultSceneContextDeckModels()},
        .fonts = {.panelTitle = font(duct::ui_theme::FontRole::PanelTitle),
                  .deckSectionTitle = font(duct::ui_theme::FontRole::PanelTitle),
                  .body = font(duct::ui_theme::FontRole::Body),
                  .annotation = font(duct::ui_theme::FontRole::Annotation)},
        .uiScale = duct::test::MakeLayoutScale(),
    };
    desc.model.toolShortcuts[SceneToolIndex(SceneTool::Move)] = "Ctrl+M";
    const auto text = frame.Context().ResolveColor(duct::ui_theme::ColorRole::TextSecondary);
    ASSERT_TRUE(text.IsOk());
    desc.style.contextDeck.textMuted = text.Unwrap();

    const auto drawn = DrawToolbox(canvas, foreground, frame.Context(), desc);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    for (const char glyph : {'C', 't', 'r', 'l', '+', 'M'}) {
        EXPECT_TRUE(duct::dgui::test::FindWindowGlyphRect("toolbox shortcut", glyph,
                                                          desc.fonts.annotation.sizePx)
                        .has_value())
            << glyph;
    }
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(EditorPaneSurfaceContracts, ViewportDerivesItsLayoutFromThePaneContentRect) {
    ::duct::editor::scene_viewport::PaneDesc desc{
        .contentRect = {{100.0F, 80.0F}, {1100.0F, 700.0F}},
        .model = {.cells = kViewportCells,
                  .activeCellId = "perspective",
                  .stats = kStats,
                  .toolLabel = "SELECT",
                  .coordinateSummary = "OBJECT · WORLD"},
        .uiScale = duct::test::MakeLayoutScale(),
    };
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsOk());

    desc.model.layoutMode = ::duct::editor::scene_viewport::LayoutMode::Four;
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsOk());

    desc.textures[0] = ::duct::editor::scene_viewport::TextureSlot{
        .state = ::duct::editor::scene_viewport::TextureState::Valid,
    };
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsErr());
}

} // namespace
