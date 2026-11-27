#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "engine/core/error/error.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/guid.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"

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

[[nodiscard]] auto MakeHelmetCatalog() -> asset_database::Catalog {
    asset_database::Catalog source;
    source.projectRoot = "C:/duct/project";
    source.contentRoot = "C:/duct/project/Content";
    source.folders = {"", "Scenes"};
    const auto meshId = core::GenerateAssetIdV4();
    const auto materialId = core::GenerateAssetIdV4();
    const auto textureId = core::GenerateAssetIdV4();
    source.assets.push_back({
        .sourcePath = "Content/Scenes/DamagedHelmet.glb",
        .assetId = meshId,
        .sourceAssetId = meshId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = meshId,
                                               .sourcePath = "Content/Scenes/DamagedHelmet.glb",
                                               .kind = duct::resource::asset_kind_ids::kMesh},
    });
    source.assets.push_back({
        .sourcePath = "Content/Scenes/DamagedHelmet.glb",
        .subassetKey = "material:0",
        .objectName = "DefaultMaterial",
        .assetId = materialId,
        .sourceAssetId = meshId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = materialId,
                                               .sourcePath = "Content/Scenes/DamagedHelmet.glb",
                                               .kind = duct::resource::asset_kind_ids::kMaterial,
                                               .subassetKey = "material:0"},
    });
    source.assets.push_back({
        .sourcePath = "Content/Scenes/DamagedHelmet.glb",
        .subassetKey = "albedo:0",
        .assetId = textureId,
        .sourceAssetId = meshId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{
                .assetId = textureId,
                .sourcePath = "Content/Scenes/DamagedHelmet.glb",
                .kind = duct::resource::asset_kind_ids::kBaseColorTexture,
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

[[nodiscard]] auto Labels(const asset_browser::Model& model,
                          const std::vector<std::size_t>& indices) -> std::vector<std::string> {
    std::vector<std::string> labels;
    labels.reserve(indices.size());
    for (const auto index : indices) {
        labels.emplace_back(model.assets[index].label);
    }
    return labels;
}

TEST(EditorAssetBrowserProjector, GroupsOneParentCardAndHidesSuccessfulImportStatus) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    state.currentFolderId = "content:/Scenes";
    state.history = {std::string(kProjectContentRootId), "content:/Scenes"};
    state.historyIndex = 1;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    auto visible = asset_browser::ProjectAssets(model);
    EXPECT_EQ(Labels(model, visible), (std::vector<std::string>{"DamagedHelmet", "Main"}));
    std::size_t parentCount = 0;
    std::size_t childCount = 0;
    const asset_browser::AssetModel* helmet = nullptr;
    for (const auto& asset : model.assets) {
        EXPECT_EQ(asset.label.find(" / "), std::string_view::npos);
        EXPECT_EQ(asset.label.find("material:"), std::string_view::npos);
        EXPECT_EQ(asset.status.find("Artifact recorded"), std::string_view::npos);
        if (asset.parentFolderId != model.currentFolderId) {
            continue;
        }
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
        return asset.label == "Albedo" && asset.type == "Texture" &&
               !asset.parentStableId.empty() &&
               asset.icon == duct::ui_theme::EditorIconRole::EditorTexture;
    }));
    EXPECT_FALSE(std::ranges::any_of(model.assets, [](const auto& asset) {
        return !asset.parentStableId.empty() && asset.type == "Static Mesh";
    }));
}

TEST(EditorAssetBrowserProjector, AssetOnlyFolderCanBeExpandedAndCollapsed) {
    auto source = MakeHelmetCatalog();
    source.folders.push_back("Empty");
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    const auto* scenes = asset_browser::FindFolder(model, "content:/Scenes");
    ASSERT_NE(scenes, nullptr);
    EXPECT_TRUE(scenes->expandable);
    EXPECT_TRUE(scenes->expanded);
    EXPECT_EQ(Labels(model, asset_browser::ProjectSourceTreeAssets(model, "content:/Scenes")),
              (std::vector<std::string>{"DamagedHelmet", "Main"}));
    const auto* empty = asset_browser::FindFolder(model, "content:/Empty");
    ASSERT_NE(empty, nullptr);
    EXPECT_FALSE(empty->expandable);
    EXPECT_FALSE(empty->expanded);

    state.collapsedFolderIds.insert("content:/Scenes");
    ReconcileAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_TRUE(state.collapsedFolderIds.contains("content:/Scenes"));
    auto collapsed = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    scenes = asset_browser::FindFolder(collapsed.Unwrap().Model(), "content:/Scenes");
    ASSERT_NE(scenes, nullptr);
    EXPECT_TRUE(scenes->expandable);
    EXPECT_FALSE(scenes->expanded);
}

