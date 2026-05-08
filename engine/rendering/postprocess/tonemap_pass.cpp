#include "tonemap_pass.h"

#include "engine/rendering/frame_graph/frame_graph.h"

namespace duct::postprocess {

namespace {

[[nodiscard]] auto IsDefinedFormat(rhi::Format format) noexcept -> bool {
    return format != rhi::Format::Undefined;
}

} // namespace

auto AddTonemapPass(frame_graph::FrameGraph& graph,
                    const TonemapPassDesc& desc) -> Result<PostProcessImage> {
    // Validate hdrInput resource handle.
    if (desc.hdrInput.resource == frame_graph::kInvalidResourceHandle) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: hdrInput resource is invalid");
    }

    // Validate ldrOutput resource handle.
    if (desc.ldrOutput.resource == frame_graph::kInvalidResourceHandle) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: ldrOutput resource is invalid");
    }

    // Validate hdrInput dimensions.
    if (desc.hdrInput.width == 0 || desc.hdrInput.height == 0) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: hdrInput dimensions are zero");
    }

    // Validate ldrOutput dimensions.
    if (desc.ldrOutput.width == 0 || desc.ldrOutput.height == 0) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: ldrOutput dimensions are zero");
    }

    if (desc.hdrInput.width != desc.ldrOutput.width ||
        desc.hdrInput.height != desc.ldrOutput.height) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: input and output dimensions must match");
    }

    if (!IsDefinedFormat(desc.hdrInput.format)) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: hdrInput format is undefined");
    }

    if (!IsDefinedFormat(desc.ldrOutput.format)) {
        return Result<PostProcessImage>::Err(
            ErrorCode::InvalidData,
            "AddTonemapPass: ldrOutput format is undefined");
    }

    // Add a named FrameGraph pass with an empty implementation (placeholder).
    graph.AddPass(frame_graph::PassDesc{
        .name = "Tonemap",
        .type = frame_graph::PassType::Compute,
        .execute = [](frame_graph::ExecuteContext&) -> Result<void> {
            // Placeholder: no visual tonemapping yet.
            return Result<void>::Ok();
        },
    });

    return Result<PostProcessImage>::Ok(desc.ldrOutput);
}

} // namespace duct::postprocess
