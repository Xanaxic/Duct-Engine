#pragma once

#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

namespace duct::rhi::vulkan {

[[nodiscard]] auto ToVkImageLayout(ResourceState state) noexcept -> VkImageLayout;
[[nodiscard]] auto PipelineStageForLayout2(VkImageLayout layout) noexcept
    -> VkPipelineStageFlags2;
[[nodiscard]] auto AccessMaskForLayout2(VkImageLayout layout) noexcept -> VkAccessFlags2;
[[nodiscard]] auto PipelineStageForLayout(VkImageLayout layout) noexcept -> VkPipelineStageFlags;
[[nodiscard]] auto AccessMaskForLayout(VkImageLayout layout) noexcept -> VkAccessFlags;

} // namespace duct::rhi::vulkan
