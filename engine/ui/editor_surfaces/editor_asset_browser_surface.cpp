#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor::asset_browser {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct DrawContext {
    dgui::Canvas& canvas;
    const dgui::Context& dguiContext;
    const Desc& desc;
    DrawResult result;
    ui_runtime::LayoutScale scale;
    bool openAssetContextMenu = false;
    bool openFolderContextMenu = false;
    bool openContentContextMenu = false;
    bool openFilterMenu = false;
    std::string folderMenuTargetId{};
    RenamePresentation folderMenuPresentation = RenamePresentation::Content;
    RenamePresentation assetMenuPresentation = RenamePresentation::Content;
    bool renameFieldDrawn = false;
    std::span<const std::size_t> visibleFolders{};
    std::span<const std::size_t> contentFolders{};
};

constexpr float kToolbarHeight = 29.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;
constexpr float kScrollbarWidth = 11.0F;
constexpr std::string_view kFilterMenuPopupId = "editor.asset_browser.filter.popup";
constexpr std::string_view kAddMenuPopupId = "editor.asset_browser.add.popup";
constexpr std::string_view kAssetContextPopupId = "editor.asset_browser.asset_context_menu";
constexpr std::string_view kFolderContextPopupId = "editor.asset_browser.folder_context_menu";
constexpr std::string_view kContentContextPopupId = "editor.asset_browser.content_context_menu";
constexpr std::string_view kRenameFieldId = "editor.asset_browser.rename";

void RequestContextMenu(DrawContext& context, ContextMenuKind kind, RenamePresentation presentation,
                        std::string target) {
    context.result.intents.emplace_back(SetContextMenuIntent{
        .session = {.kind = kind, .presentation = presentation, .targetId = std::move(target)}});
}

[[nodiscard]] auto ClearClosedContextMenu(DrawContext& context, std::string_view popupId,
                                          ContextMenuKind kind, bool openRequested)
    -> Result<void> {
    if (openRequested || context.desc.uiState.contextMenu.kind != kind) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(context.dguiContext, popupId));
    if (!open) {
        context.result.intents.emplace_back(SetContextMenuIntent{});
    }
    return Result<void>::Ok();
}

struct MenuCommand {
    std::string_view id{};
    std::string_view label{};
    bool disabled = false;
    Action action{};
};

[[nodiscard]] auto CommandMenuItems(std::span<const MenuCommand> commands)
    -> std::vector<editor_widgets::CommandMenuItem> {
    std::vector<editor_widgets::CommandMenuItem> items;
    items.reserve(commands.size());
    for (const auto& command : commands) {
        items.push_back({
            .kind = editor_widgets::CommandMenuItemKind::Command,
            .id = command.id,
            .label = command.label,
            .disabled = command.disabled,
        });
    }
    return items;
}

void ApplyActivatedAssetCommand(DrawContext& context, std::span<const MenuCommand> commands,
                                std::optional<std::string_view> activatedId) {
    if (!activatedId.has_value()) {
        return;
    }
    for (const auto& command : commands) {
        if (command.id == *activatedId) {
            context.result.intents.emplace_back(RequestActionIntent{.action = command.action});
            return;
        }
    }
}

[[nodiscard]] auto AssetVisibleInTree(const DrawContext& context, std::string_view stableId)
    -> bool {
    const auto* asset = FindAsset(context.desc.model, stableId);
    return asset != nullptr && !asset->trashed;
}

[[nodiscard]] auto ContextMenuAsset(const DrawContext& context) -> const AssetModel* {
    if (const auto* selected = FindAsset(context.desc.model, context.desc.model.selectedAssetId);
        selected != nullptr) {
        return selected;
    }
    for (const auto& intent : context.result.intents) {
        const auto* selection = std::get_if<SelectAssetIntent>(&intent);
        if (selection == nullptr) {
            continue;
        }
        if (const auto* found = FindAsset(context.desc.model, selection->stableId);
            found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToRect(const dgui::Rect& rect) noexcept -> Rect {
    return {.x = rect.min.x, .y = rect.min.y, .width = rect.Width(), .height = rect.Height()};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::Rect {
    return {.min = Min(rect), .max = Max(rect)};
}

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale.Value();
}

[[nodiscard]] auto ScaledPointAlong(const DrawContext& context, float origin, float extent,
                                    float fraction) noexcept -> float {
    return Scaled(context,
                  origin / context.scale.Value() + (extent / context.scale.Value()) * fraction);
}

[[nodiscard]] auto Contains(const Rect& rect, dgui::Vec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::Color color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::Color color,
                          float rounding = 0.0F, float thickness = 1.0F) -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, rounding, thickness);
}

[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::Color color, float thickness = 1.0F) -> Result<void> {
    const float alignedY = std::floor(y / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = x0, .y = alignedY}, {.x = x1, .y = alignedY}, color,
                                  Scaled(context, thickness));
}

[[nodiscard]] auto VerticalLine(DrawContext& context, float x, float y0, float y1,
                                dgui::Color color, float thickness = 1.0F) -> Result<void> {
    const float alignedX = std::floor(x / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = alignedX, .y = y0}, {.x = alignedX, .y = y1}, color,
                                  Scaled(context, thickness));
}

[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::FontBinding& font,
                           std::string_view text, float size) -> Result<dgui::Vec2> {
    return context.canvas.MeasureText(font, Scaled(context, size), text);
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::FontBinding& font,
                        dgui::Vec2 position, std::string_view text, dgui::Color color, float size)
    -> Result<void> {
    if (text.empty()) {
        return Result<void>::Ok();
    }
    return context.canvas.AddText(font, Scaled(context, size), position, color, text);
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::FontBinding& font,
                                      const Rect& rect, std::string_view text, dgui::Color color,
                                      float leftInset, float size) -> Result<void> {
    if (text.empty()) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto measured, Measure(context, font, text, size));
    DUCT_TRY_ASSIGN(auto clip, context.canvas.BeginClipScope({.min = Min(rect), .max = Max(rect)}));
    DUCT_TRY(Text(
        context, font,
        {.x = rect.x + Scaled(context, leftInset), .y = rect.y + (rect.height - measured.y) * 0.5F},
        text, color, size));
    return clip.End();
}

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect,
                       bool disabled = false, bool allowOverlap = false)
    -> Result<dgui::InteractionResult> {
    if (!context.desc.interactionEnabled || disabled) {
        return Result<dgui::InteractionResult>::Ok({});
    }
    DUCT_TRY_ASSIGN(auto hit, context.canvas.HitTarget({.id = {.value = id},
                                                        .rect = ToDguiRect(rect),
                                                        .allowOverlap = allowOverlap}));
    return Result<dgui::InteractionResult>::Ok(hit);
}

[[nodiscard]] auto Icon(DrawContext& context, ui_theme::EditorIconRole role, const Rect& rect,
                        dgui::Color tint) -> Result<void> {
    return context.canvas.AddIcon(role, Min(rect), Max(rect), tint);
}

