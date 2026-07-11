#include "engine/ui/editor_surfaces/project_manager_visual_preview_controls.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto TextSize(const ui_theme::UiFontBinding& font, std::string_view text) noexcept
    -> dgui::DguiVec2 {
    auto measured = dgui::MeasureText(font, text);
    return measured.IsOk() ? measured.Unwrap() : dgui::DguiVec2{};
}

[[nodiscard]] auto SnapTextPosition(const dgui::DguiCanvas& canvas,
                                    const dgui::DguiVec2& pos) noexcept -> dgui::DguiVec2 {
    const float value = canvas.FramebufferScale();
    return dgui::DguiVec2{std::round(pos.x * value) / value, std::round(pos.y * value) / value};
}

void DrawText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
              const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text) noexcept {
    canvas.AddText(font, SnapTextPosition(canvas, pos), color, text).Unwrap();
}

void DrawClippedText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                     const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text,
                     const dgui::DguiVec2& clipMin, const dgui::DguiVec2& clipMax) noexcept {
    canvas.AddTextClipped(font, SnapTextPosition(canvas, pos), color, text, clipMin, clipMax)
        .Unwrap();
}

[[nodiscard]] auto BadgeColors(const ProjectManagerVisualCanvasContext& context,
                               ProjectManagerVisualTagTone tone) noexcept
    -> std::array<dgui::DguiColor, 3> {
    switch (tone) {
    case ProjectManagerVisualTagTone::Info:
        return {context.colors.tagInfoFill, context.colors.tagInfoBorder,
                context.colors.tagInfoText};
    case ProjectManagerVisualTagTone::Success:
        return {context.colors.tagSuccessFill, context.colors.tagSuccessBorder,
                context.colors.tagSuccessText};
    case ProjectManagerVisualTagTone::Warning:
        return {context.colors.tagWarningFill, context.colors.tagWarningBorder,
                context.colors.accent};
    case ProjectManagerVisualTagTone::Error:
        return {context.colors.tagErrorFill, context.colors.tagErrorBorder, context.colors.error};
    case ProjectManagerVisualTagTone::Neutral:
        break;
    }
    return {context.colors.tagNeutralFill, context.colors.border, context.colors.secondary};
}

[[nodiscard]] auto DrawIcon(const ProjectManagerVisualCanvasContext& context,
                            ui_theme::EditorIconRole role, const dgui::DguiVec2& min,
                            const dgui::DguiVec2& max, dgui::DguiColor tint) -> Result<void> {
    auto icon = context.icons.Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(), "ProjectManager visual preview icon: " +
                                                      std::string(icon.GetMessage()));
    }
    const auto desc = icon.Unwrap();
    context.canvas
        .AddImage(desc.texture, min, max,
                  dgui::DguiUvRect{
                      .u0 = desc.uv.u0, .v0 = desc.uv.v0, .u1 = desc.uv.u1, .v1 = desc.uv.v1},
                  tint)
        .Unwrap();
    return Result<void>::Ok();
}

void DrawControlFrame(const ProjectManagerVisualCanvasContext& context, const dgui::DguiVec2& min,
                      const dgui::DguiVec2& max, bool hovered, bool active) {
    const dgui::DguiColor fill =
        active ? context.colors.surfaceActive
               : (hovered ? context.colors.controlHover : context.colors.control);
    const dgui::DguiColor border =
        active ? context.colors.accent
               : (hovered ? context.colors.borderStrong : context.colors.border);
    context.canvas.AddRectFilled(min, max, fill, 4.0F).Unwrap();
    context.canvas.AddRect(min, max, border, 4.0F, active ? 1.5F : 1.0F).Unwrap();
}

} // namespace

auto ProjectManagerVisualBadgeWidth(const ProjectManagerVisualCanvasContext& context,
                                    std::string_view label) noexcept -> float {
    return TextSize(context.fonts.small, label).x + 20.0F;
}

void DrawProjectManagerVisualBadge(const ProjectManagerVisualCanvasContext& context,
                                   std::string_view label, ProjectManagerVisualTagTone tone,
                                   dgui::DguiVec2 min) noexcept {
    const auto colors = BadgeColors(context, tone);
    const float width = ProjectManagerVisualBadgeWidth(context, label);
    const dgui::DguiVec2 max{min.x + width, min.y + 28.0F};
    context.canvas.AddRectFilled(min, max, colors[0], 4.0F).Unwrap();
    context.canvas.AddRect(min, max, colors[1], 4.0F).Unwrap();
    const dgui::DguiVec2 size = TextSize(context.fonts.small, label);
    DrawText(
        context.canvas, context.fonts.small,
        dgui::DguiVec2{min.x + (width - size.x) * 0.5F, min.y + (28.0F - size.y) * 0.5F - 1.0F},
        colors[2], label);
}

