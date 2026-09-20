#include "editor_asset_browser_projector.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/guid.h"
#include "engine/core/io/path_codec.h"
#include "engine/resource/resource_file_extensions.h"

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
                .icon = ui_theme::EditorIconRole::EditorMaterialTool,
                .preview = asset_browser::PreviewKind::Material};
    }
    if (extension == duct::resource::kTextureFileExtension ||
        extension == duct::resource::kEnvironmentFileExtension || extension == ".png" ||
        extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".hdr") {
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
                .icon = ui_theme::EditorIconRole::EditorScene,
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
        return asset.objectName;
    }
    return HumanizeSubassetKey(asset.subassetKey);
}

[[nodiscard]] auto IsImportableForeignSource(std::string_view extension) -> bool {
    return extension == ".glb" || extension == ".gltf";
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

} // namespace

auto FolderIsCurrentOrDescendant(std::string_view folderId, std::string_view currentFolderId)
    -> bool {
    if (folderId == currentFolderId) {
        return true;
    }
    const auto prefix = currentFolderId.ends_with('/') ? std::string(currentFolderId)
                                                       : std::string(currentFolderId) + "/";
    return folderId.starts_with(prefix);
}

namespace {

[[nodiscard]] auto IsFiniteNonNegative(float value) noexcept -> bool {
    return std::isfinite(value) && value >= 0.0F;
}

} // namespace

auto AssetBrowserCatalog::FromCatalog(const asset_database::Catalog& source,
                                      std::span<const core::AssetId> reloadRequired,
                                      core::ProjectId projectId, std::uint64_t sessionEpoch)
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
            switch (asset.artifact->kind) {
            case resource::ManifestAssetKind::Mesh:
                classified = Classify(".ductmesh");
                break;
            case resource::ManifestAssetKind::Material:
                classified = Classify(".ductmat");
                break;
            case resource::ManifestAssetKind::Unknown:
                break;
            default:
                classified = Classify(".png");
                break;
            }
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
        if (asset.assetId &&
            std::ranges::find(reloadRequired, *asset.assetId) != reloadRequired.end()) {
            appendState("ReloadRequired");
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
                         asset.artifact->kind == resource::ManifestAssetKind::Mesh &&
                         asset.subassetKey.empty() &&
                         (asset.inputState == AssetInputState::Current ||
                          asset.inputState == AssetInputState::Unknown) &&
                         std::ranges::find(reloadRequired, *asset.assetId) == reloadRequired.end()
                     ? std::optional{AssetDragPayload{projectId, sessionEpoch, *asset.assetId}}
                     : std::nullopt,
             .icon = classified.icon,
             .preview = classified.preview});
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
    return Result<AssetBrowserCatalog>::Ok(std::move(catalog));
}

void ReconcileAssetBrowserState(const AssetBrowserCatalog& catalog,
                                AssetBrowserProductState& state) {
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
    } else if (selected->parentFolderId != state.currentFolderId) {
        const bool idle = state.filter == asset_browser::Filter::All && state.search.empty();
        if (idle || !FolderIsCurrentOrDescendant(selected->parentFolderId, state.currentFolderId)) {
            state.currentFolderId = selected->parentFolderId;
        }
    }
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
    state.surface.contentScroll = 0.0F;
    state.surface.sourceScroll = 0.0F;
    state.surface.openMenu = asset_browser::Menu::None;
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
        static_cast<std::size_t>(state.surface.openMenu) >
            static_cast<std::size_t>(asset_browser::Menu::Filter)) {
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
    if (!state.selectedAssetId.empty() &&
        !std::ranges::any_of(catalog.Assets(), [&](const auto& asset) {
            return asset.stableId == state.selectedAssetId &&
                   FolderIsCurrentOrDescendant(asset.parentFolderId, state.currentFolderId);
        })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset Browser selection is outside the current folder",
                                 ErrorSubsystem::Editor);
    }
    if (!state.selectedFolderId.empty() && !hasFolder(state.selectedFolderId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset Browser folder selection is missing from the catalog",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto AssetBrowserProjection::Project(const AssetBrowserCatalog& catalog,
                                     const AssetBrowserProductState& state)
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
    projection.treeAssetStorage_.reserve(catalog.Assets().size());
    for (const auto& asset : catalog.Assets()) {
        if (asset.trashed) {
            continue;
        }
        auto treeAsset = asset;
        treeAsset.expanded =
            asset.childCount > 0 && state.expandedAssetIds.contains(asset.stableId);
        projection.treeAssetStorage_.push_back(std::move(treeAsset));
    }
    for (const auto& asset : catalog.Assets()) {
        if (!FolderIsCurrentOrDescendant(asset.parentFolderId, state.currentFolderId)) {
            continue;
        }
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
    projection.RebuildModel();
    DUCT_TRY(asset_browser::ValidateModel(projection.model_));
    return Result<AssetBrowserProjection>::Ok(std::move(projection));
}

AssetBrowserProjection::AssetBrowserProjection(AssetBrowserProjection&& other) noexcept
    : folderStorage_(std::move(other.folderStorage_)),
      assetStorage_(std::move(other.assetStorage_)),
      treeAssetStorage_(std::move(other.treeAssetStorage_)),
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
        treeAssetStorage_ = std::move(other.treeAssetStorage_);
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
    for (const auto& asset : assetStorage_)
        assets_.push_back(MakeAssetModel(asset));
    treeAssets_.clear();
    treeAssets_.reserve(treeAssetStorage_.size());
    for (const auto& asset : treeAssetStorage_)
        treeAssets_.push_back(MakeAssetModel(asset));
    model_ = {.folders = folders_,
              .assets = assets_,
              .treeAssets = treeAssets_,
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
    const auto selectedInContent =
        std::ranges::find(assets_, selectedAssetId_, &asset_browser::AssetModel::stableId);
    const auto selectedInTree =
        std::ranges::find(treeAssets_, selectedAssetId_, &asset_browser::AssetModel::stableId);
    const asset_browser::AssetModel* selected =
        selectedInContent != assets_.end() ? &*selectedInContent : nullptr;
    if (selected == nullptr && selectedInTree != treeAssets_.end())
        selected = &*selectedInTree;
    const bool hasSelection = !selectedAssetId_.empty() && selected != nullptr;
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
            .createMaterial = false,
            .createPrefab = false,
            .beginRename = inContent,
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
    catalog.createMaterial = false;
    catalog.createPrefab = false;
    return catalog;
}
auto AssetBrowserProjection::HasFolder(std::string_view stableId) const noexcept -> bool {
    return std::ranges::any_of(
        folders_, [stableId](const auto& folder) { return folder.stableId == stableId; });
}
auto AssetBrowserProjection::HasAsset(std::string_view stableId) const noexcept -> bool {
    const auto matches = [stableId](const auto& asset) { return asset.stableId == stableId; };
    return std::ranges::any_of(assets_, matches) || std::ranges::any_of(treeAssets_, matches);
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
