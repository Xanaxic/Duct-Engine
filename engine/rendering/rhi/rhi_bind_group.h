#pragma once

#include "engine/core/error/result.h"
#include "rhi_handles.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace duct::rhi {

enum class BindingType : std::uint8_t {
    UniformBuffer,
    CombinedImageSampler,
};

enum class ShaderStageMask : std::uint32_t {
    None = 0,
    Vertex = 1 << 0,
    Fragment = 1 << 1,
    Compute = 1 << 2,
};

[[nodiscard]] constexpr ShaderStageMask operator|(ShaderStageMask a, ShaderStageMask b) noexcept {
    return static_cast<ShaderStageMask>(static_cast<std::uint32_t>(a) |
                                        static_cast<std::uint32_t>(b));
}
[[nodiscard]] constexpr ShaderStageMask operator&(ShaderStageMask a, ShaderStageMask b) noexcept {
    return static_cast<ShaderStageMask>(static_cast<std::uint32_t>(a) &
                                        static_cast<std::uint32_t>(b));
}
[[nodiscard]] constexpr bool HasAnyFlag(ShaderStageMask value, ShaderStageMask flag) noexcept {
    return (value & flag) != ShaderStageMask::None;
}
[[nodiscard]] constexpr bool HasAllFlags(ShaderStageMask value, ShaderStageMask required) noexcept {
    return (value & required) == required;
}

struct BindGroupLayoutEntry {
    std::uint32_t binding = 0;
    BindingType type = BindingType::UniformBuffer;
    ShaderStageMask stages = ShaderStageMask::None;
    std::uint32_t count = 1;
};

struct BindGroupLayoutDesc {
    std::span<const BindGroupLayoutEntry> bindings;
    const char* debugName = nullptr;
};

struct BufferBinding {
    BufferHandle buffer;
    std::uint64_t offset = 0;
    std::uint64_t range = 0;
};

struct CombinedImageSamplerBinding {
    TextureHandle texture;
    SamplerHandle sampler;
};

struct BindGroupWrite {
    BindGroupHandle bindGroup;
    std::uint32_t binding = 0;
    // Each write updates one element. Unwritten elements are retained; every element used by
    // a shader must be initialized before binding. Scalar bindings use element zero.
    std::uint32_t arrayElement = 0;
    BindingType type = BindingType::UniformBuffer;
    BufferBinding buffer{};
    CombinedImageSamplerBinding image{};
};

// Validation
[[nodiscard]] inline auto Validate(const BindGroupLayoutEntry& desc) -> Result<void> {
    switch (desc.type) {
    case BindingType::UniformBuffer:
    case BindingType::CombinedImageSampler:
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindGroupLayoutEntry: unsupported binding type",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.count == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "BindGroupLayoutEntry: count must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.count - 1U > (std::numeric_limits<std::uint32_t>::max)() - desc.binding) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindGroupLayoutEntry: register range overflows",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.stages == ShaderStageMask::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindGroupLayoutEntry: stages must not be None",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto Validate(const BindGroupLayoutDesc& desc) -> Result<void> {
    if (desc.bindings.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindGroupLayoutDesc: bindings must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    for (const auto& entry : desc.bindings) {
        auto bindResult = Validate(entry);
        if (bindResult.IsErr()) {
            return bindResult;
        }
    }
    for (std::size_t i = 0; i < desc.bindings.size(); ++i) {
        const auto& first = desc.bindings[i];
        for (std::size_t j = i + 1; j < desc.bindings.size(); ++j) {
            const auto& second = desc.bindings[j];
            if (first.binding == second.binding) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BindGroupLayoutDesc: duplicate binding",
                                         duct::ErrorSubsystem::Rendering);
            }
            // UniformBuffer occupies b registers; CombinedImageSampler occupies both t and s.
            // These are the only supported types, so equal types share register namespaces.
            const bool sameNamespace = first.type == second.type;
            // D3D12 maps an exact Vertex/Fragment mask to VERTEX/PIXEL; all other masks map
            // to ALL. Disjoint RHI masks (e.g. Vertex|Fragment and Compute) can still conflict.
            const bool separateVisibility = (first.stages == ShaderStageMask::Vertex &&
                                             second.stages == ShaderStageMask::Fragment) ||
                                            (first.stages == ShaderStageMask::Fragment &&
                                             second.stages == ShaderStageMask::Vertex);
            const auto firstEnd = std::uint64_t{first.binding} + first.count;
            const auto secondEnd = std::uint64_t{second.binding} + second.count;
            if (sameNamespace && !separateVisibility && first.binding < secondEnd &&
                second.binding < firstEnd) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BindGroupLayoutDesc: overlapping register ranges",
                                         duct::ErrorSubsystem::Rendering);
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi
