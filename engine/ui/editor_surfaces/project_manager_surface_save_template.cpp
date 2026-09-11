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

[[nodiscard]] auto DrawSaveTemplateModal(const DrawContext& context, const dgui::Vec2& origin,
                                         const dgui::Vec2& canvasSize, const ContentView& content,
                                         SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void> {
    auto layoutResult = ResolveSaveTemplateModalLayout(canvasSize.x / context.uiScale.Value(),
                                                       canvasSize.y / context.uiScale.Value());
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = ScaleLayout(layoutResult.Unwrap(), context.uiScale);
    state.saveTemplateSourceProjectIndex = std::clamp(
        state.saveTemplateSourceProjectIndex, 0, static_cast<int>(content.projects.size()) - 1);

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
    if (state.saveTemplateOpen) {
        auto opened = OpenPopup(context, kSaveTemplateModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::PopupScope::BeginModal(*context.dgui, dgui::PopupDesc{
                                                        .stableId = kSaveTemplateModalId,
                                                        .noCollapse = true,
                                                        .autoResize = false,
                                                        .applyDefaultModalStyle = false,
                                                    });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        bool nameMissing = false;
        bool nameInvalid = false;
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
            DrawStructuredModalShell(modalContext, "pm.save_template.close_header",
                                     "Save as Template", min, max, headerMax, footerMin);
        if (modalShell.IsErr()) {
            return Result<void>::Err(std::move(modalShell).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (modalShell.Unwrap().closeClicked || escape.Unwrap().pressed) {
            state.saveTemplateOpen = false;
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
                               .stableId = "pm.save_template.content",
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
                const dgui::Vec2 leftMin{childOrigin.x + layout.contentPadding,
                                         childOrigin.y + layout.contentPadding};
                const dgui::Vec2 rightMin{
                    leftMin.x + layout.leftColumn.width + Scaled(context, 28.0F), leftMin.y};
                const float leftColumnMaxX = leftMin.x + layout.leftColumn.width;
                const float rightColumnMaxX = rightMin.x + layout.rightColumn.width;
                const float dividerX = leftColumnMaxX + Scaled(context, 14.0F);
                DUCT_TRY(childContext.canvas.AddLine(
                    dgui::Vec2{dividerX, leftMin.y},
                    dgui::Vec2{dividerX, footerMin.y - Scaled(context, 20.0F)},
                    context.colors.border));

                const auto projectNames = SelectNames(content.projects);
                DUCT_TRY(Text(childContext.canvas, context.fonts.small, leftMin,
                              context.colors.secondary, "Source Project"));
                const dgui::Vec2 sourceMin{leftMin.x, leftMin.y + Scaled(context, 25.0F)};
                const dgui::Vec2 sourceMax{leftColumnMaxX, sourceMin.y + Scaled(context, 44.0F)};
                auto source =
                    DrawSettingsSelect(childContext, "pm_save_template_source", projectNames,
                                       state.saveTemplateSourceProjectIndex, sourceMin, sourceMax);
                if (source.IsErr()) {
                    result = source;
                }
                const ProjectView& selectedProject =
                    content
                        .projects[static_cast<std::size_t>(state.saveTemplateSourceProjectIndex)];
                DUCT_TRY(ClippedText(
                    childContext.canvas, context.fonts.small,
                    dgui::Vec2{leftMin.x, sourceMax.y + Scaled(context, 9.0F)},
                    context.colors.muted, selectedProject.path, dgui::Vec2{leftMin.x, sourceMax.y},
                    dgui::Vec2{leftColumnMaxX, sourceMax.y + Scaled(context, 28.0F)}));

                const float nameLabelY = leftMin.y + Scaled(context, 108.0F);
                DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                              dgui::Vec2{leftMin.x, nameLabelY}, context.colors.secondary,
                              "Template Name"));
                const dgui::Vec2 nameMin{leftMin.x, nameLabelY + Scaled(context, 25.0F)};
                const dgui::Vec2 nameMax{leftColumnMaxX, nameMin.y + Scaled(context, 44.0F)};
                auto nameInput =
                    DrawNewProjectInput(childContext, "save_template_name", state.saveTemplateName,
                                        sizeof(state.saveTemplateName), nameMin, nameMax);
                if (result.IsOk() && nameInput.IsErr()) {
                    result = Result<void>::Err(std::move(nameInput).TakeError());
                }
                const std::string_view templateName = state.saveTemplateName;
                nameMissing = templateName.empty() || IsBlank(templateName);
                nameInvalid = !nameMissing && HasInvalidProjectNameCharacter(templateName);
                if (nameMissing || nameInvalid) {
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{leftMin.x, nameMax.y + Scaled(context, 7.0F)},
                                  context.colors.error,
                                  nameMissing ? "Enter a template name"
                                              : "Template name contains invalid path characters"));
                }

                const float descriptionLabelY = leftMin.y + Scaled(context, 216.0F);
                DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                              dgui::Vec2{leftMin.x, descriptionLabelY}, context.colors.secondary,
                              "Description"));
                const dgui::Vec2 descriptionMin{leftMin.x,
                                                descriptionLabelY + Scaled(context, 25.0F)};
                const dgui::Vec2 descriptionMax{leftColumnMaxX,
                                                descriptionMin.y + Scaled(context, 96.0F)};
                auto descriptionInput = DrawPreviewMultilineInput(
                    childContext, "save_template_description", state.saveTemplateDescription,
                    sizeof(state.saveTemplateDescription), descriptionMin, descriptionMax);
                if (result.IsOk() && descriptionInput.IsErr()) {
                    result = Result<void>::Err(std::move(descriptionInput).TakeError());
                }

                DUCT_TRY(DrawSettingsSectionHeader(childContext, "Template Contents", rightMin,
                                                   layout.rightColumn.width));
                float toggleY = rightMin.y + Scaled(context, 42.0F);
                const float toggleHeight = Scaled(context, 46.0F);
                const auto recordToggleError = [&result](Result<void>&& toggle) {
                    if (result.IsOk() && toggle.IsErr()) {
                        result = Result<void>::Err(std::move(toggle).TakeError());
                    }
                };
                recordToggleError(DrawTemplateContentToggle(
                    childContext, "pm.save_template.include_content", "Content",
                    state.saveTemplateIncludeContent, false, dgui::Vec2{rightMin.x, toggleY},
                    dgui::Vec2{rightColumnMaxX, toggleY + toggleHeight}));
                toggleY += toggleHeight;
                recordToggleError(DrawTemplateContentToggle(
                    childContext, "pm.save_template.include_config", "Config",
                    state.saveTemplateIncludeConfig, false, dgui::Vec2{rightMin.x, toggleY},
                    dgui::Vec2{rightColumnMaxX, toggleY + toggleHeight}));
                toggleY += toggleHeight;
                recordToggleError(DrawTemplateContentToggle(
                    childContext, "pm.save_template.include_default_scene", "Default Scene",
                    state.saveTemplateIncludeDefaultScene, false, dgui::Vec2{rightMin.x, toggleY},
                    dgui::Vec2{rightColumnMaxX, toggleY + toggleHeight}));
                toggleY += toggleHeight;
                bool manifestIncluded = true;
                recordToggleError(DrawTemplateContentToggle(
                    childContext, "pm.save_template.include_project_manifest", "Project Manifest",
                    manifestIncluded, true, dgui::Vec2{rightMin.x, toggleY},
                    dgui::Vec2{rightColumnMaxX, toggleY + toggleHeight}));

                const float detailsY = toggleY + toggleHeight + Scaled(context, 24.0F);
                DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                              dgui::Vec2{rightMin.x, detailsY}, context.colors.secondary,
                              "Template Type"));
                const dgui::Vec2 typeSize = TextSize(context.fonts.small, "Custom");
                DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                              dgui::Vec2{rightColumnMaxX - typeSize.x, detailsY},
                              context.colors.accent, "Custom"));
                DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                              dgui::Vec2{rightMin.x, detailsY + Scaled(context, 32.0F)},
                              context.colors.secondary, "Compatible Engine"));
                const dgui::Vec2 engineSize =
                    TextSize(context.fonts.small, content.summary.customTemplateEngineText);
                DUCT_TRY(Text(
                    childContext.canvas, context.fonts.small,
                    dgui::Vec2{rightColumnMaxX - engineSize.x, detailsY + Scaled(context, 32.0F)},
                    context.colors.text, content.summary.customTemplateEngineText));
                auto scrollCursor = SetCanvasCursor(
                    childContext,
                    dgui::Vec2{childOrigin.x, childOrigin.y + Scaled(context, 425.0F)});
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

        const float textButtonHorizontalPadding = Scaled(context, 5.0F);
        auto cancelWidthResult =
            ResolveTextButtonWidth(Scaled(context, 88.0F), TextSize(context.fonts.ui, "Cancel").x,
                                   textButtonHorizontalPadding);
        if (cancelWidthResult.IsErr()) {
            return Result<void>::Err(std::move(cancelWidthResult).TakeError());
        }
        auto saveWidthResult = ResolveTextButtonWidth(Scaled(context, 132.0F),
                                                      TextSize(context.fonts.ui, "Save Template").x,
                                                      textButtonHorizontalPadding);
        if (saveWidthResult.IsErr()) {
            return Result<void>::Err(std::move(saveWidthResult).TakeError());
        }

        const dgui::Vec2 saveMax{max.x - Scaled(context, 20.0F), max.y - Scaled(context, 11.0F)};
        const dgui::Vec2 saveMin{saveMax.x - saveWidthResult.Unwrap(),
                                 saveMax.y - Scaled(context, 42.0F)};
        const dgui::Vec2 cancelMax{saveMin.x - Scaled(context, 8.0F), saveMax.y};
        const dgui::Vec2 cancelMin{cancelMax.x - cancelWidthResult.Unwrap(), saveMin.y};
        const std::string footerSummary = std::string("Custom Template  ·  ") +
                                          std::string(content.summary.customTemplateEngineText);
        DUCT_TRY(ClippedText(
            modalContext.canvas, context.fonts.small,
            dgui::Vec2{min.x + Scaled(context, 20.0F), footerMin.y + Scaled(context, 24.0F)},
            context.colors.secondary, footerSummary,
            dgui::Vec2{min.x + Scaled(context, 20.0F), footerMin.y},
            dgui::Vec2{cancelMin.x - Scaled(context, 8.0F), max.y}));

        const bool saveEnabled = !nameMissing && !nameInvalid;
        auto cancel =
            TextAction(modalContext, "pm_save_template_cancel", "Cancel", cancelMin, cancelMax, {});
        auto save = TextAction(modalContext, "pm_save_template_save", "Save Template", saveMin,
                               saveMax, {.role = editor_widgets::ActionRole::Primary}, saveEnabled);
        if (cancel.IsErr() || save.IsErr()) {
            auto& error = cancel.IsErr() ? cancel : save;
            return Result<void>::Err(std::move(error).TakeError());
        }
        const bool cancelClicked = cancel.Unwrap();
        const bool saveClicked = save.Unwrap();
        auto appended = AppendSaveTemplateIntent(saveClicked, content, state, surfaceResult);
        if (appended.IsErr()) {
            return appended;
        }
        if (cancelClicked || saveClicked) {
            state.saveTemplateOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, kSaveTemplateModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        state.saveTemplateOpen = false;
    }
    return result;
}

} // namespace duct::editor::project_manager
