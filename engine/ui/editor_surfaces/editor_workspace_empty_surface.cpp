#include "engine/ui/editor_surfaces/editor_workspace_empty_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsFinite(dgui::Vec2 value) noexcept -> bool {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

[[nodiscard]] auto Contains(dgui::Rect rect, dgui::Vec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.y >= rect.min.y && point.x < rect.max.x &&
           point.y < rect.max.y;
}

[[nodiscard]] auto Color(const dgui::Context& context, ui_theme::UiColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto Scale(float value, const WorkspaceEmptySurfaceDesc& desc) noexcept
    -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto Validate(const WorkspaceEmptySurfaceDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || !dgui::IsFiniteRect(desc.rect) || desc.rect.max.x < desc.rect.min.x ||
        desc.rect.max.y < desc.rect.min.y || !IsFinite(desc.input.pointerPosition) ||
        !std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Empty workspace surface requires valid identity and geometry",
                                 ErrorSubsystem::Editor);
    }
    const std::array positive{desc.metrics.messageWidth, desc.metrics.messageHeight,
                              desc.metrics.buttonWidth, desc.metrics.buttonHeight};
    const std::array nonNegative{desc.metrics.outerInset, desc.metrics.buttonGap,
                                 desc.metrics.contentGap};
    if (std::ranges::any_of(positive,
                            [](float value) { return !std::isfinite(value) || value <= 0.0F; }) ||
        std::ranges::any_of(nonNegative,
                            [](float value) { return !std::isfinite(value) || value < 0.0F; })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Empty workspace surface metrics are invalid",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawButton(const dgui::Context& context, dgui::Canvas& canvas,
                              dgui::Id id, dgui::Rect rect, std::string_view label,
                              editor_widgets::ActionSemantics semantics, bool enabled,
                              ui_runtime::UiLayoutScale scale) -> Result<bool> {
    auto drawn =
        editor_widgets::Button(context, canvas,
                                   {
                                       .id = id,
                                       .rect = rect,
                                       .kind = editor_widgets::ButtonKind::WorkspaceEmpty,
                                       .semantics = semantics,
                                       .label = label,
                                       .disabled = !enabled,
                                       .scale = scale,
                                   });
    if (drawn.IsErr()) {
        return Result<bool>::Err(std::move(drawn).TakeError());
    }
    return Result<bool>::Ok(drawn.Unwrap().clicked);
}

} // namespace

auto BuildWorkspaceEmptySurfaceLayout(const WorkspaceEmptySurfaceDesc& desc)
    -> Result<WorkspaceEmptySurfaceLayout> {
    auto valid = Validate(desc);
    if (valid.IsErr()) {
        return Result<WorkspaceEmptySurfaceLayout>::Err(std::move(valid).TakeError());
    }
    const float inset = std::min(Scale(desc.metrics.outerInset, desc),
                                 std::min(desc.rect.Width(), desc.rect.Height()) * 0.5F);
    const dgui::Rect drop{
        .min = {.x = desc.rect.min.x + inset, .y = desc.rect.min.y + inset},
        .max = {.x = desc.rect.max.x - inset, .y = desc.rect.max.y - inset},
    };
    const float messageWidth = std::min(Scale(desc.metrics.messageWidth, desc), drop.Width());
    const float desiredButtonGap = Scale(desc.metrics.buttonGap, desc);
    const float buttonGap = std::min(desiredButtonGap, drop.Width());
    const float buttonWidth = std::min(Scale(desc.metrics.buttonWidth, desc),
                                       std::max(0.0F, (drop.Width() - buttonGap) * 0.5F));
    const float buttonHeight = std::min(Scale(desc.metrics.buttonHeight, desc), drop.Height());
    const float remainingHeight = std::max(0.0F, drop.Height() - buttonHeight);
    const float contentGap = std::min(Scale(desc.metrics.contentGap, desc), remainingHeight);
    const float messageHeight =
        std::min(Scale(desc.metrics.messageHeight, desc), remainingHeight - contentGap);
    const float totalHeight = messageHeight + contentGap + buttonHeight;
    const float top = drop.min.y + (drop.Height() - totalHeight) * 0.5F;
    const float centerX = (drop.min.x + drop.max.x) * 0.5F;
    return Result<WorkspaceEmptySurfaceLayout>::Ok({
        .dropTargetRect = drop,
        .messageRect = {.min = {.x = centerX - messageWidth * 0.5F, .y = top},
                        .max = {.x = centerX + messageWidth * 0.5F, .y = top + messageHeight}},
        .restoreSceneRect = {.min = {.x = centerX - buttonGap * 0.5F - buttonWidth,
                                     .y = top + messageHeight + contentGap},
                             .max = {.x = centerX - buttonGap * 0.5F,
                                     .y = top + messageHeight + contentGap + buttonHeight}},
        .restoreAllRect = {.min = {.x = centerX + buttonGap * 0.5F,
                                   .y = top + messageHeight + contentGap},
                           .max = {.x = centerX + buttonGap * 0.5F + buttonWidth,
                                   .y = top + messageHeight + contentGap + buttonHeight}},
    });
}

