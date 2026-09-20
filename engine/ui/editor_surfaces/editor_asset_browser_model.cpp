#include "engine/ui/editor_surfaces/editor_asset_browser_model.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace duct::editor::asset_browser {

namespace {

constexpr float kScrollbarWidth = 11.0F;
constexpr float kGridGap = 10.0F;
constexpr std::array<float, 3> kThumbnailWidths{88.0F, 112.0F, 140.0F};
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

[[nodiscard]] auto ComputeGridMetrics(float width, std::size_t itemCount,
                                      ThumbnailSize thumbnailSize, float uiScale) -> ContentLayout {
    ContentLayout layout{};
    layout.contentWidth = width;
    layout.itemWidth = kThumbnailWidths[static_cast<std::size_t>(thumbnailSize)] * uiScale;
    layout.itemHeight = layout.itemWidth * 0.62F + 38.0F * uiScale;
    const float gridGap = kGridGap * uiScale;
    const float usableWidth = std::max(layout.itemWidth, layout.contentWidth - 20.0F * uiScale);
    layout.columns = std::max<std::size_t>(
        1, static_cast<std::size_t>((usableWidth + gridGap) / (layout.itemWidth + gridGap)));
    const std::size_t rows = itemCount == 0 ? 0 : (itemCount + layout.columns - 1) / layout.columns;
    layout.contentHeight =
        rows == 0 ? 0.0F
                  : 10.0F * uiScale + static_cast<float>(rows) * (layout.itemHeight + gridGap) -
                        gridGap + 10.0F * uiScale;
    return layout;
}

[[nodiscard]] auto MakeRect(float x, float y, float width, float height) noexcept -> dgui::Rect {
    return {.min = {.x = x, .y = y}, .max = {.x = x + width, .y = y + height}};
}

[[nodiscard]] auto ValidateAssetSpan(std::span<const AssetModel> assets, bool requireParentFolder,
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
        if (requireParentFolder &&
            (asset.parentFolderId.empty() || !folderIds.contains(asset.parentFolderId))) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Asset browser tree assets require a present parent folder",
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
    return AssetMatchesFilter(asset, filter) && (ContainsCaseInsensitive(asset.label, search) ||
                                                 ContainsCaseInsensitive(asset.type, search));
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
    DUCT_TRY(ValidateAssetSpan(model.assets, false, folderIds, assetIds));

    std::unordered_set<std::string_view> treeAssetIds;
    treeAssetIds.reserve(model.treeAssets.size());
    DUCT_TRY(ValidateAssetSpan(model.treeAssets, true, folderIds, treeAssetIds));

    if (!model.editingItemId.empty() && !folderIds.contains(model.editingItemId) &&
        !assetIds.contains(model.editingItemId) && !treeAssetIds.contains(model.editingItemId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Asset browser rename target is not present in the model",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ProjectFolders(const Model& model) -> Result<std::vector<std::size_t>> {
    DUCT_TRY(ValidateModel(model));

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
    return Result<std::vector<std::size_t>>::Ok(std::move(projected));
}

auto ProjectAssets(const Model& model) -> Result<std::vector<std::size_t>> {
    DUCT_TRY(ValidateModel(model));

    std::vector<std::size_t> projected;
    projected.reserve(model.assets.size());
    const bool idle = model.filter == Filter::All && model.search.empty();
    for (std::size_t index = 0; index < model.assets.size(); ++index) {
        const auto& asset = model.assets[index];
        const bool child = !asset.parentStableId.empty();
        if (idle) {
            if (!child && asset.folderRelativePath.empty()) {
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
        if (model.sort == Sort::Type && a.type != b.type) {
            return a.type < b.type;
        }
        if (a.label != b.label) {
            return a.label < b.label;
        }
        return a.stableId < b.stableId;
    });
    return Result<std::vector<std::size_t>>::Ok(std::move(projected));
}

auto ProjectChildFolders(const Model& model) -> Result<std::vector<std::size_t>> {
    DUCT_TRY(ValidateModel(model));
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
        return a.label != b.label ? a.label < b.label : a.stableId < b.stableId;
    });
    return Result<std::vector<std::size_t>>::Ok(std::move(projected));
}

auto ProjectSourceTreeAssets(const Model& model, std::string_view folderId)
    -> std::vector<std::size_t> {
    std::vector<std::size_t> projected;
    const bool idle = model.filter == Filter::All && model.search.empty();
    for (std::size_t index = 0; index < model.treeAssets.size(); ++index) {
        const auto& asset = model.treeAssets[index];
        if (asset.parentFolderId != folderId) {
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
        const auto& a = model.treeAssets[left];
        const auto& b = model.treeAssets[right];
        return a.label != b.label ? a.label < b.label : a.stableId < b.stableId;
    });
    return projected;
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
