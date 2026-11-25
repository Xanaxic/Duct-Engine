#include "editor_asset_browser_projector.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/guid.h"
#include "engine/core/io/path_codec.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <optional>
#include <ranges>
#include <sstream>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace duct::editor {

auto AssetIdFromBrowserKey(std::string_view key) -> Result<core::AssetId> {
    if (key.starts_with(kProjectContentRootId) || key.starts_with(kProjectTrashRootId)) {
        return Result<core::AssetId>::Err(
            ErrorCode::InvalidData, "Asset action cannot use a folder key", ErrorSubsystem::Editor);
    }
    if (key.starts_with("source:")) {
        return Result<core::AssetId>::Err(ErrorCode::InvalidData,
                                          "Asset action cannot use a presentation locator",
                                          ErrorSubsystem::Editor);
    }
    if (!key.starts_with(kAssetBrowserAssetKeyPrefix)) {
        return Result<core::AssetId>::Err(ErrorCode::InvalidData,
                                          "Asset Browser key is not an asset identity",
                                          ErrorSubsystem::Editor);
    }
    auto parsed = core::ParseAssetId(key.substr(kAssetBrowserAssetKeyPrefix.size()));
    if (parsed.IsErr()) {
        return Result<core::AssetId>::Err(ErrorCode::InvalidData,
                                          "Asset Browser key is not an asset identity",
                                          ErrorSubsystem::Editor);
    }
    return parsed;
}

void ResolveBakedLightingNames(core::AssetId sourceScene, std::span<const scene::EntityName> names,
                               std::span<BakedLightingAsset> bakes) {
    std::unordered_map<core::SceneEntityId, const scene::EntityName*, core::SceneEntityIdHash>
        index;
    for (const auto& entry : names)
        index.emplace(entry.id, &entry);
    for (auto& bake : bakes) {
        if (bake.sourceScene != sourceScene)
            continue;
        if (bake.kind == resource::asset_kind_ids::kSurfaceLightmap) {
            bake.name = "Surface Lightmap";
            bake.hierarchyPath.clear();
            bake.diagnostic.clear();
            continue;
        }
        bake.name = bake.kind == resource::asset_kind_ids::kIrradianceVolume ? "Missing Volume"
                                                                             : "Missing Probe";
        bake.hierarchyPath.clear();
        const auto probe = index.find(bake.entityId);
        if (probe == index.end()) {
            bake.diagnostic = bake.name + ": entity is absent from the source Scene";
            continue;
        }
        bake.diagnostic.clear();
        bake.name =
            probe->second->name.empty()
                ? (bake.kind == resource::asset_kind_ids::kIrradianceVolume ? "Irradiance Volume"
                                                                            : "Reflection Probe")
                : probe->second->name;
        bake.hierarchyPath = bake.name;
        auto parent = probe->second->parentId;
        std::size_t remaining = names.size();
        while (!parent.IsNull() && remaining-- > 0) {
            const auto found = index.find(parent);
            if (found == index.end())
                break;
            bake.hierarchyPath =
                (found->second->name.empty() ? "Unnamed Entity" : found->second->name) + " / " +
                bake.hierarchyPath;
            parent = found->second->parentId;
        }
        if (!parent.IsNull())
            bake.diagnostic = "Probe hierarchy is incomplete or cyclic";
    }
}

namespace {

[[nodiscard]] auto FolderId(std::string_view relativePath) -> std::string {
    return relativePath.empty() ? std::string(kProjectContentRootId)
                                : std::string(kProjectContentRootId) + std::string(relativePath);
}

[[nodiscard]] auto FormatSize(std::uintmax_t bytes) -> std::string {
    constexpr std::uintmax_t kKib = 1024;
    constexpr std::uintmax_t kMib = kKib * 1024;
    if (bytes >= kMib) {
        return std::to_string(bytes / kMib) + " MB";
    }
    if (bytes >= kKib) {
        return std::to_string(bytes / kKib) + " KB";
    }
    return std::to_string(bytes) + " B";
}

[[nodiscard]] auto FormatModified(std::filesystem::file_time_type value) -> std::string {
    const auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        value - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
    const std::time_t raw = std::chrono::system_clock::to_time_t(systemTime);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &raw);
#else
    localtime_r(&raw, &local);
#endif
    std::ostringstream output;
    output << std::put_time(&local, "%Y-%m-%d %H:%M");
    return output.str();
}

struct ClassifiedAsset {
    std::string type{"File"};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorObject;
    asset_browser::PreviewKind preview = asset_browser::PreviewKind::Generic;
};

