#include "engine/ui/editor_surfaces/editor_asset_browser_surface_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::asset_browser {

namespace {

[[nodiscard]] auto IsValidFont(const ui_theme::FontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto IsFinitePoint(dgui::Vec2 point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

} // namespace

void RequestContextMenu(DrawContext& context, ContextMenuKind kind, RenamePresentation presentation,
                        std::string target) {
    context.menuRequest = {
        .kind = kind, .presentation = presentation, .targetId = std::move(target)};
    context.result.intents.emplace_back(SetContextMenuIntent{.session = *context.menuRequest});
}

[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::Color color, float rounding)
    -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::Color color, float rounding,
                          float thickness) -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, rounding, thickness);
}

[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::Color color, float thickness) -> Result<void> {
    const float alignedY = std::floor(y / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = x0, .y = alignedY}, {.x = x1, .y = alignedY}, color,
                                  Scaled(context, thickness));
}

[[nodiscard]] auto VerticalLine(DrawContext& context, float x, float y0, float y1,
                                dgui::Color color, float thickness) -> Result<void> {
    const float alignedX = std::floor(x / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = alignedX, .y = y0}, {.x = alignedX, .y = y1}, color,
                                  Scaled(context, thickness));
}

[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::FontBinding& font,
                           std::string_view text) -> Result<dgui::Vec2> {
    return context.canvas.MeasureText(font, text);
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::FontBinding& font,
                        dgui::Vec2 position, std::string_view text, dgui::Color color)
    -> Result<void> {
    if (text.empty()) {
        return Result<void>::Ok();
    }
    return context.canvas.AddText(font, position, color, text);
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::FontBinding& font,
                                      const Rect& rect, std::string_view text, dgui::Color color,
                                      float leftInset) -> Result<void> {
    if (text.empty()) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto measured, Measure(context, font, text));
    DUCT_TRY_ASSIGN(auto clip, context.canvas.BeginClipScope({.min = Min(rect), .max = Max(rect)}));
    DUCT_TRY(Text(
        context, font,
        {.x = rect.x + Scaled(context, leftInset), .y = rect.y + (rect.height - measured.y) * 0.5F},
        text, color));
    return clip.End();
}

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect, bool disabled,
                       bool allowOverlap) -> Result<dgui::InteractionResult> {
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

[[nodiscard]] auto FindChildAssetIndices(const ChildAssetIndex& children,
                                         std::string_view parentStableId)
    -> std::span<const std::size_t> {
    const auto found = children.find(parentStableId);
    if (found == children.end()) {
        return {};
    }
    return found->second;
}

[[nodiscard]] auto DrawRowBackground(DrawContext& context, const Rect& row, bool selected,
                                     bool hovered, float rounding, float accentRounding)
    -> Result<void> {
    if (selected) {
        DUCT_TRY(Fill(context, row, context.desc.style.surfaceSelected, Scaled(context, rounding)));
        DUCT_TRY(Fill(context,
                      {row.x, row.y + Scaled(context, 2.0F), Scaled(context, 2.0F),
                       row.height - Scaled(context, 4.0F)},
                      context.desc.style.accent, Scaled(context, accentRounding)));
    } else if (hovered) {
        DUCT_TRY(Fill(context, row, context.desc.style.raisedHover, Scaled(context, rounding)));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawRenameField(DrawContext& context, const Rect& rect, std::string_view itemId,
                                   const ui_theme::FontBinding& font, bool ownsEditor)
    -> Result<void> {
    // One item may be visible in both the source tree and the content view. One edit owns the
    // native field; other presentations keep showing its draft without submitting it again.
    if (!ownsEditor || context.renameFieldDrawn) {
        return TextVerticalCenter(context, font, rect, context.desc.model.editingItemName,
                                  context.desc.style.text, 0.0F);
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

[[nodiscard]] auto IsUnfiltered(const Model& model) noexcept -> bool {
    return model.filter == Filter::All && model.search.empty();
}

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
        static_cast<std::size_t>(desc.uiState.contextMenu.kind) >
            static_cast<std::size_t>(ContextMenuKind::Content) ||
        !IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.annotation) ||
        !IsFinitePoint(desc.input.pointerPosition) || !IsFinitePoint(desc.input.pointerDelta) ||
        !IsFinitePoint(desc.input.scrollDelta)) {
        return Result<DrawResult>::Err(ErrorCode::InvalidData,
                                       "Asset browser surface description is invalid",
                                       ErrorSubsystem::Editor);
    }
    if (surface.width <= 260.0F * layoutScale.Value() ||
        surface.height <= 54.0F * layoutScale.Value()) {
        return Result<DrawResult>::Ok({});
    }

    const auto visibleFolders = ProjectFolders(desc.model);
    const auto visibleAssets = ProjectAssets(desc.model);
    const auto contentFolders = ProjectChildFolders(desc.model);
    const auto childAssets = GroupChildAssets(desc.model);
    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .result = {},
        .scale = layoutScale,
        .childAssets = &childAssets,
    };
    DUCT_TRY_ASSIGN(context.filterMenuOpen, dgui::IsPopupOpen(dguiContext, kFilterMenuPopupId));
    if (desc.uiState.sourcesOpen) {
        context.sourceTreeRows =
            BuildSourceTreeRows(desc.model, visibleFolders, *context.childAssets);
    }
    context.contentFolders = contentFolders;
    const Rect toolbar{surface.x, surface.y, surface.width, Scaled(context, kToolbarHeight)};
    const Rect body{surface.x, toolbar.y + toolbar.height, surface.width,
                    std::max(0.0F, surface.height - toolbar.height)};
    DUCT_TRY(DrawToolbar(context, toolbar));
    DUCT_TRY_ASSIGN(auto split,
                    ComputeSplitLayout(body.width,
                                       desc.uiState.preferredSourcesWidth * context.scale.Value(),
                                       desc.uiState.sourcesOpen, context.scale));
    if (desc.uiState.sourcesOpen) {
        DUCT_TRY(DrawSourceTree(context, {body.x, body.y, split.sourcesWidth, body.height},
                                visibleAssets));
    }
    const Rect content{body.x + split.sourcesWidth, body.y, split.contentWidth, body.height};
    DUCT_TRY(DrawContent(context, content, visibleAssets));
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
