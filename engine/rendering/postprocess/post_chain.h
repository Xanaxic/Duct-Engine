#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/postprocess/postprocess_types.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::frame_graph {
class Graph;
} // namespace duct::frame_graph

namespace duct::gpu_runtime {
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::postprocess {

struct PostChainConfig {
    gpu_runtime::Runtime* gpuRuntime = nullptr;
    ShaderBytecodeView tonemapVertexShader{};
    ShaderBytecodeView tonemapFragmentShader{};
};

class PostChain final {
  public:
    PostChain() = default;
    PostChain(const PostChain&) = delete;
    auto operator=(const PostChain&) -> PostChain& = delete;
    PostChain(PostChain&&) = delete;
    auto operator=(PostChain&&) -> PostChain& = delete;

    [[nodiscard]] auto Configure(const PostChainConfig& config) -> Result<void>;
    [[nodiscard]] auto Prepare(rhi::Format outputFormat) -> Result<void>;
    [[nodiscard]] auto BindSceneColor(const render::OutputId& outputId,
                                      rhi::TextureHandle physicalizedSceneColor) -> Result<void>;
    [[nodiscard]] auto Build(frame_graph::Graph& frameGraph,
                             const render::ColorGraphBinding& sceneColor,
                             const render::ColorGraphBinding& displayColor,
                             bool applyDisplayTransform = true) -> Result<Image>;
    [[nodiscard]] auto RetireView(const render::OutputId& outputId, rhi::GpuRetirementToken token)
        -> Result<void>;
    void DestroyResourcesOrFatal() noexcept;

    [[nodiscard]] auto HasPreparedTonemap() const noexcept -> bool;
    [[nodiscard]] auto OutputFormat() const noexcept -> rhi::Format;

  private:
    [[nodiscard]] auto GetOrCreateViewInput(const render::OutputId& outputId)
        -> Result<TonemapPassResources*>;
    [[nodiscard]] auto RecreateTonemapResources(rhi::Format outputFormat) -> Result<void>;

    gpu_runtime::Runtime* gpuRuntime_ = nullptr;
    TonemapPassResources tonemapResources_{};
    std::unordered_map<std::string, std::shared_ptr<TonemapPassResources>> viewInputs_;
    std::vector<std::byte> tonemapVertexShaderBytecode_{};
    std::vector<std::byte> tonemapFragmentShaderBytecode_{};
    rhi::ShaderBytecodeFormat tonemapVertexShaderFormat_ = rhi::ShaderBytecodeFormat::Undefined;
    rhi::ShaderBytecodeFormat tonemapFragmentShaderFormat_ = rhi::ShaderBytecodeFormat::Undefined;
    std::string tonemapVertexEntryPoint_ = "main";
    std::string tonemapFragmentEntryPoint_ = "main";
    std::string tonemapVertexDebugName_;
    std::string tonemapFragmentDebugName_;
};

} // namespace duct::postprocess
