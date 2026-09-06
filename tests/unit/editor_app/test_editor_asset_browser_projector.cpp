#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_manifest.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {
namespace {

[[nodiscard]] auto MakeHelmetCatalog() -> asset_database::ProjectAssetCatalog {
    asset_database::ProjectAssetCatalog source;
    source.projectRoot = "C:/duct/project";
    source.contentRoot = "C:/duct/project/Content";
    source.folders = {"", "Scenes"};
    const auto meshId = core::GenerateAssetIdV4();
    const auto materialId = core::GenerateAssetIdV4();
    const auto textureId = core::GenerateAssetIdV4();
    source.assets.push_back({
        .sourcePath = "Content/Scenes/DamagedHelmet.glb",
        .assetId = meshId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = meshId,
                                               .sourcePath = "Content/Scenes/DamagedHelmet.glb",
                                               .kind = resource::ManifestAssetKind::Mesh},
    });
    source.assets.push_back({
        .sourcePath = "Content/Scenes/DamagedHelmet.glb",
        .subassetKey = "material:0",
        .objectName = "DefaultMaterial",
        .assetId = materialId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = materialId,
                                               .sourcePath = "Content/Scenes/DamagedHelmet.glb",
                                               .kind = resource::ManifestAssetKind::Material,
                                               .subassetKey = "material:0"},
    });
    source.assets.push_back({
        .sourcePath = "Content/Scenes/DamagedHelmet.glb",
        .subassetKey = "albedo:0",
        .assetId = textureId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = textureId,
                                               .sourcePath = "Content/Scenes/DamagedHelmet.glb",
                                               .kind = resource::ManifestAssetKind::AlbedoTexture,
                                               .subassetKey = "albedo:0"},
    });
    source.assets.push_back({
        .sourcePath = "Content/Scenes/Main.ductscene",
        .identity = asset_database::AssetIdentityState::Untracked,
        .nativeAuthoredSource = true,
        .artifactState = asset_database::AssetArtifactState::NotApplicable,
    });
    source.assets.push_back({
        .sourcePath = "Content/loose.glb",
        .identity = asset_database::AssetIdentityState::Untracked,
    });
    return source;
}

[[nodiscard]] auto Labels(const EditorAssetBrowserModel& model,
                          const std::vector<std::size_t>& indices) -> std::vector<std::string> {
    std::vector<std::string> labels;
    labels.reserve(indices.size());
    for (const auto index : indices) {
        labels.emplace_back(model.assets[index].label);
    }
    return labels;
}

TEST(EditorAssetBrowserProjector, GroupsOneParentCardAndHidesSuccessfulImportStatus) {
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    EditorAssetBrowserProductState state;
    state.currentFolderId = "content:/Scenes";
    state.history = {std::string(kEditorProjectContentRootId), "content:/Scenes"};
    state.historyIndex = 1;
    auto projected = EditorAssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    auto visible = ProjectEditorAssetBrowserAssets(model);
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_EQ(Labels(model, visible.Unwrap()), (std::vector<std::string>{"DamagedHelmet", "Main"}));
    std::size_t parentCount = 0;
    std::size_t childCount = 0;
    const EditorAssetBrowserAssetModel* helmet = nullptr;
    for (const auto& asset : model.assets) {
        EXPECT_EQ(asset.label.find(" / "), std::string_view::npos);
        EXPECT_EQ(asset.label.find("material:"), std::string_view::npos);
        EXPECT_EQ(asset.status.find("Artifact recorded"), std::string_view::npos);
        if (asset.parentStableId.empty()) {
            ++parentCount;
        } else {
            ++childCount;
        }
        if (asset.label == "DamagedHelmet") {
            helmet = &asset;
        }
    }
    ASSERT_NE(helmet, nullptr);
    EXPECT_EQ(helmet->type, "Static Mesh");
    EXPECT_TRUE(helmet->status.empty());
    EXPECT_EQ(helmet->childCount, 2U);
    EXPECT_EQ(parentCount, 2U);
    EXPECT_EQ(childCount, 2U);
    EXPECT_TRUE(std::ranges::any_of(model.assets, [](const auto& asset) {
        return asset.label == "DefaultMaterial" && asset.type == "Material" &&
               !asset.parentStableId.empty();
    }));
    EXPECT_TRUE(std::ranges::any_of(model.assets, [](const auto& asset) {
        return asset.label == "Albedo" && asset.type == "Texture" && !asset.parentStableId.empty() &&
               asset.icon == duct::ui_theme::EditorIconRole::EditorTexture;
    }));
    EXPECT_FALSE(std::ranges::any_of(model.assets, [](const auto& asset) {
        return !asset.parentStableId.empty() && asset.type == "Static Mesh";
    }));
}

