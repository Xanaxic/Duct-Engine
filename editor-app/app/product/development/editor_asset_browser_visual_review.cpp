#include "editor_asset_browser_visual_review.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <ranges>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace duct::editor {

namespace {

constexpr std::size_t kReviewFolderCount = 32;
constexpr std::size_t kReviewRootAssetCount = 64;
constexpr std::size_t kReviewNestedAssetCount = 4;
constexpr std::size_t kMaximumSearchLength = 1024;
constexpr std::string_view kReviewRootFolderId = "content:/";

[[nodiscard]] auto IsValidFilter(EditorAssetBrowserFilter value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserFilter::Texture);
}

[[nodiscard]] auto IsValidSort(EditorAssetBrowserSort value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserSort::Type);
}

[[nodiscard]] auto IsValidView(EditorAssetBrowserViewMode value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserViewMode::List);
}

[[nodiscard]] auto IsValidThumbnail(EditorAssetBrowserThumbnailSize value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserThumbnailSize::Large);
}

[[nodiscard]] auto IsValidMenu(EditorAssetBrowserMenu value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(EditorAssetBrowserMenu::Filter);
}

[[nodiscard]] auto InvalidIntent(std::string message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

} // namespace

auto EditorAssetBrowserVisualReview::Create() -> Result<EditorAssetBrowserVisualReview> {
    EditorAssetBrowserVisualReview review;
    review.folderStorage_.reserve(kReviewFolderCount + 1);
    review.folderStorage_.push_back({.stableId = std::string(kReviewRootFolderId),
                                     .label = "Review Content",
                                     .parentIndex = kEditorAssetBrowserNoFolder,
                                     .depth = 0,
                                     .expandable = true});
    for (std::size_t index = 0; index < kReviewFolderCount; ++index) {
        const auto number = std::to_string(index + 1);
        review.folderStorage_.push_back({.stableId = "content:/ReviewFolder-" + number,
                                         .label = "Review Folder " + number,
                                         .parentIndex = 0,
                                         .depth = 1,
                                         .expandable = false});
    }

    review.assetStorage_.reserve(kReviewRootAssetCount +
                                 kReviewFolderCount * kReviewNestedAssetCount);
    for (std::size_t index = 0; index < kReviewRootAssetCount; ++index) {
        const auto number = std::to_string(index + 1);
        review.assetStorage_.push_back({.stableId = "content:/ReviewAsset-" + number + ".ductmesh",
                                        .parentFolderId = std::string(kReviewRootFolderId),
                                        .label = "Review Asset " + number,
                                        .type = "Static Mesh",
                                        .extension = ".ductmesh",
                                        .size = "1 MB",
                                        .modified = "Visual Review",
                                        .icon = ui_theme::EditorIconRole::EditorMesh,
                                        .preview = EditorAssetBrowserPreviewKind::Mesh});
    }
    for (std::size_t folder = 0; folder < kReviewFolderCount; ++folder) {
        const auto folderNumber = std::to_string(folder + 1);
        const auto folderId = "content:/ReviewFolder-" + folderNumber;
        for (std::size_t asset = 0; asset < kReviewNestedAssetCount; ++asset) {
            const auto assetNumber = std::to_string(asset + 1);
            review.assetStorage_.push_back(
                {.stableId = folderId + "/NestedAsset-" + assetNumber + ".ductmat",
                 .parentFolderId = folderId,
                 .label = "Nested Asset " + assetNumber,
                 .type = "Material",
                 .extension = ".ductmat",
                 .size = "256 KB",
                 .modified = "Visual Review",
                 .icon = ui_theme::EditorIconRole::EditorMaterialTool,
                 .preview = EditorAssetBrowserPreviewKind::Material});
        }
    }

    review.state_.currentFolderId = std::string(kReviewRootFolderId);
    review.state_.history = {review.state_.currentFolderId};
    review.state_.historyIndex = 0;
    review.state_.viewMode = EditorAssetBrowserViewMode::List;
    review.state_.thumbnailSize = EditorAssetBrowserThumbnailSize::Medium;
    review.state_.surface = {.preferredSourcesWidth = 232.0F,
                             .sourceScroll = 0.0F,
                             .contentScroll = 0.0F,
                             .sourcesOpen = true,
                             .openMenu = EditorAssetBrowserMenu::None};
    review.RebuildModel();
    DUCT_TRY(ValidateEditorAssetBrowserModel(review.model_));
    return Result<EditorAssetBrowserVisualReview>::Ok(std::move(review));
}