auto DrawProjectManagerVisualButton(const ProjectManagerVisualCanvasContext& context,
                                    const ProjectManagerVisualButtonDesc& desc) -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = desc.stableId,
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;

    dgui::DguiColor fill = hovered ? context.colors.controlHover : context.colors.control;
    dgui::DguiColor border = hovered ? context.colors.borderStrong : context.colors.border;
    dgui::DguiColor foreground = context.colors.text;
    if (desc.tone == ProjectManagerVisualButtonTone::Primary) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = context.colors.textOnAccent;
    } else if (desc.tone == ProjectManagerVisualButtonTone::Danger) {
        foreground = context.colors.error;
        border = hovered ? context.colors.error : context.colors.border;
    }
    if (active && desc.tone != ProjectManagerVisualButtonTone::Primary) {
        fill = context.colors.popup;
    }
    context.canvas.AddRectFilled(desc.min, desc.max, fill, 4.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, 4.0F).Unwrap();

    constexpr float kIconSize = 24.0F;
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    float iconX = 0.0F;
    float textX = 0.0F;
    if (!desc.drawIcon) {
        textX = desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F;
    } else if (desc.contentLayout == ProjectManagerVisualButtonContentLayout::ActionColumns) {
        auto content = ResolveProjectManagerVisualActionContentLayout(desc.max.x - desc.min.x);
        if (content.IsErr()) {
            return Result<bool>::Err(content.GetError(), std::string(content.GetMessage()));
        }
        iconX = desc.min.x + content.Unwrap().iconX;
        textX = desc.min.x + content.Unwrap().textX;
    } else {
        constexpr float kIconTextGap = 10.0F;
        auto content = ResolveProjectManagerVisualCenteredContentLayout(
            desc.max.x - desc.min.x, kIconSize, kIconTextGap, labelSize.x);
        if (content.IsErr()) {
            return Result<bool>::Err(content.GetError(), std::string(content.GetMessage()));
        }
        iconX = desc.min.x + content.Unwrap().iconX;
        textX = desc.min.x + content.Unwrap().textX;
    }

    auto vertical = ResolveProjectManagerVisualButtonVerticalLayout(desc.max.y - desc.min.y,
                                                                    kIconSize, labelSize.y);
    if (vertical.IsErr()) {
        return Result<bool>::Err(vertical.GetError(), std::string(vertical.GetMessage()));
    }
    if (desc.drawIcon) {
        const dgui::DguiVec2 iconMin{iconX, desc.min.y + vertical.Unwrap().iconY};
        const dgui::DguiColor iconForeground =
            desc.iconTone == ProjectManagerVisualButtonIconTone::Accent ? context.colors.accent
                                                                        : foreground;
        auto icon =
            DrawIcon(context, desc.iconRole, iconMin,
                     dgui::DguiVec2{iconMin.x + kIconSize, iconMin.y + kIconSize}, iconForeground);
        if (icon.IsErr()) {
            return Result<bool>::Err(icon.GetError(), std::string(icon.GetMessage()));
        }
    }
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{textX, desc.min.y + vertical.Unwrap().textY}, foreground, desc.label);
    return Result<bool>::Ok(clicked);
}

auto DrawProjectManagerVisualTextButton(const ProjectManagerVisualCanvasContext& context,
                                        const ProjectManagerVisualTextButtonDesc& desc)
    -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = desc.stableId,
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
        .disabled = !desc.enabled,
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const bool pressed = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;

    dgui::DguiColor fill = hovered ? context.colors.controlHover : context.colors.control;
    dgui::DguiColor border = hovered ? context.colors.borderStrong : context.colors.border;
    dgui::DguiColor foreground = desc.enabled ? context.colors.text : context.colors.muted;
    if (desc.tone == ProjectManagerVisualButtonTone::Primary && desc.enabled) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = context.colors.textOnAccent;
    } else if (desc.tone == ProjectManagerVisualButtonTone::Danger && desc.enabled) {
        fill = hovered ? context.colors.dangerHover : context.colors.danger;
        border = fill;
        foreground = context.colors.textOnAccent;
    }
    if (active && desc.tone == ProjectManagerVisualButtonTone::Secondary) {
        fill = context.colors.popup;
    }
    context.canvas.AddRectFilled(desc.min, desc.max, fill, 4.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, 4.0F).Unwrap();
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F,
                            desc.min.y + (desc.max.y - desc.min.y - labelSize.y) * 0.5F - 1.0F},
             foreground, desc.label);
    return Result<bool>::Ok(pressed);
}

