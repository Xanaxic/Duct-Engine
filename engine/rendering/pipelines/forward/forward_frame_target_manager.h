#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/render_core/render_output_texture.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <optional>

namespace duct::frame_graph {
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
};

class ForwardFrameTargetManager final {
  public:
    ForwardFrameTargetManager() = default;
    ForwardFrameTargetManager(const ForwardFrameTargetManager&) = delete;
    auto operator=(const ForwardFrameTargetManager&) -> ForwardFrameTargetManager& = delete;
    ForwardFrameTargetManager(ForwardFrameTargetManager&&) = delete;
    auto operator=(ForwardFrameTargetManager&&) -> ForwardFrameTargetManager& = delete;

    [[nodiscard]] auto Configure(const ForwardFrameTargetManagerConfig& config) -> Result<void>;

    [[nodiscard]] auto UpdateRenderTargets(std::uint32_t offscreenWidth,
                                           std::uint32_t offscreenHeight,
                                           std::uint32_t swapchainWidth,
                                           std::uint32_t swapchainHeight,
                                           rhi::Format swapchainFormat) -> Result<void>;
    void SetExtentsForResize(std::uint32_t offscreenWidth, std::uint32_t offscreenHeight,
                             std::uint32_t swapchainWidth, std::uint32_t swapchainHeight) noexcept;
    void SetSceneColorClearValue(rhi::ClearColor clearValue) noexcept;

    [[nodiscard]] auto EnsurePersistentTargets() -> Result<void>;
    [[nodiscard]] auto DeclareSceneTargets(frame_graph::FrameGraphBuilder& builder,
                                           render::RenderGraphBindingIdentity identity)
        -> Result<void>;
    [[nodiscard]] auto
    ImportDisplayOutput(frame_graph::FrameGraphBuilder& builder,
                        render::RenderGraphBindingIdentity identity,
                        rhi::FrameResourceContext frameResource,
                        const rhi::AcquiredPresentationTarget* presentationTarget)
        -> Result<render::RenderColorGraphBinding>;

    void NotePendingDisplayContent() noexcept;
    void EndFrame(bool submitted) noexcept;
    void ClearPublishedGraphBindings() noexcept;
    void DestroyResourcesOrFatal() noexcept;

    [[nodiscard]] auto OffscreenWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto OffscreenHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SwapchainWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SwapchainHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SwapchainFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto SceneColorFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto SceneDepthFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto ViewportColorFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto DisplayOutputFormat() const noexcept -> rhi::Format;

    [[nodiscard]] auto PersistentOutput() const noexcept
        -> std::optional<render::RenderOutputTexture>;
    [[nodiscard]] auto HasCommittedContent() const noexcept -> bool;
    [[nodiscard]] auto HasPendingContent() const noexcept -> bool;

    [[nodiscard]] auto PublishedSceneColor() const noexcept
        -> std::optional<render::RenderColorGraphBinding>;
    [[nodiscard]] auto PublishedSceneDepth() const noexcept
        -> std::optional<render::RenderDepthGraphBinding>;
    [[nodiscard]] auto PublishedDisplayColor() const noexcept
        -> std::optional<render::RenderColorGraphBinding>;

  private:
    [[nodiscard]] auto EnsureViewportColor() -> Result<void>;
    void DestroyViewportColor() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime_ = nullptr;
    ForwardViewportOutput output_{};

    rhi::TextureHandle viewportColor_;
    std::uint64_t viewportColorGeneration_ = 0;

    std::optional<render::RenderColorGraphBinding> publishedSceneColor_;
    std::optional<render::RenderDepthGraphBinding> publishedSceneDepth_;
    std::optional<render::RenderColorGraphBinding> publishedDisplayColor_;

    std::uint32_t offscreenWidth_ = 0;
    std::uint32_t offscreenHeight_ = 0;
    std::uint32_t swapchainWidth_ = 0;
    std::uint32_t swapchainHeight_ = 0;
    rhi::Format swapchainFormat_ = rhi::Format::Undefined;
    rhi::Format sceneColorFormat_ = kForwardSceneColorFormat;
    rhi::Format sceneDepthFormat_ = rhi::Format::Undefined;
    rhi::Format viewportColorFormat_ = kForwardViewportColorFormat;
    rhi::ClearColor sceneColorClearValue_{};

    std::uint32_t viewportColorWidth_ = 0;
    std::uint32_t viewportColorHeight_ = 0;
    rhi::ResourceState viewportColorState_ = rhi::ResourceState::Common;

    bool hasPendingViewportColorState_ = false;
    rhi::ResourceState pendingViewportColorState_ = rhi::ResourceState::Common;
    bool hasPendingContent_ = false;
    bool hasCommittedContent_ = false;
};

} // namespace duct::render_pipeline_forward
