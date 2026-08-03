#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;

constexpr std::array kCells{
    EditorSceneViewportCellModel{"perspective", "Perspective"},
    EditorSceneViewportCellModel{"top", "Top"},
    EditorSceneViewportCellModel{"front", "Front"},
    EditorSceneViewportCellModel{"side", "Side"},
};
constexpr std::array<std::string_view, 3> kStats{"144 FPS", "2.84 M tris", "1,126 draws"};

[[nodiscard]] auto ValidModel() -> EditorSceneViewportModel {
    return {.cells = kCells,
            .activeCellId = "perspective",
            .stats = kStats,
            .toolLabel = "SELECT",
            .coordinateSummary = "OBJECT · WORLD  /  Grid 16 cm  Angle 15°"};
}

[[nodiscard]] auto ValidLayout() -> EditorSceneViewportLayout {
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
    EXPECT_TRUE(ValidateEditorSceneViewportModel(ValidModel()).IsOk());

    auto missingActive = ValidModel();
    missingActive.activeCellId = "missing";
    EXPECT_TRUE(ValidateEditorSceneViewportModel(missingActive).IsErr());

    constexpr std::array duplicateCells{
        EditorSceneViewportCellModel{"perspective", "Perspective"},
        EditorSceneViewportCellModel{"perspective", "Top"},
        EditorSceneViewportCellModel{"front", "Front"},
        EditorSceneViewportCellModel{"side", "Side"},
    };
    auto duplicate = ValidModel();
    duplicate.cells = duplicateCells;
    EXPECT_TRUE(ValidateEditorSceneViewportModel(duplicate).IsErr());

    auto invalidMode = ValidModel();
    invalidMode.layoutMode = static_cast<EditorSceneViewportLayoutMode>(255);
    EXPECT_TRUE(ValidateEditorSceneViewportModel(invalidMode).IsErr());

    auto invalidTransport = ValidModel();
    invalidTransport.transport = static_cast<EditorSceneViewportTransportState>(255);
    EXPECT_TRUE(ValidateEditorSceneViewportModel(invalidTransport).IsErr());
}

TEST(EditorSceneViewportContract, RequiresFourContainedNonOverlappingCells) {
    EXPECT_TRUE(ValidateEditorSceneViewportLayout(ValidLayout()).IsOk());

    auto overlapping = ValidLayout();
    overlapping.cells[1].min.x = 500.0F;
    EXPECT_TRUE(ValidateEditorSceneViewportLayout(overlapping).IsErr());

    auto outside = ValidLayout();
    outside.cells[3].max.x = 1101.0F;
    EXPECT_TRUE(ValidateEditorSceneViewportLayout(outside).IsErr());

    auto invalidOcclusion = ValidLayout();
    invalidOcclusion.occludedBottom = 99.0F;
    EXPECT_TRUE(ValidateEditorSceneViewportLayout(invalidOcclusion).IsErr());
}

} // namespace
