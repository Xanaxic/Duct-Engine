#include "engine/ui/editor_surfaces/editor_asset_browser_model.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace duct::editor::test {
namespace {

constexpr std::array kFolders{
    asset_browser::FolderModel{
        .stableId = "content",
        .label = "Content",
        .expandable = true,
        .expanded = true,
    },
    asset_browser::FolderModel{
        .stableId = "environment",
        .label = "Environment",
        .parentIndex = 0,
        .depth = 1,
        .expandable = true,
        .expanded = false,
    },
    asset_browser::FolderModel{
        .stableId = "test-chamber",
        .label = "TestChamber",
        .parentIndex = 1,
        .depth = 2,
    },
    asset_browser::FolderModel{
        .stableId = "materials",
        .label = "Materials",
        .parentIndex = 0,
        .depth = 1,
    },
};

constexpr std::array kAssets{
    asset_browser::AssetModel{
        .stableId = "mesh.pipe",
        .parentFolderId = "content",
        .label = "SM_Pipe",
        .type = "Static Mesh",
        .extension = ".mesh",
        .size = "1 MB",
        .modified = "Today",
        .preview = asset_browser::PreviewKind::Mesh,
    },
    asset_browser::AssetModel{
        .stableId = "material.pipe",
        .parentFolderId = "content",
        .label = "M_Pipe",
        .type = "Material",
        .extension = ".material",
        .size = "32 KB",
        .modified = "Yesterday",
        .preview = asset_browser::PreviewKind::Material,
    },
    asset_browser::AssetModel{
        .stableId = "mesh.column",
        .parentFolderId = "content",
        .label = "SM_Column",
        .type = "Static Mesh",
        .extension = ".mesh",
        .size = "2 MB",
        .modified = "Yesterday",
        .preview = asset_browser::PreviewKind::Mesh,
    },
};

[[nodiscard]] auto MakeModel() -> asset_browser::Model {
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
    model.filter = asset_browser::Filter::StaticMesh;
    auto root = asset_browser::ProjectChildFolders(model);
    EXPECT_EQ(root, (std::vector<std::size_t>{1, 3}));
    model.currentFolderId = "environment";
    auto nested = asset_browser::ProjectChildFolders(model);
    EXPECT_EQ(nested, (std::vector<std::size_t>{2}));
    model.search = "CHAMBER";
    auto match = asset_browser::ProjectChildFolders(model);
    EXPECT_EQ(match, (std::vector<std::size_t>{2}));
    model.search = "missing";
    auto absent = asset_browser::ProjectChildFolders(model);
    EXPECT_TRUE(absent.empty());
}

TEST(EditorAssetBrowserModelContract, RejectsDuplicateStableAssetIds) {
    auto assets = kAssets;
    assets[1].stableId = assets[0].stableId;
    auto model = MakeModel();
    model.assets = assets;

    EXPECT_TRUE(asset_browser::ValidateModel(model).IsErr());
}

TEST(EditorAssetBrowserModelContract, RenameEditorFollowsItsOriginPresentation) {
    asset_browser::Model model{};
    model.editingItemPresentation = asset_browser::RenamePresentation::Content;

    EXPECT_TRUE(asset_browser::RenameEditorStartsHere(
        model, asset_browser::RenamePresentation::Content, true));
    EXPECT_FALSE(asset_browser::RenameEditorStartsHere(
        model, asset_browser::RenamePresentation::Sources, true));
    EXPECT_TRUE(asset_browser::RenameEditorStartsHere(
        model, asset_browser::RenamePresentation::Sources, false));

    model.editingItemPresentation = asset_browser::RenamePresentation::Sources;

    EXPECT_TRUE(asset_browser::RenameEditorStartsHere(
        model, asset_browser::RenamePresentation::Sources, true));
    EXPECT_FALSE(asset_browser::RenameEditorStartsHere(
        model, asset_browser::RenamePresentation::Content, true));
    EXPECT_TRUE(asset_browser::RenameEditorStartsHere(
        model, asset_browser::RenamePresentation::Content, false));
}

TEST(EditorAssetBrowserModelContract, AssetsRequireAPresentParentFolder) {
    constexpr std::array assets{
        asset_browser::AssetModel{
            .stableId = "asset:hub",
            .parentFolderId = "content",
            .label = "hub",
            .type = "Static Mesh",
            .extension = ".ductmesh",
        },
    };
    auto model = MakeModel();
    model.assets = assets;
    model.editingItemId = "asset:hub";
    EXPECT_TRUE(asset_browser::ValidateModel(model).IsOk());

    constexpr std::array orphaned{
        asset_browser::AssetModel{
            .stableId = "asset:lost",
            .parentFolderId = "missing",
            .label = "lost",
            .type = "Static Mesh",
            .extension = ".ductmesh",
        },
    };
    model.assets = orphaned;
    model.editingItemId = {};
    EXPECT_TRUE(asset_browser::ValidateModel(model).IsErr());

    model.assets = assets;
    model.editingItemId = "asset:missing";
    EXPECT_TRUE(asset_browser::ValidateModel(model).IsErr());
}

TEST(EditorAssetBrowserModelContract, CollapsedFolderHidesItsDescendants) {
    const auto projected = asset_browser::ProjectFolders(MakeModel());

    const std::vector<std::size_t> expected{0, 1, 3};
    EXPECT_EQ(projected, expected);
}

TEST(EditorAssetBrowserModelContract, IdleAllHidesChildRowsAndMaterialFilterFlattensThem) {
    constexpr std::array folders{
        asset_browser::FolderModel{
            .stableId = "content", .label = "Content", .expandable = true, .expanded = true},
        asset_browser::FolderModel{
            .stableId = "content/Scenes", .label = "Scenes", .parentIndex = 0, .depth = 1},
    };
    constexpr std::array assets{
        asset_browser::AssetModel{
            .stableId = "mesh.helmet",
            .parentFolderId = "content",
            .label = "DamagedHelmet",
            .type = "Static Mesh",
            .extension = ".glb",
            .childCount = 1,
            .preview = asset_browser::PreviewKind::Mesh,
        },
        asset_browser::AssetModel{
            .stableId = "material.helmet",
            .parentStableId = "mesh.helmet",
            .parentFolderId = "content",
            .label = "DefaultMaterial",
            .type = "Material",
            .extension = ".ductmat",
            .preview = asset_browser::PreviewKind::Material,
        },
        asset_browser::AssetModel{
            .stableId = "mesh.nested",
            .parentFolderId = "content/Scenes",
            .folderRelativePath = "Scenes",
            .label = "Column",
            .type = "Static Mesh",
            .extension = ".glb",
            .preview = asset_browser::PreviewKind::Mesh,
        },
    };
    asset_browser::Model model{
        .folders = folders,
        .assets = assets,
        .currentFolderId = "content",
    };
    auto idle = asset_browser::ProjectAssets(model);
    EXPECT_EQ(idle, (std::vector<std::size_t>{0}));

    model.filter = asset_browser::Filter::Material;
    auto materials = asset_browser::ProjectAssets(model);
    EXPECT_EQ(materials, (std::vector<std::size_t>{1}));

    model.filter = asset_browser::Filter::All;
    model.search = "Column";
    auto nested = asset_browser::ProjectAssets(model);
    EXPECT_EQ(nested, (std::vector<std::size_t>{2}));
}

TEST(EditorAssetBrowserModelContract, SourceTreeFlattensQueryHitsAndHidesIdleChildren) {
    constexpr std::array folders{
        asset_browser::FolderModel{
            .stableId = "content", .label = "Content", .expandable = true, .expanded = true},
        asset_browser::FolderModel{.stableId = "scenes",
                                   .label = "Scenes",
                                   .parentIndex = 0,
                                   .depth = 1,
                                   .expandable = true,
                                   .expanded = true},
    };
    constexpr std::array assets{
        asset_browser::AssetModel{
            .stableId = "mesh.helmet",
            .parentFolderId = "scenes",
            .label = "DamagedHelmet",
            .type = "Static Mesh",
            .extension = ".glb",
            .childCount = 1,
            .preview = asset_browser::PreviewKind::Mesh,
        },
        asset_browser::AssetModel{
            .stableId = "material.helmet",
            .parentStableId = "mesh.helmet",
            .parentFolderId = "scenes",
            .label = "DefaultMaterial",
            .type = "Material",
            .extension = ".ductmat",
            .preview = asset_browser::PreviewKind::Material,
        },
        asset_browser::AssetModel{
            .stableId = "mesh.loose",
            .parentFolderId = "content",
            .label = "loose",
            .type = "Static Mesh",
            .extension = ".glb",
            .preview = asset_browser::PreviewKind::Mesh,
        },
    };
    asset_browser::Model model{
        .folders = folders,
        .assets = assets,
        .currentFolderId = "content",
    };

    EXPECT_EQ(asset_browser::ProjectSourceTreeAssets(model, "scenes"),
              (std::vector<std::size_t>{0}));
    EXPECT_EQ(asset_browser::ProjectSourceTreeAssets(model, "content"),
              (std::vector<std::size_t>{2}));

    model.search = "DefaultMaterial";
    EXPECT_EQ(asset_browser::ProjectSourceTreeAssets(model, "scenes"),
              (std::vector<std::size_t>{1}));
    EXPECT_TRUE(asset_browser::ProjectSourceTreeAssets(model, "content").empty());

    model.search = {};
    model.filter = asset_browser::Filter::Material;
    EXPECT_EQ(asset_browser::ProjectSourceTreeAssets(model, "scenes"),
              (std::vector<std::size_t>{1}));
}

TEST(EditorAssetBrowserModelContract, FilterDomainIsAllStaticMeshSceneMaterialTexture) {
    EXPECT_EQ(static_cast<std::uint8_t>(asset_browser::Filter::Scene), 2);
    EXPECT_EQ(static_cast<std::uint8_t>(asset_browser::Filter::Texture), 4);
}

TEST(EditorAssetBrowserModelContract, SearchAndFilterProjectCurrentFolderCandidates) {
    auto model = MakeModel();
    model.search = "PIPE";
    model.filter = asset_browser::Filter::StaticMesh;

    const auto projected = asset_browser::ProjectAssets(model);

    const std::vector<std::size_t> expected{0};
    EXPECT_EQ(projected, expected);
}

TEST(EditorAssetBrowserModelContract, TypeSortUsesNameAsStableTieBreaker) {
    auto model = MakeModel();
    model.sort = asset_browser::Sort::Type;

    const auto projected = asset_browser::ProjectAssets(model);

    const std::vector<std::size_t> expected{1, 2, 0};
    EXPECT_EQ(projected, expected);
}

TEST(EditorAssetBrowserModelContract, NameSortComparesNumericRunsInRootsAndExpandedChildren) {
    constexpr std::array labels{"Texture 10",
                                "Texture 2",
                                "Texture 1",
                                "Texture 100000000000000000000",
                                "Texture 99999999999999999999",
                                "Texture 2 part 10",
                                "Texture 2 part 2",
                                "Texture 02"};
    std::vector<asset_browser::AssetModel> assets;
    for (std::size_t index = 0; index < labels.size(); ++index) {
        assets.push_back({.stableId = "texture:" + std::to_string(index),
                          .parentFolderId = "content",
                          .label = labels[index],
                          .type = "Texture",
                          .extension = ".ducttex"});
    }
    auto model = MakeModel();
    model.assets = assets;
    model.sort = asset_browser::Sort::Name;
    const std::vector<std::size_t> natural{2, 7, 1, 6, 5, 0, 4, 3};
    EXPECT_EQ(asset_browser::ProjectAssets(model), natural);
    EXPECT_EQ(asset_browser::ProjectSourceTreeAssets(model, "content"), natural);

    model.sort = asset_browser::Sort::Type;
    const std::vector<std::size_t> lexical{7, 2, 0, 3, 1, 5, 6, 4};
    EXPECT_EQ(asset_browser::ProjectAssets(model), lexical);

    model.sort = asset_browser::Sort::Name;
    for (auto& asset : assets)
        asset.parentStableId = "mesh.parent";
    EXPECT_EQ(asset_browser::GroupChildAssets(model).at("mesh.parent"), natural);
}

TEST(EditorAssetBrowserModelContract, EqualNamesUseStableIdAsDeterministicTieBreaker) {
    auto assets = kAssets;
    assets[0].label = "Same";
    assets[2].label = "Same";
    assets[0].stableId = "mesh.z";
    assets[2].stableId = "mesh.a";
    auto model = MakeModel();
    model.assets = assets;

    const auto projected = asset_browser::ProjectAssets(model);

    const std::vector<std::size_t> expected{1, 2, 0};
    EXPECT_EQ(projected, expected);
}

TEST(EditorAssetBrowserLayoutContract, GridScrollbarReservesWidthOnlyWhenNeeded) {
    const auto layoutScale = duct::test::MakeLayoutScale();
    const auto fitting =
        asset_browser::ComputeContentLayout(1400.0F, 260.0F, 12, asset_browser::ViewMode::Grid,
                                            asset_browser::ThumbnailSize::Medium, layoutScale);
    const auto overflowing =
        asset_browser::ComputeContentLayout(520.0F, 120.0F, 12, asset_browser::ViewMode::Grid,
                                            asset_browser::ThumbnailSize::Large, layoutScale);

    ASSERT_TRUE(fitting.IsOk()) << fitting.GetError().Message();
    ASSERT_TRUE(overflowing.IsOk()) << overflowing.GetError().Message();
    EXPECT_FALSE(fitting.Unwrap().scrollbarVisible);
    EXPECT_FLOAT_EQ(fitting.Unwrap().contentWidth, 1400.0F);
    EXPECT_TRUE(overflowing.Unwrap().scrollbarVisible);
    EXPECT_FLOAT_EQ(overflowing.Unwrap().contentWidth, 509.0F);
    EXPECT_GT(overflowing.Unwrap().maxScroll, 0.0F);
}

TEST(EditorAssetBrowserLayoutContract, ListScrollbarReservesARealGutter) {
    const auto layoutScale = duct::test::MakeLayoutScale();
    const auto layout =
        asset_browser::ComputeContentLayout(600.0F, 120.0F, 12, asset_browser::ViewMode::List,
                                            asset_browser::ThumbnailSize::Medium, layoutScale);

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(layout.Unwrap().scrollbarVisible);
    EXPECT_FLOAT_EQ(layout.Unwrap().contentWidth, 589.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemWidth, 589.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().contentHeight, 288.0F);
}

TEST(EditorAssetBrowserLayoutContract, SourceScrollbarReservesARealGutter) {
    const auto layout =
        asset_browser::ComputeSourceLayout(232.0F, 100.0F, 11, duct::test::MakeLayoutScale());

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(layout.Unwrap().scrollbarVisible);
    EXPECT_FLOAT_EQ(layout.Unwrap().rowWidth, 220.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().contentHeight, 319.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().maxScroll, 219.0F);
}

TEST(EditorAssetBrowserLayoutContract, ToolbarPreservesApprovedRegularGeometry) {
    const auto layout = asset_browser::ComputeToolbarLayout(
        {.min = {.x = 100.0F, .y = 40.0F}, .max = {.x = 1100.0F, .y = 69.0F}},
        duct::test::MakeLayoutScale());

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FALSE(layout.Unwrap().compact);
    EXPECT_FLOAT_EQ(layout.Unwrap().search.Width(), 150.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().filter.Width(), 30.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().grid.Width(), 28.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().size.Width(), 74.0F);
}

TEST(EditorAssetBrowserLayoutContract, TransientNarrowWidthDoesNotChangePreferredSourcesWidth) {
    constexpr float kPreferredWidth = 232.0F;

    const auto layout = asset_browser::ComputeSplitLayout(420.0F, kPreferredWidth, true,
                                                          duct::test::MakeLayoutScale());

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_FLOAT_EQ(layout.Unwrap().maximumSourcesWidth, 180.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().effectiveSourcesWidth, 180.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().sourcesWidth, 180.0F);
    EXPECT_FLOAT_EQ(kPreferredWidth, 232.0F);
}

TEST(EditorAssetBrowserLayoutContract, ScalesApprovedGeometryAtHighDpi) {
    const auto layoutScale = duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent125);
    const auto toolbar = asset_browser::ComputeToolbarLayout(
        {.min = {.x = 100.0F, .y = 40.0F}, .max = {.x = 1350.0F, .y = 76.25F}}, layoutScale);
    const auto sources = asset_browser::ComputeSplitLayout(1200.0F, 290.0F, true, layoutScale);