EditorAssetBrowserVisualReview::EditorAssetBrowserVisualReview(
    const EditorAssetBrowserVisualReview& other)
    : state_(other.state_), folderStorage_(other.folderStorage_),
      assetStorage_(other.assetStorage_) {
    RebuildModel();
}

auto EditorAssetBrowserVisualReview::operator=(const EditorAssetBrowserVisualReview& other)
    -> EditorAssetBrowserVisualReview& {
    if (this != &other) {
        state_ = other.state_;
        folderStorage_ = other.folderStorage_;
        assetStorage_ = other.assetStorage_;
        RebuildModel();
    }
    return *this;
}

EditorAssetBrowserVisualReview::EditorAssetBrowserVisualReview(
    EditorAssetBrowserVisualReview&& other) noexcept
    : state_(std::move(other.state_)), folderStorage_(std::move(other.folderStorage_)),
      assetStorage_(std::move(other.assetStorage_)) {
    RebuildModel();
}

auto EditorAssetBrowserVisualReview::operator=(EditorAssetBrowserVisualReview&& other) noexcept
    -> EditorAssetBrowserVisualReview& {
    if (this != &other) {
        state_ = std::move(other.state_);
        folderStorage_ = std::move(other.folderStorage_);
        assetStorage_ = std::move(other.assetStorage_);
        RebuildModel();
    }
    return *this;
}

auto EditorAssetBrowserVisualReview::Model() const noexcept -> const EditorAssetBrowserModel& {
    return model_;
}

auto EditorAssetBrowserVisualReview::UiState() const noexcept -> const EditorAssetBrowserUiState& {
    return state_.surface;
}

auto EditorAssetBrowserVisualReview::Capabilities() const noexcept
    -> EditorAssetBrowserCapabilities {
    return {.importAssets = false,
            .createFolder = false,
            .createMaterial = false,
            .createPrefab = false,
            .beginFolderRename = false,
            .completeFolderRename = false};
}

auto EditorAssetBrowserVisualReview::HasFolder(std::string_view stableId) const noexcept -> bool {
    return std::ranges::any_of(
        folderStorage_, [stableId](const auto& folder) { return folder.stableId == stableId; });
}

auto EditorAssetBrowserVisualReview::FolderExpandable(std::string_view stableId) const noexcept
    -> bool {
    const auto found = std::ranges::find(folderStorage_, stableId, &FolderRecord::stableId);
    return found != folderStorage_.end() && found->expandable;
}

auto EditorAssetBrowserVisualReview::HasCurrentFolderAsset(std::string_view stableId) const noexcept
    -> bool {
    return std::ranges::any_of(assetStorage_, [&](const auto& asset) {
        return asset.stableId == stableId &&
               (asset.parentFolderId == state_.currentFolderId ||
                asset.parentFolderId.starts_with(state_.currentFolderId ==
                                                         kEditorProjectContentRootId
                                                     ? std::string(kEditorProjectContentRootId)
                                                     : state_.currentFolderId + "/"));
    });
}

