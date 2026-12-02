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
#include <vector>

namespace duct::frame_graph {
class Builder;
} // namespace duct::frame_graph

namespace duct::gpu_runtime {
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::rhi {
class Device;
} // namespace duct::rhi

namespace duct::render_pipeline_forward {

enum class ViewportOutput : std::uint8_t;

inline constexpr rhi::Format kSceneColorFormat = rhi::Format::R16G16B16A16_SFloat;
inline constexpr rhi::Format kSceneViewNormalFormat = rhi::Format::R8G8B8A8_UNorm;
inline constexpr rhi::ClearColor kSceneViewNormalClear{0, 0, 0, 0};
inline constexpr rhi::Format kViewportColorFormat = rhi::Format::R8G8B8A8_UNorm;

struct FrameTargetsConfig {
    rhi::Device* device = nullptr;
    gpu_runtime::Runtime* gpuRuntime = nullptr;
    ViewportOutput output{};
    rhi::Format sceneColorFormat = kSceneColorFormat;
    rhi::Format sceneDepthFormat = rhi::Format::Undefined;
    rhi::Format viewportColorFormat = kViewportColorFormat;
    rhi::ClearColor sceneColorClearValue{};
};

class FrameTargets final {
  public:
    FrameTargets() = default;
    FrameTargets(const FrameTargets&) = delete;
    auto operator=(const FrameTargets&) -> FrameTargets& = delete;
    FrameTargets(FrameTargets&&) = delete;
    auto operator=(FrameTargets&&) -> FrameTargets& = delete;

    [[nodiscard]] auto Configure(const FrameTargetsConfig& config) -> Result<void>;

    [[nodiscard]] auto UpdateRenderTargets(std::uint32_t offscreenWidth,
                                           std::uint32_t offscreenHeight,
                                           std::uint32_t swapchainWidth,
                                           std::uint32_t swapchainHeight,
                                           rhi::Format swapchainFormat) -> Result<void>;
    void SetExtentsForResize(std::uint32_t offscreenWidth, std::uint32_t offscreenHeight,
                             std::uint32_t swapchainWidth, std::uint32_t swapchainHeight) noexcept;
    void SetSceneColorClearValue(rhi::ClearColor clearValue) noexcept;

    [[nodiscard]] auto EnsurePersistentTargets() -> Result<void>;
    [[nodiscard]] auto DeclareSceneTargets(frame_graph::Builder& builder,
                                           render::GraphBindingIdentity identity,
                                           bool depthNormalPrepass = false,
                                           bool depthReadback = false) -> Result<void>;
    [[nodiscard]] auto
    ImportDisplayOutput(frame_graph::Builder& builder, render::GraphBindingIdentity identity,
                        rhi::FrameResourceContext frameResource,
                        const rhi::AcquiredPresentationTarget* presentationTarget)
        -> Result<render::ColorGraphBinding>;

    void NotePendingDisplayContent() noexcept;
    void EndFrame(bool submitted) noexcept;
    void ClearPublishedGraphBindings() noexcept;
    [[nodiscard]] auto RetireResources(rhi::GpuRetirementToken token) -> Result<void>;
    [[nodiscard]] auto HasReplacedTextures() const noexcept -> bool {
        return !replacedTextures_.empty();
    }
    [[nodiscard]] auto RetireReplacedTextures(rhi::GpuRetirementToken token) -> Result<void>;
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

    [[nodiscard]] auto PersistentOutput() const noexcept -> std::optional<render::OutputTexture>;
    [[nodiscard]] auto HasCommittedContent() const noexcept -> bool;
    [[nodiscard]] auto HasPendingContent() const noexcept -> bool;

    [[nodiscard]] auto PublishedSceneColor() const noexcept
        -> std::optional<render::ColorGraphBinding>;
    [[nodiscard]] auto PublishedSceneDepth() const noexcept
        -> std::optional<render::DepthGraphBinding>;
    [[nodiscard]] auto PublishedSceneViewNormal() const noexcept
        -> std::optional<render::GraphTextureBinding>;
    [[nodiscard]] auto PublishedDisplayColor() const noexcept
        -> std::optional<render::ColorGraphBinding>;

  private:
    [[nodiscard]] auto EnsureViewportColor() -> Result<void>;
    void DestroyViewportColor() noexcept;

    rhi::Device* device_ = nullptr;
    gpu_runtime::Runtime* gpuRuntime_ = nullptr;
    ViewportOutput output_{};

    rhi::TextureHandle viewportColor_;
    std::vector<rhi::TextureHandle> replacedTextures_;
    std::uint64_t viewportColorGeneration_ = 0;

    std::optional<render::ColorGraphBinding> publishedSceneColor_;
    std::optional<render::DepthGraphBinding> publishedSceneDepth_;
    std::optional<render::GraphTextureBinding> publishedSceneViewNormal_;
    std::optional<render::ColorGraphBinding> publishedDisplayColor_;

    std::uint32_t offscreenWidth_ = 0;
    std::uint32_t offscreenHeight_ = 0;
    std::uint32_t swapchainWidth_ = 0;
    std::uint32_t swapchainHeight_ = 0;
    rhi::Format swapchainFormat_ = rhi::Format::Undefined;
    rhi::Format sceneColorFormat_ = kSceneColorFormat;
    rhi::Format sceneDepthFormat_ = rhi::Format::Undefined;
    rhi::Format viewportColorFormat_ = kViewportColorFormat;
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
