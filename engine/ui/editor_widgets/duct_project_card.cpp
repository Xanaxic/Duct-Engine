#include "engine/ui/editor_widgets/duct_project_card.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_badge.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <cmath>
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
    return Result<void>::Err(ErrorCode::InvalidData, "DuctProjectCard badge kind is invalid",
                             duct::ErrorSubsystem::Editor);
}

} // namespace

auto DuctProjectCard(const dgui::DguiContext& context, const DuctProjectCardDesc& desc)
    -> Result<DuctProjectCardResult> {
    auto name = detail::ValidateStableLabel(desc.displayName, "DuctProjectCard");
    if (name.IsErr()) {
        return Result<DuctProjectCardResult>::Err(std::move(name).TakeError());
    }
    auto path = detail::ValidateStableLabel(desc.path, "DuctProjectCard");
    if (path.IsErr()) {
        return Result<DuctProjectCardResult>::Err(std::move(path).TakeError());
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctProjectCard");
    if (size.IsErr()) {
        return Result<DuctProjectCardResult>::Err(std::move(size).TakeError());
    }
    if (desc.style != nullptr) {
        if (!std::isfinite(desc.style->thumbnailInset) || desc.style->thumbnailInset < 0.0F ||
            !std::isfinite(desc.style->rowGapRatio) || desc.style->rowGapRatio < 0.0F ||
            !std::isfinite(desc.style->minHeightRows) || desc.style->minHeightRows < 0.0F ||
            !std::isfinite(desc.style->accentWidthScale) || desc.style->accentWidthScale < 0.0F ||
            !std::isfinite(desc.style->starInnerRatio) || desc.style->starInnerRatio < 0.0F) {
            return Result<DuctProjectCardResult>::Err(
                ErrorCode::InvalidData, "DuctProjectCard style contains an invalid metric",
                duct::ErrorSubsystem::Editor);
        }
    }
    for (const auto& tag : desc.tags) {
        auto label = detail::ValidateStableLabel(tag.label, "DuctProjectCard tag");
        if (label.IsErr()) {
            return Result<DuctProjectCardResult>::Err(std::move(label).TakeError());
        }
        auto kind = ValidateBadgeKind(tag.kind);
        if (kind.IsErr()) {
            return Result<DuctProjectCardResult>::Err(std::move(kind).TakeError());
        }
    }
    if (desc.statusLabel != nullptr && desc.statusLabel[0] != '\0') {
        auto kind = ValidateBadgeKind(desc.statusKind);
        if (kind.IsErr()) {
            return Result<DuctProjectCardResult>::Err(std::move(kind).TakeError());
        }
    }
    if (desc.hasThumbnail) {
        auto icon = detail::ValidateIconRole(context, desc.thumbnailIconRole, "DuctProjectCard");
        if (icon.IsErr()) {
            return Result<DuctProjectCardResult>::Err(std::move(icon).TakeError());
        }
    }

    auto validContext = detail::ValidateContext(context, "DuctProjectCard");
    if (validContext.IsErr()) {
        return Result<DuctProjectCardResult>::Err(std::move(validContext).TakeError());
    }
    if (!desc.id.IsValid()) {
        return Result<DuctProjectCardResult>::Err(ErrorCode::InvalidData,
                                                  "DuctProjectCard requires a stable DGUI id",
                                                  duct::ErrorSubsystem::Editor);
    }

    auto card = dgui::Card(context, dgui::DguiCardDesc{
                                        .id = desc.id,
                                        .label = desc.displayName,
                                        .detail = desc.path,
                                        .selected = desc.selected,
                                        .width = desc.width,
                                        .height = context.Style().metrics.rowHeight * 2.6F,
                                    });
    if (card.IsErr()) {
        return Result<DuctProjectCardResult>::Err(std::move(card).TakeError());
    }

    // Tags/status are semantic follow-up controls owned by DGUI-backed badge
    // widgets.  They no longer draw from a widget-local native draw list.
    for (const auto& tag : desc.tags) {
        auto badge = DuctBadge(context, DuctBadgeDesc{.label = tag.label, .kind = tag.kind});
        if (badge.IsErr()) {
            return Result<DuctProjectCardResult>::Err(std::move(badge).TakeError());
        }
    }
    if (desc.statusLabel != nullptr && desc.statusLabel[0] != '\0') {
        auto badge =
            DuctBadge(context, DuctBadgeDesc{.label = desc.statusLabel, .kind = desc.statusKind});
        if (badge.IsErr()) {
            return Result<DuctProjectCardResult>::Err(std::move(badge).TakeError());
        }
    }

    return Result<DuctProjectCardResult>::Ok(DuctProjectCardResult{
        .clicked = !desc.disabled && card.Unwrap().pressed,
        .hovered = !desc.disabled && card.Unwrap().hovered,
        .active = !desc.disabled && card.Unwrap().active,
    });
}

} // namespace duct::editor_widgets
