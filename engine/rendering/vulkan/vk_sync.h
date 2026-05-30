#pragma once

// vk_sync.h — synchronization2 helpers for the Vulkan backend.
//
// Provides MakeImageBarrier2() and CmdImageBarrier2() to avoid copy-paste
// across the barrier sites in vk_device.cpp / vk_command_list.cpp.
// Intentionally minimal — not a general sync framework.
//
// Requires: VK_KHR_synchronization2 / Vulkan 1.3 (enabled in vk_device.cpp).

#include <cstdint>

#include <vulkan/vulkan.h>

namespace duct::rhi::vulkan {

// Build an explicit VkImageSubresourceRange for image barriers.
[[nodiscard]] inline constexpr VkImageSubresourceRange
ImageSubresourceRange(VkImageAspectFlags aspectMask,
                      std::uint32_t      baseMipLevel = 0,
                      std::uint32_t      levelCount = 1,
                      std::uint32_t      baseArrayLayer = 0,
                      std::uint32_t      layerCount = 1) noexcept {
    VkImageSubresourceRange range{};
    range.aspectMask     = aspectMask;
    range.baseMipLevel   = baseMipLevel;
    range.levelCount     = levelCount;
    range.baseArrayLayer = baseArrayLayer;
    range.layerCount     = layerCount;
    return range;
}

// Build a VkImageMemoryBarrier2 for a layout transition.
// Subresource range is explicit at the call site so depth/stencil, arrays,
// and mip chains cannot accidentally inherit color-only v0 defaults.
[[nodiscard]] inline VkImageMemoryBarrier2
MakeImageBarrier2(VkImage image,
                  VkImageLayout oldLayout,
                  VkImageLayout newLayout,
                  VkPipelineStageFlags2 srcStageMask,
                  VkAccessFlags2        srcAccessMask,
                  VkPipelineStageFlags2 dstStageMask,
                  VkAccessFlags2        dstAccessMask,
                  VkImageSubresourceRange subresourceRange) noexcept {
    VkImageMemoryBarrier2 b{};
    b.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask        = srcStageMask;
    b.srcAccessMask       = srcAccessMask;
    b.dstStageMask        = dstStageMask;
    b.dstAccessMask       = dstAccessMask;
    b.oldLayout           = oldLayout;
    b.newLayout           = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image               = image;
    b.subresourceRange    = subresourceRange;
    return b;
}

// Record a single image barrier via vkCmdPipelineBarrier2.
inline void CmdImageBarrier2(VkCommandBuffer cmd,
                              const VkImageMemoryBarrier2& barrier) noexcept {
    VkDependencyInfo dep{};
    dep.sType                   = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers    = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
}

} // namespace duct::rhi::vulkan
