#include "engine/ui/editor_widgets/duct_shell_chrome.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <imgui.h>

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
        return context.style.metrics.rowHeight + context.style.metrics.padSm * 2.0F;
    case DuctShellBarKind::Status:
        return context.style.metrics.rowHeight + context.style.metrics.padXs * 2.0F;
    case DuctShellBarKind::Toolbar:
        break;
    }
    return std::max(context.style.metrics.toolbarHeight,
                    context.style.metrics.controlHeight + context.style.metrics.padSm * 2.0F);
}

[[nodiscard]] auto PaddingFor(const dgui::DguiContext& context, DuctShellBarKind kind) noexcept
    -> float {
    switch (kind) {
    case DuctShellBarKind::Status:
        return context.style.metrics.padSm;
    case DuctShellBarKind::Caption:
    case DuctShellBarKind::Toolbar:
        break;
    }
    return context.style.metrics.padMd;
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

auto DuctShellBar(const ui_runtime::UiDrawContext& ui, const DuctShellBarDesc& desc)
    -> Result<DuctShellBarResult> {
    auto metrics = DuctShellBarMetricsFor(
        ui, DuctShellBarMetricsDesc{.kind = desc.kind, .height = desc.height});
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

    auto context = detail::MakeDguiContext(ui, "DuctShellBar");
    if (context.IsErr()) {
        return Result<DuctShellBarResult>::Err(context.GetError(),
                                               std::string(context.GetMessage()));
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<DuctShellBarResult>::Err(ErrorCode::InvalidData,
                                               "DuctShellBar requires a live ImGui context");
    }
    if (ImGui::GetWindowDrawList() == nullptr) {
        return Result<DuctShellBarResult>::Err(ErrorCode::InvalidData,
                                               "DuctShellBar requires an active ImGui window");
    }

    const auto& contextRef = context.Unwrap();
    const float resolvedWidth =
        desc.width > 0.0F ? desc.width : std::max(0.0F, ImGui::GetContentRegionAvail().x);
    const float resolvedHeight = metrics.Unwrap().height;
    const float padding = metrics.Unwrap().contentPadding;
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const dgui::DguiRect rect{
        .min = dgui::DguiVec2{.x = min.x, .y = min.y},
        .max = dgui::DguiVec2{.x = min.x + resolvedWidth, .y = min.y + resolvedHeight},
    };

    auto surface = dgui::DrawSurface(contextRef, dgui::DguiSurfaceDesc{
                                                     .rect = rect,
                                                     .surface = SurfaceFor(desc.kind),
                                                     .stroke = StrokeFor(desc.kind),
                                                     .radius = contextRef.style.metrics.radiusXs,
                                                 });
    if (surface.IsErr()) {
        std::ostringstream message;
        message << "DuctShellBar '" << desc.stableLabel << "' draw failed (" << resolvedWidth << "x"
                << resolvedHeight << "): " << surface.GetMessage();
        return Result<DuctShellBarResult>::Err(surface.GetError(), message.str());
    }
    ImGui::Dummy(ImVec2{resolvedWidth, resolvedHeight});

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

auto DuctShellBarMetricsFor(const ui_runtime::UiDrawContext& ui,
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

    auto context = detail::MakeDguiContext(ui, "DuctShellBarMetrics");
    if (context.IsErr()) {
        return Result<DuctShellBarMetrics>::Err(context.GetError(),
                                                std::string(context.GetMessage()));
    }

    const auto& contextRef = context.Unwrap();
    const float resolvedHeight =
        desc.height > 0.0F ? desc.height : DefaultHeight(contextRef, desc.kind);
    return Result<DuctShellBarMetrics>::Ok(DuctShellBarMetrics{
        .height = resolvedHeight,
        .contentPadding = PaddingFor(contextRef, desc.kind),
    });
}

} // namespace duct::editor_widgets
