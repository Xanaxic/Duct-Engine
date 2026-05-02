#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <span>
#include <vector>

namespace duct::core {
class TypeRegistry;
} // namespace duct::core

namespace duct::scene {

class SceneWorld;

class SceneSerializer {
public:
    explicit SceneSerializer(duct::core::TypeRegistry& registry);

    [[nodiscard]] auto Save(const SceneWorld& sceneWorld) const
        -> duct::Result<std::vector<std::byte>>;
    [[nodiscard]] auto Load(SceneWorld& sceneWorld, std::span<const std::byte> data) const
        -> duct::Result<void>;

private:
    duct::core::TypeRegistry* registry_ = nullptr;
};

} // namespace duct::scene
