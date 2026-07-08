#include "engine/ui/editor_widgets/duct_project_card.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateBadgeKind(DuctBadgeKind kind) -> Result<void> {
    switch (kind) {
    case DuctBadgeKind::Tech:
    case DuctBadgeKind::Info:
    case DuctBadgeKind::Warning:
    case DuctBadgeKind::Error:
    case DuctBadgeKind::Neutral:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DuctProjectCard badge kind is invalid");
}

[[nodiscard]] auto BadgeWidth(float labelWidth, float pad) noexcept -> float {
    return labelWidth + pad * 2.0F;
}

[[nodiscard]] auto BadgeHeight(float lineHeight, float pad) noexcept -> float {
    return lineHeight + pad * 2.0F;
}

// Kind -> pre-resolved DGUI role. Mirrors DuctBadge's mapping so tag/status
// pills read identically to the certified badge, but drawn as pure drawlist so
// the card stays a single interactive unit (one InvisibleButton, no cursor
// flow). Tech and Info share the neutral-blue Info role.
[[nodiscard]] auto StrokeForKind(DuctBadgeKind kind) noexcept -> dgui::DguiStrokeRole {
    switch (kind) {
    case DuctBadgeKind::Tech:
    case DuctBadgeKind::Info:
        return dgui::DguiStrokeRole::Info;
    case DuctBadgeKind::Warning:
        return dgui::DguiStrokeRole::Warning;
    case DuctBadgeKind::Error:
        return dgui::DguiStrokeRole::Error;
    case DuctBadgeKind::Neutral:
        break;
    }
    return dgui::DguiStrokeRole::Subtle;
}

[[nodiscard]] auto TextForKind(DuctBadgeKind kind) noexcept -> dgui::DguiTextRole {
    switch (kind) {
    case DuctBadgeKind::Tech:
    case DuctBadgeKind::Info:
        return dgui::DguiTextRole::Info;
    case DuctBadgeKind::Warning:
        return dgui::DguiTextRole::Warning;
    case DuctBadgeKind::Error:
        return dgui::DguiTextRole::Error;
    case DuctBadgeKind::Neutral:
        break;
    }
    return dgui::DguiTextRole::Secondary;
}

// Draw a badge pill directly into the draw list at an absolute rect. No cursor
// manipulation — identical composition to DuctBadge (Inset surface + centered
// text) but positioned by the caller.
[[nodiscard]] auto DrawBadgeRect(const dgui::DguiContext& ctx, const dgui::DguiRect& rect,
                                 const char* label, DuctBadgeKind kind, float pad) -> Result<void> {
    auto surface = dgui::DrawSurface(ctx, dgui::DguiSurfaceDesc{
                                              .rect = rect,
                                              .surface = dgui::DguiSurfaceRole::Inset,
                                              .stroke = StrokeForKind(kind),
                                              .radius = ctx.style.metrics.radiusXs,
                                          });
    if (surface.IsErr()) {
        return surface;
    }
    return dgui::DrawTextClipped(ctx,
                                 dgui::DguiRect{
                                     .min = dgui::DguiVec2{.x = rect.min.x + pad, .y = rect.min.y},
                                     .max = dgui::DguiVec2{.x = rect.max.x - pad, .y = rect.max.y},
                                 },
                                 TextForKind(kind), label, dgui::DguiTextAlign::Center,
                                 imgui_theme::EditorFontRole::Small);
}

[[nodiscard]] auto StrokeColorFor(const dgui::DguiContext& ctx, dgui::DguiStrokeRole role) noexcept
    -> ImU32 {
    const math::float4& c = ctx.style.strokes[static_cast<std::size_t>(role)];
    return ImGui::ColorConvertFloat4ToU32(ImVec4{c.x, c.y, c.z, c.w});
}

[[nodiscard]] auto IsDrawableRect(const dgui::DguiRect& rect) noexcept -> bool {
    return rect.max.x > rect.min.x + 1.0F && rect.max.y > rect.min.y + 1.0F;
}

