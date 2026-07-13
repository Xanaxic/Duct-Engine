#pragma once

#include "engine/core/error/result.h"
#include "rhi_handles.h"

#include <cstddef>
#include <cstdint>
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
    if (desc.count > 1) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BindGroupLayoutEntry: descriptor arrays require an explicit array contract",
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
    // Check for duplicate bindings
    for (std::size_t i = 0; i < desc.bindings.size(); ++i) {
        auto bindResult = Validate(desc.bindings[i]);
        if (bindResult.IsErr())
            return bindResult;
        for (std::size_t j = i + 1; j < desc.bindings.size(); ++j) {
            if (desc.bindings[i].binding == desc.bindings[j].binding) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BindGroupLayoutDesc: duplicate binding",
                                         duct::ErrorSubsystem::Rendering);
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi
