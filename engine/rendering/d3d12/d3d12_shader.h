#pragma once

#include "engine/rendering/rhi/rhi_pipeline_cache.h"

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::rhi::d3d12 {

enum class ShaderResourceKind : std::uint8_t {
    ConstantBuffer,
    TextureSrv,
    StorageBuffer,
    Sampler,
    ReadOnlyStorageBuffer,
    AccelerationStructure,
    StorageTexture,
};

struct ShaderResourceBinding {
    std::string name;
    ShaderResourceKind kind = ShaderResourceKind::ConstantBuffer;
    std::uint32_t bindPoint = 0;
    std::uint32_t space = 0;
    std::uint32_t count = 0;
    ShaderStageMask stages = ShaderStageMask::None;
    std::uint32_t dimension = 0;
    std::uint32_t returnType = 0;
};

struct ShaderReflection {
    ShaderStage stage = ShaderStage::Vertex;
    std::string entryPoint;
    std::vector<ShaderResourceBinding> resources;

    struct InputParameter {
        std::string semanticName;
        std::uint32_t semanticIndex = 0;
        std::uint32_t registerIndex = 0;
        bool isSystemValue = false;
        std::uint32_t componentType = 0;
        unsigned mask = 0;
    };
    std::vector<InputParameter> inputs;
};

// D3D12 consumes shader bytecode directly at PSO creation time. This wrapper owns
// validated DXIL bytes plus the reflection data needed by root-signature and PSO validation.
class ShaderModule {
  public:
    ShaderModule() noexcept = default;

    [[nodiscard]] static auto Create(const ShaderModuleDesc& desc) -> Result<ShaderModule>;

    [[nodiscard]] auto Bytecode() const noexcept -> std::span<const std::byte> { return bytecode_; }

    [[nodiscard]] const ShaderReflection& Reflection() const noexcept { return reflection_; }

    [[nodiscard]] auto Stage() const noexcept -> ShaderStage { return reflection_.stage; }

    [[nodiscard]] auto EntryPoint() const noexcept -> const char* {
        return reflection_.entryPoint.c_str();
    }

    [[nodiscard]] auto IsValid() const noexcept -> bool { return !bytecode_.empty(); }
    [[nodiscard]] auto Recipe() const noexcept -> PipelineShaderRecipe {
        return {Stage(), ShaderBytecodeFormat::Dxil, digest_, EntryPoint()};
    }

  private:
    ShaderModule(std::vector<std::byte> bytecode, ShaderReflection reflection);

    std::vector<std::byte> bytecode_;
    ShaderReflection reflection_;
    core::Sha256Digest digest_;
};

} // namespace duct::rhi::d3d12
