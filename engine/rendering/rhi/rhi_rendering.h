#pragma once

#include "rhi_handles.h"
#include "rhi_resource_desc.h"
#include "rhi_types.h"

#include <cstdint>

namespace duct::rhi {

// Viewport for rendering (Vulkan-style: origin at top-left, Y-down).
struct Viewport {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float minDepth = 0.0f;
    float maxDepth = 1.0f;
};

// Scissor rectangle in pixels.
struct ScissorRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

enum class RenderingAttachmentTargetKind : std::uint8_t {
    Swapchain,
    Texture,
};

struct RenderingAttachmentTarget {
    RenderingAttachmentTargetKind kind = RenderingAttachmentTargetKind::Swapchain;
    TextureHandle texture{};
};

// Color attachment for dynamic rendering.
struct RenderingColorAttachment {
    RenderingAttachmentTarget target{};
    // Format of the attachment (must match the image/pipeline format).
    Format format = Format::Undefined;
    // Clear color value (used when loadOp is Clear).
    ClearColor clearColor{};
    LoadOp loadOp = LoadOp::Clear;
    StoreOp storeOp = StoreOp::Store;
    ResourceState finalState = ResourceState::Present;
};

// Rendering info passed to BeginRendering.
// v0: single color attachment, no depth.
struct RenderingInfo {
    RenderingColorAttachment colorAttachment{};
    std::uint32_t renderWidth = 0;
    std::uint32_t renderHeight = 0;
};

} // namespace duct::rhi
