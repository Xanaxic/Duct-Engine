#include "engine/ui/editor_surfaces/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include "engine/core/error/result_macros.h"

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
    auto layoutResult = ResolveSettingsModalLayout(canvasSize.x / context.uiScale.Value(),
                                                   canvasSize.y / context.uiScale.Value());
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = ScaleLayout(layoutResult.Unwrap(), context.uiScale);
    const dgui::Vec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::Vec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::StyleScope::Begin(*context.dgui, dgui::StyleScopeDesc{
                                                   .preset = dgui::StylePreset::ModalPopup,
                                                   .padding = dgui::Vec2{0.0F, 0.0F},
                                                   .firstColor = context.colors.modal,
                                                   .secondColor = context.colors.popupBorder,
                                                   .thirdColor = context.colors.dimOverlay,
                                               });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(std::move(modalStyleResult).TakeError());
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.settingsOpen) {
        auto opened = OpenPopup(context, kSettingsModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::PopupScope::BeginModal(*context.dgui, dgui::PopupDesc{
                                                        .stableId = kSettingsModalId,
                                                        .noCollapse = true,
                                                        .autoResize = false,
                                                        .applyDefaultModalStyle = false,
                                                    });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        auto modalBound = BindCurrentWindow(context);
        if (modalBound.IsErr()) {
            return Result<void>::Err(std::move(modalBound).TakeError());
        }
        const DrawContext modalContext = std::move(modalBound).Unwrap();

        const dgui::Vec2 min = modalContext.canvas.WindowPosition();
        const dgui::Vec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::Vec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::Vec2 footerMin{min.x, max.y - layout.footer.height};

        auto modalShell =
            DrawStructuredModalShell(modalContext, "pm.settings.close_header", "Settings", min, max,
                                     headerMax, footerMin, -1.0F);
        if (modalShell.IsErr()) {
            return Result<void>::Err(std::move(modalShell).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (modalShell.Unwrap().closeClicked || escape.Unwrap().pressed) {
            state.settingsOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }

        const dgui::Vec2 contentMin{min.x, headerMax.y};
        auto cursor = SetCanvasCursor(context, contentMin);
        if (cursor.IsErr()) {
            return cursor;
        }
        auto childStyleResult = dgui::StyleScope::Begin(
            *context.dgui, dgui::StyleScopeDesc{
                               .preset = dgui::StylePreset::ChildList,
                               .padding = dgui::Vec2{0.0F, 0.0F},
                               .firstColor = context.colors.modal,
                               .secondColor = context.colors.modalSidebar,
                               .thirdColor = context.colors.modalAccent,
                               .fourthColor = context.colors.modalAccentHover,
                           });
        if (childStyleResult.IsErr()) {
            return Result<void>::Err(std::move(childStyleResult).TakeError());
        }
        auto childStyle = std::move(childStyleResult).Unwrap();
        auto childScopeResult = dgui::ChildScope::Begin(
            *context.dgui, dgui::ChildDesc{
                               .stableId = "pm.settings.content",
                               .size = dgui::Vec2{layout.content.width, layout.content.height},
                               .border = false,
                           });
        if (childScopeResult.IsErr()) {
            return Result<void>::Err(std::move(childScopeResult).TakeError());
        }
        auto childScope = std::move(childScopeResult).Unwrap();
        if (childScope.IsVisible()) {
            auto childBound = BindCurrentWindow(modalContext);
            if (childBound.IsErr()) {
                result = Result<void>::Err(std::move(childBound).TakeError());
            } else {
                const DrawContext childContext = std::move(childBound).Unwrap();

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

                DUCT_TRY(DrawSettingsSectionHeader(childContext, "General", dgui::Vec2{rowLeft, y},
                                                   rowRight - rowLeft));
                y += sectionHeight;
                DUCT_TRY_ASSIGN(auto languageRect, drawSettingsRow("Language"));
                auto language = DrawSettingsSelect(childContext, "pm_settings_language", kLanguages,
                                                   state.settingsLanguage, languageRect.first,
                                                   languageRect.second);
                if (language.IsErr()) {
                    result = Result<void>::Err(std::move(language).TakeError());
                }
                y += layout.rowHeight;
                DUCT_TRY_ASSIGN(auto scaleRect, drawSettingsRow("Display Scale"));
                int selectedScale = static_cast<int>(state.settingsDisplayScale);
                auto scale = DrawSettingsSelect(childContext, "pm_settings_scale", kDisplayScales,
                                                selectedScale, scaleRect.first, scaleRect.second);
                if (result.IsOk() && scale.IsErr()) {
                    result = Result<void>::Err(std::move(scale).TakeError());
                } else if (scale.IsOk() &&
                           selectedScale != static_cast<int>(state.settingsDisplayScale)) {
                    surfaceResult.intents.emplace_back(SelectUiScale{
                        .scale = static_cast<ui_runtime::UserScale>(selectedScale),
                    });
                }
                y += layout.rowHeight + sectionGap;

                DUCT_TRY(DrawSettingsSectionHeader(childContext, "Projects", dgui::Vec2{rowLeft, y},
                                                   rowRight - rowLeft));
                y += sectionHeight;
                DUCT_TRY_ASSIGN(auto locationRect, drawSettingsRow("Default Project Location"));
                auto location = DrawProjectLocationControl(
                    childContext, "settings_project_location", state.settingsProjectLocation,
                    locationRect.first, locationRect.second);
                if (result.IsOk() && location.IsErr()) {
                    result = Result<void>::Err(std::move(location).TakeError());
                } else if (result.IsOk()) {
                    AppendBrowseIntent(location.Unwrap(), BrowseTarget::DefaultLocation,
                                       surfaceResult);
                }
                y += layout.rowHeight;
                DUCT_TRY_ASSIGN(auto startupRect, drawSettingsRow("On Launch"));
                auto startup = DrawSettingsSelect(childContext, "pm_settings_startup",
                                                  kStartupBehaviors, state.settingsStartupBehavior,
                                                  startupRect.first, startupRect.second);
                if (result.IsOk() && startup.IsErr()) {
                    result = Result<void>::Err(std::move(startup).TakeError());
                }
                y += layout.rowHeight + sectionGap;

                DUCT_TRY(DrawSettingsSectionHeader(childContext, "Updates", dgui::Vec2{rowLeft, y},
                                                   rowRight - rowLeft));
                y += sectionHeight;
                DUCT_TRY_ASSIGN(auto automaticRect, drawSettingsRow("Check Automatically"));
                auto automatic = DrawSettingsToggle(childContext, "pm.settings.check_automatically",
                                                    state.settingsCheckUpdatesAutomatically,
                                                    automaticRect.first, automaticRect.second);
                if (result.IsOk() && automatic.IsErr()) {
                    result = Result<void>::Err(std::move(automatic).TakeError());
                }
                y += layout.rowHeight;
                DUCT_TRY_ASSIGN(auto channelRect, drawSettingsRow("Update Channel"));
                auto channel = DrawSettingsSelect(childContext, "pm_settings_update_channel",
                                                  kUpdateChannels, state.settingsUpdateChannel,
                                                  channelRect.first, channelRect.second);
                if (result.IsOk() && channel.IsErr()) {
                    result = Result<void>::Err(std::move(channel).TakeError());
                }
                y += layout.rowHeight + Scaled(context, 18.0F);
                auto scrollCursor = SetCanvasCursor(childContext, dgui::Vec2{childOrigin.x, y});
                if (scrollCursor.IsErr()) {
                    result = scrollCursor;
                } else {
                    auto dummy = AddCanvasDummy(childContext, dgui::Vec2{1.0F, 1.0F});
                    if (dummy.IsErr()) {
                        result = dummy;
                    }
                }
            }
        }
        CloseDguiScope(childScope, result);
        CloseDguiScope(childStyle, result);

        const dgui::Vec2 closeButtonMax{max.x - Scaled(context, 20.0F),
                                        max.y - Scaled(context, 11.0F)};
        const dgui::Vec2 closeButtonMin{closeButtonMax.x - Scaled(context, 116.0F),
                                        closeButtonMax.y - Scaled(context, 42.0F)};
        auto closeButton = ActionButton(modalContext, "pm_settings_close_footer", "Close",
                                        ui_theme::EditorIconRole::ChromeClose, closeButtonMin,
                                        closeButtonMax, {}, ButtonContentLayout::Centered, false);
        if (result.IsOk() && closeButton.IsErr()) {
            result = Result<void>::Err(std::move(closeButton).TakeError());
        } else if (closeButton.IsOk() && closeButton.Unwrap()) {
            state.settingsOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                result = closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, kSettingsModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        state.settingsOpen = false;
    }
    return result;
}

} // namespace duct::editor::project_manager
