#pragma once

#include "engine/core/error/result.h"
#include "rhi_handles.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace duct::rhi {

enum class DescriptorType : std::uint8_t {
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

struct DescriptorBindingDesc {
    std::uint32_t binding = 0;
    DescriptorType type = DescriptorType::UniformBuffer;
    ShaderStageMask stages = ShaderStageMask::None;
    std::uint32_t count = 1;
};

struct DescriptorLayoutDesc {
    std::span<const DescriptorBindingDesc> bindings;
    const char* debugName = nullptr;
};

struct DescriptorBufferInfo {
    BufferHandle buffer;
    std::uint64_t offset = 0;
    std::uint64_t range = 0;
};

struct DescriptorImageInfo {
    TextureHandle texture;
    SamplerHandle sampler;
};

struct DescriptorWrite {
    DescriptorSetHandle set;
    std::uint32_t binding = 0;
    DescriptorType type = DescriptorType::UniformBuffer;
    DescriptorBufferInfo buffer{};
    DescriptorImageInfo image{};
};

// Validation
[[nodiscard]] inline auto Validate(const DescriptorBindingDesc& desc) -> Result<void> {
    if (desc.count == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DescriptorBindingDesc: count must be > 0");
    }
    if (desc.count > 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DescriptorBindingDesc: count > 1 not supported in v0");
    }
    if (desc.stages == ShaderStageMask::None) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DescriptorBindingDesc: stages must not be None");
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto Validate(const DescriptorLayoutDesc& desc) -> Result<void> {
    if (desc.bindings.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DescriptorLayoutDesc: bindings must not be empty");
    }
    // Check for duplicate bindings
    for (std::size_t i = 0; i < desc.bindings.size(); ++i) {
        auto bindResult = Validate(desc.bindings[i]);
        if (bindResult.IsErr())
            return bindResult;
        for (std::size_t j = i + 1; j < desc.bindings.size(); ++j) {
            if (desc.bindings[i].binding == desc.bindings[j].binding) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "DescriptorLayoutDesc: duplicate binding");
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi
