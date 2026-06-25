#include "engine/ui/editor_panels/inspector_panel.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/set_trivial_reflected_property_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <imgui.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr editor_framework::EditorPanelDesc kInspectorPanelDesc{
    .stableName = "duct.inspector",
    .displayTitle = "Inspector",
    .defaultDockSlot = editor_framework::EditorDockSlot::Right,
    .openByDefault = true,
};

[[nodiscard]] auto SupportsInspectorMergeGesture(core::PropertyType type) noexcept -> bool {
    return type == core::PropertyType::Int32 || type == core::PropertyType::Float32 ||
           type == core::PropertyType::Float3;
}

void SanitizeSelection(editor_framework::EditorSelection& selection,
                       const scene::SceneWorld& sceneWorld) {
    selection.selected.erase(std::remove_if(selection.selected.begin(), selection.selected.end(),
                                            [&](ecs::EntityHandle entity) {
                                                return !sceneWorld.GetSceneId(entity).has_value();
                                            }),
                             selection.selected.end());

    if (selection.primary.has_value() && !sceneWorld.GetSceneId(*selection.primary).has_value()) {
        selection.primary = selection.selected.empty()
                                ? std::optional<ecs::EntityHandle>{}
                                : std::optional<ecs::EntityHandle>{selection.selected.front()};
    }
}

} // namespace

auto InspectorPanel::BuildMergeKeyForCurrentItem(const core::PropertyInfo& prop)
    -> editor_framework::EditorCommandMergeKey {
    if (!SupportsInspectorMergeGesture(prop.type) || !ImGui::IsItemActive()) {
        return {};
    }

    const auto itemId = static_cast<std::uint32_t>(ImGui::GetItemID());
    if (itemId == 0) {
        return {};
    }

    // Numeric inputs can emit many writes while one ImGui item is active. A new
    // activation gets a fresh gesture id so separate edits of the same property
    // remain separate undo steps.
    if (ImGui::IsItemActivated() || activeMergeItemId_ != itemId) {
        activeMergeItemId_ = itemId;
        activeMergeGestureId_ = nextMergeGestureId_++;
        if (nextMergeGestureId_ == 0) {
            nextMergeGestureId_ = 1;
        }
    }
    return editor_framework::EditorCommandMergeKey{.gestureId = activeMergeGestureId_};
}

auto InspectorPanel::Draw(editor_framework::EditContext& context,
                          const editor_framework::EditorReflectionContext& reflection)
    -> Result<void> {
    if (context.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "InspectorPanel::Draw: EditContext has no SceneWorld");
    }
    scene::SceneWorld& sceneWorld = *context.sceneWorld;
    auto& selection = context.selection;
    SanitizeSelection(selection, sceneWorld);

    const std::string label = std::string(kInspectorPanelDesc.displayTitle) + "###" +
                              std::string(kInspectorPanelDesc.stableName);
    if (ImGui::Begin(label.c_str())) {
        if (!selection.HasSelection()) {
            ImGui::TextDisabled("No entity selected.");
            ImGui::End();
            return Result<void>::Ok();
        }

        // primary is the inspector target (spec §2.3: inspector operates on primary).
        const ecs::EntityHandle entity = selection.primary.value();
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
                    auto command = editor_documents::SetTrivialReflectedPropertyCommand::Create(
                        sceneWorld, editors, selectedSceneId.value(), componentTypeHash, prop,
                        newValue);
                    if (command.IsErr()) {
                        return Result<void>::Err(command.GetError(),
                                                 "InspectorPanel command: " +
                                                     std::string(command.GetMessage()));
                    }
                    editor_documents::SceneCommandContext cmdCtx(sceneWorld);
                    return context.commandStack.Execute(std::move(command).Unwrap(), cmdCtx,
                                                        BuildMergeKeyForCurrentItem(prop));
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

auto InspectorPanel::Desc() const noexcept -> const editor_framework::EditorPanelDesc& {
    return kInspectorPanelDesc;
}

auto InspectorPanel::Draw(editor_framework::EditorPanelContext& ctx) -> Result<void> {
    if (ctx.services == nullptr || ctx.services->editContext == nullptr ||
        ctx.services->reflection == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "InspectorPanel::Draw: editor services are required");
    }
    return Draw(*ctx.services->editContext, *ctx.services->reflection);
}

} // namespace duct::editor
