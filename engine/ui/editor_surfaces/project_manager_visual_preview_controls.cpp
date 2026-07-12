#include "engine/ui/editor_surfaces/project_manager_visual_preview_controls.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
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

void DrawProjectManagerVisualPanelFrame(const ProjectManagerVisualCanvasContext& context,
                                        dgui::DguiVec2 min, dgui::DguiVec2 max,
                                        bool border) noexcept {
    context.canvas.AddRectFilled(min, max, context.colors.panel, 5.0F).Unwrap();
    if (border) {
        context.canvas.AddRect(min, max, context.colors.border, 5.0F).Unwrap();
    }
}

void DrawProjectManagerVisualCenteredMessage(const ProjectManagerVisualCanvasContext& context,
                                             std::string_view label, dgui::DguiVec2 min,
                                             dgui::DguiVec2 max) noexcept {
    const dgui::DguiVec2 messageSize = TextSize(context.fonts.ui, label);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x + (max.x - min.x - messageSize.x) * 0.5F, min.y},
             context.colors.secondary, label);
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
        .id = dgui::DguiId{.value = desc.stableId},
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
        .id = dgui::DguiId{.value = desc.stableId},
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
        .id = dgui::DguiId{.value = desc.stableId},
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
        .id = dgui::DguiId{.value = desc.stableId},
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
        .id = dgui::DguiId{.value = desc.stableId},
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
        .id = dgui::DguiId{.value = desc.closeStableId},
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

