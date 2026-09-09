#include "render_output_surface.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::render {

namespace {

[[nodiscard]] auto CapabilityForOutputKind(OutputKind kind) -> Capability {
    switch (kind) {
    case OutputKind::Swapchain:
        return Capability::SwapchainOutput;
    case OutputKind::ViewportTexture:
        return Capability::ViewportTextureOutput;
    case OutputKind::Offscreen:
        return Capability::OffscreenOutput;
    case OutputKind::Capture:
        return Capability::CaptureOutput;
    case OutputKind::XRViewArray:
        return Capability::XRViewArrayOutput;
    }
    return Capability::OffscreenOutput;
}

[[nodiscard]] auto OutputKindName(OutputKind kind) -> const char* {
    switch (kind) {
    case OutputKind::Swapchain:
        return "Swapchain";
    case OutputKind::ViewportTexture:
        return "ViewportTexture";
    case OutputKind::Offscreen:
        return "Offscreen";
    case OutputKind::Capture:
        return "Capture";
    case OutputKind::XRViewArray:
        return "XRViewArray";
    }
    return "Unknown";
}

[[nodiscard]] auto ValidateCommonOutput(const OutputDesc& desc) -> Result<void> {
    if (!IsValid(desc.outputId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc: outputId must be non-empty",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.kind == OutputKind::Swapchain && !IsValid(desc.surfaceId)) {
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

[[nodiscard]] auto ValidateViewportPolicy(const OutputDesc& desc) -> Result<void> {
    if (desc.extentPolicy == ViewportExtentPolicy::OneFrameLatencyViewport &&
        desc.kind != OutputKind::ViewportTexture) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderOutputDesc '" + desc.outputId.value +
                "': OneFrameLatencyViewport is only valid for ViewportTexture outputs",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.kind == OutputKind::Swapchain &&
        desc.extentPolicy == ViewportExtentPolicy::OneFrameLatencyViewport) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': swapchain output cannot use stale viewport extent",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateXRViewArray(const OutputDesc& desc,
                                       const CapabilityReport* capabilities) -> Result<void> {
    if (desc.kind != OutputKind::XRViewArray) {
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
    for (const ViewDesc& view : desc.viewArray.views) {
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
    if (capabilities != nullptr && !capabilities->Supports(Capability::Multiview)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputDesc '" + desc.outputId.value +
                                     "': XRViewArray requires negotiated Multiview capability",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateOutput(const OutputDesc& desc, const CapabilityReport* capabilities)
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

auto ValidateOutputSet(const OutputSetDesc& desc,
                             const CapabilityReport* capabilities) -> Result<void> {
    if (desc.outputs.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderOutputSetDesc: at least one output is required",
                                 duct::ErrorSubsystem::Rendering);
    }

    for (std::size_t i = 0; i < desc.outputs.size(); ++i) {
        const OutputDesc& output = desc.outputs[i];
        if (auto result = ValidateOutput(output, capabilities); result.IsErr()) {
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
