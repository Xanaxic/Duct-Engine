#include "engine/ui/editor_surfaces/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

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

namespace duct::editor::detail {

[[nodiscard]] auto
DrawSaveTemplateModal(const DrawContext& context, const dgui::DguiVec2& origin,
                      const dgui::DguiVec2& canvasSize, const ProjectManagerContentView& content,
                      ProjectManagerSurfaceState& state, ProjectManagerSurfaceResult& surfaceResult)
    -> Result<void> {
    auto layoutResult = ResolveProjectManagerSaveTemplateModalLayout(
        canvasSize.x / context.uiScale.Value(), canvasSize.y / context.uiScale.Value());
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = ScaleLayout(layoutResult.Unwrap(), context.uiScale);
    state.saveTemplateSourceProjectIndex = std::clamp(
        state.saveTemplateSourceProjectIndex, 0, static_cast<int>(content.projects.size()) - 1);

    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::ModalPopup,
                                                       .padding = dgui::DguiVec2{0.0F, 0.0F},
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
        dgui::DguiPopupScope::BeginModal(*context.dgui, dgui::DguiPopupDesc{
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
        auto modalBound = BindDrawContextToCurrentWindow(context);
        if (modalBound.IsErr()) {
            return Result<void>::Err(std::move(modalBound).TakeError());
        }
        const DrawContext modalContext = std::move(modalBound).Unwrap();

        const dgui::DguiVec2 min = modalContext.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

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

        const dgui::DguiVec2 contentMin{min.x, headerMax.y};
        auto cursor = SetCanvasCursor(context, contentMin);
        if (cursor.IsErr()) {
            return cursor;
        }
        auto childStyleResult = dgui::DguiStyleScope::Begin(
            *context.dgui, dgui::DguiStyleScopeDesc{
                               .preset = dgui::DguiStylePreset::ChildList,
                               .padding = dgui::DguiVec2{0.0F, 0.0F},
                               .firstColor = context.colors.modal,
                               .secondColor = context.colors.modalSidebar,
                               .thirdColor = context.colors.modalAccent,
                               .fourthColor = context.colors.modalAccentHover,
                           });
        if (childStyleResult.IsErr()) {
            return Result<void>::Err(std::move(childStyleResult).TakeError());
        }
        auto childStyle = std::move(childStyleResult).Unwrap();
        auto childScopeResult = dgui::DguiChildScope::Begin(
            *context.dgui, dgui::DguiChildDesc{
                               .stableId = "pm.save_template.content",
                               .size = dgui::DguiVec2{layout.content.width, layout.content.height},
                               .border = false,
                           });
        if (childScopeResult.IsErr()) {
            return Result<void>::Err(std::move(childScopeResult).TakeError());
        }
        auto childScope = std::move(childScopeResult).Unwrap();
        if (childScope.IsVisible()) {
            auto childBound = BindDrawContextToCurrentWindow(modalContext);
            if (childBound.IsErr()) {
                result = Result<void>::Err(std::move(childBound).TakeError());
            } else {
                const DrawContext childContext = std::move(childBound).Unwrap();

                const dgui::DguiVec2 childOrigin = childContext.canvas.WindowPosition();
                const dgui::DguiVec2 leftMin{childOrigin.x + layout.contentPadding,
                                             childOrigin.y + layout.contentPadding};
                const dgui::DguiVec2 rightMin{
                    leftMin.x + layout.leftColumn.width + Scaled(context, 28.0F), leftMin.y};
                const float leftRight = leftMin.x + layout.leftColumn.width;
                const float rightRight = rightMin.x + layout.rightColumn.width;
                const float dividerX = leftRight + Scaled(context, 14.0F);
                childContext.canvas
                    .AddLine(dgui::DguiVec2{dividerX, leftMin.y},
                             dgui::DguiVec2{dividerX, footerMin.y - Scaled(context, 20.0F)},
                             context.colors.border)
                    .Unwrap();

                const auto projectNames = SelectNames(content.projects);
                Text(childContext.canvas, context.fonts.small, leftMin, context.colors.secondary,
                     "Source Project");
                const dgui::DguiVec2 sourceMin{leftMin.x, leftMin.y + Scaled(context, 25.0F)};
                const dgui::DguiVec2 sourceMax{leftRight, sourceMin.y + Scaled(context, 44.0F)};
                auto source =
                    DrawSettingsSelect(childContext, "pm_save_template_source", projectNames,
                                       state.saveTemplateSourceProjectIndex, sourceMin, sourceMax);
                if (source.IsErr()) {
                    result = source;
                }
                const ProjectManagerProjectView& selectedProject =
                    content
                        .projects[static_cast<std::size_t>(state.saveTemplateSourceProjectIndex)];
                ClippedText(childContext.canvas, context.fonts.small,
                            dgui::DguiVec2{leftMin.x, sourceMax.y + Scaled(context, 9.0F)},
                            context.colors.muted, selectedProject.path,
                            dgui::DguiVec2{leftMin.x, sourceMax.y},
                            dgui::DguiVec2{leftRight, sourceMax.y + Scaled(context, 28.0F)});

                const float nameLabelY = leftMin.y + Scaled(context, 108.0F);
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, nameLabelY}, context.colors.secondary,
                     "Template Name");
                const dgui::DguiVec2 nameMin{leftMin.x, nameLabelY + Scaled(context, 25.0F)};
                const dgui::DguiVec2 nameMax{leftRight, nameMin.y + Scaled(context, 44.0F)};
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
                    Text(childContext.canvas, context.fonts.small,
                         dgui::DguiVec2{leftMin.x, nameMax.y + Scaled(context, 7.0F)},
                         context.colors.error,
                         nameMissing ? "Enter a template name"
                                     : "Template name contains invalid path characters");
                }

                const float descriptionLabelY = leftMin.y + Scaled(context, 216.0F);
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, descriptionLabelY}, context.colors.secondary,
                     "Description");
                const dgui::DguiVec2 descriptionMin{leftMin.x,
                                                    descriptionLabelY + Scaled(context, 25.0F)};
                const dgui::DguiVec2 descriptionMax{leftRight,
                                                    descriptionMin.y + Scaled(context, 96.0F)};
                auto descriptionInput = DrawPreviewMultilineInput(
                    childContext, "save_template_description", state.saveTemplateDescription,
                    sizeof(state.saveTemplateDescription), descriptionMin, descriptionMax);
                if (result.IsOk() && descriptionInput.IsErr()) {
                    result = Result<void>::Err(std::move(descriptionInput).TakeError());
                }

