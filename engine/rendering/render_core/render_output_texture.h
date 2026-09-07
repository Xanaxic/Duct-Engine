#pragma once

#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>

namespace duct::render {

// Persistent, UI-sampleable output owned by the frame target owner. Generation counts resource
// replacement only; it is not a successful-draw counter.
struct RenderOutputTexture {
    rhi::TextureHandle texture{};
    RenderExtent2D extent{};
    rhi::Format format = rhi::Format::Undefined;
    std::uint64_t generation = 0;
};

[[nodiscard]] inline auto IsValid(const RenderOutputTexture& output) noexcept -> bool {
    return output.texture.IsValid() && output.extent.width > 0 && output.extent.height > 0 &&
           output.format != rhi::Format::Undefined;
}

} // namespace duct::render
