#pragma once

#include "rhi_bind_group.h"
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
    PresentationTarget,
    Texture,
};

struct RenderingAttachmentTarget {
    RenderingAttachmentTargetKind kind = RenderingAttachmentTargetKind::PresentationTarget;
    PresentationTargetHandle presentationTarget{};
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
    // Memory-reuse hazard between two placed resources sharing one backing block range. Distinct
    // from Texture/Buffer/AccelerationStructure barriers: it does NOT carry before/after
    // ResourceState (aliasing is a memory hazard, not a state transition) and instead carries a
    // ResourceAliasingBarrierDesc identifying the backing range plus the before/after resource
    // refs. Issued before the first use of a reused range; the "before" ref may be invalid when
    // the slot is fresh.
    Aliasing,
};

// A placed resource participating in an aliasing barrier. The "before" ref of a fresh slot is
// allowed to be invalid (kind == None); the "after" ref must identify exactly one placed
// Texture/Buffer handle.
enum class AliasedResourceKind : std::uint8_t {
    None,
    Buffer,
    Texture,
};

struct AliasedResourceRef {
    AliasedResourceKind kind = AliasedResourceKind::None;
    BufferHandle buffer{};
    TextureHandle texture{};

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool {
        return kind != AliasedResourceKind::None;
    }
};

// Descriptor for ResourceBarrierKind::Aliasing. Identifies a backing block range plus the
// resource exiting that range ("before", invalid-allowed for a fresh slot) and the resource
// taking it over ("after"). Handles are placed Texture/Buffer identifiers. The backend emits a
// real aliasing barrier (D3D12_RESOURCE_BARRIER_TYPE_ALIASING / VkImageMemoryBarrier2 with
// oldLayout=UNDEFINED, conservative src/dst scopes). Queue-family ownership transfer remains
// unsupported; cross-queue alias pairs must be rejected by the planner before reaching the
// barrier emission path.
struct ResourceAliasingBarrierDesc {
    BackingBlockHandle backingBlock{};
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
    AliasedResourceRef before{}; // invalid-allowed
    AliasedResourceRef after{};
    const char* debugName = nullptr;
};

struct ResourceBarrierDesc {
    ResourceBarrierKind kind = ResourceBarrierKind::Texture;
    RenderingAttachmentTarget texture{};
    TextureSubresourceRange textureRange{};
    BufferHandle buffer{};
    AccelerationStructureHandle accelerationStructure{};
    ResourceState before = ResourceState::Undefined;
    ResourceState after = ResourceState::Undefined;
    // Used only when that side's Vulkan layout is shader-read. Fragment keeps the previous
    // stage for callers that leave a mask unset.
    ShaderStageMask shaderReadSrcStages = ShaderStageMask::Fragment;
    ShaderStageMask shaderReadDstStages = ShaderStageMask::Fragment;
    // Valid only when kind == Aliasing. Texture/Buffer/AccelerationStructure/before/after fields
    // must be left at their defaults for aliasing barriers.
    ResourceAliasingBarrierDesc aliasing{};
    // Both halves of an exclusive-resource handoff carry the same before/after states and
    // whole-resource range. The acquire submission waits for the release queue point.
    GpuQueueClass releaseQueue = GpuQueueClass::Graphics;
    GpuQueueClass acquireQueue = GpuQueueClass::Graphics;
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
// target.kind must be Texture; PresentationTarget is invalid for depth.
struct RenderingDepthAttachment {
    RenderingAttachmentTarget target{};
    Format format = Format::Undefined;
    float clearDepth = 1.0f;
    LoadOp loadOp = LoadOp::Clear;
    StoreOp storeOp = StoreOp::DontCare;
    ResourceState finalState = ResourceState::DepthWrite;
};

// Rendering info passed to BeginRendering.
// Depth-only rendering uses hasColor = false and hasDepth = true.
struct RenderingInfo {
    RenderingColorAttachment colorAttachment{};
    bool hasColor = true;
    bool hasDepth = false;
    RenderingDepthAttachment depthAttachment{};
    std::uint32_t renderWidth = 0;
    std::uint32_t renderHeight = 0;
    RenderingTransitionPolicy transitionPolicy = RenderingTransitionPolicy::Automatic;
};

} // namespace duct::rhi