TEST(EditorAssetBrowserProjector, TrashedAssetsDoNotMakeLiveLeafFolderExpandable) {
    auto source = MakeHelmetCatalog();
    for (auto& asset : source.assets) {
        asset.presence = asset_database::AssetSourcePresence::Trashed;
    }
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), {});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    const auto* scenes = asset_browser::FindFolder(model, "content:/Scenes");
    ASSERT_NE(scenes, nullptr);
    EXPECT_FALSE(scenes->expandable);
    EXPECT_FALSE(scenes->expanded);
}

TEST(EditorAssetBrowserProjector, SceneStatusStaysBlankAndLooseGlbIsUntracked) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), {});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    const auto scene = std::ranges::find(model.assets, "Main", &asset_browser::AssetModel::label);
    ASSERT_NE(scene, model.assets.end());
    EXPECT_EQ(scene->type, "Scene");
    EXPECT_TRUE(scene->status.empty());
    EXPECT_EQ(scene->status.find("Untracked"), std::string_view::npos);
    EXPECT_EQ(scene->status.find("Not imported"), std::string_view::npos);
    const auto loose = std::ranges::find(model.assets, "loose", &asset_browser::AssetModel::label);
    ASSERT_NE(loose, model.assets.end());
    EXPECT_EQ(loose->status, "Untracked");
}

TEST(EditorAssetBrowserProjector, RegisteredNativeSceneStatusIsBlank) {
    auto source = MakeHelmetCatalog();
    const auto sceneId = core::GenerateAssetIdV4();
    auto scene = std::ranges::find(source.assets, "Content/Scenes/Main.ductscene",
                                   &asset_database::CatalogRecord::sourcePath);
    ASSERT_NE(scene, source.assets.end());
    scene->assetId = sceneId;
    scene->identity = asset_database::AssetIdentityState::Valid;
    scene->nativeAuthoredSource = true;
    scene->artifactState = asset_database::AssetArtifactState::NotApplicable;
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), {});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    const auto row = std::ranges::find(model.assets, "Main", &asset_browser::AssetModel::label);
    ASSERT_NE(row, model.assets.end());
    EXPECT_EQ(row->type, "Scene");
    EXPECT_TRUE(row->status.empty());
    EXPECT_EQ(row->status.find("Untracked"), std::string_view::npos);
    EXPECT_EQ(row->status.find("Not imported"), std::string_view::npos);
    EXPECT_TRUE(row->stableId.starts_with("asset:"));
}

TEST(EditorAssetBrowserProjector, IdleAllHidesDescendantsAndMaterialFilterFlattensChildren) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    auto idle = asset_browser::ProjectAssets(root.Unwrap().Model());
    EXPECT_EQ(Labels(root.Unwrap().Model(), idle), (std::vector<std::string>{"loose"}));

    state.filter = asset_browser::Filter::Material;
    auto filtered = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(filtered.IsOk()) << filtered.GetError().Message();
    auto materials = asset_browser::ProjectAssets(filtered.Unwrap().Model());
    ASSERT_EQ(materials.size(), 1U);
    const auto& material = filtered.Unwrap().Model().assets[materials.front()];
    EXPECT_EQ(material.label, "DefaultMaterial");
    EXPECT_EQ(material.icon, duct::ui_theme::EditorIconRole::EditorMaterial);
    EXPECT_EQ(material.folderRelativePath, "Scenes");
    EXPECT_FALSE(material.parentStableId.empty());

    state.filter = asset_browser::Filter::All;
    state.search = "Helmet";
    auto searched = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(searched.IsOk()) << searched.GetError().Message();
    auto hits = asset_browser::ProjectAssets(searched.Unwrap().Model());
    ASSERT_EQ(hits.size(), 1U);
    const auto& helmet = searched.Unwrap().Model().assets[hits.front()];
    EXPECT_EQ(helmet.label, "DamagedHelmet");
    EXPECT_EQ(helmet.folderRelativePath, "Scenes");
}

TEST(EditorAssetBrowserProjector, SearchHitKeepsCurrentFolder) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    state.search = "Helmet";
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto hits = asset_browser::ProjectAssets(projected.Unwrap().Model());
    ASSERT_EQ(hits.size(), 1U);
    state.selectedAssetId = std::string(projected.Unwrap().Model().assets[hits.front()].stableId);
    ReconcileAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_EQ(state.currentFolderId, kProjectContentRootId);
    EXPECT_EQ(state.selectedAssetId, projected.Unwrap().Model().assets[hits.front()].stableId);
}

