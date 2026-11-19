#pragma once

#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <utility>
#include <vulkan/vulkan.h>

namespace duct::rhi::vulkan {

[[nodiscard]] auto ToVkImageLayout(ResourceState state) noexcept -> VkImageLayout;
[[nodiscard]] auto PipelineStageForLayout2(VkImageLayout layout) noexcept -> VkPipelineStageFlags2;
[[nodiscard]] auto PipelineStageForLayout2(VkImageLayout layout,
                                           ShaderStageMask shaderReadStages) noexcept
    -> VkPipelineStageFlags2;
[[nodiscard]] auto AccessMaskForLayout2(VkImageLayout layout) noexcept -> VkAccessFlags2;

[[nodiscard]] auto BufferBarrierScope(ResourceState state,
                                      ShaderStageMask shaderReadStages) noexcept
    -> std::pair<VkPipelineStageFlags2, VkAccessFlags2>;

} // namespace duct::rhi::vulkan
