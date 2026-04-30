#include "memory.h"

namespace duct::memory {

DefaultAllocator& GetDefaultAllocator() {
    static DefaultAllocator allocator;
    return allocator;
}

LinearAllocator& GetFrameAllocator() {
    static LinearAllocator allocator(static_cast<std::size_t>(4U) *
                                     static_cast<std::size_t>(1024U) *
                                     static_cast<std::size_t>(1024U));
    return allocator;
}

} // namespace duct::memory
