#include "engine/ui/dgui/dgui_gizmo.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/internal/dgui_canvas_native.h"
#include "engine/ui/dgui/internal/dgui_native_font.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>

#include "ImGuizmo.h" // NOLINT(build/include_subdir) — DGUI private native seam

#include <cmath>
#include <string>

namespace duct::dgui {

namespace {

[[nodiscard]] auto IsFinite(float value) noexcept -> bool {
    return std::isfinite(value);
}

[[nodiscard]] auto IsFiniteMatrix(const math::float4x4& matrix) noexcept -> bool {
    for (const auto& column : matrix.m) {
        for (const float value : column) {
            if (!IsFinite(value)) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] auto ValidateRect(const DguiRect& rect, const char* owner) -> Result<void> {
    if (!IsFinite(rect.min.x) || !IsFinite(rect.min.y) || !IsFinite(rect.max.x) ||
        !IsFinite(rect.max.y) || rect.Width() <= 0.0F || rect.Height() <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " viewport rect must be finite and non-empty",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateContext(const DguiContext& ctx, const char* owner) -> Result<void> {
    if (!ctx.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a DguiContext",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a live ImGui context",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires an active ImGui window",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ToOperation(DguiGizmoOperation operation) -> Result<ImGuizmo::OPERATION> {
    switch (operation) {
    case DguiGizmoOperation::Translate:
        return Result<ImGuizmo::OPERATION>::Ok(ImGuizmo::TRANSLATE);
    case DguiGizmoOperation::Rotate:
        return Result<ImGuizmo::OPERATION>::Ok(ImGuizmo::ROTATE);
    case DguiGizmoOperation::Scale:
        return Result<ImGuizmo::OPERATION>::Ok(ImGuizmo::SCALE);
    }
    return Result<ImGuizmo::OPERATION>::Err(
        ErrorCode::InvalidData, "DGUI gizmo operation is invalid", duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ToMode(DguiGizmoMode mode) -> Result<ImGuizmo::MODE> {
    switch (mode) {
    case DguiGizmoMode::Local:
        return Result<ImGuizmo::MODE>::Ok(ImGuizmo::LOCAL);
    case DguiGizmoMode::World:
        return Result<ImGuizmo::MODE>::Ok(ImGuizmo::WORLD);
    }
    return Result<ImGuizmo::MODE>::Err(ErrorCode::InvalidData, "DGUI gizmo mode is invalid",
                                       duct::ErrorSubsystem::Editor);
}

void ToNativeMatrix(const math::float4x4& matrix, float out[16]) noexcept {
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            out[column * 4 + row] = matrix.m[column][row];
        }
    }
}

void ToNativeProjectionMatrix(const math::float4x4& matrix, float out[16]) noexcept {
    ToNativeMatrix(matrix, out);

    // Duct projections target a positive-height Vulkan viewport, while ImGuizmo converts from
    // Y-up clip space to top-left screen space internally. Convert the projection at this private
    // vendor seam so scene rendering and the gizmo produce the same screen-space anchor.
    for (int column = 0; column < 4; ++column) {
        out[column * 4 + 1] = -out[column * 4 + 1];
    }
}

[[nodiscard]] auto FromNativeMatrix(const float in[16]) noexcept -> math::float4x4 {
    math::float4x4 matrix{};
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            matrix.m[column][row] = in[column * 4 + row];
        }
    }
    return matrix;
}

void ApplyThemeGizmoColors(const DguiStyle& style) noexcept {
    auto setColor = [](ImVec4& destination, const math::float4& source) {
        destination.x = source.x;
        destination.y = source.y;
        destination.z = source.z;
        destination.w = source.w;
    };

    ImGuizmo::Style& nativeStyle = ImGuizmo::GetStyle();
    setColor(nativeStyle.Colors[ImGuizmo::DIRECTION_X], style.gizmoX);
    setColor(nativeStyle.Colors[ImGuizmo::DIRECTION_Y], style.gizmoY);
    setColor(nativeStyle.Colors[ImGuizmo::DIRECTION_Z], style.gizmoZ);
    setColor(nativeStyle.Colors[ImGuizmo::PLANE_X],
             math::float4{style.gizmoX.x, style.gizmoX.y, style.gizmoX.z, 0.38F});
    setColor(nativeStyle.Colors[ImGuizmo::PLANE_Y],
             math::float4{style.gizmoY.x, style.gizmoY.y, style.gizmoY.z, 0.38F});
    setColor(nativeStyle.Colors[ImGuizmo::PLANE_Z],
             math::float4{style.gizmoZ.x, style.gizmoZ.y, style.gizmoZ.z, 0.38F});
}

} // namespace

auto DrawGizmo(DguiCanvas& targetCanvas, const DguiContext& ctx, const DguiGizmoDesc& desc)
    -> Result<DguiGizmoResult> {
    if (!IsFiniteMatrix(desc.view) || !IsFiniteMatrix(desc.projection) ||
        !IsFiniteMatrix(desc.objectMatrix)) {
        return Result<DguiGizmoResult>::Err(ErrorCode::InvalidData,
                                            "DGUI gizmo matrices must be finite",
                                            duct::ErrorSubsystem::Editor);
    }
    auto validRect = ValidateRect(desc.viewportRect, "DGUI gizmo");
    if (validRect.IsErr()) {
        return Result<DguiGizmoResult>::Err(std::move(validRect).TakeError());
    }
    if (!IsFinite(desc.snapValue.x) || !IsFinite(desc.snapValue.y) || !IsFinite(desc.snapValue.z)) {
        return Result<DguiGizmoResult>::Err(ErrorCode::InvalidData,
                                            "DGUI gizmo snap values must be finite",
                                            duct::ErrorSubsystem::Editor);
    }

    auto operation = ToOperation(desc.operation);
    if (operation.IsErr()) {
        return Result<DguiGizmoResult>::Err(std::move(operation).TakeError());
    }
    auto mode = ToMode(desc.mode);
    if (mode.IsErr()) {
        return Result<DguiGizmoResult>::Err(std::move(mode).TakeError());
    }
    auto validContext = ValidateContext(ctx, "DGUI gizmo");
    if (validContext.IsErr()) {
        return Result<DguiGizmoResult>::Err(std::move(validContext).TakeError());
    }
    DUCT_TRY(detail::DguiCanvasAccess::ValidateBoundTarget(targetCanvas, "DGUI gizmo"));
    if (targetCanvas.HostFrameSerial() != ctx.HostFrameSerial()) {
        return Result<DguiGizmoResult>::Err(ErrorCode::InvalidData,
                                            "DGUI gizmo requires the bound canvas frame",
                                            duct::ErrorSubsystem::Editor);
    }
    ImDrawList* drawList = detail::DguiCanvasAccess::BoundDrawList(targetCanvas);
    if (drawList == nullptr) {
        return Result<DguiGizmoResult>::Err(ErrorCode::InvalidData,
                                            "DGUI gizmo requires a bound native draw target",
                                            duct::ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto fontBinding, ctx.ResolveFont(ui_theme::UiFontRole::Body));
    DUCT_TRY_ASSIGN(auto nativeFont,
                    detail::ResolveNativeFont(fontBinding.handle, "DGUI gizmo readout"));
    DUCT_TRY_ASSIGN(auto textColor, ctx.ResolveColor(ui_theme::UiColorRole::TextSecondary));
    const auto savedStyle = ImGuizmo::GetStyle();
    ApplyThemeGizmoColors(ctx.Style());
    ImGuizmo::GetStyle().Colors[ImGuizmo::TEXT] = ImGui::ColorConvertU32ToFloat4(textColor);
    ImGuizmo::GetStyle().Colors[ImGuizmo::TEXT_SHADOW] = ImVec4(0.0F, 0.0F, 0.0F, 0.0F);
    ImGuizmo::SetDrawlist(drawList);
    ImGuizmo::SetRect(desc.viewportRect.min.x, desc.viewportRect.min.y, desc.viewportRect.Width(),
                      desc.viewportRect.Height());

    float view[16]{};
    float projection[16]{};
    float object[16]{};
    ToNativeMatrix(desc.view, view);
    ToNativeProjectionMatrix(desc.projection, projection);
    ToNativeMatrix(desc.objectMatrix, object);

    const float snap[3] = {desc.snapValue.x, desc.snapValue.y, desc.snapValue.z};
    ImGui::PushFont(nativeFont, fontBinding.sizePx);
    const bool changed = ImGuizmo::Manipulate(view, projection, operation.Unwrap(), mode.Unwrap(),
                                              object, desc.activationAllowed, nullptr,
                                              desc.snapEnabled ? snap : nullptr, nullptr, nullptr);
    ImGui::PopFont();
    ImGuizmo::GetStyle() = savedStyle;

    return Result<DguiGizmoResult>::Ok(DguiGizmoResult{
        .objectMatrix = changed ? FromNativeMatrix(object) : desc.objectMatrix,
        .hovered = ImGuizmo::IsOver(operation.Unwrap()),
        .active = ImGuizmo::IsUsing(),
        .changed = changed,
    });
}

auto DrawViewGizmo(DguiCanvas& targetCanvas, const DguiContext& ctx, const DguiViewGizmoDesc& desc)
    -> Result<void> {
    if (!IsFiniteMatrix(desc.view)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI view gizmo view matrix must be finite",
                                 duct::ErrorSubsystem::Editor);
    }
    auto validRect = ValidateRect(desc.viewportRect, "DGUI view gizmo");
    if (validRect.IsErr()) {
        return validRect;
    }
    if (!IsFinite(desc.widgetSize) || desc.widgetSize <= 0.0F ||
        desc.widgetSize > desc.viewportRect.Width() ||
        desc.widgetSize > desc.viewportRect.Height()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI view gizmo widget size is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    auto validContext = ValidateContext(ctx, "DGUI view gizmo");
    if (validContext.IsErr()) {
        return validContext;
    }
    DUCT_TRY(detail::DguiCanvasAccess::ValidateBoundTarget(targetCanvas, "DGUI view gizmo"));
    if (targetCanvas.HostFrameSerial() != ctx.HostFrameSerial()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI view gizmo requires the bound canvas frame",
                                 duct::ErrorSubsystem::Editor);
    }
    ImDrawList* drawList = detail::DguiCanvasAccess::BoundDrawList(targetCanvas);
    if (drawList == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI view gizmo requires a bound native draw target",
                                 duct::ErrorSubsystem::Editor);
    }

    float view[16]{};
    ToNativeMatrix(desc.view, view);
    const float x = desc.viewportRect.max.x - desc.widgetSize;
    ImGuizmo::SetDrawlist(drawList);
    ImGuizmo::ViewManipulate(view, 8.0F, ImVec2{x, desc.viewportRect.min.y},
                             ImVec2{desc.widgetSize, desc.widgetSize}, desc.backgroundColor);
    return Result<void>::Ok();
}

} // namespace duct::dgui
