#pragma once

#include "engine/core/identity/entity_handle.h"

#include <vector>

namespace duct::scene {

struct Parent {
    duct::ecs::EntityHandle entity = duct::ecs::EntityHandle::Null();
};

struct Children {
    std::vector<duct::ecs::EntityHandle> entities{};
};

struct TransformDirty {
    bool value = false;
};

} // namespace duct::scene
