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

[[nodiscard]] auto DrawSaveTemplateModal(const DrawContext& context, const dgui::Vec2& origin,
                                         const dgui::Vec2& canvasSize, const ContentView& content,
                                         SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto layoutUnscaled,
                    ResolveSaveTemplateModalLayout(canvasSize.x / context.uiScale.Value(),
                                                   canvasSize.y / context.uiScale.Value()));
    const auto layout = ScaleLayout(layoutUnscaled, context.uiScale);
    state.saveTemplateSourceProjectIndex = std::clamp(
        state.saveTemplateSourceProjectIndex, 0, static_cast<int>(content.projects.size()) - 1);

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
        if (state.saveTemplateOpen) {
            DUCT_TRY(OpenPopup(context, kSaveTemplateModalId));
        }
        DUCT_TRY_ASSIGN(auto modalScope, dgui::PopupScope::BeginModal(
                                             *context.dgui, dgui::PopupDesc{
                                                                .stableId = kSaveTemplateModalId,
                                                                .noCollapse = true,
                                                                .autoResize = false,
                                                                .applyDefaultModalStyle = false,
                                                            }));
        if (modalScope.IsVisible()) {
            bool nameMissing = false;
            bool nameInvalid = false;
            DUCT_TRY_ASSIGN(const DrawContext modalContext, BindCurrentWindow(context));

            const dgui::Vec2 min = modalContext.canvas.WindowPosition();
            const dgui::Vec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
            const dgui::Vec2 headerMax{max.x, min.y + layout.header.height};
            const dgui::Vec2 footerMin{min.x, max.y - layout.footer.height};

            DUCT_TRY_ASSIGN(auto modalShell,
                            DrawStructuredModalShell(modalContext, "pm.save_template.close_header",
                                                     "Save as Template", min, max, headerMax,
                                                     footerMin));
            DUCT_TRY_ASSIGN(auto escape, EscapePressed(context));
            if (modalShell.closeClicked || escape.pressed) {
                state.saveTemplateOpen = false;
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
                                                       .stableId = "pm.save_template.content",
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

                    const auto projectNames = SelectNames(content.projects);
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small, leftMin,
                                  context.colors.secondary, "Source Project"));
                    const dgui::Vec2 sourceMin{leftMin.x, leftMin.y + Scaled(context, 25.0F)};
                    const dgui::Vec2 sourceMax{leftColumnMaxX,
                                               sourceMin.y + Scaled(context, 44.0F)};
                    DUCT_TRY(DrawSettingsSelect(childContext, "pm_save_template_source",
                                                projectNames, state.saveTemplateSourceProjectIndex,
                                                sourceMin, sourceMax));
                    const ProjectView& selectedProject = content.projects[static_cast<std::size_t>(
                        state.saveTemplateSourceProjectIndex)];
                    DUCT_TRY(ClippedText(
                        childContext.canvas, context.fonts.small,
                        dgui::Vec2{leftMin.x, sourceMax.y + Scaled(context, 9.0F)},
                        context.colors.muted, selectedProject.path,
                        dgui::Vec2{leftMin.x, sourceMax.y},
                        dgui::Vec2{leftColumnMaxX, sourceMax.y + Scaled(context, 28.0F)}));

                    const float nameLabelY = leftMin.y + Scaled(context, 108.0F);
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{leftMin.x, nameLabelY}, context.colors.secondary,
                                  "Template Name"));
                    const dgui::Vec2 nameMin{leftMin.x, nameLabelY + Scaled(context, 25.0F)};
                    const dgui::Vec2 nameMax{leftColumnMaxX, nameMin.y + Scaled(context, 44.0F)};
                    DUCT_TRY(DrawNewProjectInput(childContext, "save_template_name",
                                                 state.saveTemplateName,
                                                 sizeof(state.saveTemplateName), nameMin, nameMax));
                    const std::string_view templateName = state.saveTemplateName;
                    nameMissing = templateName.empty() || IsBlank(templateName);
                    nameInvalid = !nameMissing && HasInvalidProjectNameCharacter(templateName);
                    if (nameMissing || nameInvalid) {
                        DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                      dgui::Vec2{leftMin.x, nameMax.y + Scaled(context, 7.0F)},
                                      context.colors.error,
                                      nameMissing
                                          ? "Enter a template name"
                                          : "Template name contains invalid path characters"));
                    }

                    const float descriptionLabelY = leftMin.y + Scaled(context, 216.0F);
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{leftMin.x, descriptionLabelY},
                                  context.colors.secondary, "Description"));
                    const dgui::Vec2 descriptionMin{leftMin.x,
                                                    descriptionLabelY + Scaled(context, 25.0F)};
                    const dgui::Vec2 descriptionMax{leftColumnMaxX,
                                                    descriptionMin.y + Scaled(context, 96.0F)};
                    DUCT_TRY(DrawPreviewMultilineInput(
                        childContext, "save_template_description", state.saveTemplateDescription,
                        sizeof(state.saveTemplateDescription), descriptionMin, descriptionMax));

                    DUCT_TRY(DrawSettingsSectionHeader(childContext, "Template Contents", rightMin,
                                                       layout.rightColumn.width));
                    float toggleY = rightMin.y + Scaled(context, 42.0F);
                    const float toggleHeight = Scaled(context, 46.0F);
                    DUCT_TRY(DrawTemplateContentToggle(
                        childContext, "pm.save_template.include_content", "Content",
                        state.saveTemplateIncludeContent, false, dgui::Vec2{rightMin.x, toggleY},
                        dgui::Vec2{rightColumnMaxX, toggleY + toggleHeight}));
                    toggleY += toggleHeight;
                    DUCT_TRY(DrawTemplateContentToggle(
                        childContext, "pm.save_template.include_config", "Config",
                        state.saveTemplateIncludeConfig, false, dgui::Vec2{rightMin.x, toggleY},
                        dgui::Vec2{rightColumnMaxX, toggleY + toggleHeight}));
                    toggleY += toggleHeight;
                    DUCT_TRY(DrawTemplateContentToggle(
                        childContext, "pm.save_template.include_default_scene", "Default Scene",
                        state.saveTemplateIncludeDefaultScene, false,
                        dgui::Vec2{rightMin.x, toggleY},
                        dgui::Vec2{rightColumnMaxX, toggleY + toggleHeight}));
                    toggleY += toggleHeight;
                    bool manifestIncluded = true;
                    DUCT_TRY(DrawTemplateContentToggle(
                        childContext, "pm.save_template.include_project_manifest",
                        "Project Manifest", manifestIncluded, true, dgui::Vec2{rightMin.x, toggleY},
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
                    DUCT_TRY(Text(childContext.canvas, context.fonts.small,
                                  dgui::Vec2{rightColumnMaxX - engineSize.x,
                                             detailsY + Scaled(context, 32.0F)},
                                  context.colors.text, content.summary.customTemplateEngineText));
                    DUCT_TRY(SetCanvasCursor(
                        childContext,
                        dgui::Vec2{childOrigin.x, childOrigin.y + Scaled(context, 425.0F)}));
                    DUCT_TRY(AddCanvasDummy(childContext, dgui::Vec2{1.0F, 1.0F}));
                }
            }

            const float textButtonHorizontalPadding = Scaled(context, 5.0F);
            DUCT_TRY_ASSIGN(const float cancelWidth,
                            ResolveTextButtonWidth(Scaled(context, 88.0F),
                                                   TextSize(context.fonts.ui, "Cancel").x,
                                                   textButtonHorizontalPadding));
            DUCT_TRY_ASSIGN(const float saveWidth,
                            ResolveTextButtonWidth(Scaled(context, 132.0F),
                                                   TextSize(context.fonts.ui, "Save Template").x,
                                                   textButtonHorizontalPadding));

            const dgui::Vec2 saveMax{max.x - Scaled(context, 20.0F),
                                     max.y - Scaled(context, 11.0F)};
            const dgui::Vec2 saveMin{saveMax.x - saveWidth, saveMax.y - Scaled(context, 42.0F)};
            const dgui::Vec2 cancelMax{saveMin.x - Scaled(context, 8.0F), saveMax.y};
            const dgui::Vec2 cancelMin{cancelMax.x - cancelWidth, saveMin.y};
            const std::string footerSummary = std::string("Custom Template  ·  ") +
                                              std::string(content.summary.customTemplateEngineText);
            DUCT_TRY(ClippedText(
                modalContext.canvas, context.fonts.small,
                dgui::Vec2{min.x + Scaled(context, 20.0F), footerMin.y + Scaled(context, 24.0F)},
                context.colors.secondary, footerSummary,
                dgui::Vec2{min.x + Scaled(context, 20.0F), footerMin.y},
                dgui::Vec2{cancelMin.x - Scaled(context, 8.0F), max.y}));

            const bool saveEnabled = !nameMissing && !nameInvalid;
            DUCT_TRY_ASSIGN(const bool cancelClicked,
                            TextAction(modalContext, "pm_save_template_cancel", "Cancel", cancelMin,
                                       cancelMax, {}));
            DUCT_TRY_ASSIGN(const bool saveClicked,
                            TextAction(modalContext, "pm_save_template_save", "Save Template",
                                       saveMin, saveMax,
                                       {.role = editor_widgets::ActionRole::Primary}, saveEnabled));
            DUCT_TRY(AppendSaveTemplateIntent(saveClicked, content, state, surfaceResult));
            if (cancelClicked || saveClicked) {
                state.saveTemplateOpen = false;
                DUCT_TRY(CloseCurrentPopup(context));
            }
        }
    }
    DUCT_TRY_ASSIGN(const bool popupOpen, IsPopupOpen(context, kSaveTemplateModalId));
    if (!popupOpen) {
        state.saveTemplateOpen = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