[[nodiscard]] auto Classify(std::string extension) -> ClassifiedAsset {
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    if (extension == duct::resource::kMeshFileExtension) {
        return {.type = "Static Mesh",
                .icon = ui_theme::EditorIconRole::EditorMesh,
                .preview = asset_browser::PreviewKind::Mesh};
    }
    if (extension == duct::resource::kMaterialFileExtension) {
        return {.type = "Material",
                .icon = ui_theme::EditorIconRole::EditorMaterial,
                .preview = asset_browser::PreviewKind::Material};
    }
    if (extension == duct::resource::kEnvironmentFileExtension || extension == ".hdr") {
        return {.type = "HDRI Environment",
                .icon = ui_theme::EditorIconRole::EditorEnvironment,
                .preview = asset_browser::PreviewKind::Texture};
    }
    if (extension == duct::resource::kTextureFileExtension || extension == ".png" ||
        extension == ".jpg" || extension == ".jpeg" || extension == ".tga") {
        return {.type = "Texture",
                .icon = ui_theme::EditorIconRole::EditorTexture,
                .preview = asset_browser::PreviewKind::Texture};
    }
    if (extension == ".glb" || extension == ".gltf") {
        return {.type = "Static Mesh",
                .icon = ui_theme::EditorIconRole::EditorMesh,
                .preview = asset_browser::PreviewKind::Mesh};
    }
    if (extension == ".ductscene") {
        return {.type = "Scene",
                .icon = ui_theme::EditorIconRole::EditorSceneRoot,
                .preview = asset_browser::PreviewKind::Scene};
    }
    return {};
}

[[nodiscard]] auto HumanizeSubassetKey(std::string_view key) -> std::string {
    const auto colon = key.find(':');
    const auto prefix = colon == std::string_view::npos ? key : key.substr(0, colon);
    const auto slot = colon == std::string_view::npos ? std::string_view{} : key.substr(colon + 1);
    std::string title;
    title.reserve(prefix.size() + slot.size() + 1);
    bool capitalize = true;
    for (const unsigned char value : prefix) {
        if (value == '_') {
            title.push_back(' ');
            capitalize = true;
            continue;
        }
        title.push_back(static_cast<char>(capitalize ? std::toupper(value) : value));
        capitalize = false;
    }
    if (!slot.empty() && slot != "0") {
        title.push_back(' ');
        title.append(slot);
    }
    return title;
}

[[nodiscard]] auto TitleWithoutExtension(std::string_view filename) -> std::string {
    const auto dot = filename.find_last_of('.');
    if (dot == std::string_view::npos || dot == 0) {
        return std::string(filename);
    }
    return std::string(filename.substr(0, dot));
}

[[nodiscard]] auto ChildTitle(const asset_database::CatalogRecord& asset) -> std::string {
    if (!asset.objectName.empty()) {
        const auto prefix = asset.subassetKey.substr(0, asset.subassetKey.find(':'));
        std::string_view role;
        if (prefix == "albedo")
            role = "Albedo";
        else if (prefix == "normal")
            role = "Normal";
        else if (prefix == "metallic_roughness")
            role = "MetallicRoughness";
        else if (prefix == "emissive")
            role = "Emissive";
        else if (prefix == "occlusion")
            role = "Occlusion";
        if (!role.empty()) {
            return asset.objectName + " · " + std::string(role);
        }
        return asset.objectName;
    }
    return HumanizeSubassetKey(asset.subassetKey);
}

[[nodiscard]] auto IsImportableForeignSource(std::string_view extension) -> bool {
    return extension == ".glb" || extension == ".gltf" || extension == ".hdr";
}

[[nodiscard]] auto FolderRelativePath(std::string_view folderRelative,
                                      std::string_view currentRelative) -> std::string {
    if (folderRelative == currentRelative) {
        return {};
    }
    if (currentRelative.empty()) {
        return std::string(folderRelative);
    }
    const auto prefix = std::string(currentRelative) + "/";
    if (folderRelative.starts_with(prefix)) {
        return std::string(folderRelative.substr(prefix.size()));
    }
    return {};
}

[[nodiscard]] auto IsFiniteNonNegative(float value) noexcept -> bool {
    return std::isfinite(value) && value >= 0.0F;
}

void CloseTransientChrome(AssetBrowserProductState& state) {
    state.surface.contextMenu = {};
}

// A location is presentation, not a filesystem locator. Physical paths remain on the asset.
void LabelBakedLighting(std::span<ProjectContentAsset> assets) {
    std::unordered_map<std::string, std::size_t> nameCounts, pathCounts, sequence;
    for (const auto& asset : assets) {
        if (!asset.bakedLighting)
            continue;
        const auto& bake = *asset.bakedLighting;
        const auto scene = core::FormatGuid(bake.sourceScene);
        ++nameCounts[scene + ":" + bake.name];
        ++pathCounts[scene + ":" + bake.hierarchyPath];
    }
    // Catalog order need not be stable across source rename; identity defines duplicate suffixes.
    std::vector<std::size_t> ordered;
    for (std::size_t i = 0; i < assets.size(); ++i)
        if (assets[i].bakedLighting)
            ordered.push_back(i);
    std::ranges::sort(ordered,
                      [&](auto a, auto b) { return assets[a].stableId < assets[b].stableId; });
    std::unordered_map<std::string_view, const ProjectContentAsset*> parents;
    for (const auto& asset : assets)
        parents.emplace(asset.stableId, &asset);
    for (const auto i : ordered) {
        auto& asset = assets[i];
        const auto& bake = *asset.bakedLighting;
        const auto sceneKey = core::FormatGuid(bake.sourceScene) + ":";
        asset.label = bake.name;
        if (nameCounts[sceneKey + bake.name] > 1 && !bake.hierarchyPath.empty())
            asset.label = bake.hierarchyPath;
        if (nameCounts[sceneKey + bake.name] > 1 && pathCounts[sceneKey + bake.hierarchyPath] > 1)
            asset.label += " (" + std::to_string(++sequence[sceneKey + bake.hierarchyPath]) + ")";
        const auto parent = parents.find(asset.parentStableId);
        const auto owner = parent == parents.end() ? "Missing Scene" : parent->second->label;
        asset.displayLocation = std::string(owner) + " / " + asset.label;
    }
}

} // namespace