[[nodiscard]] auto IsValidFont(const ui_theme::FontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto IsFinitePoint(dgui::Vec2 point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto DrawRenameField(DrawContext& context, const Rect& rect, std::string_view itemId,
                                   const ui_theme::FontBinding& font, bool ownsEditor)
    -> Result<void>;

[[nodiscard]] auto IsUnfiltered(const Model& model) noexcept -> bool;

[[nodiscard]] auto IsRootFolder(const Model& model, std::string_view stableId) noexcept -> bool {
    const auto found =
        std::find_if(model.folders.begin(), model.folders.end(),
                     [&](const auto& folder) { return folder.stableId == stableId; });
    return found != model.folders.end() && found->parentIndex == kNoFolder;
}

[[nodiscard]] auto FolderAllowsContentCommands(const Model& model,
                                               std::string_view stableId) noexcept -> bool {
    const auto found =
        std::find_if(model.folders.begin(), model.folders.end(),
                     [&](const auto& folder) { return folder.stableId == stableId; });
    return found != model.folders.end() && found->contentFolder;
}

[[nodiscard]] auto CurrentFolderAllowsContentCommands(const Model& model) noexcept -> bool {
    return FolderAllowsContentCommands(model, model.currentFolderId);
}

[[nodiscard]] auto CurrentFolderIndex(const Model& model) -> Result<std::size_t> {
    const auto found = std::find_if(model.folders.begin(), model.folders.end(), [&](const auto& f) {
        return f.stableId == model.currentFolderId;
    });
    if (found == model.folders.end()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        "Asset browser current folder is missing",
                                        ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(
        static_cast<std::size_t>(std::distance(model.folders.begin(), found)));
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
                                     editor_widgets::ActionSemantics semantics, bool enabled = true,
                                     editor_widgets::ButtonPresentation presentation =
                                         editor_widgets::ButtonPresentation::IconAndText)
    -> Result<bool> {
    DUCT_TRY(ValidateUtilityAction(semantics, "Asset Browser command"));
    DUCT_TRY_ASSIGN(auto drawn, editor_widgets::Button(
                                    context.dguiContext, context.canvas,
                                    {
                                        .id = {.value = id},
                                        .rect = ToDguiRect(rect),
                                        .kind = editor_widgets::ButtonKind::AssetToolbar,
                                        .semantics = semantics,
                                        .presentation = presentation,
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
    return Result<bool>::Ok(drawn.clicked);
}

[[nodiscard]] auto DrawNavigationButton(DrawContext& context, std::string_view id, const Rect& rect,
                                        ui_theme::EditorIconRole role,
                                        editor_widgets::ActionSemantics semantics, bool enabled)
    -> Result<bool> {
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
    return Result<bool>::Ok(drawn.clicked);
}

[[nodiscard]] auto DrawIconToggle(DrawContext& context, std::string_view id, const Rect& rect,
                                  ui_theme::EditorIconRole role, bool active,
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

[[nodiscard]] auto DrawAddMenu(DrawContext& context, const Rect& trigger, bool openRequested)
    -> Result<void> {
    const bool interactionEnabled = context.desc.interactionEnabled;
    const bool contentCommands = CurrentFolderAllowsContentCommands(context.desc.model);
    const std::array commands{
        MenuCommand{
            .id = "new_folder",
            .label = "New Folder",
            .disabled =
                !context.desc.capabilities.createFolder || !interactionEnabled || !contentCommands,
            .action = Action::NewFolder,
        },
        MenuCommand{
            .id = "import",
            .label = "Import…",
            .disabled =
                !context.desc.capabilities.importAssets || !interactionEnabled || !contentCommands,
            .action = Action::Import,
        },
    };
    const auto items = CommandMenuItems(commands);
    DUCT_TRY_ASSIGN(auto menu, editor_widgets::CommandMenu(
                                   context.dguiContext, context.canvas,
                                   {.popupId = kAddMenuPopupId,
                                    .origin = {.x = trigger.x, .y = trigger.y + trigger.height},
                                    .items = items,
                                    .openRequested = openRequested,
                                    .interactionEnabled = interactionEnabled}));
    if (menu.activatedId == "new_folder") {
        context.result.intents.emplace_back(
            NewFolderIntent{.parentFolderId = std::string(context.desc.model.currentFolderId)});
        return Result<void>::Ok();
    }
    ApplyActivatedAssetCommand(context, commands, menu.activatedId);
    return Result<void>::Ok();
}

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
    Result<bool> add = controls.compact
                           ? DrawIconToggle(context, "editor.asset_browser.add", addTrigger,
                                            ui_theme::EditorIconRole::EditorAssetAdd, addOpen,
                                            kUtilityAction, addEnabled)
                           : DrawCommandButton(context, "editor.asset_browser.add", addTrigger,
                                               ui_theme::EditorIconRole::EditorAssetAdd, "Add",
                                               true, kUtilityAction, addEnabled);
    if (add.IsErr()) {
        return Result<void>::Err(std::move(add).TakeError());
    }
    DUCT_TRY(DrawAddMenu(context, addTrigger, add.Unwrap() && !addOpen));
    x += Scaled(context, controls.compact ? 32.0F : 61.0F);
    Result<bool> import = controls.compact
                              ? DrawNavigationButton(context, "editor.asset_browser.import",
                                                     {x, y, Scaled(context, 28.0F), buttonHeight},
                                                     ui_theme::EditorIconRole::EditorAssetImport,
                                                     kUtilityAction, importEnabled)
                              : DrawCommandButton(context, "editor.asset_browser.import",
                                                  {x, y, Scaled(context, 68.0F), buttonHeight},
                                                  ui_theme::EditorIconRole::EditorAssetImport,
                                                  "Import", true, kUtilityAction, importEnabled);
    if (import.IsErr()) {
        return Result<void>::Err(std::move(import).TakeError());
    }
    if (import.Unwrap()) {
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
                                         ui_theme::EditorIconRole::EditorHistoryBack,
                                         kUtilityAction, context.desc.model.canNavigateBack));
    if (back) {
        context.result.intents.emplace_back(NavigateBackIntent{});
    }
    x += Scaled(context, 26.0F);
    DUCT_TRY_ASSIGN(auto forward,
                    DrawNavigationButton(context, "editor.asset_browser.forward",
                                         {x, y, Scaled(context, 24.0F), buttonHeight},
                                         ui_theme::EditorIconRole::EditorHistoryForward,
                                         kUtilityAction, context.desc.model.canNavigateForward));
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
                                                  kUtilityAction, canNavigateUp));
    if (up && canNavigateUp) {
        context.result.intents.emplace_back(NavigateFolderIntent{
            .stableId = std::string(context.desc.model.folders[parent].stableId)});
    }
    x += Scaled(context, 32.0F);

    if (!controls.compact) {
        std::vector<std::size_t> breadcrumb;
        for (std::size_t folder = currentFolder; folder != kNoFolder;
             folder = context.desc.model.folders[folder].parentIndex) {
            breadcrumb.push_back(folder);
        }
        for (auto iterator = breadcrumb.rbegin(); iterator != breadcrumb.rend(); ++iterator) {
            const auto folder = *iterator;
            const auto label = context.desc.model.folders[folder].label;
            DUCT_TRY_ASSIGN(auto labelSize,
                            Measure(context, context.desc.fonts.body, label, kFontBody));
            const Rect segment{x, y, labelSize.x + Scaled(context, 8.0F), buttonHeight};
            const std::string id = "editor.asset_browser.breadcrumb." +
                                   std::string(context.desc.model.folders[folder].stableId);
            DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, segment));
            if (interaction.pressed) {
                context.result.intents.emplace_back(NavigateFolderIntent{
                    .stableId = std::string(context.desc.model.folders[folder].stableId)});
            }
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, segment, label,
                                        folder == currentFolder ? context.desc.style.text
                                                                : context.desc.style.textSecondary,
                                        4.0F, kFontBody));
            x += segment.width;
            if (iterator + 1 != breadcrumb.rend()) {
                DUCT_TRY(Icon(
                    context, ui_theme::EditorIconRole::EditorBreadcrumbRight,
                    {x, y + Scaled(context, 7.0F), Scaled(context, 10.0F), Scaled(context, 10.0F)},
                    context.desc.style.textMuted));
                x += Scaled(context, 12.0F);
            }
        }
    }

    const Rect refreshRect{controls.search.min.x - Scaled(context, 32.0F), y,
                           Scaled(context, 24.0F), buttonHeight};
    DUCT_TRY_ASSIGN(auto refresh,
                    DrawNavigationButton(context, "editor.asset_browser.refresh", refreshRect,
                                         ui_theme::EditorIconRole::ProjectManagerScanFolder,
                                         kUtilityAction, context.desc.capabilities.refresh));
    if (refresh) {
        context.result.intents.emplace_back(RequestActionIntent{.action = Action::Refresh});
    }

    DUCT_TRY(DrawSearch(context, ToRect(controls.search)));
    const bool filterActive = context.desc.model.filter != Filter::All;
    DUCT_TRY_ASSIGN(auto filter,
                    DrawIconToggle(context, "editor.asset_browser.filter", ToRect(controls.filter),
                                   ui_theme::EditorIconRole::EditorAssetFilter, filterActive,
                                   kUtilityAction));
    context.openFilterMenu = filter;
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
                                   ui_theme::EditorIconRole::EditorAssetTile,
                                   context.desc.model.viewMode == ViewMode::Grid, kUtilityAction));
    if (grid && context.desc.model.viewMode != ViewMode::Grid) {
        context.result.intents.emplace_back(SetViewModeIntent{.viewMode = ViewMode::Grid});
    }
    DUCT_TRY_ASSIGN(auto list,
                    DrawIconToggle(context, "editor.asset_browser.list", ToRect(controls.list),
                                   ui_theme::EditorIconRole::EditorAssetList,
                                   context.desc.model.viewMode == ViewMode::List, kUtilityAction));
    if (list && context.desc.model.viewMode != ViewMode::List) {
        context.result.intents.emplace_back(SetViewModeIntent{.viewMode = ViewMode::List});
    }
    return DrawThumbnailSlider(context, ToRect(controls.size));
}

