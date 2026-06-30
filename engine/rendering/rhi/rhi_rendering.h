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

enum class RenderingTransitionPolicy : std::uint8_t {
    Automatic,
    External,
};

struct TextureSubresourceRange {
    std::uint32_t baseMipLevel = 0;
    std::uint32_t mipLevelCount = 0;
    std::uint32_t baseArrayLayer = 0;
    std::uint32_t arrayLayerCount = 0;
};

enum class ResourceBarrierKind : std::uint8_t {
    Texture,
    Buffer,
    AccelerationStructure,
};

struct ResourceBarrierDesc {
    ResourceBarrierKind kind = ResourceBarrierKind::Texture;
    RenderingAttachmentTarget texture{};
    TextureSubresourceRange textureRange{};
    BufferHandle buffer{};
    AccelerationStructureHandle accelerationStructure{};
    ResourceState before = ResourceState::Undefined;
    ResourceState after = ResourceState::Undefined;
    const char* debugName = nullptr;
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

// Depth attachment for dynamic rendering.
// target.kind must be Texture; Swapchain is invalid for depth.
struct RenderingDepthAttachment {
    RenderingAttachmentTarget target{};
    Format format = Format::Undefined;
    float clearDepth = 1.0f;
    LoadOp loadOp = LoadOp::Clear;
    StoreOp storeOp = StoreOp::DontCare;
    ResourceState finalState = ResourceState::DepthWrite;
};

// Rendering info passed to BeginRendering.
// hasDepth = false keeps the exact current color-only behavior.
struct RenderingInfo {
    RenderingColorAttachment colorAttachment{};
    bool hasDepth = false;
    RenderingDepthAttachment depthAttachment{};
    std::uint32_t renderWidth = 0;
    std::uint32_t renderHeight = 0;
    RenderingTransitionPolicy transitionPolicy = RenderingTransitionPolicy::Automatic;
};

} // namespace duct::rhi
