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
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto FolderId(std::string_view relativePath) -> std::string {
    return relativePath.empty()
               ? std::string(kEditorProjectContentRootId)
               : std::string(kEditorProjectContentRootId) + std::string(relativePath);
}

[[nodiscard]] auto AssetId(std::string_view relativePath) -> std::string {
    return std::string(kEditorProjectContentRootId) + std::string(relativePath);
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

struct ScanEntry {
    std::filesystem::path path{};
    std::string label{};
    bool directory = false;
};

[[nodiscard]] auto ReadDirectory(const std::filesystem::path& directory)
    -> Result<std::vector<ScanEntry>> {
    std::error_code error;
    std::filesystem::directory_iterator iterator(
        directory, std::filesystem::directory_options::skip_permission_denied, error);
    if (error) {
        return Result<std::vector<ScanEntry>>::Err(ErrorCode::PermissionDenied,
                                                   "Cannot enumerate project Content directory: " +
                                                       error.message(),
                                                   ErrorSubsystem::Editor);
    }

    std::vector<ScanEntry> entries;
    for (const auto& entry : iterator) {
        const auto status = entry.symlink_status(error);
        if (error) {
            return Result<std::vector<ScanEntry>>::Err(
                ErrorCode::FileCorrupted,
                "Cannot inspect project Content entry: " + error.message(), ErrorSubsystem::Editor);
        }
        if (std::filesystem::is_symlink(status) ||
            (!std::filesystem::is_directory(status) && !std::filesystem::is_regular_file(status))) {
            continue;
        }
        DUCT_TRY_ASSIGN(auto label, io::PathToUtf8(entry.path().filename()));
        entries.push_back({.path = entry.path(),
                           .label = std::move(label),
                           .directory = std::filesystem::is_directory(status)});
    }
    std::ranges::sort(entries, [](const ScanEntry& left, const ScanEntry& right) {
        if (left.directory != right.directory) {
            return left.directory > right.directory;
        }
        return left.label < right.label;
    });
    return Result<std::vector<ScanEntry>>::Ok(std::move(entries));
}

} // namespace

auto EditorProjectContentCatalog::ScanFolder(EditorProjectContentCatalog& catalog,
                                             const std::filesystem::path& contentRoot,
                                             const std::filesystem::path& directory,
                                             std::size_t folderIndex) -> Result<void> {
    DUCT_TRY_ASSIGN(auto entries, ReadDirectory(directory));
    for (const auto& entry : entries) {
        std::error_code relativeError;
        const auto relative = std::filesystem::relative(entry.path, contentRoot, relativeError);
        if (relativeError) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Cannot resolve project Content relative path: " +
                                         relativeError.message(),
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto relativePath, io::PathToGenericUtf8(relative));
        if (entry.directory) {
            const std::size_t childIndex = catalog.folders_.size();
            catalog.folders_.push_back({.stableId = FolderId(relativePath),
                                        .label = entry.label,
                                        .relativePath = relativePath,
                                        .parentIndex = folderIndex,
                                        .depth = catalog.folders_[folderIndex].depth + 1});
            DUCT_TRY(EditorProjectContentCatalog::ScanFolder(catalog, contentRoot, entry.path,
                                                             childIndex));
            catalog.folders_[childIndex].expandable =
                std::ranges::any_of(catalog.folders_, [childIndex](const auto& folder) {
                    return folder.parentIndex == childIndex;
                });
            continue;
        }

        std::error_code error;
        const auto bytes = std::filesystem::file_size(entry.path, error);
        if (error) {
            return Result<void>::Err(ErrorCode::FileCorrupted,
                                     "Cannot read project asset size: " + error.message(),
                                     ErrorSubsystem::Editor);
        }
        const auto modified = std::filesystem::last_write_time(entry.path, error);
        if (error) {
            return Result<void>::Err(ErrorCode::FileCorrupted,
                                     "Cannot read project asset timestamp: " + error.message(),
                                     ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto extension, io::PathToUtf8(entry.path.extension()));
        const auto classified = Classify(extension);
        catalog.assets_.push_back({.stableId = AssetId(relativePath),
                                   .parentFolderId = catalog.folders_[folderIndex].stableId,
                                   .label = entry.label,
                                   .type = classified.type,
                                   .extension = extension.empty() ? "(none)" : extension,
                                   .size = FormatSize(bytes),
                                   .modified = FormatModified(modified),
                                   .icon = classified.icon,
                                   .preview = classified.preview});
    }
    return Result<void>::Ok();
}

namespace {

[[nodiscard]] auto IsFiniteNonNegative(float value) noexcept -> bool {
    return std::isfinite(value) && value >= 0.0F;
}

} // namespace

auto EditorProjectContentCatalog::Scan(const config::Project& project)
    -> Result<EditorProjectContentCatalog> {
    std::error_code error;
    if (project.contentRoot.empty() || !std::filesystem::exists(project.contentRoot, error) ||
        error || !std::filesystem::is_directory(project.contentRoot, error) || error) {
        return Result<EditorProjectContentCatalog>::Err(
            ErrorCode::FileNotFound, "Asset Browser requires the project's real Content directory",
            ErrorSubsystem::Editor);
    }

    EditorProjectContentCatalog catalog;
    catalog.contentRoot_ = std::filesystem::weakly_canonical(project.contentRoot, error);
    if (error) {
        return Result<EditorProjectContentCatalog>::Err(
            ErrorCode::InvalidPath, "Cannot resolve project Content directory: " + error.message(),
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto rootLabel, io::PathToUtf8(catalog.contentRoot_.filename()));
    catalog.folders_.push_back({.stableId = std::string(kEditorProjectContentRootId),
                                .label = rootLabel.empty() ? "Content" : std::move(rootLabel),
                                .relativePath = {},
                                .parentIndex = kEditorAssetBrowserNoFolder,
                                .depth = 0});
    DUCT_TRY(EditorProjectContentCatalog::ScanFolder(catalog, catalog.contentRoot_,
                                                     catalog.contentRoot_, 0));
    catalog.folders_[0].expandable = catalog.folders_.size() > 1;
    return Result<EditorProjectContentCatalog>::Ok(std::move(catalog));
}

auto EditorProjectContentCatalog::ContentRoot() const noexcept -> const std::filesystem::path& {
    return contentRoot_;
}
auto EditorProjectContentCatalog::Folders() const noexcept
    -> const std::vector<EditorProjectContentFolder>& {
    return folders_;
}
auto EditorProjectContentCatalog::Assets() const noexcept
    -> const std::vector<EditorProjectContentAsset>& {
    return assets_;
}

auto ValidateEditorAssetBrowserProductState(const EditorProjectContentCatalog& catalog,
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

auto EditorAssetBrowserProjection::Project(const EditorProjectContentCatalog& catalog,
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
    return {.importAssets = false,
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
