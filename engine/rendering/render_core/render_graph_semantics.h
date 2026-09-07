#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <optional>
#include <string_view>

namespace duct::frame_graph {
class FrameGraphBuilder;
} // namespace duct::frame_graph

namespace duct::render {

// Color encodings as currently produced. These are distinct facts; they are not unified.
enum class RenderColorDomain : std::uint8_t {
    // SceneColor: R16G16B16A16_SFloat, linear HDR.
    SceneLinearHdr = 0,
    // ViewportTexture: R8G8B8A8_UNorm storing ACES 0-1. The tonemap shader does not sRGB-encode.
    DisplayAcesUnorm,
    // Swapchain present encoding: Vulkan prefers sRGB formats + SRGB_NONLINEAR; D3D12 uses UNORM
    // storage with an sRGB RTV. The bound format is the acquired storage/view format.
    DisplaySwapchainSrgb,
};

// SceneDepth: preferred D32_SFloat then D16_UNorm; clear 1.0; CompareOp::Less.
enum class RenderDepthConvention : std::uint8_t {
    ZeroToOneLessCompare = 0,
};

struct RenderGraphBindingIdentity {
    RenderFrameSerial frameSerial{};
    RenderOutputId outputId{};
};

struct RenderGraphTextureBinding {
    RenderGraphBindingIdentity identity{};
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    RenderExtent2D extent{};
    rhi::Format format = rhi::Format::Undefined;
    std::uint32_t sampleCount = 1;
};

struct RenderColorGraphBinding {
    RenderGraphTextureBinding texture{};
    RenderColorDomain colorDomain = RenderColorDomain::SceneLinearHdr;
};

struct RenderDepthGraphBinding {
    RenderGraphTextureBinding texture{};
    RenderDepthConvention depthConvention = RenderDepthConvention::ZeroToOneLessCompare;
};

[[nodiscard]] inline auto operator==(const RenderGraphBindingIdentity& lhs,
                                     const RenderGraphBindingIdentity& rhs) noexcept -> bool {
    return lhs.frameSerial == rhs.frameSerial && lhs.outputId == rhs.outputId;
}

[[nodiscard]] inline auto operator!=(const RenderGraphBindingIdentity& lhs,
                                     const RenderGraphBindingIdentity& rhs) noexcept -> bool {
    return !(lhs == rhs);
}

[[nodiscard]] inline auto IsValid(const RenderGraphBindingIdentity& identity) noexcept -> bool {
    return identity.frameSerial.value != 0 && IsValid(identity.outputId);
}

[[nodiscard]] inline auto IsValid(const RenderGraphTextureBinding& binding) noexcept -> bool {
    return IsValid(binding.identity) && binding.resource != frame_graph::kInvalidResourceHandle &&
           binding.extent.width > 0 && binding.extent.height > 0 &&
           binding.format != rhi::Format::Undefined && binding.sampleCount > 0;
}

[[nodiscard]] auto ColorDomainName(RenderColorDomain domain) noexcept -> std::string_view;
[[nodiscard]] auto DepthConventionName(RenderDepthConvention convention) noexcept -> std::string_view;

[[nodiscard]] auto RequireColorBinding(const std::optional<RenderColorGraphBinding>& binding,
                                       const RenderGraphBindingIdentity& expectedIdentity,
                                       RenderColorDomain expectedDomain,
                                       std::string_view semanticName)
    -> Result<RenderColorGraphBinding>;

[[nodiscard]] auto RequireDepthBinding(const std::optional<RenderDepthGraphBinding>& binding,
                                       const RenderGraphBindingIdentity& expectedIdentity,
                                       RenderDepthConvention expectedConvention,
                                       std::string_view semanticName)
    -> Result<RenderDepthGraphBinding>;

[[nodiscard]] auto RequireColorBinding(const std::optional<RenderColorGraphBinding>& binding,
                                       const RenderGraphBindingIdentity& expectedIdentity,
                                       RenderColorDomain expectedDomain, rhi::Format expectedFormat,
                                       std::uint32_t expectedSampleCount,
                                       std::string_view semanticName)
    -> Result<RenderColorGraphBinding>;

[[nodiscard]] auto RequireDepthBinding(const std::optional<RenderDepthGraphBinding>& binding,
                                       const RenderGraphBindingIdentity& expectedIdentity,
                                       RenderDepthConvention expectedConvention,
                                       rhi::Format expectedFormat, std::uint32_t expectedSampleCount,
                                       std::string_view semanticName)
    -> Result<RenderDepthGraphBinding>;

[[nodiscard]] auto ValidateGraphTextureMatchesBinding(const frame_graph::FrameGraphBuilder& builder,
                                                      const RenderGraphTextureBinding& binding,
                                                      std::string_view semanticName)
    -> Result<void>;

} // namespace duct::render
