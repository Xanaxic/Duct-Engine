#include "engine/ui/editor_surfaces/editor_asset_browser_surface_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::asset_browser {

namespace {

[[nodiscard]] auto DrawButtonTooltip(DrawContext& context, dgui::Id id, const Rect& rect,
                                     const dgui::InteractionResult& hit, std::string_view label,
                                     std::string_view reason = {}) -> Result<void> {
    if (!context.desc.interactionEnabled)
        return Result<void>::Ok();
    const auto anchor = ToDguiRect(rect);
    DUCT_TRY_ASSIGN(const bool hovered, dgui::QueryPointerHover(context.dguiContext, anchor));
    DUCT_TRY_ASSIGN(const bool ready,
                    editor_widgets::TooltipReady(context.dguiContext, id, hovered, hit.focused));
    if (!ready)
        return Result<void>::Ok();
    const auto origin = context.canvas.WindowPosition();
    const auto size = context.canvas.WindowSize();
    return editor_widgets::DrawStandardTooltip(
        context.dguiContext, context.canvas, {.title = label, .hint = reason}, anchor,
        {origin, {origin.x + size.x, origin.y + size.y}}, context.scale);
}

[[nodiscard]] auto ValidateUtilityAction(editor_widgets::ActionSemantics semantics,
                                         const char* owner) -> Result<void> {
    if (semantics.role != editor_widgets::ActionRole::Utility ||
        semantics.effect != editor_widgets::ActionEffect::Normal) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires Utility + Normal semantics",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawCommandButton(DrawContext& context, std::string_view id, const Rect& rect,
                                     ui_theme::EditorIconRole role, std::string_view label,
                                     bool persistentSurface,
                                     editor_widgets::ActionSemantics semantics, bool enabled,
                                     std::string_view disabledReason = {}) -> Result<bool> {
    DUCT_TRY(ValidateUtilityAction(semantics, "Asset Browser command"));
    DUCT_TRY_ASSIGN(
        auto drawn,
        editor_widgets::Button(context.dguiContext, context.canvas,
                               {
                                   .id = {.value = id},
                                   .rect = ToDguiRect(rect),
                                   .kind = editor_widgets::ButtonKind::AssetToolbar,
                                   .semantics = semantics,
                                   .presentation = editor_widgets::ButtonPresentation::IconAndText,
                                   .iconTone = role == ui_theme::EditorIconRole::EditorAssetAdd
                                                   ? editor_widgets::ButtonIconTone::Accent
                                                   : editor_widgets::ButtonIconTone::Inherit,
                                   .label = label,
                                   .iconRole = role,
                                   .fontRole = ui_theme::FontRole::Body,
                                   .disabled = !enabled || !context.desc.interactionEnabled,
                                   .persistentSurface = persistentSurface,
                                   .scale = context.scale,
                               }));
    if (!enabled && !disabledReason.empty())
        DUCT_TRY(DrawButtonTooltip(context, {id}, rect, drawn.interaction, label, disabledReason));
    return Result<bool>::Ok(drawn.clicked);
}

[[nodiscard]] auto DrawNavigationButton(DrawContext& context, std::string_view id, const Rect& rect,
                                        ui_theme::EditorIconRole role, std::string_view name,
                                        editor_widgets::ActionSemantics semantics, bool enabled,
                                        std::string_view reason = {}) -> Result<bool> {
    DUCT_TRY(ValidateUtilityAction(semantics, "Asset Browser navigation"));
    DUCT_TRY_ASSIGN(auto drawn,
                    editor_widgets::Button(
                        context.dguiContext, context.canvas,
                        {
                            .id = {.value = id},
                            .rect = ToDguiRect(rect),
                            .kind = editor_widgets::ButtonKind::AssetToolbar,
                            .semantics = semantics,
                            .presentation = editor_widgets::ButtonPresentation::Icon,
                            .assetTreatment = editor_widgets::ButtonAssetTreatment::Navigation,
                            .iconRole = role,
                            .disabled = !enabled || !context.desc.interactionEnabled,
                            .scale = context.scale,
                        }));
    DUCT_TRY(DrawButtonTooltip(context, {id}, rect, drawn.interaction, name,
                               enabled ? std::string_view{} : reason));
    return Result<bool>::Ok(drawn.clicked);
}

[[nodiscard]] auto DrawIconToggle(DrawContext& context, std::string_view id, const Rect& rect,
                                  ui_theme::EditorIconRole role, std::string_view name, bool active,
                                  editor_widgets::ActionSemantics semantics, bool enabled = true)
    -> Result<bool> {
    DUCT_TRY(ValidateUtilityAction(semantics, "Asset Browser toggle"));
    DUCT_TRY_ASSIGN(
        auto drawn,
        editor_widgets::Button(context.dguiContext, context.canvas,
                               {
                                   .id = {.value = id},
                                   .rect = ToDguiRect(rect),
                                   .kind = editor_widgets::ButtonKind::AssetToolbar,
                                   .semantics = semantics,
                                   .presentation = editor_widgets::ButtonPresentation::Icon,
                                   .assetTreatment = editor_widgets::ButtonAssetTreatment::Toggle,
                                   .iconRole = role,
                                   .selected = active,
                                   .disabled = !enabled || !context.desc.interactionEnabled,
                                   .scale = context.scale,
                               }));
    DUCT_TRY(DrawButtonTooltip(context, {id}, rect, drawn.interaction, name));
    return Result<bool>::Ok(drawn.clicked);
}

[[nodiscard]] auto DrawThumbnailSlider(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, "editor.asset_browser.thumbnail_size", rect));
    const float trackX0 = rect.x + Scaled(context, 10.0F);
    const float trackX1 = rect.x + rect.width - Scaled(context, 10.0F);
    const float trackY = rect.y + rect.height * 0.5F;
    const auto value = static_cast<std::size_t>(context.desc.model.thumbnailSize);
    const float fraction = static_cast<float>(value) / 2.0F;
    const float thumbX = trackX0 + (trackX1 - trackX0) * fraction;
    DUCT_TRY(HorizontalLine(context, trackX0, trackX1, trackY,
                            dgui::WithAlpha(context.desc.style.borderStrong, 190), 2.0F));
    DUCT_TRY(HorizontalLine(context, trackX0, thumbX, trackY, context.desc.style.accent, 2.0F));
    DUCT_TRY(context.canvas.AddCircleFilled(
        {.x = thumbX, .y = trackY}, Scaled(context, interaction.hovered ? 4.0F : 3.5F),
        interaction.active ? context.desc.style.accentHigh : context.desc.style.accent, 16));
    if (interaction.pressed || interaction.active) {
        const float mouseFraction =
            std::clamp((context.desc.input.pointerPosition.x - trackX0) /
                           std::max(context.scale.Value(), trackX1 - trackX0),
                       0.0F, 1.0F);
        const auto next =
            static_cast<ThumbnailSize>(static_cast<std::size_t>(std::lround(mouseFraction * 2.0F)));
        if (next != context.desc.model.thumbnailSize) {
            context.result.intents.emplace_back(SetThumbnailSizeIntent{.thumbnailSize = next});
        }
    }
    DUCT_TRY(DrawButtonTooltip(context, {"editor.asset_browser.thumbnail_size"}, rect, interaction,
                               "Thumbnail Size"));
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawSearch(DrawContext& context, const Rect& search) -> Result<void> {
    std::string searchValue{context.desc.model.search};
    DUCT_TRY_ASSIGN(auto field, editor_widgets::SearchField(
                                    context.dguiContext, context.canvas,
                                    {.id = {.value = "editor.asset_browser.search"},
                                     .rect = ToDguiRect(search),
                                     .kind = editor_widgets::SearchFieldKind::AssetBrowser,
                                     .placeholder = "Search assets...",
                                     .value = &searchValue,
                                     .font = ui_theme::FontRole::Body,
                                     .scale = context.scale}));
    if (context.desc.interactionEnabled && field.input.edited &&
        searchValue != context.desc.model.search) {
        context.result.intents.emplace_back(SetSearchIntent{.search = std::move(searchValue)});
    }
    return Result<void>::Ok();
}

} // namespace

