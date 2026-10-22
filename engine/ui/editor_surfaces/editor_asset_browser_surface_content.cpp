#include "engine/ui/editor_surfaces/editor_asset_browser_surface_internal.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::asset_browser {

namespace {

[[nodiscard]] auto DrawAssetPreview(DrawContext& context, const Rect& preview,
                                    const AssetModel& asset) -> Result<void> {
    DUCT_TRY(Fill(context, preview, context.desc.style.thumbnail, Scaled(context, 3.0F)));
    if (asset.thumbnail.state == ThumbnailState::Ready) {
        const float ratio = asset.thumbnail.aspectRatio;
        const float width = std::min(preview.width, preview.height * ratio);
        const float height = width / ratio;
        const dgui::Vec2 min{preview.x + (preview.width - width) * 0.5F,
                             preview.y + (preview.height - height) * 0.5F};
        return context.canvas.AddImage(asset.thumbnail.texture, min,
                                       {min.x + width, min.y + height}, asset.thumbnail.uv,
                                       0xFFFFFFFFU);
    }
    const dgui::Vec2 center{.x = preview.x + preview.width * 0.5F,
                            .y = preview.y + preview.height * 0.5F};
    switch (asset.preview) {
    case PreviewKind::Material:
        DUCT_TRY(context.canvas.AddCircleFilled(center, Scaled(context, 22.0F),
                                                context.desc.style.materialBase, 32));
        DUCT_TRY(context.canvas.AddCircleFilled(
            {.x = center.x - Scaled(context, 3.0F), .y = center.y - Scaled(context, 4.0F)},
            Scaled(context, 16.0F), context.desc.style.materialMid, 32));
        return context.canvas.AddCircleFilled(
            {.x = center.x - Scaled(context, 7.0F), .y = center.y - Scaled(context, 8.0F)},
            Scaled(context, 6.0F), context.desc.style.materialHighlight, 24);
    case PreviewKind::Texture: {
        DUCT_TRY(Fill(
            context,
            {preview.x + preview.width * 0.42F, preview.y + context.scale.Value(),
             preview.width * 0.58F - context.scale.Value(), preview.height - Scaled(context, 2.0F)},
            dgui::WithAlpha(context.desc.style.textureNeutral, 190), Scaled(context, 2.0F)));
        for (int line = 1; line < 4; ++line) {
            const float lineX = preview.x + preview.width * static_cast<float>(line) / 4.0F;
            DUCT_TRY(VerticalLine(context, lineX, preview.y + Scaled(context, 3.0F),
                                  preview.y + preview.height - Scaled(context, 3.0F),
                                  dgui::WithAlpha(context.desc.style.borderStrong, 80)));
        }
        return Result<void>::Ok();
    }
    case PreviewKind::Mesh:
    case PreviewKind::Prefab: {
        const auto strip = asset.preview == PreviewKind::Mesh ? context.desc.style.meshStrip
                                                              : context.desc.style.prefabStrip;
        DUCT_TRY(Fill(context,
                      {preview.x, preview.y + preview.height - Scaled(context, 3.0F), preview.width,
                       Scaled(context, 3.0F)},
                      strip));
        return Icon(context, asset.icon,
                    {center.x - Scaled(context, 16.0F), center.y - Scaled(context, 18.0F),
                     Scaled(context, 32.0F), Scaled(context, 32.0F)},
                    0xFFFFFFFFU);
    }
    case PreviewKind::Scene:
    case PreviewKind::Generic:
        return Icon(context, asset.icon,
                    {center.x - Scaled(context, 16.0F), center.y - Scaled(context, 18.0F),
                     Scaled(context, 32.0F), Scaled(context, 32.0F)},
                    context.desc.style.textSecondary);
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Asset preview kind is invalid",
                             ErrorSubsystem::Editor);
}

struct ListColumn {
    float offset;
    float width;
};

// Fractions of the row width for Name, Type, Size, Modified, and Status.
constexpr std::array<ListColumn, 5> kListColumns{{
    {0.0F, 0.32F},
    {0.32F, 0.16F},
    {0.48F, 0.10F},
    {0.58F, 0.20F},
    {0.78F, 0.22F},
}};

[[nodiscard]] auto ListColumnRect(const Rect& row, std::size_t column) noexcept -> Rect {
    const ListColumn& fraction = kListColumns[column];
    return {row.x + row.width * fraction.offset, row.y, row.width * fraction.width, row.height};
}

[[nodiscard]] auto DrawContentHeader(DrawContext& context, const Rect& content,
                                     std::size_t assetCount, std::size_t folderCount)
    -> Result<float> {
    const bool list = context.desc.model.viewMode == ViewMode::List;
    const float headerHeight = Scaled(context, list ? 50.0F : 25.0F);
    const Rect header{content.x, content.y, content.width, headerHeight};
    const Rect titleRow{header.x, header.y, header.width, Scaled(context, 25.0F)};
    DUCT_TRY(Fill(context, header, context.desc.style.browser));
    float countLabelOffset = 9.0F;
    if (!context.desc.uiState.sourcesOpen) {
        const Rect expand{titleRow.x + Scaled(context, 4.0F), titleRow.y + Scaled(context, 3.0F),
                          Scaled(context, 19.0F), Scaled(context, 19.0F)};
        DUCT_TRY_ASSIGN(auto interaction,
                        Hit(context, "editor.asset_browser.sources.expand", expand));
        if (interaction.hovered) {
            DUCT_TRY(Fill(context, expand, context.desc.style.raisedHover, Scaled(context, 2.0F)));
        }
        DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorChevronRight,
                      {expand.x + Scaled(context, 4.0F), expand.y + Scaled(context, 4.0F),
                       Scaled(context, 11.0F), Scaled(context, 11.0F)},
                      context.desc.style.textSecondary));
        if (interaction.pressed) {
            context.result.intents.emplace_back(SetSourcesOpenIntent{.open = true});
        }
        DUCT_TRY(VerticalLine(context, titleRow.x + Scaled(context, 28.0F),
                              titleRow.y + Scaled(context, 4.0F),
                              titleRow.y + titleRow.height - Scaled(context, 4.0F),
                              dgui::WithAlpha(context.desc.style.divider, 128)));
        countLabelOffset = 36.0F;
    }
    DUCT_TRY_ASSIGN(auto currentFolder, CurrentFolderIndex(context.desc.model));
    const std::string countLabel = std::string(context.desc.model.folders[currentFolder].label) +
                                   " · " + std::to_string(folderCount) + " folders · " +
                                   std::to_string(assetCount) + " assets";
    const auto* selected = FindAsset(context.desc.model, context.desc.model.selectedAssetId);
    const auto location = selected == nullptr                 ? std::string_view{}
                          : selected->displayLocation.empty() ? selected->sourcePath
                                                              : selected->displayLocation;
    const bool hasPath = !location.empty();
    DUCT_TRY_ASSIGN(auto countSize, Measure(context, context.desc.fonts.body, countLabel));
    const float countWidth = hasPath
                                 ? std::min(titleRow.width * 0.5F,
                                            countSize.x + Scaled(context, countLabelOffset + 9.0F))
                                 : titleRow.width;
    DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body,
                                {titleRow.x, titleRow.y, countWidth, titleRow.height}, countLabel,
                                context.desc.style.textSecondary, countLabelOffset));
    const float pathWidth = titleRow.width - countWidth - Scaled(context, 9.0F);
    if (hasPath && pathWidth > 0.0F) {
        DUCT_TRY_ASSIGN(auto path,
                        context.canvas.ElideText(context.desc.fonts.body, location, pathWidth,
                                                 dgui::TextElideMode::Middle));
        DUCT_TRY_ASSIGN(auto pathSize, Measure(context, context.desc.fonts.body, path.text));
        DUCT_TRY(
            TextVerticalCenter(context, context.desc.fonts.body,
                               {titleRow.x + titleRow.width - Scaled(context, 9.0F) - pathSize.x,
                                titleRow.y, pathSize.x, titleRow.height},
                               path.text, context.desc.style.textSecondary, 0.0F));
    }
    if (list) {
        const Rect columns{titleRow.x, titleRow.y + titleRow.height, titleRow.width,
                           Scaled(context, 25.0F)};
        DUCT_TRY(HorizontalLine(context, columns.x, columns.x + columns.width, columns.y,
                                dgui::WithAlpha(context.desc.style.divider, 96)));
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation,
                                    ListColumnRect(columns, 0), "Name",
                                    context.desc.style.textMuted, 9.0F));
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation,
                                    ListColumnRect(columns, 1), "Type",
                                    context.desc.style.textMuted, 0.0F));
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation,
                                    ListColumnRect(columns, 2), "Size",
                                    context.desc.style.textMuted, 0.0F));
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation,
                                    ListColumnRect(columns, 3), "Modified",
                                    context.desc.style.textMuted, 0.0F));
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation,
                                    ListColumnRect(columns, 4), "Status",
                                    context.desc.style.textMuted, 0.0F));
    }
    return Result<float>::Ok(headerHeight);
}