auto DrawProjectManagerVisualFilterButton(const ProjectManagerVisualCanvasContext& context,
                                          const ProjectManagerVisualFilterButtonDesc& desc)
    -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = desc.stableId,
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;

    const dgui::DguiColor fill =
        desc.selected ? context.colors.surfaceSelected
                      : (hovered ? context.colors.controlHover : context.colors.control);
    const dgui::DguiColor border = desc.selected ? context.colors.accent : context.colors.border;
    context.canvas.AddRectFilled(desc.min, desc.max, fill, 4.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, 4.0F).Unwrap();
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F,
                            desc.min.y + (desc.max.y - desc.min.y - labelSize.y) * 0.5F - 1.0F},
             desc.selected ? context.colors.accent : context.colors.secondary, desc.label);
    return Result<bool>::Ok(clicked);
}

auto DrawProjectManagerVisualProjectRow(const ProjectManagerVisualCanvasContext& context,
                                        const ProjectManagerVisualProjectRowDesc& desc)
    -> Result<ProjectManagerVisualProjectRowResult> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = desc.stableId,
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
    });
    if (hit.IsErr()) {
        return Result<ProjectManagerVisualProjectRowResult>::Err(hit.GetError(),
                                                                 std::string(hit.GetMessage()));
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;

    context.canvas
        .AddRectFilled(desc.min, desc.max, hovered ? context.colors.cardHover : context.colors.card,
                       5.0F)
        .Unwrap();
    context.canvas
        .AddRect(desc.min, desc.max, desc.selected ? context.colors.accent : context.colors.border,
                 5.0F, desc.selected ? 1.5F : 1.0F)
        .Unwrap();

    constexpr float kStarSize = 26.0F;
    const dgui::DguiVec2 starMin{desc.min.x + 16.0F,
                                 desc.min.y + (desc.max.y - desc.min.y - kStarSize) * 0.5F};
    auto star = DrawIcon(context,
                         desc.favorite ? ui_theme::EditorIconRole::ProjectManagerFavoriteFilled
                                       : ui_theme::EditorIconRole::ProjectManagerFavoriteOutline,
                         starMin, dgui::DguiVec2{starMin.x + kStarSize, starMin.y + kStarSize},
                         desc.favorite ? context.colors.accent : context.colors.muted);
    if (star.IsErr()) {
        return Result<ProjectManagerVisualProjectRowResult>::Err(star.GetError(),
                                                                 std::string(star.GetMessage()));
    }

    const dgui::DguiVec2 thumbMin{
        desc.min.x + 64.0F, desc.min.y + (desc.max.y - desc.min.y - desc.thumbnailSize) * 0.5F};
    const dgui::DguiVec2 thumbMax{thumbMin.x + desc.thumbnailSize, thumbMin.y + desc.thumbnailSize};
    context.canvas.AddRectFilled(thumbMin, thumbMax, context.colors.thumbnail, 4.0F).Unwrap();
    context.canvas.AddRect(thumbMin, thumbMax, context.colors.border, 4.0F).Unwrap();
    if (desc.missingPath) {
        const dgui::DguiVec2 folderMin{thumbMin.x + 38.0F, thumbMin.y + 38.0F};
        auto folder = DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                               folderMin, dgui::DguiVec2{folderMin.x + 36.0F, folderMin.y + 36.0F},
                               context.colors.muted);
        if (folder.IsErr()) {
            return Result<ProjectManagerVisualProjectRowResult>::Err(
                folder.GetError(), std::string(folder.GetMessage()));
        }
        auto warning =
            DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerMissingPath,
                     dgui::DguiVec2{thumbMax.x - 28.0F, thumbMax.y - 28.0F},
                     dgui::DguiVec2{thumbMax.x - 4.0F, thumbMax.y - 4.0F}, context.colors.error);
        if (warning.IsErr()) {
            return Result<ProjectManagerVisualProjectRowResult>::Err(
                warning.GetError(), std::string(warning.GetMessage()));
        }
    }

    const float textLeft = thumbMax.x + 24.0F;
    const float textRight = desc.max.x - 18.0F;
    const bool wide = desc.responsiveClass == ui::ProjectManagerResponsiveClass::Wide;
    DrawClippedText(context.canvas, context.fonts.heading,
                    dgui::DguiVec2{textLeft, desc.min.y + (wide ? 27.0F : 20.0F)},
                    context.colors.text, desc.name, dgui::DguiVec2{textLeft, desc.min.y},
                    dgui::DguiVec2{textRight, desc.max.y});
    DrawClippedText(context.canvas, context.fonts.ui,
                    dgui::DguiVec2{textLeft, desc.min.y + (wide ? 61.0F : 52.0F)},
                    context.colors.secondary, desc.path, dgui::DguiVec2{textLeft, desc.min.y},
                    dgui::DguiVec2{textRight, desc.max.y});
    if (desc.showLowPriorityMeta) {
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{textLeft, desc.min.y + 104.0F}, context.colors.muted,
                        desc.meta, dgui::DguiVec2{textLeft, desc.min.y},
                        dgui::DguiVec2{textRight, desc.max.y});
    }

    if (!desc.tags.empty()) {
        float totalWidth = 0.0F;
        for (std::size_t i = 0; i < desc.tags.size(); ++i) {
            totalWidth += ProjectManagerVisualBadgeWidth(context, desc.tags[i].label);
            if (i + 1 < desc.tags.size()) {
                totalWidth += 8.0F;
            }
        }
        float tagX = desc.max.x - 18.0F - totalWidth;
        for (const ProjectManagerVisualTagDesc& tag : desc.tags) {
            DrawProjectManagerVisualBadge(
                context, tag.label, tag.tone,
                dgui::DguiVec2{tagX, desc.min.y + (wide ? 76.0F : 68.0F)});
            tagX += ProjectManagerVisualBadgeWidth(context, tag.label) + 8.0F;
        }
    } else if (!desc.status.empty()) {
        const float width = ProjectManagerVisualBadgeWidth(context, desc.status);
        DrawProjectManagerVisualBadge(
            context, desc.status, desc.statusTone,
            dgui::DguiVec2{desc.max.x - 18.0F - width, desc.min.y + (wide ? 76.0F : 68.0F)});
    }

    return Result<ProjectManagerVisualProjectRowResult>::Ok(
        ProjectManagerVisualProjectRowResult{.clicked = clicked});
}

