#pragma once

#include "engine/ecs/system.h"

namespace duct::scene {

class ComputeWorldTransforms final : public duct::ecs::System {
public:
    explicit ComputeWorldTransforms(duct::ecs::World& world);
    void OnUpdate() override;

    static constexpr int kMaxHierarchyDepth = 256;
};

} // namespace duct::scene
