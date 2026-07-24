#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/postprocess/postprocess_types.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::frame_graph {
class FrameGraph;
class FrameGraphBuilder;
} // namespace duct::frame_graph

namespace duct::gpu_runtime {
class GpuRuntime;
} // namespace duct::gpu_runtime

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::render_pipeline_forward {

enum class ForwardViewportOutput : std::uint8_t;

inline constexpr rhi::Format kForwardSceneColorFormat = rhi::Format::R16G16B16A16_SFloat;
inline constexpr rhi::Format kForwardViewportColorFormat = rhi::Format::R8G8B8A8_UNorm;

struct ForwardFrameTargetManagerConfig {
    rhi::RHIDevice* device = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
    ForwardViewportOutput output{};
    rhi::Format sceneColorFormat = kForwardSceneColorFormat;
    rhi::Format sceneDepthFormat = rhi::Format::Undefined;
    rhi::Format viewportColorFormat = kForwardViewportColorFormat;
    rhi::ClearColor sceneColorClearValue{};
    rhi::ShaderBytecodeFormat tonemapVertexShaderFormat = rhi::ShaderBytecodeFormat::Undefined;
    rhi::ShaderBytecodeFormat tonemapFragmentShaderFormat = rhi::ShaderBytecodeFormat::Undefined;
    std::span<const std::byte> tonemapVertexShaderBytecode{};
    std::span<const std::byte> tonemapFragmentShaderBytecode{};
    std::string_view tonemapVertexEntryPoint = "main";
    std::string_view tonemapFragmentEntryPoint = "main";
};

class ForwardFrameTargetManager final {
  public:
    [[nodiscard]] auto Configure(const ForwardFrameTargetManagerConfig& config) -> Result<void>;

    [[nodiscard]] auto UpdateRenderTargets(std::uint32_t offscreenWidth,
                                           std::uint32_t offscreenHeight,
                                           std::uint32_t swapchainWidth,
                                           std::uint32_t swapchainHeight,
                                           rhi::Format swapchainFormat) -> Result<void>;
    void SetExtentsForResize(std::uint32_t offscreenWidth, std::uint32_t offscreenHeight,
                             std::uint32_t swapchainWidth, std::uint32_t swapchainHeight) noexcept;
    void SetSceneColorClearValue(rhi::ClearColor clearValue) noexcept;

    [[nodiscard]] auto EnsureFrameTargetsAndTonemap() -> Result<void>;
    [[nodiscard]] auto ImportSceneTargets(frame_graph::FrameGraphBuilder& builder,
                                          rhi::FrameResourceContext frameResource) -> Result<void>;
    [[nodiscard]] auto AddTonemapPass(frame_graph::FrameGraph& frameGraph,
                                      rhi::FrameResourceContext frameResource,
                                      const rhi::AcquiredPresentationTarget* presentationTarget,
                                      bool preservesSceneDepth)
        -> Result<postprocess::PostProcessImage>;

    void EndFrame(bool submitted) noexcept;
    void DestroyResourcesOrFatal() noexcept;

    [[nodiscard]] auto OffscreenWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto OffscreenHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SwapchainWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SwapchainHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SwapchainFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto SceneColorFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto SceneDepthFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto ViewportColorFormat() const noexcept -> rhi::Format;

    [[nodiscard]] auto SceneColor() const noexcept -> rhi::TextureHandle;
    [[nodiscard]] auto SceneColorWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SceneColorHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SceneColorResource() const noexcept -> frame_graph::ResourceHandle;

    [[nodiscard]] auto SceneDepthResource() const noexcept -> frame_graph::ResourceHandle;

    [[nodiscard]] auto ViewportColor() const noexcept -> rhi::TextureHandle;
    [[nodiscard]] auto ViewportColorWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto ViewportColorHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto ViewportColorResource() const noexcept -> frame_graph::ResourceHandle;

  private:
    [[nodiscard]] auto EnsureSceneColor() -> Result<void>;
    [[nodiscard]] auto EnsureSceneDepth() -> Result<void>;
    [[nodiscard]] auto EnsureViewportColor() -> Result<void>;
    [[nodiscard]] auto RecreateTonemapResources() -> Result<void>;
    [[nodiscard]] auto BindTonemapInput() -> Result<void>;

    void DestroySceneColor() noexcept;
    void DestroySceneDepth() noexcept;
    void DestroyViewportColor() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime_ = nullptr;
    ForwardViewportOutput output_{};

    rhi::TextureHandle sceneColor_;
    rhi::TextureHandle sceneDepth_;
    rhi::TextureHandle viewportColor_;
    frame_graph::ResourceHandle sceneColorResource_ = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle sceneDepthResource_ = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle viewportColorResource_ = frame_graph::kInvalidResourceHandle;

    std::uint32_t offscreenWidth_ = 0;
    std::uint32_t offscreenHeight_ = 0;
    std::uint32_t swapchainWidth_ = 0;
    std::uint32_t swapchainHeight_ = 0;
    rhi::Format swapchainFormat_ = rhi::Format::Undefined;
    rhi::Format sceneColorFormat_ = kForwardSceneColorFormat;
    rhi::Format sceneDepthFormat_ = rhi::Format::Undefined;
    rhi::Format viewportColorFormat_ = kForwardViewportColorFormat;
    rhi::ClearColor sceneColorClearValue_{};
    rhi::ClearColor createdSceneColorClearValue_{};

    std::uint32_t sceneColorWidth_ = 0;
    std::uint32_t sceneColorHeight_ = 0;
    std::uint32_t sceneDepthWidth_ = 0;
    std::uint32_t sceneDepthHeight_ = 0;
    std::uint32_t viewportColorWidth_ = 0;
    std::uint32_t viewportColorHeight_ = 0;
    rhi::ResourceState sceneColorState_ = rhi::ResourceState::Common;
    rhi::ResourceState sceneDepthState_ = rhi::ResourceState::Common;
    rhi::ResourceState viewportColorState_ = rhi::ResourceState::Common;

    bool hasPendingTargetStates_ = false;
    bool pendingFrameHasViewportColor_ = false;
    rhi::ResourceState pendingSceneColorState_ = rhi::ResourceState::Common;
    rhi::ResourceState pendingSceneDepthState_ = rhi::ResourceState::Common;
    rhi::ResourceState pendingViewportColorState_ = rhi::ResourceState::Common;

    postprocess::TonemapPassResources tonemapResources_;
    std::vector<std::byte> tonemapVertexShaderBytecode_;
    std::vector<std::byte> tonemapFragmentShaderBytecode_;
    rhi::ShaderBytecodeFormat tonemapVertexShaderFormat_ = rhi::ShaderBytecodeFormat::Undefined;
    rhi::ShaderBytecodeFormat tonemapFragmentShaderFormat_ = rhi::ShaderBytecodeFormat::Undefined;
    std::string tonemapVertexEntryPoint_ = "main";
    std::string tonemapFragmentEntryPoint_ = "main";
};

} // namespace duct::render_pipeline_forward
