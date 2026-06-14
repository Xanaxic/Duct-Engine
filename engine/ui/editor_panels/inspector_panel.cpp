#include "engine/ui/editor_panels/inspector_panel.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <imgui.h>

#include <string>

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
        Result<void> accessResult = Result<void>::Ok();
        // Walk every reflected component type; show the ones this entity has.
        typeRegistry.ForEachComponent([&](const core::ComponentTypeDesc& desc) {
            if (accessResult.IsErr()) {
                return;
            }
            auto view = inspector.GetInstance(world, entity, desc.typeHash);
            if (view.IsErr()) {
                const std::string message{view.GetMessage()};
                ImGui::TextDisabled("(component access error: %s)", message.c_str());
                accessResult = Result<void>::Err(view.GetError(),
                                                 "InspectorPanel: " + message);
                return;
            }
            const auto componentView = view.Unwrap();
            if (!componentView.IsPresent()) {
                return; // entity lacks this component -> skip
            }
            anyComponent = true;
            if (ImGui::CollapsingHeader(desc.typeName.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                auto drawResult =
                    renderer_.DrawComponent(desc, componentView.instance, typeRegistry);
                if (drawResult.IsErr()) {
                    ImGui::TextDisabled("(failed to render: %s)",
                                        std::string(drawResult.GetMessage()).c_str());
                }
            }
        });

        if (accessResult.IsErr()) {
            ImGui::End();
            return accessResult;
        }
        if (!anyComponent) {
            ImGui::TextDisabled("No inspectable components.");
        }
    }
    ImGui::End();
    return Result<void>::Ok();
}

} // namespace duct::editor