auto AssetBrowserCatalog::FromCatalog(const asset_database::Catalog& source,
                                      core::ProjectId projectId, std::uint64_t sessionEpoch,
                                      std::span<const BakedLightingAsset> bakes)
    -> Result<AssetBrowserCatalog> {
    AssetBrowserCatalog catalog;
    std::unordered_map<std::string, std::size_t> folderIndices;
    for (const auto& path : source.folders) {
        DUCT_TRY_ASSIGN(auto nativePath, io::PathFromUtf8(path));
        DUCT_TRY_ASSIGN(auto parent, io::PathToGenericUtf8(nativePath.parent_path()));
        DUCT_TRY_ASSIGN(auto label, io::PathToUtf8(nativePath.filename()));
        const auto index = catalog.folders_.size();
        if ((!path.empty() && !folderIndices.contains(parent)) || folderIndices.contains(path)) {
            return Result<AssetBrowserCatalog>::Err(
                ErrorCode::InvalidData,
                "Asset catalog folders must have unique paths and precede their children",
                ErrorSubsystem::Editor);
        }
        const auto parentIndex = path.empty() ? asset_browser::kNoFolder : folderIndices.at(parent);
        catalog.folders_.push_back(
            {.stableId = FolderId(path),
             .label = path.empty() ? "Content" : std::move(label),
             .relativePath = path,
             .parentIndex = parentIndex,
             .depth = path.empty() ? 0 : catalog.folders_[parentIndex].depth + 1,
             .contentFolder = true});
        folderIndices.emplace(path, index);
        if (parentIndex != asset_browser::kNoFolder) {
            catalog.folders_[parentIndex].expandable = true;
        }
    }
    if (!folderIndices.contains("")) {
        return Result<AssetBrowserCatalog>::Err(ErrorCode::InvalidData,
                                                "Asset catalog requires its Content root",
                                                ErrorSubsystem::Editor);
    }
    catalog.folders_.push_back({.stableId = std::string(kProjectTrashRootId),
                                .label = "Trash",
                                .parentIndex = asset_browser::kNoFolder,
                                .depth = 0,
                                .contentFolder = false});
    std::unordered_map<std::string, const BakedLightingAsset*> lightingIndex;
    for (const auto& bake : bakes)
        lightingIndex.emplace(bake.sourcePath, &bake);
    std::unordered_map<std::string, std::vector<std::size_t>> sourceGroups;
    for (const auto& asset : source.assets) {
        DUCT_TRY_ASSIGN(auto nativePath, io::PathFromUtf8(asset.sourcePath));
        const auto relative =
            (source.projectRoot / nativePath).lexically_relative(source.contentRoot);
        if (relative.empty() || relative.is_absolute() ||
            std::ranges::any_of(relative, [](const auto& part) { return part == ".."; })) {
            continue;
        }
        auto parent = relative.parent_path();
        DUCT_TRY_ASSIGN(auto folder, io::PathToGenericUtf8(parent));
        while (!folderIndices.contains(folder) && !parent.empty()) {
            parent = parent.parent_path();
            DUCT_TRY_ASSIGN(folder, io::PathToGenericUtf8(parent));
        }
        DUCT_TRY_ASSIGN(auto filename, io::PathToUtf8(relative.filename()));
        DUCT_TRY_ASSIGN(auto extension, io::PathToUtf8(relative.extension()));
        std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
            return static_cast<char>(std::tolower(value));
        });
        auto classified = Classify(extension);
        if (asset.artifact) {
            DUCT_TRY_ASSIGN(auto descriptor,
                            resource::DefaultAssetKinds().Find(asset.artifact->kind));
            classified = Classify(descriptor.get().fileExtension);
            classified.type = descriptor.get().displayName;
        }
        if (!asset.subassetKey.empty() && classified.preview == asset_browser::PreviewKind::Mesh) {
            continue;
        }
        const auto label =
            asset.subassetKey.empty() ? TitleWithoutExtension(filename) : ChildTitle(asset);
        // Untracked/conflicting rows use scoped locators only for presentation selection.
        const auto key =
            asset.identity == asset_database::AssetIdentityState::Valid && asset.assetId
                ? std::string(kAssetBrowserAssetKeyPrefix) + core::FormatGuid(*asset.assetId)
                : "source:" + std::to_string(asset.sourcePath.size()) + ":" + asset.sourcePath +
                      ":" + asset.subassetKey +
                      (asset.presence == asset_database::AssetSourcePresence::Trashed
                           ? ":trash:"
                           : ":content:") +
                      (asset.assetId ? core::FormatGuid(*asset.assetId) : std::string{});
        std::string status;
        const auto appendState = [&](std::string_view label) {
            if (!status.empty()) {
                status += " / ";
            }
            status += label;
        };
        using namespace asset_database;
        switch (asset.identity) {
        case AssetIdentityState::Untracked:
            if (IsImportableForeignSource(extension) && !asset.nativeAuthoredSource) {
                appendState("Untracked");
            }
            break;
        case AssetIdentityState::Corrupt:
            appendState("Corrupt identity");
            break;
        case AssetIdentityState::Conflict:
            appendState("Identity conflict");
            break;
        case AssetIdentityState::Valid:
            break;
        }
        const bool trashed = asset.presence == AssetSourcePresence::Trashed;
        switch (asset.presence) {
        case AssetSourcePresence::Trashed:
            break;
        case AssetSourcePresence::Present:
            break;
        case AssetSourcePresence::Missing:
            appendState("Source missing");
            break;
        case AssetSourcePresence::Unreadable:
            appendState("Source unreadable");
            break;
        }
        switch (asset.artifactState) {
        case AssetArtifactState::Unknown:
            if (!asset.nativeAuthoredSource) {
                appendState("Artifact unknown");
            }
            break;
        case AssetArtifactState::Unrecorded:
            if (asset.identity == AssetIdentityState::Valid && !asset.nativeAuthoredSource) {
                appendState("Not imported");
            }
            break;
        case AssetArtifactState::Recorded:
        case AssetArtifactState::NotApplicable:
            break;
        case AssetArtifactState::Missing:
            appendState("Artifact missing");
            break;
        case AssetArtifactState::Unreadable:
            appendState("Artifact unreadable");
            break;
        }
        switch (asset.inputState) {
        case asset_database::AssetInputState::Changed:
            appendState("Stale");
            break;
        case asset_database::AssetInputState::Missing:
            appendState("Input missing");
            break;
        case asset_database::AssetInputState::Unreadable:
            appendState("Input unreadable");
            break;
        case asset_database::AssetInputState::Unknown:
        case asset_database::AssetInputState::Current:
            break;
        }
        if (trashed) {
            status = asset.sourcePath;
        }
        const auto sourceGroup = asset.sourceAssetId
                                     ? core::FormatGuid(*asset.sourceAssetId) + ":" +
                                           asset.sourcePath + (trashed ? ":trash" : ":content")
                                     : key;
        sourceGroups[sourceGroup].push_back(catalog.assets_.size());
        catalog.assets_.push_back(
            {.stableId = key,
             .parentFolderId = trashed ? std::string(kProjectTrashRootId) : FolderId(folder),
             .label = label,
             .type = classified.type,
             .extension = extension.empty() ? "(none)" : extension,
             .size = asset.sizeBytes ? FormatSize(*asset.sizeBytes) : "",
             .modified = asset.modified ? FormatModified(*asset.modified) : "",
             .status = std::move(status),
             .sourcePath = asset.sourcePath,
             .diagnostic = asset.diagnostic,
             .sourceAvailable = asset.identity == AssetIdentityState::Valid &&
                                asset.presence == AssetSourcePresence::Present &&
                                asset.assetId.has_value(),
             .trashed = trashed,
             .dragPayload =
                 !projectId.IsNull() && sessionEpoch != 0 && asset.assetId &&
                         asset.identity == AssetIdentityState::Valid &&
                         asset.presence == AssetSourcePresence::Present &&
                         asset.artifactState == AssetArtifactState::Recorded && asset.artifact &&
                         (asset.artifact->kind == resource::asset_kind_ids::kMesh ||
                          asset.artifact->kind == resource::asset_kind_ids::kEnvironmentMap) &&
                         asset.subassetKey.empty() &&
                         (asset.inputState == AssetInputState::Current ||
                          asset.inputState == AssetInputState::Unknown)
                     ? std::optional{AssetDragPayload{
                           projectId, sessionEpoch, *asset.assetId,
                           asset.artifact->kind == resource::asset_kind_ids::kEnvironmentMap
                               ? AssetDragKind::Environment
                               : AssetDragKind::Mesh}}
                     : std::nullopt,
             .icon = classified.icon,
             .preview = classified.preview});
        auto& row = catalog.assets_.back();
        if (extension == ".ductbake") {
            const auto found = lightingIndex.find(asset.sourcePath);
            row.bakedLighting =
                found == lightingIndex.end()
                    ? BakedLightingAsset{.sourcePath = asset.sourcePath,
                                         .kind = asset.artifact ? asset.artifact->kind
                                                                : resource::AssetKindId{},
                                         .diagnostic = "Baked lighting names unavailable"}
                    : *found->second;
            const auto& kind = row.bakedLighting->kind;
            if (kind == resource::asset_kind_ids::kIrradianceVolume) {
                row.type = "Baked Irradiance";
                row.icon = ui_theme::EditorIconRole::EditorIrradianceVolume;
            } else if (kind == resource::asset_kind_ids::kReflectionProbe) {
                row.type = "Baked Reflection";
                row.icon = ui_theme::EditorIconRole::EditorReflectionProbe;
            } else if (kind == resource::asset_kind_ids::kSurfaceLightmap) {
                row.type = "Surface Lightmap";
            } else {
                row.type = "Baked Lighting";
            }
        }
        if (!trashed) {
            catalog.folders_[folderIndices.at(folder)].expandable = true;
        }
    }
    for (auto& [groupKey, indices] : sourceGroups) {
        (void)groupKey;
        std::optional<std::size_t> parentIndex;
        std::vector<std::size_t> children;
        for (const auto index : indices) {
            const auto preview = catalog.assets_[index].preview;
            if (preview == asset_browser::PreviewKind::Material ||
                preview == asset_browser::PreviewKind::Texture) {
                children.push_back(index);
            } else if (!parentIndex) {
                parentIndex = index;
            }
        }
        if (!parentIndex) {
            continue;
        }
        auto& parent = catalog.assets_[*parentIndex];
        parent.childCount = children.size();
        for (const auto childIndex : children) {
            catalog.assets_[childIndex].parentStableId = parent.stableId;
        }
    }
    // Only presentation parenting: recipes remain independently managed source assets.
    std::unordered_map<core::AssetId, std::size_t, core::AssetIdHash> scenes;
    std::unordered_map<std::string, std::size_t> sceneNames;
    std::vector<std::string> physicalFolders;
    for (std::size_t i = 0; i < catalog.assets_.size(); ++i) {
        const auto& asset = catalog.assets_[i];
        physicalFolders.push_back(asset.parentFolderId);
        if (asset.preview == asset_browser::PreviewKind::Scene && asset.sourceAvailable &&
            !asset.trashed) {
            DUCT_TRY_ASSIGN(auto id, AssetIdFromBrowserKey(asset.stableId));
            scenes.emplace(id, i);
            ++sceneNames[asset.label];
        }
    }
    for (const auto& [id, i] : scenes) {
        auto& asset = catalog.assets_[i];
        if (sceneNames[asset.label] > 1) {
            DUCT_TRY_ASSIGN(auto path, io::PathFromUtf8(asset.sourcePath));
            DUCT_TRY_ASSIGN(auto parent, io::PathToGenericUtf8(path.parent_path()));
            asset.label += " (" + parent + ")";
        }
    }
    for (auto& asset : catalog.assets_) {
        if (!asset.bakedLighting || asset.trashed)
            continue;
        const auto parent = scenes.find(asset.bakedLighting->sourceScene);
        if (parent == scenes.end())
            continue;
        auto& owner = catalog.assets_[parent->second];
        asset.parentStableId = owner.stableId;
        asset.parentFolderId = owner.parentFolderId;
        ++owner.childCount;
    }
    LabelBakedLighting(catalog.assets_);
    // Suppress only directories proven to contain grouped results and nothing else.
    // Mixed folders and unresolvable sources remain navigable, independent of their names.
    std::vector<bool> hidden(catalog.folders_.size(), false);
    std::vector<bool> grouped(catalog.folders_.size(), false),
        other(catalog.folders_.size(), false);
    for (std::size_t a = 0; a < catalog.assets_.size(); ++a) {
        const auto& asset = catalog.assets_[a];
        if (asset.trashed)
            continue;
        const auto folder =
            folderIndices.at(physicalFolders[a].substr(kProjectContentRootId.size()));
        if (asset.bakedLighting && !asset.parentStableId.empty())
            grouped[folder] = true;
        else
            other[folder] = true;
    }
    for (std::size_t i = catalog.folders_.size(); i-- > 0;) {
        const auto parent = catalog.folders_[i].parentIndex;
        if (parent == asset_browser::kNoFolder)
            continue;
        hidden[i] = grouped[i] && !other[i];
        grouped[parent] = grouped[parent] || hidden[i];
        other[parent] = other[parent] || !hidden[i];
    }
    std::unordered_set<std::string_view> assetFolders;
    for (const auto& asset : catalog.assets_)
        if (!asset.trashed)
            assetFolders.insert(asset.parentFolderId);
    std::vector<ProjectContentFolder> visibleFolders;
    std::vector<std::size_t> remap(catalog.folders_.size(), asset_browser::kNoFolder);
    for (std::size_t i = 0; i < catalog.folders_.size(); ++i) {
        if (hidden[i])
            continue;
        auto folder = catalog.folders_[i];
        remap[i] = visibleFolders.size();
        if (folder.parentIndex != asset_browser::kNoFolder)
            folder.parentIndex = remap[folder.parentIndex];
        folder.expandable = assetFolders.contains(folder.stableId);
        visibleFolders.push_back(std::move(folder));
    }
    for (const auto& folder : visibleFolders)
        if (folder.parentIndex != asset_browser::kNoFolder)
            visibleFolders[folder.parentIndex].expandable = true;
    catalog.folders_ = std::move(visibleFolders);
    return Result<AssetBrowserCatalog>::Ok(std::move(catalog));
}

void ReconcileAssetBrowserState(const AssetBrowserCatalog& catalog,
                                AssetBrowserProductState& state) {
    const auto previousFolderId = state.currentFolderId;
    const auto previousSelectedAssetId = state.selectedAssetId;
    const auto hasFolder = [&](const std::string& id) {
        return std::ranges::any_of(catalog.Folders(),
                                   [&](const auto& folder) { return folder.stableId == id; });
    };
    while (!hasFolder(state.currentFolderId) && state.currentFolderId != kProjectContentRootId) {
        const auto slash = state.currentFolderId.find_last_of('/');
        state.currentFolderId = slash < kProjectContentRootId.size()
                                    ? std::string(kProjectContentRootId)
                                    : state.currentFolderId.substr(0, slash);
    }
    // Preserve the selected registered identity even when its source moved between folders.
    const auto selected =
        std::ranges::find(catalog.Assets(), state.selectedAssetId, &ProjectContentAsset::stableId);
    if (selected == catalog.Assets().end()) {
        state.selectedAssetId.clear();
    } else if (selected->trashed && state.currentFolderId != kProjectTrashRootId) {
        state.selectedAssetId.clear();
    } else if (asset_browser::AssetFolderNeedsReveal(
                   selected->parentFolderId, state.currentFolderId,
                   state.filter == asset_browser::Filter::All && state.search.empty())) {
        state.currentFolderId = selected->parentFolderId;
    }
    if (previousFolderId != state.currentFolderId && selected != catalog.Assets().end() &&
        !state.selectedAssetId.empty() && !selected->parentStableId.empty())
        state.expandedAssetIds.insert(selected->parentStableId);
    if (!state.selectedFolderId.empty() && !hasFolder(state.selectedFolderId)) {
        state.selectedFolderId.clear();
    }
    std::vector<std::string> history;
    std::optional<std::size_t> currentIndex;
    for (std::size_t index = 0; index < state.history.size(); ++index) {
        if (hasFolder(state.history[index])) {
            if (index == state.historyIndex && state.history[index] == state.currentFolderId) {
                currentIndex = history.size();
            }
            history.push_back(state.history[index]);
        }
    }
    if (!currentIndex) {
        if (history.empty() || history.back() != state.currentFolderId) {
            history.push_back(state.currentFolderId);
        }
        currentIndex = history.size() - 1;
    }
    state.history = std::move(history);
    state.historyIndex = *currentIndex;
    std::erase_if(state.collapsedFolderIds, [&](const auto& id) {
        return !std::ranges::any_of(catalog.Folders(), [&](const auto& folder) {
            return folder.stableId == id && folder.expandable;
        });
    });
    std::erase_if(state.expandedAssetIds, [&](const auto& id) {
        return !std::ranges::any_of(catalog.Assets(), [&](const auto& asset) {
            return asset.stableId == id && asset.childCount > 0;
        });
    });
    if (state.currentFolderId != previousFolderId) {
        state.surface.contentScroll = 0.0F;
        CloseTransientChrome(state);
    } else if (state.selectedAssetId != previousSelectedAssetId) {
        CloseTransientChrome(state);
    }
}

