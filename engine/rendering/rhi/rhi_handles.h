#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace duct::rhi {

// Typed RHI handles with generation+index invalidation.
// These are lightweight value types — trivially copyable, NOT owning GPU resources.
// The backend registry increments generation on destroy; stale handles are rejected on lookup.

// clang-format off -- reason: DUCT_RHI_HANDLE macro body uses aligned backslash continuation; clang-format would collapse the alignment and make the macro unreadable

#define DUCT_RHI_HANDLE(Type)                                                                      \
    struct Type {                                                                                  \
        static constexpr std::uint32_t kInvalidIndex = 0xFFFFFFFF;                                 \
                                                                                                   \
        std::uint32_t index = kInvalidIndex;                                                       \
        std::uint32_t generation = 0;                                                              \
                                                                                                   \
        Type() noexcept = default;                                                                 \
        Type(std::uint32_t idx, std::uint32_t gen) noexcept : index(idx), generation(gen) {}       \
                                                                                                   \
        [[nodiscard]] bool IsValid() const noexcept { return index != kInvalidIndex; }             \
        void Reset() noexcept { index = kInvalidIndex; }                                           \
        explicit operator bool() const noexcept { return IsValid(); }                              \
                                                                                                   \
        auto operator==(const Type& other) const noexcept -> bool {                                \
            return index == other.index && generation == other.generation;                         \
        }                                                                                          \
        auto operator!=(const Type& other) const noexcept -> bool { return !(*this == other); }    \
    };                                                                                             \
                                                                                                   \
    [[nodiscard]] inline std::size_t Hash(const Type& h) noexcept {                                \
        auto combined =                                                                            \
            static_cast<std::uint64_t>(h.generation) << 32 | static_cast<std::uint64_t>(h.index);  \
        return static_cast<std::size_t>(combined * 0x9E3779B97F4A7C15ULL >> 16);                   \
    }

DUCT_RHI_HANDLE(BufferHandle)
DUCT_RHI_HANDLE(TextureHandle)
DUCT_RHI_HANDLE(SamplerHandle)
DUCT_RHI_HANDLE(ShaderHandle)
DUCT_RHI_HANDLE(PipelineHandle)
DUCT_RHI_HANDLE(BindGroupHandle)
DUCT_RHI_HANDLE(BindGroupLayoutHandle)
DUCT_RHI_HANDLE(CommandListHandle)
DUCT_RHI_HANDLE(BackingBlockHandle)
DUCT_RHI_HANDLE(AccelerationStructureHandle)
DUCT_RHI_HANDLE(PresentationTargetHandle)
DUCT_RHI_HANDLE(TimestampQueryPoolHandle)

#undef DUCT_RHI_HANDLE

// clang-format on

// Build and binding APIs reject AS handles from another device or backend.
[[nodiscard]] inline auto NextAccelerationStructureGeneration() noexcept -> std::uint32_t {
    static std::atomic_uint32_t next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

} // namespace duct::rhi
