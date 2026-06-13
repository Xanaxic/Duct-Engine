#pragma once

#include "allocation_desc.h"
#include "allocator.h"
#include "checked_math.h"
#include "engine/core/error/assert.h"

#include <cstddef>
#include <functional>
#include <limits>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::memory {

template <typename T> class StlAllocatorAdapter {
  public:
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using propagate_on_container_copy_assignment = std::false_type;
    using propagate_on_container_move_assignment = std::true_type;
    using propagate_on_container_swap = std::true_type;
    using is_always_equal = std::false_type;

    template <typename U> struct rebind {
        using other = StlAllocatorAdapter<U>;
    };

    // Required by standard containers, but intentionally unusable for allocation.
    constexpr StlAllocatorAdapter() noexcept = default;
    StlAllocatorAdapter(const StlAllocatorAdapter&) noexcept = default;
    auto operator=(const StlAllocatorAdapter&) noexcept -> StlAllocatorAdapter& = default;

    StlAllocatorAdapter(StlAllocatorAdapter&& other) noexcept
        : allocator_(other.allocator_), lifetimeHandle_(other.lifetimeHandle_),
          domain_(other.domain_), debugName_(other.debugName_) {}

    auto operator=(StlAllocatorAdapter&& other) noexcept -> StlAllocatorAdapter& {
        if (this != &other) {
            allocator_ = other.allocator_;
            lifetimeHandle_ = other.lifetimeHandle_;
            domain_ = other.domain_;
            debugName_ = other.debugName_;
        }
        return *this;
    }

    friend void swap(StlAllocatorAdapter& lhs, StlAllocatorAdapter& rhs) noexcept {
        using std::swap;
        swap(lhs.allocator_, rhs.allocator_);
        swap(lhs.lifetimeHandle_, rhs.lifetimeHandle_);
        swap(lhs.domain_, rhs.domain_);
        swap(lhs.debugName_, rhs.debugName_);
    }

    StlAllocatorAdapter(Allocator& allocator, AllocationDomain domain,
                        std::string_view debugName) noexcept
        : allocator_(&allocator), lifetimeHandle_(allocator.GetLifetimeHandle()), domain_(domain),
          debugName_(debugName) {}

    template <typename U>
    StlAllocatorAdapter(const StlAllocatorAdapter<U>& other) noexcept
        : allocator_(other.allocator_), lifetimeHandle_(other.lifetimeHandle_),
          domain_(other.domain_), debugName_(other.debugName_) {}

    [[nodiscard]] T* allocate(std::size_t count) {
        Allocator& allocator = GetAllocatorForUse();

        std::size_t size = 0;
        if (!CheckedMul(count, sizeof(T), size)) {
            Fatal("StlAllocatorAdapter", "allocation size overflow");
        }

        void* allocation = allocator.Allocate(AllocationDesc{
            size,
            alignof(T),
            domain_,
            debugName_,
        });
        return static_cast<T*>(allocation);
    }

    void deallocate(T* pointer, std::size_t /*count*/) noexcept {
        if (pointer == nullptr) {
            return;
        }

        Allocator& allocator = GetAllocatorForUse();
        allocator.Free(pointer);
    }

    [[nodiscard]] constexpr std::size_t max_size() const noexcept {
        return std::numeric_limits<std::size_t>::max() / sizeof(T);
    }

    [[nodiscard]] StlAllocatorAdapter select_on_container_copy_construction() const noexcept {
        return *this;
    }

    [[nodiscard]] bool IsValid() const noexcept {
        return allocator_ != nullptr && !lifetimeHandle_.expired();
    }

    [[nodiscard]] Allocator* GetAllocator() const noexcept { return allocator_; }

    [[nodiscard]] AllocationDomain GetDomain() const noexcept { return domain_; }

    [[nodiscard]] std::string_view GetDebugName() const noexcept { return debugName_; }

    template <typename U> friend class StlAllocatorAdapter;

  private:
    [[nodiscard]] Allocator& GetAllocatorForUse() const noexcept {
        if (allocator_ == nullptr) {
            Fatal("StlAllocatorAdapter", "allocator adapter is not bound to an allocator");
        }
        if (lifetimeHandle_.expired()) {
            Fatal("StlAllocatorAdapter", "allocator owner is no longer alive");
        }
        if (!IsValidAllocationDomain(domain_)) {
            Fatal("StlAllocatorAdapter", "invalid allocation domain");
        }
        return *allocator_;
    }

    Allocator* allocator_ = nullptr;
    AllocatorLifetimeHandle lifetimeHandle_{};
    AllocationDomain domain_ = static_cast<AllocationDomain>(kAllocationDomainCount);
    std::string_view debugName_{};
};

template <typename T, typename U>
[[nodiscard]] bool operator==(const StlAllocatorAdapter<T>& lhs,
                              const StlAllocatorAdapter<U>& rhs) noexcept {
    return lhs.GetAllocator() == rhs.GetAllocator() && lhs.GetDomain() == rhs.GetDomain() &&
           lhs.GetDebugName() == rhs.GetDebugName() && lhs.IsValid() == rhs.IsValid();
}

template <typename T, typename U>
[[nodiscard]] bool operator!=(const StlAllocatorAdapter<T>& lhs,
                              const StlAllocatorAdapter<U>& rhs) noexcept {
    return !(lhs == rhs);
}

template <typename T> using DomainVector = std::vector<T, StlAllocatorAdapter<T>>;

template <typename T>
[[nodiscard]] DomainVector<T> MakeDomainVector(Allocator& allocator, AllocationDomain domain,
                                               std::string_view debugName) {
    return DomainVector<T>(StlAllocatorAdapter<T>(allocator, domain, debugName));
}

template <typename Key, typename T, typename Hash = std::hash<Key>,
          typename KeyEqual = std::equal_to<Key>>
using DomainUnorderedMap =
    std::unordered_map<Key, T, Hash, KeyEqual, StlAllocatorAdapter<std::pair<const Key, T>>>;

template <typename Key, typename T, typename Hash = std::hash<Key>,
          typename KeyEqual = std::equal_to<Key>>
[[nodiscard]] DomainUnorderedMap<Key, T, Hash, KeyEqual>
MakeDomainUnorderedMap(Allocator& allocator, AllocationDomain domain, std::string_view debugName,
                       const Hash& hash = Hash{}, const KeyEqual& keyEqual = KeyEqual{}) {
    using Pair = std::pair<const Key, T>;
    return DomainUnorderedMap<Key, T, Hash, KeyEqual>(
        0U, hash, keyEqual, StlAllocatorAdapter<Pair>(allocator, domain, debugName));
}

template <typename Container> void SwapDomainContainers(Container& lhs, Container& rhs) {
    if (lhs.get_allocator() != rhs.get_allocator()) {
        Fatal("StlAllocatorAdapter", "cannot swap containers with unequal allocators");
    }
    using std::swap;
    swap(lhs, rhs);
}

} // namespace duct::memory
