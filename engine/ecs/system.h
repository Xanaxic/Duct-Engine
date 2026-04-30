#pragma once

namespace duct::ecs {

class World;

class System {
public:
    explicit System(World& world);
    virtual ~System() = default;

    System(const System&) = delete;
    System& operator=(const System&) = delete;

    virtual void OnUpdate() = 0;

protected:
    World& world_;
};

} // namespace duct::ecs