auto DrawProjectManagerVisualTemplateCard(const ProjectManagerVisualCanvasContext& context,
                                          const ProjectManagerVisualTemplateCardDesc& desc)
    -> Result<ProjectManagerVisualTemplateCardResult> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = desc.stableId,
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
    });
    if (hit.IsErr()) {
        return Result<ProjectManagerVisualTemplateCardResult>::Err(hit.GetError(),
                                                                   std::string(hit.GetMessage()));
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;

    context.canvas
        .AddRectFilled(desc.min, desc.max, hovered ? context.colors.cardHover : context.colors.card,
                       5.0F)
        .Unwrap();
    context.canvas
        .AddRect(desc.min, desc.max, desc.selected ? context.colors.accent : context.colors.border,
                 5.0F, desc.selected ? 1.5F : 1.0F)
        .Unwrap();

    const dgui::DguiVec2 previewMin{desc.min.x + 10.0F, desc.min.y + 10.0F};
    const dgui::DguiVec2 previewMax{desc.max.x - 10.0F, previewMin.y + desc.previewHeight};
    context.canvas.AddRectFilled(previewMin, previewMax, context.colors.metadata, 4.0F).Unwrap();
    context.canvas.AddRect(previewMin, previewMax, context.colors.border, 4.0F).Unwrap();

    const float textLeft = desc.min.x + 14.0F;
    const float textRight = desc.max.x - 14.0F;
    const float titleY = previewMax.y + 14.0F;
    DrawClippedText(context.canvas, context.fonts.ui, dgui::DguiVec2{textLeft, titleY},
                    context.colors.text, desc.name, dgui::DguiVec2{textLeft, desc.min.y},
                    dgui::DguiVec2{textRight, desc.max.y});
    DrawClippedText(context.canvas, context.fonts.small, dgui::DguiVec2{textLeft, titleY + 31.0F},
                    context.colors.secondary, desc.descriptionLine1,
                    dgui::DguiVec2{textLeft, desc.min.y}, dgui::DguiVec2{textRight, desc.max.y});
    DrawClippedText(context.canvas, context.fonts.small, dgui::DguiVec2{textLeft, titleY + 51.0F},
                    context.colors.secondary, desc.descriptionLine2,
                    dgui::DguiVec2{textLeft, desc.min.y}, dgui::DguiVec2{textRight, desc.max.y});

    float tagX = textLeft;
    for (const ProjectManagerVisualTagDesc& tag : desc.tags) {
        DrawProjectManagerVisualBadge(context, tag.label, tag.tone,
                                      dgui::DguiVec2{tagX, desc.max.y - 38.0F});
        tagX += ProjectManagerVisualBadgeWidth(context, tag.label) + 8.0F;
    }

    return Result<ProjectManagerVisualTemplateCardResult>::Ok(
        ProjectManagerVisualTemplateCardResult{.clicked = clicked});
}