                DrawSettingsSectionHeader(childContext, "Template Contents", rightMin,
                                          layout.rightColumn.width);
                float toggleY = rightMin.y + Scaled(context, 42.0F);
                const float toggleHeight = Scaled(context, 46.0F);
                const auto recordToggleError = [&result](Result<void>&& toggle) {
                    if (result.IsOk() && toggle.IsErr()) {
                        result = Result<void>::Err(std::move(toggle).TakeError());
                    }
                };
                recordToggleError(DrawTemplateContentToggle(
                    childContext, "pm.save_template.include_content", "Content",
                    state.saveTemplateIncludeContent, false, dgui::DguiVec2{rightMin.x, toggleY},
                    dgui::DguiVec2{rightRight, toggleY + toggleHeight}));
                toggleY += toggleHeight;
                recordToggleError(DrawTemplateContentToggle(
                    childContext, "pm.save_template.include_config", "Config",
                    state.saveTemplateIncludeConfig, false, dgui::DguiVec2{rightMin.x, toggleY},
                    dgui::DguiVec2{rightRight, toggleY + toggleHeight}));
                toggleY += toggleHeight;
                recordToggleError(DrawTemplateContentToggle(
                    childContext, "pm.save_template.include_default_scene", "Default Scene",
                    state.saveTemplateIncludeDefaultScene, false,
                    dgui::DguiVec2{rightMin.x, toggleY},
                    dgui::DguiVec2{rightRight, toggleY + toggleHeight}));
                toggleY += toggleHeight;
                bool manifestIncluded = true;
                recordToggleError(DrawTemplateContentToggle(
                    childContext, "pm.save_template.include_project_manifest", "Project Manifest",
                    manifestIncluded, true, dgui::DguiVec2{rightMin.x, toggleY},
                    dgui::DguiVec2{rightRight, toggleY + toggleHeight}));