[[nodiscard]] auto LocationCaption(std::string_view folderRelativePath) -> std::string {
    if (folderRelativePath.empty()) {
        return {};
    }
    return std::string(folderRelativePath) + "/";
}

[[nodiscard]] auto DrawAssetExpandControl(DrawContext& context, const Rect& rect,
                                          const AssetModel& asset, bool popupOpen) -> Result<bool> {
    if (asset.childCount == 0 || !IsUnfiltered(context.desc.model)) {
        return Result<bool>::Ok(false);
    }
    const std::string id = "editor.asset_browser.asset.expand." + std::string(asset.stableId);
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, rect, popupOpen));
    if (interaction.pressed) {
        context.result.intents.emplace_back(SetAssetExpandedIntent{
            .stableId = std::string(asset.stableId), .expanded = !asset.expanded});
    }
    return Result<bool>::Ok(interaction.pressed);
}

[[nodiscard]] auto PaintAssetExpandIcon(DrawContext& context, const Rect& rect,
                                        const AssetModel& asset, dgui::Color color)
    -> Result<void> {
    if (asset.childCount == 0 || !IsUnfiltered(context.desc.model)) {
        return Result<void>::Ok();
    }
    return Icon(context,
                asset.expanded ? ui_theme::EditorIconRole::EditorChevronDown
                               : ui_theme::EditorIconRole::EditorChevronRight,
                rect, color);
}