auto DrawProjectManagerVisualModalHeader(const ProjectManagerVisualCanvasContext& context,
                                         const ProjectManagerVisualModalHeaderDesc& desc)
    -> Result<ProjectManagerVisualModalHeaderResult> {
    if (desc.fillBody) {
        context.canvas.AddRectFilled(desc.min, desc.max, context.colors.modal, 6.0F).Unwrap();
    }
    context.canvas.AddRectFilled(desc.min, desc.headerMax, context.colors.modalHeader, 6.0F)
        .Unwrap();
    const float headerLineY = desc.headerLineY > 0.0F ? desc.headerLineY : desc.headerMax.y;
    context.canvas
        .AddLine(dgui::DguiVec2{desc.min.x, headerLineY}, dgui::DguiVec2{desc.max.x, headerLineY},
                 context.colors.border)
        .Unwrap();
    DrawText(context.canvas, context.fonts.heading, desc.titlePos, context.colors.text, desc.title);

    const dgui::DguiVec2 closeMin{desc.max.x - 48.0F, desc.min.y + 11.0F};
    const dgui::DguiVec2 closeMax{desc.max.x - 12.0F, closeMin.y + 36.0F};
    auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = desc.closeStableId,
        .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
    });
    if (closeHit.IsErr()) {
        return Result<ProjectManagerVisualModalHeaderResult>::Err(
            closeHit.GetError(), std::string(closeHit.GetMessage()));
    }
    const bool closeHovered = closeHit.Unwrap().hovered;
    if (closeHovered) {
        context.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover, 4.0F)
            .Unwrap();
    }
    constexpr float kCloseIconSize = 20.0F;
    const dgui::DguiVec2 closeIconMin{closeMin.x + 8.0F, closeMin.y + 8.0F};
    auto closeIcon =
        DrawIcon(context, ui_theme::EditorIconRole::ChromeClose, closeIconMin,
                 dgui::DguiVec2{closeIconMin.x + kCloseIconSize, closeIconMin.y + kCloseIconSize},
                 closeHovered ? context.colors.text : context.colors.secondary);
    if (closeIcon.IsErr()) {
        return Result<ProjectManagerVisualModalHeaderResult>::Err(
            closeIcon.GetError(), std::string(closeIcon.GetMessage()));
    }

    return Result<ProjectManagerVisualModalHeaderResult>::Ok(
        ProjectManagerVisualModalHeaderResult{.closeClicked = closeHit.Unwrap().pressed});
}

void DrawProjectManagerVisualModalFooter(const ProjectManagerVisualCanvasContext& context,
                                         dgui::DguiVec2 footerMin, dgui::DguiVec2 max) noexcept {
    context.canvas.AddRectFilled(footerMin, max, context.colors.modalFooter, 6.0F).Unwrap();
    context.canvas.AddLine(footerMin, dgui::DguiVec2{max.x, footerMin.y}, context.colors.border)
        .Unwrap();
}