auto EditorAssetBrowserVisualReview::Apply(std::span<const EditorAssetBrowserIntent> intents)
    -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyOne(intent));
    }
    next.RebuildModel();
    DUCT_TRY(ValidateEditorAssetBrowserModel(next.model_));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto EditorAssetBrowserVisualReview::ApplyOne(const EditorAssetBrowserIntent& intent)
    -> Result<void> {
    return std::visit(
        [this](const auto& value) -> Result<void> {
            using Intent = std::decay_t<decltype(value)>;
            auto outcome = Result<void>::Ok();
            if constexpr (std::is_same_v<Intent, EditorNavigateAssetBrowserBackIntent>) {
                if (state_.historyIndex == 0) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Asset Browser visual review cannot navigate back",
                                             ErrorSubsystem::Editor);
                }
                --state_.historyIndex;
                state_.currentFolderId = state_.history[state_.historyIndex];
                state_.selectedAssetId.clear();
                state_.selectedFolderId = state_.currentFolderId;
                state_.surface.contentScroll = 0.0F;
            } else if constexpr (std::is_same_v<Intent, EditorNavigateAssetBrowserForwardIntent>) {
                if (state_.historyIndex + 1 >= state_.history.size()) {
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Asset Browser visual review cannot navigate forward",
                                             ErrorSubsystem::Editor);
                }
                ++state_.historyIndex;
                state_.currentFolderId = state_.history[state_.historyIndex];
                state_.selectedAssetId.clear();
                state_.selectedFolderId = state_.currentFolderId;
                state_.surface.contentScroll = 0.0F;
            } else if constexpr (std::is_same_v<Intent, EditorNavigateAssetBrowserFolderIntent>) {
                if (!HasFolder(value.stableId)) {
                    return Result<void>::Err(ErrorCode::FileNotFound,
                                             "Asset Browser visual review folder is unknown",
                                             ErrorSubsystem::Editor);
                }
                if (value.stableId != state_.currentFolderId) {
                    state_.history.resize(state_.historyIndex + 1);
                    state_.history.push_back(value.stableId);
                    ++state_.historyIndex;
                    state_.currentFolderId = value.stableId;
                    state_.surface.contentScroll = 0.0F;
                    state_.surface.openMenu = EditorAssetBrowserMenu::None;
                }
                state_.selectedAssetId.clear();
                state_.selectedFolderId = state_.currentFolderId;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserSearchIntent>) {
                if (value.search.size() > kMaximumSearchLength) {
                    return InvalidIntent("Asset Browser visual review search is too long");
                }
                state_.search = value.search;
                state_.surface.contentScroll = 0.0F;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserFilterIntent>) {
                if (!IsValidFilter(value.filter)) {
                    return InvalidIntent("Asset Browser visual review filter is invalid");
                }
                state_.filter = value.filter;
                state_.surface.contentScroll = 0.0F;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserSortIntent>) {
                if (!IsValidSort(value.sort)) {
                    return InvalidIntent("Asset Browser visual review sort is invalid");
                }
                state_.sort = value.sort;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserViewModeIntent>) {
                if (!IsValidView(value.viewMode)) {
                    return InvalidIntent("Asset Browser visual review view is invalid");
                }
                state_.viewMode = value.viewMode;
                state_.surface.contentScroll = 0.0F;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserThumbnailSizeIntent>) {
                if (!IsValidThumbnail(value.thumbnailSize)) {
                    return InvalidIntent("Asset Browser visual review thumbnail size is invalid");
                }
                state_.thumbnailSize = value.thumbnailSize;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserSourcesOpenIntent>) {
                state_.surface.sourcesOpen = value.open;
            } else if constexpr (std::is_same_v<Intent,
                                                EditorSetAssetBrowserFolderExpandedIntent>) {
                if (!FolderExpandable(value.stableId)) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        "Asset Browser visual review folder cannot be expanded",
                        ErrorSubsystem::Editor);
                }
                if (value.expanded) {
                    state_.collapsedFolderIds.erase(value.stableId);
                } else {
                    state_.collapsedFolderIds.insert(value.stableId);
                }
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserAssetExpandedIntent>) {
                if (!value.stableId.empty() && !HasCurrentFolderAsset(value.stableId)) {
                    return Result<void>::Err(
                        ErrorCode::AssetNotFound,
                        "Asset Browser visual review expand target is outside the current folder",
                        ErrorSubsystem::Editor);
                }
                if (value.expanded) {
                    state_.expandedAssetIds.insert(value.stableId);
                } else {
                    state_.expandedAssetIds.erase(value.stableId);
                }
            } else if constexpr (std::is_same_v<Intent, EditorSelectAssetBrowserAssetIntent>) {
                if (!value.stableId.empty() && !HasCurrentFolderAsset(value.stableId)) {
                    return Result<void>::Err(
                        ErrorCode::AssetNotFound,
                        "Asset Browser visual review selection is outside the current folder",
                        ErrorSubsystem::Editor);
                }
                state_.selectedAssetId = value.stableId;
                state_.selectedFolderId.clear();
            } else if constexpr (std::is_same_v<Intent, EditorSelectAssetBrowserFolderIntent>) {
                if (!HasFolder(value.stableId)) {
                    return Result<void>::Err(
                        ErrorCode::FileNotFound,
                        "Asset Browser visual review folder selection is unknown",
                        ErrorSubsystem::Editor);
                }
                state_.selectedFolderId = value.stableId;
                state_.selectedAssetId.clear();
            } else if constexpr (std::is_same_v<Intent, EditorNewAssetBrowserFolderIntent> ||
                                 std::is_same_v<Intent, EditorBeginAssetBrowserFolderRenameIntent> ||
                                 std::is_same_v<Intent,
                                                EditorSetAssetBrowserFolderRenameDraftIntent> ||
                                 std::is_same_v<Intent, EditorCommitAssetBrowserFolderRenameIntent> ||
                                 std::is_same_v<Intent, EditorCancelAssetBrowserFolderRenameIntent> ||
                                 std::is_same_v<Intent, EditorTrashAssetBrowserFolderIntent>) {
                outcome = InvalidIntent("Asset Browser visual review rejects folder edit actions");
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserSourceScrollIntent>) {
                if (!std::isfinite(value.offset) || value.offset < 0.0F) {
                    return InvalidIntent("Asset Browser visual review source scroll is invalid");
                }
                state_.surface.sourceScroll = value.offset;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserContentScrollIntent>) {
                if (!std::isfinite(value.offset) || value.offset < 0.0F) {
                    return InvalidIntent("Asset Browser visual review content scroll is invalid");
                }
                state_.surface.contentScroll = value.offset;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserSourcesWidthIntent>) {
                if (!std::isfinite(value.width) || value.width < 0.0F) {
                    return InvalidIntent("Asset Browser visual review sources width is invalid");
                }
                state_.surface.preferredSourcesWidth = value.width;
            } else if constexpr (std::is_same_v<Intent, EditorSetAssetBrowserOpenMenuIntent>) {
                if (!IsValidMenu(value.menu)) {
                    return InvalidIntent("Asset Browser visual review menu is invalid");
                }
                state_.surface.openMenu = value.menu;
            } else if constexpr (std::is_same_v<Intent, EditorRequestAssetBrowserActionIntent>) {
                outcome = InvalidIntent("Asset Browser visual review rejects IO actions");
            }
            return outcome;
        },
        intent);
}

