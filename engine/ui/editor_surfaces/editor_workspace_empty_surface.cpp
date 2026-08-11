#include "engine/ui/editor_surfaces/editor_workspace_empty_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsFinite(dgui::DguiVec2 value) noexcept -> bool {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

[[nodiscard]] auto IsValidRect(dgui::DguiRect rect) noexcept -> bool {
    return IsFinite(rect.min) && IsFinite(rect.max) && rect.Width() >= 0.0F &&
           rect.Height() >= 0.0F;
}

[[nodiscard]] auto Contains(dgui::DguiRect rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.y >= rect.min.y && point.x < rect.max.x &&
           point.y < rect.max.y;
}

[[nodiscard]] auto Color(const dgui::DguiContext& context, ui_theme::UiColorRole role) noexcept
    -> dgui::DguiColor {
    return dgui::PackColor(context.Ui()->theme->Current()->colors[static_cast<std::size_t>(role)]);
}

[[nodiscard]] auto Scale(float value, const EditorWorkspaceEmptySurfaceDesc& desc) noexcept
    -> float {
    return value * desc.scale;
}

[[nodiscard]] auto Validate(const EditorWorkspaceEmptySurfaceDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || !IsValidRect(desc.rect) || !IsFinite(desc.input.pointerPosition) ||
        !std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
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

[[nodiscard]] auto DrawButton(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                              dgui::DguiId id, dgui::DguiRect rect, std::string_view label,
                              editor_widgets::DuctActionSemantics semantics, bool enabled)
    -> Result<bool> {
    if (!editor_widgets::IsValid(semantics) ||
        semantics.effect != editor_widgets::DuctActionEffect::Normal ||
        semantics.role == editor_widgets::DuctActionRole::Utility) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "Workspace restore action semantics are invalid",
                                 ErrorSubsystem::Editor);
    }
    if (rect.Width() <= 0.0F || rect.Height() <= 0.0F) {
        return Result<bool>::Ok(false);
    }
    auto interaction =
        canvas.HitTarget(dgui::DguiHitTargetDesc{.id = id, .rect = rect, .disabled = !enabled});
    if (interaction.IsErr()) {
        return Result<bool>::Err(std::move(interaction).TakeError());
    }
    auto fill = canvas.AddRectFilled(rect.min, rect.max,
                                     Color(context, interaction.Unwrap().hovered
                                                        ? ui_theme::UiColorRole::SurfaceControlHover
                                                        : ui_theme::UiColorRole::SurfaceControl),
                                     2.0F);
    if (fill.IsErr()) {
        return Result<bool>::Err(std::move(fill).TakeError());
    }
    const auto& font =
        context.Ui()->theme->Current()->fonts[static_cast<std::size_t>(ui_theme::UiFontRole::Ui)];
    auto measured = canvas.MeasureText(font, label);
    if (measured.IsErr()) {
        return Result<bool>::Err(std::move(measured).TakeError());
    }
    auto text = canvas.AddText(font,
                               {.x = rect.min.x + (rect.Width() - measured.Unwrap().x) * 0.5F,
                                .y = rect.min.y + (rect.Height() - font.sizePx) * 0.5F},
                               Color(context, enabled ? ui_theme::UiColorRole::TextPrimary
                                                      : ui_theme::UiColorRole::TextDisabled),
                               label);
    if (text.IsErr()) {
        return Result<bool>::Err(std::move(text).TakeError());
    }
    return Result<bool>::Ok(enabled && interaction.Unwrap().pressed);
}

} // namespace

