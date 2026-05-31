#include "engine/rendering/vulkan/vk_physical_device.h"

#include <cassert>

namespace {

using duct::rhi::vulkan::detail::SupportsD32SFloatDepthAttachment;

void TestD32DepthAttachmentSupportAcceptsDepthStencilFeature() {
    const VkFormatFeatureFlags features = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    assert(SupportsD32SFloatDepthAttachment(features));
}

void TestD32DepthAttachmentSupportIgnoresUnrelatedFeatures() {
    const VkFormatFeatureFlags features = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                          VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    assert(!SupportsD32SFloatDepthAttachment(features));
}

void TestD32DepthAttachmentSupportAcceptsMixedFeatures() {
    const VkFormatFeatureFlags features = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                          VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    assert(SupportsD32SFloatDepthAttachment(features));
}

} // namespace

int main() {
    TestD32DepthAttachmentSupportAcceptsDepthStencilFeature();
    TestD32DepthAttachmentSupportIgnoresUnrelatedFeatures();
    TestD32DepthAttachmentSupportAcceptsMixedFeatures();
    return 0;
}