struct SourceTreeRow {
    bool folder = true;
    std::size_t index = 0;
    float depth = 0.0F;
};

[[nodiscard]] auto BuildSourceTreeRows(const Model& model,
                                       std::span<const std::size_t> visibleFolders)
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
            const auto grandchildren = ProjectChildAssets(model, asset.stableId, true);
            for (const auto grandchild : grandchildren) {
                rows.push_back(
                    {.folder = false, .index = grandchild, .depth = folder.depth + 2.0F});
            }
        }
    }
    return rows;
}

[[nodiscard]] auto DrawSourceTree(DrawContext& context, const Rect& tree,
                                  std::span<const std::size_t> visibleFolders,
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
                  "SOURCES", context.desc.style.textMuted, kFontAnnotation));
    DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorChevronLeft,
                  {tree.x + tree.width - Scaled(context, 19.0F), tree.y + Scaled(context, 7.0F),
                   Scaled(context, 11.0F), Scaled(context, 11.0F)},
                  context.desc.style.textSecondary));

    const Rect viewport{tree.x, tree.y + Scaled(context, 25.0F), tree.width,
                        std::max(0.0F, tree.height - Scaled(context, 25.0F))};
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return Result<void>::Ok();
    }
    const auto rows = BuildSourceTreeRows(context.desc.model, visibleFolders);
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
    const bool popupOpen = context.desc.uiState.openMenu != Menu::None;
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
            if (selected) {
                DUCT_TRY(
                    Fill(context, row, context.desc.style.surfaceSelected, Scaled(context, 1.5F)));
                DUCT_TRY(Fill(context,
                              {row.x, row.y + Scaled(context, 2.0F), Scaled(context, 2.0F),
                               row.height - Scaled(context, 4.0F)},
                              context.desc.style.accent, context.scale.Value()));
            } else if (interaction.hovered) {
                DUCT_TRY(Fill(context, row, context.desc.style.raisedHover, Scaled(context, 1.5F)));
            }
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
                context.openAssetContextMenu = true;
                context.assetMenuPresentation = RenamePresentation::Sources;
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
                                            labelInset, kFontBody));
            }
            continue;
        }
        const std::size_t folderIndex = treeRow.index;
        const auto& folder = context.desc.model.folders[folderIndex];
        const std::string rowId = "editor.asset_browser.source." + std::string(folder.stableId);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, rowId, row, popupOpen));
        const bool selected = FolderShowsLocationChrome(context.desc.model, folder.stableId);
        if (selected) {
            DUCT_TRY(Fill(context, row, context.desc.style.surfaceSelected, Scaled(context, 1.5F)));
            DUCT_TRY(Fill(context,
                          {row.x, row.y + Scaled(context, 2.0F), Scaled(context, 2.0F),
                           row.height - Scaled(context, 4.0F)},
                          context.desc.style.accent, context.scale.Value()));
        } else if (interaction.hovered) {
            DUCT_TRY(Fill(context, row, context.desc.style.raisedHover, Scaled(context, 1.5F)));
        }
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
                context.openFolderContextMenu = true;
                context.folderMenuTargetId = std::string(folder.stableId);
                context.folderMenuPresentation = RenamePresentation::Sources;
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
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, row, folder.label,
                                        selected ? context.desc.style.text
                                                 : context.desc.style.textSecondary,
                                        labelInset, kFontBody));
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

[[nodiscard]] auto DrawAssetPreview(DrawContext& context, const Rect& preview,
                                    const AssetModel& asset) -> Result<void> {
    DUCT_TRY(context.canvas.AddRectFilled(
        Min(preview),
        {.x = ScaledPointAlong(context, preview.x, preview.width, 1.0F),
         .y = ScaledPointAlong(context, preview.y, preview.height, 1.0F)},
        context.desc.style.thumbnail, Scaled(context, 3.0F)));
    const dgui::Vec2 center{.x = ScaledPointAlong(context, preview.x, preview.width, 0.5F),
                            .y = ScaledPointAlong(context, preview.y, preview.height, 0.5F)};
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
        const auto bright = asset.label == "T_Emissive_Orange" ? context.desc.style.accent
                                                               : context.desc.style.textureNeutral;
        DUCT_TRY(Fill(context,
                      {preview.x + preview.width * 0.42F, preview.y + context.scale.Value(),
                       preview.width * 0.58F - context.scale.Value(),
                       preview.height - Scaled(context, 2.0F)},
                      dgui::WithAlpha(bright, 190), Scaled(context, 2.0F)));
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
    DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, titleRow, countLabel,
                                context.desc.style.textSecondary, countLabelOffset, kFontBody));
    if (list) {
        const Rect columns{titleRow.x, titleRow.y + titleRow.height, titleRow.width,
                           Scaled(context, 25.0F)};
        DUCT_TRY(HorizontalLine(context, columns.x, columns.x + columns.width, columns.y,
                                dgui::WithAlpha(context.desc.style.divider, 96)));
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation,
                                    {columns.x, columns.y, columns.width * 0.32F, columns.height},
                                    "Name", context.desc.style.textMuted, 9.0F, kFontAnnotation));
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.annotation,
            {columns.x + columns.width * 0.32F, columns.y, columns.width * 0.16F, columns.height},
            "Type", context.desc.style.textMuted, 0.0F, kFontAnnotation));
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.annotation,
            {columns.x + columns.width * 0.48F, columns.y, columns.width * 0.10F, columns.height},
            "Size", context.desc.style.textMuted, 0.0F, kFontAnnotation));
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.annotation,
            {columns.x + columns.width * 0.58F, columns.y, columns.width * 0.20F, columns.height},
            "Modified", context.desc.style.textMuted, 0.0F, kFontAnnotation));
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.annotation,
            {columns.x + columns.width * 0.78F, columns.y, columns.width * 0.22F, columns.height},
            "Status", context.desc.style.textMuted, 0.0F, kFontAnnotation));
    }
    return Result<float>::Ok(headerHeight);
}

