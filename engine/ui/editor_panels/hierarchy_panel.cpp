#include "engine/ui/editor_panels/hierarchy_panel.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <string>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

constexpr editor_framework::EditorPanelDesc kHierarchyPanelDesc{
    .stableName = "duct.hierarchy",
    .displayTitle = "Scene Hierarchy",
    .defaultDockSlot = editor_framework::EditorDockSlot::Left,
    .openByDefault = true,
};

auto DrawEntityNode(const scene::SceneWorld& sceneWorld, ecs::EntityHandle entity,
                    editor_framework::EditorSelection& selection, const dgui::DguiContext& dgui,
                    std::size_t depth) -> Result<void> {
    const auto sceneId = sceneWorld.GetSceneId(entity);
    if (!sceneId.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HierarchyPanel: entity missing SceneEntityId",
                                 duct::ErrorSubsystem::Editor);
    }
    std::string name = sceneWorld.GetName(entity);
    if (name.empty()) {
        name = "Entity " + std::to_string(entity.index);
    }
    const auto children = sceneWorld.GetChildren(entity);
    const std::string stableId = "scene.entity." + core::FormatGuid(sceneId.value());
    auto node = dgui::DguiTreeNodeScope::Begin(
        dgui, dgui::DguiTreeNodeDesc{.id = dgui::DguiId{.value = stableId},
                                     .label = name,
                                     .leaf = children.empty(),
                                     .selected = selection.Contains(entity),
                                     .defaultOpen = depth == 0});
    if (node.IsErr()) {
        return Result<void>::Err(std::move(node).TakeError());
    }
    auto nodeScope = std::move(node).Unwrap();
    if (nodeScope.WasClicked()) {
        selection.SelectSingle(entity);
    }
    if (nodeScope.IsOpen()) {
        for (const auto child : children) {
            auto result = DrawEntityNode(sceneWorld, child, selection, dgui, depth + 1);
            if (result.IsErr()) {
                return result;
            }
        }
    }
    return nodeScope.End();
}

} // namespace

auto HierarchyPanel::Desc() const noexcept -> const editor_framework::EditorPanelDesc& {
    return kHierarchyPanelDesc;
}

auto HierarchyPanel::Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> {
    if (ctx.services == nullptr || ctx.services->editContext == nullptr ||
        ctx.services->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HierarchyPanel::Draw: DGUI/editor services are required",
                                 duct::ErrorSubsystem::Editor);
    }
    auto& context = *ctx.services->editContext;
    if (context.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HierarchyPanel::Draw: EditContext has no SceneWorld",
                                 duct::ErrorSubsystem::Editor);
    }
    auto windowResult = dgui::DguiWindowScope::Begin(
        *ctx.services->dguiFrame,
        dgui::DguiWindowDesc{.stableId = kHierarchyPanelDesc.stableName.data(),
                             .title = kHierarchyPanelDesc.displayTitle.data(),
                             .open = ctx.panelOpen});
    if (windowResult.IsErr()) {
        return Result<void>::Err(std::move(windowResult).TakeError());
    }
    auto window = std::move(windowResult).Unwrap();
    if (window.IsVisible()) {
        const dgui::DguiContext& dguiContext = ctx.services->dguiFrame->Context();
        const auto& sceneWorld = *context.sceneWorld;
        std::vector<ecs::EntityHandle> roots;
        sceneWorld.GetWorld().ForEachEntityWith<scene::SceneId>(
            [&](ecs::EntityHandle entity, const scene::SceneId&) {
                if (!sceneWorld.GetParent(entity).has_value())
                    roots.push_back(entity);
            });
        if (roots.empty()) {
            auto empty = dgui::TextDisabled(dguiContext, "No scene entities.");
            if (empty.IsErr()) {
                return empty;
            }
        }
        for (const auto root : roots) {
            auto result = DrawEntityNode(sceneWorld, root, context.selection, dguiContext, 0);
            if (result.IsErr()) {
                return result;
            }
        }
    }
    return window.End();
}

} // namespace duct::editor