TEST(EditorAssetBrowserProjector, SceneStatusStaysBlankAndLooseGlbIsUntracked) {
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto projected = EditorAssetBrowserProjection::Project(catalog.Unwrap(), {});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    const auto scene =
        std::ranges::find(model.assets, "Main", &EditorAssetBrowserAssetModel::label);
    ASSERT_NE(scene, model.assets.end());
    EXPECT_EQ(scene->type, "Scene");
    EXPECT_TRUE(scene->status.empty());
    EXPECT_EQ(scene->status.find("Untracked"), std::string_view::npos);
    EXPECT_EQ(scene->status.find("Not imported"), std::string_view::npos);
    const auto loose =
        std::ranges::find(model.assets, "loose", &EditorAssetBrowserAssetModel::label);
    ASSERT_NE(loose, model.assets.end());
    EXPECT_EQ(loose->status, "Untracked");
}

TEST(EditorAssetBrowserProjector, RegisteredNativeSceneStatusIsBlank) {
    auto source = MakeHelmetCatalog();
    const auto sceneId = core::GenerateAssetIdV4();
    auto scene = std::ranges::find(source.assets, "Content/Scenes/Main.ductscene",
                                   &asset_database::ProjectAssetRecord::sourcePath);
    ASSERT_NE(scene, source.assets.end());
    scene->assetId = sceneId;
    scene->identity = asset_database::AssetIdentityState::Valid;
    scene->nativeAuthoredSource = true;
    scene->artifactState = asset_database::AssetArtifactState::NotApplicable;
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto projected = EditorAssetBrowserProjection::Project(catalog.Unwrap(), {});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    const auto row = std::ranges::find(model.assets, "Main", &EditorAssetBrowserAssetModel::label);
    ASSERT_NE(row, model.assets.end());
    EXPECT_EQ(row->type, "Scene");
    EXPECT_TRUE(row->status.empty());
    EXPECT_EQ(row->status.find("Untracked"), std::string_view::npos);
    EXPECT_EQ(row->status.find("Not imported"), std::string_view::npos);
    EXPECT_TRUE(row->stableId.starts_with("asset:"));
}

TEST(EditorAssetBrowserProjector, IdleAllHidesDescendantsAndMaterialFilterFlattensChildren) {
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    EditorAssetBrowserProductState state;
    auto root = EditorAssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto idle = ProjectEditorAssetBrowserAssets(root.Unwrap().Model());
    ASSERT_TRUE(idle.IsOk());
    EXPECT_EQ(Labels(root.Unwrap().Model(), idle.Unwrap()), (std::vector<std::string>{"loose"}));

    state.filter = EditorAssetBrowserFilter::Material;
    auto filtered = EditorAssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(filtered.IsOk()) << filtered.GetError().Message();
    auto materials = ProjectEditorAssetBrowserAssets(filtered.Unwrap().Model());
    ASSERT_TRUE(materials.IsOk());
    ASSERT_EQ(materials.Unwrap().size(), 1U);
    const auto& material = filtered.Unwrap().Model().assets[materials.Unwrap().front()];
    EXPECT_EQ(material.label, "DefaultMaterial");
    EXPECT_EQ(material.folderRelativePath, "Scenes");
    EXPECT_FALSE(material.parentStableId.empty());

    state.filter = EditorAssetBrowserFilter::All;
    state.search = "Helmet";
    auto searched = EditorAssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(searched.IsOk()) << searched.GetError().Message();
    auto hits = ProjectEditorAssetBrowserAssets(searched.Unwrap().Model());
    ASSERT_TRUE(hits.IsOk());
    ASSERT_EQ(hits.Unwrap().size(), 1U);
    const auto& helmet = searched.Unwrap().Model().assets[hits.Unwrap().front()];
    EXPECT_EQ(helmet.label, "DamagedHelmet");
    EXPECT_EQ(helmet.folderRelativePath, "Scenes");
}