auto DrawProjectManagerVisualNavigation(const ProjectManagerVisualCanvasContext& context,
                                        const ProjectManagerVisualNavigationDesc& desc)
    -> Result<ProjectManagerVisualNavigationResult> {
    if (desc.tabs.empty()) {
        return Result<ProjectManagerVisualNavigationResult>::Err(
            ErrorCode::InvalidData, "ProjectManager visual navigation requires tabs");
    }

    ProjectManagerVisualNavigationResult result{.activeTab = desc.activeTab};
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.navigation).Unwrap();
    context.canvas
        .AddLine(dgui::DguiVec2{desc.min.x, desc.max.y - 1.0F}, desc.max,
                 context.colors.navigationShadow)
        .Unwrap();

    float x = desc.min.x;
    for (const ProjectManagerVisualNavigationTabDesc& tab : desc.tabs) {
        if (tab.width <= 0.0F) {
            return Result<ProjectManagerVisualNavigationResult>::Err(
                ErrorCode::InvalidData, "ProjectManager visual navigation tab width is invalid");
        }
        const dgui::DguiVec2 tabMin{x, desc.min.y};
        const dgui::DguiVec2 tabMax{x + tab.width, desc.max.y};
        auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = tab.stableId},
            .rect = dgui::DguiRect{.min = tabMin, .max = tabMax},
        });
        if (hit.IsErr()) {
            return Result<ProjectManagerVisualNavigationResult>::Err(hit.GetError(),
                                                                     std::string(hit.GetMessage()));
        }
        if (hit.Unwrap().pressed) {
            result.activeTab = tab.index;
        }
        const bool hovered = hit.Unwrap().hovered;
        const bool selected = result.activeTab == tab.index;
        if (selected || hovered) {
            context.canvas
                .AddRectFilled(tabMin, tabMax,
                               selected ? context.colors.cardHover : context.colors.tabInactive)
                .Unwrap();
        }
        if (selected) {
            context.canvas
                .AddRectFilled(dgui::DguiVec2{tabMin.x, tabMax.y - 2.0F}, tabMax,
                               context.colors.accent)
                .Unwrap();
        }
        const dgui::DguiVec2 size = TextSize(context.fonts.ui, tab.label);
        DrawText(context.canvas, context.fonts.ui,
                 dgui::DguiVec2{tabMin.x + (tab.width - size.x) * 0.5F,
                                tabMin.y + (tabMax.y - tabMin.y - size.y) * 0.5F - 1.0F},
                 selected ? context.colors.accent : context.colors.secondary, tab.label);
        x += tab.width;
    }

    constexpr float kSettingsWidth = 142.0F;
    const dgui::DguiVec2 settingsMin{desc.max.x - desc.outerMargin - kSettingsWidth, desc.min.y};
    const dgui::DguiVec2 settingsMax{settingsMin.x + kSettingsWidth, desc.max.y};
    auto settings = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = "pm_visual_settings"},
        .rect = dgui::DguiRect{.min = settingsMin, .max = settingsMax},
    });
    if (settings.IsErr()) {
        return Result<ProjectManagerVisualNavigationResult>::Err(
            settings.GetError(), std::string(settings.GetMessage()));
    }
    result.settingsClicked = settings.Unwrap().pressed;
    const bool settingsHovered = settings.Unwrap().hovered;
    if (settingsHovered) {
        context.canvas.AddRectFilled(settingsMin, settingsMax, context.colors.settingsButton)
            .Unwrap();
    }

    constexpr float kSettingsIconSize = 24.0F;
    constexpr float kSettingsIconTextGap = 10.0F;
    constexpr std::string_view kSettingsLabel = "Settings";
    const dgui::DguiVec2 settingsLabelSize = TextSize(context.fonts.ui, kSettingsLabel);
    auto horizontal = ResolveProjectManagerVisualCenteredContentLayout(
        kSettingsWidth, kSettingsIconSize, kSettingsIconTextGap, settingsLabelSize.x);
    auto vertical = ResolveProjectManagerVisualButtonVerticalLayout(
        settingsMax.y - settingsMin.y, kSettingsIconSize, settingsLabelSize.y);
    if (horizontal.IsErr() || vertical.IsErr()) {
        return Result<ProjectManagerVisualNavigationResult>::Err(
            ErrorCode::InvalidData, "ProjectManager visual navigation settings content is invalid");
    }
    const dgui::DguiVec2 iconMin{settingsMin.x + horizontal.Unwrap().iconX,
                                 settingsMin.y + vertical.Unwrap().iconY};
    auto icon =
        DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSettings, iconMin,
                 dgui::DguiVec2{iconMin.x + kSettingsIconSize, iconMin.y + kSettingsIconSize},
                 settingsHovered ? context.colors.text : context.colors.secondary);
    if (icon.IsErr()) {
        return Result<ProjectManagerVisualNavigationResult>::Err(icon.GetError(),
                                                                 std::string(icon.GetMessage()));
    }
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{settingsMin.x + horizontal.Unwrap().textX,
                            settingsMin.y + vertical.Unwrap().textY},
             settingsHovered ? context.colors.text : context.colors.secondary, kSettingsLabel);
    return Result<ProjectManagerVisualNavigationResult>::Ok(result);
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

    auto cursor =
        dgui::SetCursorScreenPosition(*context.dgui, dgui::DguiVec2{min.x + 42.0F, min.y});
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = dgui::SetNextItemWidth(*context.dgui, max.x - min.x - 50.0F);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    const dgui::DguiVec2 inputPadding{0.0F,
                                      std::max(0.0F, (height - context.fonts.ui.sizePx) * 0.5F)};
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui, dgui::DguiStyleScopeDesc{
                           .preset = dgui::DguiStylePreset::TransparentInput,
                           .padding = inputPadding,
                           .firstColor = context.colors.transparentOverlay,
                       });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = dgui::TextInput(*context.dgui, dgui::DguiTextInputDesc{
                                                    .id = dgui::DguiId{.value = stableId},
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

auto DrawProjectManagerVisualProjectToolbar(const ProjectManagerVisualCanvasContext& context,
                                            const ProjectManagerVisualProjectToolbarDesc& desc)
    -> Result<ProjectManagerVisualProjectToolbarResult> {
    if (desc.actions.empty()) {
        return Result<ProjectManagerVisualProjectToolbarResult>::Err(
            ErrorCode::InvalidData, "ProjectManager visual project toolbar requires actions");
    }
    ProjectManagerVisualProjectToolbarResult result{.sortPreset =
                                                        std::clamp(desc.sortPreset, 0, 2)};
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.toolbar).Unwrap();

    constexpr float kTop = 14.0F;
    constexpr float kHeight = 48.0F;
    float x = desc.min.x + desc.outerMargin;
    for (std::size_t index = 0; index < desc.actions.size(); ++index) {
        const ProjectManagerVisualToolbarActionDesc& action = desc.actions[index];
        auto button = DrawProjectManagerVisualButton(
            context, ProjectManagerVisualButtonDesc{
                         .stableId = action.stableId,
                         .label = action.label,
                         .iconRole = action.iconRole,
                         .min = dgui::DguiVec2{x, desc.min.y + kTop},
                         .max = dgui::DguiVec2{x + action.width, desc.min.y + kTop + kHeight},
                         .tone = ProjectManagerVisualButtonTone::Secondary,
                         .contentLayout = ProjectManagerVisualButtonContentLayout::Centered,
                         .iconTone = action.iconTone,
                     });
        if (button.IsErr()) {
            return Result<ProjectManagerVisualProjectToolbarResult>::Err(
                button.GetError(), std::string(button.GetMessage()));
        }
        if (index == 0 && button.Unwrap()) {
            result.firstActionClicked = true;
        }
        x += action.width + 8.0F;
    }

    constexpr float kSortWidth = 204.0F;
    constexpr float kSearchWidth = 334.0F;
    constexpr float kSortLabelWidth = 68.0F;
    const float right = desc.max.x - desc.outerMargin;
    const float filterTop =
        desc.responsiveClass == ui::ProjectManagerResponsiveClass::Wide ? kTop : 70.0F;
    const dgui::DguiVec2 sortMin{right - kSortWidth, desc.min.y + filterTop};
    const dgui::DguiVec2 sortMax{right, sortMin.y + kHeight};
    const dgui::DguiVec2 searchMax{sortMin.x - kSortLabelWidth - 12.0F, sortMax.y};
    const dgui::DguiVec2 searchMin{searchMax.x - kSearchWidth, sortMin.y};

    auto search = DrawProjectManagerVisualSearchField(context, "pm.projects.search",
                                                      "Search projects...", desc.searchBuffer,
                                                      desc.searchBufferSize, searchMin, searchMax);
    if (search.IsErr()) {
        return Result<ProjectManagerVisualProjectToolbarResult>::Err(
            search.GetError(), std::string(search.GetMessage()));
    }

    constexpr std::string_view kSortLabel = "Sort by:";
    const dgui::DguiVec2 sortLabelSize = TextSize(context.fonts.ui, kSortLabel);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{sortMin.x - kSortLabelWidth,
                            sortMin.y + (kHeight - sortLabelSize.y) * 0.5F - 1.0F},
             context.colors.secondary, kSortLabel);

    auto sort = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = "pm_visual_sort"},
        .rect = dgui::DguiRect{.min = sortMin, .max = sortMax},
    });
    if (sort.IsErr()) {
        return Result<ProjectManagerVisualProjectToolbarResult>::Err(
            sort.GetError(), std::string(sort.GetMessage()));
    }
    if (sort.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(*context.dgui, "pm_visual_sort_popup");
        if (opened.IsErr()) {
            return Result<ProjectManagerVisualProjectToolbarResult>::Err(
                opened.GetError(), std::string(opened.GetMessage()));
        }
    }
    const bool sortHovered = sort.Unwrap().hovered;
    context.canvas
        .AddRectFilled(sortMin, sortMax,
                       sortHovered ? context.colors.controlHover : context.colors.control, 4.0F)
        .Unwrap();
    context.canvas.AddRect(sortMin, sortMax, context.colors.border, 4.0F).Unwrap();
    constexpr std::array<const char*, 3> kSortItems{"Recently Edited", "Name", "Path"};
    DrawText(context.canvas, context.fonts.ui, dgui::DguiVec2{sortMin.x + 16.0F, sortMin.y + 14.0F},
             context.colors.text, kSortItems[static_cast<std::size_t>(result.sortPreset)]);
    auto chevron =
        DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSortChevron,
                 dgui::DguiVec2{sortMax.x - 32.0F, sortMin.y + 13.0F},
                 dgui::DguiVec2{sortMax.x - 10.0F, sortMin.y + 35.0F}, context.colors.secondary);
    if (chevron.IsErr()) {
        return Result<ProjectManagerVisualProjectToolbarResult>::Err(
            chevron.GetError(), std::string(chevron.GetMessage()));
    }

    auto popupPlacement =
        dgui::SetNextWindowPosition(*context.dgui, dgui::DguiVec2{sortMin.x, sortMax.y + 4.0F});
    if (popupPlacement.IsErr()) {
        return Result<ProjectManagerVisualProjectToolbarResult>::Err(
            popupPlacement.GetError(), std::string(popupPlacement.GetMessage()));
    }
    auto popupSize = dgui::SetNextWindowSize(*context.dgui, dgui::DguiVec2{kSortWidth, 0.0F});
    if (popupSize.IsErr()) {
        return Result<ProjectManagerVisualProjectToolbarResult>::Err(
            popupSize.GetError(), std::string(popupSize.GetMessage()));
    }
    auto popupStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::Popup,
                                                       .padding = dgui::DguiVec2{6.0F, 6.0F},
                                                       .firstColor = context.colors.scrollbarTrack,
                                                       .secondColor = context.colors.popupBorder,
                                                   });
    if (popupStyleResult.IsErr()) {
        return Result<ProjectManagerVisualProjectToolbarResult>::Err(
            popupStyleResult.GetError(), std::string(popupStyleResult.GetMessage()));
    }
    auto popupStyle = std::move(popupStyleResult).Unwrap();
    auto popupScopeResult = dgui::DguiPopupScope::Begin(
        *context.dgui, dgui::DguiPopupDesc{.stableId = "pm_visual_sort_popup"});
    if (popupScopeResult.IsErr()) {
        return Result<ProjectManagerVisualProjectToolbarResult>::Err(
            popupScopeResult.GetError(), std::string(popupScopeResult.GetMessage()));
    }
    auto popupScope = std::move(popupScopeResult).Unwrap();
    if (popupScope.IsVisible()) {
        for (int index = 0; index < static_cast<int>(kSortItems.size()); ++index) {
            auto option = dgui::SelectOption(
                *context.dgui,
                dgui::DguiSelectOptionDesc{
                    .id = dgui::DguiId{.value = std::string("pm.projects.sort.") +
                                                   std::to_string(index)},
                    .label = kSortItems[static_cast<std::size_t>(index)],
                    .selected = result.sortPreset == index,
                });
            if (option.IsErr()) {
                return Result<ProjectManagerVisualProjectToolbarResult>::Err(
                    option.GetError(), std::string(option.GetMessage()));
            }
            if (option.Unwrap().interaction.pressed) {
                result.sortPreset = index;
            }
        }
    }
    return Result<ProjectManagerVisualProjectToolbarResult>::Ok(result);
}

