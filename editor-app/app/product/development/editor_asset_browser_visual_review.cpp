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
constexpr std::string_view kCardGalleryId = "content:/ReviewFolder-1";

struct GalleryCard {
    std::string_view label;
    std::string_view type;
    std::string_view extension;
    ui_theme::EditorIconRole icon;
    asset_browser::PreviewKind preview;
};

using asset_browser::PreviewKind;
using ui_theme::EditorIconRole;
constexpr GalleryCard kGalleryCards[]{
    {"Archway - Carved Limestone", "Static Mesh", ".ductmesh", EditorIconRole::EditorMesh,
     PreviewKind::Mesh},
    {"Brushed Brass", "Material", ".ductmat", EditorIconRole::EditorMaterial,
     PreviewKind::Material},
    {"Carved Limestone Pilaster - Normal", "Texture", ".ducttex", EditorIconRole::EditorTexture,
     PreviewKind::Texture},
    {"Door Assembly", "Prefab", ".ductprefab", EditorIconRole::EditorPrefab, PreviewKind::Prefab},
    {"East Courtyard", "Scene", ".ductscene", EditorIconRole::EditorSceneRoot, PreviewKind::Scene},
    {"Facade Survey Notes", "File", ".txt", EditorIconRole::EditorObject, PreviewKind::Generic},
};

[[nodiscard]] auto IsValidFilter(asset_browser::Filter value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(asset_browser::Filter::Texture);
}

[[nodiscard]] auto IsValidSort(asset_browser::Sort value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <= static_cast<std::uint8_t>(asset_browser::Sort::Type);
}

[[nodiscard]] auto IsValidView(asset_browser::ViewMode value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(asset_browser::ViewMode::List);
}

[[nodiscard]] auto IsValidThumbnail(asset_browser::ThumbnailSize value) noexcept -> bool {
    return static_cast<std::uint8_t>(value) <=
           static_cast<std::uint8_t>(asset_browser::ThumbnailSize::Large);
}

} // namespace

auto AssetBrowserVisualReview::Create() -> Result<AssetBrowserVisualReview> {
    AssetBrowserVisualReview review;
    review.folderStorage_.reserve(kReviewFolderCount + 2);
    review.folderStorage_.push_back({.stableId = std::string(kReviewRootFolderId),
                                     .label = "Review Content",
                                     .parentIndex = asset_browser::kNoFolder,
                                     .depth = 0,
                                     .expandable = true});
    for (std::size_t index = 0; index < kReviewFolderCount; ++index) {
        const auto number = std::to_string(index + 1);
        review.folderStorage_.push_back({.stableId = "content:/ReviewFolder-" + number,
                                         .label = "Review Folder " + number,
                                         .parentIndex = 0,
                                         .depth = 1,
                                         .expandable = index == 0});
    }

    review.folderStorage_.insert(review.folderStorage_.begin() + 2,
                                 {.stableId = std::string(kCardGalleryId) + "/Details",
                                  .label = "Details",
                                  .parentIndex = 1,
                                  .depth = 2});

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
                                        .preview = asset_browser::PreviewKind::Mesh});
    }
    for (const auto& card : kGalleryCards) {
        review.assetStorage_.push_back({.stableId = std::string(kCardGalleryId) + "/" +
                                                    std::string(card.label) +
                                                    std::string(card.extension),
                                        .parentFolderId = std::string(kCardGalleryId),
                                        .label = std::string(card.label),
                                        .type = std::string(card.type),
                                        .extension = std::string(card.extension),
                                        .size = "256 KB",
                                        .modified = "Visual Review",
                                        .icon = card.icon,
                                        .preview = card.preview});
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
                 .icon = ui_theme::EditorIconRole::EditorMaterial,
                 .preview = asset_browser::PreviewKind::Material});
        }
    }

    review.state_.currentFolderId = std::string(kCardGalleryId);
    review.state_.history = {std::string(kReviewRootFolderId), review.state_.currentFolderId};
    review.state_.historyIndex = 1;
    review.state_.viewMode = asset_browser::ViewMode::Grid;
    review.state_.thumbnailSize = asset_browser::ThumbnailSize::Medium;
    review.state_.surface = {.preferredSourcesWidth = 232.0F,
                             .sourceScroll = 0.0F,
                             .contentScroll = 0.0F,
                             .sourcesOpen = true};
    review.RebuildModel();
    DUCT_TRY(asset_browser::ValidateModel(review.model_));
    return Result<AssetBrowserVisualReview>::Ok(std::move(review));
}

