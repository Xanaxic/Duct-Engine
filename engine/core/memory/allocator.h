#pragma once

#include <cstddef>

namespace duct {
namespace memory {

class Allocator {
public:
    virtual ~Allocator() = default;

    virtual void* Allocate(std::size_t size, std::size_t alignment = 16,
        const char* debugName = nullptr) = 0;
    virtual void Free(void* pointer) = 0;
    [[nodiscard]] virtual std::size_t GetAllocatedSize(void* pointer) const = 0;
};

} // namespace memory
} // namespace duct
