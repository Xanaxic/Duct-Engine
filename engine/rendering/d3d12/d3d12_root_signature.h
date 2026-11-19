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
#include <directx/d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi::d3d12 {

enum class RootDescriptorTableKind : std::uint8_t {
    Cbv,
    Srv,
    Uav,
    Sampler,
};

struct RootDescriptorTable {
    RootDescriptorTableKind kind = RootDescriptorTableKind::Cbv;
    std::uint32_t rootParameterIndex = 0;
    std::uint32_t groupIndex = 0;
    std::uint32_t binding = 0;
    std::uint32_t registerSpace = 0;
    std::uint32_t shaderRegister = 0;
    std::uint32_t descriptorCount = 1;
    // Ordinary tables expose one binding (possibly an array); Frame SRVs span scalar bindings.
    bool consecutiveBindings = false;
    ShaderStageMask stages = ShaderStageMask::None;
};

struct RootConstantRange {
    std::uint32_t rootParameterIndex = 0;
    std::uint32_t shaderRegister = 0;
    std::uint32_t registerSpace = 0;
    std::uint32_t offsetBytes = 0;
    std::uint32_t sizeBytes = 0;
    std::uint32_t dwordCount = 0;
    ShaderStageMask stages = ShaderStageMask::None;
};

struct RootSignaturePlan {
    std::vector<RootDescriptorTable> tables;
    std::vector<RootConstantRange> rootConstants;
    std::uint32_t rootDwordCost = 0;
    std::uint32_t maxBindGroups = 0;
    std::uint32_t maxPushConstantBytes = 0;
};

struct RootSignatureDesc {
    std::span<const BindGroupLayoutDesc> bindGroupLayouts;
    std::span<const PushConstantRange> pushConstantRanges;
    std::span<const ShaderReflection> shaderReflections;
    const char* debugName = nullptr;
    bool enableDebugLabels = true;
};

inline constexpr std::uint32_t kFirstFramePixelSrvBinding = 2;

[[nodiscard]] auto FramePixelSrvCount(std::span<const BindGroupLayoutEntry> bindings) noexcept
    -> std::uint32_t;

[[nodiscard]] auto BuildRootSignaturePlan(const RootSignatureDesc& desc)
    -> Result<RootSignaturePlan>;
[[nodiscard]] auto ValidateRootSignatureCompatibility(const RootSignaturePlan& plan,
                                                      const ShaderReflection& reflection)
    -> Result<void>;

class RootSignature {
  public:
    RootSignature() noexcept = default;

    RootSignature(const RootSignature&) = delete;
    auto operator=(const RootSignature&) -> RootSignature& = delete;
    RootSignature(RootSignature&&) noexcept = default;
    auto operator=(RootSignature&&) noexcept -> RootSignature& = default;

    [[nodiscard]] static auto Create(ID3D12Device& device, const RootSignatureDesc& desc)
        -> Result<RootSignature>;

    [[nodiscard]] auto Native() const noexcept -> ID3D12RootSignature* {
        return rootSignature_.Get();
    }

    [[nodiscard]] const RootSignaturePlan& Plan() const noexcept { return plan_; }

    [[nodiscard]] auto IsValid() const noexcept -> bool { return rootSignature_ != nullptr; }

  private:
    RootSignature(Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature,
                  RootSignaturePlan plan);

    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;
    RootSignaturePlan plan_;
};

} // namespace duct::rhi::d3d12