AssetBrowserVisualReview::AssetBrowserVisualReview(const AssetBrowserVisualReview& other)
    : state_(other.state_), folderStorage_(other.folderStorage_),
      assetStorage_(other.assetStorage_) {
    RebuildModel();
}

auto AssetBrowserVisualReview::operator=(const AssetBrowserVisualReview& other)
    -> AssetBrowserVisualReview& {
    if (this != &other) {
        state_ = other.state_;
        folderStorage_ = other.folderStorage_;
        assetStorage_ = other.assetStorage_;
        RebuildModel();
    }
    return *this;
}

AssetBrowserVisualReview::AssetBrowserVisualReview(AssetBrowserVisualReview&& other) noexcept
    : state_(std::move(other.state_)), folderStorage_(std::move(other.folderStorage_)),
      assetStorage_(std::move(other.assetStorage_)) {
    RebuildModel();
}

auto AssetBrowserVisualReview::operator=(AssetBrowserVisualReview&& other) noexcept
    -> AssetBrowserVisualReview& {
    if (this != &other) {
        state_ = std::move(other.state_);
        folderStorage_ = std::move(other.folderStorage_);
        assetStorage_ = std::move(other.assetStorage_);
        RebuildModel();
    }
    return *this;
}

auto AssetBrowserVisualReview::Model() const noexcept -> const asset_browser::Model& {
    return model_;
}

auto AssetBrowserVisualReview::UiState() const noexcept -> const asset_browser::UiState& {
    return state_.surface;
}

auto AssetBrowserVisualReview::Capabilities() const noexcept -> asset_browser::Capabilities {
    return {.importAssets = false,
            .createFolder = false,
            .beginRename = false,
            .completeRename = false};
}

auto AssetBrowserVisualReview::HasFolder(std::string_view stableId) const noexcept -> bool {
    return std::ranges::any_of(
        folderStorage_, [stableId](const auto& folder) { return folder.stableId == stableId; });
}

auto AssetBrowserVisualReview::FolderExpandable(std::string_view stableId) const noexcept -> bool {
    const auto found = std::ranges::find(folderStorage_, stableId, &FolderRecord::stableId);
    return found != folderStorage_.end() && found->expandable;
}

auto AssetBrowserVisualReview::HasCurrentFolderAsset(std::string_view stableId) const noexcept
    -> bool {
    return std::ranges::any_of(assetStorage_, [&](const auto& asset) {
        return asset.stableId == stableId &&
               (asset.parentFolderId == state_.currentFolderId ||
                asset.parentFolderId.starts_with(state_.currentFolderId == kProjectContentRootId
                                                     ? std::string(kProjectContentRootId)
                                                     : state_.currentFolderId + "/"));
    });
}

