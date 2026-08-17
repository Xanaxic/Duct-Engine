#include "engine/camera/camera_component.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/component_editor_registry.h"
#include "engine/ecs/component_inspector_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/serialization/scene_component_persistence.h"
#include "engine/serialization/reflection_registry.h"

namespace duct::camera {

// Reflection metadata for CameraComponent. ProjectionType is registered as an
// enum so the read-only Inspector renders "Perspective" / "Orthographic" rather
// than a bare integer; the remaining scalar fields use plain properties.
} // namespace duct::camera

DUCT_REFLECT_BEGIN_STABLE(duct::camera::CameraComponent, "duct::camera::CameraComponent")
DUCT_REGISTER_ENUM_BEGIN(duct::camera::ProjectionType, "duct::camera::ProjectionType")
DUCT_ENUM_VALUE(duct::camera::ProjectionType, Perspective)
DUCT_ENUM_VALUE(duct::camera::ProjectionType, Orthographic)
DUCT_REGISTER_ENUM_END(registry);
DUCT_ENUM_PROPERTY(projection, "Projection", "duct::camera::ProjectionType")
DUCT_PROPERTY(fovY, "FOV Y")
DUCT_PROPERTY(nearPlane, "Near Plane")
DUCT_PROPERTY(farPlane, "Far Plane")
DUCT_PROPERTY(orthoSize, "Ortho Size")
DUCT_PROPERTY(priority, "Priority")
DUCT_PROPERTY(active, "Active")
DUCT_REFLECT_END()

namespace duct::camera {

auto RegisterCameraReflection(duct::core::TypeRegistry& typeRegistry,
                              duct::ecs::ComponentInspectorRegistry& inspectorRegistry,
                              duct::ecs::ComponentEditorRegistry& editorRegistry)
    -> duct::Result<void> {
    // 1. Reflection metadata (component + ProjectionType enum). Idempotent: the
    //    macro returns Ok if the type is already registered with the same name.
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    if (auto reflResult = CameraComponent::RegisterReflection(reflection); reflResult.IsErr()) {
        return reflResult;
    }

    // 2. Read-only inspector accessor, keyed by the same stable type hash. Treat
    //    AlreadyExists as success so a second startup call is harmless.
    auto accessorResult =
        inspectorRegistry.RegisterComponent<CameraComponent>(CameraComponent::StaticTypeHash());
    if (accessorResult.IsErr() &&
        accessorResult.GetError().Code() != duct::ErrorCode::AlreadyExists) {
        return accessorResult;
    }

    // 3. Mutable editor accessor for the explicit inspector writeback path.
    auto editorAccessorResult =
        editorRegistry.RegisterComponent<CameraComponent>(CameraComponent::StaticTypeHash());
    if (editorAccessorResult.IsErr() &&
        editorAccessorResult.GetError().Code() != duct::ErrorCode::AlreadyExists) {
        return editorAccessorResult;
    }

    return duct::Result<void>::Ok();
}

auto RegisterCameraScenePersistence(duct::core::TypeRegistry& typeRegistry) -> duct::Result<void> {
    return scene::RegisterSceneComponentPersistence(
        scene::SceneComponentPersistenceEntry{
            .typeHash = CameraComponent::StaticTypeHash(),
            .schemaVersion = 0,
            .persistence = scene::SceneComponentPersistence::Forbidden,
            .has = [](const duct::ecs::World& world, duct::ecs::EntityHandle entity) -> bool {
                return world.HasComponent<CameraComponent>(entity);
            },
            .writePayload = nullptr,
            .readPayload = nullptr,
        },
        typeRegistry);
}

} // namespace duct::camera
