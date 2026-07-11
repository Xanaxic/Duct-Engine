#include "engine/ui/editor_widgets/duct_shell_chrome.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateShellBarKind(DuctShellBarKind kind) -> Result<void> {
    switch (kind) {
    case DuctShellBarKind::Caption:
    case DuctShellBarKind::Toolbar:
    case DuctShellBarKind::Status:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DuctShellBar kind is invalid");
}

[[nodiscard]] auto ValidateHeight(float height) -> Result<void> {
    if (!std::isfinite(height) || height < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctShellBar height must be finite and non-negative");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DefaultHeight(const dgui::DguiContext& context, DuctShellBarKind kind) noexcept
    -> float {
    switch (kind) {
    case DuctShellBarKind::Caption:
        return context.Style().metrics.rowHeight + context.Style().metrics.padSm * 2.0F;
    case DuctShellBarKind::Status:
        return context.Style().metrics.rowHeight + context.Style().metrics.padXs * 2.0F;
    case DuctShellBarKind::Toolbar:
        break;
    }
    return std::max(context.Style().metrics.toolbarHeight,
                    context.Style().metrics.controlHeight + context.Style().metrics.padSm * 2.0F);
}

[[nodiscard]] auto PaddingFor(const dgui::DguiContext& context, DuctShellBarKind kind) noexcept
    -> float {
    switch (kind) {
    case DuctShellBarKind::Status:
        return context.Style().metrics.padSm;
    case DuctShellBarKind::Caption:
    case DuctShellBarKind::Toolbar:
        break;
    }
    return context.Style().metrics.padMd;
}

[[nodiscard]] auto SurfaceFor(DuctShellBarKind kind) noexcept -> dgui::DguiSurfaceRole {
    switch (kind) {
    case DuctShellBarKind::Caption:
        return dgui::DguiSurfaceRole::PanelRaised;
    case DuctShellBarKind::Status:
        return dgui::DguiSurfaceRole::PanelAlt;
    case DuctShellBarKind::Toolbar:
        break;
    }
    return dgui::DguiSurfaceRole::Panel;
}

[[nodiscard]] auto StrokeFor(DuctShellBarKind kind) noexcept -> dgui::DguiStrokeRole {
    switch (kind) {
    case DuctShellBarKind::Caption:
        return dgui::DguiStrokeRole::Strong;
    case DuctShellBarKind::Toolbar:
    case DuctShellBarKind::Status:
        break;
    }
    return dgui::DguiStrokeRole::Subtle;
}

} // namespace

auto DuctShellBar(const dgui::DguiContext& context, const DuctShellBarDesc& desc)
    -> Result<DuctShellBarResult> {
    auto metrics = DuctShellBarMetricsFor(
        context, DuctShellBarMetricsDesc{.kind = desc.kind, .height = desc.height});
    if (metrics.IsErr()) {
        return Result<DuctShellBarResult>::Err(metrics.GetError(),
                                               std::string(metrics.GetMessage()));
    }
    auto label = detail::ValidateStableLabel(desc.stableLabel, "DuctShellBar");
    if (label.IsErr()) {
        return Result<DuctShellBarResult>::Err(label.GetError(), std::string(label.GetMessage()));
    }
    auto width = detail::ValidateNonNegativeSize(desc.width, "DuctShellBar");
    if (width.IsErr()) {
        return Result<DuctShellBarResult>::Err(width.GetError(), std::string(width.GetMessage()));
    }

    auto validContext = detail::ValidateContext(context, "DuctShellBar");
    if (validContext.IsErr()) {
        return Result<DuctShellBarResult>::Err(validContext.GetError(),
                                               std::string(validContext.GetMessage()));
    }

    auto content = dgui::ContentRegionAvailable(context);
    if (content.IsErr()) {
        return Result<DuctShellBarResult>::Err(content.GetError(),
                                               std::string(content.GetMessage()));
    }
    const float resolvedWidth = desc.width > 0.0F ? desc.width : std::max(0.0F, content.Unwrap().x);
    const float resolvedHeight = metrics.Unwrap().height;
    const float padding = metrics.Unwrap().contentPadding;
    auto cursor = dgui::CursorScreenPosition(context);
    if (cursor.IsErr()) {
        return Result<DuctShellBarResult>::Err(cursor.GetError(), std::string(cursor.GetMessage()));
    }
    const dgui::DguiRect rect{
        .min = cursor.Unwrap(),
        .max = dgui::DguiVec2{.x = cursor.Unwrap().x + resolvedWidth,
                              .y = cursor.Unwrap().y + resolvedHeight},
    };

    auto surface = dgui::DrawSurface(context, dgui::DguiSurfaceDesc{
                                                     .rect = rect,
                                                     .surface = SurfaceFor(desc.kind),
                                                     .stroke = StrokeFor(desc.kind),
                                                     .radius = context.Style().metrics.radiusXs,
                                                 });
    if (surface.IsErr()) {
        std::ostringstream message;
        message << "DuctShellBar '" << desc.stableLabel << "' draw failed (" << resolvedWidth << "x"
                << resolvedHeight << "): " << surface.GetMessage();
        return Result<DuctShellBarResult>::Err(surface.GetError(), message.str());
    }
    auto dummy = dgui::Dummy(context, dgui::DguiVec2{.x = resolvedWidth, .y = resolvedHeight});
    if (dummy.IsErr()) {
        return Result<DuctShellBarResult>::Err(dummy.GetError(), std::string(dummy.GetMessage()));
    }

    const float innerWidth = std::max(0.0F, resolvedWidth - padding * 2.0F);
    const float innerHeight = std::max(0.0F, resolvedHeight - padding * 2.0F);
    return Result<DuctShellBarResult>::Ok(DuctShellBarResult{
        .x = rect.min.x,
        .y = rect.min.y,
        .width = resolvedWidth,
        .height = resolvedHeight,
        .contentX = rect.min.x + padding,
        .contentY = rect.min.y + padding,
        .contentWidth = innerWidth,
        .contentHeight = innerHeight,
        .contentPadding = padding,
    });
}

auto DuctShellBarMetricsFor(const dgui::DguiContext& context,
                            const DuctShellBarMetricsDesc& desc) -> Result<DuctShellBarMetrics> {
    auto kind = ValidateShellBarKind(desc.kind);
    if (kind.IsErr()) {
        return Result<DuctShellBarMetrics>::Err(kind.GetError(), std::string(kind.GetMessage()));
    }
    auto height = ValidateHeight(desc.height);
    if (height.IsErr()) {
        return Result<DuctShellBarMetrics>::Err(height.GetError(),
                                                std::string(height.GetMessage()));
    }

    auto validContext = detail::ValidateContext(context, "DuctShellBarMetrics");
    if (validContext.IsErr()) {
        return Result<DuctShellBarMetrics>::Err(validContext.GetError(),
                                                std::string(validContext.GetMessage()));
    }

    const float resolvedHeight =
        desc.height > 0.0F ? desc.height : DefaultHeight(context, desc.kind);
    return Result<DuctShellBarMetrics>::Ok(DuctShellBarMetrics{
        .height = resolvedHeight,
        .contentPadding = PaddingFor(context, desc.kind),
    });
}

} // namespace duct::editor_widgets