auto DrawWorkspaceEmptySurface(const dgui::Context& context, dgui::Canvas& canvas,
                                     const WorkspaceEmptySurfaceDesc& desc)
    -> Result<WorkspaceEmptySurfaceResult> {
    if (!context.IsActive() || canvas.Layer() != dgui::CanvasLayer::Window ||
        canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<WorkspaceEmptySurfaceResult>::Err(
            ErrorCode::InvalidState,
            "Empty workspace surface requires a same-frame canvas and theme",
            ErrorSubsystem::Editor);
    }
    auto layoutResult = BuildWorkspaceEmptySurfaceLayout(desc);
    if (layoutResult.IsErr()) {
        return Result<WorkspaceEmptySurfaceResult>::Err(std::move(layoutResult).TakeError());
    }
    WorkspaceEmptySurfaceResult result{.layout = layoutResult.Unwrap()};
    auto idScope = dgui::IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<WorkspaceEmptySurfaceResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    if (desc.rect.Width() <= 0.0F || desc.rect.Height() <= 0.0F) {
        DUCT_TRY(scope.End());
        return Result<WorkspaceEmptySurfaceResult>::Ok(std::move(result));
    }
    DUCT_TRY_ASSIGN(
        auto clip,
        canvas.BeginClipScope({.min = desc.rect.min, .max = desc.rect.max, .intersect = true}));

    if (desc.workspaceDragActive) {
        DUCT_TRY_ASSIGN(const auto highlightColor,
                        Color(context, ui_theme::UiColorRole::SurfaceRaised));
        DUCT_TRY_ASSIGN(const auto borderColor, Color(context, ui_theme::UiColorRole::Accent));
        auto highlight =
            canvas.AddRectFilled(result.layout.dropTargetRect.min, result.layout.dropTargetRect.max,
                                 highlightColor, 3.0F);
        auto border = canvas.AddRect(result.layout.dropTargetRect.min,
                                     result.layout.dropTargetRect.max, borderColor, 3.0F, 2.0F);
        if (highlight.IsErr()) {
            return Result<WorkspaceEmptySurfaceResult>::Err(std::move(highlight).TakeError());
        }
        if (border.IsErr()) {
            return Result<WorkspaceEmptySurfaceResult>::Err(std::move(border).TakeError());
        }
        result.workspaceDropAccepted =
            desc.input.primaryPointerReleased &&
            Contains(result.layout.dropTargetRect, desc.input.pointerPosition);
    }

    DUCT_TRY_ASSIGN(const auto font, context.ResolveFont(ui_theme::UiFontRole::Ui));
    constexpr std::string_view kMessage = "Drop a workspace here or restore one";
    if (result.layout.messageRect.Width() > 0.0F && result.layout.messageRect.Height() > 0.0F) {
        DUCT_TRY_ASSIGN(auto message,
                        canvas.ElideText(font, kMessage, result.layout.messageRect.Width(),
                                         dgui::TextElideMode::End));
        DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, message.text));
        DUCT_TRY_ASSIGN(const auto messageColor,
                        Color(context, ui_theme::UiColorRole::TextSecondary));
        DUCT_TRY(canvas.AddText(
            font,
            {.x = result.layout.messageRect.min.x +
                  std::max(0.0F, (result.layout.messageRect.Width() - measured.x) * 0.5F),
             .y = result.layout.messageRect.min.y +
                  std::max(0.0F, (result.layout.messageRect.Height() - font.sizePx) * 0.5F)},
            messageColor, message.text));
    }
    auto scene =
        DrawButton(context, canvas, {.value = "restore-scene"}, result.layout.restoreSceneRect,
                   "Restore Scene", {.role = editor_widgets::ActionRole::Primary},
                   desc.interactionEnabled && desc.restoreSceneAvailable, desc.scale);
    auto all = DrawButton(context, canvas, {.value = "restore-all"}, result.layout.restoreAllRect,
                          "Restore All", {}, desc.interactionEnabled && desc.restoreAllAvailable,
                          desc.scale);
    if (scene.IsErr()) {
        return Result<WorkspaceEmptySurfaceResult>::Err(std::move(scene).TakeError());
    }
    if (all.IsErr()) {
        return Result<WorkspaceEmptySurfaceResult>::Err(std::move(all).TakeError());
    }
    if (scene.Unwrap()) {
        result.action = WorkspaceEmptyAction::RestoreScene;
    } else if (all.Unwrap()) {
        result.action = WorkspaceEmptyAction::RestoreAll;
    }
    DUCT_TRY(clip.End());
    auto ended = scope.End();
    if (ended.IsErr()) {
        return Result<WorkspaceEmptySurfaceResult>::Err(std::move(ended).TakeError());
    }
    return Result<WorkspaceEmptySurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