auto DrawProjectManagerVisualSearchField(const ProjectManagerVisualCanvasContext& context,
                                         const char* stableId, const char* hint, char* buffer,
                                         std::size_t bufferSize, dgui::DguiVec2 min,
                                         dgui::DguiVec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.search, 4.0F).Unwrap();
    context.canvas.AddRect(min, max, context.colors.border, 4.0F).Unwrap();
    const float height = max.y - min.y;
    constexpr float kIconSize = 24.0F;
    const dgui::DguiVec2 searchIconMin{min.x + 12.0F, min.y + (height - kIconSize) * 0.5F};
    auto searchIcon =
        DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSearch, searchIconMin,
                 dgui::DguiVec2{searchIconMin.x + kIconSize, searchIconMin.y + kIconSize},
                 context.colors.muted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }

    auto cursor = context.canvas.SetCursorScreenPosition(dgui::DguiVec2{min.x + 42.0F, min.y});
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = context.canvas.SetNextItemWidth(max.x - min.x - 50.0F);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    const dgui::DguiVec2 inputPadding{0.0F,
                                      std::max(0.0F, (height - context.fonts.ui.sizePx) * 0.5F)};
    auto inputStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding = inputPadding,
        .firstColor = context.colors.transparentOverlay,
    });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = stableId,
        .placeholder = hint,
        .buffer = buffer,
        .bufferSize = bufferSize,
        .width = max.x - min.x - 50.0F,
    });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerVisualSelect(const ProjectManagerVisualCanvasContext& context,
                                    const char* stableId, std::span<const char* const> items,
                                    int& selectedIndex, dgui::DguiVec2 min, dgui::DguiVec2 max)
    -> Result<void> {
    if (items.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager visual select requires options");
    }
    selectedIndex = std::clamp(selectedIndex, 0, static_cast<int>(items.size()) - 1);

    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = stableId,
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const std::string popupId = std::string(stableId) + ".popup";
    const bool hovered = hit.Unwrap().hovered;
    auto popupOpen = context.canvas.IsPopupOpen(popupId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(popupOpen.GetError(), std::string(popupOpen.GetMessage()));
    }
    const bool active = hit.Unwrap().active || popupOpen.Unwrap();
    if (hit.Unwrap().pressed) {
        auto opened = context.canvas.OpenPopup(popupId);
        if (opened.IsErr()) {
            return opened;
        }
    }

    DrawControlFrame(context, min, max, hovered, active);
    const char* selected = items[static_cast<std::size_t>(selectedIndex)];
    const dgui::DguiVec2 selectedSize = TextSize(context.fonts.ui, selected);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x + 14.0F, min.y + (max.y - min.y - selectedSize.y) * 0.5F - 1.0F},
             context.colors.text, selected);
    constexpr float kChevronSize = 20.0F;
    const dgui::DguiVec2 chevronMin{max.x - 30.0F, min.y + (max.y - min.y - kChevronSize) * 0.5F};
    auto chevron =
        DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSortChevron, chevronMin,
                 dgui::DguiVec2{chevronMin.x + kChevronSize, chevronMin.y + kChevronSize},
                 context.colors.secondary);

    auto popupPlacement = context.canvas.SetNextWindowPosition(dgui::DguiVec2{min.x, max.y + 4.0F});
    if (popupPlacement.IsErr()) {
        return popupPlacement;
    }
    auto popupSize = context.canvas.SetNextWindowSize(dgui::DguiVec2{max.x - min.x, 0.0F});
    if (popupSize.IsErr()) {
        return popupSize;
    }
    auto popupStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::Popup,
        .padding = dgui::DguiVec2{6.0F, 6.0F},
        .firstColor = context.colors.popup,
        .secondColor = context.colors.popupBorder,
    });
    if (popupStyleResult.IsErr()) {
        return Result<void>::Err(popupStyleResult.GetError(),
                                 std::string(popupStyleResult.GetMessage()));
    }
    auto popupStyle = std::move(popupStyleResult).Unwrap();
    auto popupScopeResult =
        context.canvas.BeginPopupScope(dgui::DguiCanvasPopupDesc{.stableId = popupId});
    if (popupScopeResult.IsErr()) {
        return Result<void>::Err(popupScopeResult.GetError(),
                                 std::string(popupScopeResult.GetMessage()));
    }
    auto popupScope = std::move(popupScopeResult).Unwrap();
    if (popupScope.IsVisible()) {
        for (int index = 0; index < static_cast<int>(items.size()); ++index) {
            auto option = context.canvas.SelectOption(dgui::DguiCanvasSelectOptionDesc{
                .stableId = popupId + "." + std::to_string(index),
                .label = items[static_cast<std::size_t>(index)],
                .selected = selectedIndex == index,
            });
            if (option.IsErr()) {
                return Result<void>::Err(option.GetError(), std::string(option.GetMessage()));
            }
            if (option.Unwrap().pressed) {
                selectedIndex = index;
            }
        }
    }

    if (chevron.IsErr()) {
        return chevron;
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerVisualPathField(const ProjectManagerVisualCanvasContext& context,
                                       const char* stableId, char* buffer, std::size_t bufferSize,
                                       dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    constexpr float kBrowseWidth = 44.0F;
    constexpr float kControlGap = 8.0F;
    const dgui::DguiVec2 fieldMax{max.x - kBrowseWidth - kControlGap, max.y};

    context.canvas.AddRectFilled(min, fieldMax, context.colors.control, 4.0F).Unwrap();
    auto cursor = context.canvas.SetCursorScreenPosition(min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = context.canvas.SetNextItemWidth(fieldMax.x - min.x);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto inputStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding =
            dgui::DguiVec2{12.0F,
                           std::max(0.0F, (fieldMax.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
        .firstColor = context.colors.transparentOverlay,
    });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    const std::string fieldId = std::string(stableId) + ".location";
    auto input = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = fieldId,
        .buffer = buffer,
        .bufferSize = bufferSize,
        .width = fieldMax.x - min.x,
    });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    const bool fieldHovered = input.Unwrap().hovered;
    const bool fieldActive = input.Unwrap().active;
    inputStyle.Reset();
    context.canvas
        .AddRect(min, fieldMax,
                 fieldActive ? context.colors.accent
                             : (fieldHovered ? context.colors.borderStrong : context.colors.border),
                 4.0F, fieldActive ? 1.5F : 1.0F)
        .Unwrap();

    const dgui::DguiVec2 browseMin{max.x - kBrowseWidth, min.y};
    const std::string browseId = std::string(stableId) + ".browse";
    auto browse = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = browseId,
        .rect = dgui::DguiRect{.min = browseMin, .max = max},
    });
    if (browse.IsErr()) {
        return Result<void>::Err(browse.GetError(), std::string(browse.GetMessage()));
    }
    const bool browseHovered = browse.Unwrap().hovered;
    const bool browseActive = browse.Unwrap().active;
    DrawControlFrame(context, browseMin, max, browseHovered, browseActive);
    constexpr float kIconSize = 20.0F;
    const dgui::DguiVec2 iconMin{browseMin.x + (kBrowseWidth - kIconSize) * 0.5F,
                                 browseMin.y + (max.y - min.y - kIconSize) * 0.5F};
    return DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder, iconMin,
                    dgui::DguiVec2{iconMin.x + kIconSize, iconMin.y + kIconSize},
                    browseHovered ? context.colors.text : context.colors.secondary);
}

