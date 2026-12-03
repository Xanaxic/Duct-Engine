#pragma once

#include "engine/ecs/system.h"
#include "engine/rendering/scene_renderer/render_ocean.h"

#include <cstdint>

namespace duct::scene_renderer {

class RenderOceanSystem final : public ecs::System {
  public:
    explicit RenderOceanSystem(ecs::World& world);
    [[nodiscard]] auto DeclareAccess() const -> ecs::SystemAccess override;
    void OnUpdate() override;

  private:
    std::uint32_t activeCount_ = 0;
    bool invalid_ = false;
};

} // namespace duct::scene_renderer
