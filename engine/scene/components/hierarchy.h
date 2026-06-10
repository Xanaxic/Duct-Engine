#pragma once

#include "engine/core/identity/entity_handle.h"

#include <unordered_set>
#include <vector>

namespace duct::scene {

struct Parent {
    duct::ecs::EntityHandle entity = duct::ecs::EntityHandle::Null();
};

struct Children {
    std::vector<duct::ecs::EntityHandle> entities{};
};

struct TransformDirty {
    bool value = true;
};

struct TransformDirtyQueue {
    std::vector<duct::ecs::EntityHandle> entities{};
    std::unordered_set<duct::ecs::EntityHandle, duct::ecs::EntityHandle::Hash> queued{};
};

} // namespace duct::scene