auto DrawProjectManagerVisualTemplateToolbar(const ProjectManagerVisualCanvasContext& context,
                                             const ProjectManagerVisualTemplateToolbarDesc& desc)
    -> Result<ProjectManagerVisualTemplateToolbarResult> {
    ProjectManagerVisualTemplateToolbarResult result{.filter = std::clamp(desc.filter, 0, 2)};
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.toolbar).Unwrap();

    auto toolbar =
        ResolveProjectManagerTemplateToolbarLayout(desc.max.x - desc.min.x, desc.responsiveClass);
    if (toolbar.IsErr()) {
        return Result<ProjectManagerVisualTemplateToolbarResult>::Err(
            toolbar.GetError(), std::string(toolbar.GetMessage()));
    }
    const auto controls = toolbar.Unwrap();
    const auto controlMin = [desc](const ProjectManagerVisualRect& rect) {
        return dgui::DguiVec2{desc.min.x + rect.x, desc.min.y + rect.y};
    };
    const auto controlMax = [desc](const ProjectManagerVisualRect& rect) {
        return dgui::DguiVec2{desc.min.x + rect.x + rect.width, desc.min.y + rect.y + rect.height};
    };

    struct Filter {
        const char* stableId;
        const char* label;
        int value;
        ProjectManagerVisualRect rect;
    };
    const Filter filters[] = {
        {"pm_template_filter_all", "All", 0, controls.allFilter},
        {"pm_template_filter_builtin", "Built-in", 1, controls.builtInFilter},
        {"pm_template_filter_custom", "Custom", 2, controls.customFilter},
    };
    for (const Filter& filter : filters) {
        auto clicked = DrawProjectManagerVisualFilterButton(
            context, ProjectManagerVisualFilterButtonDesc{
                         .stableId = filter.stableId,
                         .label = filter.label,
                         .selected = result.filter == filter.value,
                         .min = controlMin(filter.rect),
                         .max = controlMax(filter.rect),
                     });
        if (clicked.IsErr()) {
            return Result<ProjectManagerVisualTemplateToolbarResult>::Err(
                clicked.GetError(), std::string(clicked.GetMessage()));
        }
        if (clicked.Unwrap()) {
            result.filter = filter.value;
        }
    }

    auto search = DrawProjectManagerVisualSearchField(
        context, "pm.templates.search", "Search templates...", desc.searchBuffer,
        desc.searchBufferSize, controlMin(controls.search), controlMax(controls.search));
    if (search.IsErr()) {
        return Result<ProjectManagerVisualTemplateToolbarResult>::Err(
            search.GetError(), std::string(search.GetMessage()));
    }
    return Result<ProjectManagerVisualTemplateToolbarResult>::Ok(result);
}

