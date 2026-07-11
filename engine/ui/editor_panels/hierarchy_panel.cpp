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
                                 "HierarchyPanel: entity missing SceneEntityId");
    }
    std::string name = sceneWorld.GetName(entity);
    if (name.empty()) {
        name = "Entity " + std::to_string(entity.index);
    }
    const auto children = sceneWorld.GetChildren(entity);
    const std::string stableId = "scene.entity." + core::FormatGuid(sceneId.value());
    auto node = dgui::DguiTreeNodeScope::Begin(
        dgui, dgui::DguiTreeNodeDesc{.stableId = stableId,
                                     .label = name,
                                     .leaf = children.empty(),
                                     .selected = selection.Contains(entity),
                                     .defaultOpen = depth == 0});
    if (node.IsErr()) {
        return Result<void>::Err(node.GetError(), std::string(node.GetMessage()));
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

auto HierarchyPanel::Draw(editor_framework::EditContext& context) -> Result<void> {
    if (context.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HierarchyPanel::Draw: EditContext has no SceneWorld");
    }
    const scene::SceneWorld& sceneWorld = *context.sceneWorld;

    // The panel receives a frame-owned DGUI context from EditorServices; it
    // never constructs or touches the native host itself.
    auto roots = std::vector<ecs::EntityHandle>{};
    sceneWorld.GetWorld().ForEachEntityWith<scene::SceneId>(
        [&](ecs::EntityHandle entity, const scene::SceneId&) {
            if (!sceneWorld.GetParent(entity).has_value()) {
                roots.push_back(entity);
            }
        });
    return Result<void>::Ok();
}

auto HierarchyPanel::Desc() const noexcept -> const editor_framework::EditorPanelDesc& {
    return kHierarchyPanelDesc;
}

auto HierarchyPanel::Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> {
    if (ctx.services == nullptr || ctx.services->editContext == nullptr ||
        ctx.services->dguiFrame == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HierarchyPanel::Draw: DGUI/editor services are required");
    }
    auto& context = *ctx.services->editContext;
    if (context.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HierarchyPanel::Draw: EditContext has no SceneWorld");
    }
    auto windowResult = dgui::DguiWindowScope::Begin(
        *ctx.services->dguiFrame,
        dgui::DguiWindowDesc{.stableId = kHierarchyPanelDesc.stableName.data(),
                             .title = kHierarchyPanelDesc.displayTitle.data()});
    if (windowResult.IsErr()) {
        return Result<void>::Err(windowResult.GetError(), std::string(windowResult.GetMessage()));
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
