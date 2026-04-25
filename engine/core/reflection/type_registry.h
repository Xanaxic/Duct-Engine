#pragma once

#include <cstdint>

namespace duct {
namespace reflection {

using TypeId = std::uint64_t;

class TypeRegistry {
public:
    [[nodiscard]] static TypeRegistry& Instance() {
        static TypeRegistry registry;
        return registry;
    }
};

} // namespace reflection
} // namespace duct
