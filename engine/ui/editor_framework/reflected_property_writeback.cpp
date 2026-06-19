#include "engine/ui/editor_framework/reflected_property_writeback.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/transform_dirty.h"

namespace duct::editor {

auto WriteReflectedProperty(const core::PropertyInfo& prop, void* instance, const void* newValue,
                            scene::SceneWorld& sceneWorld, ecs::EntityHandle entity,
                            std::uint64_t componentTypeHash) -> Result<void> {
    const bool writesTransform = componentTypeHash == scene::Transform::StaticTypeHash();
    if (writesTransform) {
        // A failed dirty mark after SetRawValue would leave an untracked ECS
        // mutation without an undo record, so validate the scene dirty protocol
        // before touching the component value.
        if (auto result = scene::ValidateTransformDirtyTarget(sceneWorld.GetWorld(), entity);
            result.IsErr()) {
            return result;
        }
    }

    if (auto result = prop.SetRawValue(instance, newValue); result.IsErr()) {
        return result;
    }

    // Transform edits must re-enter the scene dirty protocol so rendering and
    // later command replay observe the same world-transform invalidation path.
    if (writesTransform) {
        if (auto result = sceneWorld.MarkTransformDirty(entity); result.IsErr()) {
            return result;
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::editor
