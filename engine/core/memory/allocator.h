#pragma once

#include "allocation_desc.h"
#include "allocation_report.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <memory>
#include <string_view>

namespace duct::memory {

// Borrowed allocator adapters keep a weak handle to this token so misuse after owner destruction
// fails before touching a dangling Allocator pointer. The token does not transfer ownership.
struct AllocatorLifetimeToken final {};

using AllocatorLifetimeHandle = std::weak_ptr<const AllocatorLifetimeToken>;

class Allocator {
  public:
    Allocator() = default;
    virtual ~Allocator() = default;

    Allocator(const Allocator&) = delete;
    auto operator=(const Allocator&) -> Allocator& = delete;
    Allocator(Allocator&&) = delete;
    auto operator=(Allocator&&) -> Allocator& = delete;

    virtual void* Allocate(const AllocationDesc& desc) = 0;
    virtual void Free(void* pointer) = 0;
    [[nodiscard]] virtual std::size_t GetAllocatedSize(void* pointer) const = 0;
    [[nodiscard]] virtual duct::Result<AllocationReport> ReportLeaks() const = 0;

    [[nodiscard]] AllocatorLifetimeHandle GetLifetimeHandle() const noexcept {
        return lifetimeToken_;
    }

    void* Allocate(std::size_t size, std::size_t alignment = 16, const char* debugName = nullptr) {
        return Allocate(AllocationDesc{
            size,
            alignment,
            AllocationDomain::General,
            debugName != nullptr ? std::string_view{debugName} : std::string_view{},
        });
    }

  private:
    std::shared_ptr<const AllocatorLifetimeToken> lifetimeToken_ =
        std::make_shared<AllocatorLifetimeToken>();
};

} // namespace duct::memory