auto DrawProjectManagerVisualStatusBar(const ProjectManagerVisualCanvasContext& context,
                                       const ProjectManagerVisualStatusBarDesc& desc)
    -> Result<ProjectManagerVisualStatusBarResult> {
    ProjectManagerVisualStatusBarResult result{};
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.statusBar).Unwrap();
    context.canvas.AddLine(desc.min, dgui::DguiVec2{desc.max.x, desc.min.y}, context.colors.border)
        .Unwrap();
    if (desc.activeTab == 1) {
        const dgui::DguiVec2 engineSize =
            TextSize(context.fonts.small, kProjectManagerVisualStatusEngine);
        DrawText(
            context.canvas, context.fonts.small,
            dgui::DguiVec2{desc.min.x + desc.outerMargin,
                           desc.min.y + (desc.max.y - desc.min.y - engineSize.y) * 0.5F - 1.0F},
            context.colors.secondary, kProjectManagerVisualStatusEngine);
        const dgui::DguiVec2 countSize =
            TextSize(context.fonts.small, kProjectManagerVisualTemplateCount);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.max.x - desc.outerMargin - countSize.x,
                                desc.min.y + (desc.max.y - desc.min.y - countSize.y) * 0.5F - 1.0F},
                 context.colors.secondary, kProjectManagerVisualTemplateCount);
        return Result<ProjectManagerVisualStatusBarResult>::Ok(result);
    }

    constexpr std::array<std::string_view, 3> kStatuses{
        kProjectManagerVisualStatusEngine,
        kProjectManagerVisualStatusCount,
        kProjectManagerVisualStatusScan,
    };
    float x = desc.min.x + 24.0F;
    const std::size_t statusCount =
        desc.responsiveClass == ui::ProjectManagerResponsiveClass::Wide
            ? kStatuses.size()
            : (desc.responsiveClass == ui::ProjectManagerResponsiveClass::Compact ? 2U : 1U);
    for (std::size_t index = 0; index < statusCount; ++index) {
        const dgui::DguiVec2 size = TextSize(context.fonts.small, kStatuses[index]);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{x, desc.min.y + (desc.max.y - desc.min.y - size.y) * 0.5F - 1.0F},
                 context.colors.secondary, kStatuses[index]);
        x += size.x + 18.0F;
        if (index + 1 < statusCount) {
            context.canvas
                .AddLine(dgui::DguiVec2{x, desc.min.y + 14.0F},
                         dgui::DguiVec2{x, desc.max.y - 14.0F}, context.colors.border)
                .Unwrap();
            x += 18.0F;
        }
    }

    const dgui::DguiVec2 updateSize = TextSize(context.fonts.ui, kProjectManagerVisualStatusUpdate);
    constexpr float kIconSize = 24.0F;
    const float groupWidth = kIconSize + 10.0F + updateSize.x;
    const dgui::DguiVec2 hitMin{desc.max.x - desc.outerMargin - groupWidth, desc.min.y};
    auto updateHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = "pm.status.update"},
        .rect =
            dgui::DguiRect{
                .min = hitMin,
                .max = dgui::DguiVec2{hitMin.x + groupWidth, desc.max.y},
            },
    });
    if (updateHit.IsErr()) {
        return Result<ProjectManagerVisualStatusBarResult>::Err(
            updateHit.GetError(), std::string(updateHit.GetMessage()));
    }
    result.updateClicked = updateHit.Unwrap().pressed;
    const bool hovered = updateHit.Unwrap().hovered;
    const dgui::DguiColor foreground = hovered ? context.colors.text : context.colors.secondary;
    const dgui::DguiVec2 iconMin{hitMin.x,
                                 desc.min.y + (desc.max.y - desc.min.y - kIconSize) * 0.5F};
    auto icon = DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerUpdate, iconMin,
                         dgui::DguiVec2{iconMin.x + kIconSize, iconMin.y + kIconSize}, foreground);
    if (icon.IsErr()) {
        return Result<ProjectManagerVisualStatusBarResult>::Err(icon.GetError(),
                                                                std::string(icon.GetMessage()));
    }
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{iconMin.x + kIconSize + 10.0F,
                            desc.min.y + (desc.max.y - desc.min.y - updateSize.y) * 0.5F - 1.0F},
             foreground, kProjectManagerVisualStatusUpdate);
    return Result<ProjectManagerVisualStatusBarResult>::Ok(result);
}