void ApplyAssetEntryInput(DrawContext& context, const AssetModel& asset, bool pressed,
                          bool contextPressed, bool expandClicked,
                          RenamePresentation presentation) {
    if (!expandClicked && (pressed || contextPressed)) {
        context.result.intents.emplace_back(
            SelectAssetIntent{.stableId = std::string(asset.stableId)});
    }
    if (contextPressed) {
        RequestContextMenu(context, ContextMenuKind::Asset, presentation,
                           std::string(asset.stableId));
    }
}

[[nodiscard]] auto PublishAssetDrag(DrawContext& context, const AssetModel& asset, bool popupOpen)
    -> Result<void> {
    if (!asset.dragPayload || !context.desc.interactionEnabled || popupOpen) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(
        auto dragging,
        context.canvas.PublishDragDropSource(
            kAssetDragPayloadType, std::as_bytes(std::span(&*asset.dragPayload, 1)), asset.label));
    (void)dragging;
    return Result<void>::Ok();
}

[[nodiscard]] auto SourceTreeShowsItem(const DrawContext& context, std::string_view stableId)
    -> bool {
    return std::ranges::any_of(context.sourceTreeRows, [&](const SourceTreeRow& row) {
        return (row.folder ? context.desc.model.folders[row.index].stableId
                           : context.desc.model.assets[row.index].stableId) == stableId;
    });
}