[[nodiscard]] auto DrawRenameField(DrawContext& context, const Rect& rect, std::string_view itemId,
                                   const ui_theme::FontBinding& font, bool ownsEditor)
    -> Result<void> {
    // One item may be visible in both the source tree and the content view. One edit owns the
    // native field; other presentations keep showing its draft without submitting it again.
    if (!ownsEditor || context.renameFieldDrawn) {
        return TextVerticalCenter(context, font, rect, context.desc.model.editingItemName,
                                  context.desc.style.text, 0.0F, kFontBody);
    }
    context.renameFieldDrawn = true;
    std::string draft{context.desc.model.editingItemName};
    DUCT_TRY(dgui::SetCursorScreenPosition(context.dguiContext, Min(rect)));
    const std::string fieldId = std::string(kRenameFieldId) + "." + std::string(itemId);
    DUCT_TRY_ASSIGN(
        auto field,
        dgui::TextInput(context.dguiContext, dgui::DynamicTextInputDesc{
                                                 .id = {.value = fieldId},
                                                 .value = &draft,
                                                 .font = font,
                                                 .width = std::max(0.0F, rect.width),
                                                 .focus = context.desc.model.editingItemFocus,
                                                 .selectAll = context.desc.model.editingItemFocus,
                                             }));
    if (field.edited && draft != context.desc.model.editingItemName) {
        context.result.intents.emplace_back(SetRenameDraftIntent{.name = draft});
    }
    DUCT_TRY_ASSIGN(auto escape,
                    dgui::ConsumeItemKey(context.dguiContext, dgui::Key::Escape, false));
    if (escape.pressed) {
        context.result.intents.emplace_back(CancelRenameIntent{});
    } else if (field.deactivated) {
        context.result.intents.emplace_back(CommitRenameIntent{});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawFolderContextMenu(DrawContext& context) -> Result<void> {
    const bool openRequested = context.openFolderContextMenu;
    const auto& session = context.desc.uiState.contextMenu;
    std::string target = context.folderMenuTargetId;
    auto presentation = context.folderMenuPresentation;
    if (!openRequested) {
        if (session.kind != ContextMenuKind::Folder) {
            return Result<void>::Ok();
        }
        target = session.targetId;
        presentation = session.presentation;
    } else if (target.empty()) {
        target = std::string(context.desc.model.selectedFolderId);
        if (target.empty()) {
            target = std::string(context.desc.model.currentFolderId);
        }
    }
    if (target.empty() || !FolderAllowsContentCommands(context.desc.model, target)) {
        return Result<void>::Ok();
    }
    const auto popupId = std::string(kFolderContextPopupId) + ":" + target;
    const bool interactionEnabled = context.desc.interactionEnabled;
    const bool root = IsRootFolder(context.desc.model, target);
    const bool canCreate = context.desc.capabilities.createFolder && interactionEnabled;
    const bool canRename = context.desc.capabilities.beginRename && interactionEnabled;
    std::vector<MenuCommand> commands;
    commands.push_back({
        .id = "new_folder",
        .label = "New Folder",
        .disabled = !canCreate,
        .action = Action::NewFolder,
    });
    if (!root) {
        commands.push_back({
            .id = "rename",
            .label = "Rename",
            .disabled = !canRename,
            .action = Action::Rename,
        });
        commands.push_back({
            .id = "delete",
            .label = "Delete",
            .disabled = !context.desc.capabilities.trashAssets || !interactionEnabled,
            .action = Action::Trash,
        });
    }
    const auto items = CommandMenuItems(commands);
    DUCT_TRY_ASSIGN(auto menu,
                    editor_widgets::CommandMenu(context.dguiContext, context.canvas,
                                                {.popupId = popupId,
                                                 .origin = context.desc.input.pointerPosition,
                                                 .items = items,
                                                 .openRequested = openRequested,
                                                 .interactionEnabled = interactionEnabled}));
    if (menu.activatedId == "new_folder") {
        context.result.intents.emplace_back(NewFolderIntent{.parentFolderId = std::move(target)});
    } else if (menu.activatedId == "rename") {
        context.result.intents.emplace_back(
            BeginRenameIntent{.stableId = std::move(target), .presentation = presentation});
    } else if (menu.activatedId == "delete") {
        context.result.intents.emplace_back(TrashFolderIntent{.stableId = std::move(target)});
    }
    DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Folder, openRequested));
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawContentContextMenu(DrawContext& context) -> Result<void> {
    const bool openRequested = context.openContentContextMenu;
    const auto& session = context.desc.uiState.contextMenu;
    if (!openRequested && session.kind != ContextMenuKind::Content) {
        return Result<void>::Ok();
    }
    if (openRequested) {
        RequestContextMenu(context, ContextMenuKind::Content, RenamePresentation::Content,
                           std::string(context.desc.model.currentFolderId));
    }
    const bool interactionEnabled = context.desc.interactionEnabled;
    const bool contentCommands = CurrentFolderAllowsContentCommands(context.desc.model);
    const std::array commands{
        MenuCommand{
            .id = "new_folder",
            .label = "New Folder",
            .disabled =
                !context.desc.capabilities.createFolder || !interactionEnabled || !contentCommands,
            .action = Action::NewFolder,
        },
        MenuCommand{
            .id = "import",
            .label = "Import…",
            .disabled =
                !context.desc.capabilities.importAssets || !interactionEnabled || !contentCommands,
            .action = Action::Import,
        },
    };
    const auto items = CommandMenuItems(commands);
    const auto popupId =
        std::string(kContentContextPopupId) + ":" + std::string(context.desc.model.currentFolderId);
    DUCT_TRY_ASSIGN(auto menu,
                    editor_widgets::CommandMenu(context.dguiContext, context.canvas,
                                                {.popupId = popupId,
                                                 .origin = context.desc.input.pointerPosition,
                                                 .items = items,
                                                 .openRequested = openRequested,
                                                 .interactionEnabled = interactionEnabled}));
    if (menu.activatedId == "new_folder") {
        context.result.intents.emplace_back(
            NewFolderIntent{.parentFolderId = std::string(context.desc.model.currentFolderId)});
        DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Content, openRequested));
        return Result<void>::Ok();
    }
    ApplyActivatedAssetCommand(context, commands, menu.activatedId);
    DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Content, openRequested));
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAssetContextMenu(DrawContext& context) -> Result<void> {
    const bool openRequested = context.openAssetContextMenu;
    const auto& session = context.desc.uiState.contextMenu;
    auto presentation = context.assetMenuPresentation;
    const AssetModel* selected = ContextMenuAsset(context);
    if (!openRequested) {
        if (session.kind != ContextMenuKind::Asset) {
            return Result<void>::Ok();
        }
        presentation = session.presentation;
        selected = FindAsset(context.desc.model, session.targetId);
    }
    if (selected == nullptr) {
        return Result<void>::Ok();
    }
    const auto popupId = std::string(kAssetContextPopupId) + ":" + std::string(selected->stableId);
    const bool interactionEnabled = context.desc.interactionEnabled;
    std::vector<MenuCommand> commands;
    if (selected->trashed) {
        commands.push_back({
            .id = "restore",
            .label = "Restore",
            .disabled = !context.desc.capabilities.restoreAssets || !interactionEnabled,
            .action = Action::Restore,
        });
    } else {
        commands.push_back({
            .id = "reimport",
            .label = "Reimport",
            .disabled = !context.desc.capabilities.reimport || !selected->sourceAvailable ||
                        !interactionEnabled,
            .action = Action::Reimport,
        });
        commands.push_back({
            .id = "rename",
            .label = "Rename",
            .disabled = !context.desc.capabilities.beginRename || !selected->sourceAvailable ||
                        !selected->parentStableId.empty() || !interactionEnabled,
            .action = Action::Rename,
        });
        commands.push_back({
            .id = "move",
            .label = "Move",
            .disabled = !context.desc.capabilities.moveAssets || !selected->sourceAvailable ||
                        !interactionEnabled,
            .action = Action::Move,
        });
        commands.push_back({
            .id = "trash",
            .label = "Delete",
            .disabled = !context.desc.capabilities.trashAssets || !selected->sourceAvailable ||
                        !interactionEnabled,
            .action = Action::Trash,
        });
    }
    const auto items = CommandMenuItems(commands);
    DUCT_TRY_ASSIGN(auto menu,
                    editor_widgets::CommandMenu(context.dguiContext, context.canvas,
                                                {.popupId = popupId,
                                                 .origin = context.desc.input.pointerPosition,
                                                 .items = items,
                                                 .openRequested = openRequested,
                                                 .interactionEnabled = interactionEnabled}));
    if (menu.activatedId == "rename") {
        context.result.intents.emplace_back(BeginRenameIntent{
            .stableId = std::string(selected->stableId), .presentation = presentation});
        DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Asset, openRequested));
        return Result<void>::Ok();
    }
    ApplyActivatedAssetCommand(context, commands, menu.activatedId);
    DUCT_TRY(ClearClosedContextMenu(context, popupId, ContextMenuKind::Asset, openRequested));
    return Result<void>::Ok();
}

[[nodiscard]] auto IsUnfiltered(const Model& model) noexcept -> bool {
    return model.filter == Filter::All && model.search.empty();
}

[[nodiscard]] auto LocationCaption(std::string_view folderRelativePath) -> std::string {
    if (folderRelativePath.empty()) {
        return {};
    }
    return std::string(folderRelativePath) + "/";
}

[[nodiscard]] auto ChildAssetIndices(const Model& model, std::string_view parentStableId)
    -> std::vector<std::size_t> {
    return ProjectChildAssets(model, parentStableId);
}

[[nodiscard]] auto GridChildPanelHeight(const DrawContext& context, std::size_t childCount)
    -> float {
    if (childCount == 0) {
        return 0.0F;
    }
    return Scaled(context, 20.0F) * static_cast<float>(childCount) + Scaled(context, 6.0F);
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
        context.openAssetContextMenu = true;
        context.assetMenuPresentation = presentation;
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

[[nodiscard]] auto ContentOwnsRenameEditor(DrawContext& context, const AssetModel& asset) noexcept
    -> bool {
    return RenameEditorStartsHere(context.desc.model, RenamePresentation::Content,
                                  AssetVisibleInTree(context, asset.stableId));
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
    AssetEntryDraw drawn{
        .selected = asset.stableId == context.desc.model.selectedAssetId,
        .editing = asset.stableId == context.desc.model.editingItemId,
        .ownsRenameEditor = ContentOwnsRenameEditor(context, asset),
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
                                     std::span<const std::size_t> assets, bool list)
    -> std::vector<ContentItem> {
    std::vector<ContentItem> items;
    items.reserve(folders.size() + assets.size());
    for (const auto folder : folders) {
        items.push_back({.folder = true, .index = folder});
    }
    const bool attachChildren = list && IsUnfiltered(model);
    for (const auto assetIndex : assets) {
        items.push_back({.index = assetIndex});
        if (!attachChildren) {
            continue;
        }
        const auto& parent = model.assets[assetIndex];
        if (!parent.expanded || parent.childCount == 0) {
            continue;
        }
        for (const auto child : ChildAssetIndices(model, parent.stableId)) {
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
                context.openFolderContextMenu = true;
                context.folderMenuTargetId = std::string(folder.stableId);
                context.folderMenuPresentation = RenamePresentation::Content;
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
    } else if (selected) {
        DUCT_TRY(Fill(context, rect, context.desc.style.surfaceSelected));
        DUCT_TRY(Fill(context,
                      {rect.x, rect.y + Scaled(context, 2.0F), Scaled(context, 2.0F),
                       rect.height - Scaled(context, 4.0F)},
                      context.desc.style.accent));
    } else if (interaction.hovered) {
        DUCT_TRY(Fill(context, rect, context.desc.style.raisedHover));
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
            const bool visibleInTree = std::ranges::find(context.visibleFolders, folderIndex) !=
                                       context.visibleFolders.end();
            const bool ownsEditor = RenameEditorStartsHere(
                context.desc.model, RenamePresentation::Content, visibleInTree);
            DUCT_TRY(DrawRenameField(context, nameRect, folder.stableId, context.desc.fonts.body,
                                     ownsEditor));
        } else {
            DUCT_TRY_ASSIGN(auto label,
                            context.canvas.ElideText(context.desc.fonts.body, folder.label,
                                                     rect.width - Scaled(context, 10.0F),
                                                     dgui::TextElideMode::Middle));
            DUCT_TRY_ASSIGN(auto measured,
                            Measure(context, context.desc.fonts.body, label.text, kFontBody));
            DUCT_TRY(Text(context, context.desc.fonts.body,
                          {rect.x + (rect.width - measured.x) * 0.5F,
                           rect.y + previewHeight + Scaled(context, 7.0F)},
                          label.text,
                          selected ? context.desc.style.text : context.desc.style.textSecondary,
                          kFontBody));
        }
    } else {
        DUCT_TRY(Icon(context, ui_theme::EditorIconRole::EditorAssetFolder,
                      {rect.x + Scaled(context, 8.0F), rect.y + Scaled(context, 4.0F),
                       Scaled(context, 16.0F), Scaled(context, 16.0F)},
                      context.desc.style.folder));
        const Rect nameRect{rect.x + Scaled(context, 28.0F), rect.y + Scaled(context, 2.0F),
                            rect.width * 0.32F - Scaled(context, 28.0F),
                            rect.height - Scaled(context, 4.0F)};
        if (editing) {
            const bool visibleInTree = std::ranges::find(context.visibleFolders, folderIndex) !=
                                       context.visibleFolders.end();
            const bool ownsEditor = RenameEditorStartsHere(
                context.desc.model, RenamePresentation::Content, visibleInTree);
            DUCT_TRY(DrawRenameField(context, nameRect, folder.stableId, context.desc.fonts.body,
                                     ownsEditor));
        } else {
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body, {rect.x, rect.y, rect.width * 0.32F, rect.height},
                folder.label, selected ? context.desc.style.text : context.desc.style.textSecondary,
                31.0F, kFontBody));
        }
        DUCT_TRY(TextVerticalCenter(
            context, context.desc.fonts.body,
            {rect.x + rect.width * 0.32F, rect.y, rect.width * 0.16F, rect.height}, "Folder",
            context.desc.style.textSecondary, 0.0F, kFontBody));
    }
    DUCT_TRY(clip.End());
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawContent(DrawContext& context, const Rect& content,
                               std::span<const std::size_t> assets) -> Result<void> {
    DUCT_TRY(Fill(context, content, context.desc.style.canvas));
    const auto folders = context.contentFolders;
    const bool list = context.desc.model.viewMode == ViewMode::List;
    const auto items = BuildContentItems(context.desc.model, folders, assets, list);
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
    std::vector<float> gridRowTop;
    if (!list && entryCount > 0) {
        const float gap = Scaled(context, 10.0F);
        const std::size_t rows = (entryCount + layout.columns - 1) / layout.columns;
        std::vector<float> rowExtra(rows, 0.0F);
        for (std::size_t index = 0; index < entryCount; ++index) {
            const auto& item = items[index];
            if (item.folder) {
                continue;
            }
            const auto& asset = context.desc.model.assets[item.index];
            if (!asset.expanded || asset.childCount == 0 || !IsUnfiltered(context.desc.model)) {
                continue;
            }
            const auto childCount = ChildAssetIndices(context.desc.model, asset.stableId).size();
            const float extra =
                std::max(0.0F, GridChildPanelHeight(context, childCount) - Scaled(context, 2.0F));
            const std::size_t row = index / layout.columns;
            rowExtra[row] = std::max(rowExtra[row], extra);
        }
        gridRowTop.resize(rows);
        float y = Scaled(context, 10.0F);
        for (std::size_t row = 0; row < rows; ++row) {
            gridRowTop[row] = y;
            y += layout.itemHeight + gap + rowExtra[row];
        }
        layout.contentHeight = y + Scaled(context, 10.0F);
        layout.scrollbarVisible = layout.contentHeight > viewport.height;
        layout.maxScroll = std::max(0.0F, layout.contentHeight - viewport.height);
    }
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
            !context.desc.feedback.empty()
                ? context.desc.feedback
                : (context.desc.model.search.empty() && context.desc.model.filter == Filter::All
                       ? std::string_view{"This folder is empty."}
                       : std::string_view{"No matching items."});
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, itemViewport, emptyMessage,
                                    context.desc.style.textMuted, 12.0F, kFontBody));
    }

    DUCT_TRY_ASSIGN(auto clip, context.canvas.BeginClipScope(
                                   {.min = Min(itemViewport), .max = Max(itemViewport)}));
    const bool popupOpen = context.desc.uiState.openMenu != Menu::None;
    DUCT_TRY_ASSIGN(auto background, Hit(context, "editor.asset_browser.content.background",
                                         itemViewport, popupOpen, true));
    if (background.contextPressed) {
        context.openContentContextMenu = true;
        RequestContextMenu(context, ContextMenuKind::Content, RenamePresentation::Content,
                           std::string(context.desc.model.currentFolderId));
    }
    struct GridOverlay {
        Rect card{};
        std::size_t assetIndex = 0;
        bool selected = false;
    };
    std::vector<GridOverlay> overlays;
    if (context.desc.model.viewMode == ViewMode::Grid) {
        const float gap = Scaled(context, 10.0F);
        for (std::size_t visibleIndex = 0; visibleIndex < entryCount; ++visibleIndex) {
            const std::size_t column = visibleIndex % layout.columns;
            const std::size_t rowIndex = visibleIndex / layout.columns;
            const float cardY = itemViewport.y +
                                (rowIndex < gridRowTop.size()
                                     ? gridRowTop[rowIndex]
                                     : Scaled(context, 10.0F) + static_cast<float>(rowIndex) *
                                                                    (layout.itemHeight + gap)) -
                                scroll;
            const Rect card{
                itemViewport.x + Scaled(context, 10.0F) +
                    static_cast<float>(column) * (layout.itemWidth + gap),
                cardY,
                layout.itemWidth,
                layout.itemHeight,
            };
            float attachedHeight = 0.0F;
            if (!items[visibleIndex].folder) {
                const auto& pending = context.desc.model.assets[items[visibleIndex].index];
                if (pending.expanded && pending.childCount > 0 &&
                    IsUnfiltered(context.desc.model)) {
                    attachedHeight =
                        std::max(0.0F, GridChildPanelHeight(context, pending.childCount) -
                                           Scaled(context, 2.0F));
                }
            }
            if (card.y + card.height + attachedHeight < itemViewport.y ||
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
                DUCT_TRY(Text(context, context.desc.fonts.body,
                              {.x = card.x + Scaled(context, 5.0F),
                               .y = card.y + previewHeight + Scaled(context, 7.0F)},
                              asset.label,
                              selected ? context.desc.style.text : context.desc.style.textSecondary,
                              kFontBody));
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
                          caption, context.desc.style.textMuted, kFontAnnotation));
            DUCT_TRY(cardClip.End());
            if (asset.childCount > 0 && IsUnfiltered(context.desc.model)) {
                DUCT_TRY(Fill(context, expand, context.desc.style.raised, Scaled(context, 3.0F)));
                DUCT_TRY(PaintAssetExpandIcon(context,
                                              {expand.x + Scaled(context, 2.0F),
                                               expand.y + Scaled(context, 2.0F),
                                               Scaled(context, 12.0F), Scaled(context, 12.0F)},
                                              asset, context.desc.style.textSecondary));
            }
            if (asset.expanded && asset.childCount > 0 && IsUnfiltered(context.desc.model)) {
                overlays.push_back({.card = card, .assetIndex = item.index, .selected = selected});
            }
        }
        for (const auto& overlay : overlays) {
            const auto& parent = context.desc.model.assets[overlay.assetIndex];
            const auto children = ChildAssetIndices(context.desc.model, parent.stableId);
            const float rowHeight = Scaled(context, 20.0F);
            const Rect panel{overlay.card.x,
                             overlay.card.y + overlay.card.height - Scaled(context, 2.0F),
                             overlay.card.width, GridChildPanelHeight(context, children.size())};
            DUCT_TRY(Fill(context, panel,
                          overlay.selected ? context.desc.style.surfaceSelected
                                           : context.desc.style.raised));
            for (std::size_t childIndex = 0; childIndex < children.size(); ++childIndex) {
                const auto& child = context.desc.model.assets[children[childIndex]];
                const Rect row{panel.x + Scaled(context, 8.0F),
                               panel.y + Scaled(context, 3.0F) +
                                   rowHeight * static_cast<float>(childIndex),
                               panel.width - Scaled(context, 12.0F), rowHeight};
                const std::string rowId =
                    "editor.asset_browser.asset.child." + std::string(child.stableId);
                DUCT_TRY_ASSIGN(auto entry, DrawAssetEntry(context, child, row, rowId, {},
                                                           popupOpen, RenamePresentation::Content));
                const bool selected = entry.selected;
                if (selected || entry.hovered) {
                    DUCT_TRY(Fill(context, row,
                                  selected ? context.desc.style.surfaceSelected
                                           : context.desc.style.raisedHover,
                                  Scaled(context, 2.0F)));
                }
                DUCT_TRY(Icon(context, child.icon,
                              {row.x, row.y + Scaled(context, 4.0F), Scaled(context, 12.0F),
                               Scaled(context, 12.0F)},
                              selected ? context.desc.style.text : 0xFFFFFFFFU));
                const Rect label{row.x, row.y, row.width - Scaled(context, 58.0F), row.height};
                DUCT_TRY(TextVerticalCenter(
                    context, context.desc.fonts.annotation, label, child.label,
                    selected ? context.desc.style.text : context.desc.style.textSecondary, 16.0F,
                    kFontAnnotation));
                DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation,
                                            {row.x + row.width - Scaled(context, 56.0F), row.y,
                                             Scaled(context, 56.0F), row.height},
                                            child.type, context.desc.style.textMuted, 0.0F,
                                            kFontAnnotation));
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
            if (selected) {
                DUCT_TRY(Fill(context, row, context.desc.style.surfaceSelected));
                DUCT_TRY(Fill(context,
                              {row.x, row.y + Scaled(context, 2.0F), Scaled(context, 2.0F),
                               row.height - Scaled(context, 4.0F)},
                              context.desc.style.accent));
            } else if (entry.hovered) {
                DUCT_TRY(Fill(context, row, context.desc.style.raisedHover));
            }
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
                const Rect nameRect{row.x + Scaled(context, 15.0F + iconX),
                                    row.y + Scaled(context, 1.0F),
                                    row.width * 0.32F - Scaled(context, 15.0F + iconX),
                                    row.height - Scaled(context, 2.0F)};
                DUCT_TRY(DrawRenameField(context, nameRect, asset.stableId, context.desc.fonts.body,
                                         entry.ownsRenameEditor));
            } else {
                DUCT_TRY(TextVerticalCenter(
                    context, context.desc.fonts.body, {row.x, row.y, row.width * 0.32F, row.height},
                    asset.label,
                    selected ? context.desc.style.text : context.desc.style.textSecondary,
                    15.0F + iconX, kFontBody));
            }
            std::string typeCaption =
                location.empty() ? std::string(asset.type) : location + std::string(asset.type);
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body,
                {row.x + row.width * 0.32F, row.y, row.width * 0.16F, row.height}, typeCaption,
                context.desc.style.textSecondary, 0.0F, kFontBody));
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body,
                {row.x + row.width * 0.48F, row.y, row.width * 0.10F, row.height}, asset.size,
                context.desc.style.textMuted, 0.0F, kFontBody));
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body,
                {row.x + row.width * 0.58F, row.y, row.width * 0.20F, row.height}, asset.modified,
                context.desc.style.textMuted, 0.0F, kFontBody));
            DUCT_TRY(TextVerticalCenter(
                context, context.desc.fonts.body,
                {row.x + row.width * 0.78F, row.y, row.width * 0.22F, row.height}, asset.status,
                context.desc.style.textSecondary, 0.0F, kFontBody));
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

