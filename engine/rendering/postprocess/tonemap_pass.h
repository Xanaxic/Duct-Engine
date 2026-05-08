#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/postprocess/postprocess_types.h"

namespace duct::postprocess {

struct TonemapPassDesc {
    PostProcessImage hdrInput;
    PostProcessImage ldrOutput;
    float exposure = 1.0f;
};

/// Adds a named "Tonemap" pass to the Frame Graph.
/// Validates handle and dimension invariants on both input and output images.
/// Returns the ldrOutput PostProcessImage on success.
[[nodiscard]] auto AddTonemapPass(frame_graph::FrameGraph& graph,
                                  const TonemapPassDesc& desc) -> Result<PostProcessImage>;

} // namespace duct::postprocess
