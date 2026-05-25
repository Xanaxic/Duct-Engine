#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/postprocess/postprocess_types.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <cstddef>
#include <span>

namespace duct::postprocess {

struct TonemapPassCreateDesc {
    std::span<const std::byte> vertexShaderSpirv{};
    std::span<const std::byte> fragmentShaderSpirv{};
    rhi::Format outputFormat = rhi::Format::Undefined;
};

struct TonemapPassResources {
    rhi::ShaderHandle vertexShader{};
    rhi::ShaderHandle fragmentShader{};
    rhi::DescriptorLayoutHandle descriptorLayout{};
    rhi::DescriptorSetHandle descriptorSet{};
    rhi::SamplerHandle sceneColorSampler{};
    rhi::TextureHandle boundSceneColor{};
    rhi::PipelineHandle pipelineLayout{};
    rhi::PipelineHandle pipeline{};
    rhi::Format outputFormat = rhi::Format::Undefined;
};

struct TonemapPassDesc {
    PostProcessImage hdrInput;
    PostProcessImage ldrOutput;
    float exposure = 1.0f;
};

[[nodiscard]] auto CreateTonemapPassResources(rhi::RHIDevice& device,
                                              const TonemapPassCreateDesc& desc)
    -> Result<TonemapPassResources>;

[[nodiscard]] auto BindTonemapPassInput(rhi::RHIDevice& device, TonemapPassResources& resources,
                                        rhi::TextureHandle sceneColor) -> Result<void>;

void DestroyTonemapPassResources(rhi::RHIDevice& device, TonemapPassResources& resources) noexcept;

[[nodiscard]] auto AddTonemapPass(frame_graph::FrameGraph& graph, TonemapPassResources& resources,
                                  const TonemapPassDesc& desc) -> Result<PostProcessImage>;

} // namespace duct::postprocess
