#include "engine/ui/editor_surfaces/project_manager/project_manager_surface_internal.h"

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

[[nodiscard]] auto DrawNewProjectModal(const DrawContext& context, const dgui::Vec2& origin,
                                       const dgui::Vec2& canvasSize, const ContentView& content,
                                       SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void> {
    state.newProjectTemplateIndex = std::clamp(state.newProjectTemplateIndex, 0,
                                               static_cast<int>(content.templates.size()) - 1);
    const TemplateView& selectedTemplate =
        content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
    float preferredRightColumnWidth = Scaled(context, kNewProjectRightColumnWidth);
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
    DUCT_TRY_ASSIGN(auto layoutUnscaled, ResolveNewProjectModalLayout(
                                             canvasSize.x / context.uiScale.Value(),
                                             canvasSize.y / context.uiScale.Value(),
                                             preferredRightColumnWidth / context.uiScale.Value()));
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
        if (state.newProjectOpen) {
            DUCT_TRY(OpenPopup(context, kNewProjectModalId));
        }
        DUCT_TRY_ASSIGN(auto modalScope, dgui::PopupScope::BeginModal(
                                             *context.dgui, dgui::PopupDesc{
                                                                .stableId = kNewProjectModalId,
                                                                .noCollapse = true,
                                                                .autoResize = false,
                                                                .applyDefaultModalStyle = false,
                                                            }));
        if (modalScope.IsVisible()) {
            bool nameMissing = false;
            bool nameInvalid = false;
            bool locationMissing = false;
            bool locationInvalid = false;
            DUCT_TRY_ASSIGN(const DrawContext modalContext, BindCurrentWindow(context));

            const dgui::Vec2 min = modalContext.canvas.WindowPosition();
            const dgui::Vec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
            const dgui::Vec2 headerMax{max.x, min.y + layout.header.height};
            const dgui::Vec2 footerMin{min.x, max.y - layout.footer.height};

            DUCT_TRY_ASSIGN(auto modalShell, DrawStructuredModalShell(
                                                 modalContext, "pm.new_project.close_header",
                                                 "New Project", min, max, headerMax, footerMin));
            DUCT_TRY_ASSIGN(auto escape, EscapePressed(context));
            if (modalShell.closeClicked || escape.pressed) {
                state.newProjectOpen = false;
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
                                                       .stableId = "pm.new_project.content",
                                                       .size = dgui::Vec2{layout.content.width,
                                                                          layout.content.height},
                                                       .border = false,
                                                   }));
                if (childScope.IsVisible()) {
                    DUCT_TRY_ASSIGN(const DrawContext childContext,
                                    BindCurrentWindow(modalContext));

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

                    DUCT_TRY(Text(childContext.canvas, context.fonts.small, leftMin,
                                  context.colors.secondary, "Project Name"));
                    const dgui::Vec2 nameInputMin{leftMin.x, leftMin.y + Scaled(context, 25.0F)};
                    const dgui::Vec2 nameInputMax{leftColumnMaxX,
                                                  nameInputMin.y + Scaled(context, 44.0F)};
                    DUCT_TRY(DrawNewProjectInput(childContext, "new_project_name",
                                                 state.newProjectName, sizeof(state.newProjectName),
                                                 nameInputMin, nameInputMax));

                    const bool draftMatchesFields =
                        content.createDraft.sourceProjectName == state.newProjectName &&
                        content.createDraft.sourceParentLocation == state.newProjectLocation;
                    nameMissing = draftMatchesFields &&
                                  content.createDraft.projectNameState == DraftFieldState::Missing;
                    nameInvalid = draftMatchesFields &&
                                  content.createDraft.projectNameState == DraftFieldState::Invalid;
                    if (nameMissing || nameInvalid) {
                        DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                      dgui::Vec2{leftMin.x, nameInputMax.y + Scaled(context, 7.0F)},
                                      context.colors.error,
                                      nameMissing ? "Enter a project name"
                                                  : "Choose a valid project name"));
                    }

                    const float locationLabelY = leftMin.y + Scaled(context, 106.0F);
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{leftMin.x, locationLabelY}, context.colors.secondary,
                                  "Location"));
                    const dgui::Vec2 locationMin{leftMin.x,
                                                 locationLabelY + Scaled(context, 25.0F)};
                    const dgui::Vec2 locationMax{leftColumnMaxX,
                                                 locationMin.y + Scaled(context, 44.0F)};
                    DUCT_TRY_ASSIGN(auto location,
                                    DrawProjectLocationControl(childContext, "new_project_location",
                                                               state.newProjectLocation,
                                                               locationMin, locationMax));
                    AppendBrowseIntent(location, BrowseTarget::NewProjectLocation, surfaceResult);
                    const bool locationDraftCurrent =
                        content.createDraft.sourceProjectName == state.newProjectName &&
                        content.createDraft.sourceParentLocation == state.newProjectLocation;
                    locationMissing =
                        locationDraftCurrent &&
                        content.createDraft.parentLocationState == DraftFieldState::Missing;
                    locationInvalid =
                        locationDraftCurrent &&
                        content.createDraft.parentLocationState == DraftFieldState::Invalid;
                    if (locationMissing || locationInvalid) {
                        DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                      dgui::Vec2{leftMin.x, locationMax.y + Scaled(context, 7.0F)},
                                      context.colors.error,
                                      locationMissing ? "Choose a project location"
                                                      : "Choose a valid project location"));
                    }

                    const float pathLabelY = leftMin.y + Scaled(context, 212.0F);
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{leftMin.x, pathLabelY}, context.colors.secondary,
                                  "Project Path"));
                    const dgui::Vec2 pathMin{leftMin.x, pathLabelY + Scaled(context, 25.0F)};
                    const dgui::Vec2 pathMax{leftColumnMaxX, pathMin.y + Scaled(context, 46.0F)};
                    DUCT_TRY(childContext.canvas.AddRectFilled(
                        pathMin, pathMax, context.colors.pathField, Scaled(context, 4.0F)));
                    DUCT_TRY(childContext.canvas.AddRect(pathMin, pathMax, context.colors.border,
                                                         Scaled(context, 4.0F)));
                    const bool pathDraftCurrent =
                        content.createDraft.sourceProjectName == state.newProjectName &&
                        content.createDraft.sourceParentLocation == state.newProjectLocation;
                    const std::string_view projectPath =
                        pathDraftCurrent ? content.createDraft.displayPath : std::string_view{};
                    DUCT_TRY(
                        ClippedText(childContext.canvas, context.fonts.ui,
                                    dgui::Vec2{pathMin.x + Scaled(context, 12.0F),
                                               pathMin.y + Scaled(context, 14.0F)},
                                    context.colors.secondary, projectPath,
                                    dgui::Vec2{pathMin.x + Scaled(context, 12.0F), pathMin.y},
                                    dgui::Vec2{pathMax.x - Scaled(context, 12.0F), pathMax.y}));
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{leftMin.x, pathMax.y + Scaled(context, 12.0F)},
                                  context.colors.muted,
                                  "Project files will be created in this folder."));

                    const auto templateNames = SelectNames(content.templates);
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small, rightMin,
                                  context.colors.secondary, "Template"));
                    const dgui::Vec2 templateSelectMin{rightMin.x,
                                                       rightMin.y + Scaled(context, 25.0F)};
                    const dgui::Vec2 templateSelectMax{rightColumnMaxX, templateSelectMin.y +
                                                                            Scaled(context, 44.0F)};
                    DUCT_TRY(DrawSettingsSelect(childContext, "pm_new_project_template",
                                                templateNames, state.newProjectTemplateIndex,
                                                templateSelectMin, templateSelectMax));

                    const TemplateView& currentTemplate =
                        content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
                    DUCT_TRY(Text(childContext.canvas, context.fonts.ui,
                                  dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 92.0F)},
                                  context.colors.text, currentTemplate.name));
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 119.0F)},
                                  context.colors.accent, currentTemplate.category));
                    DUCT_TRY(ClippedText(
                        childContext.canvas, context.fonts.small,
                        dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 151.0F)},
                        context.colors.secondary, currentTemplate.descriptionLine1,
                        dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 151.0F)},
                        dgui::Vec2{rightColumnMaxX, rightMin.y + Scaled(context, 170.0F)}));
                    DUCT_TRY(ClippedText(
                        childContext.canvas, context.fonts.small,
                        dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 171.0F)},
                        context.colors.secondary, currentTemplate.descriptionLine2,
                        dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 171.0F)},
                        dgui::Vec2{rightColumnMaxX, rightMin.y + Scaled(context, 190.0F)}));
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 207.0F)},
                                  context.colors.secondary, "Compatible Engine"));
                    const dgui::Vec2 engineSize =
                        TextSize(context.fonts.small, currentTemplate.engineVersion);
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{rightColumnMaxX - engineSize.x,
                                             rightMin.y + Scaled(context, 207.0F)},
                                  context.colors.text, currentTemplate.engineVersion));
                    DUCT_TRY(childContext.canvas.AddLine(
                        dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 236.0F)},
                        dgui::Vec2{rightColumnMaxX, rightMin.y + Scaled(context, 236.0F)},
                        context.colors.border));
                    DUCT_TRY(Text(childContext.canvas, context.fonts.ui,
                                  dgui::Vec2{rightMin.x, rightMin.y + Scaled(context, 253.0F)},
                                  context.colors.text, "Includes"));
                    float includeY = rightMin.y + Scaled(context, 282.0F);
                    for (std::size_t index = 0; index < currentTemplate.includes.size(); ++index) {
                        DUCT_TRY(childContext.canvas.AddRectFilled(
                            dgui::Vec2{rightMin.x, includeY + Scaled(context, 6.0F)},
                            dgui::Vec2{rightMin.x + Scaled(context, 4.0F),
                                       includeY + Scaled(context, 10.0F)},
                            context.colors.accent, Scaled(context, 1.0F)));
                        DUCT_TRY(ClippedText(
                            childContext.canvas, context.fonts.small,
                            dgui::Vec2{rightMin.x + Scaled(context, 13.0F), includeY},
                            context.colors.secondary, currentTemplate.includes[index],
                            dgui::Vec2{rightMin.x + Scaled(context, 13.0F), includeY},
                            dgui::Vec2{rightColumnMaxX, includeY + Scaled(context, 18.0F)}));
                        includeY += Scaled(context, 24.0F);
                    }
                    DUCT_TRY(SetCanvasCursor(
                        childContext,
                        dgui::Vec2{childOrigin.x, childOrigin.y + Scaled(context, 405.0F)}));
                    DUCT_TRY(AddCanvasDummy(childContext, dgui::Vec2{1.0F, 1.0F}));
                }
            }

            const TemplateView& footerTemplate =
                content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
            const std::string footerSummary = std::string(content.summary.newProjectEngineText) +
                                              "  ·  " + std::string(footerTemplate.name);
            DUCT_TRY(ClippedText(
                modalContext.canvas, context.fonts.small,
                dgui::Vec2{min.x + Scaled(context, 20.0F), footerMin.y + Scaled(context, 24.0F)},
                context.colors.secondary, footerSummary,
                dgui::Vec2{min.x + Scaled(context, 20.0F), footerMin.y},
                dgui::Vec2{max.x - Scaled(context, 226.0F), max.y}));

            const dgui::Vec2 createMax{max.x - Scaled(context, 20.0F),
                                       max.y - Scaled(context, 11.0F)};
            const dgui::Vec2 createMin{createMax.x - Scaled(context, 104.0F),
                                       createMax.y - Scaled(context, 42.0F)};
            const dgui::Vec2 cancelMax{createMin.x - Scaled(context, 8.0F), createMax.y};
            const dgui::Vec2 cancelMin{cancelMax.x - Scaled(context, 88.0F), createMin.y};
            const bool createEnabled = IsCreateDraftReady(content.createDraft, state.newProjectName,
                                                          state.newProjectLocation);
            DUCT_TRY_ASSIGN(const bool cancelClicked,
                            TextAction(modalContext, "pm_new_project_cancel", "Cancel", cancelMin,
                                       cancelMax, {}));
            DUCT_TRY_ASSIGN(const bool createClicked,
                            TextAction(modalContext, "pm_new_project_create", "Create", createMin,
                                       createMax, {.role = editor_widgets::ActionRole::Primary},
                                       createEnabled));
            DUCT_TRY(AppendCreateProjectIntent(createClicked, content, state, surfaceResult));
            if (cancelClicked || createClicked) {
                state.newProjectOpen = false;
                DUCT_TRY(CloseCurrentPopup(context));
            }
        }
    }
    DUCT_TRY_ASSIGN(const bool popupOpen, IsPopupOpen(context, kNewProjectModalId));
    if (!popupOpen) {
        state.newProjectOpen = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
