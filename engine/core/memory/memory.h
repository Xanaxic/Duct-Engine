#pragma once

#include "allocator.h"
#include "default_allocator.h"
#include "linear_allocator.h"

namespace duct::memory {

DefaultAllocator& GetDefaultAllocator();
LinearAllocator& GetFrameAllocator();

template <typename T> inline void Delete(Allocator& allocator, T*& pointer) {
    if (pointer == nullptr) {
        return;
    }

    pointer->~T();
    allocator.Free(pointer);
    pointer = nullptr;
}

} // namespace duct::memory

// NOLINTBEGIN(cppcoreguidelines-macro-usage) -- reason: placement-new macros must capture allocator and type at call site; cannot be replaced by a function template without losing the #Type debug name
#define DUCT_NEW(allocator, Type, ...)                                                             \
    new ((allocator).Allocate(sizeof(Type), alignof(Type), #Type)) Type(__VA_ARGS__)

#define DUCT_DELETE(allocator, pointer) ::duct::memory::Delete((allocator), (pointer))
// NOLINTEND(cppcoreguidelines-macro-usage)
