#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "tests/support/ui_layout_scale_test_support.h"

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
constexpr std::array<std::string_view, 3> kStats{"1920 × 1080", "Camera 0, 2, -6", "FOV 60.0°"};

auto ValidDesc() -> EditorSceneViewportPaneDesc {
    return {
        .contentRect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 820.0F, .y = 630.0F}},
        .mode = EditorSceneViewportPaneMode::Product,
        .model = {.cells = kCells,
                  .activeCellId = "perspective",
                  .stats = kStats,
                  .toolLabel = "Select",
                  .coordinateSummary = "CAMERA · PERSPECTIVE"},
        .fonts = {.body = {.handle = {.slot = 1, .generation = 1}, .sizePx = 11.0F}},
        .texture = {.state = EditorSceneViewportTextureState::Unavailable,
                    .unavailableReason = "Viewport output is not ready"},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
}

TEST(EditorSceneViewportPaneSurface, ProductModeRequiresExplicitTextureState) {
    auto desc = ValidDesc();
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsOk());

    desc.texture.unavailableReason = {};
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsErr());

    desc = ValidDesc();
    desc.texture = {.state = EditorSceneViewportTextureState::Valid,
                    .texture = {.index = 7, .generation = 2}};
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsOk());

    desc.texture.unavailableReason = "stale failure";
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsErr());
}

TEST(EditorSceneViewportPaneSurface, GeometryCarriesDpiAndImageInteraction) {
    const auto desc = ValidDesc();
    const duct::dgui::DguiRect imageRect{
        .min = {.x = 40.0F, .y = 50.0F},
        .max = {.x = 780.0F, .y = 610.0F},
    };
    const duct::dgui::DguiViewportImageResult interaction{
        .rect = imageRect,
        .hovered = true,
        .active = true,
        .focused = true,
    };

    auto geometry = BuildEditorSceneViewportPaneGeometry(desc, interaction);

    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().dpiScale, 1.0F);
    EXPECT_TRUE(geometry.Unwrap().paneFocused);
    EXPECT_TRUE(geometry.Unwrap().imageFocused);
    EXPECT_TRUE(geometry.Unwrap().imageHovered);
    EXPECT_TRUE(geometry.Unwrap().imageActive);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.Width(), 740.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.Height(), 560.0F);
}

TEST(EditorSceneViewportPaneSurface, PaneHoverFollowsTheScreenSpacePointerNotTheImageItem) {
    auto desc = ValidDesc();
    // The pane rect is (20,30)-(820,630); the pointer sits inside it but the image item itself
    // reports no interaction, which is exactly the case the viewport input gate cares about.
    desc.input.pointerPosition = {.x = 400.0F, .y = 300.0F};

    auto inside = BuildEditorSceneViewportPaneGeometry(desc, {});
    ASSERT_TRUE(inside.IsOk()) << inside.GetError().Message();
    EXPECT_TRUE(inside.Unwrap().paneHovered);
    EXPECT_FALSE(inside.Unwrap().imageHovered);

    desc.input.pointerPosition = {.x = 900.0F, .y = 300.0F};
    auto outside = BuildEditorSceneViewportPaneGeometry(desc, {});
    ASSERT_TRUE(outside.IsOk()) << outside.GetError().Message();
    EXPECT_FALSE(outside.Unwrap().paneHovered);
}

TEST(EditorSceneViewportPaneSurface, VisualHarnessRetainsTexturelessPreviewContract) {
    auto desc = ValidDesc();
    desc.mode = EditorSceneViewportPaneMode::VisualHarness;
    desc.texture.unavailableReason = {};

    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsOk());
}

} // namespace
