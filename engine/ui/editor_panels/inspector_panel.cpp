#include "engine/ui/editor_panels/inspector_panel.h"

#include "engine/core/error/error_code.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_services.h"

#include <algorithm>
#include <optional>
#include <string>

namespace duct::editor {

namespace {

constexpr editor_framework::EditorPanelDesc kInspectorPanelDesc{
    .stableName = "duct.inspector",
    .displayTitle = "Inspector",
    .defaultDockSlot = editor_framework::EditorDockSlot::Right,
    .openByDefault = true,
};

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

auto InspectorPanel::Draw(editor_framework::EditContext& context,
                          const editor_framework::EditorReflectionContext& reflection)
    -> Result<void> {
    if (context.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "InspectorPanel::Draw: EditContext has no SceneWorld");
    }
    auto& sceneWorld = *context.sceneWorld;
    SanitizeSelection(context.selection, sceneWorld);
    if (!context.selection.HasSelection()) {
        return Result<void>::Ok();
    }

    const ecs::EntityHandle entity = context.selection.primary.value();
    const auto selectedSceneId = sceneWorld.GetSceneId(entity);
    if (!selectedSceneId.has_value()) {
        return Result<void>::Err(ErrorCode::EntityNotFound,
                                 "InspectorPanel: selected entity has no SceneId");
    }

    // The reflection/access contract remains active while the native property
    // renderer is being rebuilt on DGUI.  We deliberately fail the frame on a
    // missing accessor instead of silently drawing an incomplete inspector.
    auto& world = sceneWorld.GetWorld();
    const auto& typeRegistry = reflection.Types();
    const auto& inspector = reflection.Inspector();
    Result<void> accessResult = Result<void>::Ok();
    typeRegistry.ForEachComponent([&](const core::ComponentTypeDesc& desc) {
        if (accessResult.IsErr()) {
            return;
        }
        auto view = inspector.GetInstance(world, entity, desc.typeHash);
        if (view.IsErr()) {
            accessResult = Result<void>::Err(view.GetError(),
                                             "InspectorPanel: " + std::string(view.GetMessage()));
        }
    });
    return accessResult;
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