TEST(EditorAssetBrowserProjector, FilterEnumHasSceneAndNoPrefab) {
    EXPECT_EQ(static_cast<std::uint8_t>(asset_browser::Filter::All), 0);
    EXPECT_EQ(static_cast<std::uint8_t>(asset_browser::Filter::StaticMesh), 1);
    EXPECT_EQ(static_cast<std::uint8_t>(asset_browser::Filter::Scene), 2);
    EXPECT_EQ(static_cast<std::uint8_t>(asset_browser::Filter::Material), 3);
    EXPECT_EQ(static_cast<std::uint8_t>(asset_browser::Filter::Texture), 4);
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
                                               .kind = duct::resource::asset_kind_ids::kMesh},
    });
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(catalog.Unwrap().Folders(), [](const auto& folder) {
        return folder.stableId == kProjectTrashRootId && folder.label == "Trash" &&
               !folder.contentFolder && folder.parentIndex == asset_browser::kNoFolder;
    }));

    AssetBrowserProductState scenes;
    scenes.currentFolderId = "content:/Scenes";
    scenes.history = {std::string(kProjectContentRootId), "content:/Scenes"};
    scenes.historyIndex = 1;
    auto live = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(live.Unwrap().Model().assets, [](const auto& asset) {
        return asset.label == "OldHelmet" && asset.trashed;
    }));
    EXPECT_TRUE(std::ranges::any_of(live.Unwrap().Model().assets, [](const auto& asset) {
        return asset.label == "DamagedHelmet" && !asset.trashed;
    }));
    auto liveContent = asset_browser::ProjectAssets(live.Unwrap().Model());
    EXPECT_FALSE(std::ranges::any_of(liveContent, [&](std::size_t index) {
        return live.Unwrap().Model().assets[index].trashed;
    }));

    AssetBrowserProductState trash;
    trash.currentFolderId = std::string(kProjectTrashRootId);
    trash.history = {std::string(kProjectContentRootId), std::string(kProjectTrashRootId)};
    trash.historyIndex = 1;
    auto trashed = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(trashed.IsOk()) << trashed.GetError().Message();
    const auto oldHelmet = std::ranges::find(trashed.Unwrap().Model().assets, "OldHelmet",
                                             &asset_browser::AssetModel::label);
    ASSERT_NE(oldHelmet, trashed.Unwrap().Model().assets.end());
    EXPECT_TRUE(oldHelmet->trashed);
    EXPECT_EQ(oldHelmet->type, "Static Mesh");
    EXPECT_EQ(oldHelmet->status, "Content/Scenes/OldHelmet.glb");
    EXPECT_FALSE(oldHelmet->sourceAvailable);
    EXPECT_TRUE(trashed.Unwrap().HasAsset(oldHelmet->stableId));
    EXPECT_FALSE(live.Unwrap().HasAsset(oldHelmet->stableId));

    scenes.selectedAssetId = std::string(oldHelmet->stableId);
    auto rejected = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    EXPECT_TRUE(rejected.IsErr());
    ReconcileAssetBrowserState(catalog.Unwrap(), scenes);
    EXPECT_EQ(scenes.currentFolderId, "content:/Scenes");
    EXPECT_TRUE(scenes.selectedAssetId.empty());
}

