#include "engine/ui/editor_surfaces/editor_asset_browser_surface_internal.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor::asset_browser {

[[nodiscard]] auto BuildSourceTreeRows(const Model& model,
                                       std::span<const std::size_t> visibleFolders,
                                       const ChildAssetIndex& childAssets)
    -> std::vector<SourceTreeRow> {
    std::vector<SourceTreeRow> rows;
    rows.reserve(visibleFolders.size() * 2);
    const bool idle = model.filter == Filter::All && model.search.empty();
    for (const auto folderIndex : visibleFolders) {
        const auto& folder = model.folders[folderIndex];
        rows.push_back(
            {.folder = true, .index = folderIndex, .depth = static_cast<float>(folder.depth)});
        if (!folder.expanded) {
            continue;
        }
        const auto children = ProjectSourceTreeAssets(model, folder.stableId);
        for (const auto child : children) {
            const auto& asset = model.assets[child];
            rows.push_back({.folder = false, .index = child, .depth = folder.depth + 1.0F});
            if (!idle || !asset.expanded) {
                continue;
            }
            const auto grandchildren = FindChildAssetIndices(childAssets, asset.stableId);
            for (const auto grandchild : grandchildren) {
                if (model.assets[grandchild].trashed) {
                    continue;
                }
                rows.push_back(
                    {.folder = false, .index = grandchild, .depth = folder.depth + 2.0F});
            }
        }
    }
    return rows;
}

