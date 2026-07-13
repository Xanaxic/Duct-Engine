#pragma once

#include "rhi_types.h"

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace duct::rhi {

enum class ShaderBytecodeFormat : std::uint8_t {
    Undefined,
    Spirv,
    Dxil,
};

struct ShaderModuleDesc {
    ShaderBytecodeFormat format = ShaderBytecodeFormat::Undefined;
    ShaderStage stage = ShaderStage::Vertex;
    std::span<const std::byte> bytecode;
    const char* entryPoint = "main";
    const char* debugName = nullptr;
};

// Validates backend-neutral bytecode structure. Backend-specific compatibility is checked
// by the concrete device because accepted formats differ by backend.
[[nodiscard]] inline auto Validate(const ShaderModuleDesc& desc) -> Result<void> {
    if (desc.format == ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ShaderModuleDesc: bytecode format must be explicit",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.bytecode.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ShaderModuleDesc: bytecode must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.entryPoint == nullptr || desc.entryPoint[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ShaderModuleDesc: entryPoint must not be empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.format == ShaderBytecodeFormat::Spirv) {
        if (desc.bytecode.size() % 4 != 0) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ShaderModuleDesc: SPIR-V bytecode size must be 4-byte aligned",
                duct::ErrorSubsystem::Rendering);
        }
        if (desc.bytecode.size() < 4) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ShaderModuleDesc: SPIR-V bytecode too small for magic number",
                                     duct::ErrorSubsystem::Rendering);
        }
        const std::uint32_t magic = 0x07230203;
        std::uint32_t fileMagic = 0;
        std::memcpy(&fileMagic, desc.bytecode.data(), sizeof(fileMagic));
        if (fileMagic != magic) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ShaderModuleDesc: invalid SPIR-V magic number",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi
