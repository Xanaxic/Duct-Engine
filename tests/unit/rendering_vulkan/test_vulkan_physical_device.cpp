#include "engine/rendering/vulkan/vk_physical_device.h"

#include <gtest/gtest.h>

namespace {

using duct::rhi::vulkan::detail::SupportsDepthStencilAttachment;

TEST(VulkanPhysicalDevice, DepthStencilAttachmentSupportAcceptsDepthStencilFeature) {
    const VkFormatFeatureFlags features = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    EXPECT_TRUE(SupportsDepthStencilAttachment(features));
}

TEST(VulkanPhysicalDevice, DepthStencilAttachmentSupportIgnoresUnrelatedFeatures) {
    const VkFormatFeatureFlags features =
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    EXPECT_TRUE(!SupportsDepthStencilAttachment(features));
}

TEST(VulkanPhysicalDevice, DepthStencilAttachmentSupportAcceptsMixedFeatures) {
    const VkFormatFeatureFlags features =
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    EXPECT_TRUE(SupportsDepthStencilAttachment(features));
}

} // namespace