    ASSERT_TRUE(toolbar.IsOk()) << toolbar.GetError().Message();
    ASSERT_TRUE(sources.IsOk()) << sources.GetError().Message();
    EXPECT_FLOAT_EQ(toolbar.Unwrap().search.Width(), 187.5F);
    EXPECT_FLOAT_EQ(toolbar.Unwrap().filter.Width(), 37.5F);
    EXPECT_FLOAT_EQ(toolbar.Unwrap().grid.Width(), 35.0F);
    EXPECT_FLOAT_EQ(sources.Unwrap().effectiveSourcesWidth, 290.0F);
    EXPECT_FLOAT_EQ(sources.Unwrap().maximumSourcesWidth, 450.0F);
}

TEST(EditorAssetBrowserModelContract, FindAssetAndFolderLookUpTheSingleStore) {
    const auto model = MakeModel();
    const auto* folder = asset_browser::FindFolder(model, "content");
    ASSERT_NE(folder, nullptr);
    EXPECT_EQ(folder->label, "Content");
    EXPECT_EQ(asset_browser::FindFolder(model, "missing"), nullptr);
    const auto* asset = asset_browser::FindAsset(model, "mesh.pipe");
    ASSERT_NE(asset, nullptr);
    EXPECT_EQ(asset->label, "SM_Pipe");
    EXPECT_EQ(asset_browser::FindAsset(model, ""), nullptr);
}

TEST(EditorAssetBrowserModelContract, FolderIdPrefixDecidesRevealAndContentMembership) {
    EXPECT_TRUE(asset_browser::FolderIsCurrentOrDescendant("content:/Scenes", "content:/"));
    EXPECT_FALSE(asset_browser::FolderIsCurrentOrDescendant("content:/", "content:/Scenes"));
    EXPECT_TRUE(asset_browser::AssetFolderNeedsReveal("content:/Scenes", "content:/", true));
    EXPECT_FALSE(asset_browser::AssetFolderNeedsReveal("content:/Scenes", "content:/", false));
    EXPECT_FALSE(asset_browser::AssetFolderNeedsReveal("content:/", "content:/", true));
    EXPECT_TRUE(asset_browser::AssetIsSelectable(false, "content:/Scenes", "trash:/"));
    EXPECT_FALSE(asset_browser::AssetIsSelectable(true, "trash:/", "content:/"));
    EXPECT_TRUE(asset_browser::AssetIsSelectable(true, "trash:/", "trash:/"));
}

TEST(EditorAssetBrowserModelContract, RenamePresentationFollowsContentVisibility) {
    auto model = MakeModel();
    EXPECT_EQ(asset_browser::RenamePresentationForAsset(model, "mesh.pipe"),
              asset_browser::RenamePresentation::Content);
    EXPECT_EQ(asset_browser::RenamePresentationForFolder(model, "environment"),
              asset_browser::RenamePresentation::Content);
    EXPECT_EQ(asset_browser::RenamePresentationForFolder(model, "content"),
              asset_browser::RenamePresentation::Sources);
    EXPECT_TRUE(asset_browser::FolderShowsLocationChrome(model, "content"));
    EXPECT_FALSE(asset_browser::FolderShowsSelectionChrome(model, "content"));
}

TEST(EditorAssetBrowserModelContract, BeginRenameFollowsLiveSelectionEvenInTrashView) {
    constexpr std::array folders{
        asset_browser::FolderModel{
            .stableId = "content",
            .label = "Content",
            .expandable = true,
            .expanded = true,
        },
        asset_browser::FolderModel{
            .stableId = "trash",
            .label = "Trash",
            .contentFolder = false,
        },
    };
    constexpr std::array assets{
        asset_browser::AssetModel{
            .stableId = "asset:hub",
            .parentFolderId = "content",
            .label = "hub",
            .type = "Static Mesh",
            .extension = ".ductmesh",
            .sourceAvailable = true,
        },
        asset_browser::AssetModel{
            .stableId = "asset:old",
            .parentFolderId = "trash",
            .label = "old",
            .type = "Static Mesh",
            .extension = ".glb",
            .trashed = true,
        },
    };
    asset_browser::Model model{
        .folders = folders,
        .assets = assets,
        .currentFolderId = "trash",
        .selectedAssetId = "asset:hub",
    };
    EXPECT_TRUE(asset_browser::ValidateModel(model).IsOk());
    EXPECT_TRUE(asset_browser::BeginRenameEnabled(model));
    EXPECT_TRUE(asset_browser::AssetAllowsInlineRename(assets[0]));
    EXPECT_FALSE(asset_browser::AssetAllowsInlineRename(assets[1]));

    model.selectedAssetId = {};
    EXPECT_FALSE(asset_browser::BeginRenameEnabled(model));
    model.currentFolderId = "content";
    EXPECT_TRUE(asset_browser::BeginRenameEnabled(model));
}

TEST(EditorAssetBrowserLayoutContract, BreadcrumbCollapsesMiddleBeforeRoot) {
    constexpr std::array segmentWidths{60.0F, 40.0F, 50.0F, 30.0F, 45.0F, 75.0F};
    constexpr float separatorWidth = 12.0F;
    constexpr float ellipsisWidth = 20.0F;

    // All six segments total 300, plus five separators: 360.
    const auto fits =
        asset_browser::CollapseBreadcrumb(segmentWidths, separatorWidth, ellipsisWidth, 360.0F);
    EXPECT_EQ(fits.hiddenBegin, 0U);
    EXPECT_EQ(fits.hiddenEnd, 0U);

    // Root + ellipsis + the last two segments: 60 + 20 + 45 + 75 + 3 * 12 = 236.
    const auto middle =
        asset_browser::CollapseBreadcrumb(segmentWidths, separatorWidth, ellipsisWidth, 236.0F);
    EXPECT_EQ(middle.hiddenBegin, 1U);
    EXPECT_EQ(middle.hiddenEnd, segmentWidths.size() - 2);

    // Ellipsis + current directory: 20 + 75 + 12 = 107; retaining the root needs 179.
    const auto root =
        asset_browser::CollapseBreadcrumb(segmentWidths, separatorWidth, ellipsisWidth, 107.0F);
    EXPECT_EQ(root.hiddenBegin, 0U);
    EXPECT_EQ(root.hiddenEnd, segmentWidths.size() - 1);
}

TEST(EditorAssetBrowserModelContract, GridCellsHaveUniformSizeAndWrapByColumnCount) {
    for (const auto scale :
         {ui_runtime::UserScale::Percent100, ui_runtime::UserScale::Percent125}) {
        const auto layoutScale = duct::test::MakeLayoutScale(scale);
        const float unit = layoutScale.Value();
        auto result = asset_browser::ComputeContentLayout(
            300.0F * unit, 500.0F * unit, 5, asset_browser::ViewMode::Grid,
            asset_browser::ThumbnailSize::Medium, layoutScale);
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        const auto& layout = result.Unwrap();
        EXPECT_EQ(layout.columns, 2U);
        EXPECT_FLOAT_EQ(layout.itemWidth, 112.0F * unit);
        EXPECT_NEAR(layout.itemHeight, 107.44F * unit, 0.001F);
        ASSERT_EQ(layout.gridRowTop.size(), 3U);
        EXPECT_NEAR(layout.gridRowTop[1] - layout.gridRowTop[0], 117.44F * unit, 0.001F);
        EXPECT_NEAR(layout.gridRowTop[2] - layout.gridRowTop[1], 117.44F * unit, 0.001F);
    }
}

} // namespace duct::editor::test
