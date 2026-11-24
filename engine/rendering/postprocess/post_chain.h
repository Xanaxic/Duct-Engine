#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/postprocess/bloom_pass.h"
#include "engine/rendering/postprocess/cas_pass.h"
#include "engine/rendering/postprocess/exposure_pass.h"
#include "engine/rendering/postprocess/postprocess_types.h"
#include "engine/rendering/postprocess/taa_pass.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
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
    const shader::Library* shaders = nullptr;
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
    [[nodiscard]] auto BindPhysicalized(const render::OutputId& outputId,
                                        rhi::TextureHandle sceneColor,
                                        const frame_graph::Physicalization& physical)
        -> Result<void>;
    [[nodiscard]] auto
    Build(frame_graph::Graph& frameGraph, const render::ColorGraphBinding& sceneColor,
          const render::ColorGraphBinding& displayColor, bool applyDisplayTransform = true,
          float exposure = 1.0F, std::uint32_t frameSlot = 0,
          frame_graph::ResourceHandle exposureBuffer = frame_graph::kInvalidResourceHandle,
          const BloomSettings& bloom = {}) -> Result<Image>;
    [[nodiscard]] auto
    AppendExposure(frame_graph::Graph& graph, const render::ColorGraphBinding& sceneColor,
                   rhi::FrameResourceContext frame, render::ExposureHistoryContext context,
                   bool frozen, ExposureReduction reduction) -> Result<frame_graph::ResourceHandle>;
    [[nodiscard]] auto TaaFrameIndex(const render::OutputId& output, render::Extent2D extent,
                                     const render::ExposureHistoryContext& context) const noexcept
        -> std::uint32_t;
    [[nodiscard]] auto AppendTaa(frame_graph::Graph& graph, const render::ColorGraphBinding& color,
                                 const render::DepthGraphBinding& depth,
                                 frame_graph::ResourceHandle motion,
                                 rhi::FrameResourceContext frame,
                                 const render::ExposureHistoryContext& context,
                                 float sharpness = 0.F) -> Result<render::ColorGraphBinding>;
    void ObserveTaaOff(const render::OutputId& output) noexcept;
    void ObserveManual(const render::OutputId& outputId);
    void EndFrame(bool submitted, rhi::GpuRetirementToken token) noexcept;
    [[nodiscard]] auto RetireView(const render::OutputId& outputId, rhi::GpuRetirementToken token)
        -> Result<void>;
    void DestroyResourcesOrFatal() noexcept;

    [[nodiscard]] auto HasPreparedTonemap() const noexcept -> bool;
    [[nodiscard]] auto OutputFormat() const noexcept -> rhi::Format;

  private:
    struct ViewInputs {
        std::vector<std::array<std::shared_ptr<TonemapInputBinding>, 4>> slots;
        std::vector<std::shared_ptr<BloomFrameSlot>> bloomSlots;
        TonemapInputBinding* active = nullptr;
        BloomFrameSlot* activeBloom = nullptr;
        BloomOutput bloomOutput{};
        rhi::GpuRetirementToken lastSubmission{};
    };
    struct ExposureHistory {
        rhi::BufferHandle buffer{};
        rhi::BindGroupHandle storage{};
        std::vector<ExposureHistogramInput> slots;
        rhi::GpuRetirementToken lastSubmission{};
        std::optional<render::ExposureHistoryKey> lastMeasured;
        std::optional<render::ExposureHistoryKey> pendingMeasurement;
        ExposureHistogramInput* activeHistogram = nullptr;
        bool pendingManual = false;
        bool pendingRead = false;
        bool resetPending = true;
    };
    [[nodiscard]] auto GetOrCreateViewInput(const render::OutputId& outputId, std::uint32_t slot,
                                            bool autoExposure, bool bloom)
        -> Result<std::shared_ptr<TonemapInputBinding>>;
    [[nodiscard]] auto RecreateTonemapResources(rhi::Format outputFormat) -> Result<void>;
    [[nodiscard]] auto EnsureTonemapVariant(bool automatic, bool bloom) -> Result<void>;
    [[nodiscard]] auto TonemapProgram(bool automatic, bool bloom) -> TonemapPassResources&;
    [[nodiscard]] auto BindInputs(const render::OutputId& outputId, rhi::TextureHandle sceneColor,
                                  const frame_graph::Physicalization* physical) -> Result<void>;
    [[nodiscard]] auto RetireTonemapInputs(ViewInputs& inputs, rhi::GpuRetirementToken token)
        -> Result<void>;
    [[nodiscard]] auto RetireExposure(ExposureHistory& history, rhi::GpuRetirementToken token)
        -> Result<void>;

    gpu_runtime::Runtime* gpuRuntime_ = nullptr;
    const shader::Library* shaders_ = nullptr;
    TonemapPassResources tonemapResources_{};
    TonemapPassResources autoTonemapResources_{};
    std::array<TonemapPassResources, 2> bloomTonemapResources_;
    BloomPass bloomPass_;
    TaaPass taaPass_;
    CasPass casPass_;
    ExposurePasses exposurePasses_;
    std::unordered_map<std::string, ViewInputs> viewInputs_;
    std::unordered_map<std::string, ExposureHistory> exposures_;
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
