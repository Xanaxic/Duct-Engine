#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

constexpr float kEditorShellPrimaryDividerX = 167.0F;
constexpr float kEditorShellPrimaryContentX = 177.0F;
constexpr float kFontLabel = 12.0F;
constexpr float kFontAnnotation = 11.0F;
constexpr float kCommandButtonRounding = 1.5F;

[[nodiscard]] auto ToRect(const dgui::DguiRect& rect) noexcept -> Rect {
    return {.x = rect.min.x,
            .y = rect.min.y,
            .width = rect.max.x - rect.min.x,
            .height = rect.max.y - rect.min.y};
}

[[nodiscard]] auto ToMin(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto ToMax(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::DguiRect {
    return {.min = ToMin(rect), .max = ToMax(rect)};
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto PackSrgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                            std::uint8_t alpha = 255) noexcept -> dgui::DguiColor {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto SnapTextPosition(dgui::DguiVec2 position, float framebufferScale) noexcept
    -> dgui::DguiVec2 {
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return position;
}

[[nodiscard]] auto MeasureText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                               std::string_view text, float fontSize, float uiScale)
    -> Result<dgui::DguiVec2> {
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F) {
        return Result<dgui::DguiVec2>::Err(ErrorCode::InvalidData,
                                           "Editor global toolbar requires valid fonts",
                                           ErrorSubsystem::Editor);
    }
    return canvas.MeasureText(font, fontSize * uiScale, text);
}

[[nodiscard]] auto DrawText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                            dgui::DguiVec2 position, std::string_view text, dgui::DguiColor color,
                            float fontSize, float uiScale) -> Result<void> {
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor global toolbar requires valid fonts",
                                 ErrorSubsystem::Editor);
    }
    return canvas.AddText(font, fontSize * uiScale,
                          SnapTextPosition(position, canvas.FramebufferScale()), color, text);
}

[[nodiscard]] auto DrawLabel(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                             const Rect& rect, std::string_view text, dgui::DguiColor color,
                             float fontSize, float uiScale, float leftInset = 10.0F)
    -> Result<void> {
    auto textSize = MeasureText(canvas, font, text, fontSize, uiScale);
    if (textSize.IsErr()) {
        return Result<void>::Err(std::move(textSize).TakeError());
    }
    return DrawText(canvas, font,
                    {.x = rect.x + leftInset * uiScale,
                     .y = rect.y + (rect.height - textSize.Unwrap().y) * 0.5F},
                    text, color, fontSize, uiScale);
}

[[nodiscard]] auto DrawAtlasIcon(dgui::DguiCanvas& canvas, const dgui::DguiContext& context,
                                 ui_theme::EditorIconRole role, const Rect& rect,
                                 dgui::DguiColor tint) -> Result<void> {
    const auto* ui = context.Ui();
    if (ui == nullptr || ui->icons == nullptr || !ui->icons->IsInitialized()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor global toolbar requires the icon registry",
                                 ErrorSubsystem::Editor);
    }
    auto icon = ui->icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(std::move(icon).TakeError());
    }
    const auto iconDesc = icon.Unwrap();
    return canvas.AddImage(
        iconDesc.texture, ToMin(rect), ToMax(rect),
        {.u0 = iconDesc.uv.u0, .v0 = iconDesc.uv.v0, .u1 = iconDesc.uv.u1, .v1 = iconDesc.uv.v1},
        tint);
}

[[nodiscard]] auto DrawToolbarSeparator(dgui::DguiCanvas& canvas, float x, const Rect& toolbar,
                                        dgui::DguiColor baseColor) -> Result<void> {
    return editor_widgets::DrawDuctCompactDivider(
        canvas, {.orientation = editor_widgets::DuctCompactDividerOrientation::Vertical,
                 .position = x,
                 .start = toolbar.y + 8.0F,
                 .end = toolbar.y + toolbar.height - 8.0F,
                 .baseColor = baseColor});
}

[[nodiscard]] auto DrawCommandButtonSurface(dgui::DguiCanvas& canvas, const Rect& button,
                                            bool hovered, bool pressed,
                                            const EditorGlobalToolbarStyle& style) -> Result<void> {
    if (pressed) {
        return canvas.AddRectFilled(ToMin(button), ToMax(button), style.inset,
                                    kCommandButtonRounding);
    }
    if (hovered) {
        return canvas.AddRectFilled(ToMin(button), ToMax(button), style.raisedHover,
                                    kCommandButtonRounding);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDesc(const EditorGlobalToolbarDesc& desc) -> Result<void> {
    if (!std::isfinite(desc.rect.min.x) || !std::isfinite(desc.rect.min.y) ||
        !std::isfinite(desc.rect.max.x) || !std::isfinite(desc.rect.max.y) ||
        desc.rect.max.x <= desc.rect.min.x || desc.rect.max.y <= desc.rect.min.y ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !desc.fonts.label.handle.IsValid() || !std::isfinite(desc.fonts.label.sizePx) ||
        desc.fonts.label.sizePx <= 0.0F || !desc.fonts.annotation.handle.IsValid() ||
        !std::isfinite(desc.fonts.annotation.sizePx) || desc.fonts.annotation.sizePx <= 0.0F ||
        static_cast<std::uint8_t>(desc.model.activePage) >
            static_cast<std::uint8_t>(EditorWorkspacePage::Profiler) ||
        static_cast<std::uint8_t>(desc.model.buildConfiguration) >
            static_cast<std::uint8_t>(EditorBuildConfiguration::Release) ||
        static_cast<std::uint8_t>(desc.model.uiScaleChoice) >
            static_cast<std::uint8_t>(EditorUiScaleChoice::Percent150)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor global toolbar requires valid geometry, scale, and fonts",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto DrawEditorGlobalToolbar(dgui::DguiFrame& frame, dgui::DguiCanvas& canvas,
                             const EditorGlobalToolbarDesc& desc)
    -> Result<EditorGlobalToolbarResult> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(valid).TakeError());
    }

    EditorGlobalToolbarResult result{};
    EditorGlobalToolbarModel model = desc.model;
    const Rect toolbar = ToRect(desc.rect);
    auto toolbarFill = canvas.AddRectFilled(ToMin(toolbar), ToMax(toolbar), desc.style.background);
    if (toolbarFill.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(toolbarFill).TakeError());
    }
    const auto& context = frame.Context();
    const auto scaled = [uiScale = desc.uiScale](float value) noexcept { return value * uiScale; };
    const float buttonSize = scaled(28.0F);
    const float fileIconSize = scaled(15.0F);
    const float historyIconSize = scaled(16.0F);
    const float buttonGap = scaled(2.0F);
    const float groupGap = scaled(9.0F);
    const dgui::DguiColor actionIconRest = PackSrgb(154, 158, 157);
    const dgui::DguiColor actionIconActive = PackSrgb(218, 220, 216);
    float leftX = toolbar.x + scaled(8.0F);
    const float buttonY = toolbar.y + (toolbar.height - buttonSize) * 0.5F;

    const std::array fileRoles{ui_theme::EditorIconRole::EditorNew,
                               ui_theme::EditorIconRole::EditorOpen,
                               ui_theme::EditorIconRole::EditorSave};
    constexpr std::array fileCommands{EditorGlobalCommand::NewDocument,
                                      EditorGlobalCommand::OpenDocument,
                                      EditorGlobalCommand::SaveDocument};
    constexpr std::array<std::string_view, 3> kFileButtonIds{"editor.global_toolbar.file.new",
                                                             "editor.global_toolbar.file.open",
                                                             "editor.global_toolbar.file.save"};
    for (std::size_t index = 0; index < fileRoles.size(); ++index) {
        const bool available = index != 2U || model.saveDocumentAvailable;
        const Rect button{leftX, buttonY, buttonSize, buttonSize};
        auto interaction = canvas.HitTarget({.id = {.value = kFileButtonIds[index]},
                                             .rect = ToDguiRect(button),
                                             .disabled = !desc.interactionEnabled || !available});
        if (interaction.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(interaction).TakeError());
        }
        const bool hovered = interaction.Unwrap().hovered;
        auto surface = DrawCommandButtonSurface(canvas, button, hovered,
                                                interaction.Unwrap().active, desc.style);
        if (surface.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(surface).TakeError());
        }
        const Rect icon{button.x + (button.width - fileIconSize) * 0.5F,
                        button.y + (button.height - fileIconSize) * 0.5F, fileIconSize,
                        fileIconSize};
        const auto iconTint = available ? (hovered ? actionIconActive : actionIconRest)
                                        : WithAlpha(actionIconRest, 96);
        auto drawn = DrawAtlasIcon(canvas, context, fileRoles[index], icon, iconTint);
        if (drawn.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(drawn).TakeError());
        }
        if (interaction.Unwrap().pressed) {
            result.intents.emplace_back(EditorGlobalCommandIntent{fileCommands[index]});
        }
        leftX += buttonSize + buttonGap;
    }

    leftX += groupGap - buttonGap;
    auto fileSeparator =
        DrawToolbarSeparator(canvas, leftX - scaled(4.5F), toolbar, desc.style.background);
    if (fileSeparator.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(fileSeparator).TakeError());
    }
    const std::array historyRoles{ui_theme::EditorIconRole::EditorUndo,
                                  ui_theme::EditorIconRole::EditorRedo};
    constexpr std::array historyCommands{EditorGlobalCommand::Undo, EditorGlobalCommand::Redo};
    constexpr std::array<std::string_view, 2> kHistoryButtonIds{
        "editor.global_toolbar.history.undo", "editor.global_toolbar.history.redo"};
    for (std::size_t index = 0; index < historyRoles.size(); ++index) {
        const bool available = index == 0U ? model.undoAvailable : model.redoAvailable;
        const Rect button{leftX, buttonY, buttonSize, buttonSize};
        auto interaction = canvas.HitTarget({.id = {.value = kHistoryButtonIds[index]},
                                             .rect = ToDguiRect(button),
                                             .disabled = !desc.interactionEnabled || !available});
        if (interaction.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(interaction).TakeError());
        }
        const bool hovered = interaction.Unwrap().hovered;
        auto surface = DrawCommandButtonSurface(canvas, button, hovered,
                                                interaction.Unwrap().active, desc.style);
        if (surface.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(surface).TakeError());
        }
        const Rect icon{button.x + (button.width - historyIconSize) * 0.5F,
                        button.y + (button.height - historyIconSize) * 0.5F, historyIconSize,
                        historyIconSize};
        const auto iconTint = available ? (hovered ? actionIconActive : actionIconRest)
                                        : WithAlpha(actionIconRest, 96);
        auto drawn = DrawAtlasIcon(canvas, context, historyRoles[index], icon, iconTint);
        if (drawn.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(drawn).TakeError());
        }
        if (interaction.Unwrap().pressed) {
            result.intents.emplace_back(EditorGlobalCommandIntent{historyCommands[index]});
        }
        leftX += buttonSize + buttonGap;
    }
    leftX = (leftX - buttonGap) + groupGap;
    auto shellSeparator = DrawToolbarSeparator(canvas, scaled(kEditorShellPrimaryDividerX), toolbar,
                                               desc.style.background);
    if (shellSeparator.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(shellSeparator).TakeError());
    }

    struct WorkspaceTab {
        std::string_view label;
        ui_theme::EditorIconRole iconRole;
        EditorWorkspacePage page;
    };
    constexpr std::array workspaceTabs{
        WorkspaceTab{"Scene", ui_theme::EditorIconRole::EditorScene, EditorWorkspacePage::Scene},
        WorkspaceTab{"Materials", ui_theme::EditorIconRole::EditorMaterials,
                     EditorWorkspacePage::Materials},
        WorkspaceTab{"Animation", ui_theme::EditorIconRole::EditorAnimation,
                     EditorWorkspacePage::Animation},
        WorkspaceTab{"Profiler", ui_theme::EditorIconRole::EditorProfiler,
                     EditorWorkspacePage::Profiler}};
    constexpr std::array<std::string_view, 4> kWorkspaceTabIds{
        "editor.global_toolbar.workspace.scene", "editor.global_toolbar.workspace.materials",
        "editor.global_toolbar.workspace.animation", "editor.global_toolbar.workspace.profiler"};
    const float tabGap = scaled(4.0F);
    const float workspaceTabWidth = scaled(108.0F);
    const float workspaceTabRounding = scaled(1.5F);
    float tabX = scaled(kEditorShellPrimaryContentX);
    const float tabY = toolbar.y + scaled(3.0F);
    const float tabHeight = scaled(28.0F);
    for (std::size_t index = 0; index < workspaceTabs.size(); ++index) {
        const auto& tab = workspaceTabs[index];
        const Rect tabRect{tabX, tabY, workspaceTabWidth, tabHeight};
        auto interaction = canvas.HitTarget({.id = {.value = kWorkspaceTabIds[index]},
                                             .rect = ToDguiRect(tabRect),
                                             .disabled = !desc.interactionEnabled});
        if (interaction.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(interaction).TakeError());
        }
        if (interaction.Unwrap().pressed) {
            model.activePage = tab.page;
            result.intents.emplace_back(EditorSelectWorkspacePageIntent{tab.page});
        }
        const bool hovered = interaction.Unwrap().hovered;
        const bool pressed = interaction.Unwrap().active;
        const bool active = model.activePage == tab.page;
        const float pressedOffset = pressed ? scaled(1.0F) : 0.0F;
        const auto surfaceState = pressed
                                      ? editor_widgets::DuctRaisedSurfaceState::Pressed
                                      : (hovered ? editor_widgets::DuctRaisedSurfaceState::Hovered
                                                 : editor_widgets::DuctRaisedSurfaceState::Rest);
        auto raised = editor_widgets::DrawDuctRaisedSurface(
            canvas, {.rect = ToDguiRect(tabRect),
                     .baseColor = active ? PackSrgb(35, 25, 18) : PackSrgb(42, 42, 41),
                     .tintColor = active ? PackSrgb(244, 112, 24, 14) : 0,
                     .rounding = workspaceTabRounding,
                     .state = surfaceState});
        if (raised.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(raised).TakeError());
        }
        const dgui::DguiColor tabText =
            active ? desc.style.accent : (hovered ? desc.style.text : desc.style.secondary);
        const float iconSize = scaled(21.0F);
        const float iconGap = scaled(6.0F);
        auto textSize = MeasureText(canvas, desc.fonts.label, tab.label, kFontLabel, desc.uiScale);
        if (textSize.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(textSize).TakeError());
        }
        const float contentWidth = iconSize + iconGap + textSize.Unwrap().x;
        const float contentX = tabRect.x + (tabRect.width - contentWidth) * 0.5F;
        const Rect iconRect{contentX,
                            tabRect.y + (tabRect.height - iconSize) * 0.5F + pressedOffset,
                            iconSize, iconSize};
        auto icon =
            DrawAtlasIcon(canvas, context, tab.iconRole, iconRect,
                          (active || hovered) ? PackSrgb(242, 242, 238) : PackSrgb(206, 206, 202));
        if (icon.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(icon).TakeError());
        }
        auto label = DrawText(
            canvas, desc.fonts.label,
            {.x = contentX + iconSize + iconGap,
             .y = tabRect.y + (tabRect.height - textSize.Unwrap().y) * 0.5F + pressedOffset},
            tab.label, tabText, kFontLabel, desc.uiScale);
        if (label.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(label).TakeError());
        }
        if (active) {
            const float bottomAccentY = toolbar.y + toolbar.height - scaled(2.0F);
            auto accent = canvas.AddLine({tabRect.x, bottomAccentY},
                                         {tabRect.x + tabRect.width, bottomAccentY},
                                         desc.style.accent, scaled(2.0F));
            if (accent.IsErr()) {
                return Result<EditorGlobalToolbarResult>::Err(std::move(accent).TakeError());
            }
        }
        tabX += workspaceTabWidth + tabGap;
    }

    const float debugSeparatorX = tabX + scaled(5.0F);
    auto debugSeparator =
        DrawToolbarSeparator(canvas, debugSeparatorX, toolbar, desc.style.background);
    if (debugSeparator.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugSeparator).TakeError());
    }
    constexpr std::array<std::string_view, 3> kDebugConfigurations{"Debug", "Development",
                                                                   "Release"};
    const Rect debugRun{debugSeparatorX + scaled(9.0F), toolbar.y + scaled(4.0F), scaled(28.0F),
                        scaled(28.0F)};
    auto debugRunInteraction = canvas.HitTarget({.id = {.value = "editor.global_toolbar.debug.run"},
                                                 .rect = ToDguiRect(debugRun),
                                                 .disabled = !desc.interactionEnabled});
    if (debugRunInteraction.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugRunInteraction).TakeError());
    }
    const bool debugRunHovered = debugRunInteraction.Unwrap().hovered;
    const bool debugRunPressed = debugRunInteraction.Unwrap().active;
    const float debugRunPressedOffset = debugRunPressed ? 1.0F : 0.0F;
    if (model.debugSessionActive) {
        auto activeFill = canvas.AddRectFilled(ToMin(debugRun), ToMax(debugRun),
                                               PackSrgb(42, 24, 25), kCommandButtonRounding);
        if (activeFill.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(activeFill).TakeError());
        }
        auto activeBorder = canvas.AddRect(ToMin(debugRun), ToMax(debugRun), PackSrgb(108, 48, 52),
                                           kCommandButtonRounding);
        if (activeBorder.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(activeBorder).TakeError());
        }
    }
    auto debugRunSurface =
        DrawCommandButtonSurface(canvas, debugRun, debugRunHovered, debugRunPressed, desc.style);
    if (debugRunSurface.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugRunSurface).TakeError());
    }
    if (debugRunInteraction.Unwrap().pressed) {
        model.debugSessionActive = !model.debugSessionActive;
        result.intents.emplace_back(EditorToggleDebugSessionIntent{});
    }
    const auto debugRole = model.debugSessionActive ? ui_theme::EditorIconRole::EditorStop
                                                    : ui_theme::EditorIconRole::EditorRun;
    auto debugIcon =
        DrawAtlasIcon(canvas, context, debugRole,
                      {debugRun.x + scaled(4.0F), debugRun.y + scaled(4.0F) + debugRunPressedOffset,
                       scaled(20.0F), scaled(20.0F)},
                      model.debugSessionActive ? desc.style.error : 0xFFFFFFFFU);
    if (debugIcon.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugIcon).TakeError());
    }

    const Rect debugTarget{debugRun.x + debugRun.width + scaled(4.0F), toolbar.y + scaled(5.0F),
                           scaled(112.0F), scaled(26.0F)};
    auto debugTargetInteraction =
        canvas.HitTarget({.id = {.value = "editor.global_toolbar.debug.configuration"},
                          .rect = ToDguiRect(debugTarget),
                          .disabled = !desc.interactionEnabled});
    if (debugTargetInteraction.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(
            std::move(debugTargetInteraction).TakeError());
    }
    const bool debugHovered = debugTargetInteraction.Unwrap().hovered;
    const bool debugPressed = debugTargetInteraction.Unwrap().active;
    const float debugPressedOffset = debugPressed ? 1.0F : 0.0F;
    auto debugTargetFill =
        canvas.AddRectFilled(ToMin(debugTarget), ToMax(debugTarget), desc.style.inset, 1.5F);
    if (debugTargetFill.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugTargetFill).TakeError());
    }
    auto debugTargetBorder = canvas.AddRect(ToMin(debugTarget), ToMax(debugTarget),
                                            WithAlpha(desc.style.border, 170), 1.5F);
    if (debugTargetBorder.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugTargetBorder).TakeError());
    }
    auto debugTargetSurface =
        DrawCommandButtonSurface(canvas, debugTarget, debugHovered, debugPressed, desc.style);
    if (debugTargetSurface.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugTargetSurface).TakeError());
    }
    if (debugTargetInteraction.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(context, "editor-global-toolbar-debug-popup");
        if (opened.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(opened).TakeError());
        }
    }
    const auto configurationIndex = static_cast<std::size_t>(model.buildConfiguration);
    auto debugLabel = DrawLabel(canvas, desc.fonts.label,
                                {debugTarget.x + scaled(8.0F), debugTarget.y + debugPressedOffset,
                                 scaled(78.0F), debugTarget.height},
                                kDebugConfigurations[configurationIndex], desc.style.text,
                                kFontLabel, desc.uiScale, 0.0F);
    if (debugLabel.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugLabel).TakeError());
    }
    auto debugChevron = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
                                      {debugTarget.x + debugTarget.width - scaled(18.0F),
                                       debugTarget.y + scaled(7.0F) + debugPressedOffset,
                                       scaled(12.0F), scaled(12.0F)},
                                      desc.style.secondary);
    if (debugChevron.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugChevron).TakeError());
    }
    auto debugPopupPosition = dgui::SetNextWindowPosition(
        context, {debugTarget.x, debugTarget.y + debugTarget.height + 4.0F});
    if (debugPopupPosition.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugPopupPosition).TakeError());
    }
    auto debugPopupSize = dgui::SetNextWindowSize(context, {196.0F, 94.0F});
    if (debugPopupSize.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugPopupSize).TakeError());
    }
    auto debugPopupStyle =
        dgui::DguiStyleScope::Begin(context, {.preset = dgui::DguiStylePreset::Popup,
                                              .padding = {5.0F, 5.0F},
                                              .firstColor = desc.style.inset,
                                              .secondColor = desc.style.border,
                                              .popupRounding = 2.0F});
    if (debugPopupStyle.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugPopupStyle).TakeError());
    }
    auto activeDebugPopupStyle = std::move(debugPopupStyle).Unwrap();
    auto debugPopup = dgui::DguiPopupScope::Begin(
        context, {.stableId = "editor-global-toolbar-debug-popup", .noMove = true});
    if (debugPopup.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugPopup).TakeError());
    }
    auto activeDebugPopup = std::move(debugPopup).Unwrap();
    if (activeDebugPopup.IsVisible()) {
        const auto popupOrigin = canvas.CursorScreenPosition();
        constexpr std::array<std::string_view, 3> kDebugRowIds{
            "editor.global_toolbar.debug.configuration.debug",
            "editor.global_toolbar.debug.configuration.development",
            "editor.global_toolbar.debug.configuration.release"};
        for (std::size_t index = 0; index < kDebugConfigurations.size(); ++index) {
            const Rect row{popupOrigin.x, popupOrigin.y + static_cast<float>(index) * 28.0F, 184.0F,
                           27.0F};
            const auto candidate = static_cast<EditorBuildConfiguration>(index);
            const bool selected = model.buildConfiguration == candidate;
            auto interaction = canvas.HitTarget({.id = {.value = kDebugRowIds[index]},
                                                 .rect = ToDguiRect(row),
                                                 .disabled = !desc.interactionEnabled});
            if (interaction.IsErr()) {
                return Result<EditorGlobalToolbarResult>::Err(std::move(interaction).TakeError());
            }
            const bool hovered = interaction.Unwrap().hovered;
            if (selected) {
                auto fill =
                    canvas.AddRectFilled(ToMin(row), ToMax(row), desc.style.surfaceSelected, 1.5F);
                if (fill.IsErr()) {
                    return Result<EditorGlobalToolbarResult>::Err(std::move(fill).TakeError());
                }
                auto accent = canvas.AddRectFilled(ToMin(row), {row.x + 2.0F, row.y + row.height},
                                                   desc.style.accent, 2.0F);
                if (accent.IsErr()) {
                    return Result<EditorGlobalToolbarResult>::Err(std::move(accent).TakeError());
                }
            } else if (hovered) {
                auto fill =
                    canvas.AddRectFilled(ToMin(row), ToMax(row), desc.style.raisedHover, 1.5F);
                if (fill.IsErr()) {
                    return Result<EditorGlobalToolbarResult>::Err(std::move(fill).TakeError());
                }
            }
            if (interaction.Unwrap().pressed) {
                model.buildConfiguration = candidate;
                result.intents.emplace_back(EditorSelectBuildConfigurationIntent{candidate});
                auto closed = dgui::CloseCurrentPopup(context);
                if (closed.IsErr()) {
                    return Result<EditorGlobalToolbarResult>::Err(std::move(closed).TakeError());
                }
            }
            auto label = DrawLabel(canvas, desc.fonts.annotation, row, kDebugConfigurations[index],
                                   selected ? desc.style.accent
                                            : (hovered ? desc.style.text : desc.style.secondary),
                                   kFontAnnotation, desc.uiScale, 12.0F);
            if (label.IsErr()) {
                return Result<EditorGlobalToolbarResult>::Err(std::move(label).TakeError());
            }
        }
        auto ended = activeDebugPopup.End();
        if (ended.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(ended).TakeError());
        }
    }
    auto debugStyleEnded = activeDebugPopupStyle.End();
    if (debugStyleEnded.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(debugStyleEnded).TakeError());
    }

    if (model.debugSessionActive) {
        const float statusX = debugTarget.x + debugTarget.width + 12.0F;
        auto dot = canvas.AddCircleFilled({statusX + 3.0F, toolbar.y + toolbar.height * 0.5F}, 3.0F,
                                          desc.style.success);
        if (dot.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(dot).TakeError());
        }
        auto label = DrawLabel(canvas, desc.fonts.annotation,
                               {statusX + scaled(11.0F), toolbar.y, scaled(84.0F), toolbar.height},
                               "RUNNING", desc.style.success, kFontAnnotation, desc.uiScale, 0.0F);
        if (label.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(label).TakeError());
        }
    }

    const Rect settingsButton{toolbar.x + toolbar.width - scaled(36.0F), toolbar.y + scaled(4.0F),
                              scaled(28.0F), scaled(28.0F)};
    auto settingsInteraction = canvas.HitTarget({.id = {.value = "editor.global_toolbar.settings"},
                                                 .rect = ToDguiRect(settingsButton),
                                                 .disabled = !desc.interactionEnabled});
    if (settingsInteraction.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(settingsInteraction).TakeError());
    }
    const bool settingsHovered = settingsInteraction.Unwrap().hovered;
    const bool settingsPressed = settingsInteraction.Unwrap().active;
    const float settingsPressedOffset = settingsPressed ? 1.0F : 0.0F;
    auto settingsSurface = DrawCommandButtonSurface(canvas, settingsButton, settingsHovered,
                                                    settingsPressed, desc.style);
    if (settingsSurface.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(settingsSurface).TakeError());
    }
    if (settingsInteraction.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(context, "editor-global-toolbar-scale-popup");
        if (opened.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(opened).TakeError());
        }
    }
    auto settingsIcon = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorSettings,
                                      {settingsButton.x + scaled(4.0F),
                                       settingsButton.y + scaled(4.0F) + settingsPressedOffset,
                                       scaled(20.0F), scaled(20.0F)},
                                      settingsHovered ? desc.style.text : desc.style.secondary);
    if (settingsIcon.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(settingsIcon).TakeError());
    }
    constexpr std::array<std::string_view, 4> kScaleLabels{"UI Scale  Auto", "UI Scale  100%",
                                                           "UI Scale  125%", "UI Scale  150%"};
    auto scalePopupPosition = dgui::SetNextWindowPosition(
        context, {settingsButton.x + settingsButton.width - scaled(196.0F),
                  settingsButton.y + settingsButton.height + scaled(4.0F)});
    if (scalePopupPosition.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(scalePopupPosition).TakeError());
    }
    auto scalePopupSize = dgui::SetNextWindowSize(context, {scaled(196.0F), scaled(122.0F)});
    if (scalePopupSize.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(scalePopupSize).TakeError());
    }
    auto scalePopupStyle =
        dgui::DguiStyleScope::Begin(context, {.preset = dgui::DguiStylePreset::Popup,
                                              .padding = {scaled(5.0F), scaled(5.0F)},
                                              .firstColor = desc.style.inset,
                                              .secondColor = desc.style.border,
                                              .popupRounding = scaled(2.0F)});
    if (scalePopupStyle.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(scalePopupStyle).TakeError());
    }
    auto activeScalePopupStyle = std::move(scalePopupStyle).Unwrap();
    auto scalePopup = dgui::DguiPopupScope::Begin(
        context, {.stableId = "editor-global-toolbar-scale-popup", .noMove = true});
    if (scalePopup.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(scalePopup).TakeError());
    }
    auto activeScalePopup = std::move(scalePopup).Unwrap();
    if (activeScalePopup.IsVisible()) {
        const auto popupOrigin = canvas.CursorScreenPosition();
        constexpr std::array<std::string_view, 4> kScaleRowIds{
            "editor.global_toolbar.scale.auto", "editor.global_toolbar.scale.100",
            "editor.global_toolbar.scale.125", "editor.global_toolbar.scale.150"};
        for (std::size_t index = 0; index < kScaleLabels.size(); ++index) {
            const Rect row{popupOrigin.x, popupOrigin.y + static_cast<float>(index) * scaled(28.0F),
                           scaled(184.0F), scaled(27.0F)};
            const auto candidate = static_cast<EditorUiScaleChoice>(index);
            const bool selected = model.uiScaleChoice == candidate;
            auto interaction = canvas.HitTarget({.id = {.value = kScaleRowIds[index]},
                                                 .rect = ToDguiRect(row),
                                                 .disabled = !desc.interactionEnabled});
            if (interaction.IsErr()) {
                return Result<EditorGlobalToolbarResult>::Err(std::move(interaction).TakeError());
            }
            const bool hovered = interaction.Unwrap().hovered;
            if (selected) {
                auto fill = canvas.AddRectFilled(ToMin(row), ToMax(row), desc.style.surfaceSelected,
                                                 scaled(1.5F));
                if (fill.IsErr()) {
                    return Result<EditorGlobalToolbarResult>::Err(std::move(fill).TakeError());
                }
                auto accent =
                    canvas.AddRectFilled(ToMin(row), {row.x + scaled(2.0F), row.y + row.height},
                                         desc.style.accent, scaled(2.0F));
                if (accent.IsErr()) {
                    return Result<EditorGlobalToolbarResult>::Err(std::move(accent).TakeError());
                }
            } else if (hovered) {
                auto fill = canvas.AddRectFilled(ToMin(row), ToMax(row), desc.style.raisedHover,
                                                 scaled(1.5F));
                if (fill.IsErr()) {
                    return Result<EditorGlobalToolbarResult>::Err(std::move(fill).TakeError());
                }
            }
            if (interaction.Unwrap().pressed) {
                model.uiScaleChoice = candidate;
                result.intents.emplace_back(EditorSelectUiScaleIntent{candidate});
                auto closed = dgui::CloseCurrentPopup(context);
                if (closed.IsErr()) {
                    return Result<EditorGlobalToolbarResult>::Err(std::move(closed).TakeError());
                }
            }
            auto label = DrawLabel(canvas, desc.fonts.annotation, row, kScaleLabels[index],
                                   selected ? desc.style.accent
                                            : (hovered ? desc.style.text : desc.style.secondary),
                                   kFontAnnotation, desc.uiScale, 12.0F);
            if (label.IsErr()) {
                return Result<EditorGlobalToolbarResult>::Err(std::move(label).TakeError());
            }
        }
        auto ended = activeScalePopup.End();
        if (ended.IsErr()) {
            return Result<EditorGlobalToolbarResult>::Err(std::move(ended).TakeError());
        }
    }
    auto scaleStyleEnded = activeScalePopupStyle.End();
    if (scaleStyleEnded.IsErr()) {
        return Result<EditorGlobalToolbarResult>::Err(std::move(scaleStyleEnded).TakeError());
    }
    return Result<EditorGlobalToolbarResult>::Ok(std::move(result));
}

} // namespace duct::editor