[[nodiscard]] auto DrawFilterMenu(DrawContext& parent, const Rect& toolbar) -> Result<void> {
    if (parent.openFilterMenu)
        DUCT_TRY(dgui::OpenPopup(parent.dguiContext, kFilterMenuPopupId));
    DUCT_TRY_ASSIGN(const bool open, dgui::IsPopupOpen(parent.dguiContext, kFilterMenuPopupId));
    if (!open) {
        if (parent.desc.uiState.openMenu != Menu::None)
            parent.result.intents.emplace_back(SetOpenMenuIntent{.menu = Menu::None});
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto controls, ComputeToolbarLayout(ToDguiRect(toolbar), parent.scale));
    constexpr std::array<std::string_view, 5> kLabels{"All assets", "Static Mesh", "Scene",
                                                      "Material", "Texture"};
    const float itemHeight = Scaled(parent, 23.0F);
    const Rect filterControl = ToRect(controls.filter);
    const Rect menu{filterControl.x, toolbar.y + toolbar.height + Scaled(parent, 2.0F),
                    Scaled(parent, 120.0F),
                    Scaled(parent, 6.0F) + itemHeight * static_cast<float>(kLabels.size())};
    DUCT_TRY(dgui::SetNextWindowPosition(parent.dguiContext, {menu.x, menu.y}));
    DUCT_TRY(dgui::SetNextWindowSize(parent.dguiContext, {menu.width, menu.height}));
    DUCT_TRY_ASSIGN(
        auto style,
        dgui::StyleScope::Begin(parent.dguiContext, {.preset = dgui::StylePreset::Popup,
                                                     .padding = {0, 0},
                                                     .firstColor = parent.desc.style.popup,
                                                     .secondColor = parent.desc.style.borderStrong,
                                                     .popupRounding = Scaled(parent, 2.0F)}));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::PopupScope::Begin(parent.dguiContext, {.stableId = kFilterMenuPopupId,
                                                                 .noResize = true,
                                                                 .noMove = true,
                                                                 .noScrollbar = true,
                                                                 .noScrollWithMouse = true,
                                                                 .autoResize = false}));
    if (!popup.IsVisible())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto canvas, parent.canvas.CreateForActiveWindow());
    DrawContext context{canvas, parent.dguiContext, parent.desc, {}, parent.scale};
    Menu visibleMenu = Menu::Filter;
    DUCT_TRY(Fill(context, menu, context.desc.style.popup, Scaled(context, 2.0F)));
    DUCT_TRY(Stroke(context, menu, context.desc.style.borderStrong, Scaled(context, 2.0F),
                    context.scale.Value()));
    for (std::size_t index = 0; index < kLabels.size(); ++index) {
        const Rect item{menu.x + Scaled(context, 3.0F),
                        menu.y + Scaled(context, 3.0F) + static_cast<float>(index) * itemHeight,
                        menu.width - Scaled(context, 6.0F), itemHeight};
        const std::string id = "editor.asset_browser.filter_menu." + std::to_string(index);
        DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, item));
        const bool selected = static_cast<std::size_t>(context.desc.model.filter) == index;
        if (selected || interaction.hovered) {
            DUCT_TRY(
                Fill(context, item,
                     selected ? context.desc.style.surfaceSelected : context.desc.style.raisedHover,
                     context.scale.Value()));
        }
        DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, item, kLabels[index],
                                    selected ? context.desc.style.text
                                             : context.desc.style.textSecondary,
                                    7.0F, kFontBody));
        if (interaction.pressed) {
            context.result.intents.emplace_back(
                SetFilterIntent{.filter = static_cast<Filter>(index)});
            DUCT_TRY(dgui::CloseCurrentPopup(context.dguiContext));
            visibleMenu = Menu::None;
        }
    }
    parent.result.intents.insert(parent.result.intents.end(),
                                 std::make_move_iterator(context.result.intents.begin()),
                                 std::make_move_iterator(context.result.intents.end()));
    if (parent.desc.uiState.openMenu != visibleMenu)
        parent.result.intents.emplace_back(SetOpenMenuIntent{.menu = visibleMenu});
    DUCT_TRY(popup.End());
    return style.End();
}

