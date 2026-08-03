#include "engine/ui/editor_surfaces/editor_workspace_shell_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsValidRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto Contains(const dgui::DguiRect& outer, const dgui::DguiRect& inner) noexcept
    -> bool {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x &&
           inner.max.y <= outer.max.y;
}

[[nodiscard]] auto IsValidOrientation(EditorWorkspaceShellDividerOrientation orientation) noexcept
    -> bool {
    return orientation == EditorWorkspaceShellDividerOrientation::Horizontal ||
           orientation == EditorWorkspaceShellDividerOrientation::Vertical;
}

[[nodiscard]] auto DrawStructuralDivider(dgui::DguiCanvas& canvas,
                                         const EditorWorkspaceShellDivider& divider,
                                         dgui::DguiColor baseColor) -> Result<void> {
    // Workspace partitions are full-height/full-width structural seams. Keep their visual
    // profile private to the shell; DuctCompactDivider is reserved for short local separators.
    constexpr std::array kSrgbProfile{-2, -8, 6, 2};
    const float alignedPosition = std::floor(divider.position);
    const float alignedStart = std::floor(divider.start);
    const float alignedEnd = std::ceil(divider.end);
    for (std::size_t index = 0; index < kSrgbProfile.size(); ++index) {
        const float offset = static_cast<float>(index) - 1.0F;
        const dgui::DguiColor tone = dgui::MakeSrgbDeltaOverlay(baseColor, kSrgbProfile[index]);
        if (divider.orientation == EditorWorkspaceShellDividerOrientation::Vertical) {
            const float x = alignedPosition + offset;
            DUCT_TRY(canvas.AddRectFilled({.x = x, .y = alignedStart},
                                          {.x = x + 1.0F, .y = alignedEnd}, tone));
        } else {
            const float y = alignedPosition + offset;
            DUCT_TRY(canvas.AddRectFilled({.x = alignedStart, .y = y},
                                          {.x = alignedEnd, .y = y + 1.0F}, tone));
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateEditorWorkspaceShell(const EditorWorkspaceShellDesc& desc) -> Result<void> {
    if (!IsValidRect(desc.layout.workspaceBackground) ||
        !std::isfinite(desc.layout.sceneRightStackRounding) ||
        desc.layout.sceneRightStackRounding < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor Workspace Shell requires valid background geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.layout.sceneRightStack.has_value() &&
        (!IsValidRect(*desc.layout.sceneRightStack) ||
         !Contains(desc.layout.workspaceBackground, *desc.layout.sceneRightStack))) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor Workspace Shell right stack must be contained by its background",
            ErrorSubsystem::Editor);
    }
    for (const EditorWorkspaceShellDivider& divider : desc.layout.structuralDividers) {
        if (!IsValidOrientation(divider.orientation) || !std::isfinite(divider.position) ||
            !std::isfinite(divider.start) || !std::isfinite(divider.end) ||
            divider.end <= divider.start) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor Workspace Shell requires finite ordered structural dividers",
                ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawEditorWorkspaceShellBackgrounds(dgui::DguiCanvas& canvas,
                                         const EditorWorkspaceShellDesc& desc) -> Result<void> {
    DUCT_TRY(ValidateEditorWorkspaceShell(desc));
    DUCT_TRY(canvas.AddRectFilled(desc.layout.workspaceBackground.min,
                                  desc.layout.workspaceBackground.max, desc.style.canvas));
    if (desc.layout.sceneRightStack.has_value()) {
        DUCT_TRY(canvas.AddRectFilled(desc.layout.sceneRightStack->min,
                                      desc.layout.sceneRightStack->max, desc.style.canvas,
                                      desc.layout.sceneRightStackRounding));
    }
    return Result<void>::Ok();
}

auto DrawEditorWorkspaceShellDividers(dgui::DguiCanvas& foregroundCanvas,
                                      const EditorWorkspaceShellDesc& desc) -> Result<void> {
    DUCT_TRY(ValidateEditorWorkspaceShell(desc));
    for (const EditorWorkspaceShellDivider& divider : desc.layout.structuralDividers) {
        DUCT_TRY(DrawStructuralDivider(foregroundCanvas, divider, desc.style.canvas));
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