[[nodiscard]] auto ContentOwnsRenameEditor(DrawContext& context, const AssetModel& asset) noexcept
    -> bool {
    return RenameEditorStartsHere(context.desc.model, RenamePresentation::Content,
                                  SourceTreeShowsItem(context, asset.stableId));
}

struct AssetEntryDraw {
    bool hovered = false;
    bool selected = false;
    bool editing = false;
    bool ownsRenameEditor = false;
};

[[nodiscard]] auto DrawAssetEntry(DrawContext& context, const AssetModel& asset, const Rect& rect,
                                  std::string_view hitId, const Rect& expandRect, bool popupOpen,
                                  RenamePresentation presentation) -> Result<AssetEntryDraw> {
    const bool editing = asset.stableId == context.desc.model.editingItemId;
    AssetEntryDraw drawn{
        .selected = asset.stableId == context.desc.model.selectedAssetId,
        .editing = editing,
        .ownsRenameEditor = editing && ContentOwnsRenameEditor(context, asset),
    };
    DUCT_TRY_ASSIGN(const bool expandClicked,
                    DrawAssetExpandControl(context, expandRect, asset, popupOpen));
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, hitId, rect, popupOpen || drawn.editing));
    drawn.hovered = interaction.hovered;
    DUCT_TRY(PublishAssetDrag(context, asset, popupOpen));
    ApplyAssetEntryInput(context, asset, interaction.pressed, interaction.contextPressed,
                         expandClicked, presentation);
    return Result<AssetEntryDraw>::Ok(drawn);
}

struct ContentItem {
    bool folder = false;
    std::size_t index = 0;
    bool childRow = false;
};

[[nodiscard]] auto BuildContentItems(const Model& model, std::span<const std::size_t> folders,
                                     std::span<const std::size_t> assets,
                                     const ChildAssetIndex& childAssets)
    -> std::vector<ContentItem> {
    std::vector<ContentItem> items;
    items.reserve(folders.size() + assets.size());
    for (const auto folder : folders) {
        items.push_back({.folder = true, .index = folder});
    }
    const bool attachChildren = IsUnfiltered(model);
    for (const auto assetIndex : assets) {
        items.push_back({.index = assetIndex});
        if (!attachChildren) {
            continue;
        }
        const auto& parent = model.assets[assetIndex];
        if (!parent.expanded || parent.childCount == 0) {
            continue;
        }
        for (const auto child : FindChildAssetIndices(childAssets, parent.stableId)) {
            items.push_back({.index = child, .childRow = true});
        }
    }
    return items;
}

[[nodiscard]] auto DrawFolderEntry(DrawContext& context, const Rect& rect, std::size_t folderIndex,
                                   bool grid, bool disabled) -> Result<void> {
    const auto& folder = context.desc.model.folders[folderIndex];
    const auto id = "editor.asset_browser.folder.entry." + std::string(folder.stableId);
    const bool editing = folder.stableId == context.desc.model.editingItemId;
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, rect, disabled || editing));
    if (!editing) {
        if (interaction.contextPressed) {
            context.result.intents.emplace_back(
                SelectFolderIntent{.stableId = std::string(folder.stableId)});
            if (folder.contentFolder) {
                RequestContextMenu(context, ContextMenuKind::Folder, RenamePresentation::Content,
                                   std::string(folder.stableId));
            }
        } else if (interaction.doublePressed) {
            context.result.intents.emplace_back(
                NavigateFolderIntent{.stableId = std::string(folder.stableId)});
        } else if (interaction.pressed) {
            context.result.intents.emplace_back(
                SelectFolderIntent{.stableId = std::string(folder.stableId)});
        }
    }
    const bool selected = FolderShowsSelectionChrome(context.desc.model, folder.stableId);
    if (grid) {
        DUCT_TRY(Fill(context, rect,
                      selected ? context.desc.style.surfaceSelected
                               : (interaction.hovered ? context.desc.style.raisedHover
                                                      : context.desc.style.canvas),
                      Scaled(context, 4.0F)));
        if (selected) {
            DUCT_TRY(Stroke(context, rect, context.desc.style.accent, Scaled(context, 4.0F),
                            Scaled(context, 1.5F)));
        }
    } else {
        DUCT_TRY(DrawRowBackground(context, rect, selected, interaction.hovered));
    }
    DUCT_TRY_ASSIGN(auto clip, context.canvas.BeginClipScope({.min = Min(rect), .max = Max(rect)}));
    if (grid) {
        const float previewHeight =
            std::max(Scaled(context, 38.0F), rect.height - Scaled(context, 38.0F));
        const float iconSize = Scaled(context, 48.0F);
        DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorAssetFolderPreview,
                      {rect.x + (rect.width - iconSize) * 0.5F,
                       rect.y + (previewHeight - iconSize) * 0.5F, iconSize, iconSize},
                      context.desc.style.folder));
        const Rect nameRect{rect.x + Scaled(context, 4.0F),
                            rect.y + previewHeight + Scaled(context, 4.0F),
                            rect.width - Scaled(context, 8.0F), Scaled(context, 28.0F)};
        if (editing) {
            const bool visibleInTree = SourceTreeShowsItem(context, folder.stableId);
            const bool ownsEditor = RenameEditorStartsHere(
                context.desc.model, RenamePresentation::Content, visibleInTree);
            DUCT_TRY(DrawRenameField(context, nameRect, folder.stableId, context.desc.fonts.body,
                                     ownsEditor));
        } else {
            DUCT_TRY_ASSIGN(auto label,
                            context.canvas.ElideText(context.desc.fonts.body, folder.label,
                                                     rect.width - Scaled(context, 10.0F),
                                                     dgui::TextElideMode::Middle));
            DUCT_TRY_ASSIGN(auto measured, Measure(context, context.desc.fonts.body, label.text));
            DUCT_TRY(Text(context, context.desc.fonts.body,
                          {rect.x + (rect.width - measured.x) * 0.5F,
                           rect.y + previewHeight + Scaled(context, 7.0F)},
                          label.text,
                          selected ? context.desc.style.text : context.desc.style.textSecondary));
        }
    } else {
        DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorAssetFolder,
                      {rect.x + Scaled(context, 8.0F), rect.y + Scaled(context, 4.0F),
                       Scaled(context, 16.0F), Scaled(context, 16.0F)},
                      context.desc.style.folder));
        const Rect nameRect{rect.x + Scaled(context, 28.0F), rect.y + Scaled(context, 2.0F),
                            rect.width * kListColumns[0].width - Scaled(context, 28.0F),
                            rect.height - Scaled(context, 4.0F)};
        if (editing) {
            const bool visibleInTree = SourceTreeShowsItem(context, folder.stableId);
            const bool ownsEditor = RenameEditorStartsHere(
                context.desc.model, RenamePresentation::Content, visibleInTree);
            DUCT_TRY(DrawRenameField(context, nameRect, folder.stableId, context.desc.fonts.body,
                                     ownsEditor));
        } else {
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body, ListColumnRect(rect, 0), folder.label,
                selected ? context.desc.style.text : context.desc.style.textSecondary, 31.0F));
        }
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, ListColumnRect(rect, 1),
                                    "Folder", context.desc.style.textSecondary, 0.0F));
    }
    DUCT_TRY(clip.End());
    return Result<void>::Ok();
}

} // namespace

[[nodiscard]] auto DrawContent(DrawContext& context, const Rect& content,
                               std::span<const std::size_t> assets) -> Result<void> {
    DUCT_TRY(Fill(context, content, context.desc.style.canvas));
    const auto folders = context.contentFolders;
    const auto items = BuildContentItems(context.desc.model, folders, assets, *context.childAssets);
    const auto entryCount = items.size();
    DUCT_TRY_ASSIGN(auto headerHeight,
                    DrawContentHeader(context, content, assets.size(), folders.size()));
    const Rect viewport{content.x, content.y + headerHeight, content.width,
                        std::max(0.0F, content.height - headerHeight)};
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto layout,
                    ComputeContentLayout(viewport.width, viewport.height, entryCount,
                                         context.desc.model.viewMode,
                                         context.desc.model.thumbnailSize, context.scale));
    const float requestedScroll = context.desc.uiState.contentScroll * context.scale.Value();
    float scroll = std::clamp(requestedScroll, 0.0F, layout.maxScroll);
    if (context.desc.interactionEnabled && scroll != requestedScroll) {
        context.result.intents.emplace_back(
            SetContentScrollIntent{.offset = scroll / context.scale.Value()});
    }
    if (context.desc.interactionEnabled && Contains(viewport, context.desc.input.pointerPosition) &&
        context.desc.input.scrollDelta.y != 0.0F) {
        const float next =
            std::clamp(scroll - context.desc.input.scrollDelta.y * Scaled(context, 36.0F), 0.0F,
                       layout.maxScroll);
        if (next != scroll) {
            context.result.intents.emplace_back(
                SetContentScrollIntent{.offset = next / context.scale.Value()});
            scroll = next;
        }
    }

    const Rect itemViewport{viewport.x, viewport.y, layout.contentWidth, viewport.height};
    if (entryCount == 0) {
        const auto emptyMessage =
            context.desc.model.search.empty() && context.desc.model.filter == Filter::All
                ? std::string_view{"This folder is empty."}
                : std::string_view{"No matching items."};
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, itemViewport, emptyMessage,
                                    context.desc.style.textMuted, 12.0F));
    }

    DUCT_TRY_ASSIGN(auto clip, context.canvas.BeginClipScope(
                                   {.min = Min(itemViewport), .max = Max(itemViewport)}));
    const bool popupOpen = context.filterMenuOpen;
    DUCT_TRY_ASSIGN(auto background, Hit(context, "editor.asset_browser.content.background",
                                         itemViewport, popupOpen, true));
    if (background.contextPressed && !context.menuRequest) {
        RequestContextMenu(context, ContextMenuKind::Content, RenamePresentation::Content,
                           std::string(context.desc.model.currentFolderId));
    }
    if (context.desc.model.viewMode == ViewMode::Grid) {
        const float gap = Scaled(context, 10.0F);
        for (std::size_t first = 0; first < entryCount; ++first) {
            if (items[first].folder || items[first].childRow) {
                continue;
            }
            std::size_t last = first;
            while (last + 1 < entryCount && items[last + 1].childRow) {
                ++last;
            }
            if (last == first) {
                continue;
            }
            for (std::size_t row = first / layout.columns; row <= last / layout.columns; ++row) {
                const auto begin = std::max(first, row * layout.columns);
                const auto end = std::min(last, (row + 1) * layout.columns - 1);
                const float x =
                    itemViewport.x + gap +
                    static_cast<float>(begin % layout.columns) * (layout.itemWidth + gap);
                DUCT_TRY(Fill(context,
                              {x - gap * 0.5F,
                               itemViewport.y + layout.gridRowTop[row] - scroll - gap * 0.5F,
                               static_cast<float>(end - begin + 1) * (layout.itemWidth + gap),
                               layout.itemHeight + gap},
                              context.desc.style.browser));
            }
            first = last;
        }
        for (std::size_t visibleIndex = 0; visibleIndex < entryCount; ++visibleIndex) {
            const std::size_t column = visibleIndex % layout.columns;
            const std::size_t rowIndex = visibleIndex / layout.columns;
            const float cardY = itemViewport.y + layout.gridRowTop[rowIndex] - scroll;
            const Rect card{
                itemViewport.x + Scaled(context, 10.0F) +
                    static_cast<float>(column) * (layout.itemWidth + gap),
                cardY,
                layout.itemWidth,
                layout.itemHeight,
            };
            if (card.y + card.height < itemViewport.y ||
                card.y > itemViewport.y + itemViewport.height) {
                continue;
            }
            const auto& item = items[visibleIndex];
            if (item.folder) {
                DUCT_TRY(DrawFolderEntry(context, card, item.index, true, popupOpen));
                continue;
            }
            const auto& asset = context.desc.model.assets[item.index];
            const std::string cardId =
                "editor.asset_browser.asset.card." + std::string(asset.stableId);
            context.result.visibleAssetIds.emplace_back(asset.stableId);
            const float previewHeight =
                std::max(Scaled(context, 38.0F), card.height - Scaled(context, 38.0F));
            const Rect preview{card.x + Scaled(context, 4.0F), card.y + Scaled(context, 4.0F),
                               card.width - Scaled(context, 8.0F), previewHeight};
            const Rect expand{preview.x + Scaled(context, 3.0F), preview.y + Scaled(context, 3.0F),
                              Scaled(context, 16.0F), Scaled(context, 16.0F)};
            DUCT_TRY_ASSIGN(auto entry, DrawAssetEntry(context, asset, card, cardId, expand,
                                                       popupOpen, RenamePresentation::Content));
            const bool selected = entry.selected;
            const bool editing = entry.editing;
            DUCT_TRY(Fill(context, card,
                          selected ? context.desc.style.surfaceSelected
                                   : (entry.hovered ? context.desc.style.raisedHover
                                                    : context.desc.style.raised),
                          Scaled(context, 4.0F)));
            if (selected) {
                DUCT_TRY(Stroke(context, card, context.desc.style.accent, Scaled(context, 4.0F),
                                Scaled(context, 1.5F)));
            }
            DUCT_TRY(DrawAssetPreview(context, preview, asset));
            DUCT_TRY_ASSIGN(auto cardClip,
                            context.canvas.BeginClipScope({.min = Min(card), .max = Max(card)}));
            if (editing) {
                const Rect nameRect{card.x + Scaled(context, 5.0F),
                                    card.y + previewHeight + Scaled(context, 4.0F),
                                    card.width - Scaled(context, 10.0F), Scaled(context, 18.0F)};
                DUCT_TRY(DrawRenameField(context, nameRect, asset.stableId, context.desc.fonts.body,
                                         entry.ownsRenameEditor));
            } else {
                DUCT_TRY(
                    Text(context, context.desc.fonts.body,
                         {.x = card.x + Scaled(context, 5.0F),
                          .y = card.y + previewHeight + Scaled(context, 7.0F)},
                         asset.label,
                         selected ? context.desc.style.text : context.desc.style.textSecondary));
            }
            std::string caption = LocationCaption(asset.folderRelativePath);
            if (!caption.empty()) {
                caption += " ";
            }
            caption += asset.status.empty()
                           ? std::string(asset.type)
                           : std::string(asset.type) + " · " + std::string(asset.status);
            DUCT_TRY(Text(context, context.desc.fonts.annotation,
                          {.x = card.x + Scaled(context, 5.0F),
                           .y = card.y + previewHeight + Scaled(context, 22.0F)},
                          caption, context.desc.style.textMuted));
            DUCT_TRY(cardClip.End());
            if (asset.childCount > 0 && IsUnfiltered(context.desc.model)) {
                DUCT_TRY(Fill(context, expand, context.desc.style.raised, Scaled(context, 3.0F)));
                DUCT_TRY(PaintAssetExpandIcon(context,
                                              {expand.x + Scaled(context, 2.0F),
                                               expand.y + Scaled(context, 2.0F),
                                               Scaled(context, 12.0F), Scaled(context, 12.0F)},
                                              asset, context.desc.style.textSecondary));
            }
        }
    } else {
        for (std::size_t visibleIndex = 0; visibleIndex < entryCount; ++visibleIndex) {
            const Rect row{itemViewport.x,
                           itemViewport.y + static_cast<float>(visibleIndex) * layout.itemHeight -
                               scroll,
                           itemViewport.width, layout.itemHeight};
            if (row.y + row.height < itemViewport.y ||
                row.y > itemViewport.y + itemViewport.height) {
                continue;
            }
            const auto& item = items[visibleIndex];
            if (item.folder) {
                DUCT_TRY(DrawFolderEntry(context, row, item.index, false, popupOpen));
                continue;
            }
            const auto& asset = context.desc.model.assets[item.index];
            const std::string rowId =
                "editor.asset_browser.asset.row." + std::string(asset.stableId);
            const float indent = item.childRow ? 16.0F : 0.0F;
            const Rect expand{row.x + Scaled(context, 4.0F + indent), row.y + Scaled(context, 6.0F),
                              Scaled(context, 12.0F), Scaled(context, 12.0F)};
            DUCT_TRY_ASSIGN(auto entry, DrawAssetEntry(context, asset, row, rowId, expand,
                                                       popupOpen, RenamePresentation::Content));
            const bool selected = entry.selected;
            DUCT_TRY(DrawRowBackground(context, row, selected, entry.hovered));
            DUCT_TRY(PaintAssetExpandIcon(context, expand, asset, context.desc.style.textMuted));
            const float iconX =
                8.0F + indent +
                (asset.childCount > 0 && IsUnfiltered(context.desc.model) ? 12.0F : 0.0F);
            DUCT_TRY(Icon(context, asset.icon,
                          {row.x + Scaled(context, iconX), row.y + Scaled(context, 4.0F),
                           Scaled(context, 16.0F), Scaled(context, 16.0F)},
                          selected ? context.desc.style.text : 0xFFFFFFFFU));
            const auto location = LocationCaption(asset.folderRelativePath);
            if (entry.editing && !item.childRow) {
                const Rect nameRect{
                    row.x + Scaled(context, 15.0F + iconX), row.y + Scaled(context, 1.0F),
                    row.width * kListColumns[0].width - Scaled(context, 15.0F + iconX),
                    row.height - Scaled(context, 2.0F)};
                DUCT_TRY(DrawRenameField(context, nameRect, asset.stableId, context.desc.fonts.body,
                                         entry.ownsRenameEditor));
            } else {
                DUCT_TRY(TextVerticalCenter(
                    context, context.desc.fonts.body, ListColumnRect(row, 0), asset.label,
                    selected ? context.desc.style.text : context.desc.style.textSecondary,
                    15.0F + iconX));
            }
            std::string typeCaption =
                location.empty() ? std::string(asset.type) : location + std::string(asset.type);
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, ListColumnRect(row, 1),
                                        typeCaption, context.desc.style.textSecondary, 0.0F));
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, ListColumnRect(row, 2),
                                        asset.size, context.desc.style.textMuted, 0.0F));
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, ListColumnRect(row, 3),
                                        asset.modified, context.desc.style.textMuted, 0.0F));
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, ListColumnRect(row, 4),
                                        asset.status, context.desc.style.textSecondary, 0.0F));
            DUCT_TRY(HorizontalLine(context, row.x, row.x + row.width,
                                    row.y + row.height - context.scale.Value(),
                                    dgui::WithAlpha(context.desc.style.divider, 80)));
        }
    }
    DUCT_TRY(clip.End());
    if (layout.scrollbarVisible) {
        const float scrollbarWidth = std::max(
            context.scale.Value(), viewport.width - layout.contentWidth - context.scale.Value());
        const Rect scrollbarGutter{viewport.x + layout.contentWidth, viewport.y, scrollbarWidth,
                                   viewport.height};
        DUCT_TRY_ASSIGN(
            auto scrollbar,
            editor_widgets::Scrollbar(context.dguiContext, context.canvas,
                                      {.id = {.value = "editor.asset_browser.content_scroll.thumb"},
                                       .rect = ToDguiRect(scrollbarGutter),
                                       .kind = editor_widgets::ScrollbarKind::AssetBrowser,
                                       .contentHeight = layout.contentHeight,
                                       .offset = scroll,
                                       .dragDeltaY = context.desc.input.pointerDelta.y,
                                       .scale = context.scale,
                                       .interactionEnabled = context.desc.interactionEnabled}));
        if (scrollbar.offsetChanged) {
            context.result.intents.emplace_back(
                SetContentScrollIntent{.offset = scrollbar.offset / context.scale.Value()});
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::asset_browser
