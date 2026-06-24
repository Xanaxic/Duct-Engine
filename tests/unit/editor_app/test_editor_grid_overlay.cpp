// PR 8 (E6.7) — editor grid floor overlay build.
//
// Verifies the CPU seam that the editor host runs each frame: the grid is built
// into an EditorDebugDrawList from theme-role colours (GridMinor / GridMajor /
// GizmoX / GizmoZ), with no hardcoded colour fallback when no theme is applied.

#include "editor-app/app/editor_grid_overlay.h"

#include "engine/ui/editor_framework/editor_debug_draw_list.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <cstddef>
#include <gtest/gtest.h>

namespace {

using duct::imgui_theme::EditorColorRole;
using duct::imgui_theme::EditorThemeRuntimeStore;
using duct::imgui_theme::EditorThemeRuntimeTokens;

// Build a runtime tokens object with distinct, recognizable grid colours.
EditorThemeRuntimeTokens MakeTokensWithGridColours() {
    EditorThemeRuntimeTokens tokens{};
    tokens.colors[static_cast<std::size_t>(EditorColorRole::GridMinor)] = {0.1F, 0.1F, 0.1F, 1.0F};
    tokens.colors[static_cast<std::size_t>(EditorColorRole::GridMajor)] = {0.2F, 0.2F, 0.2F, 1.0F};
    tokens.colors[static_cast<std::size_t>(EditorColorRole::GizmoX)] = {1.0F, 0.0F, 0.0F, 1.0F};
    tokens.colors[static_cast<std::size_t>(EditorColorRole::GizmoZ)] = {0.0F, 0.0F, 1.0F, 1.0F};
    return tokens;
}

TEST(EditorGridOverlay, NoThemeAppliedReturnsErrAndLeavesListEmpty) {
    EditorThemeRuntimeStore emptyStore; // Current() == nullptr
    duct::editor::EditorDebugDrawList list;
    list.AddLine({0, 0, 0}, {1, 1, 1}, {1, 1, 1, 1}); // pre-existing content

    auto result =
        duct::editor::BuildEditorGridOverlay(emptyStore, duct::editor::EditorGridConfig{}, list);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(list.VertexCount(), 0U); // cleared, no hardcoded fallback grid
}

TEST(EditorGridOverlay, BuildsGridWithExpectedLineCount) {
    EditorThemeRuntimeStore store;
    ASSERT_TRUE(store.Apply(MakeTokensWithGridColours()).IsOk());

    duct::editor::EditorDebugDrawList list;
    duct::editor::EditorGridConfig config{.spacingMinor = 1.0F, .halfLineCount = 10};

    auto result = duct::editor::BuildEditorGridOverlay(store, config, list);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    // AddGridXZ emits (2*halfLineCount + 1) lines per axis, two axes:
    //   2 * (2*10 + 1) = 42 lines = 84 vertices.
    EXPECT_EQ(list.LineCount(), 42U);
    EXPECT_EQ(list.VertexCount(), 84U);
}

TEST(EditorGridOverlay, GridColoursComeFromThemeRoles) {
    EditorThemeRuntimeStore store;
    ASSERT_TRUE(store.Apply(MakeTokensWithGridColours()).IsOk());

    duct::editor::EditorDebugDrawList list;
    auto result =
        duct::editor::BuildEditorGridOverlay(store, duct::editor::EditorGridConfig{}, list);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    // Every vertex colour must be one of the four theme grid/axis colours — never
    // an arbitrary hardcoded colour. (Verifies colours are sourced from the theme.)
    for (const auto& v : list.GetVertices()) {
        const bool isMinor = v.color.x == 0.1F && v.color.y == 0.1F && v.color.z == 0.1F;
        const bool isMajor = v.color.x == 0.2F && v.color.y == 0.2F && v.color.z == 0.2F;
        const bool isAxisX = v.color.x == 1.0F && v.color.y == 0.0F && v.color.z == 0.0F;
        const bool isAxisZ = v.color.x == 0.0F && v.color.y == 0.0F && v.color.z == 1.0F;
        EXPECT_TRUE(isMinor || isMajor || isAxisX || isAxisZ)
            << "vertex colour not from a theme role: (" << v.color.x << ", " << v.color.y << ", "
            << v.color.z << ")";
    }

    // The origin axis colours must be present (grid includes both axis lines).
    bool sawAxisX = false;
    bool sawAxisZ = false;
    for (const auto& v : list.GetVertices()) {
        if (v.color.x == 1.0F && v.color.z == 0.0F && v.color.y == 0.0F) {
            sawAxisX = true;
        }
        if (v.color.z == 1.0F && v.color.x == 0.0F && v.color.y == 0.0F) {
            sawAxisZ = true;
        }
    }
    EXPECT_TRUE(sawAxisX);
    EXPECT_TRUE(sawAxisZ);
}

} // namespace
