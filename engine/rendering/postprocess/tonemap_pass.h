#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/postprocess/postprocess_types.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <cstddef>
#include <span>
#include <string>

namespace duct::gpu_runtime {
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::postprocess {

struct ShaderBytecodeView {
    rhi::ShaderBytecodeFormat format = rhi::ShaderBytecodeFormat::Undefined;
    std::span<const std::byte> bytecode{};
    const char* entryPoint = "main";
    const char* debugName = nullptr;
};

struct TonemapPassCreateDesc {
    ShaderBytecodeView vertexShader{};
    ShaderBytecodeView fragmentShader{};
    rhi::Format outputFormat = rhi::Format::Undefined;
    bool autoExposure = false;
};

struct TonemapPassResources {
    rhi::ShaderHandle vertexShader{};
    rhi::ShaderHandle fragmentShader{};
    rhi::BindGroupLayoutHandle bindGroupLayout{};
    rhi::BindGroupHandle bindGroup{};
    rhi::SamplerHandle sceneColorSampler{};
    rhi::TextureHandle boundSceneColor{};
    rhi::PipelineHandle pipelineLayout{};
    rhi::PipelineHandle pipeline{};
    rhi::Format outputFormat = rhi::Format::Undefined;
    bool autoExposure = false;
    rhi::BufferHandle boundExposure{};
};

struct TonemapPassDesc {
    Image hdrInput;
    Image ldrOutput;
    float exposure = 1.0f;
    bool applyDisplayTransform = true;
    std::string passName = "tonemap";
    frame_graph::ResourceHandle exposureBuffer = frame_graph::kInvalidResourceHandle;
};

[[nodiscard]] auto CreateTonemapPassResources(gpu_runtime::Runtime& runtime,
                                              const TonemapPassCreateDesc& desc)
    -> Result<TonemapPassResources>;

[[nodiscard]] auto BindTonemapPassInput(gpu_runtime::Runtime& runtime,
                                        TonemapPassResources& resources,
                                        rhi::TextureHandle sceneColor,
                                        rhi::BufferHandle exposure = {}) -> Result<void>;

[[nodiscard]] auto DestroyTonemapPassResources(gpu_runtime::Runtime& runtime,
                                               TonemapPassResources& resources,
                                               rhi::GpuRetirementToken completedToken)
    -> Result<void>;

[[nodiscard]] auto AddTonemapPass(frame_graph::Graph& graph, TonemapPassResources& resources,
                                  const TonemapPassDesc& desc) -> Result<Image>;

} // namespace duct::postprocess