TEST(EditorAssetBrowserProjector, SameLocatorDifferentIdentitiesKeepIndependentChildren) {
    asset_database::Catalog source;
    source.projectRoot = "C:/duct/project";
    source.contentRoot = "C:/duct/project/Content";
    source.folders = {""};
    const auto liveId = core::GenerateAssetIdV4();
    const auto liveMaterial = core::GenerateAssetIdV4();
    const auto trashedId = core::GenerateAssetIdV4();
    const auto trashedMaterial = core::GenerateAssetIdV4();
    source.assets.push_back({
        .sourcePath = "Content/box.glb",
        .assetId = liveId,
        .sourceAssetId = liveId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = liveId,
                                               .sourcePath = "Content/box.glb",
                                               .kind = duct::resource::asset_kind_ids::kMesh},
    });
    source.assets.push_back({
        .sourcePath = "Content/box.glb",
        .subassetKey = "material:0",
        .objectName = "LiveMaterial",
        .assetId = liveMaterial,
        .sourceAssetId = liveId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = liveMaterial,
                                               .sourcePath = "Content/box.glb",
                                               .kind = duct::resource::asset_kind_ids::kMaterial,
                                               .subassetKey = "material:0"},
    });
    source.assets.push_back({
        .sourcePath = "Content/box.glb",
        .assetId = trashedId,
        .sourceAssetId = trashedId,
        .presence = asset_database::AssetSourcePresence::Trashed,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = trashedId,
                                               .sourcePath = "Content/box.glb",
                                               .kind = duct::resource::asset_kind_ids::kMesh},
        .diagnostic = "Asset is in Trash; its original path has a restore conflict.",
    });
    source.assets.push_back({
        .sourcePath = "Content/box.glb",
        .subassetKey = "material:0",
        .objectName = "ArchivedMaterial",
        .assetId = trashedMaterial,
        .sourceAssetId = trashedId,
        .presence = asset_database::AssetSourcePresence::Trashed,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = trashedMaterial,
                                               .sourcePath = "Content/box.glb",
                                               .kind = duct::resource::asset_kind_ids::kMaterial,
                                               .subassetKey = "material:0"},
        .diagnostic = "Asset is in Trash; its original path has a restore conflict.",
    });
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto liveKey = "asset:" + core::FormatGuid(liveId);
    const auto trashedKey = "asset:" + core::FormatGuid(trashedId);
    const ProjectContentAsset* liveParent = nullptr;
    const ProjectContentAsset* liveChild = nullptr;
    const ProjectContentAsset* trashedParent = nullptr;
    const ProjectContentAsset* trashedChild = nullptr;
    for (const auto& asset : catalog.Unwrap().Assets()) {
        if (asset.stableId == liveKey) {
            liveParent = &asset;
        } else if (asset.stableId == trashedKey) {
            trashedParent = &asset;
        } else if (asset.label == "LiveMaterial") {
            liveChild = &asset;
        } else if (asset.label == "ArchivedMaterial") {
            trashedChild = &asset;
        }
    }
    ASSERT_NE(liveParent, nullptr);
    ASSERT_NE(liveChild, nullptr);
    ASSERT_NE(trashedParent, nullptr);
    ASSERT_NE(trashedChild, nullptr);
    EXPECT_FALSE(liveParent->trashed);
    EXPECT_EQ(liveParent->parentFolderId, kProjectContentRootId);
    EXPECT_EQ(liveParent->childCount, 1U);
    EXPECT_EQ(liveChild->parentStableId, liveKey);
    EXPECT_FALSE(liveChild->trashed);
    EXPECT_TRUE(trashedParent->trashed);
    EXPECT_EQ(trashedParent->parentFolderId, kProjectTrashRootId);
    EXPECT_EQ(trashedParent->childCount, 1U);
    EXPECT_EQ(trashedChild->parentStableId, trashedKey);
    EXPECT_TRUE(trashedChild->trashed);
    EXPECT_NE(liveChild->parentStableId, trashedKey);
    EXPECT_NE(trashedChild->parentStableId, liveKey);

    AssetBrowserProductState content;
    auto live = AssetBrowserProjection::Project(catalog.Unwrap(), content);
    ASSERT_TRUE(live.IsOk()) << live.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(live.Unwrap().Model().assets, [](const auto& asset) {
        return asset.label == "box" && !asset.trashed;
    }));
    EXPECT_TRUE(std::ranges::any_of(live.Unwrap().Model().assets,
                                    [](const auto& asset) { return asset.trashed; }));
    auto liveContent = asset_browser::ProjectAssets(live.Unwrap().Model());
    EXPECT_FALSE(std::ranges::any_of(liveContent, [&](std::size_t index) {
        return live.Unwrap().Model().assets[index].trashed;
    }));
}

[[nodiscard]] auto OverlayIdle(const AssetBrowserProjection& projection, bool canImport = true)
    -> asset_browser::Capabilities {
    return OverlayAssetBrowserSessionCapabilities(projection.Capabilities(), true, canImport,
                                                  false);
}

TEST(EditorAssetBrowserProjector, IdleUntrackedCannotReimportOrTrash) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    const auto loose =
        std::ranges::find(root.Unwrap().Model().assets, "loose", &asset_browser::AssetModel::label);
    ASSERT_NE(loose, root.Unwrap().Model().assets.end());
    state.selectedAssetId = std::string(loose->stableId);
    auto selected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    const auto capabilities = OverlayIdle(selected.Unwrap());
    EXPECT_TRUE(capabilities.refresh);
    EXPECT_TRUE(capabilities.importAssets);
    EXPECT_TRUE(capabilities.createFolder);
    EXPECT_FALSE(capabilities.beginRename);
    EXPECT_FALSE(capabilities.completeRename);
    EXPECT_FALSE(capabilities.reimport);
    EXPECT_FALSE(capabilities.moveAssets);
    EXPECT_FALSE(capabilities.trashAssets);
    EXPECT_FALSE(capabilities.restoreAssets);
}

TEST(EditorAssetBrowserProjector, TrashedRowCanOnlyRestore) {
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
                                               .kind = duct::resource::asset_kind_ids::kMesh},
    });
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState trash;
    trash.currentFolderId = std::string(kProjectTrashRootId);
    trash.history = {std::string(kProjectContentRootId), std::string(kProjectTrashRootId)};
    trash.historyIndex = 1;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto oldHelmet = std::ranges::find(projected.Unwrap().Model().assets, "OldHelmet",
                                             &asset_browser::AssetModel::label);
    ASSERT_NE(oldHelmet, projected.Unwrap().Model().assets.end());
    trash.selectedAssetId = std::string(oldHelmet->stableId);
    auto selected = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    const auto capabilities = OverlayIdle(selected.Unwrap());
    EXPECT_TRUE(capabilities.refresh);
    EXPECT_FALSE(capabilities.importAssets);
    EXPECT_FALSE(capabilities.createFolder);
    EXPECT_FALSE(capabilities.beginRename);
    EXPECT_FALSE(capabilities.completeRename);
    EXPECT_FALSE(capabilities.reimport);
    EXPECT_FALSE(capabilities.moveAssets);
    EXPECT_FALSE(capabilities.trashAssets);
    EXPECT_TRUE(capabilities.restoreAssets);
}

