#include "editor_asset_browser_projector.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/path_codec.h"
#include "engine/resource/resource_file_extensions.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto FolderId(std::string_view relativePath) -> std::string {
    return relativePath.empty()
               ? std::string(kEditorProjectContentRootId)
               : std::string(kEditorProjectContentRootId) + std::string(relativePath);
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
    EditorAssetBrowserPreviewKind preview = EditorAssetBrowserPreviewKind::Generic;
};

[[nodiscard]] auto Classify(std::string extension) -> ClassifiedAsset {
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    if (extension == duct::resource::kMeshFileExtension) {
        return {.type = "Static Mesh",
                .icon = ui_theme::EditorIconRole::EditorMesh,
                .preview = EditorAssetBrowserPreviewKind::Mesh};
    }
    if (extension == duct::resource::kMaterialFileExtension) {
        return {.type = "Material",
                .icon = ui_theme::EditorIconRole::EditorMaterialTool,
                .preview = EditorAssetBrowserPreviewKind::Material};
    }
    if (extension == duct::resource::kTextureFileExtension ||
        extension == duct::resource::kEnvironmentFileExtension || extension == ".png" ||
        extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".hdr") {
        return {.type = "Texture",
                .icon = ui_theme::EditorIconRole::EditorAssetBrowser,
                .preview = EditorAssetBrowserPreviewKind::Texture};
    }
    if (extension == ".ductscene") {
        return {.type = "Scene",
                .icon = ui_theme::EditorIconRole::EditorScene,
                .preview = EditorAssetBrowserPreviewKind::Generic};
    }
    return {};
}

} // namespace

namespace {

[[nodiscard]] auto IsFiniteNonNegative(float value) noexcept -> bool {
    return std::isfinite(value) && value >= 0.0F;
}

} // namespace

auto EditorAssetBrowserCatalog::FromCatalog(const asset_database::ProjectAssetCatalog& source,
                                            std::span<const core::AssetId> reloadRequired,
                                            core::ProjectId projectId, std::uint64_t sessionEpoch)
    -> Result<EditorAssetBrowserCatalog> {
    EditorAssetBrowserCatalog catalog;
    std::unordered_map<std::string, std::size_t> folderIndices;
    for (const auto& path : source.folders) {
        DUCT_TRY_ASSIGN(auto nativePath, io::PathFromUtf8(path));
        DUCT_TRY_ASSIGN(auto parent, io::PathToGenericUtf8(nativePath.parent_path()));
        DUCT_TRY_ASSIGN(auto label, io::PathToUtf8(nativePath.filename()));
        const auto index = catalog.folders_.size();
        if ((!path.empty() && !folderIndices.contains(parent)) || folderIndices.contains(path)) {
            return Result<EditorAssetBrowserCatalog>::Err(
                ErrorCode::InvalidData,
                "Asset catalog folders must have unique paths and precede their children",
                ErrorSubsystem::Editor);
        }
        const auto parentIndex =
            path.empty() ? kEditorAssetBrowserNoFolder : folderIndices.at(parent);
        catalog.folders_.push_back(
            {.stableId = FolderId(path),
             .label = path.empty() ? "Content" : std::move(label),
             .relativePath = path,
             .parentIndex = parentIndex,
             .depth = path.empty() ? 0 : catalog.folders_[parentIndex].depth + 1});
        folderIndices.emplace(path, index);
        if (parentIndex != kEditorAssetBrowserNoFolder) {
            catalog.folders_[parentIndex].expandable = true;
        }
    }
    if (!folderIndices.contains("")) {
        return Result<EditorAssetBrowserCatalog>::Err(ErrorCode::InvalidData,
                                                      "Asset catalog requires its Content root",
                                                      ErrorSubsystem::Editor);
    }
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
        DUCT_TRY_ASSIGN(auto label, io::PathToUtf8(relative.filename()));
        DUCT_TRY_ASSIGN(auto extension, io::PathToUtf8(relative.extension()));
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
        if (!asset.subassetKey.empty()) {
            label += " / " + asset.subassetKey;
        }
        // Untracked/conflicting rows use scoped locators only for presentation selection.
        const auto key =
            asset.identity == asset_database::AssetIdentityState::Valid && asset.assetId
                ? "asset:" + core::FormatGuid(*asset.assetId)
                : "source:" + std::to_string(asset.sourcePath.size()) + ":" + asset.sourcePath +
                      ":" + asset.subassetKey;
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
            appendState("Untracked");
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
        switch (asset.presence) {
        case AssetSourcePresence::Trashed:
            appendState("Trashed");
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
            appendState("Artifact unknown");
            break;
        case AssetArtifactState::Unrecorded:
            if (asset.identity == AssetIdentityState::Valid)
                appendState("Not imported");
            break;
        case AssetArtifactState::Recorded:
            appendState("Artifact recorded");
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
            std::ranges::find(reloadRequired, *asset.assetId) != reloadRequired.end())
            appendState("ReloadRequired");
        catalog.assets_.push_back(
            {.stableId = key,
             .parentFolderId = FolderId(folder),
             .label = std::move(label),
             .type = classified.type,
             .extension = extension.empty() ? "(none)" : extension,
             .size = asset.sizeBytes ? FormatSize(*asset.sizeBytes) : "",
             .modified = asset.modified ? FormatModified(*asset.modified) : "",
             .status = std::move(status),
             .sourcePath = asset.sourcePath,
             .diagnostic = asset.diagnostic,
             .sourceAvailable = asset.identity == AssetIdentityState::Valid &&
                                asset.presence == AssetSourcePresence::Present,
             .trashed = asset.presence == AssetSourcePresence::Trashed,
             .dragPayload =
                 !projectId.IsNull() && sessionEpoch != 0 && asset.assetId &&
                         asset.identity == AssetIdentityState::Valid &&
                         asset.presence == AssetSourcePresence::Present &&
                         asset.artifactState == AssetArtifactState::Recorded && asset.artifact &&
                         asset.artifact->kind == resource::ManifestAssetKind::Mesh &&
                         (asset.inputState == AssetInputState::Current ||
                          asset.inputState == AssetInputState::Unknown) &&
                         std::ranges::find(reloadRequired, *asset.assetId) == reloadRequired.end()
                     ? std::optional{EditorAssetDragPayload{projectId, sessionEpoch,
                                                            *asset.assetId}}
                     : std::nullopt,
             .icon = classified.icon,
             .preview = classified.preview});
    }
    return Result<EditorAssetBrowserCatalog>::Ok(std::move(catalog));
}

