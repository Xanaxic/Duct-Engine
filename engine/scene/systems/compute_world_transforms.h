#pragma once

#include "engine/ecs/system.h"

namespace duct::scene {

class ComputeWorldTransforms final : public duct::ecs::System {
  public:
    explicit ComputeWorldTransforms(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;

    static constexpr int kMaxHierarchyDepth = 256;
};

} // namespace duct::scene
