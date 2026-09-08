#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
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

constexpr float kFontLabel = 12.0F;
constexpr float kFontBody = 11.0F;
constexpr float kCommandButtonRounding = 1.5F;

[[nodiscard]] auto ToRect(const dgui::Rect& rect) noexcept -> Rect {
    return {.x = rect.min.x,
            .y = rect.min.y,
            .width = rect.max.x - rect.min.x,
            .height = rect.max.y - rect.min.y};
}

[[nodiscard]] auto ToMin(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto ToMax(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::Rect {
    return {.min = ToMin(rect), .max = ToMax(rect)};
}

[[nodiscard]] auto MeasureText(dgui::Canvas& canvas, const ui_theme::UiFontBinding& font,
                               std::string_view text, float fontSize, float uiScale)
    -> Result<dgui::Vec2> {
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F) {
        return Result<dgui::Vec2>::Err(ErrorCode::InvalidData,
                                           "Editor global toolbar requires valid fonts",
                                           ErrorSubsystem::Editor);
    }
    return canvas.MeasureText(font, fontSize * uiScale, text);
}

[[nodiscard]] auto DrawText(dgui::Canvas& canvas, const ui_theme::UiFontBinding& font,
                            dgui::Vec2 position, std::string_view text, dgui::Color color,
                            float fontSize, float uiScale) -> Result<void> {
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor global toolbar requires valid fonts",
                                 ErrorSubsystem::Editor);
    }
    return canvas.AddText(font, fontSize * uiScale, position, color, text);
}

[[nodiscard]] auto DrawLabel(dgui::Canvas& canvas, const ui_theme::UiFontBinding& font,
                             const Rect& rect, std::string_view text, dgui::Color color,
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

[[nodiscard]] auto DrawAtlasIcon(dgui::Canvas& canvas, const dgui::Context& context,
                                 ui_theme::EditorIconRole role, const Rect& rect,
                                 dgui::Color tint) -> Result<void> {
    DUCT_TRY(context.ValidateIconRole(role));
    return canvas.AddIcon(role, ToMin(rect), ToMax(rect), tint);
}

[[nodiscard]] auto DrawToolbarSeparator(dgui::Canvas& canvas, float x, const Rect& toolbar,
                                        dgui::Color baseColor) -> Result<void> {
    return editor_widgets::DrawCompactDivider(
        canvas, {.orientation = editor_widgets::CompactDividerOrientation::Vertical,
                 .position = x,
                 .start = toolbar.y + 8.0F,
                 .end = toolbar.y + toolbar.height - 8.0F,
                 .baseColor = baseColor});
}

[[nodiscard]] auto DrawCommandButtonSurface(dgui::Canvas& canvas, const Rect& button,
                                            bool hovered, bool pressed,
                                            const GlobalToolbarStyle& style) -> Result<void> {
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

[[nodiscard]] auto ValidateDesc(const GlobalToolbarDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) || !std::isfinite(desc.uiScale.Value()) ||
        desc.uiScale.Value() <= 0.0F || !desc.fonts.label.handle.IsValid() ||
        !std::isfinite(desc.fonts.label.sizePx) || desc.fonts.label.sizePx <= 0.0F ||
        !desc.fonts.body.handle.IsValid() || !std::isfinite(desc.fonts.body.sizePx) ||
        desc.fonts.body.sizePx <= 0.0F ||
        static_cast<std::uint8_t>(desc.model.activePage) >
            static_cast<std::uint8_t>(WorkspacePage::Profiler) ||
        static_cast<std::uint8_t>(desc.model.buildConfiguration) >
            static_cast<std::uint8_t>(BuildConfiguration::Release) ||
        static_cast<std::uint8_t>(desc.model.uiScale) >
            static_cast<std::uint8_t>(ui_runtime::UiUserScale::Percent150) ||
        !std::isfinite(desc.shellAnchors.primaryDividerX) ||
        !std::isfinite(desc.shellAnchors.primaryContentX) ||
        desc.shellAnchors.primaryDividerX < desc.rect.min.x ||
        desc.shellAnchors.primaryContentX < desc.shellAnchors.primaryDividerX ||
        desc.shellAnchors.primaryContentX > desc.rect.max.x) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor global toolbar requires valid geometry, scale, and fonts",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto DrawGlobalToolbar(dgui::Frame& frame, dgui::Canvas& canvas,
                             const GlobalToolbarDesc& desc)
    -> Result<GlobalToolbarResult> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(valid).TakeError());
    }

    GlobalToolbarResult result{};
    GlobalToolbarModel model = desc.model;
    const float scale = desc.uiScale.Value();
    const auto& context = frame.Context();
    const Rect toolbar = ToRect(desc.rect);
    auto toolbarChrome =
        editor_widgets::Toolbar(context, canvas,
                                    {.id = {.value = "editor.global_toolbar.chrome"},
                                     .rect = desc.rect,
                                     .kind = editor_widgets::ToolbarKind::Global,
                                     .scale = desc.uiScale});
    if (toolbarChrome.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(toolbarChrome).TakeError());
    }
    const auto scaled = [scale](float value) noexcept { return value * scale; };
    const float buttonSize = scaled(28.0F);
    const float buttonGap = scaled(2.0F);
    const float groupGap = scaled(9.0F);
    float leftX = toolbar.x + scaled(8.0F);
    const float buttonY = toolbar.y + (toolbar.height - buttonSize) * 0.5F;

    const std::array fileRoles{ui_theme::EditorIconRole::EditorNew,
                               ui_theme::EditorIconRole::EditorOpen,
                               ui_theme::EditorIconRole::EditorSave};
    constexpr std::array fileCommands{GlobalCommand::NewDocument,
                                      GlobalCommand::OpenDocument,
                                      GlobalCommand::SaveDocument};
    constexpr std::array<std::string_view, 3> kFileButtonIds{"editor.global_toolbar.file.new",
                                                             "editor.global_toolbar.file.open",
                                                             "editor.global_toolbar.file.save"};
    for (std::size_t index = 0; index < fileRoles.size(); ++index) {
        const bool available = index != 2U || model.saveDocumentAvailable;
        const Rect button{leftX, buttonY, buttonSize, buttonSize};
        auto item = editor_widgets::ToolbarItem(
            context, canvas,
            {.id = {.value = kFileButtonIds[index]},
             .rect = ToDguiRect(button),
             .kind = editor_widgets::ToolbarItemKind::GlobalFileCommand,
             .iconRole = fileRoles[index],
             .disabled = !desc.interactionEnabled || !available,
             .scale = desc.uiScale});
        if (item.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(item).TakeError());
        }
        if (item.Unwrap().clicked) {
            result.intents.emplace_back(GlobalCommandIntent{fileCommands[index]});
        }
        leftX += buttonSize + buttonGap;
    }

    leftX += groupGap - buttonGap;
    auto fileSeparator =
        DrawToolbarSeparator(canvas, leftX - scaled(4.5F), toolbar, desc.style.background);
    if (fileSeparator.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(fileSeparator).TakeError());
    }
    const std::array historyRoles{ui_theme::EditorIconRole::EditorUndo,
                                  ui_theme::EditorIconRole::EditorRedo};
    constexpr std::array historyCommands{GlobalCommand::Undo, GlobalCommand::Redo};
    constexpr std::array<std::string_view, 2> kHistoryButtonIds{
        "editor.global_toolbar.history.undo", "editor.global_toolbar.history.redo"};
    for (std::size_t index = 0; index < historyRoles.size(); ++index) {
        const bool available = index == 0U ? model.undoAvailable : model.redoAvailable;
        const Rect button{leftX, buttonY, buttonSize, buttonSize};
        auto item = editor_widgets::ToolbarItem(
            context, canvas,
            {.id = {.value = kHistoryButtonIds[index]},
             .rect = ToDguiRect(button),
             .kind = editor_widgets::ToolbarItemKind::GlobalHistoryCommand,
             .iconRole = historyRoles[index],
             .disabled = !desc.interactionEnabled || !available,
             .scale = desc.uiScale});
        if (item.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(item).TakeError());
        }
        if (item.Unwrap().clicked) {
            result.intents.emplace_back(GlobalCommandIntent{historyCommands[index]});
        }
        leftX += buttonSize + buttonGap;
    }
    leftX = (leftX - buttonGap) + groupGap;
    auto shellSeparator = DrawToolbarSeparator(canvas, desc.shellAnchors.primaryDividerX, toolbar,
                                               desc.style.background);
    if (shellSeparator.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(shellSeparator).TakeError());
    }

    struct WorkspaceTab {
        std::string_view label;
        ui_theme::EditorIconRole iconRole;
        WorkspacePage page;
    };
    constexpr std::array workspaceTabs{
        WorkspaceTab{"Scene", ui_theme::EditorIconRole::EditorScene, WorkspacePage::Scene},
        WorkspaceTab{"Materials", ui_theme::EditorIconRole::EditorMaterials,
                     WorkspacePage::Materials},
        WorkspaceTab{"Animation", ui_theme::EditorIconRole::EditorAnimation,
                     WorkspacePage::Animation},
        WorkspaceTab{"Profiler", ui_theme::EditorIconRole::EditorProfiler,
                     WorkspacePage::Profiler}};
    constexpr std::array<std::string_view, 4> kWorkspaceTabIds{
        "editor.global_toolbar.workspace.scene", "editor.global_toolbar.workspace.materials",
        "editor.global_toolbar.workspace.animation", "editor.global_toolbar.workspace.profiler"};
    const float tabGap = scaled(4.0F);
    const float workspaceTabWidth = scaled(108.0F);
    const float workspaceTabRounding = scaled(1.5F);
    float tabX = desc.shellAnchors.primaryContentX;
    const float tabY = toolbar.y + scaled(3.0F);
    const float tabHeight = scaled(28.0F);
    for (std::size_t index = 0; index < workspaceTabs.size(); ++index) {
        const auto& tab = workspaceTabs[index];
        const Rect tabRect{tabX, tabY, workspaceTabWidth, tabHeight};
        auto interaction = canvas.HitTarget({.id = {.value = kWorkspaceTabIds[index]},
                                             .rect = ToDguiRect(tabRect),
                                             .disabled = !desc.interactionEnabled});
        if (interaction.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(interaction).TakeError());
        }
        if (interaction.Unwrap().pressed) {
            model.activePage = tab.page;
            result.intents.emplace_back(SelectWorkspacePageIntent{tab.page});
        }
        const bool hovered = interaction.Unwrap().hovered;
        const bool pressed = interaction.Unwrap().active;
        const bool active = model.activePage == tab.page;
        const float pressedOffset = pressed ? scaled(1.0F) : 0.0F;
        const auto surfaceState = pressed
                                      ? editor_widgets::RaisedSurfaceState::Pressed
                                      : (hovered ? editor_widgets::RaisedSurfaceState::Hovered
                                                 : editor_widgets::RaisedSurfaceState::Rest);
        auto raised = editor_widgets::DrawRaisedSurface(
            canvas, {.rect = ToDguiRect(tabRect),
                     .baseColor = desc.style.raised,
                     .tintColor = active ? dgui::WithAlpha(desc.style.accent, 14) : 0,
                     .rounding = workspaceTabRounding,
                     .state = surfaceState});
        if (raised.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(raised).TakeError());
        }
        const dgui::Color tabText =
            active ? desc.style.accent : (hovered ? desc.style.text : desc.style.secondary);
        const float iconSize = scaled(21.0F);
        const float iconGap = scaled(6.0F);
        auto textSize = MeasureText(canvas, desc.fonts.label, tab.label, kFontLabel, scale);
        if (textSize.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(textSize).TakeError());
        }
        const float contentWidth = iconSize + iconGap + textSize.Unwrap().x;
        const float contentX = tabRect.x + (tabRect.width - contentWidth) * 0.5F;
        const Rect iconRect{contentX,
                            tabRect.y + (tabRect.height - iconSize) * 0.5F + pressedOffset,
                            iconSize, iconSize};
        auto icon = DrawAtlasIcon(canvas, context, tab.iconRole, iconRect,
                                  (active || hovered) ? desc.style.text : desc.style.secondary);
        if (icon.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(icon).TakeError());
        }
        auto label = DrawText(
            canvas, desc.fonts.label,
            {.x = contentX + iconSize + iconGap,
             .y = tabRect.y + (tabRect.height - textSize.Unwrap().y) * 0.5F + pressedOffset},
            tab.label, tabText, kFontLabel, scale);
        if (label.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(label).TakeError());
        }
        if (active) {
            const float bottomAccentY = toolbar.y + toolbar.height - scaled(2.0F);
            auto accent = canvas.AddLine({tabRect.x, bottomAccentY},
                                         {tabRect.x + tabRect.width, bottomAccentY},
                                         desc.style.accent, scaled(2.0F));
            if (accent.IsErr()) {
                return Result<GlobalToolbarResult>::Err(std::move(accent).TakeError());
            }
        }
        tabX += workspaceTabWidth + tabGap;
    }

    const float debugSeparatorX = tabX + scaled(5.0F);
    auto debugSeparator =
        DrawToolbarSeparator(canvas, debugSeparatorX, toolbar, desc.style.background);
    if (debugSeparator.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugSeparator).TakeError());
    }
    constexpr std::array<std::string_view, 3> kDebugConfigurations{"Debug", "Development",
                                                                   "Release"};
    const Rect debugRun{debugSeparatorX + scaled(9.0F), toolbar.y + scaled(4.0F), scaled(28.0F),
                        scaled(28.0F)};
    auto debugRunItem = editor_widgets::ToolbarItem(
        context, canvas,
        {.id = {.value = "editor.global_toolbar.debug.run"},
         .rect = ToDguiRect(debugRun),
         .kind = editor_widgets::ToolbarItemKind::GlobalDebugSession,
         .iconRole = model.debugSessionActive ? ui_theme::EditorIconRole::EditorStop
                                              : ui_theme::EditorIconRole::EditorRun,
         .selected = model.debugSessionActive,
         .disabled = !desc.interactionEnabled,
         .scale = desc.uiScale});
    if (debugRunItem.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugRunItem).TakeError());
    }
    if (debugRunItem.Unwrap().clicked) {
        model.debugSessionActive = !model.debugSessionActive;
        result.intents.emplace_back(ToggleDebugSessionIntent{});
    }

    const Rect debugTarget{debugRun.x + debugRun.width + scaled(4.0F), toolbar.y + scaled(5.0F),
                           scaled(112.0F), scaled(26.0F)};
    auto debugTargetInteraction =
        canvas.HitTarget({.id = {.value = "editor.global_toolbar.debug.configuration"},
                          .rect = ToDguiRect(debugTarget),
                          .disabled = !desc.interactionEnabled});
    if (debugTargetInteraction.IsErr()) {
        return Result<GlobalToolbarResult>::Err(
            std::move(debugTargetInteraction).TakeError());
    }
    const bool debugHovered = debugTargetInteraction.Unwrap().hovered;
    const bool debugPressed = debugTargetInteraction.Unwrap().active;
    const float debugPressedOffset = debugPressed ? 1.0F : 0.0F;
    auto debugTargetFill =
        canvas.AddRectFilled(ToMin(debugTarget), ToMax(debugTarget), desc.style.inset, 1.5F);
    if (debugTargetFill.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugTargetFill).TakeError());
    }
    auto debugTargetBorder = canvas.AddRect(ToMin(debugTarget), ToMax(debugTarget),
                                            dgui::WithAlpha(desc.style.border, 170), 1.5F);
    if (debugTargetBorder.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugTargetBorder).TakeError());
    }
    auto debugTargetSurface =
        DrawCommandButtonSurface(canvas, debugTarget, debugHovered, debugPressed, desc.style);
    if (debugTargetSurface.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugTargetSurface).TakeError());
    }
    if (debugTargetInteraction.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(context, "editor-global-toolbar-debug-popup");
        if (opened.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(opened).TakeError());
        }
    }
    const auto configurationIndex = static_cast<std::size_t>(model.buildConfiguration);
    auto debugLabel = DrawLabel(canvas, desc.fonts.label,
                                {debugTarget.x + scaled(8.0F), debugTarget.y + debugPressedOffset,
                                 scaled(78.0F), debugTarget.height},
                                kDebugConfigurations[configurationIndex], desc.style.text,
                                kFontLabel, scale, 0.0F);
    if (debugLabel.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugLabel).TakeError());
    }
    auto debugChevron = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorChevronDown,
                                      {debugTarget.x + debugTarget.width - scaled(18.0F),
                                       debugTarget.y + scaled(7.0F) + debugPressedOffset,
                                       scaled(12.0F), scaled(12.0F)},
                                      desc.style.secondary);
    if (debugChevron.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugChevron).TakeError());
    }
    auto debugPopupPosition = dgui::SetNextWindowPosition(
        context, {debugTarget.x, debugTarget.y + debugTarget.height + 4.0F});
    if (debugPopupPosition.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugPopupPosition).TakeError());
    }
    auto debugPopupSize = dgui::SetNextWindowSize(context, {196.0F, 94.0F});
    if (debugPopupSize.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugPopupSize).TakeError());
    }
    auto debugPopupStyle =
        dgui::StyleScope::Begin(context, {.preset = dgui::StylePreset::Popup,
                                              .padding = {5.0F, 5.0F},
                                              .firstColor = desc.style.inset,
                                              .secondColor = desc.style.border,
                                              .popupRounding = 2.0F});
    if (debugPopupStyle.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugPopupStyle).TakeError());
    }
    auto activeDebugPopupStyle = std::move(debugPopupStyle).Unwrap();
    auto debugPopup = dgui::PopupScope::Begin(
        context, {.stableId = "editor-global-toolbar-debug-popup", .noMove = true});
    if (debugPopup.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugPopup).TakeError());
    }
    auto activeDebugPopup = std::move(debugPopup).Unwrap();
    if (activeDebugPopup.IsVisible()) {
        DUCT_TRY_ASSIGN(auto popupCanvas, dgui::Canvas::Create(frame));
        const auto popupOrigin = popupCanvas.CursorScreenPosition();
        constexpr std::array<std::string_view, 3> kDebugRowIds{
            "editor.global_toolbar.debug.configuration.debug",
            "editor.global_toolbar.debug.configuration.development",
            "editor.global_toolbar.debug.configuration.release"};
        for (std::size_t index = 0; index < kDebugConfigurations.size(); ++index) {
            const Rect row{popupOrigin.x, popupOrigin.y + static_cast<float>(index) * 28.0F, 184.0F,
                           27.0F};
            const auto candidate = static_cast<BuildConfiguration>(index);
            const bool selected = model.buildConfiguration == candidate;
            auto interaction = popupCanvas.HitTarget({.id = {.value = kDebugRowIds[index]},
                                                      .rect = ToDguiRect(row),
                                                      .disabled = !desc.interactionEnabled});
            if (interaction.IsErr()) {
                return Result<GlobalToolbarResult>::Err(std::move(interaction).TakeError());
            }
            const bool hovered = interaction.Unwrap().hovered;
            if (selected) {
                auto fill = popupCanvas.AddRectFilled(ToMin(row), ToMax(row),
                                                      desc.style.surfaceSelected, 1.5F);
                if (fill.IsErr()) {
                    return Result<GlobalToolbarResult>::Err(std::move(fill).TakeError());
                }
                auto accent = popupCanvas.AddRectFilled(
                    ToMin(row), {row.x + 2.0F, row.y + row.height}, desc.style.accent, 2.0F);
                if (accent.IsErr()) {
                    return Result<GlobalToolbarResult>::Err(std::move(accent).TakeError());
                }
            } else if (hovered) {
                auto fill =
                    popupCanvas.AddRectFilled(ToMin(row), ToMax(row), desc.style.raisedHover, 1.5F);
                if (fill.IsErr()) {
                    return Result<GlobalToolbarResult>::Err(std::move(fill).TakeError());
                }
            }
            if (interaction.Unwrap().pressed) {
                model.buildConfiguration = candidate;
                result.intents.emplace_back(SelectBuildConfigurationIntent{candidate});
                auto closed = dgui::CloseCurrentPopup(context);
                if (closed.IsErr()) {
                    return Result<GlobalToolbarResult>::Err(std::move(closed).TakeError());
                }
            }
            auto label = DrawLabel(popupCanvas, desc.fonts.body, row, kDebugConfigurations[index],
                                   selected ? desc.style.accent
                                            : (hovered ? desc.style.text : desc.style.secondary),
                                   kFontBody, scale, 12.0F);
            if (label.IsErr()) {
                return Result<GlobalToolbarResult>::Err(std::move(label).TakeError());
            }
        }
        auto ended = activeDebugPopup.End();
        if (ended.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(ended).TakeError());
        }
    }
    auto debugStyleEnded = activeDebugPopupStyle.End();
    if (debugStyleEnded.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(debugStyleEnded).TakeError());
    }

    if (model.debugSessionActive) {
        const float statusX = debugTarget.x + debugTarget.width + 12.0F;
        auto dot = canvas.AddCircleFilled({statusX + 3.0F, toolbar.y + toolbar.height * 0.5F}, 3.0F,
                                          desc.style.success);
        if (dot.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(dot).TakeError());
        }
        auto label = DrawLabel(canvas, desc.fonts.body,
                               {statusX + scaled(11.0F), toolbar.y, scaled(84.0F), toolbar.height},
                               "RUNNING", desc.style.success, kFontBody, scale, 0.0F);
        if (label.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(label).TakeError());
        }
    }

    const Rect settingsButton{toolbar.x + toolbar.width - scaled(36.0F), toolbar.y + scaled(4.0F),
                              scaled(28.0F), scaled(28.0F)};
    auto settingsInteraction = canvas.HitTarget({.id = {.value = "editor.global_toolbar.settings"},
                                                 .rect = ToDguiRect(settingsButton),
                                                 .disabled = !desc.interactionEnabled});
    if (settingsInteraction.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(settingsInteraction).TakeError());
    }
    const bool settingsHovered = settingsInteraction.Unwrap().hovered;
    const bool settingsPressed = settingsInteraction.Unwrap().active;
    const float settingsPressedOffset = settingsPressed ? 1.0F : 0.0F;
    auto settingsSurface = DrawCommandButtonSurface(canvas, settingsButton, settingsHovered,
                                                    settingsPressed, desc.style);
    if (settingsSurface.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(settingsSurface).TakeError());
    }
    if (settingsInteraction.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(context, "editor-global-toolbar-scale-popup");
        if (opened.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(opened).TakeError());
        }
    }
    auto settingsIcon = DrawAtlasIcon(canvas, context, ui_theme::EditorIconRole::EditorSettings,
                                      {settingsButton.x + scaled(4.0F),
                                       settingsButton.y + scaled(4.0F) + settingsPressedOffset,
                                       scaled(20.0F), scaled(20.0F)},
                                      settingsHovered ? desc.style.text : desc.style.secondary);
    if (settingsIcon.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(settingsIcon).TakeError());
    }
    constexpr std::array<std::string_view, 3> kScaleLabels{"UI Scale  100%", "UI Scale  125%",
                                                           "UI Scale  150%"};
    constexpr float kScalePopupWidth = 196.0F;
    constexpr float kScalePopupPadding = 5.0F;
    constexpr float kScaleRowPitch = 28.0F;
    constexpr float kScaleRowHeight = 27.0F;
    constexpr float kScalePopupHeight =
        kScalePopupPadding * 2.0F + kScaleRowPitch * static_cast<float>(kScaleLabels.size());
    auto scalePopupPosition = dgui::SetNextWindowPosition(
        context, {settingsButton.x + settingsButton.width - scaled(kScalePopupWidth),
                  settingsButton.y + settingsButton.height + scaled(4.0F)});
    if (scalePopupPosition.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(scalePopupPosition).TakeError());
    }
    auto scalePopupSize =
        dgui::SetNextWindowSize(context, {scaled(kScalePopupWidth), scaled(kScalePopupHeight)});
    if (scalePopupSize.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(scalePopupSize).TakeError());
    }
    auto scalePopupStyle = dgui::StyleScope::Begin(
        context, {.preset = dgui::StylePreset::Popup,
                  .padding = {scaled(kScalePopupPadding), scaled(kScalePopupPadding)},
                  .firstColor = desc.style.inset,
                  .secondColor = desc.style.border,
                  .popupRounding = scaled(2.0F)});
    if (scalePopupStyle.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(scalePopupStyle).TakeError());
    }
    auto activeScalePopupStyle = std::move(scalePopupStyle).Unwrap();
    auto scalePopup = dgui::PopupScope::Begin(
        context, {.stableId = "editor-global-toolbar-scale-popup", .noMove = true});
    if (scalePopup.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(scalePopup).TakeError());
    }
    auto activeScalePopup = std::move(scalePopup).Unwrap();
    if (activeScalePopup.IsVisible()) {
        DUCT_TRY_ASSIGN(auto popupCanvas, dgui::Canvas::Create(frame));
        const auto popupOrigin = popupCanvas.CursorScreenPosition();
        constexpr std::array<std::string_view, 3> kScaleRowIds{"editor.global_toolbar.scale.100",
                                                               "editor.global_toolbar.scale.125",
                                                               "editor.global_toolbar.scale.150"};
        for (std::size_t index = 0; index < kScaleLabels.size(); ++index) {
            const Rect row{popupOrigin.x,
                           popupOrigin.y + static_cast<float>(index) * scaled(kScaleRowPitch),
                           scaled(184.0F), scaled(kScaleRowHeight)};
            const auto candidate = static_cast<ui_runtime::UiUserScale>(index);
            const bool selected = model.uiScale == candidate;
            auto interaction = popupCanvas.HitTarget({.id = {.value = kScaleRowIds[index]},
                                                      .rect = ToDguiRect(row),
                                                      .disabled = !desc.interactionEnabled});
            if (interaction.IsErr()) {
                return Result<GlobalToolbarResult>::Err(std::move(interaction).TakeError());
            }
            const bool hovered = interaction.Unwrap().hovered;
            if (selected) {
                auto fill = popupCanvas.AddRectFilled(ToMin(row), ToMax(row),
                                                      desc.style.surfaceSelected, scaled(1.5F));
                if (fill.IsErr()) {
                    return Result<GlobalToolbarResult>::Err(std::move(fill).TakeError());
                }
                auto accent = popupCanvas.AddRectFilled(ToMin(row),
                                                        {row.x + scaled(2.0F), row.y + row.height},
                                                        desc.style.accent, scaled(2.0F));
                if (accent.IsErr()) {
                    return Result<GlobalToolbarResult>::Err(std::move(accent).TakeError());
                }
            } else if (hovered) {
                auto fill = popupCanvas.AddRectFilled(ToMin(row), ToMax(row),
                                                      desc.style.raisedHover, scaled(1.5F));
                if (fill.IsErr()) {
                    return Result<GlobalToolbarResult>::Err(std::move(fill).TakeError());
                }
            }
            if (interaction.Unwrap().pressed) {
                model.uiScale = candidate;
                result.intents.emplace_back(SelectUiScaleIntent{candidate});
                auto closed = dgui::CloseCurrentPopup(context);
                if (closed.IsErr()) {
                    return Result<GlobalToolbarResult>::Err(std::move(closed).TakeError());
                }
            }
            auto label = DrawLabel(popupCanvas, desc.fonts.body, row, kScaleLabels[index],
                                   selected ? desc.style.accent
                                            : (hovered ? desc.style.text : desc.style.secondary),
                                   kFontBody, scale, 12.0F);
            if (label.IsErr()) {
                return Result<GlobalToolbarResult>::Err(std::move(label).TakeError());
            }
        }
        auto ended = activeScalePopup.End();
        if (ended.IsErr()) {
            return Result<GlobalToolbarResult>::Err(std::move(ended).TakeError());
        }
    }
    auto scaleStyleEnded = activeScalePopupStyle.End();
    if (scaleStyleEnded.IsErr()) {
        return Result<GlobalToolbarResult>::Err(std::move(scaleStyleEnded).TakeError());
    }
    return Result<GlobalToolbarResult>::Ok(std::move(result));
}

} // namespace duct::editor