                const float detailsY = toggleY + toggleHeight + Scaled(context, 24.0F);
                Text(childContext.canvas, context.fonts.small, dgui::DguiVec2{rightMin.x, detailsY},
                     context.colors.secondary, "Template Type");
                const dgui::DguiVec2 typeSize = TextSize(context.fonts.small, "Custom");
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{rightRight - typeSize.x, detailsY}, context.colors.accent,
                     "Custom");
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{rightMin.x, detailsY + Scaled(context, 32.0F)},
                     context.colors.secondary, "Compatible Engine");
                const dgui::DguiVec2 engineSize =
                    TextSize(context.fonts.small, content.summary.customTemplateEngineText);
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{rightRight - engineSize.x, detailsY + Scaled(context, 32.0F)},
                     context.colors.text, content.summary.customTemplateEngineText);
                auto scrollCursor = SetCanvasCursor(
                    childContext,
                    dgui::DguiVec2{childOrigin.x, childOrigin.y + Scaled(context, 425.0F)});
                if (scrollCursor.IsErr()) {
                    result = scrollCursor;
                } else {
                    auto dummy = AddCanvasDummy(childContext, dgui::DguiVec2{1.0F, 1.0F});
                    if (dummy.IsErr()) {
                        result = dummy;
                    }
                }
            }
        }
        CloseDguiScope(childScope, result);
        CloseDguiScope(childStyle, result);

        const float textButtonHorizontalPadding = Scaled(context, 5.0F);
        auto cancelWidthResult = ResolveProjectManagerTextButtonWidth(
            Scaled(context, 88.0F), TextSize(context.fonts.ui, "Cancel").x,
            textButtonHorizontalPadding);
        if (cancelWidthResult.IsErr()) {
            return Result<void>::Err(std::move(cancelWidthResult).TakeError());
        }
        auto saveWidthResult = ResolveProjectManagerTextButtonWidth(
            Scaled(context, 132.0F), TextSize(context.fonts.ui, "Save Template").x,
            textButtonHorizontalPadding);
        if (saveWidthResult.IsErr()) {
            return Result<void>::Err(std::move(saveWidthResult).TakeError());
        }

        const dgui::DguiVec2 saveMax{max.x - Scaled(context, 20.0F),
                                     max.y - Scaled(context, 11.0F)};
        const dgui::DguiVec2 saveMin{saveMax.x - saveWidthResult.Unwrap(),
                                     saveMax.y - Scaled(context, 42.0F)};
        const dgui::DguiVec2 cancelMax{saveMin.x - Scaled(context, 8.0F), saveMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - cancelWidthResult.Unwrap(), saveMin.y};
        const std::string footerSummary = std::string("Custom Template  ·  ") +
                                          std::string(content.summary.customTemplateEngineText);
        ClippedText(
            modalContext.canvas, context.fonts.small,
            dgui::DguiVec2{min.x + Scaled(context, 20.0F), footerMin.y + Scaled(context, 24.0F)},
            context.colors.secondary, footerSummary,
            dgui::DguiVec2{min.x + Scaled(context, 20.0F), footerMin.y},
            dgui::DguiVec2{cancelMin.x - Scaled(context, 8.0F), max.y});

        const bool saveEnabled = !nameMissing && !nameInvalid;
        auto cancel =
            TextAction(modalContext, "pm_save_template_cancel", "Cancel", cancelMin, cancelMax, {});
        auto save =
            TextAction(modalContext, "pm_save_template_save", "Save Template", saveMin, saveMax,
                       {.role = editor_widgets::DuctActionRole::Primary}, saveEnabled);
        if (cancel.IsErr() || save.IsErr()) {
            auto& error = cancel.IsErr() ? cancel : save;
            return Result<void>::Err(std::move(error).TakeError());
        }
        const bool cancelClicked = cancel.Unwrap();
        const bool saveClicked = save.Unwrap();
        auto appended =
            AppendProjectManagerSaveTemplateIntent(saveClicked, content, state, surfaceResult);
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

} // namespace duct::editor::detail
