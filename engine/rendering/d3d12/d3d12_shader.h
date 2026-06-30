#pragma once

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

enum class D3D12ShaderResourceKind : std::uint8_t {
    ConstantBuffer,
    TextureSrv,
    Sampler,
};

struct D3D12ShaderResourceBinding {
    std::string name;
    D3D12ShaderResourceKind kind = D3D12ShaderResourceKind::ConstantBuffer;
    std::uint32_t bindPoint = 0;
    std::uint32_t space = 0;
    std::uint32_t count = 0;
    ShaderStageMask stages = ShaderStageMask::None;
};

struct D3D12ShaderReflection {
    ShaderStage stage = ShaderStage::Vertex;
    std::string entryPoint;
    std::vector<D3D12ShaderResourceBinding> resources;

    struct InputParameter {
        std::string semanticName;
        std::uint32_t semanticIndex = 0;
        std::uint32_t registerIndex = 0;
        bool isSystemValue = false;
    };
    std::vector<InputParameter> inputs;
};

// D3D12 consumes shader bytecode directly at PSO creation time. This wrapper owns
// validated DXIL bytes plus the reflection data needed by root-signature and PSO validation.
class D3D12ShaderModule {
  public:
    D3D12ShaderModule() noexcept = default;

    [[nodiscard]] static auto Create(const ShaderModuleDesc& desc) -> Result<D3D12ShaderModule>;

    [[nodiscard]] auto Bytecode() const noexcept -> std::span<const std::byte> {
        return bytecode_;
    }

    [[nodiscard]] const D3D12ShaderReflection& Reflection() const noexcept {
        return reflection_;
    }

    [[nodiscard]] auto Stage() const noexcept -> ShaderStage {
        return reflection_.stage;
    }

    [[nodiscard]] auto EntryPoint() const noexcept -> const char* {
        return reflection_.entryPoint.c_str();
    }

    [[nodiscard]] auto IsValid() const noexcept -> bool {
        return !bytecode_.empty();
    }

  private:
    D3D12ShaderModule(std::vector<std::byte> bytecode, D3D12ShaderReflection reflection);

    std::vector<std::byte> bytecode_;
    D3D12ShaderReflection reflection_;
};

} // namespace duct::rhi::d3d12
