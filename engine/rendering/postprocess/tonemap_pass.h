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
    bool hasBloom = false;
};

struct TonemapPassResources {
    rhi::ShaderHandle vertexShader{};
    rhi::ShaderHandle fragmentShader{};
    rhi::BindGroupLayoutHandle bindGroupLayout{};
    rhi::SamplerHandle sceneColorSampler{};
    rhi::PipelineHandle pipelineLayout{};
    rhi::PipelineHandle pipeline{};
    rhi::Format outputFormat = rhi::Format::Undefined;
    bool autoExposure = false;
    bool hasBloom = false;
};

struct TonemapInputBinding {
    rhi::BindGroupHandle bindGroup{};
    rhi::TextureHandle boundSceneColor{};
    rhi::BufferHandle boundExposure{};
    bool autoExposure = false;
    rhi::TextureHandle boundBloom{};
};

struct StandaloneTonemapPass {
    TonemapPassResources program;
    TonemapInputBinding input;
};

struct TonemapPassDesc {
    Image hdrInput;
    Image ldrOutput;
    float exposure = 1.0f;
    bool applyDisplayTransform = true;
    std::string passName = "tonemap";
    frame_graph::ResourceHandle exposureBuffer = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle bloomTexture = frame_graph::kInvalidResourceHandle;
    float bloomScale = 0.0F;
};

[[nodiscard]] auto CreateTonemapProgram(gpu_runtime::Runtime& runtime,
                                        const TonemapPassCreateDesc& desc)
    -> Result<TonemapPassResources>;

[[nodiscard]] auto CreateTonemapInputBinding(gpu_runtime::Runtime& runtime,
                                             const TonemapPassResources& program,
                                             const char* debugName) -> Result<TonemapInputBinding>;

[[nodiscard]] auto CreateTonemapPassResources(gpu_runtime::Runtime& runtime,
                                              const TonemapPassCreateDesc& desc)
    -> Result<StandaloneTonemapPass>;

[[nodiscard]] auto BindTonemapPassInput(gpu_runtime::Runtime& runtime,
                                        const TonemapPassResources& program,
                                        TonemapInputBinding& input, rhi::TextureHandle sceneColor,
                                        rhi::BufferHandle exposure = {},
                                        rhi::TextureHandle bloom = {}) -> Result<void>;

[[nodiscard]] inline auto BindTonemapPassInput(gpu_runtime::Runtime& runtime,
                                               StandaloneTonemapPass& pass,
                                               rhi::TextureHandle sceneColor,
                                               rhi::BufferHandle exposure = {}) -> Result<void> {
    return BindTonemapPassInput(runtime, pass.program, pass.input, sceneColor, exposure);
}

[[nodiscard]] auto DestroyTonemapPassResources(gpu_runtime::Runtime& runtime,
                                               TonemapPassResources& program,
                                               rhi::GpuRetirementToken completedToken)
    -> Result<void>;

[[nodiscard]] auto DestroyTonemapPassResources(gpu_runtime::Runtime& runtime,
                                               StandaloneTonemapPass& pass,
                                               rhi::GpuRetirementToken completedToken)
    -> Result<void>;

[[nodiscard]] auto AddTonemapPass(frame_graph::Graph& graph, const TonemapPassResources& program,
                                  TonemapInputBinding& input, const TonemapPassDesc& desc)
    -> Result<Image>;

[[nodiscard]] inline auto AddTonemapPass(frame_graph::Graph& graph, StandaloneTonemapPass& pass,
                                         const TonemapPassDesc& desc) -> Result<Image> {
    return AddTonemapPass(graph, pass.program, pass.input, desc);
}

} // namespace duct::postprocess