TEST(EditorAssetBrowserProjector, SearchHitKeepsCurrentFolder) {
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    EditorAssetBrowserProductState state;
    state.search = "Helmet";
    auto projected = EditorAssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto hits = ProjectEditorAssetBrowserAssets(projected.Unwrap().Model());
    ASSERT_TRUE(hits.IsOk());
    ASSERT_EQ(hits.Unwrap().size(), 1U);
    state.selectedAssetId =
        std::string(projected.Unwrap().Model().assets[hits.Unwrap().front()].stableId);
    ReconcileEditorAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_EQ(state.currentFolderId, kEditorProjectContentRootId);
    EXPECT_EQ(state.selectedAssetId,
              projected.Unwrap().Model().assets[hits.Unwrap().front()].stableId);
}

TEST(EditorAssetBrowserProjector, FilterEnumHasSceneAndNoPrefab) {
    EXPECT_EQ(static_cast<std::uint8_t>(EditorAssetBrowserFilter::All), 0);
    EXPECT_EQ(static_cast<std::uint8_t>(EditorAssetBrowserFilter::StaticMesh), 1);
    EXPECT_EQ(static_cast<std::uint8_t>(EditorAssetBrowserFilter::Scene), 2);
    EXPECT_EQ(static_cast<std::uint8_t>(EditorAssetBrowserFilter::Material), 3);
    EXPECT_EQ(static_cast<std::uint8_t>(EditorAssetBrowserFilter::Texture), 4);
}

TEST(EditorAssetBrowserProjector, TrashedRowsLeaveLiveFoldersAndFillTrashView) {
    auto source = MakeHelmetCatalog();
    const auto trashedId = core::GenerateAssetIdV4();
    source.assets.push_back({
        .sourcePath = "Content/Scenes/OldHelmet.glb",
        .assetId = trashedId,
        .presence = asset_database::AssetSourcePresence::Trashed,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = trashedId,
                                               .sourcePath = "Content/Scenes/OldHelmet.glb",
                                               .kind = resource::ManifestAssetKind::Mesh},
    });
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(catalog.Unwrap().Folders(), [](const auto& folder) {
        return folder.stableId == kEditorProjectTrashRootId && folder.label == "Trash" &&
               !folder.contentFolder && folder.parentIndex == kEditorAssetBrowserNoFolder;
    }));

    EditorAssetBrowserProductState scenes;
    scenes.currentFolderId = "content:/Scenes";
    scenes.history = {std::string(kEditorProjectContentRootId), "content:/Scenes"};
    scenes.historyIndex = 1;
    auto live = EditorAssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_FALSE(std::ranges::any_of(live.Unwrap().Model().assets, [](const auto& asset) {
        return asset.label == "OldHelmet" || asset.trashed;
    }));
    EXPECT_TRUE(std::ranges::any_of(live.Unwrap().Model().assets, [](const auto& asset) {
        return asset.label == "DamagedHelmet" && !asset.trashed;
    }));

    EditorAssetBrowserProductState trash;
    trash.currentFolderId = std::string(kEditorProjectTrashRootId);
    trash.history = {std::string(kEditorProjectContentRootId), std::string(kEditorProjectTrashRootId)};
    trash.historyIndex = 1;
    auto trashed = EditorAssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    const auto oldHelmet = std::ranges::find(trashed.Unwrap().Model().assets, "OldHelmet",
                                             &EditorAssetBrowserAssetModel::label);
    ASSERT_NE(oldHelmet, trashed.Unwrap().Model().assets.end());
    EXPECT_TRUE(oldHelmet->trashed);
    EXPECT_EQ(oldHelmet->type, "Static Mesh");
    EXPECT_EQ(oldHelmet->status, "Content/Scenes/OldHelmet.glb");
    EXPECT_FALSE(oldHelmet->sourceAvailable);

    scenes.selectedAssetId = std::string(oldHelmet->stableId);
    ReconcileEditorAssetBrowserState(catalog.Unwrap(), scenes);
    EXPECT_EQ(scenes.currentFolderId, "content:/Scenes");
    EXPECT_TRUE(scenes.selectedAssetId.empty());
}

} // namespace
} // namespace duct::editor