void ReconcileEditorAssetBrowserState(const EditorAssetBrowserCatalog& catalog,
                                      EditorAssetBrowserProductState& state) {
    const auto hasFolder = [&](const std::string& id) {
        return std::ranges::any_of(catalog.Folders(),
                                   [&](const auto& folder) { return folder.stableId == id; });
    };
    while (!hasFolder(state.currentFolderId) &&
           state.currentFolderId != kEditorProjectContentRootId) {
        const auto slash = state.currentFolderId.find_last_of('/');
        state.currentFolderId = slash < kEditorProjectContentRootId.size()
                                    ? std::string(kEditorProjectContentRootId)
                                    : state.currentFolderId.substr(0, slash);
    }
    // Preserve the selected registered identity even when its source moved between folders.
    const auto selected = std::ranges::find(catalog.Assets(), state.selectedAssetId,
                                            &EditorProjectContentAsset::stableId);
    if (selected == catalog.Assets().end()) {
        state.selectedAssetId.clear();
    } else {
        state.currentFolderId = selected->parentFolderId;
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
    state.surface.contentScroll = 0.0F;
    state.surface.sourceScroll = 0.0F;
    state.surface.openMenu = EditorAssetBrowserMenu::None;
}

auto EditorAssetBrowserCatalog::Folders() const noexcept
    -> const std::vector<EditorProjectContentFolder>& {
    return folders_;
}
auto EditorAssetBrowserCatalog::Assets() const noexcept
    -> const std::vector<EditorProjectContentAsset>& {
    return assets_;
}

auto ValidateEditorAssetBrowserProductState(const EditorAssetBrowserCatalog& catalog,
                                            const EditorAssetBrowserProductState& state)
    -> Result<void> {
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
            static_cast<std::size_t>(EditorAssetBrowserMenu::Filter)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset Browser product state is inconsistent with its catalog",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& id : state.collapsedFolderIds) {
        const auto folder =
            std::ranges::find(catalog.Folders(), id, &EditorProjectContentFolder::stableId);
        if (folder == catalog.Folders().end() || !folder->expandable) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset Browser collapsed folder is not expandable",
                                     ErrorSubsystem::Editor);
        }
    }
    if (!state.selectedAssetId.empty() &&
        !std::ranges::any_of(catalog.Assets(), [&](const auto& asset) {
            return asset.stableId == state.selectedAssetId &&
                   asset.parentFolderId == state.currentFolderId;
        })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset Browser selection is outside the current folder",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto EditorAssetBrowserProjection::Project(const EditorAssetBrowserCatalog& catalog,
                                           const EditorAssetBrowserProductState& state)
    -> Result<EditorAssetBrowserProjection> {
    DUCT_TRY(ValidateEditorAssetBrowserProductState(catalog, state));
    EditorAssetBrowserProjection projection;
    projection.currentFolderId_ = state.currentFolderId;
    projection.selectedAssetId_ = state.selectedAssetId;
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
    for (const auto& asset : catalog.Assets()) {
        if (asset.parentFolderId != state.currentFolderId) {
            continue;
        }
        projection.assetStorage_.push_back(asset);
    }
    projection.RebuildModel();
    DUCT_TRY(ValidateEditorAssetBrowserModel(projection.model_));
    return Result<EditorAssetBrowserProjection>::Ok(std::move(projection));
}