void EditorAssetBrowserVisualReview::RebuildModel() {
    folders_.clear();
    folders_.reserve(folderStorage_.size());
    for (const auto& folder : folderStorage_) {
        folders_.push_back({.stableId = folder.stableId,
                            .label = folder.label,
                            .parentIndex = folder.parentIndex,
                            .depth = folder.depth,
                            .expandable = folder.expandable,
                            .expanded = folder.expandable &&
                                        !state_.collapsedFolderIds.contains(folder.stableId)});
    }

    assets_.clear();
    const auto currentRelative =
        state_.currentFolderId == kEditorProjectContentRootId
            ? std::string{}
            : std::string(state_.currentFolderId.substr(kEditorProjectContentRootId.size()));
    const std::string descendantPrefix = state_.currentFolderId == kEditorProjectContentRootId
                                             ? std::string(kEditorProjectContentRootId)
                                             : state_.currentFolderId + "/";
    for (auto& asset : assetStorage_) {
        const bool underCurrent = asset.parentFolderId == state_.currentFolderId ||
                                  asset.parentFolderId.starts_with(descendantPrefix);
        if (!underCurrent) {
            continue;
        }
        if (asset.parentFolderId == state_.currentFolderId) {
            asset.folderRelativePath.clear();
        } else {
            auto relative = asset.parentFolderId.substr(kEditorProjectContentRootId.size());
            if (!currentRelative.empty() && relative.starts_with(currentRelative + "/")) {
                relative = relative.substr(currentRelative.size() + 1);
            }
            asset.folderRelativePath = std::move(relative);
        }
        asset.expanded = asset.childCount > 0 && state_.expandedAssetIds.contains(asset.stableId);
        assets_.push_back({.stableId = asset.stableId,
                           .parentStableId = asset.parentStableId,
                           .folderRelativePath = asset.folderRelativePath,
                           .label = asset.label,
                           .type = asset.type,
                           .extension = asset.extension,
                           .size = asset.size,
                           .modified = asset.modified,
                           .childCount = asset.childCount,
                           .expanded = asset.expanded,
                           .icon = asset.icon,
                           .preview = asset.preview});
    }

    model_ = {.folders = folders_,
              .assets = assets_,
              .currentFolderId = state_.currentFolderId,
              .selectedAssetId = state_.selectedAssetId,
              .selectedFolderId = state_.selectedFolderId,
              .search = state_.search,
              .viewMode = state_.viewMode,
              .filter = state_.filter,
              .sort = state_.sort,
              .thumbnailSize = state_.thumbnailSize,
              .canNavigateBack = state_.historyIndex > 0,
              .canNavigateForward = state_.historyIndex + 1 < state_.history.size()};
}

} // namespace duct::editor