auto DrawProjectManagerVisualTextField(const ProjectManagerVisualCanvasContext& context,
                                       const char* stableId, char* buffer, std::size_t bufferSize,
                                       dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, 4.0F).Unwrap();
    auto cursor = context.canvas.SetCursorScreenPosition(min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = context.canvas.SetNextItemWidth(max.x - min.x);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto inputStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding =
            dgui::DguiVec2{12.0F, std::max(0.0F, (max.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
        .firstColor = context.colors.transparentOverlay,
    });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = stableId,
        .buffer = buffer,
        .bufferSize = bufferSize,
        .width = max.x - min.x,
    });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    const bool hovered = input.Unwrap().hovered;
    const bool active = input.Unwrap().active;
    inputStyle.Reset();
    context.canvas
        .AddRect(min, max,
                 active ? context.colors.accent
                        : (hovered ? context.colors.borderStrong : context.colors.border),
                 4.0F, active ? 1.5F : 1.0F)
        .Unwrap();
    return Result<void>::Ok();
}

auto DrawProjectManagerVisualMultilineField(const ProjectManagerVisualCanvasContext& context,
                                            const char* stableId, char* buffer,
                                            std::size_t bufferSize, dgui::DguiVec2 min,
                                            dgui::DguiVec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, 4.0F).Unwrap();
    auto cursor = context.canvas.SetCursorScreenPosition(min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto inputStyleResult = context.canvas.BeginStyleScope(dgui::DguiCanvasStyleScopeDesc{
        .preset = dgui::DguiCanvasStylePreset::TransparentInput,
        .padding = dgui::DguiVec2{12.0F, 10.0F},
        .firstColor = context.colors.transparentOverlay,
    });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = context.canvas.TextInput(dgui::DguiCanvasTextInputDesc{
        .stableId = stableId,
        .buffer = buffer,
        .bufferSize = bufferSize,
        .multilineSize = dgui::DguiVec2{max.x - min.x, max.y - min.y},
        .multiline = true,
    });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    const bool hovered = input.Unwrap().hovered;
    const bool active = input.Unwrap().active;
    inputStyle.Reset();
    context.canvas
        .AddRect(min, max,
                 active ? context.colors.accent
                        : (hovered ? context.colors.borderStrong : context.colors.border),
                 4.0F, active ? 1.5F : 1.0F)
        .Unwrap();
    return Result<void>::Ok();
}

