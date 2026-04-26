#pragma once

#include "allocator.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace duct {
namespace memory {

class LinearAllocator final : public Allocator {
public:
    explicit LinearAllocator(std::size_t capacityBytes);

    void* Allocate(
        std::size_t size, std::size_t alignment = 16, const char* debugName = nullptr) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;

    void Reset();

    [[nodiscard]] std::size_t GetCapacity() const noexcept;
    [[nodiscard]] std::size_t GetUsedBytes() const noexcept;

private:
    struct AllocationRecord {
        std::byte* pointer = nullptr;
        std::size_t size = 0;
    };

    static constexpr std::uint32_t kGuardPattern = 0xDEADBEEFU;

    [[nodiscard]] static std::size_t AlignUp(std::size_t value, std::size_t alignment);

    std::size_t capacityBytes_ = 0;
    std::size_t offsetBytes_ = 0;
    std::unique_ptr<std::byte[]> storage_;
    std::vector<AllocationRecord> allocations_;
};

} // namespace memory
} // namespace duct