auto BuildEditorWorkspaceEmptySurfaceLayout(const EditorWorkspaceEmptySurfaceDesc& desc)
    -> Result<EditorWorkspaceEmptySurfaceLayout> {
    auto valid = Validate(desc);
    if (valid.IsErr()) {
        return Result<EditorWorkspaceEmptySurfaceLayout>::Err(std::move(valid).TakeError());
    }
    const float inset = std::min(Scale(desc.metrics.outerInset, desc),
                                 std::min(desc.rect.Width(), desc.rect.Height()) * 0.5F);
    const dgui::DguiRect drop{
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
    return Result<EditorWorkspaceEmptySurfaceLayout>::Ok({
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

auto DrawEditorWorkspaceEmptySurface(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                     const EditorWorkspaceEmptySurfaceDesc& desc)
    -> Result<EditorWorkspaceEmptySurfaceResult> {
    if (!context.IsActive() || context.Ui() == nullptr || context.Ui()->theme == nullptr ||
        context.Ui()->theme->Current() == nullptr ||
        canvas.Layer() != dgui::DguiCanvasLayer::Window ||
        canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<EditorWorkspaceEmptySurfaceResult>::Err(
            ErrorCode::InvalidState,
            "Empty workspace surface requires a same-frame canvas and theme",
            ErrorSubsystem::Editor);
    }
    auto layoutResult = BuildEditorWorkspaceEmptySurfaceLayout(desc);
    if (layoutResult.IsErr()) {
        return Result<EditorWorkspaceEmptySurfaceResult>::Err(std::move(layoutResult).TakeError());
    }
    EditorWorkspaceEmptySurfaceResult result{.layout = layoutResult.Unwrap()};
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<EditorWorkspaceEmptySurfaceResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    if (desc.rect.Width() <= 0.0F || desc.rect.Height() <= 0.0F) {
        DUCT_TRY(scope.End());
        return Result<EditorWorkspaceEmptySurfaceResult>::Ok(std::move(result));
    }
    DUCT_TRY_ASSIGN(
        auto clip,
        canvas.BeginClipScope({.min = desc.rect.min, .max = desc.rect.max, .intersect = true}));

    if (desc.workspaceDragActive) {
        auto highlight =
            canvas.AddRectFilled(result.layout.dropTargetRect.min, result.layout.dropTargetRect.max,
                                 Color(context, ui_theme::UiColorRole::SurfaceRaised), 3.0F);
        auto border =
            canvas.AddRect(result.layout.dropTargetRect.min, result.layout.dropTargetRect.max,
                           Color(context, ui_theme::UiColorRole::Accent), 3.0F, 2.0F);
        if (highlight.IsErr()) {
            return Result<EditorWorkspaceEmptySurfaceResult>::Err(std::move(highlight).TakeError());
        }
        if (border.IsErr()) {
            return Result<EditorWorkspaceEmptySurfaceResult>::Err(std::move(border).TakeError());
        }
        result.workspaceDropAccepted =
            desc.input.primaryPointerReleased &&
            Contains(result.layout.dropTargetRect, desc.input.pointerPosition);
    }

    const auto& font =
        context.Ui()->theme->Current()->fonts[static_cast<std::size_t>(ui_theme::UiFontRole::Ui)];
    constexpr std::string_view kMessage = "Drop a workspace here or restore one";
    if (result.layout.messageRect.Width() > 0.0F && result.layout.messageRect.Height() > 0.0F) {
        DUCT_TRY_ASSIGN(auto message,
                        canvas.ElideText(font, kMessage, result.layout.messageRect.Width(),
                                         dgui::DguiTextElideMode::End));
        DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, message.text));
        DUCT_TRY(canvas.AddText(
            font,
            {.x = result.layout.messageRect.min.x +
                  std::max(0.0F, (result.layout.messageRect.Width() - measured.x) * 0.5F),
             .y = result.layout.messageRect.min.y +
                  std::max(0.0F, (result.layout.messageRect.Height() - font.sizePx) * 0.5F)},
            Color(context, ui_theme::UiColorRole::TextSecondary), message.text));
    }
    auto scene =
        DrawButton(context, canvas, {.value = "restore-scene"}, result.layout.restoreSceneRect,
                   "Restore Scene", {.role = editor_widgets::DuctActionRole::Primary},
                   desc.interactionEnabled && desc.restoreSceneAvailable);
    auto all = DrawButton(context, canvas, {.value = "restore-all"}, result.layout.restoreAllRect,
                          "Restore All", {}, desc.interactionEnabled && desc.restoreAllAvailable);
    if (scene.IsErr()) {
        return Result<EditorWorkspaceEmptySurfaceResult>::Err(std::move(scene).TakeError());
    }
    if (all.IsErr()) {
        return Result<EditorWorkspaceEmptySurfaceResult>::Err(std::move(all).TakeError());
    }
    if (scene.Unwrap()) {
        result.action = EditorWorkspaceEmptyAction::RestoreScene;
    } else if (all.Unwrap()) {
        result.action = EditorWorkspaceEmptyAction::RestoreAll;
    }
    DUCT_TRY(clip.End());
    auto ended = scope.End();
    if (ended.IsErr()) {
        return Result<EditorWorkspaceEmptySurfaceResult>::Err(std::move(ended).TakeError());
    }
    return Result<EditorWorkspaceEmptySurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor
