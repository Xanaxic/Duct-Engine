#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;

constexpr std::array kCells{
    ::duct::editor::scene_viewport::CellModel{"perspective", "Perspective"},
    ::duct::editor::scene_viewport::CellModel{"top", "Top"},
    ::duct::editor::scene_viewport::CellModel{"front", "Front"},
    ::duct::editor::scene_viewport::CellModel{"side", "Side"},
};
constexpr std::array<std::string_view, 3> kStats{"144 FPS", "2.84 M tris", "1,126 draws"};

[[nodiscard]] auto ValidModel() -> ::duct::editor::scene_viewport::Model {
    return {.cells = kCells,
            .activeCellId = "perspective",
            .stats = kStats,
            .toolLabel = "SELECT",
            .coordinateSummary = "OBJECT · WORLD  /  Grid 16 cm  Angle 15°"};
}

[[nodiscard]] auto ValidLayout() -> ::duct::editor::scene_viewport::Layout {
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
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(ValidModel()).IsOk());

    auto missingActive = ValidModel();
    missingActive.activeCellId = "missing";
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(missingActive).IsErr());

    constexpr std::array duplicateCells{
        ::duct::editor::scene_viewport::CellModel{"perspective", "Perspective"},
        ::duct::editor::scene_viewport::CellModel{"perspective", "Top"},
        ::duct::editor::scene_viewport::CellModel{"front", "Front"},
        ::duct::editor::scene_viewport::CellModel{"side", "Side"},
    };
    auto duplicate = ValidModel();
    duplicate.cells = duplicateCells;
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(duplicate).IsErr());

    auto invalidMode = ValidModel();
    invalidMode.layoutMode = static_cast<::duct::editor::scene_viewport::LayoutMode>(255);
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(invalidMode).IsErr());

    auto invalidTransport = ValidModel();
    invalidTransport.transport = static_cast<::duct::editor::scene_viewport::TransportState>(255);
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateModel(invalidTransport).IsErr());
}

TEST(EditorSceneViewportContract, RequiresFourContainedNonOverlappingCells) {
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateLayout(ValidLayout()).IsOk());

    auto overlapping = ValidLayout();
    overlapping.cells[1].min.x = 500.0F;
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateLayout(overlapping).IsErr());

    auto outside = ValidLayout();
    outside.cells[3].max.x = 1101.0F;
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateLayout(outside).IsErr());

    auto invalidOcclusion = ValidLayout();
    invalidOcclusion.occludedBottom = 99.0F;
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidateLayout(invalidOcclusion).IsErr());
}

TEST(EditorSceneViewportContract, LayoutAndTransportChromeOccupyPointer) {
    const auto layout = ValidLayout();
    auto model = ValidModel();
    model.layoutControlEnabled = false;
    model.transportControlsEnabled = false;
    const auto scale = duct::test::MakeLayoutScale();

    EXPECT_TRUE(::duct::editor::scene_viewport::ChromeContainsPointer(
        layout, model, scale,
        {.x = layout.viewport.max.x - 70.0F, .y = layout.viewport.min.y + 10.0F}));
    EXPECT_TRUE(::duct::editor::scene_viewport::ChromeContainsPointer(
        layout, model, scale,
        {.x = layout.viewport.min.x + layout.viewport.Width() * 0.5F,
         .y = layout.viewport.min.y + 10.0F}));
    EXPECT_FALSE(::duct::editor::scene_viewport::ChromeContainsPointer(
        layout, model, scale,
        {.x = layout.viewport.min.x + layout.viewport.Width() * 0.5F,
         .y = layout.viewport.min.y + layout.viewport.Height() * 0.5F}));
}

TEST(EditorSceneViewportContract, QuadCellChromeFollowsLayoutControl) {
    const auto layout = ValidLayout();
    auto model = ValidModel();
    model.layoutMode = ::duct::editor::scene_viewport::LayoutMode::Quad;
    model.layoutControlEnabled = false;
    const auto scale = duct::test::MakeLayoutScale();
    const duct::dgui::Vec2 cellCenter{
        .x = (layout.cells[0].min.x + layout.cells[0].max.x) * 0.5F,
        .y = (layout.cells[0].min.y + layout.cells[0].max.y) * 0.5F,
    };

    EXPECT_FALSE(
        ::duct::editor::scene_viewport::ChromeContainsPointer(layout, model, scale, cellCenter));

    model.layoutControlEnabled = true;
    EXPECT_TRUE(
        ::duct::editor::scene_viewport::ChromeContainsPointer(layout, model, scale, cellCenter));
}

} // namespace