[[nodiscard]] auto DrawSourceTree(DrawContext& context, const Rect& tree,
                                  std::span<const std::size_t> visibleAssets) -> Result<void> {
    DUCT_TRY(Fill(context, tree, context.desc.style.browser));
    const Rect header{tree.x, tree.y, tree.width, Scaled(context, 25.0F)};
    DUCT_TRY_ASSIGN(auto headerInteraction,
                    Hit(context, "editor.asset_browser.sources.toggle", header));
    if (headerInteraction.pressed) {
        context.result.intents.emplace_back(SetSourcesOpenIntent{.open = false});
    }
    DUCT_TRY(Text(context, context.desc.fonts.annotation,
                  {.x = tree.x + Scaled(context, 9.0F), .y = tree.y + Scaled(context, 8.0F)},
                  "SOURCES", context.desc.style.textMuted));
    DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorChevronLeft,
                  {tree.x + tree.width - Scaled(context, 19.0F), tree.y + Scaled(context, 7.0F),
                   Scaled(context, 11.0F), Scaled(context, 11.0F)},
                  context.desc.style.textSecondary));

    const Rect viewport{tree.x, tree.y + Scaled(context, 25.0F), tree.width,
                        std::max(0.0F, tree.height - Scaled(context, 25.0F))};
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return Result<void>::Ok();
    }
    const auto& rows = context.sourceTreeRows;
    DUCT_TRY_ASSIGN(auto layout,
                    ComputeSourceLayout(tree.width, viewport.height, rows.size(), context.scale));
    const float requestedScroll = context.desc.uiState.sourceScroll * context.scale.Value();
    float scroll = std::clamp(requestedScroll, 0.0F, layout.maxScroll);
    if (context.desc.interactionEnabled && scroll != requestedScroll) {
        context.result.intents.emplace_back(
            SetSourceScrollIntent{.offset = scroll / context.scale.Value()});
    }
    if (context.desc.interactionEnabled && Contains(viewport, context.desc.input.pointerPosition) &&
        context.desc.input.scrollDelta.y != 0.0F) {
        const float next =
            std::clamp(scroll - context.desc.input.scrollDelta.y * Scaled(context, 28.0F), 0.0F,
                       layout.maxScroll);
        if (next != scroll) {
            context.result.intents.emplace_back(
                SetSourceScrollIntent{.offset = next / context.scale.Value()});
            scroll = next;
        }
    }

    DUCT_TRY_ASSIGN(auto clip,
                    context.canvas.BeginClipScope({.min = Min(viewport), .max = Max(viewport)}));
    const bool popupOpen = context.filterMenuOpen;
    for (std::size_t rowIndex = 0; rowIndex < rows.size(); ++rowIndex) {
        const auto& treeRow = rows[rowIndex];
        const float rowY =
            viewport.y + static_cast<float>(rowIndex) * Scaled(context, 29.0F) - scroll;
        const Rect row{tree.x + Scaled(context, 3.0F), rowY,
                       layout.rowWidth - Scaled(context, 6.0F), Scaled(context, 28.0F)};
        if (row.y + row.height < viewport.y || row.y > viewport.y + viewport.height) {
            continue;
        }
        if (!treeRow.folder) {
            const auto& asset = context.desc.model.assets[treeRow.index];
            const bool editing = asset.stableId == context.desc.model.editingItemId;
            const std::string rowId =
                "editor.asset_browser.source_asset." + std::string(asset.stableId);
            DUCT_TRY_ASSIGN(auto interaction, Hit(context, rowId, row, popupOpen || editing));
            const bool selected = asset.stableId == context.desc.model.selectedAssetId;
            DUCT_TRY(DrawRowBackground(context, row, selected, interaction.hovered, 1.5F, 1.0F));
            const float indent = Scaled(context, 7.0F + treeRow.depth * 15.0F);
            bool chevronClicked = false;
            if (asset.childCount > 0 && IsUnfiltered(context.desc.model)) {
                const Rect chevron{row.x + indent, row.y + Scaled(context, 8.5F),
                                   Scaled(context, 11.0F), Scaled(context, 11.0F)};
                const std::string chevronId =
                    "editor.asset_browser.source_asset.chevron." + std::string(asset.stableId);
                DUCT_TRY_ASSIGN(auto chevronInteraction,
                                Hit(context, chevronId, chevron, popupOpen));
                chevronClicked = chevronInteraction.pressed;
                if (chevronClicked) {
                    context.result.intents.emplace_back(SetAssetExpandedIntent{
                        .stableId = std::string(asset.stableId), .expanded = !asset.expanded});
                }
                DUCT_TRY(Icon(context,
                              asset.expanded ? ui_theme::EditorIconRole::EditorChevronDown
                                             : ui_theme::EditorIconRole::EditorChevronRight,
                              chevron, context.desc.style.textMuted));
            }
            if (interaction.contextPressed && !chevronClicked) {
                context.result.intents.emplace_back(
                    SelectAssetIntent{.stableId = std::string(asset.stableId)});
                RequestContextMenu(context, ContextMenuKind::Asset, RenamePresentation::Sources,
                                   std::string(asset.stableId));
            } else if (interaction.pressed && !chevronClicked) {
                context.result.intents.emplace_back(
                    SelectAssetIntent{.stableId = std::string(asset.stableId)});
            }
            DUCT_TRY(Icon(context, asset.icon,
                          {row.x + indent + Scaled(context, 16.0F), row.y + Scaled(context, 6.0F),
                           Scaled(context, 16.0F), Scaled(context, 16.0F)},
                          selected ? context.desc.style.text : 0xFFFFFFFFU));
            const float labelInset = 7.0F + treeRow.depth * 15.0F + 41.0F;
            if (editing) {
                const Rect nameRect{row.x + Scaled(context, labelInset),
                                    row.y + Scaled(context, 2.0F),
                                    std::max(0.0F, row.width - Scaled(context, labelInset + 6.0F)),
                                    row.height - Scaled(context, 4.0F)};
                const bool visibleInContent =
                    std::ranges::any_of(visibleAssets, [&](std::size_t index) {
                        return index < context.desc.model.assets.size() &&
                               context.desc.model.assets[index].stableId == asset.stableId;
                    });
                const bool ownsEditor = RenameEditorStartsHere(
                    context.desc.model, RenamePresentation::Sources, visibleInContent);
                DUCT_TRY(DrawRenameField(context, nameRect, asset.stableId, context.desc.fonts.body,
                                         ownsEditor));
            } else {
                DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, row, asset.label,
                                            selected ? context.desc.style.text
                                                     : context.desc.style.textSecondary,
                                            labelInset));
            }
            continue;
        }
        const std::size_t folderIndex = treeRow.index;
        const auto& folder = context.desc.model.folders[folderIndex];
        const std::string rowId = "editor.asset_browser.source." + std::string(folder.stableId);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, rowId, row, popupOpen));
        const bool selected = FolderShowsLocationChrome(context.desc.model, folder.stableId);
        DUCT_TRY(DrawRowBackground(context, row, selected, interaction.hovered, 1.5F, 1.0F));
        const float indent = Scaled(context, 7.0F + static_cast<float>(folder.depth) * 15.0F);
        bool chevronClicked = false;
        if (folder.expandable) {
            const Rect chevron{row.x + indent, row.y + Scaled(context, 8.5F),
                               Scaled(context, 11.0F), Scaled(context, 11.0F)};
            const std::string chevronId =
                "editor.asset_browser.source.chevron." + std::string(folder.stableId);
            DUCT_TRY_ASSIGN(auto chevronInteraction, Hit(context, chevronId, chevron, popupOpen));
            chevronClicked = chevronInteraction.pressed;
            if (chevronClicked) {
                context.result.intents.emplace_back(SetFolderExpandedIntent{
                    .stableId = std::string(folder.stableId), .expanded = !folder.expanded});
            }
            DUCT_TRY(Icon(context,
                          folder.expanded ? ui_theme::EditorIconRole::EditorChevronDown
                                          : ui_theme::EditorIconRole::EditorChevronRight,
                          chevron, context.desc.style.textMuted));
        }
        if (interaction.contextPressed && !chevronClicked) {
            context.result.intents.emplace_back(
                SelectFolderIntent{.stableId = std::string(folder.stableId)});
            if (folder.contentFolder) {
                RequestContextMenu(context, ContextMenuKind::Folder, RenamePresentation::Sources,
                                   std::string(folder.stableId));
            }
        } else if (interaction.pressed && !chevronClicked) {
            context.result.intents.emplace_back(
                NavigateFolderIntent{.stableId = std::string(folder.stableId)});
        }
        DUCT_TRY(Icon(context,
                      folder.contentFolder ? ui_theme::EditorIconRole::EditorAssetFolder
                                           : ui_theme::EditorIconRole::EditorAssetTrash,
                      {row.x + indent + Scaled(context, 16.0F), row.y + Scaled(context, 4.0F),
                       Scaled(context, 20.0F), Scaled(context, 20.0F)},
                      folder.contentFolder ? context.desc.style.folder
                                           : context.desc.style.textSecondary));
        const float labelInset = 7.0F + static_cast<float>(folder.depth) * 15.0F + 41.0F;
        if (folder.stableId == context.desc.model.editingItemId) {
            const Rect nameRect{row.x + Scaled(context, labelInset), row.y + Scaled(context, 2.0F),
                                std::max(0.0F, row.width - Scaled(context, labelInset + 6.0F)),
                                row.height - Scaled(context, 4.0F)};
            const bool visibleInContent = std::ranges::find(context.contentFolders, folderIndex) !=
                                          context.contentFolders.end();
            const bool ownsEditor = RenameEditorStartsHere(
                context.desc.model, RenamePresentation::Sources, visibleInContent);
            DUCT_TRY(DrawRenameField(context, nameRect, folder.stableId, context.desc.fonts.body,
                                     ownsEditor));
        } else {
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body, row, folder.label,
                selected ? context.desc.style.text : context.desc.style.textSecondary, labelInset));
        }
    }
    DUCT_TRY(clip.End());
    if (layout.scrollbarVisible) {
        const Rect scrollbarGutter{tree.x + tree.width - Scaled(context, kScrollbarWidth + 1.0F),
                                   viewport.y, Scaled(context, kScrollbarWidth), viewport.height};
        DUCT_TRY_ASSIGN(
            auto scrollbar,
            editor_widgets::Scrollbar(context.dguiContext, context.canvas,
                                      {.id = {.value = "editor.asset_browser.source_scroll.thumb"},
                                       .rect = ToDguiRect(scrollbarGutter),
                                       .kind = editor_widgets::ScrollbarKind::AssetBrowser,
                                       .contentHeight = layout.contentHeight,
                                       .offset = scroll,
                                       .dragDeltaY = context.desc.input.pointerDelta.y,
                                       .scale = context.scale,
                                       .interactionEnabled = context.desc.interactionEnabled}));
        if (scrollbar.offsetChanged) {
            context.result.intents.emplace_back(
                SetSourceScrollIntent{.offset = scrollbar.offset / context.scale.Value()});
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::asset_browser