auto DrawProjectManagerVisualCheckboxRow(const ProjectManagerVisualCanvasContext& context,
                                         const char* stableId, std::string_view label, bool& value,
                                         bool required, dgui::DguiVec2 min, dgui::DguiVec2 max)
    -> Result<void> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = stableId,
        .rect = dgui::DguiRect{.min = min, .max = max},
        .disabled = required,
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    if (hit.Unwrap().pressed) {
        value = !value;
    }
    const bool hovered = hit.Unwrap().hovered;
    if (hovered) {
        context.canvas.AddRectFilled(min, max, context.colors.popup, 3.0F).Unwrap();
    }
    context.canvas
        .AddLine(dgui::DguiVec2{min.x, max.y - 1.0F}, dgui::DguiVec2{max.x, max.y - 1.0F},
                 context.colors.divider)
        .Unwrap();

    constexpr float kBoxSize = 18.0F;
    const dgui::DguiVec2 boxMin{min.x, min.y + (max.y - min.y - kBoxSize) * 0.5F};
    const dgui::DguiVec2 boxMax{boxMin.x + kBoxSize, boxMin.y + kBoxSize};
    context.canvas
        .AddRectFilled(boxMin, boxMax,
                       value ? context.colors.checkboxOnFill : context.colors.control, 3.0F)
        .Unwrap();
    context.canvas
        .AddRect(boxMin, boxMax, value ? context.colors.accent : context.colors.borderStrong, 3.0F)
        .Unwrap();
    if (value) {
        context.canvas
            .AddLine(dgui::DguiVec2{boxMin.x + 4.0F, boxMin.y + 9.0F},
                     dgui::DguiVec2{boxMin.x + 7.5F, boxMin.y + 12.5F}, context.colors.textOnAccent,
                     2.0F)
            .Unwrap();
        context.canvas
            .AddLine(dgui::DguiVec2{boxMin.x + 7.5F, boxMin.y + 12.5F},
                     dgui::DguiVec2{boxMin.x + 14.0F, boxMin.y + 5.5F}, context.colors.textOnAccent,
                     2.0F)
            .Unwrap();
    }
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.small, label);
    DrawText(context.canvas, context.fonts.small,
             dgui::DguiVec2{boxMax.x + 10.0F, min.y + (max.y - min.y - labelSize.y) * 0.5F - 1.0F},
             required ? context.colors.secondary : context.colors.text, label);
    if (required) {
        constexpr std::string_view kRequired = "Required";
        const dgui::DguiVec2 requiredSize = TextSize(context.fonts.small, kRequired);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{max.x - requiredSize.x,
                                min.y + (max.y - min.y - requiredSize.y) * 0.5F - 1.0F},
                 context.colors.muted, kRequired);
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerVisualToggle(const ProjectManagerVisualCanvasContext& context,
                                    const char* stableId, bool& value, dgui::DguiVec2 min,
                                    dgui::DguiVec2 max) -> Result<void> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .stableId = stableId,
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    if (hit.Unwrap().pressed) {
        value = !value;
    }
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;
    DrawControlFrame(context, min, max, hovered, active);

    const char* stateLabel = value ? "On" : "Off";
    const dgui::DguiVec2 stateSize = TextSize(context.fonts.ui, stateLabel);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x + 14.0F, min.y + (max.y - min.y - stateSize.y) * 0.5F - 1.0F},
             value ? context.colors.text : context.colors.secondary, stateLabel);

    constexpr float kTrackWidth = 46.0F;
    constexpr float kTrackHeight = 24.0F;
    const dgui::DguiVec2 trackMin{max.x - 14.0F - kTrackWidth,
                                  min.y + (max.y - min.y - kTrackHeight) * 0.5F};
    const dgui::DguiVec2 trackMax{trackMin.x + kTrackWidth, trackMin.y + kTrackHeight};
    context.canvas
        .AddRectFilled(trackMin, trackMax,
                       value ? context.colors.toggleOnFill : context.colors.toggleOffFill,
                       kTrackHeight * 0.5F)
        .Unwrap();
    context.canvas
        .AddRect(trackMin, trackMax, value ? context.colors.accent : context.colors.borderStrong,
                 kTrackHeight * 0.5F)
        .Unwrap();
    constexpr float kKnobRadius = 8.0F;
    const float knobX = value ? trackMax.x - 12.0F : trackMin.x + 12.0F;
    context.canvas
        .AddCircleFilled(dgui::DguiVec2{knobX, (trackMin.y + trackMax.y) * 0.5F}, kKnobRadius,
                         value ? context.colors.accent : context.colors.secondary)
        .Unwrap();
    return Result<void>::Ok();
}

void DrawProjectManagerVisualSectionHeader(const ProjectManagerVisualCanvasContext& context,
                                           std::string_view label, dgui::DguiVec2 min,
                                           float width) noexcept {
    constexpr float kAccentWidth = 3.0F;
    constexpr float kAccentHeight = 18.0F;
    context.canvas
        .AddRectFilled(dgui::DguiVec2{min.x, min.y + 6.0F},
                       dgui::DguiVec2{min.x + kAccentWidth, min.y + 6.0F + kAccentHeight},
                       context.colors.accent, 1.0F)
        .Unwrap();
    DrawText(context.canvas, context.fonts.ui, dgui::DguiVec2{min.x + 12.0F, min.y + 5.0F},
             context.colors.text, label);
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    context.canvas
        .AddLine(dgui::DguiVec2{min.x + 24.0F + labelSize.x, min.y + 15.0F},
                 dgui::DguiVec2{min.x + width, min.y + 15.0F}, context.colors.border)
        .Unwrap();
}

void DrawProjectManagerVisualRowLabel(const ProjectManagerVisualCanvasContext& context,
                                      std::string_view label, dgui::DguiVec2 min,
                                      dgui::DguiVec2 max, float controlLeft) noexcept {
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x, min.y + (max.y - min.y - labelSize.y) * 0.5F - 1.0F},
             context.colors.secondary, label);
    context.canvas
        .AddLine(dgui::DguiVec2{min.x, max.y - 1.0F},
                 dgui::DguiVec2{controlLeft - 16.0F, max.y - 1.0F}, context.colors.divider)
        .Unwrap();
}

} // namespace duct::editor