TEST(EditorAssetBrowserProjector, ScanningTurnsOffWriterActions) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState scenes;
    scenes.currentFolderId = "content:/Scenes";
    scenes.history = {std::string(kProjectContentRootId), "content:/Scenes"};
    scenes.historyIndex = 1;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto helmet = std::ranges::find(projected.Unwrap().Model().assets, "DamagedHelmet",
                                          &asset_browser::AssetModel::label);
    ASSERT_NE(helmet, projected.Unwrap().Model().assets.end());
    scenes.selectedAssetId = std::string(helmet->stableId);
    auto selected = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    const auto idle = OverlayIdle(selected.Unwrap());
    EXPECT_TRUE(idle.reimport);
    EXPECT_TRUE(idle.moveAssets);
    EXPECT_TRUE(idle.trashAssets);
    EXPECT_TRUE(idle.importAssets);
    EXPECT_TRUE(idle.createFolder);
    EXPECT_TRUE(idle.beginRename);
    EXPECT_FALSE(idle.completeRename);
    EXPECT_FALSE(idle.restoreAssets);
    const auto scanning = OverlayAssetBrowserSessionCapabilities(selected.Unwrap().Capabilities(),
                                                                 false, false, false);
    EXPECT_FALSE(scanning.refresh);
    EXPECT_FALSE(scanning.importAssets);
    EXPECT_FALSE(scanning.createFolder);
    EXPECT_FALSE(scanning.beginRename);
    EXPECT_FALSE(scanning.completeRename);
    EXPECT_FALSE(scanning.reimport);
    EXPECT_FALSE(scanning.moveAssets);
    EXPECT_FALSE(scanning.trashAssets);
    EXPECT_FALSE(scanning.restoreAssets);
}

TEST(EditorAssetBrowserProjector, RegisteredNativeSceneCannotReimportWhileGltfCan) {
    auto source = MakeHelmetCatalog();
    const auto sceneId = core::GenerateAssetIdV4();
    source.assets.push_back({
        .sourcePath = "Content/Scenes/Level.ductscene",
        .assetId = sceneId,
        .sourceAssetId = sceneId,
        .identity = asset_database::AssetIdentityState::Valid,
        .nativeAuthoredSource = true,
        .artifactState = asset_database::AssetArtifactState::NotApplicable,
    });
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState scenes;
    scenes.currentFolderId = "content:/Scenes";
    scenes.history = {std::string(kProjectContentRootId), "content:/Scenes"};
    scenes.historyIndex = 1;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto level = std::ranges::find(projected.Unwrap().Model().assets, "Level",
                                         &asset_browser::AssetModel::label);
    ASSERT_NE(level, projected.Unwrap().Model().assets.end());
    scenes.selectedAssetId = std::string(level->stableId);
    auto selectedScene = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(selectedScene.IsOk()) << selectedScene.GetError().Message();
    const auto sceneCaps = OverlayIdle(selectedScene.Unwrap());
    EXPECT_TRUE(sceneCaps.beginRename);
    EXPECT_TRUE(sceneCaps.moveAssets);
    EXPECT_TRUE(sceneCaps.trashAssets);
    EXPECT_FALSE(sceneCaps.reimport);

    const auto helmet = std::ranges::find(projected.Unwrap().Model().assets, "DamagedHelmet",
                                          &asset_browser::AssetModel::label);
    ASSERT_NE(helmet, projected.Unwrap().Model().assets.end());
    scenes.selectedAssetId = std::string(helmet->stableId);
    auto selectedGltf = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(selectedGltf.IsOk()) << selectedGltf.GetError().Message();
    EXPECT_TRUE(OverlayIdle(selectedGltf.Unwrap()).reimport);
}

TEST(EditorAssetBrowserProjector, ActiveRenameOpensCommitAndClosesNewFolder) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    auto root = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();
    const auto editing =
        OverlayAssetBrowserSessionCapabilities(root.Unwrap().Capabilities(), true, true, true);
    EXPECT_FALSE(editing.createFolder);
    EXPECT_FALSE(editing.beginRename);
    EXPECT_TRUE(editing.completeRename);
    const auto busy =
        OverlayAssetBrowserSessionCapabilities(root.Unwrap().Capabilities(), false, true, true);
    EXPECT_FALSE(busy.createFolder);
    EXPECT_FALSE(busy.beginRename);
    EXPECT_FALSE(busy.completeRename);
}

TEST(EditorAssetBrowserProjector, OneAssetStoreCoversEveryFolderWhileContentStaysScoped) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState scenes;
    scenes.currentFolderId = "content:/Scenes";
    scenes.history = {std::string(kProjectContentRootId), "content:/Scenes"};
    scenes.historyIndex = 1;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    const auto treeLoose =
        std::ranges::find(model.assets, "loose", &asset_browser::AssetModel::label);
    ASSERT_NE(treeLoose, model.assets.end());
    EXPECT_EQ(treeLoose->parentFolderId, kProjectContentRootId);
    EXPECT_TRUE(projected.Unwrap().HasAsset(treeLoose->stableId));
    auto content = asset_browser::ProjectAssets(model);
    EXPECT_FALSE(std::ranges::any_of(
        content, [&](std::size_t index) { return model.assets[index].label == "loose"; }));

    scenes.selectedAssetId = std::string(treeLoose->stableId);
    ReconcileAssetBrowserState(catalog.Unwrap(), scenes);
    EXPECT_EQ(scenes.currentFolderId, kProjectContentRootId);
    auto selected = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    EXPECT_TRUE(selected.Unwrap().HasAsset(treeLoose->stableId));
}

TEST(EditorAssetBrowserProjector, ReconcileKeepsScrollWhenFolderDoesNotMove) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    state.surface.contentScroll = 40.0F;
    state.surface.sourceScroll = 12.0F;
    ReconcileAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_EQ(state.currentFolderId, kProjectContentRootId);
    EXPECT_FLOAT_EQ(state.surface.contentScroll, 40.0F);
    EXPECT_FLOAT_EQ(state.surface.sourceScroll, 12.0F);
    EXPECT_EQ(state.history.size(), 1U);
    EXPECT_EQ(state.historyIndex, 0U);
}

TEST(EditorAssetBrowserProjector, TrashViewWithoutSelectionCannotBeginRename) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState trash;
    trash.currentFolderId = std::string(kProjectTrashRootId);
    trash.history = {std::string(kProjectContentRootId), std::string(kProjectTrashRootId)};
    trash.historyIndex = 1;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    EXPECT_FALSE(projected.Unwrap().Capabilities().beginRename);
    EXPECT_FALSE(projected.Unwrap().Capabilities().createFolder);
}

TEST(EditorAssetBrowserProjector, TrashViewCanBeginRenameOnASelectedLiveAsset) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState trash;
    trash.currentFolderId = std::string(kProjectTrashRootId);
    trash.history = {std::string(kProjectContentRootId), std::string(kProjectTrashRootId)};
    trash.historyIndex = 1;
    auto idle = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    const auto helmet = std::ranges::find(idle.Unwrap().Model().assets, "DamagedHelmet",
                                          &asset_browser::AssetModel::label);
    ASSERT_NE(helmet, idle.Unwrap().Model().assets.end());
    EXPECT_TRUE(helmet->sourceAvailable);
    EXPECT_FALSE(helmet->trashed);
    EXPECT_TRUE(idle.Unwrap().HasAsset(helmet->stableId));

    trash.selectedAssetId = std::string(helmet->stableId);
    auto selected = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    EXPECT_EQ(selected.Unwrap().Model().currentFolderId, kProjectTrashRootId);
    EXPECT_TRUE(selected.Unwrap().Capabilities().beginRename);
}

TEST(EditorAssetBrowserProjector, ReconcileClearsContentScrollWhenFolderSnaps) {
    auto catalog = AssetBrowserCatalog::FromCatalog(MakeHelmetCatalog());
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState scenes;
    scenes.currentFolderId = "content:/Scenes";
    scenes.history = {std::string(kProjectContentRootId), "content:/Scenes"};
    scenes.historyIndex = 1;
    scenes.surface.contentScroll = 18.0F;
    scenes.surface.sourceScroll = 9.0F;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), scenes);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto loose = std::ranges::find(projected.Unwrap().Model().assets, "loose",
                                         &asset_browser::AssetModel::label);
    ASSERT_NE(loose, projected.Unwrap().Model().assets.end());
    scenes.selectedAssetId = std::string(loose->stableId);
    ReconcileAssetBrowserState(catalog.Unwrap(), scenes);
    EXPECT_EQ(scenes.currentFolderId, kProjectContentRootId);
    EXPECT_FLOAT_EQ(scenes.surface.contentScroll, 0.0F);
    EXPECT_FLOAT_EQ(scenes.surface.sourceScroll, 9.0F);
}

TEST(EditorAssetBrowserProjector, AssetIdFromBrowserKeyReadsMintedAssetRow) {
    const auto id = core::GenerateAssetIdV4();
    const auto key = std::string(kAssetBrowserAssetKeyPrefix) + core::FormatGuid(id);
    auto parsed = AssetIdFromBrowserKey(key);
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    EXPECT_EQ(std::move(parsed).Unwrap(), id);
}

TEST(EditorAssetBrowserProjector, AssetIdFromBrowserKeyRejectsFolderKey) {
    auto parsed = AssetIdFromBrowserKey("content:/Meshes");
    ASSERT_TRUE(parsed.IsErr());
    EXPECT_EQ(parsed.GetError().Message(), "Asset action cannot use a folder key");
}

TEST(EditorAssetBrowserProjector, AssetIdFromBrowserKeyRejectsPresentationLocator) {
    auto parsed = AssetIdFromBrowserKey("source:14:Content/a.glb::content:");
    ASSERT_TRUE(parsed.IsErr());
    EXPECT_EQ(parsed.GetError().Message(), "Asset action cannot use a presentation locator");
}

TEST(EditorAssetBrowserProjector, AssetIdFromBrowserKeyRejectsMalformedText) {
    auto parsed = AssetIdFromBrowserKey("asset:not-a-guid");
    ASSERT_TRUE(parsed.IsErr());
    EXPECT_EQ(parsed.GetError().Message(), "Asset Browser key is not an asset identity");
}

TEST(EditorAssetBrowserProjector, TextureTitlesUseMaterialNameAndRoleOrTheExistingFallback) {
    for (const auto& [key, role] : std::array<std::pair<std::string_view, std::string_view>, 5>{
             {{"albedo:0", "Albedo"},
              {"normal:0", "Normal"},
              {"metallic_roughness:0", "MetallicRoughness"},
              {"emissive:0", "Emissive"},
              {"occlusion:0", "Occlusion"}}}) {
        SCOPED_TRACE(key);
        auto source = MakeHelmetCatalog();
        auto& texture = source.assets[2];
        texture.subassetKey = key;
        texture.objectName = "HelmetPaint";
        const auto id = texture.assetId;
        auto projected = AssetBrowserCatalog::FromCatalog(source);
        ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
        const auto expected = std::string("HelmetPaint · ") + std::string(role);
        EXPECT_TRUE(std::ranges::any_of(projected.Unwrap().Assets(),
                                        [&](const auto& item) { return item.label == expected; }));
        EXPECT_EQ(texture.assetId, id);
    }
    auto source = MakeHelmetCatalog();
    source.assets[2].objectName.clear();
    auto fallback = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(fallback.IsOk()) << fallback.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(fallback.Unwrap().Assets(),
                                    [](const auto& item) { return item.label == "Albedo"; }));
}

} // namespace
} // namespace duct::editor

namespace duct::editor {
TEST(EditorAssetBrowserProjector, BakedReflectionsGroupBySceneIdentityNotFolderOrFilename) {
    asset_database::Catalog source;
    source.projectRoot = "C:/duct/project";
    source.contentRoot = "C:/duct/project/Content";
    source.folders = {"", "Scenes", "Scenes/Room_Lighting", "Other", "Mixed"};
    const auto sceneA = core::GenerateAssetIdV4(), sceneB = core::GenerateAssetIdV4();
    const auto probeA = core::GenerateSceneEntityIdV4(), probeB = core::GenerateSceneEntityIdV4();
    const auto bakeA = core::GenerateAssetIdV4(), bakeB = core::GenerateAssetIdV4();
    source.assets = {{.sourcePath = "Content/Scenes/Room.ductscene",
                      .assetId = sceneA,
                      .identity = asset_database::AssetIdentityState::Valid,
                      .nativeAuthoredSource = true},
                     {.sourcePath = "Content/Other/Room.ductscene",
                      .assetId = sceneB,
                      .identity = asset_database::AssetIdentityState::Valid,
                      .nativeAuthoredSource = true},
                     {.sourcePath = "Content/Scenes/Room_Lighting/arbitrary.ductbake",
                      .assetId = bakeA,
                      .identity = asset_database::AssetIdentityState::Valid},
                     {.sourcePath = "Content/Mixed/unrelated.ductbake",
                      .assetId = bakeB,
                      .identity = asset_database::AssetIdentityState::Valid},
                     {.sourcePath = "Content/Mixed/keep.txt"}};
    const std::array reflections{
        BakedLightingAsset{.sourcePath = source.assets[2].sourcePath,
                           .assetId = bakeA,
                           .sourceScene = sceneA,
                           .entityId = probeA,
                           .kind = resource::asset_kind_ids::kReflectionProbe,
                           .name = "Entrance"},
        BakedLightingAsset{.sourcePath = source.assets[3].sourcePath,
                           .assetId = bakeB,
                           .sourceScene = sceneB,
                           .entityId = probeB,
                           .kind = resource::asset_kind_ids::kReflectionProbe,
                           .name = "Entrance"}};
    auto catalog = AssetBrowserCatalog::FromCatalog(source, {}, 0, reflections);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    state.currentFolderId = "content:/Scenes/Room_Lighting";
    state.history = {state.currentFolderId};
    state.selectedAssetId = "asset:" + core::FormatGuid(bakeA);
    ReconcileAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_EQ(state.currentFolderId, "content:/Scenes");
    EXPECT_TRUE(state.expandedAssetIds.contains("asset:" + core::FormatGuid(sceneA)));
    state.expandedAssetIds.clear(); // unrelated Scenes are still collapsed by default
    EXPECT_FALSE(std::ranges::any_of(catalog.Unwrap().Folders(), [](const auto& f) {
        return f.stableId == "content:/Scenes/Room_Lighting";
    }));
    EXPECT_TRUE(std::ranges::any_of(catalog.Unwrap().Folders(),
                                    [](const auto& f) { return f.stableId == "content:/Mixed"; }));
    for (const auto view : {asset_browser::ViewMode::Grid, asset_browser::ViewMode::List}) {
        state.viewMode = view;
        auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
        ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
        const auto& model = projected.Unwrap().Model();
        const auto* bake = asset_browser::FindAsset(model, state.selectedAssetId);
        ASSERT_NE(bake, nullptr);
        EXPECT_EQ(bake->label, "Entrance");
        EXPECT_EQ(bake->type, "Baked Reflection");
        EXPECT_EQ(bake->parentStableId, "asset:" + core::FormatGuid(sceneA));
        EXPECT_EQ(bake->displayLocation, "Room (Content/Scenes) / Entrance");
        EXPECT_FALSE(asset_browser::AssetAllowsInlineRename(*bake));
        EXPECT_TRUE(projected.Unwrap().Capabilities().moveAssets);
        EXPECT_TRUE(projected.Unwrap().Capabilities().trashAssets);
        EXPECT_EQ(asset_browser::ProjectAssets(model).size(), 1U); // collapsed Scene only
        state.search = "Entrance";
        projected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
        ASSERT_TRUE(projected.IsOk());
        EXPECT_EQ(Labels(projected.Unwrap().Model(),
                         asset_browser::ProjectAssets(projected.Unwrap().Model())),
                  (std::vector<std::string>{"Entrance"}));
        state.search.clear();
    }
}

TEST(EditorAssetBrowserProjector, DuplicateProbeNamesUseHierarchyThenStableDisplaySequence) {
    const auto scene = core::GenerateAssetIdV4();
    const auto hall = core::GenerateSceneEntityIdV4(), yard = core::GenerateSceneEntityIdV4();
    const auto first = core::GenerateSceneEntityIdV4(), second = core::GenerateSceneEntityIdV4();
    std::array reflections{BakedLightingAsset{.sourceScene = scene,
                                              .entityId = first,
                                              .kind = resource::asset_kind_ids::kReflectionProbe},
                           BakedLightingAsset{.sourceScene = scene,
                                              .entityId = second,
                                              .kind = resource::asset_kind_ids::kReflectionProbe}};
    const std::array names{scene::EntityName{hall, {}, "Hall"}, scene::EntityName{yard, {}, "Yard"},
                           scene::EntityName{first, hall, "Probe"},
                           scene::EntityName{second, yard, "Probe"}};
    ResolveBakedLightingNames(scene, names, reflections);
    EXPECT_EQ(reflections[0].hierarchyPath, "Hall / Probe");
    EXPECT_EQ(reflections[1].hierarchyPath, "Yard / Probe");
    EXPECT_TRUE(reflections[0].diagnostic.empty());
    asset_database::Catalog source;
    source.projectRoot = "C:/duct/project";
    source.contentRoot = "C:/duct/project/Content";
    source.folders = {""};
    source.assets.push_back({.sourcePath = "Content/Room.ductscene",
                             .assetId = scene,
                             .identity = asset_database::AssetIdentityState::Valid,
                             .nativeAuthoredSource = true});
    std::vector<BakedLightingAsset> recipes{reflections.begin(), reflections.end()};
    recipes.push_back(reflections[0]); // independent historical result for the same probe
    for (std::size_t i = 0; i < recipes.size(); ++i) {
        recipes[i].sourcePath = "Content/result" + std::to_string(i) + ".ductbake";
        recipes[i].assetId = core::GenerateAssetIdV4();
        source.assets.push_back({.sourcePath = recipes[i].sourcePath,
                                 .assetId = recipes[i].assetId,
                                 .identity = asset_database::AssetIdentityState::Valid});
    }
    auto catalog = AssetBrowserCatalog::FromCatalog(source, {}, 0, recipes);
    ASSERT_TRUE(catalog.IsOk());
    AssetBrowserProductState state;
    state.search = "Probe";
    auto projection = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projection.IsOk());
    auto labels = Labels(projection.Unwrap().Model(),
                         asset_browser::ProjectAssets(projection.Unwrap().Model()));
    EXPECT_EQ(labels,
              (std::vector<std::string>{"Hall / Probe (1)", "Hall / Probe (2)", "Yard / Probe"}));

    ResolveBakedLightingNames(scene, {}, reflections);
    EXPECT_EQ(reflections[0].name, "Missing Probe");
    EXPECT_FALSE(reflections[0].diagnostic.empty());
}
} // namespace duct::editor
