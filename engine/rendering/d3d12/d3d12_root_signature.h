#pragma once

#include "engine/core/hash/sha256.h"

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

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace duct::rhi::d3d12 {

struct DescriptorTablePlan {
    ShaderStageMask stages = ShaderStageMask::None;
    bool sampler = false;
    std::vector<BindGroupLayoutEntry> bindings;
    // Logical base in each conventional BindGroupRecord; combined view/sampler ranges share it.
    std::vector<std::size_t> bindingSlotBases;
    std::uint32_t descriptorCount = 0;
    DescriptorLayoutMode mode = DescriptorLayoutMode::Conventional;
};

using BindGroupTablePlan = std::vector<DescriptorTablePlan>;

struct RootDescriptorTable {
    std::uint32_t groupIndex = 0;
    std::uint32_t groupTableIndex = 0;
    std::uint32_t rootParameterIndex = 0;
    std::shared_ptr<const BindGroupTablePlan> group;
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
    std::span<const std::shared_ptr<const BindGroupTablePlan>> groupTables;
};

[[nodiscard]] auto BuildBindGroupTablePlan(const BindGroupLayoutDesc& desc)
    -> Result<std::shared_ptr<const BindGroupTablePlan>>;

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
    [[nodiscard]] auto Digest() const noexcept -> const core::Sha256Digest& { return digest_; }

    [[nodiscard]] auto IsValid() const noexcept -> bool { return rootSignature_ != nullptr; }

  private:
    RootSignature(Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature, RootSignaturePlan plan,
                  core::Sha256Digest digest);

    Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;
    RootSignaturePlan plan_;
    core::Sha256Digest digest_;
};

} // namespace duct::rhi::d3d12
