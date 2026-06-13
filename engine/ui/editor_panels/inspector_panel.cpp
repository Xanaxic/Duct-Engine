#include "engine/ui/editor_panels/inspector_panel.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <imgui.h>

namespace duct::editor {

auto InspectorPanel::Draw(const scene::SceneWorld& sceneWorld,
                          const editor_framework::EditorReflectionContext& reflection,
                          const EditorSelection& selection) -> Result<void> {
    if (ImGui::Begin("Inspector")) {
        if (!selection.HasSelection()) {
            ImGui::TextDisabled("No entity selected.");
            ImGui::End();
            return Result<void>::Ok();
        }

        const ecs::EntityHandle entity = selection.selected;
        const auto& world = sceneWorld.GetWorld();
        const auto& typeRegistry = reflection.Types();
        const auto& inspector = reflection.Inspector();

        ImGui::Text("Entity %u", entity.index);
        const std::string name = sceneWorld.GetName(entity);
        if (!name.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("(%s)", name.c_str());
        }
        ImGui::Separator();

        bool anyComponent = false;
        // Walk every reflected component type; show the ones this entity has.
        typeRegistry.ForEachComponent([&](const core::ComponentTypeDesc& desc) {
            auto view = inspector.GetInstance(world, entity, desc.typeHash);
            if (view.IsErr() || !view.Unwrap().IsPresent()) {
                return; // entity lacks this component (or type not accessible) -> skip
            }
            anyComponent = true;
            if (ImGui::CollapsingHeader(desc.typeName.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                auto drawResult =
                    renderer_.DrawComponent(desc, view.Unwrap().instance, typeRegistry);
                if (drawResult.IsErr()) {
                    ImGui::TextDisabled("(failed to render: %s)",
                                        std::string(drawResult.GetMessage()).c_str());
                }
            }
        });

        if (!anyComponent) {
            ImGui::TextDisabled("No inspectable components.");
        }
    }
    ImGui::End();
    return Result<void>::Ok();
}

} // namespace duct::editor
