#include "engine/ui/editor_panels/inspector_panel.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/set_reflected_property_command.h"

#include <imgui.h>

#include <string>
#include <utility>

namespace duct::editor {

auto InspectorPanel::Draw(editor_framework::EditContext& context,
                          const editor_framework::EditorReflectionContext& reflection)
    -> Result<void> {
    if (context.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "InspectorPanel::Draw: EditContext has no SceneWorld");
    }
    scene::SceneWorld& sceneWorld = *context.sceneWorld;
    const auto& selection = context.selection;

    if (ImGui::Begin("Inspector")) {
        if (!selection.HasSelection()) {
            ImGui::TextDisabled("No entity selected.");
            ImGui::End();
            return Result<void>::Ok();
        }

        const ecs::EntityHandle entity = selection.selected;
        const auto selectedSceneId = sceneWorld.GetSceneId(entity);
        if (!selectedSceneId.has_value()) {
            ImGui::TextDisabled("Selected entity is not in the scene.");
            ImGui::End();
            return Result<void>::Err(ErrorCode::EntityNotFound,
                                     "InspectorPanel: selected entity has no SceneId");
        }
        auto& world = sceneWorld.GetWorld();
        const auto& typeRegistry = reflection.Types();
        const auto& inspector = reflection.Inspector();
        const auto& editors = reflection.Editors();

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
                accessResult = Result<void>::Err(view.GetError(), "InspectorPanel: " + message);
                return;
            }
            const auto componentView = view.Unwrap();
            if (!componentView.IsPresent()) {
                return; // entity lacks this component -> skip
            }
            anyComponent = true;
            if (ImGui::CollapsingHeader(desc.typeName.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                auto mutableView = editors.GetInstance(world, entity, desc.typeHash);
                if (mutableView.IsErr()) {
                    const std::string message{mutableView.GetMessage()};
                    ImGui::TextDisabled("(component mutable access error: %s)", message.c_str());
                    accessResult = Result<void>::Err(mutableView.GetError(),
                                                     "InspectorPanel mutable: " + message);
                    return;
                }
                if (!mutableView.Unwrap().IsPresent()) {
                    accessResult = Result<void>::Err(
                        ErrorCode::InvalidData,
                        "InspectorPanel mutable accessor returned empty for present component");
                    return;
                }

                const std::uint64_t componentTypeHash = desc.typeHash;
                auto onWrite = [&](const core::PropertyInfo& prop,
                                   const void* newValue) -> Result<void> {
                    // Commands store SceneEntityId, not the frame-local
                    // EntityHandle, because undo/redo can run after hierarchy
                    // edits make runtime handles stale.
                    auto command = editor_framework::SetReflectedPropertyCommand::Create(
                        sceneWorld, editors, selectedSceneId.value(), componentTypeHash, prop,
                        newValue);
                    if (command.IsErr()) {
                        return Result<void>::Err(command.GetError(),
                                                 "InspectorPanel command: " +
                                                     std::string(command.GetMessage()));
                    }
                    return context.commandStack.Execute(std::move(command).Unwrap(), sceneWorld);
                };

                void* mutableInstance = mutableView.Unwrap().instance;
                auto drawResult =
                    renderer_.DrawComponent(desc, mutableInstance, typeRegistry, onWrite);
                if (drawResult.IsErr()) {
                    ImGui::TextDisabled("(write failed: %s)",
                                        std::string(drawResult.GetMessage()).c_str());
                    accessResult = Result<void>::Err(drawResult.GetError(),
                                                     "InspectorPanel write: " +
                                                         std::string(drawResult.GetMessage()));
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
