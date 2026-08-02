#include "engine/ui/editor_surfaces/editor_asset_browser_model.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

constexpr float kScrollbarWidth = 11.0F;
constexpr float kGridGap = 10.0F;
constexpr std::array<float, 3> kThumbnailWidths{88.0F, 112.0F, 140.0F};
constexpr float kListRowHeight = 24.0F;
constexpr float kSourceRowHeight = 29.0F;

[[nodiscard]] constexpr auto IsValidViewMode(EditorAssetBrowserViewMode viewMode) noexcept -> bool {
    return static_cast<std::size_t>(viewMode) <=
           static_cast<std::size_t>(EditorAssetBrowserViewMode::List);
}

[[nodiscard]] constexpr auto IsValidFilter(EditorAssetBrowserFilter filter) noexcept -> bool {
    return static_cast<std::size_t>(filter) <=
           static_cast<std::size_t>(EditorAssetBrowserFilter::Texture);
}

[[nodiscard]] constexpr auto IsValidSort(EditorAssetBrowserSort sort) noexcept -> bool {
    return static_cast<std::size_t>(sort) <= static_cast<std::size_t>(EditorAssetBrowserSort::Type);
}

[[nodiscard]] constexpr auto
IsValidThumbnailSize(EditorAssetBrowserThumbnailSize thumbnailSize) noexcept -> bool {
    return static_cast<std::size_t>(thumbnailSize) < kThumbnailWidths.size();
}

[[nodiscard]] constexpr auto IsValidPreviewKind(EditorAssetBrowserPreviewKind preview) noexcept
    -> bool {
    return static_cast<std::size_t>(preview) <=
           static_cast<std::size_t>(EditorAssetBrowserPreviewKind::Texture);
}

[[nodiscard]] auto ContainsCaseInsensitive(std::string_view value, std::string_view query) -> bool {
    if (query.empty()) {
        return true;
    }
    return std::search(value.begin(), value.end(), query.begin(), query.end(),
                       [](char left, char right) {
                           return std::tolower(static_cast<unsigned char>(left)) ==
                                  std::tolower(static_cast<unsigned char>(right));
                       }) != value.end();
}

[[nodiscard]] auto MatchesFilter(const EditorAssetBrowserAssetModel& asset,
                                 EditorAssetBrowserFilter filter) noexcept -> bool {
    switch (filter) {
    case EditorAssetBrowserFilter::All:
        return true;
    case EditorAssetBrowserFilter::StaticMesh:
        return asset.preview == EditorAssetBrowserPreviewKind::Mesh;
    case EditorAssetBrowserFilter::Prefab:
        return asset.preview == EditorAssetBrowserPreviewKind::Prefab;
    case EditorAssetBrowserFilter::Material:
        return asset.preview == EditorAssetBrowserPreviewKind::Material;
    case EditorAssetBrowserFilter::Texture:
        return asset.preview == EditorAssetBrowserPreviewKind::Texture;
    }
    return false;
}

[[nodiscard]] auto ComputeGridMetrics(float width, std::size_t itemCount,
                                      EditorAssetBrowserThumbnailSize thumbnailSize)
    -> EditorAssetBrowserContentLayout {
    EditorAssetBrowserContentLayout layout{};
    layout.contentWidth = width;
    layout.itemWidth = kThumbnailWidths[static_cast<std::size_t>(thumbnailSize)];
    layout.itemHeight = layout.itemWidth * 0.62F + 38.0F;
    const float usableWidth = std::max(layout.itemWidth, layout.contentWidth - 20.0F);
    layout.columns = std::max<std::size_t>(
        1, static_cast<std::size_t>((usableWidth + kGridGap) / (layout.itemWidth + kGridGap)));
    const std::size_t rows = itemCount == 0 ? 0 : (itemCount + layout.columns - 1) / layout.columns;
    layout.contentHeight =
        rows == 0
            ? 0.0F
            : 10.0F + static_cast<float>(rows) * (layout.itemHeight + kGridGap) - kGridGap + 10.0F;
    return layout;
}