auto DrawProjectManagerVisualProjectDetail(const ProjectManagerVisualCanvasContext& context,
                                           const ProjectManagerVisualProjectDetailDesc& desc)
    -> Result<ProjectManagerVisualProjectDetailResult> {
    ProjectManagerVisualProjectDetailResult result{};
    if (desc.drawer) {
        context.canvas
            .AddRectFilled(desc.drawerMaskMin, desc.drawerMaskMax, context.colors.dimOverlay)
            .Unwrap();
        auto maskHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.project_detail.drawer_mask"},
            .rect = dgui::DguiRect{.min = desc.drawerMaskMin, .max = desc.drawerMaskMax},
        });
        if (maskHit.IsErr()) {
            return Result<ProjectManagerVisualProjectDetailResult>::Err(
                maskHit.GetError(), std::string(maskHit.GetMessage()));
        }
        if (maskHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerVisualProjectDetailResult>::Ok(result);
        }
    }

    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.panel, 5.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, context.colors.border, 5.0F).Unwrap();
    if (desc.drawer) {
        const dgui::DguiVec2 closeMin{desc.max.x - 44.0F, desc.min.y + 12.0F};
        const dgui::DguiVec2 closeMax{closeMin.x + 28.0F, closeMin.y + 28.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.project_detail.close_drawer"},
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<ProjectManagerVisualProjectDetailResult>::Err(
                closeHit.GetError(), std::string(closeHit.GetMessage()));
        }
        if (closeHit.Unwrap().hovered) {
            context.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover, 4.0F)
                .Unwrap();
        }
        auto closeIcon =
            DrawIcon(context, ui_theme::EditorIconRole::ChromeClose,
                     dgui::DguiVec2{closeMin.x + 4.0F, closeMin.y + 4.0F},
                     dgui::DguiVec2{closeMax.x - 4.0F, closeMax.y - 4.0F},
                     closeHit.Unwrap().hovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            return Result<ProjectManagerVisualProjectDetailResult>::Err(
                closeIcon.GetError(), std::string(closeIcon.GetMessage()));
        }
        if (closeHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerVisualProjectDetailResult>::Ok(result);
        }
    }

    DrawClippedText(context.canvas, context.fonts.heading,
                    dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 20.0F}, context.colors.text,
                    desc.name, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y},
                    dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});
    DrawClippedText(
        context.canvas, context.fonts.ui, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 52.0F},
        context.colors.secondary, desc.path, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y},
        dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});
    context.canvas
        .AddLine(dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 90.0F},
                 dgui::DguiVec2{desc.max.x - 20.0F, desc.min.y + 90.0F}, context.colors.border)
        .Unwrap();

    struct Action {
        const char* stableId;
        const char* label;
        ui_theme::EditorIconRole iconRole;
        ProjectManagerVisualButtonTone tone;
        bool savesTemplate;
        bool removesProject;
    };
    constexpr Action kActions[] = {
        {"pm_visual_open", "Open Project", ui_theme::EditorIconRole::ProjectManagerPlay,
         ProjectManagerVisualButtonTone::Primary, false, false},
        {"pm_visual_folder", "Open Folder", ui_theme::EditorIconRole::ProjectManagerOpenFolder,
         ProjectManagerVisualButtonTone::Secondary, false, false},
        {"pm_visual_duplicate", "Duplicate", ui_theme::EditorIconRole::ProjectManagerDuplicate,
         ProjectManagerVisualButtonTone::Secondary, false, false},
        {"pm_visual_save_template", "Save as Template",
         ui_theme::EditorIconRole::ProjectManagerSaveAsTemplate,
         ProjectManagerVisualButtonTone::Secondary, true, false},
        {"pm_visual_rename", "Rename", ui_theme::EditorIconRole::ProjectManagerRename,
         ProjectManagerVisualButtonTone::Secondary, false, false},
        {"pm_visual_remove", "Remove from List", ui_theme::EditorIconRole::ProjectManagerRemove,
         ProjectManagerVisualButtonTone::Danger, false, true},
    };
    const float buttonGap = (desc.max.y - desc.min.y) < 520.0F ? 4.0F : 10.0F;
    constexpr float kDestructiveSectionGap = 10.0F;
    constexpr float kActionBottomGap = 22.0F;
    const float interButtonGaps = buttonGap * static_cast<float>(std::size(kActions) - 1U);
    const float height = std::clamp((desc.max.y - desc.min.y - 110.0F - interButtonGaps -
                                     kDestructiveSectionGap - kActionBottomGap) /
                                        static_cast<float>(std::size(kActions)),
                                    28.0F, 50.0F);
    float y = desc.min.y + 110.0F;
    for (std::size_t actionIndex = 0; actionIndex < std::size(kActions); ++actionIndex) {
        const Action& action = kActions[actionIndex];
        if (actionIndex > 0) {
            y += buttonGap;
        }
        if (action.tone == ProjectManagerVisualButtonTone::Danger) {
            y += kDestructiveSectionGap;
        }
        auto button = DrawProjectManagerVisualButton(
            context, ProjectManagerVisualButtonDesc{
                         .stableId = action.stableId,
                         .label = action.label,
                         .iconRole = action.iconRole,
                         .min = dgui::DguiVec2{desc.min.x + 20.0F, y},
                         .max = dgui::DguiVec2{desc.max.x - 20.0F, y + height},
                         .tone = action.tone,
                         .contentLayout = ProjectManagerVisualButtonContentLayout::ActionColumns,
                     });
        if (button.IsErr()) {
            return Result<ProjectManagerVisualProjectDetailResult>::Err(
                button.GetError(), std::string(button.GetMessage()));
        }
        if (button.Unwrap() && action.savesTemplate) {
            result.saveTemplateClicked = true;
        }
        if (button.Unwrap() && action.removesProject) {
            result.removeProjectClicked = true;
        }
        y += height;
    }

    const dgui::DguiVec2 metadataMin{desc.min.x + 20.0F, y + kActionBottomGap};
    const dgui::DguiVec2 metadataMax{desc.max.x - 20.0F, std::min(desc.max.y - 20.0F, y + 195.0F)};
    if (metadataMax.y > metadataMin.y + 40.0F) {
        context.canvas.AddRectFilled(metadataMin, metadataMax, context.colors.metadata, 2.0F)
            .Unwrap();
        context.canvas.AddRect(metadataMin, metadataMax, context.colors.border, 2.0F).Unwrap();
        constexpr std::array<const char*, 4> kLabels{"Engine Version", "Created", "Last Edited",
                                                     "Project Type"};
        const std::array<std::string_view, 4> kValues{desc.engineVersion, desc.created,
                                                      desc.lastEdited, desc.projectType};
        float rowY = metadataMin.y + 18.0F;
        for (std::size_t index = 0; index < kLabels.size(); ++index) {
            DrawText(context.canvas, context.fonts.small,
                     dgui::DguiVec2{metadataMin.x + 14.0F, rowY}, context.colors.secondary,
                     kLabels[index]);
            const dgui::DguiVec2 valueSize = TextSize(context.fonts.small, kValues[index]);
            DrawText(context.canvas, context.fonts.small,
                     dgui::DguiVec2{metadataMax.x - 14.0F - valueSize.x, rowY},
                     context.colors.secondary, kValues[index]);
            rowY += 34.0F;
        }
    }
    return Result<ProjectManagerVisualProjectDetailResult>::Ok(result);
}

