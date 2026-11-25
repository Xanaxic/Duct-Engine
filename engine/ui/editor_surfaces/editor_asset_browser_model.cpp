#include "engine/ui/editor_surfaces/editor_asset_browser_model.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace duct::editor::asset_browser {

namespace {

constexpr float kScrollbarWidth = 11.0F;
constexpr float kGridGap = 10.0F;
constexpr std::array<float, 3> kThumbnailWidths{88.0F, 108.0F, 136.0F};
constexpr float kListRowHeight = 24.0F;
constexpr float kSourceRowHeight = 29.0F;

[[nodiscard]] constexpr auto IsValidViewMode(ViewMode viewMode) noexcept -> bool {
    return static_cast<std::size_t>(viewMode) <= static_cast<std::size_t>(ViewMode::List);
}

[[nodiscard]] constexpr auto IsValidFilter(Filter filter) noexcept -> bool {
    return static_cast<std::size_t>(filter) <= static_cast<std::size_t>(Filter::Texture);
}

[[nodiscard]] constexpr auto IsValidSort(Sort sort) noexcept -> bool {
    return static_cast<std::size_t>(sort) <= static_cast<std::size_t>(Sort::Type);
}

[[nodiscard]] constexpr auto IsValidThumbnailSize(ThumbnailSize thumbnailSize) noexcept -> bool {
    return static_cast<std::size_t>(thumbnailSize) < kThumbnailWidths.size();
}

[[nodiscard]] constexpr auto IsValidPreviewKind(PreviewKind preview) noexcept -> bool {
    return static_cast<std::size_t>(preview) <= static_cast<std::size_t>(PreviewKind::Generic);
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

[[nodiscard]] auto NameLess(std::string_view left, std::string_view right, Sort sort) -> bool {
    if (sort != Sort::Name)
        return left < right;
    const auto isDigit = [](char value) { return value >= '0' && value <= '9'; };
    std::size_t l = 0;
    std::size_t r = 0;
    while (l < left.size() && r < right.size()) {
        if (isDigit(left[l]) && isDigit(right[r])) {
            auto leftEnd = l;
            auto rightEnd = r;
            while (leftEnd < left.size() && isDigit(left[leftEnd]))
                ++leftEnd;
            while (rightEnd < right.size() && isDigit(right[rightEnd]))
                ++rightEnd;
            while (l < leftEnd && left[l] == '0')
                ++l;
            while (r < rightEnd && right[r] == '0')
                ++r;
            // Compare significant digits without an integer conversion or overflow limit.
            const auto leftDigits = left.substr(l, leftEnd - l);
            const auto rightDigits = right.substr(r, rightEnd - r);
            if (leftDigits.size() != rightDigits.size())
                return leftDigits.size() < rightDigits.size();
            if (leftDigits != rightDigits)
                return leftDigits < rightDigits;
            l = leftEnd;
            r = rightEnd;
        } else {
            if (left[l] != right[r])
                return static_cast<unsigned char>(left[l]) < static_cast<unsigned char>(right[r]);
            ++l;
            ++r;
        }
    }
    if (l != left.size() || r != right.size())
        return l == left.size();
    // Equal numeric values retain a deterministic spelling order, including leading zeros.
    return left < right;
}

[[nodiscard]] auto ComputeGridMetrics(float width, std::size_t itemCount,
                                      ThumbnailSize thumbnailSize, float uiScale) -> ContentLayout {
    ContentLayout layout{};
    layout.contentWidth = width;
    layout.itemWidth = kThumbnailWidths[static_cast<std::size_t>(thumbnailSize)] * uiScale;
    layout.itemHeight = layout.itemWidth + kCardFooterHeight * uiScale;
    const float gridGap = kGridGap * uiScale;
    const float usableWidth = std::max(layout.itemWidth, layout.contentWidth - 20.0F * uiScale);
    layout.columns = std::max<std::size_t>(
        1, static_cast<std::size_t>((usableWidth + gridGap) / (layout.itemWidth + gridGap)));
    const std::size_t rows = itemCount == 0 ? 0 : (itemCount + layout.columns - 1) / layout.columns;
    layout.contentHeight =
        rows == 0 ? 0.0F
                  : 10.0F * uiScale + static_cast<float>(rows) * (layout.itemHeight + gridGap) -
                        gridGap + 10.0F * uiScale;
    layout.gridRowTop.reserve(rows);
    for (std::size_t row = 0; row < rows; ++row) {
        layout.gridRowTop.push_back(10.0F * uiScale +
                                    static_cast<float>(row) * (layout.itemHeight + gridGap));
    }
    return layout;
}

[[nodiscard]] auto MakeRect(float x, float y, float width, float height) noexcept -> dgui::Rect {
    return {.min = {.x = x, .y = y}, .max = {.x = x + width, .y = y + height}};
}

[[nodiscard]] auto ValidateAssetSpan(std::span<const AssetModel> assets,
                                     const std::unordered_set<std::string_view>& folderIds,
                                     std::unordered_set<std::string_view>& ids) -> Result<void> {
    for (const auto& asset : assets) {
        if (asset.stableId.empty() || asset.label.empty() || asset.type.empty() ||
            asset.extension.empty()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Asset browser assets require identity, label, type, and extension",
                ErrorSubsystem::Editor);
        }
        if (asset.parentFolderId.empty() || !folderIds.contains(asset.parentFolderId)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser assets require a present parent folder",
                                     ErrorSubsystem::Editor);
        }
        if (!ids.emplace(asset.stableId).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser asset ids must be unique",
                                     ErrorSubsystem::Editor);
        }
        if (!IsValidPreviewKind(asset.preview)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser preview kind is outside its supported domain",
                                     ErrorSubsystem::Editor);
        }
        if (asset.thumbnail.state == ThumbnailState::Ready &&
            (!asset.thumbnail.texture.IsValid() || !std::isfinite(asset.thumbnail.aspectRatio) ||
             asset.thumbnail.aspectRatio <= 0.0F)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Ready asset thumbnail requires a texture and positive aspect ratio",
                ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto AssetMatchesFilter(const AssetModel& asset, Filter filter) noexcept -> bool {
    switch (filter) {
    case Filter::All:
        return true;
    case Filter::StaticMesh:
        return asset.preview == PreviewKind::Mesh;
    case Filter::Scene:
        return asset.preview == PreviewKind::Scene;
    case Filter::Material:
        return asset.preview == PreviewKind::Material;
    case Filter::Texture:
        return asset.preview == PreviewKind::Texture;
    }
    return false;
}

auto AssetMatchesQuery(const AssetModel& asset, Filter filter, std::string_view search) -> bool {
    return AssetMatchesFilter(asset, filter) &&
           (ContainsCaseInsensitive(asset.label, search) ||
            ContainsCaseInsensitive(asset.type, search) ||
            ContainsCaseInsensitive(asset.displayLocation, search));
}

auto ValidateModel(const Model& model) -> Result<void> {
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
        if (folder.parentIndex == kNoFolder) {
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
    if (!model.selectedFolderId.empty() && !folderIds.contains(model.selectedFolderId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset browser selected folder id is not present in the model",
                                 ErrorSubsystem::Editor);
    }

    std::unordered_set<std::string_view> assetIds;
    assetIds.reserve(model.assets.size());
    DUCT_TRY(ValidateAssetSpan(model.assets, folderIds, assetIds));

    if (!model.editingItemId.empty() && !folderIds.contains(model.editingItemId) &&
        !assetIds.contains(model.editingItemId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset browser rename target is not present in the model",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto FolderIsCurrentOrDescendant(std::string_view folderId,
                                 std::string_view currentFolderId) noexcept -> bool {
    if (folderId == currentFolderId) {
        return true;
    }
    const auto prefix = currentFolderId.ends_with('/') ? std::string(currentFolderId)
                                                       : std::string(currentFolderId) + "/";
    return folderId.starts_with(prefix);
}

auto AssetFolderNeedsReveal(std::string_view parentFolderId, std::string_view currentFolderId,
                            bool idleQuery) noexcept -> bool {
    if (parentFolderId == currentFolderId) {
        return false;
    }
    return idleQuery || !FolderIsCurrentOrDescendant(parentFolderId, currentFolderId);
}

auto AssetIsSelectable(bool trashed, std::string_view parentFolderId,
                       std::string_view currentFolderId) noexcept -> bool {
    return !trashed || FolderIsCurrentOrDescendant(parentFolderId, currentFolderId);
}

auto FindFolder(const Model& model, std::string_view stableId) noexcept -> const FolderModel* {
    if (stableId.empty()) {
        return nullptr;
    }
    const auto found = std::ranges::find(model.folders, stableId, &FolderModel::stableId);
    return found == model.folders.end() ? nullptr : &*found;
}

auto FindAsset(const Model& model, std::string_view stableId) noexcept -> const AssetModel* {
    if (stableId.empty()) {
        return nullptr;
    }
    const auto found = std::ranges::find(model.assets, stableId, &AssetModel::stableId);
    return found == model.assets.end() ? nullptr : &*found;
}

auto AssetVisibleInContent(const Model& model, const AssetModel& asset) noexcept -> bool {
    const bool idle = model.filter == Filter::All && model.search.empty();
    if (idle) {
        return asset.parentStableId.empty() && asset.parentFolderId == model.currentFolderId;
    }
    return FolderIsCurrentOrDescendant(asset.parentFolderId, model.currentFolderId) &&
           AssetMatchesQuery(asset, model.filter, model.search);
}

auto FolderShowsLocationChrome(const Model& model, std::string_view folderId) noexcept -> bool {
    return folderId == model.currentFolderId;
}

auto FolderShowsSelectionChrome(const Model& model, std::string_view folderId) noexcept -> bool {
    return folderId == model.selectedFolderId;
}

auto RenamePresentationForAsset(const Model& model, std::string_view stableId)
    -> RenamePresentation {
    const auto* asset = FindAsset(model, stableId);
    if (asset == nullptr || !AssetVisibleInContent(model, *asset)) {
        return RenamePresentation::Sources;
    }
    return RenamePresentation::Content;
}

auto RenamePresentationForFolder(const Model& model, std::string_view stableId)
    -> RenamePresentation {
    const auto* folder = FindFolder(model, stableId);
    if (folder == nullptr || folder->parentIndex == kNoFolder) {
        return RenamePresentation::Sources;
    }
    if (model.folders[folder->parentIndex].stableId == model.currentFolderId) {
        return RenamePresentation::Content;
    }
    return RenamePresentation::Sources;
}

auto AssetAllowsInlineRename(const AssetModel& asset) noexcept -> bool {
    return asset.sourceAvailable && !asset.trashed && !asset.sceneOwnedName &&
           asset.parentStableId.empty();
}

auto BeginRenameEnabled(const Model& model) noexcept -> bool {
    const auto* selected = FindAsset(model, model.selectedAssetId);
    if (selected != nullptr) {
        return AssetAllowsInlineRename(*selected);
    }
    const auto* current = FindFolder(model, model.currentFolderId);
    return current != nullptr && current->contentFolder;
}

auto ProjectFolders(const Model& model) -> std::vector<std::size_t> {
    std::vector<std::size_t> projected;
    projected.reserve(model.folders.size());
    for (std::size_t index = 0; index < model.folders.size(); ++index) {
        std::size_t parent = model.folders[index].parentIndex;
        bool visible = true;
        while (parent != kNoFolder) {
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
    return projected;
}

auto ProjectAssets(const Model& model) -> std::vector<std::size_t> {
    std::vector<std::size_t> projected;
    projected.reserve(model.assets.size());
    for (std::size_t index = 0; index < model.assets.size(); ++index) {
        if (AssetVisibleInContent(model, model.assets[index])) {
            projected.push_back(index);
        }
    }
    std::sort(projected.begin(), projected.end(), [&](std::size_t left, std::size_t right) {
        const auto& a = model.assets[left];
        const auto& b = model.assets[right];
        if (model.sort == Sort::Type && a.type != b.type) {
            return a.type < b.type;
        }
        if (a.label != b.label) {
            return NameLess(a.label, b.label, model.sort);
        }
        return a.stableId < b.stableId;
    });
    return projected;
}

auto ProjectChildFolders(const Model& model) -> std::vector<std::size_t> {
    std::vector<std::size_t> projected;
    for (std::size_t index = 0; index < model.folders.size(); ++index) {
        const auto& folder = model.folders[index];
        if (folder.parentIndex != kNoFolder &&
            model.folders[folder.parentIndex].stableId == model.currentFolderId &&
            ContainsCaseInsensitive(folder.label, model.search)) {
            projected.push_back(index);
        }
    }
    std::sort(projected.begin(), projected.end(), [&](std::size_t left, std::size_t right) {
        const auto& a = model.folders[left];
        const auto& b = model.folders[right];
        return a.label != b.label ? NameLess(a.label, b.label, model.sort)
                                  : a.stableId < b.stableId;
    });
    return projected;
}

auto ProjectSourceTreeAssets(const Model& model, std::string_view folderId)
    -> std::vector<std::size_t> {
    std::vector<std::size_t> projected;
    const bool idle = model.filter == Filter::All && model.search.empty();
    for (std::size_t index = 0; index < model.assets.size(); ++index) {
        const auto& asset = model.assets[index];
        if (asset.trashed || asset.parentFolderId != folderId) {
            continue;
        }
        if (idle) {
            if (asset.parentStableId.empty() && AssetMatchesFilter(asset, model.filter)) {
                projected.push_back(index);
            }
            continue;
        }
        if (AssetMatchesQuery(asset, model.filter, model.search)) {
            projected.push_back(index);
        }
    }
    std::sort(projected.begin(), projected.end(), [&](std::size_t left, std::size_t right) {
        const auto& a = model.assets[left];
        const auto& b = model.assets[right];
        return a.label != b.label ? NameLess(a.label, b.label, model.sort)
                                  : a.stableId < b.stableId;
    });
    return projected;
}

auto GroupChildAssets(const Model& model) -> ChildAssetIndex {
    ChildAssetIndex children;
    for (std::size_t index = 0; index < model.assets.size(); ++index) {
        if (model.assets[index].parentStableId.empty()) {
            continue;
        }
        children[model.assets[index].parentStableId].push_back(index);
    }
    for (auto& [parentStableId, indices] : children) {
        std::sort(indices.begin(), indices.end(), [&](std::size_t left, std::size_t right) {
            const auto& a = model.assets[left];
            const auto& b = model.assets[right];
            return a.label != b.label ? NameLess(a.label, b.label, model.sort)
                                      : a.stableId < b.stableId;
        });
    }
    return children;
}

auto RenameEditorStartsHere(const Model& model, RenamePresentation presentation,
                            bool itemVisibleInOtherPresentation) noexcept -> bool {
    return model.editingItemPresentation == presentation || !itemVisibleInOtherPresentation;
}

auto ComputeContentLayout(float availableWidth, float availableHeight, std::size_t itemCount,
                          ViewMode viewMode, ThumbnailSize thumbnailSize,
                          ui_runtime::LayoutScale uiScale) -> Result<ContentLayout> {
    if (!std::isfinite(availableWidth) || !std::isfinite(availableHeight) ||
        availableWidth <= 0.0F || availableHeight < 0.0F || !IsValidViewMode(viewMode) ||
        !IsValidThumbnailSize(thumbnailSize)) {
        return Result<ContentLayout>::Err(ErrorCode::InvalidData,
                                          "Asset browser content layout input is invalid",
                                          ErrorSubsystem::Editor);
    }
    const float scale = uiScale.Value();
    if (scale != 1.0F) {
        DUCT_TRY_ASSIGN(auto unitScale,
                        ui_runtime::ResolveLayoutScale(ui_runtime::UserScale::Percent100));
        auto logical = ComputeContentLayout(availableWidth / scale, availableHeight / scale,
                                            itemCount, viewMode, thumbnailSize, unitScale);
        if (logical.IsErr()) {
            return logical;
        }
        auto scaled = logical.Unwrap();
        scaled.contentWidth *= scale;
        scaled.contentHeight *= scale;
        scaled.itemWidth *= scale;
        scaled.itemHeight *= scale;
        scaled.maxScroll *= scale;
        for (auto& top : scaled.gridRowTop) {
            top *= scale;
        }
        return Result<ContentLayout>::Ok(scaled);
    }

    ContentLayout layout{};
    if (viewMode == ViewMode::List) {
        layout.contentWidth = availableWidth;
        layout.itemWidth = availableWidth;
        layout.itemHeight = kListRowHeight * scale;
        layout.contentHeight = static_cast<float>(itemCount) * layout.itemHeight;
        layout.columns = 1;
    } else {
        layout = ComputeGridMetrics(availableWidth, itemCount, thumbnailSize, scale);
    }

    layout.scrollbarVisible = layout.contentHeight > availableHeight;
    if (layout.scrollbarVisible) {
        const float reservedWidth = std::max(scale, availableWidth - kScrollbarWidth * scale);
        if (viewMode == ViewMode::List) {
            layout.contentWidth = reservedWidth;
            layout.itemWidth = reservedWidth;
        } else {
            layout = ComputeGridMetrics(reservedWidth, itemCount, thumbnailSize, scale);
            layout.scrollbarVisible = true;
        }
    }
    layout.maxScroll = std::max(0.0F, layout.contentHeight - availableHeight);
    return Result<ContentLayout>::Ok(layout);
}

auto ComputeSourceLayout(float availableWidth, float availableHeight,
                         std::size_t visibleFolderCount, ui_runtime::LayoutScale uiScale)
    -> Result<SourceLayout> {
    if (!std::isfinite(availableWidth) || !std::isfinite(availableHeight) ||
        availableWidth <= 0.0F || availableHeight < 0.0F) {
        return Result<SourceLayout>::Err(ErrorCode::InvalidData,
                                         "Asset browser source layout input is invalid",
                                         ErrorSubsystem::Editor);
    }
    const float scale = uiScale.Value();
    if (scale != 1.0F) {
        DUCT_TRY_ASSIGN(auto unitScale,
                        ui_runtime::ResolveLayoutScale(ui_runtime::UserScale::Percent100));
        auto logical = ComputeSourceLayout(availableWidth / scale, availableHeight / scale,
                                           visibleFolderCount, unitScale);
        if (logical.IsErr()) {
            return logical;
        }
        auto scaled = logical.Unwrap();
        scaled.contentHeight *= scale;
        scaled.rowWidth *= scale;
        scaled.maxScroll *= scale;
        return Result<SourceLayout>::Ok(scaled);
    }
    SourceLayout layout{};
    layout.contentHeight = static_cast<float>(visibleFolderCount) * kSourceRowHeight * scale;
    layout.scrollbarVisible = layout.contentHeight > availableHeight;
    layout.rowWidth = std::max(
        scale, availableWidth - scale - (layout.scrollbarVisible ? kScrollbarWidth * scale : 0.0F));
    layout.maxScroll = std::max(0.0F, layout.contentHeight - availableHeight);
    return Result<SourceLayout>::Ok(layout);
}

auto ComputeToolbarLayout(const dgui::Rect& toolbar, ui_runtime::LayoutScale uiScale)
    -> Result<ToolbarLayout> {
    if (!dgui::IsFiniteNonEmptyRect(toolbar)) {
        return Result<ToolbarLayout>::Err(ErrorCode::InvalidData,
                                          "Asset browser toolbar layout input is invalid",
                                          ErrorSubsystem::Editor);
    }
    const float scale = uiScale.Value();
    if (scale != 1.0F) {
        DUCT_TRY_ASSIGN(auto unitScale,
                        ui_runtime::ResolveLayoutScale(ui_runtime::UserScale::Percent100));
        auto logical =
            ComputeToolbarLayout({.min = {.x = toolbar.min.x / scale, .y = toolbar.min.y / scale},
                                  .max = {.x = toolbar.max.x / scale, .y = toolbar.max.y / scale}},
                                 unitScale);
        if (logical.IsErr()) {
            return logical;
        }
        auto scaled = logical.Unwrap();
        const auto scaleRect = [scale](dgui::Rect& rect) {
            rect.min.x *= scale;
            rect.min.y *= scale;
            rect.max.x *= scale;
            rect.max.y *= scale;
        };
        scaleRect(scaled.search);
        scaleRect(scaled.filter);
        scaleRect(scaled.sort);
        scaleRect(scaled.grid);
        scaleRect(scaled.list);
        scaleRect(scaled.size);
        return Result<ToolbarLayout>::Ok(scaled);
    }

    const float height = 24.0F * scale;
    const float gap = 4.0F * scale;
    const bool compact = toolbar.Width() < 850.0F * scale;
    const float searchWidth = (compact ? 100.0F : 150.0F) * scale;
    const float filterWidth = 30.0F * scale;
    const float sortWidth = (compact ? 82.0F : 98.0F) * scale;
    const float viewWidth = (compact ? 26.0F : 28.0F) * scale;
    const float sizeWidth = (compact ? 58.0F : 74.0F) * scale;
    const float controlsWidth =
        searchWidth + filterWidth + sortWidth + viewWidth * 2.0F + sizeWidth + gap * 5.0F;
    float x = std::max(toolbar.min.x + 6.0F * scale, toolbar.max.x - controlsWidth - 6.0F * scale);
    const float y = toolbar.min.y + 3.0F * scale;

    ToolbarLayout layout{};
    layout.compact = compact;
    layout.search = MakeRect(x, y, searchWidth, height);
    x += searchWidth + gap;
    layout.filter = MakeRect(x, y, filterWidth, height);
    x += filterWidth + gap;
    layout.sort = MakeRect(x, y, sortWidth, height);
    x += sortWidth + gap;
    layout.grid = MakeRect(x, y, viewWidth, height);
    x += viewWidth + gap;
    layout.list = MakeRect(x, y, viewWidth, height);
    x += viewWidth + gap;
    layout.size = MakeRect(x, y, sizeWidth, height);
    return Result<ToolbarLayout>::Ok(layout);
}

auto CollapseBreadcrumb(std::span<const float> segmentWidths, float separatorWidth,
                        float ellipsisWidth, float availableWidth) noexcept -> BreadcrumbCollapse {
    if (segmentWidths.size() <= 1) {
        return {};
    }
    float width = separatorWidth * static_cast<float>(segmentWidths.size() - 1);
    for (const float segmentWidth : segmentWidths) {
        width += segmentWidth;
    }
    if (width <= availableWidth) {
        return {};
    }
    BreadcrumbCollapse collapse{.hiddenBegin = 1, .hiddenEnd = 1};
    width += ellipsisWidth + separatorWidth;
    while (collapse.hiddenEnd < segmentWidths.size() - 1) {
        width -= segmentWidths[collapse.hiddenEnd] + separatorWidth;
        ++collapse.hiddenEnd;
        if (width <= availableWidth) {
            return collapse;
        }
    }
    collapse.hiddenBegin = 0;
    return collapse;
}

auto ComputeSplitLayout(float bodyWidth, float preferredSourcesWidth, bool sourcesOpen,
                        ui_runtime::LayoutScale uiScale) -> Result<SplitLayout> {
    if (!std::isfinite(bodyWidth) || !std::isfinite(preferredSourcesWidth) || bodyWidth <= 0.0F ||
        preferredSourcesWidth < 0.0F) {
        return Result<SplitLayout>::Err(ErrorCode::InvalidData,
                                        "Asset browser split layout input is invalid",
                                        ErrorSubsystem::Editor);
    }
    const float scale = uiScale.Value();
    if (scale != 1.0F) {
        DUCT_TRY_ASSIGN(auto unitScale,
                        ui_runtime::ResolveLayoutScale(ui_runtime::UserScale::Percent100));
        auto logical = ComputeSplitLayout(bodyWidth / scale, preferredSourcesWidth / scale,
                                          sourcesOpen, unitScale);
        if (logical.IsErr()) {
            return logical;
        }
        auto scaled = logical.Unwrap();
        scaled.maximumSourcesWidth *= scale;
        scaled.effectiveSourcesWidth *= scale;
        scaled.sourcesWidth *= scale;
        scaled.contentWidth *= scale;
        return Result<SplitLayout>::Ok(scaled);
    }
    SplitLayout layout{};
    const float minimumSourcesWidth = 180.0F * scale;
    layout.maximumSourcesWidth =
        std::max(minimumSourcesWidth, std::min(360.0F * scale, bodyWidth - 260.0F * scale));
    layout.effectiveSourcesWidth =
        std::clamp(preferredSourcesWidth, minimumSourcesWidth, layout.maximumSourcesWidth);
    layout.sourcesWidth = sourcesOpen ? layout.effectiveSourcesWidth : 0.0F;
    layout.contentWidth = std::max(0.0F, bodyWidth - layout.sourcesWidth);
    return Result<SplitLayout>::Ok(layout);
}

} // namespace duct::editor::asset_browser
