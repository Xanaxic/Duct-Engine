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

[[nodiscard]] auto DrawTemplateCard(const DrawContext& context,
                                    const ProjectManagerSurfaceLayout& layout,
                                    const dgui::DguiVec2& min, const dgui::DguiVec2& max,
                                    float previewHeight, const ProjectManagerTemplateView& item,
                                    std::size_t index, ProjectManagerSurfaceState& state)
    -> Result<void> {
    std::array<ProjectManagerTagDesc, 2> tags{};
    for (std::size_t tagIndex = 0; tagIndex < item.tags.size(); ++tagIndex) {
        tags[tagIndex] = ProjectManagerTagDesc{
            .label = item.tags[tagIndex].label,
            .tone = item.tags[tagIndex].tone,
        };
    }
    auto card = DrawProjectManagerTemplateCard(
        Controls(context),
        ProjectManagerTemplateCardDesc{
            .stableId = item.stableId.data(),
            .name = item.name,
            .descriptionLine1 = item.descriptionLine1,
            .descriptionLine2 = item.descriptionLine2,
            .tags = std::span<const ProjectManagerTagDesc>{tags.data(), item.tags.size()},
            .min = min,
            .max = max,
            .previewHeight = previewHeight,
            .selected = state.selectedTemplateIndex == static_cast<int>(index),
        });
    if (card.IsErr()) {
        return Result<void>::Err(std::move(card).TakeError());
    }
    if (card.Unwrap().clicked) {
        state.selectedTemplateIndex = static_cast<int>(index);
        if (layout.detailIsDrawer) {
            state.detailDrawerOpen = true;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplateList(const DrawContext& context, const dgui::DguiVec2& origin,
                                    const ProjectManagerSurfaceLayout& layout,
                                    const ProjectManagerContentView& content,
                                    ProjectManagerSurfaceState& state,
                                    std::span<const std::size_t> visible) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.projectList);
    const dgui::DguiVec2 max = Max(origin, layout.projectList);
    DrawProjectManagerPanelFrame(Controls(context), min, max);

    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto childStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui,
        dgui::DguiStyleScopeDesc{
            .preset = dgui::DguiStylePreset::ChildList,
            .padding = dgui::DguiVec2{Scaled(context, 12.0F), Scaled(context, 12.0F)},
            .firstColor = context.colors.modal,
            .secondColor = context.colors.modalSidebarInset,
            .thirdColor = context.colors.scrollbarGrab,
            .fourthColor = context.colors.modalAccentHover,
        });
    if (childStyleResult.IsErr()) {
        return Result<void>::Err(std::move(childStyleResult).TakeError());
    }
    auto childStyle = std::move(childStyleResult).Unwrap();
    auto result = Result<void>::Ok();
    auto childScopeResult = dgui::DguiChildScope::Begin(
        *context.dgui, dgui::DguiChildDesc{
                           .stableId = "pm_visual_template_list",
                           .size = dgui::DguiVec2{max.x - min.x, max.y - min.y},
                           .border = false,
                       });
    if (childScopeResult.IsErr()) {
        return Result<void>::Err(std::move(childScopeResult).TakeError());
    }
    auto childScope = std::move(childScopeResult).Unwrap();
    if (childScope.IsVisible()) {
        auto childBound = BindDrawContextToCurrentWindow(context);
        if (childBound.IsErr()) {
            result = Result<void>::Err(std::move(childBound).TakeError());
        } else {
            const DrawContext child = std::move(childBound).Unwrap();

            const dgui::DguiVec2 gridOrigin = child.canvas.CursorScreenPosition();
            const float availableWidth = child.canvas.ContentRegionAvailable().x;
            auto columnCount = ResolveProjectManagerTemplateColumnCount(
                availableWidth / context.uiScale.Value(), layout.responsiveClass);
            if (columnCount.IsErr()) {
                result = Result<void>::Err(std::move(columnCount).TakeError());
            } else {
                const int columns = columnCount.Unwrap();
                const float cardGap = Scaled(context, kProjectManagerTemplateCardGap);
                const float cardWidth =
                    (availableWidth - cardGap * static_cast<float>(columns - 1)) /
                    static_cast<float>(columns);
                auto previewHeight =
                    ResolveProjectManagerTemplatePreviewHeight(cardWidth - Scaled(context, 20.0F));
                if (previewHeight.IsErr()) {
                    result = Result<void>::Err(std::move(previewHeight).TakeError());
                } else {
                    const float cardHeight = previewHeight.Unwrap() + Scaled(context, 140.0F);
                    for (std::size_t visibleIndex = 0; visibleIndex < visible.size();
                         ++visibleIndex) {
                        const int column =
                            static_cast<int>(visibleIndex % static_cast<std::size_t>(columns));
                        const int row =
                            static_cast<int>(visibleIndex / static_cast<std::size_t>(columns));
                        const dgui::DguiVec2 cardMin{
                            gridOrigin.x + static_cast<float>(column) * (cardWidth + cardGap),
                            gridOrigin.y + static_cast<float>(row) * (cardHeight + cardGap)};
                        const dgui::DguiVec2 cardMax{cardMin.x + cardWidth, cardMin.y + cardHeight};
                        const std::size_t itemIndex = visible[visibleIndex];
                        auto card = DrawTemplateCard(
                            child, layout, cardMin, cardMax, previewHeight.Unwrap(),
                            content.templates[itemIndex], itemIndex, state);
                        if (card.IsErr()) {
                            result = Result<void>::Err(std::move(card).TakeError());
                            break;
                        }
                    }
                    if (visible.empty()) {
                        DrawProjectManagerCenteredMessage(
                            Controls(child), "No matching templates",
                            dgui::DguiVec2{gridOrigin.x, gridOrigin.y + Scaled(context, 48.0F)},
                            dgui::DguiVec2{gridOrigin.x + availableWidth,
                                           gridOrigin.y + Scaled(context, 48.0F)});
                    }
                    const std::size_t rowCount =
                        (visible.size() + static_cast<std::size_t>(columns) - 1U) /
                        static_cast<std::size_t>(columns);
                    auto scrollCursor = SetCanvasCursor(child, gridOrigin);
                    if (scrollCursor.IsErr()) {
                        result = scrollCursor;
                    } else {
                        auto dummy = AddCanvasDummy(
                            child, dgui::DguiVec2{availableWidth, static_cast<float>(rowCount) *
                                                                      (cardHeight + cardGap)});
                        if (dummy.IsErr()) {
                            result = dummy;
                        }
                    }
                }
            }
        }
    }
    CloseDguiScope(childScope, result);
    CloseDguiScope(childStyle, result);
    return result;
}

[[nodiscard]] auto DrawTemplateDetailPanel(const DrawContext& context, const dgui::DguiVec2& origin,
                                           const ProjectManagerSurfaceLayout& layout,
                                           const ProjectManagerContentView& content,
                                           ProjectManagerSurfaceState& state,
                                           const ProjectManagerTemplateView* item,
                                           ProjectManagerSurfaceResult& surfaceResult)
    -> Result<void> {
    if (layout.detailIsDrawer && !state.detailDrawerOpen) {
        return Result<void>::Ok();
    }
    const dgui::DguiVec2 min = Min(origin, layout.detailPanel);
    const dgui::DguiVec2 max = Max(origin, layout.detailPanel);
    auto detail = DrawProjectManagerTemplateDetail(
        Controls(context),
        ProjectManagerTemplateDetailDesc{
            .name = item == nullptr ? std::string_view{} : item->name,
            .category = item == nullptr ? std::string_view{} : item->category,
            .descriptionLine1 = item == nullptr ? std::string_view{} : item->descriptionLine1,
            .descriptionLine2 = item == nullptr ? std::string_view{} : item->descriptionLine2,
            .engineVersion = item == nullptr ? std::string_view{} : item->engineVersion,
            .includes = item == nullptr ? std::span<const std::string_view>{} : item->includes,
            .min = min,
            .max = max,
            .drawerMaskMin = dgui::DguiVec2{origin.x, min.y},
            .drawerMaskMax = dgui::DguiVec2{min.x, max.y},
            .hasTemplate = item != nullptr,
            .customTemplate =
                item != nullptr && item->source == ProjectManagerTemplateSource::Custom,
            .drawer = layout.detailIsDrawer,
            .createProjectEnabled = content.capabilities.createProject,
            .openTemplateFolderEnabled = content.capabilities.openTemplateFolder,
            .deleteTemplateEnabled = content.capabilities.deleteTemplate,
        });
    if (detail.IsErr()) {
        return Result<void>::Err(std::move(detail).TakeError());
    }
    if (detail.Unwrap().closeDrawer) {
        state.detailDrawerOpen = false;
    }
    if (detail.Unwrap().openTemplateFolderClicked) {
        if (item == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ProjectManager surface template folder action requires a selected template",
                duct::ErrorSubsystem::Editor);
        }
        AppendProjectManagerTemplateDetailIntents(detail.Unwrap(), item->stableId, surfaceResult);
    }
    if (detail.Unwrap().createProjectClicked) {
        OpenNewProjectModal(content, state, state.selectedTemplateIndex);
    }
    if (detail.Unwrap().deleteTemplateClicked) {
        OpenConfirmationModal(state, ProjectManagerConfirmation::DeleteCustomTemplate,
                              state.selectedTemplateIndex);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplates(const DrawContext& context, const dgui::DguiVec2& origin,
                                 const ProjectManagerSurfaceLayout& layout,
                                 const ProjectManagerContentView& content,
                                 ProjectManagerSurfaceState& state,
                                 ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    state.selectedTemplateIndex =
        std::clamp(state.selectedTemplateIndex, 0, static_cast<int>(content.templates.size()) - 1);
    std::vector<std::size_t> visible;
    visible.reserve(content.templates.size());
    for (std::size_t index = 0; index < content.templates.size(); ++index) {
        if (TemplateMatches(content.templates[index], state.templateFilter,
                            state.templateSearchBuffer)) {
            visible.push_back(index);
        }
    }

    const auto selected = static_cast<std::size_t>(state.selectedTemplateIndex);
    const bool selectedVisible =
        std::find(visible.begin(), visible.end(), selected) != visible.end();
    if (!selectedVisible && !visible.empty()) {
        state.selectedTemplateIndex = static_cast<int>(visible.front());
    }
    const ProjectManagerTemplateView* detail =
        visible.empty() ? nullptr
                        : &content.templates[static_cast<std::size_t>(state.selectedTemplateIndex)];

    auto list = DrawTemplateList(context, origin, layout, content, state, visible);
    if (list.IsErr()) {
        return list;
    }
    return DrawTemplateDetailPanel(context, origin, layout, content, state, detail, surfaceResult);
}

} // namespace duct::editor::detail
