#include "engine/rendering/vulkan/vk_common.h"

#include <gtest/gtest.h>
#include <vulkan/vulkan.h>

TEST(VkCommonFormat, R16G16SFloatMapsToVkFormat) {
    EXPECT_EQ(duct::rhi::vulkan::ToVkFormat(duct::rhi::Format::R16G16_SFloat),
              VK_FORMAT_R16G16_SFLOAT);
}

TEST(VkCommonFormat, Rgba16fMapsToVkFormat) {
    EXPECT_EQ(duct::rhi::vulkan::ToVkFormat(duct::rhi::Format::R16G16B16A16_SFloat),
              VK_FORMAT_R16G16B16A16_SFLOAT);
}
