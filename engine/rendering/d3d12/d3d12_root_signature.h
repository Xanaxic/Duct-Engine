#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/d3d12/d3d12_shader.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_pipeline.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi::d3d12 {

enum class D3D12RootDescriptorTableKind : std::uint8_t {
    Cbv,
    Srv,
    Sampler,
};

struct D3D12RootDescriptorTable {
    D3D12RootDescriptorTableKind kind = D3D12RootDescriptorTableKind::Cbv;
    std::uint32_t rootParameterIndex = 0;
    std::uint32_t groupIndex = 0;
    std::uint32_t binding = 0;
    std::uint32_t registerSpace = 0;
    std::uint32_t shaderRegister = 0;
    std::uint32_t descriptorCount = 1;
    ShaderStageMask stages = ShaderStageMask::None;
};

struct D3D12RootConstantRange {
    std::uint32_t rootParameterIndex = 0;
    std::uint32_t shaderRegister = 0;
    std::uint32_t registerSpace = 0;
    std::uint32_t offsetBytes = 0;
    std::uint32_t sizeBytes = 0;
    std::uint32_t dwordCount = 0;
    ShaderStageMask stages = ShaderStageMask::None;
};

struct D3D12RootSignaturePlan {
    std::vector<D3D12RootDescriptorTable> tables;
    std::vector<D3D12RootConstantRange> rootConstants;
    std::uint32_t rootDwordCost = 0;
    std::uint32_t maxBindGroups = 0;
    std::uint32_t maxPushConstantBytes = 0;
};

struct D3D12RootSignatureDesc {
    std::span<const BindGroupLayoutDesc> bindGroupLayouts;
    std::span<const PushConstantRange> pushConstantRanges;
    std::span<const D3D12ShaderReflection> shaderReflections;
    const char* debugName = nullptr;
    bool enableDebugLabels = true;
};

[[nodiscard]] auto BuildD3D12RootSignaturePlan(const D3D12RootSignatureDesc& desc)
    -> Result<D3D12RootSignaturePlan>;
[[nodiscard]] auto ValidateD3D12RootSignatureCompatibility(const D3D12RootSignaturePlan& plan,
                                                           const D3D12ShaderReflection& reflection)
    -> Result<void>;

class D3D12RootSignature {
  public:
    D3D12RootSignature() noexcept = default;

    D3D12RootSignature(const D3D12RootSignature&) = delete;
    auto operator=(const D3D12RootSignature&) -> D3D12RootSignature& = delete;
    D3D12RootSignature(D3D12RootSignature&&) noexcept = default;
    auto operator=(D3D12RootSignature&&) noexcept -> D3D12RootSignature& = default;

    [[nodiscard]] static auto Create(ID3D12Device& device, const D3D12RootSignatureDesc& desc)
        -> Result<D3D12RootSignature>;

    [[nodiscard]] auto Native() const noexcept -> ID3D12RootSignature* {
        return rootSignature_.Get();
    }

    [[nodiscard]] const D3D12RootSignaturePlan& Plan() const noexcept { return plan_; }

    [[nodiscard]] auto IsValid() const noexcept -> bool { return rootSignature_ != nullptr; }

  private:
    D3D12RootSignature(Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature,
                       D3D12RootSignaturePlan plan);

    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;
    D3D12RootSignaturePlan plan_;
};

} // namespace duct::rhi::d3d12
