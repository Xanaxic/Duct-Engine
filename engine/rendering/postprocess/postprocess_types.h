#pragma once

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>

namespace duct::postprocess {

struct PostProcessImage {
    rhi::TextureHandle texture{};
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
    rhi::ResourceState initialState = rhi::ResourceState::Undefined;
};

} // namespace duct::postprocess