[[nodiscard]] auto MakeRect(float x, float y, float width, float height) noexcept
    -> dgui::DguiRect {
    return {.min = {.x = x, .y = y}, .max = {.x = x + width, .y = y + height}};
}

} // namespace

auto ValidateEditorAssetBrowserModel(const EditorAssetBrowserModel& model) -> Result<void> {
    if (model.folders.empty() || model.currentFolderId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset browser requires folders and a current folder id",
                                 ErrorSubsystem::Editor);
    }
    if (!IsValidViewMode(model.viewMode) || !IsValidFilter(model.filter) ||
        !IsValidSort(model.sort) || !IsValidThumbnailSize(model.thumbnailSize)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset browser presentation state is outside its supported domain",
                                 ErrorSubsystem::Editor);
    }

    std::unordered_set<std::string_view> folderIds;
    folderIds.reserve(model.folders.size());
    bool foundCurrentFolder = false;
    for (std::size_t index = 0; index < model.folders.size(); ++index) {
        const auto& folder = model.folders[index];
        if (folder.stableId.empty() || folder.label.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser folders require stable ids and labels",
                                     ErrorSubsystem::Editor);
        }
        if (!folderIds.emplace(folder.stableId).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser folder ids must be unique",
                                     ErrorSubsystem::Editor);
        }
        foundCurrentFolder = foundCurrentFolder || folder.stableId == model.currentFolderId;
        if (!folder.expandable && folder.expanded) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser leaf folders cannot be expanded",
                                     ErrorSubsystem::Editor);
        }
        if (folder.parentIndex == kEditorAssetBrowserNoFolder) {
            if (folder.depth != 0) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Asset browser root folders must have zero depth",
                                         ErrorSubsystem::Editor);
            }
            continue;
        }
        if (folder.parentIndex >= index ||
            folder.depth != model.folders[folder.parentIndex].depth + 1) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Asset browser folders must be a parent-first hierarchy with contiguous depth",
                ErrorSubsystem::Editor);
        }
        if (!model.folders[folder.parentIndex].expandable) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser child folder requires an expandable parent",
                                     ErrorSubsystem::Editor);
        }
    }
    if (!foundCurrentFolder) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset browser current folder id is not present in the model",
                                 ErrorSubsystem::Editor);
    }

    std::unordered_set<std::string_view> assetIds;
    assetIds.reserve(model.assets.size());
    for (const auto& asset : model.assets) {
        if (asset.stableId.empty() || asset.label.empty() || asset.type.empty() ||
            asset.extension.empty() || asset.size.empty() || asset.modified.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser assets require complete presentation metadata",
                                     ErrorSubsystem::Editor);
        }
        if (!assetIds.emplace(asset.stableId).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser asset ids must be unique",
                                     ErrorSubsystem::Editor);
        }
        if (!IsValidPreviewKind(asset.preview)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser preview kind is outside its supported domain",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto ProjectEditorAssetBrowserFolders(const EditorAssetBrowserModel& model)
    -> Result<std::vector<std::size_t>> {
    auto valid = ValidateEditorAssetBrowserModel(model);
    if (valid.IsErr()) {
        return Result<std::vector<std::size_t>>::Err(std::move(valid).TakeError());
    }

    std::vector<std::size_t> projected;
    projected.reserve(model.folders.size());
    for (std::size_t index = 0; index < model.folders.size(); ++index) {
        std::size_t parent = model.folders[index].parentIndex;
        bool visible = true;
        while (parent != kEditorAssetBrowserNoFolder) {
            if (!model.folders[parent].expanded) {
                visible = false;
                break;
            }
            parent = model.folders[parent].parentIndex;
        }
        if (visible) {
            projected.push_back(index);
        }
    }
    return Result<std::vector<std::size_t>>::Ok(std::move(projected));
}

auto ProjectEditorAssetBrowserAssets(const EditorAssetBrowserModel& model)
    -> Result<std::vector<std::size_t>> {
    auto valid = ValidateEditorAssetBrowserModel(model);
    if (valid.IsErr()) {
        return Result<std::vector<std::size_t>>::Err(std::move(valid).TakeError());
    }

    std::vector<std::size_t> projected;
    projected.reserve(model.assets.size());
    for (std::size_t index = 0; index < model.assets.size(); ++index) {
        const auto& asset = model.assets[index];
        if (MatchesFilter(asset, model.filter) &&
            (ContainsCaseInsensitive(asset.label, model.search) ||
             ContainsCaseInsensitive(asset.type, model.search))) {
            projected.push_back(index);
        }
    }
    std::sort(projected.begin(), projected.end(), [&](std::size_t left, std::size_t right) {
        const auto& a = model.assets[left];
        const auto& b = model.assets[right];
        if (model.sort == EditorAssetBrowserSort::Type && a.type != b.type) {
            return a.type < b.type;
        }
        if (a.label != b.label) {
            return a.label < b.label;
        }
        return a.stableId < b.stableId;
    });
    return Result<std::vector<std::size_t>>::Ok(std::move(projected));
}

auto ComputeEditorAssetBrowserContentLayout(float availableWidth, float availableHeight,
                                            std::size_t itemCount,
                                            EditorAssetBrowserViewMode viewMode,
                                            EditorAssetBrowserThumbnailSize thumbnailSize)
    -> Result<EditorAssetBrowserContentLayout> {
    if (!std::isfinite(availableWidth) || !std::isfinite(availableHeight) ||
        availableWidth <= 0.0F || availableHeight < 0.0F || !IsValidViewMode(viewMode) ||
        !IsValidThumbnailSize(thumbnailSize)) {
        return Result<EditorAssetBrowserContentLayout>::Err(
            ErrorCode::InvalidData, "Asset browser content layout input is invalid",
            ErrorSubsystem::Editor);
    }

    EditorAssetBrowserContentLayout layout{};
    if (viewMode == EditorAssetBrowserViewMode::List) {
        layout.contentWidth = availableWidth;
        layout.itemWidth = availableWidth;
        layout.itemHeight = kListRowHeight;
        layout.contentHeight = static_cast<float>(itemCount) * kListRowHeight;
        layout.columns = 1;
    } else {
        layout = ComputeGridMetrics(availableWidth, itemCount, thumbnailSize);
    }

    layout.scrollbarVisible = layout.contentHeight > availableHeight;
    if (layout.scrollbarVisible) {
        const float reservedWidth = std::max(1.0F, availableWidth - kScrollbarWidth);
        if (viewMode == EditorAssetBrowserViewMode::List) {
            layout.contentWidth = reservedWidth;
            layout.itemWidth = reservedWidth;
        } else {
            layout = ComputeGridMetrics(reservedWidth, itemCount, thumbnailSize);
            layout.scrollbarVisible = true;
        }
    }
    layout.maxScroll = std::max(0.0F, layout.contentHeight - availableHeight);
    return Result<EditorAssetBrowserContentLayout>::Ok(layout);
}

auto ComputeEditorAssetBrowserSourceLayout(float availableWidth, float availableHeight,
                                           std::size_t visibleFolderCount)
    -> Result<EditorAssetBrowserSourceLayout> {
    if (!std::isfinite(availableWidth) || !std::isfinite(availableHeight) ||
        availableWidth <= 0.0F || availableHeight < 0.0F) {
        return Result<EditorAssetBrowserSourceLayout>::Err(
            ErrorCode::InvalidData, "Asset browser source layout input is invalid",
            ErrorSubsystem::Editor);
    }
    EditorAssetBrowserSourceLayout layout{};
    layout.contentHeight = static_cast<float>(visibleFolderCount) * kSourceRowHeight;
    layout.scrollbarVisible = layout.contentHeight > availableHeight;
    layout.rowWidth =
        std::max(1.0F, availableWidth - 1.0F - (layout.scrollbarVisible ? kScrollbarWidth : 0.0F));
    layout.maxScroll = std::max(0.0F, layout.contentHeight - availableHeight);
    return Result<EditorAssetBrowserSourceLayout>::Ok(layout);
}

auto ComputeEditorAssetBrowserToolbarLayout(const dgui::DguiRect& toolbar, bool filterActive)
    -> Result<EditorAssetBrowserToolbarLayout> {
    if (!std::isfinite(toolbar.min.x) || !std::isfinite(toolbar.min.y) ||
        !std::isfinite(toolbar.max.x) || !std::isfinite(toolbar.max.y) || toolbar.Width() <= 0.0F ||
        toolbar.Height() <= 0.0F) {
        return Result<EditorAssetBrowserToolbarLayout>::Err(
            ErrorCode::InvalidData, "Asset browser toolbar layout input is invalid",
            ErrorSubsystem::Editor);
    }

    constexpr float kHeight = 24.0F;
    constexpr float kGap = 4.0F;
    const bool compact = toolbar.Width() < 850.0F;
    const float searchWidth = compact ? 100.0F : 150.0F;
    const float filterWidth = compact ? 30.0F : 100.0F;
    constexpr float kFilterClearWidth = 20.0F;
    const float sortWidth = compact ? 82.0F : 98.0F;
    const float viewWidth = compact ? 26.0F : 28.0F;
    const float sizeWidth = compact ? 58.0F : 74.0F;
    const float controlsWidth =
        searchWidth + filterWidth + sortWidth + viewWidth * 2.0F + sizeWidth + kGap * 5.0F;
    float x = std::max(toolbar.min.x + 6.0F, toolbar.max.x - controlsWidth - 6.0F);
    const float y = toolbar.min.y + 3.0F;

    EditorAssetBrowserToolbarLayout layout{};
    layout.compact = compact;
    layout.search = MakeRect(x, y, searchWidth, kHeight);
    x += searchWidth + kGap;
    const bool showClear = filterActive && !compact;
    layout.filter =
        MakeRect(x, y, showClear ? filterWidth - kFilterClearWidth : filterWidth, kHeight);
    layout.filterClear = MakeRect(x + filterWidth - kFilterClearWidth, y,
                                  showClear ? kFilterClearWidth : 0.0F, kHeight);
    x += filterWidth + kGap;
    layout.sort = MakeRect(x, y, sortWidth, kHeight);
    x += sortWidth + kGap;
    layout.grid = MakeRect(x, y, viewWidth, kHeight);
    x += viewWidth + kGap;
    layout.list = MakeRect(x, y, viewWidth, kHeight);
    x += viewWidth + kGap;
    layout.size = MakeRect(x, y, sizeWidth, kHeight);
    return Result<EditorAssetBrowserToolbarLayout>::Ok(layout);
}

auto ComputeEditorAssetBrowserSplitLayout(float bodyWidth, float preferredSourcesWidth,
                                          bool sourcesOpen)
    -> Result<EditorAssetBrowserSplitLayout> {
    if (!std::isfinite(bodyWidth) || !std::isfinite(preferredSourcesWidth) || bodyWidth <= 0.0F ||
        preferredSourcesWidth < 0.0F) {
        return Result<EditorAssetBrowserSplitLayout>::Err(
            ErrorCode::InvalidData, "Asset browser split layout input is invalid",
            ErrorSubsystem::Editor);
    }
    EditorAssetBrowserSplitLayout layout{};
    layout.maximumSourcesWidth = std::max(180.0F, std::min(360.0F, bodyWidth - 260.0F));
    layout.effectiveSourcesWidth =
        std::clamp(preferredSourcesWidth, 180.0F, layout.maximumSourcesWidth);
    layout.sourcesWidth = sourcesOpen ? layout.effectiveSourcesWidth : 0.0F;
    layout.contentWidth = std::max(0.0F, bodyWidth - layout.sourcesWidth);
    return Result<EditorAssetBrowserSplitLayout>::Ok(layout);
}

} // namespace duct::editor
