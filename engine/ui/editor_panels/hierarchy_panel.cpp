#include "engine/ui/editor_panels/hierarchy_panel.h"

#include "engine/core/error/error_code.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"

#include <imgui.h>

#include <string>
#include <vector>

namespace duct::editor {

namespace {

// Recursively draw `entity` and its children as ImGui tree nodes. Leaf nodes use
// the Leaf flag; the selected node is highlighted. Clicking a node selects it.
void DrawEntityNode(const scene::SceneWorld& sceneWorld, ecs::EntityHandle entity,
                    editor_framework::EditorSelection& selection) {
    const std::vector<ecs::EntityHandle> children = sceneWorld.GetChildren(entity);

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen |
                               ImGuiTreeNodeFlags_SpanAvailWidth;
    if (children.empty()) {
        flags |= ImGuiTreeNodeFlags_Leaf;
    }
    if (selection.Contains(entity)) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }

    std::string name = sceneWorld.GetName(entity);
    if (name.empty()) {
        name = "Entity " + std::to_string(entity.index);
    }

    // Use the entity index as a stable per-frame node id.
    const bool open = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<std::uintptr_t>(
                                            entity.index)),
                                        flags, "%s", name.c_str());
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        // Single-click: set primary + replace set with just this entity.
        selection.SelectSingle(entity);
    }
    if (open) {
        for (const auto child : children) {
            DrawEntityNode(sceneWorld, child, selection);
        }
        ImGui::TreePop();
    }
}

} // namespace

auto HierarchyPanel::Draw(editor_framework::EditContext& context) -> Result<void> {
    if (context.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HierarchyPanel::Draw: EditContext has no SceneWorld");
    }
    const scene::SceneWorld& sceneWorld = *context.sceneWorld;

    if (ImGui::Begin("Scene Hierarchy")) {
        // Collect root entities (scene entities with no parent). Every scene
        // entity carries a SceneId, so that view enumerates the whole scene.
        std::vector<ecs::EntityHandle> roots;
        sceneWorld.GetWorld().ForEachEntityWith<scene::SceneId>(
            [&](ecs::EntityHandle entity, const scene::SceneId&) {
                if (!sceneWorld.GetParent(entity).has_value()) {
                    roots.push_back(entity);
                }
            });

        for (const auto root : roots) {
            DrawEntityNode(sceneWorld, root, context.selection);
        }
    }
    ImGui::End();
    return Result<void>::Ok();
}

} // namespace duct::editor