[[nodiscard]] auto DrawToolbar(DrawContext& context, const Rect& toolbar) -> Result<void> {
    constexpr editor_widgets::ActionSemantics kUtilityAction{
        .role = editor_widgets::ActionRole::Utility};
    auto toolbarChrome = editor_widgets::Toolbar(context.dguiContext, context.canvas,
                                                 {.id = {.value = "editor.asset_browser.toolbar"},
                                                  .rect = ToDguiRect(toolbar),
                                                  .kind = editor_widgets::ToolbarKind::AssetBrowser,
                                                  .scale = context.scale});
    if (toolbarChrome.IsErr()) {
        return Result<void>::Err(std::move(toolbarChrome).TakeError());
    }
    DUCT_TRY_ASSIGN(auto controls, ComputeToolbarLayout(ToDguiRect(toolbar), context.scale));
    const float buttonHeight = Scaled(context, 24.0F);
    const float y = toolbar.y + Scaled(context, 3.0F);
    float x = toolbar.x + Scaled(context, 6.0F);
    const bool contentCommands = CurrentFolderAllowsContentCommands(context.desc.model);
    const bool addEnabled =
        context.desc.interactionEnabled && contentCommands &&
        (context.desc.capabilities.createFolder || context.desc.capabilities.importAssets);
    const bool importEnabled = context.desc.interactionEnabled && contentCommands &&
                               context.desc.capabilities.importAssets;
    DUCT_TRY_ASSIGN(const bool addOpen, dgui::IsPopupOpen(context.dguiContext, kAddMenuPopupId));
    const Rect addTrigger{x, y, Scaled(context, controls.compact ? 28.0F : 57.0F), buttonHeight};
    bool addClicked;
    if (controls.compact) {
        DUCT_TRY_ASSIGN(auto clicked,
                        DrawIconToggle(context, "editor.asset_browser.add", addTrigger,
                                       ui_theme::EditorIconRole::EditorAssetAdd, "Add", addOpen,
                                       kUtilityAction, addEnabled));
        addClicked = clicked;
    } else {
        DUCT_TRY_ASSIGN(auto clicked,
                        DrawCommandButton(context, "editor.asset_browser.add", addTrigger,
                                          ui_theme::EditorIconRole::EditorAssetAdd, "Add", true,
                                          kUtilityAction, addEnabled,
                                          contentCommands ? "" : "Open a Content folder."));
        addClicked = clicked;
    }
    DUCT_TRY(DrawAddMenu(context, addTrigger, addClicked && !addOpen));
    x += Scaled(context, controls.compact ? 32.0F : 61.0F);
    bool importClicked;
    if (controls.compact) {
        DUCT_TRY_ASSIGN(auto clicked,
                        DrawNavigationButton(context, "editor.asset_browser.import",
                                             {x, y, Scaled(context, 28.0F), buttonHeight},
                                             ui_theme::EditorIconRole::EditorAssetImport, "Import",
                                             kUtilityAction, importEnabled,
                                             contentCommands ? "" : "Open a Content folder."));
        importClicked = clicked;
    } else {
        DUCT_TRY_ASSIGN(auto clicked,
                        DrawCommandButton(context, "editor.asset_browser.import",
                                          {x, y, Scaled(context, 68.0F), buttonHeight},
                                          ui_theme::EditorIconRole::EditorAssetImport, "Import",
                                          true, kUtilityAction, importEnabled,
                                          contentCommands ? "" : "Open a Content folder."));
        importClicked = clicked;
    }
    if (importClicked) {
        context.result.intents.emplace_back(RequestActionIntent{.action = Action::Import});
    }
    x += Scaled(context, controls.compact ? 36.0F : 77.0F);

    DUCT_TRY(editor_widgets::DrawCompactDivider(
        context.canvas, {.orientation = editor_widgets::CompactDividerOrientation::Vertical,
                         .position = x,
                         .start = y + Scaled(context, 3.0F),
                         .end = y + buttonHeight - Scaled(context, 3.0F),
                         .baseColor = context.desc.style.raised}));
    x += Scaled(context, 8.0F);

    DUCT_TRY_ASSIGN(auto back,
                    DrawNavigationButton(context, "editor.asset_browser.back",
                                         {x, y, Scaled(context, 24.0F), buttonHeight},
                                         ui_theme::EditorIconRole::EditorHistoryBack, "Back",
                                         kUtilityAction, context.desc.model.canNavigateBack,
                                         "No previous folder."));
    if (back) {
        context.result.intents.emplace_back(NavigateBackIntent{});
    }
    x += Scaled(context, 26.0F);
    DUCT_TRY_ASSIGN(auto forward,
                    DrawNavigationButton(context, "editor.asset_browser.forward",
                                         {x, y, Scaled(context, 24.0F), buttonHeight},
                                         ui_theme::EditorIconRole::EditorHistoryForward, "Forward",
                                         kUtilityAction, context.desc.model.canNavigateForward,
                                         "No next folder."));
    if (forward) {
        context.result.intents.emplace_back(NavigateForwardIntent{});
    }
    x += Scaled(context, 26.0F);
    DUCT_TRY_ASSIGN(auto currentFolder, CurrentFolderIndex(context.desc.model));
    const auto parent = context.desc.model.folders[currentFolder].parentIndex;
    const bool canNavigateUp = parent != kNoFolder;
    DUCT_TRY_ASSIGN(auto up, DrawNavigationButton(context, "editor.asset_browser.up",
                                                  {x, y, Scaled(context, 24.0F), buttonHeight},
                                                  ui_theme::EditorIconRole::EditorFolderUp,
                                                  "Up One Folder", kUtilityAction, canNavigateUp,
                                                  "Already at the root folder."));
    if (up) {
        context.result.intents.emplace_back(NavigateFolderIntent{
            .stableId = std::string(context.desc.model.folders[parent].stableId)});
    }
    x += Scaled(context, 32.0F);

    const Rect refreshRect{controls.search.min.x - Scaled(context, 32.0F), y,
                           Scaled(context, 24.0F), buttonHeight};
    if (!controls.compact) {
        std::vector<std::size_t> breadcrumb;
        for (std::size_t folder = currentFolder; folder != kNoFolder;
             folder = context.desc.model.folders[folder].parentIndex) {
            breadcrumb.push_back(folder);
        }
        std::ranges::reverse(breadcrumb);
        std::vector<float> segmentWidths;
        segmentWidths.reserve(breadcrumb.size());
        for (const auto folder : breadcrumb) {
            const auto label = context.desc.model.folders[folder].label;
            DUCT_TRY_ASSIGN(auto labelSize, Measure(context, context.desc.fonts.body, label));
            segmentWidths.push_back(labelSize.x + Scaled(context, 8.0F));
        }
        DUCT_TRY_ASSIGN(auto ellipsisSize, Measure(context, context.desc.fonts.body, "…"));
        const float ellipsisWidth = ellipsisSize.x + Scaled(context, 8.0F);
        const float separatorWidth = Scaled(context, 12.0F);
        const float availableWidth = refreshRect.x - Scaled(context, 8.0F) - x;
        const auto collapse =
            CollapseBreadcrumb(segmentWidths, separatorWidth, ellipsisWidth, availableWidth);
        const Rect breadcrumbRect{x, y, availableWidth, buttonHeight};
        DUCT_TRY_ASSIGN(auto clip, context.canvas.BeginClipScope(
                                       {.min = Min(breadcrumbRect), .max = Max(breadcrumbRect)}));
        for (std::size_t i = 0; i < breadcrumb.size();) {
            const bool hidden =
                collapse.hiddenBegin != collapse.hiddenEnd && i == collapse.hiddenBegin;
            const auto folder = breadcrumb[i];
            const auto label = hidden ? "…" : context.desc.model.folders[folder].label;
            const float segmentWidth = hidden ? ellipsisWidth : segmentWidths[i];
            const Rect segment{x, y,
                               std::min(segmentWidth, breadcrumbRect.x + breadcrumbRect.width - x),
                               buttonHeight};
            if (!hidden) {
                const std::string id = "editor.asset_browser.breadcrumb." +
                                       std::string(context.desc.model.folders[folder].stableId);
                DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, segment));
                if (interaction.pressed) {
                    context.result.intents.emplace_back(NavigateFolderIntent{
                        .stableId = std::string(context.desc.model.folders[folder].stableId)});
                }
            }
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, segment, label,
                                        folder == currentFolder ? context.desc.style.text
                                                                : context.desc.style.textSecondary,
                                        4.0F));
            x += segmentWidth;
            i = hidden ? collapse.hiddenEnd : i + 1;
            if (i < breadcrumb.size()) {
                DUCT_TRY(Icon(
                    context, ui_theme::EditorIconRole::EditorBreadcrumbRight,
                    {x, y + Scaled(context, 7.0F), Scaled(context, 10.0F), Scaled(context, 10.0F)},
                    context.desc.style.textMuted));
                x += separatorWidth;
            }
        }
        DUCT_TRY(clip.End());
    }

    DUCT_TRY_ASSIGN(auto refresh,
                    DrawNavigationButton(context, "editor.asset_browser.refresh", refreshRect,
                                         ui_theme::EditorIconRole::ProjectManagerScanFolder,
                                         "Refresh Assets", kUtilityAction,
                                         context.desc.capabilities.refresh));
    if (refresh) {
        context.result.intents.emplace_back(RequestActionIntent{.action = Action::Refresh});
    }

    DUCT_TRY(DrawSearch(context, ToRect(controls.search)));
    const bool filterActive = context.desc.model.filter != Filter::All;
    DUCT_TRY_ASSIGN(auto filter,
                    DrawIconToggle(context, "editor.asset_browser.filter", ToRect(controls.filter),
                                   ui_theme::EditorIconRole::EditorAssetFilter, "Filter Assets",
                                   filterActive, kUtilityAction));
    struct FilterChoice {
        editor_widgets::SelectOptionDesc option;
        Filter filter;
    };
    constexpr std::array kFilterChoices{
        FilterChoice{{{.value = "all-assets"}, "All assets"}, Filter::All},
        FilterChoice{{{.value = "static-mesh"}, "Static Mesh"}, Filter::StaticMesh},
        FilterChoice{{{.value = "scene"}, "Scene"}, Filter::Scene},
        FilterChoice{{{.value = "material"}, "Material"}, Filter::Material},
        FilterChoice{{{.value = "texture"}, "Texture"}, Filter::Texture},
    };
    std::array<editor_widgets::SelectOptionDesc, kFilterChoices.size()> filterOptions{};
    std::ranges::transform(kFilterChoices, filterOptions.begin(),
                           [](const auto& choice) { return choice.option; });
    const auto selectedFilter =
        std::ranges::find(kFilterChoices, context.desc.model.filter, &FilterChoice::filter);
    DUCT_TRY_ASSIGN(auto filterPopup, editor_widgets::SelectPopup(
                                          context.dguiContext, context.canvas,
                                          {.id = {.value = kFilterMenuPopupId},
                                           .anchor = controls.filter,
                                           .options = filterOptions,
                                           .selectedOption = selectedFilter->option.id,
                                           .fontRole = ui_theme::FontRole::Body,
                                           .openRequested = filter,
                                           .interactionEnabled = context.desc.interactionEnabled}));
    if (filterPopup.committedOption.has_value()) {
        const auto choice =
            std::ranges::find(kFilterChoices, filterPopup.committedOption->value,
                              [](const auto& candidate) { return candidate.option.id.value; });
        context.result.intents.emplace_back(SetFilterIntent{.filter = choice->filter});
    }
    constexpr std::array<editor_widgets::SelectOptionDesc, 2> kSortOptions{{
        {{.value = "name"}, "Sort: Name"},
        {{.value = "asset-type"}, "Sort: Type"},
    }};
    auto sort = editor_widgets::Select(
        context.dguiContext, context.canvas,
        {.id = {.value = "editor.asset_browser.sort"},
         .rect = controls.sort,
         .options = kSortOptions,
         .selectedOption = kSortOptions[static_cast<std::size_t>(context.desc.model.sort)].id,
         .fontRole = ui_theme::FontRole::Body,
         .disabled = !context.desc.interactionEnabled});
    if (sort.IsErr()) {
        return Result<void>::Err(std::move(sort).TakeError());
    }
    if (sort.Unwrap().committedOption.has_value()) {
        const auto selected = std::ranges::find(kSortOptions, sort.Unwrap().committedOption->value,
                                                [](const auto& option) { return option.id.value; });
        if (selected == kSortOptions.end()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Asset Browser sort Select committed an unknown option identity",
                ErrorSubsystem::Editor);
        }
        context.result.intents.emplace_back(SetSortIntent{
            .sort = static_cast<Sort>(std::distance(kSortOptions.begin(), selected))});
    }
    DUCT_TRY_ASSIGN(auto grid,
                    DrawIconToggle(context, "editor.asset_browser.grid", ToRect(controls.grid),
                                   ui_theme::EditorIconRole::EditorAssetTile, "Grid View",
                                   context.desc.model.viewMode == ViewMode::Grid, kUtilityAction));
    if (grid && context.desc.model.viewMode != ViewMode::Grid) {
        context.result.intents.emplace_back(SetViewModeIntent{.viewMode = ViewMode::Grid});
    }
    DUCT_TRY_ASSIGN(auto list,
                    DrawIconToggle(context, "editor.asset_browser.list", ToRect(controls.list),
                                   ui_theme::EditorIconRole::EditorAssetList, "List View",
                                   context.desc.model.viewMode == ViewMode::List, kUtilityAction));
    if (list && context.desc.model.viewMode != ViewMode::List) {
        context.result.intents.emplace_back(SetViewModeIntent{.viewMode = ViewMode::List});
    }
    return DrawThumbnailSlider(context, ToRect(controls.size));
}

} // namespace duct::editor::asset_browser
