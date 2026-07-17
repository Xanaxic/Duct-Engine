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
    float preferredRightColumnWidth = kProjectManagerNewProjectRightColumnWidth;
    preferredRightColumnWidth =
        std::max(preferredRightColumnWidth,
                 TextSize(context.fonts.small, selectedTemplate.descriptionLine1).x + 8.0F);
    preferredRightColumnWidth =
        std::max(preferredRightColumnWidth,
                 TextSize(context.fonts.small, selectedTemplate.descriptionLine2).x + 8.0F);
    for (const std::string_view include : selectedTemplate.includes) {
        preferredRightColumnWidth =
            std::max(preferredRightColumnWidth, TextSize(context.fonts.small, include).x + 21.0F);
    }
    auto layoutResult = ResolveProjectManagerNewProjectModalLayout(canvasSize.x, canvasSize.y,
                                                                   preferredRightColumnWidth);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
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
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        auto header = DrawProjectManagerModalHeader(
            Controls(modalContext), ProjectManagerModalHeaderDesc{
                                        .closeStableId = "pm.new_project.close_header",
                                        .title = "New Project",
                                        .min = min,
                                        .max = max,
                                        .headerMax = headerMax,
                                        .titlePos = dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F},
                                    });
        if (header.IsErr()) {
            return Result<void>::Err(std::move(header).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (header.Unwrap().closeClicked || escape.Unwrap().pressed) {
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

            const dgui::DguiVec2 childOrigin = context.canvas.WindowPosition();
            const dgui::DguiVec2 leftMin{childOrigin.x + layout.contentPadding,
                                         childOrigin.y + layout.contentPadding};
            const dgui::DguiVec2 rightMin{leftMin.x + layout.leftColumn.width + 28.0F, leftMin.y};
            const float leftRight = leftMin.x + layout.leftColumn.width;
            const float rightRight = rightMin.x + layout.rightColumn.width;
            const float dividerX = leftRight + 14.0F;
            modalContext.canvas
                .AddLine(dgui::DguiVec2{dividerX, leftMin.y},
                         dgui::DguiVec2{dividerX, footerMin.y - 20.0F}, context.colors.border)
                .Unwrap();

            Text(modalContext.canvas, context.fonts.small, leftMin, context.colors.secondary,
                 "Project Name");
            const dgui::DguiVec2 nameInputMin{leftMin.x, leftMin.y + 25.0F};
            const dgui::DguiVec2 nameInputMax{leftRight, nameInputMin.y + 44.0F};
            auto nameInput =
                DrawNewProjectInput(modalContext, "new_project_name", state.newProjectName,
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
                Text(modalContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, nameInputMax.y + 7.0F}, context.colors.error,
                     nameMissing ? "Enter a project name" : "Choose a valid project name");
            }

            const float locationLabelY = leftMin.y + 106.0F;
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{leftMin.x, locationLabelY}, context.colors.secondary, "Location");
            const dgui::DguiVec2 locationMin{leftMin.x, locationLabelY + 25.0F};
            const dgui::DguiVec2 locationMax{leftRight, locationMin.y + 44.0F};
            auto location =
                DrawProjectLocationControl(modalContext, "new_project_location",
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
            locationMissing = locationDraftCurrent && content.createDraft.parentLocationState ==
                                                          ProjectManagerDraftFieldState::Missing;
            locationInvalid = locationDraftCurrent && content.createDraft.parentLocationState ==
                                                          ProjectManagerDraftFieldState::Invalid;
            if (locationMissing || locationInvalid) {
                Text(modalContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, locationMax.y + 7.0F}, context.colors.error,
                     locationMissing ? "Choose a project location"
                                     : "Choose a valid project location");
            }

            const float pathLabelY = leftMin.y + 212.0F;
            Text(modalContext.canvas, context.fonts.small, dgui::DguiVec2{leftMin.x, pathLabelY},
                 context.colors.secondary, "Project Path");
            const dgui::DguiVec2 pathMin{leftMin.x, pathLabelY + 25.0F};
            const dgui::DguiVec2 pathMax{leftRight, pathMin.y + 46.0F};
            modalContext.canvas.AddRectFilled(pathMin, pathMax, context.colors.pathField, 4.0F)
                .Unwrap();
            modalContext.canvas.AddRect(pathMin, pathMax, context.colors.border, 4.0F).Unwrap();
            const bool pathDraftCurrent =
                content.createDraft.sourceProjectName == state.newProjectName &&
                content.createDraft.sourceParentLocation == state.newProjectLocation;
            const std::string_view projectPath =
                pathDraftCurrent ? content.createDraft.displayPath : std::string_view{};
            ClippedText(modalContext.canvas, context.fonts.ui,
                        dgui::DguiVec2{pathMin.x + 12.0F, pathMin.y + 14.0F},
                        context.colors.secondary, projectPath,
                        dgui::DguiVec2{pathMin.x + 12.0F, pathMin.y},
                        dgui::DguiVec2{pathMax.x - 12.0F, pathMax.y});
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{leftMin.x, pathMax.y + 12.0F}, context.colors.muted,
                 "Project files will be created in this folder.");

            const auto templateNames = SelectNames(content.templates);
            Text(modalContext.canvas, context.fonts.small, rightMin, context.colors.secondary,
                 "Template");
            const dgui::DguiVec2 templateSelectMin{rightMin.x, rightMin.y + 25.0F};
            const dgui::DguiVec2 templateSelectMax{rightRight, templateSelectMin.y + 44.0F};
            auto selected = DrawSettingsSelect(modalContext, "pm_new_project_template",
                                               templateNames, state.newProjectTemplateIndex,
                                               templateSelectMin, templateSelectMax);
            if (result.IsOk() && selected.IsErr()) {
                result = selected;
            }

            const ProjectManagerTemplateView& currentTemplate =
                content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
            Text(modalContext.canvas, context.fonts.ui,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 92.0F}, context.colors.text,
                 currentTemplate.name);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 119.0F}, context.colors.accent,
                 currentTemplate.category);
            ClippedText(modalContext.canvas, context.fonts.small,
                        dgui::DguiVec2{rightMin.x, rightMin.y + 151.0F}, context.colors.secondary,
                        currentTemplate.descriptionLine1,
                        dgui::DguiVec2{rightMin.x, rightMin.y + 151.0F},
                        dgui::DguiVec2{rightRight, rightMin.y + 170.0F});
            ClippedText(modalContext.canvas, context.fonts.small,
                        dgui::DguiVec2{rightMin.x, rightMin.y + 171.0F}, context.colors.secondary,
                        currentTemplate.descriptionLine2,
                        dgui::DguiVec2{rightMin.x, rightMin.y + 171.0F},
                        dgui::DguiVec2{rightRight, rightMin.y + 190.0F});
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 207.0F}, context.colors.secondary,
                 "Compatible Engine");
            const dgui::DguiVec2 engineSize =
                TextSize(context.fonts.small, currentTemplate.engineVersion);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightRight - engineSize.x, rightMin.y + 207.0F},
                 context.colors.text, currentTemplate.engineVersion);
            modalContext.canvas
                .AddLine(dgui::DguiVec2{rightMin.x, rightMin.y + 236.0F},
                         dgui::DguiVec2{rightRight, rightMin.y + 236.0F}, context.colors.border)
                .Unwrap();
            Text(modalContext.canvas, context.fonts.ui,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 253.0F}, context.colors.text, "Includes");
            float includeY = rightMin.y + 282.0F;
            for (std::size_t index = 0; index < currentTemplate.includes.size(); ++index) {
                modalContext.canvas
                    .AddRectFilled(dgui::DguiVec2{rightMin.x, includeY + 6.0F},
                                   dgui::DguiVec2{rightMin.x + 4.0F, includeY + 10.0F},
                                   context.colors.accent, 1.0F)
                    .Unwrap();
                ClippedText(modalContext.canvas, context.fonts.small,
                            dgui::DguiVec2{rightMin.x + 13.0F, includeY}, context.colors.secondary,
                            currentTemplate.includes[index],
                            dgui::DguiVec2{rightMin.x + 13.0F, includeY},
                            dgui::DguiVec2{rightRight, includeY + 18.0F});
                includeY += 24.0F;
            }
            auto scrollCursor =
                SetCanvasCursor(context, dgui::DguiVec2{childOrigin.x, childOrigin.y + 405.0F});
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(context, dgui::DguiVec2{1.0F, 1.0F});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
        CloseDguiScope(childScope, result);
        CloseDguiScope(childStyle, result);

        DrawProjectManagerModalFooter(Controls(modalContext), footerMin, max);
        const ProjectManagerTemplateView& footerTemplate =
            content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
        const std::string footerSummary = std::string(content.summary.newProjectEngineText) +
                                          "  ·  " + std::string(footerTemplate.name);
        ClippedText(modalContext.canvas, context.fonts.small,
                    dgui::DguiVec2{min.x + 20.0F, footerMin.y + 24.0F}, context.colors.secondary,
                    footerSummary, dgui::DguiVec2{min.x + 20.0F, footerMin.y},
                    dgui::DguiVec2{max.x - 226.0F, max.y});

        const dgui::DguiVec2 createMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 createMin{createMax.x - 104.0F, createMax.y - 42.0F};
        const dgui::DguiVec2 cancelMax{createMin.x - 8.0F, createMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - 88.0F, createMin.y};
        const bool createEnabled = IsProjectManagerCreateDraftReady(
            content.createDraft, state.newProjectName, state.newProjectLocation);
        auto cancel = TextButton(modalContext, "pm_new_project_cancel", "Cancel", cancelMin,
                                 cancelMax, ButtonTone::Secondary);
        auto create = TextButton(modalContext, "pm_new_project_create", "Create", createMin,
                                 createMax, ButtonTone::Primary, createEnabled);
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
