#include "engine/rendering/vulkan/vk_physical_device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string_view>
#include <vector>

namespace {

using duct::rhi::vulkan::detail::SupportsDepthStencilAttachment;

TEST(VulkanPhysicalDevice, InlineRayQueryRequiresDeviceAddressExtensionsAndBothFeatures) {
    using duct::rhi::vulkan::detail::SupportsInlineRayQuery;
    EXPECT_FALSE(SupportsInlineRayQuery(false, true, VK_TRUE, VK_TRUE));
    EXPECT_FALSE(SupportsInlineRayQuery(true, false, VK_TRUE, VK_TRUE));
    EXPECT_FALSE(SupportsInlineRayQuery(true, true, VK_FALSE, VK_TRUE));
    EXPECT_FALSE(SupportsInlineRayQuery(true, true, VK_TRUE, VK_FALSE));
    EXPECT_TRUE(SupportsInlineRayQuery(true, true, VK_TRUE, VK_TRUE));
}

struct DeviceExtensionEnumerationScenario {
    VkResult countResult = VK_SUCCESS;
    VkResult listResult = VK_SUCCESS;
    std::vector<const char*> extensionNames;
    std::uint32_t countCalls = 0;
    std::uint32_t listCalls = 0;
};

DeviceExtensionEnumerationScenario* gDeviceExtensionEnumerationScenario = nullptr;

VKAPI_ATTR VkResult VKAPI_CALL
FakeEnumerateDeviceExtensionProperties(VkPhysicalDevice, const char*, std::uint32_t* propertyCount,
                                       VkExtensionProperties* properties) {
    auto& scenario = *gDeviceExtensionEnumerationScenario;
    if (properties == nullptr) {
        ++scenario.countCalls;
        *propertyCount = static_cast<std::uint32_t>(scenario.extensionNames.size());
        return scenario.countResult;
    }

    ++scenario.listCalls;
    if (scenario.listResult != VK_SUCCESS) {
        return scenario.listResult;
    }

    const std::uint32_t written =
        std::min(*propertyCount, static_cast<std::uint32_t>(scenario.extensionNames.size()));
    for (std::uint32_t index = 0; index < written; ++index) {
        const std::size_t length =
            std::min(std::strlen(scenario.extensionNames[index]),
                     static_cast<std::size_t>(VK_MAX_EXTENSION_NAME_SIZE - 1));
        std::memcpy(properties[index].extensionName, scenario.extensionNames[index], length);
        properties[index].extensionName[length] = '\0';
    }
    *propertyCount = written;
    return VK_SUCCESS;
}

class VulkanDeviceExtensionSupportTest : public ::testing::Test {
  protected:
    void SetUp() override { gDeviceExtensionEnumerationScenario = &scenario_; }
    void TearDown() override { gDeviceExtensionEnumerationScenario = nullptr; }

    DeviceExtensionEnumerationScenario scenario_;
};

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

TEST_F(VulkanDeviceExtensionSupportTest, ReturnsTrueWhenEnumerationContainsRequestedExtension) {
    scenario_.extensionNames = {VK_KHR_SWAPCHAIN_EXTENSION_NAME,
                                VK_EXT_MEMORY_BUDGET_EXTENSION_NAME};

    auto result = duct::rhi::vulkan::detail::DeviceExtensionSupported(
        VK_NULL_HANDLE, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        FakeEnumerateDeviceExtensionProperties);

    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap());
    EXPECT_EQ(scenario_.countCalls, 1U);
    EXPECT_EQ(scenario_.listCalls, 1U);
}

TEST_F(VulkanDeviceExtensionSupportTest, ReturnsFalseOnlyAfterSuccessfulEnumerationMiss) {
    scenario_.extensionNames = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};

    auto result = duct::rhi::vulkan::detail::DeviceExtensionSupported(
        VK_NULL_HANDLE, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        FakeEnumerateDeviceExtensionProperties);

    ASSERT_TRUE(result.IsOk());
    EXPECT_FALSE(result.Unwrap());
    EXPECT_EQ(scenario_.countCalls, 1U);
    EXPECT_EQ(scenario_.listCalls, 1U);
}

TEST_F(VulkanDeviceExtensionSupportTest, EmptySuccessfulEnumerationSkipsListCall) {
    auto result = duct::rhi::vulkan::detail::DeviceExtensionSupported(
        VK_NULL_HANDLE, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        FakeEnumerateDeviceExtensionProperties);

    ASSERT_TRUE(result.IsOk());
    EXPECT_FALSE(result.Unwrap());
    EXPECT_EQ(scenario_.countCalls, 1U);
    EXPECT_EQ(scenario_.listCalls, 0U);
}

TEST_F(VulkanDeviceExtensionSupportTest, CountFailurePreservesStructuredVulkanError) {
    scenario_.countResult = VK_ERROR_INITIALIZATION_FAILED;

    auto result = duct::rhi::vulkan::detail::DeviceExtensionSupported(
        VK_NULL_HANDLE, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        FakeEnumerateDeviceExtensionProperties);

    ASSERT_TRUE(result.IsErr());
    const auto& error = result.GetError();
    EXPECT_EQ(error.Code(), duct::ErrorCode::BackendFailure);
    EXPECT_EQ(error.Subsystem(), duct::ErrorSubsystem::Rendering);
    ASSERT_TRUE(error.NativeCode().has_value());
    EXPECT_EQ(error.NativeCode()->domain, duct::NativeErrorDomain::Vulkan);
    EXPECT_EQ(error.NativeCode()->value, VK_ERROR_INITIALIZATION_FAILED);
    EXPECT_NE(std::string_view(error.Origin().file_name()).find("vk_physical_device"),
              std::string_view::npos);
    EXPECT_EQ(scenario_.listCalls, 0U);
}

TEST_F(VulkanDeviceExtensionSupportTest, CountIncompleteIsAnError) {
    scenario_.countResult = VK_INCOMPLETE;

    auto result = duct::rhi::vulkan::detail::DeviceExtensionSupported(
        VK_NULL_HANDLE, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        FakeEnumerateDeviceExtensionProperties);

    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().NativeCode().has_value());
    EXPECT_EQ(result.GetError().NativeCode()->value, VK_INCOMPLETE);
    EXPECT_EQ(scenario_.listCalls, 0U);
}

TEST_F(VulkanDeviceExtensionSupportTest, ListFailurePreservesStructuredVulkanError) {
    scenario_.extensionNames = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    scenario_.listResult = VK_ERROR_OUT_OF_HOST_MEMORY;

    auto result = duct::rhi::vulkan::detail::DeviceExtensionSupported(
        VK_NULL_HANDLE, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        FakeEnumerateDeviceExtensionProperties);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::OutOfMemory);
    ASSERT_TRUE(result.GetError().NativeCode().has_value());
    EXPECT_EQ(result.GetError().NativeCode()->domain, duct::NativeErrorDomain::Vulkan);
    EXPECT_EQ(result.GetError().NativeCode()->value, VK_ERROR_OUT_OF_HOST_MEMORY);
}

TEST_F(VulkanDeviceExtensionSupportTest, ListIncompleteIsAnError) {
    scenario_.extensionNames = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    scenario_.listResult = VK_INCOMPLETE;

    auto result = duct::rhi::vulkan::detail::DeviceExtensionSupported(
        VK_NULL_HANDLE, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,
        FakeEnumerateDeviceExtensionProperties);

    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().NativeCode().has_value());
    EXPECT_EQ(result.GetError().NativeCode()->value, VK_INCOMPLETE);
}

} // namespace