// A five-point star, filled. Reads unambiguously as "favorite/pinned" — unlike a
// bare dot, which looks like an unread/alert indicator.
void DrawStar(ImDrawList* drawList, ImVec2 center, float radius, ImU32 color, float innerRatio) {
    constexpr int kPoints = 5;
    constexpr float kPi = 3.14159265358979323846F;
    const float inner = radius * innerRatio;
    ImVec2 verts[kPoints * 2];
    for (int i = 0; i < kPoints * 2; ++i) {
        const float r = (i % 2 == 0) ? radius : inner;
        // Start at the top point (-90deg) and step by half-slice.
        const float angle = -kPi * 0.5F + static_cast<float>(i) * kPi / static_cast<float>(kPoints);
        verts[i] = ImVec2{center.x + r * std::cos(angle), center.y + r * std::sin(angle)};
    }
    drawList->AddConvexPolyFilled(verts, kPoints * 2, color);
}

} // namespace

auto DuctProjectCard(const ui_runtime::UiDrawContext& ui, const DuctProjectCardDesc& desc)
    -> Result<DuctProjectCardResult> {
    auto name = detail::ValidateStableLabel(desc.displayName, "DuctProjectCard");
    if (name.IsErr()) {
        return Result<DuctProjectCardResult>::Err(name.GetError(), std::string(name.GetMessage()));
    }
    auto path = detail::ValidateStableLabel(desc.path, "DuctProjectCard");
    if (path.IsErr()) {
        return Result<DuctProjectCardResult>::Err(path.GetError(), std::string(path.GetMessage()));
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctProjectCard");
    if (size.IsErr()) {
        return Result<DuctProjectCardResult>::Err(size.GetError(), std::string(size.GetMessage()));
    }
    const DuctProjectCardStyle s = desc.style != nullptr ? *desc.style : DuctProjectCardStyle{};
    auto thumbnailInset =
        detail::ValidateNonNegativeSize(s.thumbnailInset, "DuctProjectCard style.thumbnailInset");
    if (thumbnailInset.IsErr()) {
        return Result<DuctProjectCardResult>::Err(thumbnailInset.GetError(),
                                                  std::string(thumbnailInset.GetMessage()));
    }
    auto rowGapRatio =
        detail::ValidateNonNegativeSize(s.rowGapRatio, "DuctProjectCard style.rowGapRatio");
    if (rowGapRatio.IsErr()) {
        return Result<DuctProjectCardResult>::Err(rowGapRatio.GetError(),
                                                  std::string(rowGapRatio.GetMessage()));
    }
    auto minHeightRows =
        detail::ValidateNonNegativeSize(s.minHeightRows, "DuctProjectCard style.minHeightRows");
    if (minHeightRows.IsErr()) {
        return Result<DuctProjectCardResult>::Err(minHeightRows.GetError(),
                                                  std::string(minHeightRows.GetMessage()));
    }
    auto accentWidthScale = detail::ValidateNonNegativeSize(
        s.accentWidthScale, "DuctProjectCard style.accentWidthScale");
    if (accentWidthScale.IsErr()) {
        return Result<DuctProjectCardResult>::Err(accentWidthScale.GetError(),
                                                  std::string(accentWidthScale.GetMessage()));
    }
    auto starInnerRatio =
        detail::ValidateNonNegativeSize(s.starInnerRatio, "DuctProjectCard style.starInnerRatio");
    if (starInnerRatio.IsErr()) {
        return Result<DuctProjectCardResult>::Err(starInnerRatio.GetError(),
                                                  std::string(starInnerRatio.GetMessage()));
    }
    for (const DuctProjectCardTag& tag : desc.tags) {
        auto tagLabel = detail::ValidateStableLabel(tag.label, "DuctProjectCard tag");
        if (tagLabel.IsErr()) {
            return Result<DuctProjectCardResult>::Err(tagLabel.GetError(),
                                                      std::string(tagLabel.GetMessage()));
        }
        auto tagKind = ValidateBadgeKind(tag.kind);
        if (tagKind.IsErr()) {
            return Result<DuctProjectCardResult>::Err(tagKind.GetError(),
                                                      std::string(tagKind.GetMessage()));
        }
    }
    const bool hasStatus = desc.statusLabel != nullptr && desc.statusLabel[0] != '\0';
    if (hasStatus) {
        auto statusKind = ValidateBadgeKind(desc.statusKind);
        if (statusKind.IsErr()) {
            return Result<DuctProjectCardResult>::Err(statusKind.GetError(),
                                                      std::string(statusKind.GetMessage()));
        }
    }
    if (desc.hasThumbnail) {
        auto icon = detail::ValidateIconRole(ui, desc.thumbnailIconRole, "DuctProjectCard");
        if (icon.IsErr()) {
            return Result<DuctProjectCardResult>::Err(icon.GetError(),
                                                      std::string(icon.GetMessage()));
        }
    }

    auto context = detail::MakeDguiContext(ui, "DuctProjectCard");
    if (context.IsErr()) {
        return Result<DuctProjectCardResult>::Err(context.GetError(),
                                                  std::string(context.GetMessage()));
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<DuctProjectCardResult>::Err(ErrorCode::InvalidData,
                                                  "DuctProjectCard requires a live ImGui context");
    }
    if (ImGui::GetWindowDrawList() == nullptr) {
        return Result<DuctProjectCardResult>::Err(
            ErrorCode::InvalidData, "DuctProjectCard requires an active ImGui window");
    }

    const dgui::DguiContext ctx = context.Unwrap();
    const float pad = ctx.style.metrics.padMd;
    const float gap = ctx.style.metrics.gapSm;
    const float badgePad = ctx.style.metrics.padSm;
    auto nameTextSize =
        dgui::MeasureText(ctx, desc.displayName, imgui_theme::EditorFontRole::Heading);
    if (nameTextSize.IsErr()) {
        return Result<DuctProjectCardResult>::Err(nameTextSize.GetError(),
                                                  std::string(nameTextSize.GetMessage()));
    }
    auto bodyTextSize = dgui::MeasureText(ctx, desc.path, imgui_theme::EditorFontRole::Small);
    if (bodyTextSize.IsErr()) {
        return Result<DuctProjectCardResult>::Err(bodyTextSize.GetError(),
                                                  std::string(bodyTextSize.GetMessage()));
    }

    // Three stacked text rows (name / path / tag-or-meta) at their scaled
    // heights, plus inter-row gaps, plus top+bottom padding. Deriving the height
    // from the content it must hold is what prevents the rows from overlapping.
    const float nameLine = nameTextSize.Unwrap().y;
    const float bodyLine = bodyTextSize.Unwrap().y;
    const float rowGap = gap * s.rowGapRatio;
    const float badgeH = BadgeHeight(bodyLine, ctx.style.metrics.padXs);
    const float contentHeight = nameLine + rowGap + bodyLine + rowGap + badgeH;
    const float cardHeight =
        std::max(contentHeight + pad * 2.0F, ctx.style.metrics.rowHeight * s.minHeightRows);

    const float baseWidth =
        desc.width > 0.0F ? desc.width : std::max(1.0F, ImGui::GetContentRegionAvail().x);

    // Whole card is one interactive unit.
    if (desc.disabled) {
        ImGui::BeginDisabled();
    }
    const bool clicked = ImGui::InvisibleButton(desc.displayName, ImVec2{baseWidth, cardHeight});
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    if (desc.disabled) {
        ImGui::EndDisabled();
    }

    const ImVec2 minPos = ImGui::GetItemRectMin();
    const ImVec2 maxPos = ImGui::GetItemRectMax();
    const dgui::DguiRect rect{
        .min = dgui::DguiVec2{.x = minPos.x, .y = minPos.y},
        .max = dgui::DguiVec2{.x = maxPos.x, .y = maxPos.y},
    };

    // Card surface. Hover/selected use brighter surface roles; a visible border
    // (Strong when selected/hovered, else Subtle) lifts the card off the page
    // background instead of blending into it.
    const dgui::DguiSurfaceRole surfaceRole = desc.selected ? dgui::DguiSurfaceRole::CardSelected
                                              : hovered     ? dgui::DguiSurfaceRole::CardHover
                                                            : dgui::DguiSurfaceRole::Card;
    const dgui::DguiStrokeRole strokeRole = desc.selected ? dgui::DguiStrokeRole::Accent
                                            : hovered     ? dgui::DguiStrokeRole::Strong
                                                          : dgui::DguiStrokeRole::Subtle;
    auto surface = dgui::DrawSurface(ctx, dgui::DguiSurfaceDesc{
                                              .rect = rect,
                                              .surface = surfaceRole,
                                              .stroke = strokeRole,
                                              .radius = ctx.style.metrics.radiusSm,
                                              .selected = desc.selected,
                                          });
    if (surface.IsErr()) {
        return Result<DuctProjectCardResult>::Err(surface.GetError(),
                                                  std::string(surface.GetMessage()));
    }

    if (desc.selected) {
        const float accentWidth = std::max(2.0F, ctx.style.metrics.border * s.accentWidthScale);
        auto accent =
            dgui::DrawVerticalAccent(ctx, rect, dgui::DguiStrokeRole::Accent, accentWidth);
        if (accent.IsErr()) {
            return Result<DuctProjectCardResult>::Err(accent.GetError(),
                                                      std::string(accent.GetMessage()));
        }
    }

    // Thumbnail placeholder: a square on the left. Uses the PanelRaised surface
    // (lighter than the card) plus a strong border so it reads as an intentional
    // placeholder tile, not a dark hole.
    const float thumbSize = std::max(1.0F, (cardHeight - pad * 2.0F) * s.thumbnailInset);
    const dgui::DguiRect thumbRect{
        .min = dgui::DguiVec2{.x = rect.min.x + pad, .y = rect.min.y + pad},
        .max = dgui::DguiVec2{.x = rect.min.x + pad + thumbSize, .y = rect.min.y + pad + thumbSize},
    };
    if (desc.hasThumbnail) {
        auto icon =
            dgui::DrawIcon(ctx, desc.thumbnailIconRole, thumbRect, dgui::DguiTextRole::Secondary);
        if (icon.IsErr()) {
            return Result<DuctProjectCardResult>::Err(icon.GetError(),
                                                      std::string(icon.GetMessage()));
        }
    } else {
        auto placeholder = dgui::DrawSurface(ctx, dgui::DguiSurfaceDesc{
                                                      .rect = thumbRect,
                                                      .surface = dgui::DguiSurfaceRole::PanelRaised,
                                                      .stroke = dgui::DguiStrokeRole::Strong,
                                                      .radius = ctx.style.metrics.radiusXs,
                                                  });
        if (placeholder.IsErr()) {
            return Result<DuctProjectCardResult>::Err(placeholder.GetError(),
                                                      std::string(placeholder.GetMessage()));
        }
    }

    // Right rail reserved for the status badge; favorite star sits top-right.
    const float favSize = nameLine;
    const float favReserve = desc.favorite ? favSize + gap : 0.0F;
    float statusWidth = 0.0F;
    if (hasStatus) {
        auto statusTextSize =
            dgui::MeasureText(ctx, desc.statusLabel, imgui_theme::EditorFontRole::Small);
        if (statusTextSize.IsErr()) {
            return Result<DuctProjectCardResult>::Err(statusTextSize.GetError(),
                                                      std::string(statusTextSize.GetMessage()));
        }
        statusWidth = BadgeWidth(statusTextSize.Unwrap().x, badgePad);
    }
    const float railWidth = statusWidth + (hasStatus ? gap : 0.0F);

    const float textLeft = rect.min.x + pad + thumbSize + gap;
    const float textRight = std::max(textLeft + 1.0F, rect.max.x - pad - railWidth - favReserve);

    // Rows are laid out top-down from a single cursor so they can never overlap:
    // each row advances rowY by its own height plus the inter-row gap.
    float rowY = rect.min.y + pad;

    // Name (row 1, larger font).
    {
        const dgui::DguiRect nameRect{
            .min = dgui::DguiVec2{.x = textLeft, .y = rowY},
            .max = dgui::DguiVec2{.x = textRight, .y = rowY + nameLine},
        };
        if (IsDrawableRect(nameRect)) {
            auto text = dgui::DrawTextClipped(
                ctx, nameRect,
                desc.selected ? dgui::DguiTextRole::Accent : dgui::DguiTextRole::Primary,
                desc.displayName, dgui::DguiTextAlign::Left, imgui_theme::EditorFontRole::Heading);
            if (text.IsErr()) {
                return Result<DuctProjectCardResult>::Err(text.GetError(),
                                                          std::string(text.GetMessage()));
            }
        }
        rowY += nameLine + rowGap;
    }

    // Path (row 2, smaller muted font).
    {
        const dgui::DguiRect pathRect{
            .min = dgui::DguiVec2{.x = textLeft, .y = rowY},
            .max = dgui::DguiVec2{.x = textRight, .y = rowY + bodyLine},
        };
        if (IsDrawableRect(pathRect)) {
            auto text = dgui::DrawTextClipped(ctx, pathRect, dgui::DguiTextRole::Muted, desc.path,
                                              dgui::DguiTextAlign::Left,
                                              imgui_theme::EditorFontRole::Small);
            if (text.IsErr()) {
                return Result<DuctProjectCardResult>::Err(text.GetError(),
                                                          std::string(text.GetMessage()));
            }
        }
        rowY += bodyLine + rowGap;
    }

    // Row 3: tag pills if present, otherwise the meta line.
    if (!desc.tags.empty()) {
        float tagX = textLeft;
        for (const DuctProjectCardTag& tag : desc.tags) {
            auto tagTextSize =
                dgui::MeasureText(ctx, tag.label, imgui_theme::EditorFontRole::Small);
            if (tagTextSize.IsErr()) {
                return Result<DuctProjectCardResult>::Err(tagTextSize.GetError(),
                                                          std::string(tagTextSize.GetMessage()));
            }
            const float tagWidth = BadgeWidth(tagTextSize.Unwrap().x, badgePad);
            if (tagX + tagWidth > textRight) {
                break; // No room left; drop remaining tags rather than overflow the card.
            }
            const dgui::DguiRect tagRect{
                .min = dgui::DguiVec2{.x = tagX, .y = rowY},
                .max = dgui::DguiVec2{.x = tagX + tagWidth, .y = rowY + badgeH},
            };
            auto badge = DrawBadgeRect(ctx, tagRect, tag.label, tag.kind, badgePad);
            if (badge.IsErr()) {
                return Result<DuctProjectCardResult>::Err(badge.GetError(),
                                                          std::string(badge.GetMessage()));
            }
            tagX += tagWidth + gap;
        }
    } else if (desc.metaText != nullptr && desc.metaText[0] != '\0') {
        const dgui::DguiRect metaRect{
            .min = dgui::DguiVec2{.x = textLeft, .y = rowY},
            .max = dgui::DguiVec2{.x = textRight, .y = rowY + badgeH},
        };
        if (IsDrawableRect(metaRect)) {
            auto text = dgui::DrawTextClipped(ctx, metaRect, dgui::DguiTextRole::Muted,
                                              desc.metaText, dgui::DguiTextAlign::Left,
                                              imgui_theme::EditorFontRole::Small);
            if (text.IsErr()) {
                return Result<DuctProjectCardResult>::Err(text.GetError(),
                                                          std::string(text.GetMessage()));
            }
        }
    }

    // Status badge: right side, vertically centered.
    if (hasStatus) {
        const float statusX = rect.max.x - pad - statusWidth;
        const float statusY = rect.min.y + (cardHeight - badgeH) * 0.5F;
        const dgui::DguiRect statusRect{
            .min = dgui::DguiVec2{.x = statusX, .y = statusY},
            .max = dgui::DguiVec2{.x = statusX + statusWidth, .y = statusY + badgeH},
        };
        auto badge = DrawBadgeRect(ctx, statusRect, desc.statusLabel, desc.statusKind, badgePad);
        if (badge.IsErr()) {
            return Result<DuctProjectCardResult>::Err(badge.GetError(),
                                                      std::string(badge.GetMessage()));
        }
    }

    // Favorite marker: a filled accent star in the top-right corner.
    if (desc.favorite) {
        const float radius = favSize * 0.5F;
        const ImVec2 center{rect.max.x - pad - radius, rect.min.y + pad + radius};
        DrawStar(ImGui::GetWindowDrawList(), center, radius,
                 StrokeColorFor(ctx, dgui::DguiStrokeRole::Accent), s.starInnerRatio);
    }

    return Result<DuctProjectCardResult>::Ok(DuctProjectCardResult{
        .clicked = !desc.disabled && clicked,
        .hovered = !desc.disabled && hovered,
        .active = !desc.disabled && active,
    });
}

} // namespace duct::editor_widgets
