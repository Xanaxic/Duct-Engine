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
class Builder;
} // namespace duct::frame_graph

namespace duct::render {

// Color encodings as currently produced. These are distinct facts; they are not unified.
enum class ColorDomain : std::uint8_t {
    // SceneColor: R16G16B16A16_SFloat, linear HDR.
    SceneLinearHdr = 0,
    // ViewportTexture: R8G8B8A8_UNorm; scene lighting uses ACES 0-1 without sRGB encoding.
    // Numeric diagnostics (AO) bypass the display transform and store their linear 0-1 values.
    DisplayAcesUnorm,
    // Swapchain present encoding: Vulkan prefers sRGB formats + SRGB_NONLINEAR; D3D12 uses UNORM
    // storage with an sRGB RTV. The bound format is the acquired storage/view format.
    DisplaySwapchainSrgb,
};

// SceneDepth: preferred D32_SFloat then D16_UNorm; clear 1.0; CompareOp::Less.
enum class DepthConvention : std::uint8_t {
    ZeroToOneLessCompare = 0,
};

struct GraphBindingIdentity {
    FrameSerial frameSerial{};
    OutputId outputId{};
};

struct GraphTextureBinding {
    GraphBindingIdentity identity{};
    frame_graph::Scope scope{};
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    Extent2D extent{};
    rhi::Format format = rhi::Format::Undefined;
    std::uint32_t sampleCount = 1;
};

struct ColorGraphBinding {
    GraphTextureBinding texture{};
    ColorDomain colorDomain = ColorDomain::SceneLinearHdr;
};

struct DepthGraphBinding {
    GraphTextureBinding texture{};
    DepthConvention depthConvention = DepthConvention::ZeroToOneLessCompare;
};

[[nodiscard]] inline auto operator==(const GraphBindingIdentity& lhs,
                                     const GraphBindingIdentity& rhs) noexcept -> bool {
    return lhs.frameSerial == rhs.frameSerial && lhs.outputId == rhs.outputId;
}

[[nodiscard]] inline auto operator!=(const GraphBindingIdentity& lhs,
                                     const GraphBindingIdentity& rhs) noexcept -> bool {
    return !(lhs == rhs);
}

[[nodiscard]] inline auto IsValid(const GraphBindingIdentity& identity) noexcept -> bool {
    return identity.frameSerial.value != 0 && IsValid(identity.outputId);
}

[[nodiscard]] inline auto IsValid(const GraphTextureBinding& binding) noexcept -> bool {
    return IsValid(binding.identity) && binding.resource != frame_graph::kInvalidResourceHandle &&
           binding.extent.width > 0 && binding.extent.height > 0 &&
           binding.format != rhi::Format::Undefined && binding.sampleCount > 0;
}

[[nodiscard]] auto ColorDomainName(ColorDomain domain) noexcept -> std::string_view;
[[nodiscard]] auto DepthConventionName(DepthConvention convention) noexcept -> std::string_view;

[[nodiscard]] auto RequireColorBinding(const std::optional<ColorGraphBinding>& binding,
                                       const GraphBindingIdentity& expectedIdentity,
                                       ColorDomain expectedDomain, std::string_view semanticName)
    -> Result<ColorGraphBinding>;

[[nodiscard]] auto RequireDepthBinding(const std::optional<DepthGraphBinding>& binding,
                                       const GraphBindingIdentity& expectedIdentity,
                                       DepthConvention expectedConvention,
                                       std::string_view semanticName) -> Result<DepthGraphBinding>;

[[nodiscard]] auto RequireColorBinding(const std::optional<ColorGraphBinding>& binding,
                                       const GraphBindingIdentity& expectedIdentity,
                                       ColorDomain expectedDomain, rhi::Format expectedFormat,
                                       std::uint32_t expectedSampleCount,
                                       std::string_view semanticName) -> Result<ColorGraphBinding>;

[[nodiscard]] auto RequireDepthBinding(const std::optional<DepthGraphBinding>& binding,
                                       const GraphBindingIdentity& expectedIdentity,
                                       DepthConvention expectedConvention,
                                       rhi::Format expectedFormat,
                                       std::uint32_t expectedSampleCount,
                                       std::string_view semanticName) -> Result<DepthGraphBinding>;

[[nodiscard]] auto ValidateGraphTextureBinding(const frame_graph::Builder& builder,
                                               const GraphTextureBinding& binding,
                                               std::string_view semanticName) -> Result<void>;

} // namespace duct::render
