#include "engine/rendering/vulkan/vk_debug.h"

#include <gtest/gtest.h>
#include <string_view>

namespace {

TEST(VulkanValidation, DisabledDoesNotRequireHostFacilities) {
    auto resolved = duct::rhi::vulkan::ResolveVulkanValidationActivation(
        duct::rhi::RHIValidationPolicy::Disabled, duct::rhi::vulkan::VulkanValidationAvailability{
                                                      .validationLayer = true,
                                                      .debugUtils = true,
                                                  });

    ASSERT_TRUE(resolved.IsOk());
    EXPECT_FALSE(resolved.Unwrap().validationLayer);
    EXPECT_FALSE(resolved.Unwrap().debugUtils);
    EXPECT_FALSE(resolved.Unwrap().persistentMessenger);
}

TEST(VulkanValidation, OptionalAllowsNoHostFacilities) {
    auto resolved = duct::rhi::vulkan::ResolveVulkanValidationActivation(
        duct::rhi::RHIValidationPolicy::Optional, {});

    ASSERT_TRUE(resolved.IsOk());
    EXPECT_FALSE(resolved.Unwrap().validationLayer);
    EXPECT_FALSE(resolved.Unwrap().debugUtils);
    EXPECT_FALSE(resolved.Unwrap().persistentMessenger);
}

TEST(VulkanValidation, OptionalActivatesOnlyAvailableFacilities) {
    auto resolved = duct::rhi::vulkan::ResolveVulkanValidationActivation(
        duct::rhi::RHIValidationPolicy::Optional, duct::rhi::vulkan::VulkanValidationAvailability{
                                                      .validationLayer = false,
                                                      .debugUtils = true,
                                                  });

    ASSERT_TRUE(resolved.IsOk());
    EXPECT_FALSE(resolved.Unwrap().validationLayer);
    EXPECT_TRUE(resolved.Unwrap().debugUtils);
    EXPECT_TRUE(resolved.Unwrap().persistentMessenger);
}

TEST(VulkanValidation, RequiredFailsWithoutValidationLayer) {
    auto resolved = duct::rhi::vulkan::ResolveVulkanValidationActivation(
        duct::rhi::RHIValidationPolicy::Required, duct::rhi::vulkan::VulkanValidationAvailability{
                                                      .validationLayer = false,
                                                      .debugUtils = true,
                                                  });

    ASSERT_TRUE(resolved.IsErr());
    EXPECT_NE(resolved.GetError().Message().find("VK_LAYER_KHRONOS_validation"),
              std::string_view::npos);
}

TEST(VulkanValidation, RequiredFailsWithoutDebugUtils) {
    auto resolved = duct::rhi::vulkan::ResolveVulkanValidationActivation(
        duct::rhi::RHIValidationPolicy::Required, duct::rhi::vulkan::VulkanValidationAvailability{
                                                      .validationLayer = true,
                                                      .debugUtils = false,
                                                  });

    ASSERT_TRUE(resolved.IsErr());
    EXPECT_NE(resolved.GetError().Message().find("VK_EXT_debug_utils"), std::string_view::npos);
}

TEST(VulkanValidation, RequiredActivatesCompleteBaseline) {
    auto resolved = duct::rhi::vulkan::ResolveVulkanValidationActivation(
        duct::rhi::RHIValidationPolicy::Required, duct::rhi::vulkan::VulkanValidationAvailability{
                                                      .validationLayer = true,
                                                      .debugUtils = true,
                                                  });

    ASSERT_TRUE(resolved.IsOk());
    EXPECT_TRUE(resolved.Unwrap().validationLayer);
    EXPECT_TRUE(resolved.Unwrap().debugUtils);
    EXPECT_TRUE(resolved.Unwrap().persistentMessenger);
}

} // namespace
