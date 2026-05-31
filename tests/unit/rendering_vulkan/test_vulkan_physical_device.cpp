#include "engine/rendering/vulkan/vk_physical_device.h"

#include <cassert>

namespace {

using duct::rhi::vulkan::detail::SupportsDepthStencilAttachment;

void TestDepthStencilAttachmentSupportAcceptsDepthStencilFeature() {
    const VkFormatFeatureFlags features = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    assert(SupportsDepthStencilAttachment(features));
}

void TestDepthStencilAttachmentSupportIgnoresUnrelatedFeatures() {
    const VkFormatFeatureFlags features = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                          VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    assert(!SupportsDepthStencilAttachment(features));
}

void TestDepthStencilAttachmentSupportAcceptsMixedFeatures() {
    const VkFormatFeatureFlags features = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                          VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    assert(SupportsDepthStencilAttachment(features));
}

} // namespace

int main() {
    TestDepthStencilAttachmentSupportAcceptsDepthStencilFeature();
    TestDepthStencilAttachmentSupportIgnoresUnrelatedFeatures();
    TestDepthStencilAttachmentSupportAcceptsMixedFeatures();
    return 0;
}
