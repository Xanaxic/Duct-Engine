#include "engine/ui/editor_surfaces/editor_asset_browser_model.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

namespace duct::editor::test {
namespace {

constexpr std::array kFolders{
    EditorAssetBrowserFolderModel{
        .stableId = "content",
        .label = "Content",
        .expandable = true,
        .expanded = true,
    },
    EditorAssetBrowserFolderModel{
        .stableId = "environment",
        .label = "Environment",
        .parentIndex = 0,
        .depth = 1,
        .expandable = true,
        .expanded = false,
    },
    EditorAssetBrowserFolderModel{
        .stableId = "test-chamber",
        .label = "TestChamber",
        .parentIndex = 1,
        .depth = 2,
    },
    EditorAssetBrowserFolderModel{
        .stableId = "materials",
        .label = "Materials",
        .parentIndex = 0,
        .depth = 1,
    },
};

constexpr std::array kAssets{
    EditorAssetBrowserAssetModel{
        .stableId = "mesh.pipe",
        .label = "SM_Pipe",
        .type = "Static Mesh",
        .extension = ".mesh",
        .size = "1 MB",
        .modified = "Today",
        .preview = EditorAssetBrowserPreviewKind::Mesh,
    },
    EditorAssetBrowserAssetModel{
        .stableId = "material.pipe",
        .label = "M_Pipe",
        .type = "Material",
        .extension = ".material",
        .size = "32 KB",
        .modified = "Yesterday",
        .preview = EditorAssetBrowserPreviewKind::Material,
    },
    EditorAssetBrowserAssetModel{
        .stableId = "mesh.column",
        .label = "SM_Column",
        .type = "Static Mesh",
        .extension = ".mesh",
        .size = "2 MB",
        .modified = "Yesterday",
        .preview = EditorAssetBrowserPreviewKind::Mesh,
    },
};

[[nodiscard]] auto MakeModel() -> EditorAssetBrowserModel {
    return {
        .folders = kFolders,
        .assets = kAssets,
        .currentFolderId = "content",
    };
}

} // namespace

TEST(EditorAssetBrowserModel,
     ChildFoldersFollowCurrentDirectoryAndSearchIndependentlyOfTreeExpansion) {
    auto model = MakeModel();
    model.filter = EditorAssetBrowserFilter::StaticMesh;
    auto root = ProjectEditorAssetBrowserChildFolders(model);
    ASSERT_TRUE(root.IsOk());
    EXPECT_EQ(root.Unwrap(), (std::vector<std::size_t>{1, 3}));
    model.currentFolderId = "environment";
    auto nested = ProjectEditorAssetBrowserChildFolders(model);
    ASSERT_TRUE(nested.IsOk());
    EXPECT_EQ(nested.Unwrap(), (std::vector<std::size_t>{2}));
    model.search = "CHAMBER";
    auto match = ProjectEditorAssetBrowserChildFolders(model);
    ASSERT_TRUE(match.IsOk());
    EXPECT_EQ(match.Unwrap(), (std::vector<std::size_t>{2}));
    model.search = "missing";
    auto absent = ProjectEditorAssetBrowserChildFolders(model);
    ASSERT_TRUE(absent.IsOk());
    EXPECT_TRUE(absent.Unwrap().empty());
}

TEST(EditorAssetBrowserModelContract, RejectsDuplicateStableAssetIds) {
    auto assets = kAssets;
    assets[1].stableId = assets[0].stableId;
    auto model = MakeModel();
    model.assets = assets;

    EXPECT_TRUE(ValidateEditorAssetBrowserModel(model).IsErr());
}

TEST(EditorAssetBrowserModelContract, CollapsedFolderHidesItsDescendants) {
    const auto projected = ProjectEditorAssetBrowserFolders(MakeModel());

    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const std::vector<std::size_t> expected{0, 1, 3};
    EXPECT_EQ(projected.Unwrap(), expected);
}

TEST(EditorAssetBrowserModelContract, IdleAllHidesChildRowsAndMaterialFilterFlattensThem) {
    constexpr std::array folders{
        EditorAssetBrowserFolderModel{
            .stableId = "content", .label = "Content", .expandable = true, .expanded = true},
        EditorAssetBrowserFolderModel{
            .stableId = "scenes", .label = "Scenes", .parentIndex = 0, .depth = 1},
    };
    constexpr std::array assets{
        EditorAssetBrowserAssetModel{
            .stableId = "mesh.helmet",
            .label = "DamagedHelmet",
            .type = "Static Mesh",
            .extension = ".glb",
            .childCount = 1,
            .preview = EditorAssetBrowserPreviewKind::Mesh,
        },
        EditorAssetBrowserAssetModel{
            .stableId = "material.helmet",
            .parentStableId = "mesh.helmet",
            .label = "DefaultMaterial",
            .type = "Material",
            .extension = ".ductmat",
            .preview = EditorAssetBrowserPreviewKind::Material,
        },
        EditorAssetBrowserAssetModel{
            .stableId = "mesh.nested",
            .folderRelativePath = "Scenes",
            .label = "Column",
            .type = "Static Mesh",
            .extension = ".glb",
            .preview = EditorAssetBrowserPreviewKind::Mesh,
        },
    };
    EditorAssetBrowserModel model{
        .folders = folders,
        .assets = assets,
        .currentFolderId = "content",
    };
    auto idle = ProjectEditorAssetBrowserAssets(model);
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    EXPECT_EQ(idle.Unwrap(), (std::vector<std::size_t>{0}));

    model.filter = EditorAssetBrowserFilter::Material;
    auto materials = ProjectEditorAssetBrowserAssets(model);
    ASSERT_TRUE(materials.IsOk()) << materials.GetError().Message();
    EXPECT_EQ(materials.Unwrap(), (std::vector<std::size_t>{1}));

    model.filter = EditorAssetBrowserFilter::All;
    model.search = "Column";
    auto nested = ProjectEditorAssetBrowserAssets(model);
    ASSERT_TRUE(nested.IsOk()) << nested.GetError().Message();
    EXPECT_EQ(nested.Unwrap(), (std::vector<std::size_t>{2}));
}

TEST(EditorAssetBrowserModelContract, FilterDomainIsAllStaticMeshSceneMaterialTexture) {
    EXPECT_EQ(static_cast<std::uint8_t>(EditorAssetBrowserFilter::Scene), 2);
    EXPECT_EQ(static_cast<std::uint8_t>(EditorAssetBrowserFilter::Texture), 4);
}

TEST(EditorAssetBrowserModelContract, SearchAndFilterProjectCurrentFolderCandidates) {
    auto model = MakeModel();
    model.search = "PIPE";
    model.filter = EditorAssetBrowserFilter::StaticMesh;

    const auto projected = ProjectEditorAssetBrowserAssets(model);

    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const std::vector<std::size_t> expected{0};
    EXPECT_EQ(projected.Unwrap(), expected);
}

TEST(EditorAssetBrowserModelContract, TypeSortUsesNameAsStableTieBreaker) {
    auto model = MakeModel();
    model.sort = EditorAssetBrowserSort::Type;

    const auto projected = ProjectEditorAssetBrowserAssets(model);

    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const std::vector<std::size_t> expected{1, 2, 0};
    EXPECT_EQ(projected.Unwrap(), expected);
}

TEST(EditorAssetBrowserModelContract, EqualNamesUseStableIdAsDeterministicTieBreaker) {
    auto assets = kAssets;
    assets[0].label = "Same";
    assets[2].label = "Same";
    assets[0].stableId = "mesh.z";
    assets[2].stableId = "mesh.a";
    auto model = MakeModel();
    model.assets = assets;

    const auto projected = ProjectEditorAssetBrowserAssets(model);

    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const std::vector<std::size_t> expected{1, 2, 0};
    EXPECT_EQ(projected.Unwrap(), expected);
}

TEST(EditorAssetBrowserLayoutContract, GridScrollbarReservesWidthOnlyWhenNeeded) {
    const auto layoutScale = duct::test::MakeUiLayoutScale();
    const auto fitting = ComputeEditorAssetBrowserContentLayout(
        1400.0F, 260.0F, 12, EditorAssetBrowserViewMode::Grid,
        EditorAssetBrowserThumbnailSize::Medium, layoutScale);
    const auto overflowing =
        ComputeEditorAssetBrowserContentLayout(520.0F, 120.0F, 12, EditorAssetBrowserViewMode::Grid,
                                               EditorAssetBrowserThumbnailSize::Large, layoutScale);

    ASSERT_TRUE(fitting.IsOk()) << fitting.GetError().Message();
    ASSERT_TRUE(overflowing.IsOk()) << overflowing.GetError().Message();
    EXPECT_FALSE(fitting.Unwrap().scrollbarVisible);
    EXPECT_FLOAT_EQ(fitting.Unwrap().contentWidth, 1400.0F);
    EXPECT_TRUE(overflowing.Unwrap().scrollbarVisible);
    EXPECT_FLOAT_EQ(overflowing.Unwrap().contentWidth, 509.0F);
    EXPECT_GT(overflowing.Unwrap().maxScroll, 0.0F);
}

TEST(EditorAssetBrowserLayoutContract, ListScrollbarReservesARealGutter) {
    const auto layoutScale = duct::test::MakeUiLayoutScale();
    const auto layout = ComputeEditorAssetBrowserContentLayout(
        600.0F, 120.0F, 12, EditorAssetBrowserViewMode::List,
        EditorAssetBrowserThumbnailSize::Medium, layoutScale);

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(layout.Unwrap().scrollbarVisible);
    EXPECT_FLOAT_EQ(layout.Unwrap().contentWidth, 589.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemWidth, 589.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().contentHeight, 288.0F);
}

TEST(EditorAssetBrowserLayoutContract, SourceScrollbarReservesARealGutter) {
    const auto layout =
        ComputeEditorAssetBrowserSourceLayout(232.0F, 100.0F, 11, duct::test::MakeUiLayoutScale());

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(layout.Unwrap().scrollbarVisible);
    EXPECT_FLOAT_EQ(layout.Unwrap().rowWidth, 220.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().contentHeight, 319.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().maxScroll, 219.0F);
}

TEST(EditorAssetBrowserLayoutContract, ToolbarPreservesApprovedRegularGeometry) {
    const auto layout = ComputeEditorAssetBrowserToolbarLayout(
        {.min = {.x = 100.0F, .y = 40.0F}, .max = {.x = 1100.0F, .y = 69.0F}},
        duct::test::MakeUiLayoutScale());

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FALSE(layout.Unwrap().compact);
    EXPECT_FLOAT_EQ(layout.Unwrap().search.Width(), 150.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().filter.Width(), 30.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().grid.Width(), 28.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().size.Width(), 74.0F);
}

TEST(EditorAssetBrowserLayoutContract, TransientNarrowWidthDoesNotChangePreferredSourcesWidth) {
    constexpr float kPreferredWidth = 232.0F;

    const auto layout = ComputeEditorAssetBrowserSplitLayout(420.0F, kPreferredWidth, true,
                                                             duct::test::MakeUiLayoutScale());

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FLOAT_EQ(layout.Unwrap().maximumSourcesWidth, 180.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().effectiveSourcesWidth, 180.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().sourcesWidth, 180.0F);
    EXPECT_FLOAT_EQ(kPreferredWidth, 232.0F);
}

TEST(EditorAssetBrowserLayoutContract, ScalesApprovedGeometryAtHighDpi) {
    const auto layoutScale =
        duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent125);
    const auto toolbar = ComputeEditorAssetBrowserToolbarLayout(
        {.min = {.x = 100.0F, .y = 40.0F}, .max = {.x = 1350.0F, .y = 76.25F}}, layoutScale);
    const auto sources = ComputeEditorAssetBrowserSplitLayout(1200.0F, 290.0F, true, layoutScale);

    ASSERT_TRUE(toolbar.IsOk()) << toolbar.GetError().Message();
    ASSERT_TRUE(sources.IsOk()) << sources.GetError().Message();
    EXPECT_FLOAT_EQ(toolbar.Unwrap().search.Width(), 187.5F);
    EXPECT_FLOAT_EQ(toolbar.Unwrap().filter.Width(), 37.5F);
    EXPECT_FLOAT_EQ(toolbar.Unwrap().grid.Width(), 35.0F);
    EXPECT_FLOAT_EQ(sources.Unwrap().effectiveSourcesWidth, 290.0F);
    EXPECT_FLOAT_EQ(sources.Unwrap().maximumSourcesWidth, 450.0F);
}

} // namespace duct::editor::test
