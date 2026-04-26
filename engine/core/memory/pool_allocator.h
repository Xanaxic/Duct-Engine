#pragma once

#include "allocator.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace duct {
namespace memory {

class PoolAllocator final : public Allocator {
public:
    PoolAllocator(std::size_t blockSize, std::size_t maxBlocks);

    void* Allocate(
        std::size_t size, std::size_t alignment = 16, const char* debugName = nullptr) override;
    void Free(void* pointer) override;
    [[nodiscard]] std::size_t GetAllocatedSize(void* pointer) const override;

    [[nodiscard]] std::size_t GetCapacity() const noexcept;
    [[nodiscard]] std::size_t GetUsedBlocks() const noexcept;

private:
    static constexpr std::uint32_t kGuardPattern = 0xDEADBEEFU;
    static constexpr std::size_t kGuardBytes = sizeof(std::uint32_t);

    [[nodiscard]] std::byte* ToBlock(void* userPointer) const;
    [[nodiscard]] bool IsFromPool(const std::byte* block) const;

    std::size_t blockSize_ = 0;
    std::size_t userOffset_ = 0;
    std::size_t blockStride_ = 0;
    std::size_t maxBlocks_ = 0;
    std::size_t usedBlocks_ = 0;

    std::unique_ptr<std::byte[]> storage_;
    void* freeList_ = nullptr;
};

} // namespace memory
} // namespace duct
