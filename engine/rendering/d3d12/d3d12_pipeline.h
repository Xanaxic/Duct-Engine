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

struct D3D12GraphicsPipelineDesc {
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

class D3D12GraphicsPipeline {
  public:
    D3D12GraphicsPipeline() noexcept = default;

    D3D12GraphicsPipeline(const D3D12GraphicsPipeline&) = delete;
    auto operator=(const D3D12GraphicsPipeline&) -> D3D12GraphicsPipeline& = delete;
    D3D12GraphicsPipeline(D3D12GraphicsPipeline&&) noexcept = default;
    auto operator=(D3D12GraphicsPipeline&&) noexcept -> D3D12GraphicsPipeline& = default;

    [[nodiscard]] static auto Create(ID3D12Device& device, const D3D12GraphicsPipelineDesc& desc)
        -> Result<D3D12GraphicsPipeline>;

    [[nodiscard]] auto Native() const noexcept -> ID3D12PipelineState* {
        return pipelineState_.Get();
    }

    [[nodiscard]] auto IsValid() const noexcept -> bool { return pipelineState_ != nullptr; }

  private:
    explicit D3D12GraphicsPipeline(Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState);

    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState_;
};

} // namespace duct::rhi::d3d12