auto AssetBrowserCatalog::Folders() const noexcept -> const std::vector<ProjectContentFolder>& {
    return folders_;
}
auto AssetBrowserCatalog::Assets() const noexcept -> const std::vector<ProjectContentAsset>& {
    return assets_;
}

auto ValidateAssetBrowserProductState(const AssetBrowserCatalog& catalog,
                                      const AssetBrowserProductState& state) -> Result<void> {
    const auto hasFolder = [&](std::string_view id) {
        return std::ranges::any_of(catalog.Folders(),
                                   [id](const auto& folder) { return folder.stableId == id; });
    };
    if (catalog.Folders().empty() || state.currentFolderId.empty() ||
        !hasFolder(state.currentFolderId) || state.history.empty() ||
        state.historyIndex >= state.history.size() ||
        state.history[state.historyIndex] != state.currentFolderId ||
        !std::ranges::all_of(state.history, hasFolder) ||
        !IsFiniteNonNegative(state.surface.preferredSourcesWidth) ||
        !IsFiniteNonNegative(state.surface.sourceScroll) ||
        !IsFiniteNonNegative(state.surface.contentScroll) ||
        static_cast<std::size_t>(state.surface.contextMenu.kind) >
            static_cast<std::size_t>(asset_browser::ContextMenuKind::Content)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset Browser product state is inconsistent with its catalog",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& id : state.collapsedFolderIds) {
        const auto folder =
            std::ranges::find(catalog.Folders(), id, &ProjectContentFolder::stableId);
        if (folder == catalog.Folders().end() || !folder->expandable) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset Browser collapsed folder is not expandable",
                                     ErrorSubsystem::Editor);
        }
    }
    if (!state.selectedAssetId.empty()) {
        const auto selected = std::ranges::find(catalog.Assets(), state.selectedAssetId,
                                                &ProjectContentAsset::stableId);
        if (selected == catalog.Assets().end() ||
            !asset_browser::AssetIsSelectable(selected->trashed, selected->parentFolderId,
                                              state.currentFolderId)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Asset Browser selection is not available in the current folder",
                ErrorSubsystem::Editor);
        }
    }
    if (!state.selectedFolderId.empty() && !hasFolder(state.selectedFolderId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset Browser folder selection is missing from the catalog",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto AssetBrowserProjection::Project(const AssetBrowserCatalog& catalog,
                                     const AssetBrowserProductState& state,
                                     core::AssetId activeScene, const scene::World* liveWorld)
    -> Result<AssetBrowserProjection> {
    DUCT_TRY(ValidateAssetBrowserProductState(catalog, state));
    AssetBrowserProjection projection;
    projection.currentFolderId_ = state.currentFolderId;
    projection.selectedAssetId_ = state.selectedAssetId;
    projection.selectedFolderId_ = state.selectedFolderId;
    projection.search_ = state.search;
    projection.viewMode_ = state.viewMode;
    projection.filter_ = state.filter;
    projection.sort_ = state.sort;
    projection.thumbnailSize_ = state.thumbnailSize;
    projection.canNavigateBack_ = state.historyIndex > 0;
    projection.canNavigateForward_ = state.historyIndex + 1 < state.history.size();
    projection.folderStorage_ = catalog.Folders();
    for (auto& folder : projection.folderStorage_) {
        folder.expanded = folder.expandable && !state.collapsedFolderIds.contains(folder.stableId);
    }
    projection.assetStorage_.reserve(catalog.Assets().size());
    const auto currentFolder = std::ranges::find(projection.folderStorage_, state.currentFolderId,
                                                 &ProjectContentFolder::stableId);
    const std::string_view currentRelative = currentFolder == projection.folderStorage_.end()
                                                 ? std::string_view{}
                                                 : currentFolder->relativePath;
    for (const auto& asset : catalog.Assets()) {
        auto projected = asset;
        const auto folder = std::ranges::find(projection.folderStorage_, asset.parentFolderId,
                                              &ProjectContentFolder::stableId);
        projected.folderRelativePath =
            folder == projection.folderStorage_.end()
                ? std::string{}
                : FolderRelativePath(folder->relativePath, currentRelative);
        projected.expanded =
            asset.childCount > 0 && state.expandedAssetIds.contains(asset.stableId);
        projection.assetStorage_.push_back(std::move(projected));
    }
    if (liveWorld && !activeScene.IsNull()) {
        std::vector<BakedLightingAsset> liveLighting;
        for (const auto& asset : projection.assetStorage_)
            if (asset.bakedLighting && asset.bakedLighting->sourceScene == activeScene)
                liveLighting.push_back(*asset.bakedLighting);
        if (!liveLighting.empty()) {
            std::vector<scene::EntityName> names;
            std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> seen;
            for (const auto& bake : liveLighting) {
                auto entity = liveWorld->FindBySceneId(bake.entityId);
                while (entity) {
                    const auto id = liveWorld->GetSceneId(*entity);
                    if (!id || !seen.insert(*id).second)
                        break;
                    const auto parent = liveWorld->GetParent(*entity);
                    names.push_back(
                        {*id,
                         parent ? liveWorld->GetSceneId(*parent).value_or(core::SceneEntityId{})
                                : core::SceneEntityId{},
                         liveWorld->GetName(*entity)});
                    entity = parent;
                }
            }
            ResolveBakedLightingNames(activeScene, names, liveLighting);
            std::size_t i = 0;
            for (auto& asset : projection.assetStorage_)
                if (asset.bakedLighting && asset.bakedLighting->sourceScene == activeScene)
                    asset.bakedLighting = std::move(liveLighting[i++]);
        }
    }
    LabelBakedLighting(projection.assetStorage_);
    for (auto& asset : projection.assetStorage_) {
        if (!asset.bakedLighting)
            continue;
        asset.folderRelativePath =
            state.search.empty() && state.filter == asset_browser::Filter::All
                ? std::string{}
                : asset.displayLocation.substr(0, asset.displayLocation.size() -
                                                      asset.label.size() - 3);
        if (!asset.bakedLighting->diagnostic.empty()) {
            if (!asset.diagnostic.empty())
                asset.diagnostic += "; ";
            asset.diagnostic += asset.bakedLighting->diagnostic;
            if (asset.status.empty())
                asset.status = "Names unavailable";
        }
        if (asset.trashed)
            asset.status = "Trashed";
    }
    projection.RebuildModel();
    DUCT_TRY(asset_browser::ValidateModel(projection.model_));
    return Result<AssetBrowserProjection>::Ok(std::move(projection));
}

AssetBrowserProjection::AssetBrowserProjection(AssetBrowserProjection&& other) noexcept
    : folderStorage_(std::move(other.folderStorage_)),
      assetStorage_(std::move(other.assetStorage_)),
      currentFolderId_(std::move(other.currentFolderId_)),
      selectedAssetId_(std::move(other.selectedAssetId_)),
      selectedFolderId_(std::move(other.selectedFolderId_)), search_(std::move(other.search_)),
      viewMode_(other.viewMode_), filter_(other.filter_), sort_(other.sort_),
      thumbnailSize_(other.thumbnailSize_), canNavigateBack_(other.canNavigateBack_),
      canNavigateForward_(other.canNavigateForward_) {
    RebuildModel();
}
auto AssetBrowserProjection::operator=(AssetBrowserProjection&& other) noexcept
    -> AssetBrowserProjection& {
    if (this != &other) {
        folderStorage_ = std::move(other.folderStorage_);
        assetStorage_ = std::move(other.assetStorage_);
        currentFolderId_ = std::move(other.currentFolderId_);
        selectedAssetId_ = std::move(other.selectedAssetId_);
        selectedFolderId_ = std::move(other.selectedFolderId_);
        search_ = std::move(other.search_);
        viewMode_ = other.viewMode_;
        filter_ = other.filter_;
        sort_ = other.sort_;
        thumbnailSize_ = other.thumbnailSize_;
        canNavigateBack_ = other.canNavigateBack_;
        canNavigateForward_ = other.canNavigateForward_;
        RebuildModel();
    }
    return *this;
}

namespace {

[[nodiscard]] auto MakeAssetModel(const ProjectContentAsset& asset) -> asset_browser::AssetModel {
    return {.stableId = asset.stableId,
            .parentStableId = asset.parentStableId,
            .parentFolderId = asset.parentFolderId,
            .folderRelativePath = asset.folderRelativePath,
            .label = asset.label,
            .type = asset.type,
            .extension = asset.extension,
            .size = asset.size,
            .modified = asset.modified,
            .status = asset.status,
            .sourcePath = asset.sourcePath,
            .diagnostic = asset.diagnostic,
            .displayLocation = asset.displayLocation,
            .sceneOwnedName = asset.bakedLighting.has_value(),
            .childCount = asset.childCount,
            .expanded = asset.expanded,
            .sourceAvailable = asset.sourceAvailable,
            .trashed = asset.trashed,
            .dragPayload = asset.dragPayload,
            .icon = asset.icon,
            .preview = asset.preview};
}

} // namespace

void AssetBrowserProjection::RebuildModel() {
    folders_.clear();
    folders_.reserve(folderStorage_.size());
    for (const auto& folder : folderStorage_) {
        folders_.push_back({.stableId = folder.stableId,
                            .label = folder.label,
                            .parentIndex = folder.parentIndex,
                            .depth = folder.depth,
                            .expandable = folder.expandable,
                            .expanded = folder.expanded,
                            .contentFolder = folder.contentFolder});
    }
    assets_.clear();
    assets_.reserve(assetStorage_.size());
    for (const auto& asset : assetStorage_) {
        assets_.push_back(MakeAssetModel(asset));
    }
    model_ = {.folders = folders_,
              .assets = assets_,
              .currentFolderId = currentFolderId_,
              .selectedAssetId = selectedAssetId_,
              .selectedFolderId = selectedFolderId_,
              .search = search_,
              .viewMode = viewMode_,
              .filter = filter_,
              .sort = sort_,
              .thumbnailSize = thumbnailSize_,
              .canNavigateBack = canNavigateBack_,
              .canNavigateForward = canNavigateForward_};
}

auto AssetBrowserProjection::Model() const noexcept -> const asset_browser::Model& {
    return model_;
}
auto AssetBrowserProjection::Capabilities() const noexcept -> asset_browser::Capabilities {
    const auto current =
        std::ranges::find(folders_, currentFolderId_, &asset_browser::FolderModel::stableId);
    const bool inContent = current != folders_.end() && current->contentFolder;
    const auto* selected = asset_browser::FindAsset(model_, selectedAssetId_);
    const bool hasSelection = selected != nullptr;
    const bool registeredPresent = hasSelection && selected->sourceAvailable && !selected->trashed;
    const bool selectedTrashed = hasSelection && selected->trashed;
    const bool importableSource = hasSelection && IsImportableForeignSource(selected->extension);
    return {.refresh = true,
            .reimport = registeredPresent && importableSource,
            .moveAssets = registeredPresent,
            .trashAssets = hasSelection ? registeredPresent : inContent,
            .restoreAssets = selectedTrashed,
            .importAssets = inContent,
            .createFolder = inContent,
            .beginRename = asset_browser::BeginRenameEnabled(model_),
            .completeRename = false};
}

auto OverlayAssetBrowserSessionCapabilities(asset_browser::Capabilities catalog, bool sessionIdle,
                                            bool canImport, bool nameEditActive) noexcept
    -> asset_browser::Capabilities {
    catalog.refresh = catalog.refresh && sessionIdle;
    catalog.importAssets = catalog.importAssets && canImport;
    const bool canStartEdit = sessionIdle && !nameEditActive;
    catalog.beginRename = catalog.beginRename && canStartEdit;
    catalog.createFolder = catalog.createFolder && canStartEdit;
    catalog.completeRename = sessionIdle && nameEditActive;
    catalog.reimport = catalog.reimport && sessionIdle;
    catalog.moveAssets = catalog.moveAssets && sessionIdle;
    catalog.trashAssets = catalog.trashAssets && sessionIdle;
    catalog.restoreAssets = catalog.restoreAssets && sessionIdle;
    return catalog;
}
auto AssetBrowserProjection::HasFolder(std::string_view stableId) const noexcept -> bool {
    return std::ranges::any_of(
        folders_, [stableId](const auto& folder) { return folder.stableId == stableId; });
}
auto AssetBrowserProjection::HasAsset(std::string_view stableId) const noexcept -> bool {
    const auto* asset = asset_browser::FindAsset(model_, stableId);
    return asset != nullptr && asset_browser::AssetIsSelectable(
                                   asset->trashed, asset->parentFolderId, currentFolderId_);
}
auto AssetBrowserProjection::FolderExpandable(std::string_view stableId) const -> Result<bool> {
    const auto folder =
        std::ranges::find(folders_, stableId, &asset_browser::FolderModel::stableId);
    if (folder == folders_.end()) {
        return Result<bool>::Err(ErrorCode::FileNotFound, "Asset Browser folder does not exist",
                                 ErrorSubsystem::Editor);
    }
    return Result<bool>::Ok(folder->expandable);
}

} // namespace duct::editor
