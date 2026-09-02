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

[[nodiscard]] auto DrawNewProjectModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                       const dgui::DguiVec2& canvasSize,
                                       const ProjectManagerContentView& content,
                                       ProjectManagerSurfaceState& state,
                                       ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    state.newProjectTemplateIndex = std::clamp(state.newProjectTemplateIndex, 0,
                                               static_cast<int>(content.templates.size()) - 1);
    const ProjectManagerTemplateView& selectedTemplate =
        content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
    float preferredRightColumnWidth = Scaled(context, kProjectManagerNewProjectRightColumnWidth);
    preferredRightColumnWidth = std::max(
        preferredRightColumnWidth,
        TextSize(context.fonts.small, selectedTemplate.descriptionLine1).x + Scaled(context, 8.0F));
    preferredRightColumnWidth = std::max(
        preferredRightColumnWidth,
        TextSize(context.fonts.small, selectedTemplate.descriptionLine2).x + Scaled(context, 8.0F));
    for (const std::string_view include : selectedTemplate.includes) {
        preferredRightColumnWidth =
            std::max(preferredRightColumnWidth,
                     TextSize(context.fonts.small, include).x + Scaled(context, 21.0F));
    }
    auto layoutResult = ResolveProjectManagerNewProjectModalLayout(
        canvasSize.x / context.uiScale.Value(), canvasSize.y / context.uiScale.Value(),
        preferredRightColumnWidth / context.uiScale.Value());
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = ScaleLayout(layoutResult.Unwrap(), context.uiScale);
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
    if (state.newProjectOpen) {
        auto opened = OpenPopup(context, kNewProjectModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::DguiPopupScope::BeginModal(*context.dgui, dgui::DguiPopupDesc{
                                                            .stableId = kNewProjectModalId,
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
        bool locationMissing = false;
        bool locationInvalid = false;
        auto modalBound = BindDrawContextToCurrentWindow(context);
        if (modalBound.IsErr()) {
            return Result<void>::Err(std::move(modalBound).TakeError());
        }
        const DrawContext modalContext = std::move(modalBound).Unwrap();

        const dgui::DguiVec2 min = modalContext.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        auto modalShell = DrawStructuredModalShell(modalContext, "pm.new_project.close_header",
                                                   "New Project", min, max, headerMax, footerMin);
        if (modalShell.IsErr()) {
            return Result<void>::Err(std::move(modalShell).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (modalShell.Unwrap().closeClicked || escape.Unwrap().pressed) {
            state.newProjectOpen = false;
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
                               .stableId = "pm.new_project.content",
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

                Text(childContext.canvas, context.fonts.small, leftMin, context.colors.secondary,
                     "Project Name");
                const dgui::DguiVec2 nameInputMin{leftMin.x, leftMin.y + Scaled(context, 25.0F)};
                const dgui::DguiVec2 nameInputMax{leftRight,
                                                  nameInputMin.y + Scaled(context, 44.0F)};
                auto nameInput =
                    DrawNewProjectInput(childContext, "new_project_name", state.newProjectName,
                                        sizeof(state.newProjectName), nameInputMin, nameInputMax);
                if (result.IsOk() && nameInput.IsErr()) {
                    result = Result<void>::Err(std::move(nameInput).TakeError());
                }

                const bool draftCurrent =
                    content.createDraft.sourceProjectName == state.newProjectName &&
                    content.createDraft.sourceParentLocation == state.newProjectLocation;
                nameMissing = draftCurrent && content.createDraft.projectNameState ==
                                                  ProjectManagerDraftFieldState::Missing;
                nameInvalid = draftCurrent && content.createDraft.projectNameState ==
                                                  ProjectManagerDraftFieldState::Invalid;
                if (nameMissing || nameInvalid) {
                    Text(childContext.canvas, context.fonts.small,
                         dgui::DguiVec2{leftMin.x, nameInputMax.y + Scaled(context, 7.0F)},
                         context.colors.error,
                         nameMissing ? "Enter a project name" : "Choose a valid project name");
                }

                const float locationLabelY = leftMin.y + Scaled(context, 106.0F);
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, locationLabelY}, context.colors.secondary,
                     "Location");
                const dgui::DguiVec2 locationMin{leftMin.x,
                                                 locationLabelY + Scaled(context, 25.0F)};
                const dgui::DguiVec2 locationMax{leftRight, locationMin.y + Scaled(context, 44.0F)};
                auto location =
                    DrawProjectLocationControl(childContext, "new_project_location",
                                               state.newProjectLocation, locationMin, locationMax);
                if (result.IsOk() && location.IsErr()) {
                    result = Result<void>::Err(std::move(location).TakeError());
                } else if (result.IsOk()) {
                    AppendProjectManagerBrowseIntent(location.Unwrap(),
                                                     ProjectManagerBrowseTarget::NewProjectLocation,
                                                     surfaceResult);
                }
                const bool locationDraftCurrent =
                    content.createDraft.sourceProjectName == state.newProjectName &&
                    content.createDraft.sourceParentLocation == state.newProjectLocation;
                locationMissing =
                    locationDraftCurrent && content.createDraft.parentLocationState ==
                                                ProjectManagerDraftFieldState::Missing;
                locationInvalid =
                    locationDraftCurrent && content.createDraft.parentLocationState ==
                                                ProjectManagerDraftFieldState::Invalid;
                if (locationMissing || locationInvalid) {
                    Text(childContext.canvas, context.fonts.small,
                         dgui::DguiVec2{leftMin.x, locationMax.y + Scaled(context, 7.0F)},
                         context.colors.error,
                         locationMissing ? "Choose a project location"
                                         : "Choose a valid project location");
                }

                const float pathLabelY = leftMin.y + Scaled(context, 212.0F);
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, pathLabelY}, context.colors.secondary,
                     "Project Path");
                const dgui::DguiVec2 pathMin{leftMin.x, pathLabelY + Scaled(context, 25.0F)};
                const dgui::DguiVec2 pathMax{leftRight, pathMin.y + Scaled(context, 46.0F)};
                childContext.canvas
                    .AddRectFilled(pathMin, pathMax, context.colors.pathField,
                                   Scaled(context, 4.0F))
                    .Unwrap();
                childContext.canvas
                    .AddRect(pathMin, pathMax, context.colors.border, Scaled(context, 4.0F))
                    .Unwrap();
                const bool pathDraftCurrent =
                    content.createDraft.sourceProjectName == state.newProjectName &&
                    content.createDraft.sourceParentLocation == state.newProjectLocation;
                const std::string_view projectPath =
                    pathDraftCurrent ? content.createDraft.displayPath : std::string_view{};
                ClippedText(childContext.canvas, context.fonts.ui,
                            dgui::DguiVec2{pathMin.x + Scaled(context, 12.0F),
                                           pathMin.y + Scaled(context, 14.0F)},
                            context.colors.secondary, projectPath,
                            dgui::DguiVec2{pathMin.x + Scaled(context, 12.0F), pathMin.y},
                            dgui::DguiVec2{pathMax.x - Scaled(context, 12.0F), pathMax.y});
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, pathMax.y + Scaled(context, 12.0F)},
                     context.colors.muted, "Project files will be created in this folder.");

                const auto templateNames = SelectNames(content.templates);
                Text(childContext.canvas, context.fonts.small, rightMin, context.colors.secondary,
                     "Template");
                const dgui::DguiVec2 templateSelectMin{rightMin.x,
                                                       rightMin.y + Scaled(context, 25.0F)};
                const dgui::DguiVec2 templateSelectMax{rightRight, templateSelectMin.y +
                                                                       Scaled(context, 44.0F)};
                auto selected = DrawSettingsSelect(childContext, "pm_new_project_template",
                                                   templateNames, state.newProjectTemplateIndex,
                                                   templateSelectMin, templateSelectMax);
                if (result.IsOk() && selected.IsErr()) {
                    result = selected;
                }

                const ProjectManagerTemplateView& currentTemplate =
                    content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
                Text(childContext.canvas, context.fonts.ui,
                     dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 92.0F)},
                     context.colors.text, currentTemplate.name);
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 119.0F)},
                     context.colors.accent, currentTemplate.category);
                ClippedText(childContext.canvas, context.fonts.small,
                            dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 151.0F)},
                            context.colors.secondary, currentTemplate.descriptionLine1,
                            dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 151.0F)},
                            dgui::DguiVec2{rightRight, rightMin.y + Scaled(context, 170.0F)});
                ClippedText(childContext.canvas, context.fonts.small,
                            dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 171.0F)},
                            context.colors.secondary, currentTemplate.descriptionLine2,
                            dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 171.0F)},
                            dgui::DguiVec2{rightRight, rightMin.y + Scaled(context, 190.0F)});
                Text(childContext.canvas, context.fonts.small,
                     dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 207.0F)},
                     context.colors.secondary, "Compatible Engine");
                const dgui::DguiVec2 engineSize =
                    TextSize(context.fonts.small, currentTemplate.engineVersion);
                Text(
                    childContext.canvas, context.fonts.small,
                    dgui::DguiVec2{rightRight - engineSize.x, rightMin.y + Scaled(context, 207.0F)},
                    context.colors.text, currentTemplate.engineVersion);
                childContext.canvas
                    .AddLine(dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 236.0F)},
                             dgui::DguiVec2{rightRight, rightMin.y + Scaled(context, 236.0F)},
                             context.colors.border)
                    .Unwrap();
                Text(childContext.canvas, context.fonts.ui,
                     dgui::DguiVec2{rightMin.x, rightMin.y + Scaled(context, 253.0F)},
                     context.colors.text, "Includes");
                float includeY = rightMin.y + Scaled(context, 282.0F);
                for (std::size_t index = 0; index < currentTemplate.includes.size(); ++index) {
                    childContext.canvas
                        .AddRectFilled(dgui::DguiVec2{rightMin.x, includeY + Scaled(context, 6.0F)},
                                       dgui::DguiVec2{rightMin.x + Scaled(context, 4.0F),
                                                      includeY + Scaled(context, 10.0F)},
                                       context.colors.accent, Scaled(context, 1.0F))
                        .Unwrap();
                    ClippedText(childContext.canvas, context.fonts.small,
                                dgui::DguiVec2{rightMin.x + Scaled(context, 13.0F), includeY},
                                context.colors.secondary, currentTemplate.includes[index],
                                dgui::DguiVec2{rightMin.x + Scaled(context, 13.0F), includeY},
                                dgui::DguiVec2{rightRight, includeY + Scaled(context, 18.0F)});
                    includeY += Scaled(context, 24.0F);
                }
                auto scrollCursor = SetCanvasCursor(
                    childContext,
                    dgui::DguiVec2{childOrigin.x, childOrigin.y + Scaled(context, 405.0F)});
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

        const ProjectManagerTemplateView& footerTemplate =
            content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
        const std::string footerSummary = std::string(content.summary.newProjectEngineText) +
                                          "  ·  " + std::string(footerTemplate.name);
        ClippedText(
            modalContext.canvas, context.fonts.small,
            dgui::DguiVec2{min.x + Scaled(context, 20.0F), footerMin.y + Scaled(context, 24.0F)},
            context.colors.secondary, footerSummary,
            dgui::DguiVec2{min.x + Scaled(context, 20.0F), footerMin.y},
            dgui::DguiVec2{max.x - Scaled(context, 226.0F), max.y});

        const dgui::DguiVec2 createMax{max.x - Scaled(context, 20.0F),
                                       max.y - Scaled(context, 11.0F)};
        const dgui::DguiVec2 createMin{createMax.x - Scaled(context, 104.0F),
                                       createMax.y - Scaled(context, 42.0F)};
        const dgui::DguiVec2 cancelMax{createMin.x - Scaled(context, 8.0F), createMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - Scaled(context, 88.0F), createMin.y};
        const bool createEnabled = IsProjectManagerCreateDraftReady(
            content.createDraft, state.newProjectName, state.newProjectLocation);
        auto cancel =
            TextAction(modalContext, "pm_new_project_cancel", "Cancel", cancelMin, cancelMax, {});
        auto create =
            TextAction(modalContext, "pm_new_project_create", "Create", createMin, createMax,
                       {.role = editor_widgets::DuctActionRole::Primary}, createEnabled);
        if (cancel.IsErr() || create.IsErr()) {
            auto& error = cancel.IsErr() ? cancel : create;
            return Result<void>::Err(std::move(error).TakeError());
        }
        const bool cancelClicked = cancel.Unwrap();
        const bool createClicked = create.Unwrap();
        auto appended =
            AppendProjectManagerCreateProjectIntent(createClicked, content, state, surfaceResult);
        if (appended.IsErr()) {
            return appended;
        }
        if (cancelClicked || createClicked) {
            state.newProjectOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, kNewProjectModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        state.newProjectOpen = false;
    }
    return result;
}

} // namespace duct::editor::detail