[[nodiscard]] auto DrawFooter(DrawContext& context, const Rect& rect, const AssetModel* selected)
    -> Result<void> {
    const auto& desc = context.desc;
    DUCT_TRY_ASSIGN(auto clip, context.canvas.BeginClipScope({.min = Min(rect), .max = Max(rect)}));
    DUCT_TRY(Fill(context, rect, desc.style.toolbar));
    DUCT_TRY(HorizontalLine(context, rect.x, rect.x + rect.width, rect.y, desc.style.border));
    const float inset = Scaled(context, 12.0F);
    const float lineHeight = Scaled(context, 16.0F);
    auto line = [&](const Rect& bounds, const ui_theme::FontBinding& font, std::string_view text,
                    dgui::Color color, float size,
                    dgui::TextElideMode mode = dgui::TextElideMode::End) -> Result<void> {
        DUCT_TRY_ASSIGN(auto label, context.canvas.ElideText(font, text, bounds.width, mode));
        return TextVerticalCenter(context, font, bounds, label.text, color, 0.0F, size);
    };
    if (selected == nullptr) {
        DUCT_TRY(
            line({rect.x + inset, rect.y, std::max(0.0F, rect.width - inset * 2.0F), rect.height},
                 desc.fonts.body, desc.feedback, desc.style.textSecondary, kFontBody));
        return clip.End();
    }

    const std::string_view feedback = desc.feedback.empty() ? selected->status : desc.feedback;
    const bool hasMessage = !feedback.empty() || !selected->diagnostic.empty();
    const float messageWidth =
        hasMessage ? std::min(Scaled(context, 400.0F), rect.width * 0.42F) : 0.0F;
    const float dividerX = rect.x + rect.width - messageWidth;
    const float iconSize = Scaled(context, 18.0F);
    DUCT_TRY(Icon(context, selected->icon,
                  {rect.x + inset, rect.y + (rect.height - iconSize) * 0.5F, iconSize, iconSize},
                  desc.style.textSecondary));
    const float textX = rect.x + inset + iconSize + Scaled(context, 10.0F);
    const float textWidth = std::max(0.0F, dividerX - inset - textX);
    const float top = rect.y + Scaled(context, 6.0F);
    // The asset identity and operation receipt remain separate, even when either is long.
    std::string title{selected->label};
    if (!selected->type.empty()) {
        title += "  ·  ";
        title += selected->type;
    }
    DUCT_TRY(line({textX, top, textWidth, lineHeight}, desc.fonts.body, title, desc.style.text,
                  kFontBody));
    DUCT_TRY(line({textX, top + lineHeight, textWidth, lineHeight}, desc.fonts.annotation,
                  selected->sourcePath, desc.style.textSecondary, kFontAnnotation,
                  dgui::TextElideMode::Middle));
    if (hasMessage) {
        DUCT_TRY(VerticalLine(context, dividerX, rect.y + Scaled(context, 10.0F),
                              rect.y + rect.height - Scaled(context, 10.0F), desc.style.border));
        const float width = std::max(0.0F, messageWidth - inset * 2.0F);
        const float messageY = selected->diagnostic.empty() ? rect.y : top;
        const float messageHeight = selected->diagnostic.empty() ? rect.height : lineHeight;
        DUCT_TRY(line({dividerX + inset, messageY, width, messageHeight}, desc.fonts.body, feedback,
                      desc.style.textSecondary, kFontBody));
        DUCT_TRY(line({dividerX + inset, top + lineHeight, width, lineHeight},
                      desc.fonts.annotation, selected->diagnostic, desc.style.textSecondary,
                      kFontAnnotation));
    }
    return clip.End();
}

} // namespace

