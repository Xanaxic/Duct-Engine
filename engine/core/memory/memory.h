#pragma once

#include "allocator.h"
#include "default_allocator.h"
#include "linear_allocator.h"

namespace duct {
namespace memory {

DefaultAllocator& GetDefaultAllocator();
LinearAllocator& GetFrameAllocator();

template <typename T>
inline void Delete(Allocator& allocator, T*& pointer) {
    if (pointer == nullptr) {
        return;
    }

    pointer->~T();
    allocator.Free(pointer);
    pointer = nullptr;
}

} // namespace memory
} // namespace duct

// NOLINTBEGIN(cppcoreguidelines-macro-usage)
#define DUCT_NEW(allocator, Type, ...)                                                              \
    new ((allocator).Allocate(sizeof(Type), alignof(Type), #Type)) Type(__VA_ARGS__)

#define DUCT_DELETE(allocator, pointer) ::duct::memory::Delete((allocator), (pointer))
// NOLINTEND(cppcoreguidelines-macro-usage)
