#pragma once

#include "engine/core/error/result.h"
#include "rhi_handles.h"
#include "rhi_resource_desc.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace duct::rhi {

enum class BindingType : std::uint8_t {
    UniformBuffer,
    CombinedImageSampler,
    StorageBuffer,
    ReadOnlyStorageBuffer,
    StorageTexture,
    AccelerationStructure,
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
    // Structured buffer bindings use the element size in bytes.
    std::uint32_t stride = 0;
};

[[nodiscard]] inline auto ValidateStorageBinding(const BufferBinding& binding,
                                                 const BufferInfo& info) -> Result<void> {
    if (!HasAnyFlag(info.usage, BufferUsage::Storage) || info.memoryUsage != MemoryUsage::GpuOnly ||
        binding.stride == 0 || binding.stride > 2048 || binding.stride % 4 != 0 ||
        binding.offset % binding.stride != 0 || binding.range == 0 ||
        binding.range % binding.stride != 0 || binding.offset > info.size ||
        binding.range > info.size - binding.offset ||
        binding.range / binding.stride > (std::numeric_limits<std::uint32_t>::max)()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StorageBuffer: requires GPU-only Storage usage and an in-bounds "
                                 "structured range (4-byte aligned stride, at most 2048 bytes)",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

struct CombinedImageSamplerBinding {
    TextureHandle texture;
    SamplerHandle sampler;
};

enum class StorageTextureAccess : std::uint8_t { Write = 0, ReadWrite = 1 };

struct StorageTextureBinding {
    TextureHandle texture;
    std::uint32_t baseMipLevel = 0;
    StorageTextureAccess access = StorageTextureAccess::Write;
};

[[nodiscard]] inline auto ValidateStorageTextureBinding(const StorageTextureBinding& binding,
                                                        const TextureInfo& info) -> Result<void> {
    if (!HasAnyFlag(info.usage, TextureUsage::Storage) || binding.baseMipLevel >= info.mipLevels ||
        (binding.access != StorageTextureAccess::Write &&
         binding.access != StorageTextureAccess::ReadWrite)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            std::string("StorageTexture binding for ") + FormatName(info.format) +
                " requires Storage usage, a valid access mode and an in-range mip",
            ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

struct BindGroupWrite {
    BindGroupHandle bindGroup;
    std::uint32_t binding = 0;
    // Each write updates one element. Unwritten elements are retained; every element used by
    // a shader must be initialized before binding. Scalar bindings use element zero.
    std::uint32_t arrayElement = 0;
    BindingType type = BindingType::UniformBuffer;
    BufferBinding buffer{};
    CombinedImageSamplerBinding image{};
    StorageTextureBinding storageTexture{};
    AccelerationStructureHandle accelerationStructure{};
};

// Validation
[[nodiscard]] inline auto Validate(const BindGroupLayoutEntry& desc) -> Result<void> {
    switch (desc.type) {
    case BindingType::UniformBuffer:
    case BindingType::CombinedImageSampler:
    case BindingType::StorageBuffer:
    case BindingType::ReadOnlyStorageBuffer:
    case BindingType::StorageTexture:
    case BindingType::AccelerationStructure:
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BindGroupLayoutEntry: unsupported binding type",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.type == BindingType::StorageBuffer && desc.stages != ShaderStageMask::Compute) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StorageBuffer: only the Compute stage is supported",
                                 ErrorSubsystem::Rendering);
    }
    if (desc.type == BindingType::StorageTexture && desc.stages != ShaderStageMask::Compute) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StorageTexture: only the Compute stage is supported",
                                 ErrorSubsystem::Rendering);
    }
    if (desc.type == BindingType::ReadOnlyStorageBuffer && desc.stages != ShaderStageMask::Vertex &&
        desc.stages != ShaderStageMask::Fragment && desc.stages != ShaderStageMask::Compute) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ReadOnlyStorageBuffer: expected one shader stage",
                                 ErrorSubsystem::Rendering);
    }
    if (desc.type == BindingType::AccelerationStructure &&
        (desc.count != 1 || desc.stages != ShaderStageMask::Compute)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "AccelerationStructure: requires one Compute binding",
                                 ErrorSubsystem::Rendering);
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
            // Structured SRVs share the t namespace with the texture half of a sampler binding.
            const auto isUav = [](BindingType type) {
                return type == BindingType::StorageBuffer || type == BindingType::StorageTexture;
            };
            const auto isSrv = [](BindingType type) {
                return type == BindingType::CombinedImageSampler ||
                       type == BindingType::ReadOnlyStorageBuffer ||
                       type == BindingType::AccelerationStructure;
            };
            const bool sameNamespace = first.type == second.type ||
                                       (isUav(first.type) && isUav(second.type)) ||
                                       (isSrv(first.type) && isSrv(second.type));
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
