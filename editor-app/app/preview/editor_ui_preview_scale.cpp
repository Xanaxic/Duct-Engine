#include "editor_ui_preview_scale.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>

namespace duct::editor {

namespace {

constexpr std::uint32_t kQhdHeightFloor = 1300;
constexpr std::uint32_t kUhdHeightFloor = 1800;

[[nodiscard]] auto ManualLogicalScale(EditorUiPreviewScaleMode mode) noexcept -> float {
    switch (mode) {
    case EditorUiPreviewScaleMode::Auto:
    case EditorUiPreviewScaleMode::Percent100:
        return 1.0F;
    case EditorUiPreviewScaleMode::Percent125:
        return 1.25F;
    case EditorUiPreviewScaleMode::Percent150:
        return 1.5F;
    }
    return 0.0F;
}

[[nodiscard]] auto AutoEffectiveScale(std::uint32_t displayPixelHeight) noexcept -> float {
    if (displayPixelHeight >= kUhdHeightFloor) {
        return 1.5F;
    }
    if (displayPixelHeight >= kQhdHeightFloor) {
        return 1.25F;
    }
    return 1.0F;
}

} // namespace

auto ResolveEditorUiPreviewScale(EditorUiPreviewScaleMode mode, float systemScale,
                                 std::uint32_t displayPixelHeight) -> Result<EditorUiPreviewScale> {
    if (!std::isfinite(systemScale) || systemScale <= 0.0F || systemScale > 8.0F) {
        return Result<EditorUiPreviewScale>::Err(
            ErrorCode::InvalidData, "Editor UI preview system scale must be finite and in (0,8]",
            ErrorSubsystem::Editor);
    }
    if (displayPixelHeight == 0) {
        return Result<EditorUiPreviewScale>::Err(
            ErrorCode::InvalidData, "Editor UI preview display height must be non-zero",
            ErrorSubsystem::Editor);
    }

    if (mode == EditorUiPreviewScaleMode::Auto) {
        const float effectiveScale = std::max(systemScale, AutoEffectiveScale(displayPixelHeight));
        return Result<EditorUiPreviewScale>::Ok(EditorUiPreviewScale{
            .effectiveScale = effectiveScale,
            .logicalScale = effectiveScale / systemScale,
        });
    }

    const float logicalScale = ManualLogicalScale(mode);
    if (logicalScale <= 0.0F) {
        return Result<EditorUiPreviewScale>::Err(ErrorCode::InvalidData,
                                                 "Editor UI preview scale mode is invalid",
                                                 ErrorSubsystem::Editor);
    }
    return Result<EditorUiPreviewScale>::Ok(EditorUiPreviewScale{
        .effectiveScale = systemScale * logicalScale,
        .logicalScale = logicalScale,
    });
}

} // namespace duct::editor
