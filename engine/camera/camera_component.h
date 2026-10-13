#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/constants.h"
#include "engine/serialization/reflection_macros.h"

#include <cstdint>

namespace duct::core {
class TypeRegistry;
} // namespace duct::core

namespace duct::ecs {
class ComponentEditorRegistry;
class ComponentInspectorRegistry;
} // namespace duct::ecs

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::camera {

/// Stable reflection name for ProjectionType, shared by the enum registration
/// and the projection property so the read-only Inspector can resolve the stored
/// integer to "Perspective" / "Orthographic".
inline constexpr const char* kProjectionTypeStableName = "duct::camera::ProjectionType";

enum class ProjectionType : std::uint8_t {
    Perspective,
    Orthographic,
};

struct CameraComponent {
    ProjectionType projection = ProjectionType::Perspective;
    float fovY = duct::math::kPi / 4.0f;
    float nearPlane = 0.1f;
    float farPlane = 1000.0f;
    // Half-height of the orthographic view volume in world units; the half-width is
    // half-height * viewport aspect.
    float orthoSize = 10.0f;
    std::int32_t priority = 0;
    bool active = true;

    DUCT_REFLECT()
};

/// Register CameraComponent's reflection metadata (including the ProjectionType
/// enum) into `typeRegistry`, and a read-only inspector accessor into
/// `inspectorRegistry` plus a mutable editor accessor into `editorRegistry`.
/// Idempotent: safe to call once at editor startup. Returns the first error
/// encountered (reflection or accessor registration).
[[nodiscard]] auto RegisterReflection(duct::core::TypeRegistry& typeRegistry,
                                      duct::ecs::ComponentInspectorRegistry& inspectorRegistry,
                                      duct::ecs::ComponentEditorRegistry& editorRegistry)
    -> duct::Result<void>;

/// Classifies CameraComponent as Forbidden for scene persistence: an entity
/// carrying it makes Serializer::Save Err. Call next to the reflection
/// registration so the TypeRegistry never holds an unclassified type.
[[nodiscard]] auto RegisterScenePersistence(duct::core::TypeRegistry& typeRegistry)
    -> duct::Result<void>;

/// Registers CameraComponent's session-only subtree snapshot codec. Camera
/// remains Forbidden for Serializer persistence; this codec exists only
/// for scene transactions and cloned Play worlds. Idempotent for the owning type.
[[nodiscard]] auto RegisterSceneSnapshot(duct::scene::World& sceneWorld) -> duct::Result<void>;

} // namespace duct::camera
