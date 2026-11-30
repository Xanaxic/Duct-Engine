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
#include <directx/d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <span>

namespace duct::rhi::d3d12 {

class PipelineLibrary;
class DeviceLostTracker;

struct GraphicsPipelinePersistence {
    PipelineLibrary& library;
    DeviceLostTracker& lost;
    const core::Sha256Digest& layout;
    const rhi::GraphicsPipelineDesc& recipe;
};

struct GraphicsPipelineDesc {
    const ShaderModule* vertexShader = nullptr;
    const ShaderModule* fragmentShader = nullptr;
    const RootSignature* rootSignature = nullptr;
    Format colorAttachmentFormat = Format::Undefined;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    std::span<const VertexBufferLayoutDesc> vertexBuffers{};
    DepthStencilState depthStencil{};
    ColorBlendState colorBlend{};
    FillMode fillMode = FillMode::Solid;
    CullMode cullMode = CullMode::None;
    FrontFace frontFace = FrontFace::CounterClockwise;
    const char* debugName = nullptr;
    bool enableDebugLabels = true;
};

class GraphicsPipeline {
  public:
    GraphicsPipeline() noexcept = default;

    GraphicsPipeline(const GraphicsPipeline&) = delete;
    auto operator=(const GraphicsPipeline&) -> GraphicsPipeline& = delete;
    GraphicsPipeline(GraphicsPipeline&&) noexcept = default;
    auto operator=(GraphicsPipeline&&) noexcept -> GraphicsPipeline& = default;

    [[nodiscard]] static auto Create(ID3D12Device& device, const GraphicsPipelineDesc& desc,
                                     const GraphicsPipelinePersistence* persistence = nullptr)
        -> Result<GraphicsPipeline>;

    [[nodiscard]] auto Native() const noexcept -> ID3D12PipelineState* {
        return pipelineState_.Get();
    }

    [[nodiscard]] auto IsValid() const noexcept -> bool { return pipelineState_ != nullptr; }

  private:
    explicit GraphicsPipeline(Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState);

    Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState_;
};

} // namespace duct::rhi::d3d12
