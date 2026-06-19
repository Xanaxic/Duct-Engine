#include "engine/ui/editor_framework/reflected_property_writeback.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

namespace duct::editor {

auto WriteReflectedProperty(const core::PropertyInfo& prop, void* instance, const void* newValue,
                            scene::SceneWorld& sceneWorld, ecs::EntityHandle entity,
                            std::uint64_t componentTypeHash) -> Result<void> {
    if (auto result = prop.SetRawValue(instance, newValue); result.IsErr()) {
        return result;
    }

    // Transform edits must re-enter the scene dirty protocol so rendering and
    // later command replay observe the same world-transform invalidation path.
    if (componentTypeHash == scene::Transform::StaticTypeHash()) {
        if (auto result = sceneWorld.MarkTransformDirty(entity); result.IsErr()) {
            return result;
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::editor
