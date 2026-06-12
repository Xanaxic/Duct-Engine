#pragma once

#include "allocation_desc.h"
#include "allocation_report.h"
#include "engine/core/error/result.h"

#include <cstddef>

namespace duct::memory {

class Allocator {
  public:
    virtual ~Allocator() = default;

    virtual void* Allocate(const AllocationDesc& desc) = 0;
    virtual void Free(void* pointer) = 0;
    [[nodiscard]] virtual std::size_t GetAllocatedSize(void* pointer) const = 0;
    [[nodiscard]] virtual duct::Result<AllocationReport> ReportLeaks() const = 0;

    void* Allocate(std::size_t size, std::size_t alignment = 16, const char* debugName = nullptr) {
        return Allocate(AllocationDesc{
            size,
            alignment,
            AllocationDomain::General,
            debugName != nullptr ? std::string_view{debugName} : std::string_view{},
        });
    }
};

} // namespace duct::memory
