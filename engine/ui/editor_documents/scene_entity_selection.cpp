#include "scene_entity_selection.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <utility>

namespace duct::editor_documents {

auto FilterSelectedRoots(const scene::World& world, std::span<const core::SceneEntityId> selected)
    -> Result<std::vector<core::SceneEntityId>> {
    std::vector<core::SceneEntityId> roots;
    for (const auto id : selected) {
        const auto handle = world.FindBySceneId(id);
        if (!handle.has_value()) {
            return Result<std::vector<core::SceneEntityId>>::Err(
                ErrorCode::EntityNotFound, "Selected SceneEntityId not found in SceneWorld",
                ErrorSubsystem::Editor);
        }
        auto ancestor = world.GetParent(*handle);
        while (ancestor.has_value()) {
            const auto ancestorId = world.GetSceneId(*ancestor);
            if (ancestorId.has_value() &&
                std::find(selected.begin(), selected.end(), *ancestorId) != selected.end()) {
                break;
            }
            ancestor = world.GetParent(*ancestor);
        }
        if (!ancestor.has_value()) {
            roots.push_back(id);
        }
    }
    return Result<std::vector<core::SceneEntityId>>::Ok(std::move(roots));
}

} // namespace duct::editor_documents
