#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;

constexpr std::array kCells{
    SceneViewportCellModel{"perspective", "Perspective"},
    SceneViewportCellModel{"top", "Top"},
    SceneViewportCellModel{"front", "Front"},
    SceneViewportCellModel{"side", "Side"},
};
constexpr std::array<std::string_view, 3> kStats{"144 FPS", "2.84 M tris", "1,126 draws"};

[[nodiscard]] auto ValidModel() -> SceneViewportModel {
    return {.cells = kCells,
            .activeCellId = "perspective",
            .stats = kStats,
            .toolLabel = "SELECT",
            .coordinateSummary = "OBJECT · WORLD  /  Grid 16 cm  Angle 15°"};
}

[[nodiscard]] auto ValidLayout() -> SceneViewportLayout {
    return {
        .viewport = {.min = {.x = 100.0F, .y = 100.0F}, .max = {.x = 1100.0F, .y = 700.0F}},
        .cells = {{{.min = {.x = 100.0F, .y = 100.0F}, .max = {.x = 599.0F, .y = 399.0F}},
                   {.min = {.x = 601.0F, .y = 100.0F}, .max = {.x = 1100.0F, .y = 399.0F}},
                   {.min = {.x = 100.0F, .y = 401.0F}, .max = {.x = 599.0F, .y = 700.0F}},
                   {.min = {.x = 601.0F, .y = 401.0F}, .max = {.x = 1100.0F, .y = 700.0F}}}},
        .occludedBottom = 620.0F,
    };
}

TEST(EditorSceneViewportContract, RequiresStableCellsAndCompleteHudText) {
    EXPECT_TRUE(ValidateSceneViewportModel(ValidModel()).IsOk());

    auto missingActive = ValidModel();
    missingActive.activeCellId = "missing";
    EXPECT_TRUE(ValidateSceneViewportModel(missingActive).IsErr());

    constexpr std::array duplicateCells{
        SceneViewportCellModel{"perspective", "Perspective"},
        SceneViewportCellModel{"perspective", "Top"},
        SceneViewportCellModel{"front", "Front"},
        SceneViewportCellModel{"side", "Side"},
    };
    auto duplicate = ValidModel();
    duplicate.cells = duplicateCells;
    EXPECT_TRUE(ValidateSceneViewportModel(duplicate).IsErr());

    auto invalidMode = ValidModel();
    invalidMode.layoutMode = static_cast<SceneViewportLayoutMode>(255);
    EXPECT_TRUE(ValidateSceneViewportModel(invalidMode).IsErr());

    auto invalidTransport = ValidModel();
    invalidTransport.transport = static_cast<SceneViewportTransportState>(255);
    EXPECT_TRUE(ValidateSceneViewportModel(invalidTransport).IsErr());
}

TEST(EditorSceneViewportContract, RequiresFourContainedNonOverlappingCells) {
    EXPECT_TRUE(ValidateSceneViewportLayout(ValidLayout()).IsOk());

    auto overlapping = ValidLayout();
    overlapping.cells[1].min.x = 500.0F;
    EXPECT_TRUE(ValidateSceneViewportLayout(overlapping).IsErr());

    auto outside = ValidLayout();
    outside.cells[3].max.x = 1101.0F;
    EXPECT_TRUE(ValidateSceneViewportLayout(outside).IsErr());

    auto invalidOcclusion = ValidLayout();
    invalidOcclusion.occludedBottom = 99.0F;
    EXPECT_TRUE(ValidateSceneViewportLayout(invalidOcclusion).IsErr());
}

TEST(EditorSceneViewportContract, LayoutAndTransportChromeOccupyPointer) {
    const auto layout = ValidLayout();
    auto model = ValidModel();
    model.layoutControlEnabled = false;
    model.transportControlsEnabled = false;
    const auto scale = duct::test::MakeUiLayoutScale();

    EXPECT_TRUE(SceneViewportChromeContainsPointer(
        layout, model, scale,
        {.x = layout.viewport.max.x - 70.0F, .y = layout.viewport.min.y + 10.0F}));
    EXPECT_TRUE(SceneViewportChromeContainsPointer(
        layout, model, scale,
        {.x = layout.viewport.min.x + layout.viewport.Width() * 0.5F,
         .y = layout.viewport.min.y + 10.0F}));
    EXPECT_FALSE(SceneViewportChromeContainsPointer(
        layout, model, scale,
        {.x = layout.viewport.min.x + layout.viewport.Width() * 0.5F,
         .y = layout.viewport.min.y + layout.viewport.Height() * 0.5F}));
}

TEST(EditorSceneViewportContract, QuadCellChromeFollowsLayoutControl) {
    const auto layout = ValidLayout();
    auto model = ValidModel();
    model.layoutMode = SceneViewportLayoutMode::Quad;
    model.layoutControlEnabled = false;
    const auto scale = duct::test::MakeUiLayoutScale();
    const duct::dgui::Vec2 cellCenter{
        .x = (layout.cells[0].min.x + layout.cells[0].max.x) * 0.5F,
        .y = (layout.cells[0].min.y + layout.cells[0].max.y) * 0.5F,
    };

    EXPECT_FALSE(SceneViewportChromeContainsPointer(layout, model, scale, cellCenter));

    model.layoutControlEnabled = true;
    EXPECT_TRUE(SceneViewportChromeContainsPointer(layout, model, scale, cellCenter));
}

} // namespace
