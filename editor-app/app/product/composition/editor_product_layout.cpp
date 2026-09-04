#include "editor_product_layout.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"

#include <algorithm>
#include <cmath>

namespace duct::editor {

namespace {

constexpr float kTitleBarHeight = 44.0F;
constexpr float kGlobalToolbarHeight = 34.0F;
constexpr float kContextToolbarTopGap = 1.0F;
constexpr float kContextToolbarHeight = 31.0F;
constexpr float kContextToolbarBottomGap = 2.0F;
constexpr float kStatusBarHeight = 22.0F;
constexpr float kContextToolbarHorizontalInset = 4.0F;
constexpr float kWorkspaceSplitterThickness = 4.0F;
constexpr float kResetConfirmationWidth = 400.0F;
constexpr float kResetConfirmationHeight = 184.0F;
constexpr float kResetConfirmationHeaderHeight = 48.0F;
constexpr float kResetConfirmationFooterHeight = 56.0F;

[[nodiscard]] auto TakeVerticalRegion(float width, float requestedHeight, float limit,
                                      float& position) noexcept -> EditorWorkspaceLogicalRect {
    const float height = std::min(std::max(0.0F, limit - position), requestedHeight);
    const EditorWorkspaceLogicalRect rect{
        .x = 0.0F,
        .y = position,
        .width = width,
        .height = height,
    };
    position += height;
    return rect;
}

} // namespace

auto ResolveEditorProductLayout(float width, float height, ui_runtime::UiLayoutScale layoutScale)
    -> Result<EditorProductLayout> {
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.0F || height <= 0.0F) {
        return Result<EditorProductLayout>::Err(
            ErrorCode::InvalidData, "Editor product layout requires positive finite dimensions",
            ErrorSubsystem::Editor);
    }
    const float uiScale = layoutScale.Value();

    const float statusHeight = std::min(height, kStatusBarHeight * uiScale);
    const float statusTop = height - statusHeight;
    float cursor = 0.0F;
    EditorProductLayout result;
    result.titleBar = TakeVerticalRegion(width, kTitleBarHeight * uiScale, statusTop, cursor);
    result.globalToolbar =
        TakeVerticalRegion(width, kGlobalToolbarHeight * uiScale, statusTop, cursor);
    result.workspaceBackground = {
        .x = 0.0F,
        .y = cursor,
        .width = width,
        .height = std::max(0.0F, statusTop - cursor),
    };
    static_cast<void>(
        TakeVerticalRegion(width, kContextToolbarTopGap * uiScale, statusTop, cursor));
    result.contextToolbar =
        TakeVerticalRegion(width, kContextToolbarHeight * uiScale, statusTop, cursor);
    static_cast<void>(
        TakeVerticalRegion(width, kContextToolbarBottomGap * uiScale, statusTop, cursor));
    const float horizontalInset = std::min(kContextToolbarHorizontalInset * uiScale, width * 0.5F);
    result.contextToolbar.x = horizontalInset;
    result.contextToolbar.width = width - horizontalInset * 2.0F;
    result.workspace = {
        .x = 0.0F,
        .y = cursor,
        .width = width,
        .height = std::max(0.0F, statusTop - cursor),
    };
    result.statusBar = {
        .x = 0.0F,
        .y = statusTop,
        .width = width,
        .height = statusHeight,
    };
    result.viewportSizeContract = {
        .ideal = {.width = 640.0F, .height = 360.0F},
        .usableMinimum = {.width = 640.0F, .height = 360.0F},
        .emergencyMinimum = {.width = 480.0F, .height = 270.0F},
    };
    result.workspaceMetrics = {
        .workspaceExtent = {.width = result.workspace.width, .height = result.workspace.height},
        .viewportUsableMinimum = result.viewportSizeContract.usableMinimum,
        .toolStationUsableMinimum = {.width = 260.0F * uiScale, .height = 320.0F * uiScale},
        .splitterThickness = kWorkspaceSplitterThickness * uiScale,
    };
    return Result<EditorProductLayout>::Ok(std::move(result));
}

auto PlaceEditorProductLayout(EditorProductLayout layout, EditorWorkspaceLogicalPoint origin)
    -> Result<EditorProductLayout> {
    if (!std::isfinite(origin.x) || !std::isfinite(origin.y)) {
        return Result<EditorProductLayout>::Err(
            ErrorCode::InvalidData, "Editor product layout requires a finite desktop origin",
            ErrorSubsystem::Editor);
    }

    const auto place = [origin](EditorWorkspaceLogicalRect& rect) {
        rect.x += origin.x;
        rect.y += origin.y;
    };
    place(layout.titleBar);
    place(layout.globalToolbar);
    place(layout.workspaceBackground);
    place(layout.contextToolbar);
    place(layout.workspace);
    place(layout.statusBar);
    return Result<EditorProductLayout>::Ok(std::move(layout));
}

auto ResolveEditorResetConfirmationLayout(float originX, float originY,
                                          ui_runtime::UiLayoutScale layoutScale)
    -> Result<EditorResetConfirmationLayout> {
    if (!std::isfinite(originX) || !std::isfinite(originY)) {
        return Result<EditorResetConfirmationLayout>::Err(
            ErrorCode::InvalidData,
            "Editor reset confirmation layout requires finite origin and positive scale",
            ErrorSubsystem::Editor);
    }
    const float uiScale = layoutScale.Value();

    const float width = kResetConfirmationWidth * uiScale;
    const float height = kResetConfirmationHeight * uiScale;
    const float headerHeight = kResetConfirmationHeaderHeight * uiScale;
    const float footerHeight = kResetConfirmationFooterHeight * uiScale;
    const dgui::DguiRect modalRect{
        .min = {.x = originX, .y = originY},
        .max = {.x = originX + width, .y = originY + height},
    };
    DUCT_TRY_ASSIGN(const auto regions, editor_widgets::ResolveDuctStructuredModalRegions(
                                            modalRect, headerHeight, footerHeight));
    const auto toLogical = [](const dgui::DguiRect& rect) noexcept -> EditorWorkspaceLogicalRect {
        return {
            .x = rect.min.x,
            .y = rect.min.y,
            .width = rect.Width(),
            .height = rect.Height(),
        };
    };
    return Result<EditorResetConfirmationLayout>::Ok({
        .modal = toLogical(modalRect),
        .header = toLogical(regions.headerRect),
        .body = toLogical(regions.bodyRect),
        .footer = toLogical(regions.footerRect),
    });
}

} // namespace duct::editor