auto DrawProjectManagerVisualTemplateDetail(const ProjectManagerVisualCanvasContext& context,
                                            const ProjectManagerVisualTemplateDetailDesc& desc)
    -> Result<ProjectManagerVisualTemplateDetailResult> {
    ProjectManagerVisualTemplateDetailResult result{};
    if (desc.drawer) {
        context.canvas
            .AddRectFilled(desc.drawerMaskMin, desc.drawerMaskMax, context.colors.dimOverlay)
            .Unwrap();
        auto maskHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.template_detail.drawer_mask"},
            .rect = dgui::DguiRect{.min = desc.drawerMaskMin, .max = desc.drawerMaskMax},
        });
        if (maskHit.IsErr()) {
            return Result<ProjectManagerVisualTemplateDetailResult>::Err(
                maskHit.GetError(), std::string(maskHit.GetMessage()));
        }
        if (maskHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerVisualTemplateDetailResult>::Ok(result);
        }
    }
    context.canvas.AddRectFilled(desc.min, desc.max, context.colors.panel, 5.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, context.colors.border, 5.0F).Unwrap();
    if (desc.drawer) {
        const dgui::DguiVec2 closeMin{desc.max.x - 44.0F, desc.min.y + 12.0F};
        const dgui::DguiVec2 closeMax{closeMin.x + 28.0F, closeMin.y + 28.0F};
        auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = dgui::DguiId{.value = "pm.template_detail.close_drawer"},
            .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
        });
        if (closeHit.IsErr()) {
            return Result<ProjectManagerVisualTemplateDetailResult>::Err(
                closeHit.GetError(), std::string(closeHit.GetMessage()));
        }
        if (closeHit.Unwrap().hovered) {
            context.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover, 4.0F)
                .Unwrap();
        }
        auto closeIcon =
            DrawIcon(context, ui_theme::EditorIconRole::ChromeClose,
                     dgui::DguiVec2{closeMin.x + 4.0F, closeMin.y + 4.0F},
                     dgui::DguiVec2{closeMax.x - 4.0F, closeMax.y - 4.0F},
                     closeHit.Unwrap().hovered ? context.colors.text : context.colors.secondary);
        if (closeIcon.IsErr()) {
            return Result<ProjectManagerVisualTemplateDetailResult>::Err(
                closeIcon.GetError(), std::string(closeIcon.GetMessage()));
        }
        if (closeHit.Unwrap().pressed) {
            result.closeDrawer = true;
            return Result<ProjectManagerVisualTemplateDetailResult>::Ok(result);
        }
    }
    if (!desc.hasTemplate) {
        DrawText(context.canvas, context.fonts.ui,
                 dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 24.0F}, context.colors.secondary,
                 "No template selected");
        return Result<ProjectManagerVisualTemplateDetailResult>::Ok(result);
    }

    auto actionsResult = ResolveProjectManagerTemplateDetailActionsLayout(
        desc.max.x - desc.min.x, desc.max.y - desc.min.y, desc.customTemplate);
    if (actionsResult.IsErr()) {
        return Result<ProjectManagerVisualTemplateDetailResult>::Err(
            actionsResult.GetError(), std::string(actionsResult.GetMessage()));
    }
    const auto actions = actionsResult.Unwrap();
    const auto actionMin = [desc](const ProjectManagerVisualRect& rect) {
        return dgui::DguiVec2{desc.min.x + rect.x, desc.min.y + rect.y};
    };
    const auto actionMax = [desc](const ProjectManagerVisualRect& rect) {
        return dgui::DguiVec2{desc.min.x + rect.x + rect.width, desc.min.y + rect.y + rect.height};
    };

    if (desc.max.y - desc.min.y < 520.0F) {
        const float compactTextLeft = desc.min.x + 20.0F;
        DrawClippedText(context.canvas, context.fonts.ui,
                        dgui::DguiVec2{compactTextLeft, desc.min.y + 17.0F}, context.colors.text,
                        desc.name, dgui::DguiVec2{compactTextLeft, desc.min.y},
                        dgui::DguiVec2{desc.max.x - 48.0F, desc.max.y});
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{compactTextLeft, desc.min.y + 48.0F},
                        context.colors.secondary, desc.category,
                        dgui::DguiVec2{compactTextLeft, desc.min.y},
                        dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 82.0F}, context.colors.secondary,
                 desc.descriptionLine1);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 102.0F}, context.colors.secondary,
                 desc.descriptionLine2);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 132.0F}, context.colors.secondary,
                 "Includes 4 configured items");
        const float compatibleY = desc.min.y + actions.compatibleEngineY;
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.min.x + 20.0F, compatibleY}, context.colors.secondary,
                 "Compatible Engine");
        const dgui::DguiVec2 versionSize = TextSize(context.fonts.small, desc.engineVersion);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{desc.max.x - 20.0F - versionSize.x, compatibleY},
                 context.colors.secondary, desc.engineVersion);
        auto create = DrawProjectManagerVisualButton(
            context, ProjectManagerVisualButtonDesc{
                         .stableId = "pm_template_create_compact",
                         .label = "Create Project",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerNewProject,
                         .min = actionMin(actions.create),
                         .max = actionMax(actions.create),
                         .tone = ProjectManagerVisualButtonTone::Primary,
                     });
        if (create.IsErr()) {
            return Result<ProjectManagerVisualTemplateDetailResult>::Err(
                create.GetError(), std::string(create.GetMessage()));
        }
        result.createProjectClicked = create.Unwrap();
        auto openFolder = DrawProjectManagerVisualButton(
            context, ProjectManagerVisualButtonDesc{
                         .stableId = "pm_template_open_folder_compact",
                         .label = "Open Template Folder",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                         .min = actionMin(actions.openFolder),
                         .max = actionMax(actions.openFolder),
                         .tone = ProjectManagerVisualButtonTone::Secondary,
                     });
        if (openFolder.IsErr()) {
            return Result<ProjectManagerVisualTemplateDetailResult>::Err(
                openFolder.GetError(), std::string(openFolder.GetMessage()));
        }
        if (actions.showDelete) {
            auto deleteTemplate = DrawProjectManagerVisualButton(
                context, ProjectManagerVisualButtonDesc{
                             .stableId = "pm_template_delete_compact",
                             .label = "Delete Template",
                             .iconRole = ui_theme::EditorIconRole::ProjectManagerRemove,
                             .min = actionMin(actions.deleteTemplate),
                             .max = actionMax(actions.deleteTemplate),
                             .tone = ProjectManagerVisualButtonTone::Danger,
                         });
            if (deleteTemplate.IsErr()) {
                return Result<ProjectManagerVisualTemplateDetailResult>::Err(
                    deleteTemplate.GetError(), std::string(deleteTemplate.GetMessage()));
            }
            result.deleteTemplateClicked = deleteTemplate.Unwrap();
        }
        return Result<ProjectManagerVisualTemplateDetailResult>::Ok(result);
    }

    DrawClippedText(context.canvas, context.fonts.heading,
                    dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 20.0F}, context.colors.text,
                    desc.name, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y},
                    dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});
    DrawClippedText(
        context.canvas, context.fonts.small, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y + 54.0F},
        context.colors.secondary, desc.category, dgui::DguiVec2{desc.min.x + 20.0F, desc.min.y},
        dgui::DguiVec2{desc.max.x - 20.0F, desc.max.y});

    const dgui::DguiVec2 previewMin{desc.min.x + 20.0F, desc.min.y + 88.0F};
    const float previewWidth = desc.max.x - desc.min.x - 40.0F;
    auto previewHeight = ResolveProjectManagerTemplatePreviewHeight(previewWidth);
    if (previewHeight.IsErr()) {
        return Result<ProjectManagerVisualTemplateDetailResult>::Err(
            previewHeight.GetError(), std::string(previewHeight.GetMessage()));
    }
    const dgui::DguiVec2 previewMax{desc.max.x - 20.0F, previewMin.y + previewHeight.Unwrap()};
    context.canvas.AddRectFilled(previewMin, previewMax, context.colors.metadata, 4.0F).Unwrap();
    context.canvas.AddRect(previewMin, previewMax, context.colors.border, 4.0F).Unwrap();

    const float descriptionY = previewMax.y + 18.0F;
    DrawText(context.canvas, context.fonts.small, dgui::DguiVec2{desc.min.x + 20.0F, descriptionY},
             context.colors.secondary, desc.descriptionLine1);
    DrawText(context.canvas, context.fonts.small,
             dgui::DguiVec2{desc.min.x + 20.0F, descriptionY + 20.0F}, context.colors.secondary,
             desc.descriptionLine2);
    const float includesTitleY = descriptionY + 56.0F;
    DrawText(context.canvas, context.fonts.ui, dgui::DguiVec2{desc.min.x + 20.0F, includesTitleY},
             context.colors.text, "Includes");

    constexpr std::array<ui_theme::EditorIconRole, 4> kIncludeIcons{
        ui_theme::EditorIconRole::TemplateEmptyProject,
        ui_theme::EditorIconRole::ProjectManagerOpenFolder,
        ui_theme::EditorIconRole::ProjectManagerSettings,
        ui_theme::EditorIconRole::ProjectManagerNewProject,
    };
    float includeY = includesTitleY + 34.0F;
    for (std::size_t includeIndex = 0; includeIndex < desc.includes.size(); ++includeIndex) {
        const dgui::DguiVec2 rowMin{desc.min.x + 20.0F, includeY};
        const dgui::DguiVec2 rowMax{desc.max.x - 20.0F, includeY + 36.0F};
        context.canvas.AddRectFilled(rowMin, rowMax, context.colors.metadata, 2.0F).Unwrap();
        context.canvas.AddRect(rowMin, rowMax, context.colors.border, 2.0F).Unwrap();
        const std::size_t iconIndex = std::min(includeIndex, kIncludeIcons.size() - 1U);
        auto includeIcon = DrawIcon(
            context, kIncludeIcons[iconIndex], dgui::DguiVec2{rowMin.x + 10.0F, rowMin.y + 9.0F},
            dgui::DguiVec2{rowMin.x + 28.0F, rowMin.y + 27.0F}, context.colors.secondary);
        if (includeIcon.IsErr()) {
            return Result<ProjectManagerVisualTemplateDetailResult>::Err(
                includeIcon.GetError(), std::string(includeIcon.GetMessage()));
        }
        DrawClippedText(context.canvas, context.fonts.small,
                        dgui::DguiVec2{rowMin.x + 38.0F, rowMin.y + 9.0F}, context.colors.secondary,
                        desc.includes[includeIndex], dgui::DguiVec2{rowMin.x + 38.0F, rowMin.y},
                        rowMax);
        includeY += 36.0F;
    }

    const float compatibleY = desc.min.y + actions.compatibleEngineY;
    DrawText(context.canvas, context.fonts.small, dgui::DguiVec2{desc.min.x + 20.0F, compatibleY},
             context.colors.secondary, "Compatible Engine");
    const dgui::DguiVec2 versionSize = TextSize(context.fonts.small, desc.engineVersion);
    DrawText(context.canvas, context.fonts.small,
             dgui::DguiVec2{desc.max.x - 20.0F - versionSize.x, compatibleY},
             context.colors.secondary, desc.engineVersion);
    auto create = DrawProjectManagerVisualButton(
        context, ProjectManagerVisualButtonDesc{
                     .stableId = "pm_template_create",
                     .label = "Create Project",
                     .iconRole = ui_theme::EditorIconRole::ProjectManagerNewProject,
                     .min = actionMin(actions.create),
                     .max = actionMax(actions.create),
                     .tone = ProjectManagerVisualButtonTone::Primary,
                 });
    if (create.IsErr()) {
        return Result<ProjectManagerVisualTemplateDetailResult>::Err(
            create.GetError(), std::string(create.GetMessage()));
    }
    result.createProjectClicked = create.Unwrap();
    auto openFolder = DrawProjectManagerVisualButton(
        context, ProjectManagerVisualButtonDesc{
                     .stableId = "pm_template_open_folder",
                     .label = "Open Template Folder",
                     .iconRole = ui_theme::EditorIconRole::ProjectManagerOpenFolder,
                     .min = actionMin(actions.openFolder),
                     .max = actionMax(actions.openFolder),
                     .tone = ProjectManagerVisualButtonTone::Secondary,
                 });
    if (openFolder.IsErr()) {
        return Result<ProjectManagerVisualTemplateDetailResult>::Err(
            openFolder.GetError(), std::string(openFolder.GetMessage()));
    }
    if (actions.showDelete) {
        auto deleteTemplate = DrawProjectManagerVisualButton(
            context, ProjectManagerVisualButtonDesc{
                         .stableId = "pm_template_delete",
                         .label = "Delete Template",
                         .iconRole = ui_theme::EditorIconRole::ProjectManagerRemove,
                         .min = actionMin(actions.deleteTemplate),
                         .max = actionMax(actions.deleteTemplate),
                         .tone = ProjectManagerVisualButtonTone::Danger,
                     });
        if (deleteTemplate.IsErr()) {
            return Result<ProjectManagerVisualTemplateDetailResult>::Err(
                deleteTemplate.GetError(), std::string(deleteTemplate.GetMessage()));
        }
        result.deleteTemplateClicked = deleteTemplate.Unwrap();
    }
    return Result<ProjectManagerVisualTemplateDetailResult>::Ok(result);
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
        .id = dgui::DguiId{.value = stableId},
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(hit.GetError(), std::string(hit.GetMessage()));
    }
    const std::string popupId = std::string(stableId) + ".popup";
    const bool hovered = hit.Unwrap().hovered;
    auto popupOpen = dgui::IsPopupOpen(*context.dgui, popupId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(popupOpen.GetError(), std::string(popupOpen.GetMessage()));
    }
    const bool active = hit.Unwrap().active || popupOpen.Unwrap();
    if (hit.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(*context.dgui, popupId);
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

    auto popupPlacement =
        dgui::SetNextWindowPosition(*context.dgui, dgui::DguiVec2{min.x, max.y + 4.0F});
    if (popupPlacement.IsErr()) {
        return popupPlacement;
    }
    auto popupSize = dgui::SetNextWindowSize(*context.dgui, dgui::DguiVec2{max.x - min.x, 0.0F});
    if (popupSize.IsErr()) {
        return popupSize;
    }
    auto popupStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::Popup,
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
        dgui::DguiPopupScope::Begin(*context.dgui, dgui::DguiPopupDesc{.stableId = popupId});
    if (popupScopeResult.IsErr()) {
        return Result<void>::Err(popupScopeResult.GetError(),
                                 std::string(popupScopeResult.GetMessage()));
    }
    auto popupScope = std::move(popupScopeResult).Unwrap();
    if (popupScope.IsVisible()) {
        for (int index = 0; index < static_cast<int>(items.size()); ++index) {
            auto option = dgui::SelectOption(*context.dgui,
                                             dgui::DguiSelectOptionDesc{
                                                 .id = dgui::DguiId{.value =
                                                                         popupId + "." +
                                                                         std::to_string(index)},
                                                 .label = items[static_cast<std::size_t>(index)],
                                                 .selected = selectedIndex == index,
                                             });
            if (option.IsErr()) {
                return Result<void>::Err(option.GetError(), std::string(option.GetMessage()));
            }
            if (option.Unwrap().interaction.pressed) {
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
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = dgui::SetNextItemWidth(*context.dgui, fieldMax.x - min.x);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui,
        dgui::DguiStyleScopeDesc{
            .preset = dgui::DguiStylePreset::TransparentInput,
            .padding =
                dgui::DguiVec2{
                    12.0F, std::max(0.0F, (fieldMax.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
            .firstColor = context.colors.transparentOverlay,
        });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    const std::string fieldId = std::string(stableId) + ".location";
    auto input = dgui::TextInput(*context.dgui, dgui::DguiTextInputDesc{
                                                    .id = dgui::DguiId{.value = fieldId},
                                                    .buffer = buffer,
                                                    .bufferSize = bufferSize,
                                                    .width = fieldMax.x - min.x,
                                                });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    const bool fieldHovered = input.Unwrap().hovered;
    const bool fieldActive = input.Unwrap().active;
    auto inputStyleEnd = inputStyle.End();
    if (inputStyleEnd.IsErr()) {
        return Result<void>::Err(inputStyleEnd.GetError(), std::string(inputStyleEnd.GetMessage()));
    }
    context.canvas
        .AddRect(min, fieldMax,
                 fieldActive ? context.colors.accent
                             : (fieldHovered ? context.colors.borderStrong : context.colors.border),
                 4.0F, fieldActive ? 1.5F : 1.0F)
        .Unwrap();

    const dgui::DguiVec2 browseMin{max.x - kBrowseWidth, min.y};
    const std::string browseId = std::string(stableId) + ".browse";
    auto browse = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = browseId},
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
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = dgui::SetNextItemWidth(*context.dgui, max.x - min.x);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui,
        dgui::DguiStyleScopeDesc{
            .preset = dgui::DguiStylePreset::TransparentInput,
            .padding =
                dgui::DguiVec2{12.0F,
                               std::max(0.0F, (max.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
            .firstColor = context.colors.transparentOverlay,
        });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = dgui::TextInput(*context.dgui, dgui::DguiTextInputDesc{
                                                    .id = dgui::DguiId{.value = stableId},
                                                    .buffer = buffer,
                                                    .bufferSize = bufferSize,
                                                    .width = max.x - min.x,
                                                });
    if (input.IsErr()) {
        return Result<void>::Err(input.GetError(), std::string(input.GetMessage()));
    }
    const bool hovered = input.Unwrap().hovered;
    const bool active = input.Unwrap().active;
    auto inputStyleEnd = inputStyle.End();
    if (inputStyleEnd.IsErr()) {
        return Result<void>::Err(inputStyleEnd.GetError(), std::string(inputStyleEnd.GetMessage()));
    }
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
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui, dgui::DguiStyleScopeDesc{
                           .preset = dgui::DguiStylePreset::TransparentInput,
                           .padding = dgui::DguiVec2{12.0F, 10.0F},
                           .firstColor = context.colors.transparentOverlay,
                       });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(inputStyleResult.GetError(),
                                 std::string(inputStyleResult.GetMessage()));
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = dgui::TextInput(*context.dgui,
                                 dgui::DguiTextInputDesc{
                                     .id = dgui::DguiId{.value = stableId},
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
    auto inputStyleEnd = inputStyle.End();
    if (inputStyleEnd.IsErr()) {
        return Result<void>::Err(inputStyleEnd.GetError(), std::string(inputStyleEnd.GetMessage()));
    }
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
        .id = dgui::DguiId{.value = stableId},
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
        .id = dgui::DguiId{.value = stableId},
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