EditorAssetBrowserProjection::EditorAssetBrowserProjection(
    EditorAssetBrowserProjection&& other) noexcept
    : folderStorage_(std::move(other.folderStorage_)),
      assetStorage_(std::move(other.assetStorage_)),
      currentFolderId_(std::move(other.currentFolderId_)),
      selectedAssetId_(std::move(other.selectedAssetId_)), search_(std::move(other.search_)),
      viewMode_(other.viewMode_), filter_(other.filter_), sort_(other.sort_),
      thumbnailSize_(other.thumbnailSize_), canNavigateBack_(other.canNavigateBack_),
      canNavigateForward_(other.canNavigateForward_) {
    RebuildModel();
}
auto EditorAssetBrowserProjection::operator=(EditorAssetBrowserProjection&& other) noexcept
    -> EditorAssetBrowserProjection& {
    if (this != &other) {
        folderStorage_ = std::move(other.folderStorage_);
        assetStorage_ = std::move(other.assetStorage_);
        currentFolderId_ = std::move(other.currentFolderId_);
        selectedAssetId_ = std::move(other.selectedAssetId_);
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

void EditorAssetBrowserProjection::RebuildModel() {
    folders_.clear();
    folders_.reserve(folderStorage_.size());
    for (const auto& folder : folderStorage_) {
        folders_.push_back({.stableId = folder.stableId,
                            .label = folder.label,
                            .parentIndex = folder.parentIndex,
                            .depth = folder.depth,
                            .expandable = folder.expandable,
                            .expanded = folder.expanded});
    }
    assets_.clear();
    assets_.reserve(assetStorage_.size());
    for (const auto& asset : assetStorage_) {
        assets_.push_back({.stableId = asset.stableId,
                           .label = asset.label,
                           .type = asset.type,
                           .extension = asset.extension,
                           .size = asset.size,
                           .modified = asset.modified,
                           .status = asset.status,
                           .sourcePath = asset.sourcePath,
                           .diagnostic = asset.diagnostic,
                           .sourceAvailable = asset.sourceAvailable,
                           .trashed = asset.trashed,
                           .dragPayload = asset.dragPayload,
                           .icon = asset.icon,
                           .preview = asset.preview});
    }
    model_ = {.folders = folders_,
              .assets = assets_,
              .currentFolderId = currentFolderId_,
              .selectedAssetId = selectedAssetId_,
              .search = search_,
              .viewMode = viewMode_,
              .filter = filter_,
              .sort = sort_,
              .thumbnailSize = thumbnailSize_,
              .canNavigateBack = canNavigateBack_,
              .canNavigateForward = canNavigateForward_};
}

auto EditorAssetBrowserProjection::Model() const noexcept -> const EditorAssetBrowserModel& {
    return model_;
}
auto EditorAssetBrowserProjection::Capabilities() const noexcept -> EditorAssetBrowserCapabilities {
    return {.refresh = true,
            .importAssets = false,
            .createFolder = false,
            .createMaterial = false,
            .createPrefab = false};
}
auto EditorAssetBrowserProjection::HasFolder(std::string_view stableId) const noexcept -> bool {
    return std::ranges::any_of(
        folders_, [stableId](const auto& folder) { return folder.stableId == stableId; });
}
auto EditorAssetBrowserProjection::HasCurrentFolderAsset(std::string_view stableId) const noexcept
    -> bool {
    return std::ranges::any_of(
        assets_, [stableId](const auto& asset) { return asset.stableId == stableId; });
}
auto EditorAssetBrowserProjection::FolderExpandable(std::string_view stableId) const
    -> Result<bool> {
    const auto folder =
        std::ranges::find(folders_, stableId, &EditorAssetBrowserFolderModel::stableId);
    if (folder == folders_.end()) {
        return Result<bool>::Err(ErrorCode::FileNotFound, "Asset Browser folder does not exist",
                                 ErrorSubsystem::Editor);
    }
    return Result<bool>::Ok(folder->expandable);
}

} // namespace duct::editor
