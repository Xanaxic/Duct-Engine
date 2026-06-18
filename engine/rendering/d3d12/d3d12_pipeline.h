#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/d3d12/d3d12_root_signature.h"
#include "engine/rendering/d3d12/d3d12_shader.h"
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

#include <span>

namespace duct::rhi::d3d12 {

struct D3D12GraphicsPipelineProofDesc {
    const D3D12ShaderModule* vertexShader = nullptr;
    const D3D12ShaderModule* fragmentShader = nullptr;
    const D3D12RootSignature* rootSignature = nullptr;
    Format colorAttachmentFormat = Format::Undefined;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    std::span<const VertexBufferLayoutDesc> vertexBuffers{};
    DepthStencilState depthStencil{};
    ColorBlendState colorBlend{};
    const char* debugName = nullptr;
    bool enableDebugLabels = true;
};

// Backend-private D1 construction proof. It intentionally stops at creating a real
// ID3D12PipelineState; public RHIDevice integration remains outside B5.
class D3D12GraphicsPipelineProof {
  public:
    D3D12GraphicsPipelineProof() noexcept = default;

    D3D12GraphicsPipelineProof(const D3D12GraphicsPipelineProof&) = delete;
    auto operator=(const D3D12GraphicsPipelineProof&) -> D3D12GraphicsPipelineProof& = delete;
    D3D12GraphicsPipelineProof(D3D12GraphicsPipelineProof&&) noexcept = default;
    auto operator=(D3D12GraphicsPipelineProof&&) noexcept -> D3D12GraphicsPipelineProof& = default;

    [[nodiscard]] static auto Create(ID3D12Device& device,
                                     const D3D12GraphicsPipelineProofDesc& desc)
        -> Result<D3D12GraphicsPipelineProof>;

    [[nodiscard]] auto Native() const noexcept -> ID3D12PipelineState* {
        return pipelineState_.Get();
    }

    [[nodiscard]] auto IsValid() const noexcept -> bool {
        return pipelineState_ != nullptr;
    }

  private:
    explicit D3D12GraphicsPipelineProof(
        Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState);

    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState_;
};

} // namespace duct::rhi::d3d12
