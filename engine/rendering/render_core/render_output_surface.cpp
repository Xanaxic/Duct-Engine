#include "render_output_surface.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::render {

namespace {

[[nodiscard]] auto CapabilityForOutputKind(RenderOutputKind kind) -> RenderCapability {
    switch (kind) {
    case RenderOutputKind::Swapchain:
        return RenderCapability::SwapchainOutput;
    case RenderOutputKind::ViewportTexture:
        return RenderCapability::ViewportTextureOutput;
    case RenderOutputKind::Offscreen:
        return RenderCapability::OffscreenOutput;
    case RenderOutputKind::Capture:
        return RenderCapability::CaptureOutput;
    case RenderOutputKind::XRViewArray:
        return RenderCapability::XRViewArrayOutput;
    }
    return RenderCapability::OffscreenOutput;
}

[[nodiscard]] auto OutputKindName(RenderOutputKind kind) -> const char* {
    switch (kind) {
    case RenderOutputKind::Swapchain:
        return "Swapchain";
    case RenderOutputKind::ViewportTexture:
        return "ViewportTexture";
    case RenderOutputKind::Offscreen:
        return "Offscreen";
    case RenderOutputKind::Capture:
        return "Capture";
    case RenderOutputKind::XRViewArray:
        return "XRViewArray";
    }
    return "Unknown";
}

[[nodiscard]] auto ValidateCommonOutput(const RenderOutputDesc& desc) -> Result<void> {
    if (!IsValid(desc.outputId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc: outputId must be non-empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.kind == RenderOutputKind::Swapchain && !IsValid(desc.surfaceId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc: swapchain output requires surfaceId",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': format must not be Undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.extent.width == 0 || desc.extent.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': extent width/height must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateViewportPolicy(const RenderOutputDesc& desc) -> Result<void> {
    if (desc.extentPolicy == RenderViewportExtentPolicy::OneFrameLatencyViewport &&
        desc.kind != RenderOutputKind::ViewportTexture) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderOutputDesc '" + desc.outputId.value +
                "': OneFrameLatencyViewport is only valid for ViewportTexture outputs",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.kind == RenderOutputKind::Swapchain &&
        desc.extentPolicy == RenderViewportExtentPolicy::OneFrameLatencyViewport) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': swapchain output cannot use stale viewport extent",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateXRViewArray(const RenderOutputDesc& desc,
                                       const RenderCapabilityReport* capabilities) -> Result<void> {
    if (desc.kind != RenderOutputKind::XRViewArray) {
        if (desc.viewArray.views.size() > 1) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RenderOutputDesc '" + desc.outputId.value +
                                         "': non-XR output cannot declare multiple views",
                                     duct::ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }

    if (desc.viewArray.views.size() < 2) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': XRViewArray requires at least two views",
                                 duct::ErrorSubsystem::Rendering);
    }
    for (const RenderViewDesc& view : desc.viewArray.views) {
        if (!IsValid(view.viewportId)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "RenderOutputDesc '" + desc.outputId.value +
                                         "': XR view requires non-empty viewportId",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    if (desc.viewArray.requiresMultiview != true) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': XRViewArray must declare multiview requirement",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (capabilities != nullptr && !capabilities->Supports(RenderCapability::Multiview)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': XRViewArray requires negotiated Multiview capability",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateRenderOutput(const RenderOutputDesc& desc, const RenderCapabilityReport* capabilities)
    -> Result<void> {
    if (auto result = ValidateCommonOutput(desc); result.IsErr()) {
        return result;
    }
    if (capabilities != nullptr && !capabilities->Supports(CapabilityForOutputKind(desc.kind))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': negotiated capabilities do not support output kind " +
                                     OutputKindName(desc.kind),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (auto result = ValidateViewportPolicy(desc); result.IsErr()) {
        return result;
    }
    return ValidateXRViewArray(desc, capabilities);
}

auto ValidateRenderOutputSet(const RenderOutputSetDesc& desc,
                             const RenderCapabilityReport* capabilities) -> Result<void> {
    if (desc.outputs.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputSetDesc: at least one output is required",
                                 duct::ErrorSubsystem::Rendering);
    }

    for (std::size_t i = 0; i < desc.outputs.size(); ++i) {
        const RenderOutputDesc& output = desc.outputs[i];
        if (auto result = ValidateRenderOutput(output, capabilities); result.IsErr()) {
            return result;
        }
        for (std::size_t j = i + 1; j < desc.outputs.size(); ++j) {
            if (output.outputId == desc.outputs[j].outputId) {
                return Result<void>::Err(ErrorCode::AlreadyExists,
                                         "RenderOutputSetDesc: duplicate outputId '" +
                                             output.outputId.value + "'",
                                         duct::ErrorSubsystem::Rendering);
            }
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::render