auto AssetBrowserVisualReview::Apply(std::span<const asset_browser::Intent> intents)
    -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyOne(intent));
    }
    next.RebuildModel();
    DUCT_TRY(asset_browser::ValidateModel(next.model_));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto AssetBrowserVisualReview::ApplyOne(const asset_browser::Intent& intent) -> Result<void> {
    return std::visit(
        [this](const auto& value) -> Result<void> {
            using Intent = std::decay_t<decltype(value)>;
            auto outcome = Result<void>::Ok();
            if constexpr (std::is_same_v<Intent, asset_browser::NavigateBackIntent>) {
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
            } else if constexpr (std::is_same_v<Intent, asset_browser::NavigateForwardIntent>) {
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
            } else if constexpr (std::is_same_v<Intent, asset_browser::NavigateFolderIntent>) {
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
                }
                state_.selectedAssetId.clear();
                state_.selectedFolderId = state_.currentFolderId;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetSearchIntent>) {
                if (value.search.size() > kMaximumSearchLength) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Asset Browser visual review search is too long",
                                             ErrorSubsystem::Editor);
                }
                state_.search = value.search;
                state_.surface.contentScroll = 0.0F;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetFilterIntent>) {
                if (!IsValidFilter(value.filter)) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Asset Browser visual review filter is invalid",
                                             ErrorSubsystem::Editor);
                }
                state_.filter = value.filter;
                state_.surface.contentScroll = 0.0F;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetSortIntent>) {
                if (!IsValidSort(value.sort)) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Asset Browser visual review sort is invalid",
                                             ErrorSubsystem::Editor);
                }
                state_.sort = value.sort;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetViewModeIntent>) {
                if (!IsValidView(value.viewMode)) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Asset Browser visual review view is invalid",
                                             ErrorSubsystem::Editor);
                }
                state_.viewMode = value.viewMode;
                state_.surface.contentScroll = 0.0F;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetThumbnailSizeIntent>) {
                if (!IsValidThumbnail(value.thumbnailSize)) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Asset Browser visual review thumbnail size is invalid",
                        ErrorSubsystem::Editor);
                }
                state_.thumbnailSize = value.thumbnailSize;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetSourcesOpenIntent>) {
                state_.surface.sourcesOpen = value.open;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetFolderExpandedIntent>) {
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
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetAssetExpandedIntent>) {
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
            } else if constexpr (std::is_same_v<Intent, asset_browser::SelectAssetIntent>) {
                if (!value.stableId.empty() && !HasCurrentFolderAsset(value.stableId)) {
                    return Result<void>::Err(
                        ErrorCode::AssetNotFound,
                        "Asset Browser visual review selection is outside the current folder",
                        ErrorSubsystem::Editor);
                }
                state_.selectedAssetId = value.stableId;
                state_.selectedFolderId.clear();
            } else if constexpr (std::is_same_v<Intent, asset_browser::SelectFolderIntent>) {
                if (!HasFolder(value.stableId)) {
                    return Result<void>::Err(
                        ErrorCode::FileNotFound,
                        "Asset Browser visual review folder selection is unknown",
                        ErrorSubsystem::Editor);
                }
                state_.selectedFolderId = value.stableId;
                state_.selectedAssetId.clear();
            } else if constexpr (std::is_same_v<Intent, asset_browser::NewFolderIntent> ||
                                 std::is_same_v<Intent, asset_browser::BeginRenameIntent> ||
                                 std::is_same_v<Intent, asset_browser::SetRenameDraftIntent> ||
                                 std::is_same_v<Intent, asset_browser::CommitRenameIntent> ||
                                 std::is_same_v<Intent, asset_browser::CancelRenameIntent> ||
                                 std::is_same_v<Intent, asset_browser::TrashFolderIntent>) {
                outcome =
                    Result<void>::Err(ErrorCode::InvalidData,
                                      "Asset Browser visual review rejects folder edit actions",
                                      ErrorSubsystem::Editor);
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetSourceScrollIntent>) {
                if (!std::isfinite(value.offset) || value.offset < 0.0F) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Asset Browser visual review source scroll is invalid",
                                             ErrorSubsystem::Editor);
                }
                state_.surface.sourceScroll = value.offset;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetContentScrollIntent>) {
                if (!std::isfinite(value.offset) || value.offset < 0.0F) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Asset Browser visual review content scroll is invalid",
                        ErrorSubsystem::Editor);
                }
                state_.surface.contentScroll = value.offset;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetSourcesWidthIntent>) {
                if (!std::isfinite(value.width) || value.width < 0.0F) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Asset Browser visual review sources width is invalid",
                                             ErrorSubsystem::Editor);
                }
                state_.surface.preferredSourcesWidth = value.width;
            } else if constexpr (std::is_same_v<Intent, asset_browser::SetContextMenuIntent>) {
                if (static_cast<std::uint8_t>(value.session.kind) >
                    static_cast<std::uint8_t>(asset_browser::ContextMenuKind::Content)) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Asset Browser visual review context menu is invalid",
                                             ErrorSubsystem::Editor);
                }
                state_.surface.contextMenu = value.session;
            } else if constexpr (std::is_same_v<Intent, asset_browser::RequestActionIntent>) {
                outcome = Result<void>::Err(ErrorCode::InvalidData,
                                            "Asset Browser visual review rejects IO actions",
                                            ErrorSubsystem::Editor);
            } else {
                static_assert(asset_browser::kUnhandledIntent<Intent>,
                              "unhandled asset_browser::Intent alternative");
            }
            return outcome;
        },
        intent);
}

void AssetBrowserVisualReview::RebuildModel() {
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
        state_.currentFolderId == kProjectContentRootId
            ? std::string{}
            : std::string(state_.currentFolderId.substr(kProjectContentRootId.size()));
    for (auto& asset : assetStorage_) {
        if (asset.parentFolderId == state_.currentFolderId) {
            asset.folderRelativePath.clear();
        } else if (asset_browser::FolderIsCurrentOrDescendant(asset.parentFolderId,
                                                              state_.currentFolderId)) {
            auto relative = asset.parentFolderId.substr(kProjectContentRootId.size());
            if (!currentRelative.empty() && relative.starts_with(currentRelative + "/")) {
                relative = relative.substr(currentRelative.size() + 1);
            }
            asset.folderRelativePath = std::move(relative);
        } else {
            asset.folderRelativePath.clear();
        }
        asset.expanded = asset.childCount > 0 && state_.expandedAssetIds.contains(asset.stableId);
        assets_.push_back({.stableId = asset.stableId,
                           .parentStableId = asset.parentStableId,
                           .parentFolderId = asset.parentFolderId,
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