auto Draw(dgui::Canvas& canvas, const dgui::Context& dguiContext, const Desc& desc)
    -> Result<DrawResult> {
    DUCT_TRY_ASSIGN(auto layoutScale, dguiContext.LayoutScale());
    DUCT_TRY(ValidateSurfaceAvailability(desc.availability));
    if (desc.availability.state == SurfaceAvailabilityState::Unavailable) {
        DUCT_TRY(DrawUnavailableSurface(canvas, {.rect = desc.rect,
                                                 .availability = desc.availability,
                                                 .titleFont = desc.fonts.body,
                                                 .bodyFont = desc.fonts.annotation,
                                                 .background = desc.style.canvas,
                                                 .titleColor = desc.style.text,
                                                 .reasonColor = desc.style.textMuted,
                                                 .uiScale = layoutScale}));
        return Result<DrawResult>::Ok({});
    }
    DUCT_TRY(ValidateModel(desc.model));
    const Rect surface = ToRect(desc.rect);
    if (!dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F || desc.rect.Height() < 0.0F ||
        !std::isfinite(desc.uiState.preferredSourcesWidth) ||
        desc.uiState.preferredSourcesWidth < 0.0F || !std::isfinite(desc.uiState.sourceScroll) ||
        desc.uiState.sourceScroll < 0.0F || !std::isfinite(desc.uiState.contentScroll) ||
        desc.uiState.contentScroll < 0.0F ||
        static_cast<std::size_t>(desc.uiState.openMenu) > static_cast<std::size_t>(Menu::Filter) ||
        static_cast<std::size_t>(desc.uiState.contextMenu.kind) >
            static_cast<std::size_t>(ContextMenuKind::Content) ||
        !IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.annotation) ||
        !IsFinitePoint(desc.input.pointerPosition) || !IsFinitePoint(desc.input.pointerDelta) ||
        !IsFinitePoint(desc.input.scrollDelta)) {
        return Result<DrawResult>::Err(ErrorCode::InvalidData,
                                       "Asset browser surface description is invalid",
                                       ErrorSubsystem::Editor);
    }
    if (surface.width <= 260.0F || surface.height <= 54.0F) {
        return Result<DrawResult>::Ok({});
    }

    DUCT_TRY_ASSIGN(auto visibleFolders, ProjectFolders(desc.model));
    DUCT_TRY_ASSIGN(auto visibleAssets, ProjectAssets(desc.model));
    DUCT_TRY_ASSIGN(auto contentFolders, ProjectChildFolders(desc.model));
    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .result = {},
        .scale = layoutScale,
    };
    context.visibleFolders = visibleFolders;
    context.contentFolders = contentFolders;
    const Rect toolbar{surface.x, surface.y, surface.width, Scaled(context, kToolbarHeight)};
    const auto* selected = FindAsset(desc.model, desc.model.selectedAssetId);
    const float requestedFooterHeight =
        selected != nullptr ? 44.0F : (!desc.feedback.empty() ? 28.0F : 0.0F);
    const float footerHeight = std::min(Scaled(context, requestedFooterHeight),
                                        std::max(0.0F, surface.height - toolbar.height));
    const Rect body{surface.x, toolbar.y + toolbar.height, surface.width,
                    std::max(0.0F, surface.height - toolbar.height - footerHeight)};
    if (footerHeight > 0.0F) {
        const Rect footer{surface.x, body.y + body.height, surface.width, footerHeight};
        DUCT_TRY(DrawFooter(context, footer, selected));
    }
    DUCT_TRY(DrawToolbar(context, toolbar));
    DUCT_TRY_ASSIGN(auto split,
                    ComputeSplitLayout(body.width,
                                       desc.uiState.preferredSourcesWidth * context.scale.Value(),
                                       desc.uiState.sourcesOpen, context.scale));
    if (desc.uiState.sourcesOpen) {
        DUCT_TRY(DrawSourceTree(context, {body.x, body.y, split.sourcesWidth, body.height},
                                visibleFolders, visibleAssets));
    }
    DUCT_TRY(DrawContent(context,
                         {body.x + split.sourcesWidth, body.y, split.contentWidth, body.height},
                         visibleAssets));
    if (context.openFolderContextMenu || context.openAssetContextMenu) {
        context.openContentContextMenu = false;
    }
    DUCT_TRY(DrawFolderContextMenu(context));
    DUCT_TRY(DrawAssetContextMenu(context));
    DUCT_TRY(DrawContentContextMenu(context));
    if (desc.uiState.sourcesOpen && body.height > 0.0F) {
        const float dividerX = body.x + split.sourcesWidth;
        const Rect splitter{dividerX - Scaled(context, 3.0F), body.y, Scaled(context, 6.0F),
                            body.height};
        DUCT_TRY_ASSIGN(auto interaction,
                        Hit(context, "editor.asset_browser.sources.resize", splitter));
        if (interaction.hovered || interaction.active) {
            DUCT_TRY(
                dgui::SetPointerCursorShape(dguiContext, dgui::PointerCursorShape::ResizeEastWest));
        }
        if (interaction.active) {
            const float next = std::clamp(split.effectiveSourcesWidth + desc.input.pointerDelta.x,
                                          Scaled(context, 180.0F), split.maximumSourcesWidth);
            context.result.intents.emplace_back(
                SetSourcesWidthIntent{.width = next / context.scale.Value()});
        }
        DUCT_TRY(VerticalLine(context, dividerX, body.y, body.y + body.height,
                              interaction.hovered || interaction.active
                                  ? desc.style.accent
                                  : dgui::WithAlpha(desc.style.divider, 96),
                              interaction.hovered || interaction.active ? 2.0F : 1.0F));
    }
    DUCT_TRY(editor_widgets::DrawHeaderDropShadow(
        context.dguiContext, context.canvas,
        {.headerRect = ToDguiRect(toolbar), .scale = context.scale}));
    DUCT_TRY(DrawFilterMenu(context, toolbar));
    return Result<DrawResult>::Ok(std::move(context.result));
}

} // namespace duct::editor::asset_browser
