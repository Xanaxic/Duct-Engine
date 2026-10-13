#pragma once

#include "engine/core/identity/entity_handle.h"
#include "engine/ecs/system.h"

#include <cstdint>
#include <optional>

namespace duct::camera {

struct CameraComponent;

enum class InvalidCameraReason : std::uint8_t {
    FieldOfView,
    NearPlane,
    FarPlane,
    OrthographicDepthRange,
    OrthographicSize,
    WorldTransform,
};

using InvalidCameraReporter = void (*)(ecs::EntityHandle, const CameraComponent&,
                                       InvalidCameraReason);

[[nodiscard]] auto FindActiveCamera(const ecs::World& world,
                                    InvalidCameraReporter reportInvalid = nullptr)
    -> std::optional<ecs::EntityHandle>;

class CameraSystem final : public duct::ecs::System {
  public:
    explicit CameraSystem(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;
};

} // namespace duct::camera
