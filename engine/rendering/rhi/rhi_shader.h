#pragma once

#include "rhi_types.h"

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace duct::rhi {

struct ShaderModuleDesc {
    ShaderStage stage = ShaderStage::Vertex;
    std::span<const std::byte> spirv;
    const char* debugName = nullptr;
};

// Validates SPIR-V: non-empty, 4-byte aligned, magic number.
[[nodiscard]] inline auto Validate(const ShaderModuleDesc& desc) -> Result<void> {
    if (desc.spirv.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ShaderModuleDesc: spirv must not be empty");
    }
    if (desc.spirv.size() % 4 != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ShaderModuleDesc: spirv size must be 4-byte aligned");
    }
    if (desc.spirv.size() < 4) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ShaderModuleDesc: spirv too small for magic number");
    }
    // SPIR-V magic number: 0x07230203
    const std::uint32_t magic = 0x07230203;
    std::uint32_t fileMagic = 0;
    std::memcpy(&fileMagic, desc.spirv.data(), sizeof(fileMagic));
    if (fileMagic != magic) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ShaderModuleDesc: invalid SPIR-V magic number");
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi
