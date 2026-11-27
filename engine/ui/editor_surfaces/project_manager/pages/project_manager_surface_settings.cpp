#include "engine/ui/editor_surfaces/project_manager/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_button.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::project_manager {

[[nodiscard]] auto DrawSettingsModal(const DrawContext& context, const dgui::Vec2& origin,
                                     const dgui::Vec2& canvasSize, SurfaceState& state,
                                     SurfaceResult& surfaceResult) -> Result<void> {
    DUCT_TRY_ASSIGN(auto layoutUnscaled,
                    ResolveSettingsModalLayout(canvasSize.x / context.uiScale.Value(),
                                               canvasSize.y / context.uiScale.Value()));
    const auto layout = ScaleLayout(layoutUnscaled, context.uiScale);
    const dgui::Vec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    DUCT_TRY(SetCanvasWindowPlacement(context, modalPos,
                                      dgui::Vec2{layout.modal.width, layout.modal.height}));
    {
        DUCT_TRY_ASSIGN(
            auto modalStyle,
            dgui::StyleScope::Begin(*context.dgui, dgui::StyleScopeDesc{
                                                       .preset = dgui::StylePreset::ModalPopup,
                                                       .padding = dgui::Vec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   }));
        (void)modalStyle;
        if (state.settingsOpen) {
            DUCT_TRY(OpenPopup(context, kSettingsModalId));
        }
        DUCT_TRY_ASSIGN(auto modalScope, dgui::PopupScope::BeginModal(
                                             *context.dgui, dgui::PopupDesc{
                                                                .stableId = kSettingsModalId,
                                                                .noCollapse = true,
                                                                .autoResize = false,
                                                                .applyDefaultModalStyle = false,
                                                            }));
        if (modalScope.IsVisible()) {
            DUCT_TRY_ASSIGN(const DrawContext modalContext, BindCurrentWindow(context));

            const dgui::Vec2 min = modalContext.canvas.WindowPosition();
            const dgui::Vec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
            const dgui::Vec2 headerMax{max.x, min.y + layout.header.height};
            const dgui::Vec2 footerMin{min.x, max.y - layout.footer.height};

            DUCT_TRY_ASSIGN(auto modalShell,
                            DrawStructuredModalShell(modalContext, "pm.settings.close_header",
                                                     "Settings", min, max, headerMax, footerMin,
                                                     -1.0F));
            DUCT_TRY_ASSIGN(auto escape, EscapePressed(context));
            if (modalShell.closeClicked || escape.pressed) {
                state.settingsOpen = false;
                DUCT_TRY(CloseCurrentPopup(context));
            }

            const dgui::Vec2 contentMin{min.x, headerMax.y};
            DUCT_TRY(SetCanvasCursor(context, contentMin));
            {
                DUCT_TRY_ASSIGN(
                    auto childStyle,
                    dgui::StyleScope::Begin(*context.dgui,
                                            dgui::StyleScopeDesc{
                                                .preset = dgui::StylePreset::ChildList,
                                                .padding = dgui::Vec2{0.0F, 0.0F},
                                                .firstColor = context.colors.modal,
                                                .secondColor = context.colors.modalSidebar,
                                                .thirdColor = context.colors.modalAccent,
                                                .fourthColor = context.colors.modalAccentHover,
                                            }));
                (void)childStyle;
                DUCT_TRY_ASSIGN(auto childScope,
                                dgui::ChildScope::Begin(
                                    *context.dgui, dgui::ChildDesc{
                                                       .stableId = "pm.settings.content",
                                                       .size = dgui::Vec2{layout.content.width,
                                                                          layout.content.height},
                                                       .border = false,
                                                   }));
                if (childScope.IsVisible()) {
                    DUCT_TRY_ASSIGN(const DrawContext childContext,
                                    BindCurrentWindow(modalContext));

                    const dgui::Vec2 childOrigin = childContext.canvas.WindowPosition();
                    const float rowLeft = childOrigin.x + layout.contentPadding;
                    const float rowRight = childOrigin.x + layout.content.width -
                                           layout.contentPadding - Scaled(context, 10.0F);
                    const float controlLeft = rowRight - layout.controlWidth;
                    float y = childOrigin.y + Scaled(context, 18.0F);

                    const float sectionHeight = Scaled(context, 34.0F);
                    const float sectionGap = Scaled(context, 14.0F);
                    const float controlInsetY = Scaled(context, 3.0F);
                    const auto drawSettingsRow =
                        [&](std::string_view label) -> Result<std::pair<dgui::Vec2, dgui::Vec2>> {
                        const dgui::Vec2 rowMin{rowLeft, y};
                        const dgui::Vec2 rowMax{rowRight, y + layout.rowHeight};
                        DUCT_TRY(
                            DrawSettingsRowLabel(childContext, label, rowMin, rowMax, controlLeft));
                        return Result<std::pair<dgui::Vec2, dgui::Vec2>>::Ok(
                            {dgui::Vec2{controlLeft, y + controlInsetY},
                             dgui::Vec2{rowRight, y + layout.rowHeight - controlInsetY}});
                    };

                    constexpr std::array<const char*, 3> kLanguages{"System Default", "English",
                                                                    "Chinese (Simplified)"};
                    constexpr std::array<const char*, 3> kDisplayScales{"100%", "125%", "150%"};
                    constexpr std::array<const char*, 2> kStartupBehaviors{"Show Project Manager",
                                                                           "Open Last Project"};
                    constexpr std::array<const char*, 2> kUpdateChannels{"Stable", "Preview"};

                    DUCT_TRY(DrawSettingsSectionHeader(childContext, "General",
                                                       dgui::Vec2{rowLeft, y}, rowRight - rowLeft));
                    y += sectionHeight;
                    DUCT_TRY_ASSIGN(auto languageRect, drawSettingsRow("Language"));
                    DUCT_TRY(DrawSettingsSelect(childContext, "pm_settings_language", kLanguages,
                                                state.settingsLanguage, languageRect.first,
                                                languageRect.second));
                    y += layout.rowHeight;
                    DUCT_TRY_ASSIGN(auto scaleRect, drawSettingsRow("Display Scale"));
                    int selectedScale = static_cast<int>(state.settingsDisplayScale);
                    DUCT_TRY(DrawSettingsSelect(childContext, "pm_settings_scale", kDisplayScales,
                                                selectedScale, scaleRect.first, scaleRect.second));
                    if (selectedScale != static_cast<int>(state.settingsDisplayScale)) {
                        surfaceResult.intents.emplace_back(SelectUiScale{
                            .scale = static_cast<ui_runtime::UserScale>(selectedScale),
                        });
                    }
                    y += layout.rowHeight + sectionGap;

                    DUCT_TRY(DrawSettingsSectionHeader(childContext, "Projects",
                                                       dgui::Vec2{rowLeft, y}, rowRight - rowLeft));
                    y += sectionHeight;
                    DUCT_TRY_ASSIGN(auto locationRect, drawSettingsRow("Default Project Location"));
                    DUCT_TRY_ASSIGN(auto location, DrawProjectLocationControl(
                                                       childContext, "settings_project_location",
                                                       state.settingsProjectLocation,
                                                       locationRect.first, locationRect.second));
                    AppendBrowseIntent(location, BrowseTarget::DefaultLocation, surfaceResult);
                    y += layout.rowHeight;
                    DUCT_TRY_ASSIGN(auto startupRect, drawSettingsRow("On Launch"));
                    DUCT_TRY(DrawSettingsSelect(childContext, "pm_settings_startup",
                                                kStartupBehaviors, state.settingsStartupBehavior,
                                                startupRect.first, startupRect.second));
                    y += layout.rowHeight + sectionGap;

                    DUCT_TRY(DrawSettingsSectionHeader(childContext, "Updates",
                                                       dgui::Vec2{rowLeft, y}, rowRight - rowLeft));
                    y += sectionHeight;
                    DUCT_TRY_ASSIGN(auto automaticRect, drawSettingsRow("Check Automatically"));
                    DUCT_TRY(DrawSettingsToggle(childContext, "pm.settings.check_automatically",
                                                state.settingsCheckUpdatesAutomatically,
                                                automaticRect.first, automaticRect.second));
                    y += layout.rowHeight;
                    DUCT_TRY_ASSIGN(auto channelRect, drawSettingsRow("Update Channel"));
                    DUCT_TRY(DrawSettingsSelect(childContext, "pm_settings_update_channel",
                                                kUpdateChannels, state.settingsUpdateChannel,
                                                channelRect.first, channelRect.second));
                    y += layout.rowHeight + Scaled(context, 18.0F);
                    DUCT_TRY(SetCanvasCursor(childContext, dgui::Vec2{childOrigin.x, y}));
                    DUCT_TRY(AddCanvasDummy(childContext, dgui::Vec2{1.0F, 1.0F}));
                }
            }

            const dgui::Vec2 closeButtonMax{max.x - Scaled(context, 20.0F),
                                            max.y - Scaled(context, 11.0F)};
            const dgui::Vec2 closeButtonMin{closeButtonMax.x - Scaled(context, 116.0F),
                                            closeButtonMax.y - Scaled(context, 42.0F)};
            DUCT_TRY_ASSIGN(const auto close, editor_widgets::Button(
                                                  *modalContext.dgui, modalContext.canvas,
                                                  {.id = {"pm_settings_close_footer"},
                                                   .rect = {closeButtonMin, closeButtonMax},
                                                   .label = "Close",
                                                   .surface = editor_widgets::ButtonSurface::Raised,
                                                   .scale = modalContext.uiScale}));
            if (close.clicked) {
                state.settingsOpen = false;
                DUCT_TRY(CloseCurrentPopup(context));
            }
        }
    }
    DUCT_TRY_ASSIGN(const bool popupOpen, IsPopupOpen(context, kSettingsModalId));
    if (!popupOpen) {
        state.settingsOpen = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
