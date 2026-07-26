#pragma once

#include "vk_common.h"
#include "vk_copy_service.h"
#include "vk_descriptor_binder.h"
#include "vk_device.h"
#include "vk_frame_executor.h"
#include "vk_instance.h"
#include "vk_physical_device.h"
#include "vk_pipeline_manager.h"
#include "vk_presentation_owner.h"
#include "vk_resource_manager.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

namespace device_detail {

[[nodiscard]] inline auto BuildBindlessFeatureSupport(const PhysicalDeviceInfo& info) noexcept
    -> VulkanBindlessFeatureSupport {
    const auto& features12 = info.features12;
    const auto& properties = info.descriptorIndexingProperties;
    return VulkanBindlessFeatureSupport{
        .descriptorIndexingFeatureSet = info.properties.apiVersion >= VK_API_VERSION_1_2,
        .runtimeDescriptorArray = features12.runtimeDescriptorArray == VK_TRUE,
        .descriptorBindingPartiallyBound = features12.descriptorBindingPartiallyBound == VK_TRUE,
        .descriptorBindingSampledImageUpdateAfterBind =
            features12.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE,
        .descriptorBindingStorageBufferUpdateAfterBind =
            features12.descriptorBindingStorageBufferUpdateAfterBind == VK_TRUE,
        .descriptorBindingStorageImageUpdateAfterBind =
            features12.descriptorBindingStorageImageUpdateAfterBind == VK_TRUE,
        .descriptorBindingVariableDescriptorCount =
            features12.descriptorBindingVariableDescriptorCount == VK_TRUE,
        .descriptorBindingUpdateUnusedWhilePending =
            features12.descriptorBindingUpdateUnusedWhilePending == VK_TRUE,
        .shaderSampledImageArrayNonUniformIndexing =
            features12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE,
        .shaderStorageBufferArrayNonUniformIndexing =
            features12.shaderStorageBufferArrayNonUniformIndexing == VK_TRUE,
        .shaderStorageImageArrayNonUniformIndexing =
            features12.shaderStorageImageArrayNonUniformIndexing == VK_TRUE,
        .maxUpdateAfterBindSampledImages = properties.maxDescriptorSetUpdateAfterBindSampledImages,
        .maxUpdateAfterBindStorageImages = properties.maxDescriptorSetUpdateAfterBindStorageImages,
        .maxUpdateAfterBindStorageBuffers =
            properties.maxDescriptorSetUpdateAfterBindStorageBuffers,
        .maxUpdateAfterBindSamplers = properties.maxDescriptorSetUpdateAfterBindSamplers,
    };
}

[[nodiscard]] inline auto
SupportsVulkanBindlessBaseline(const VulkanBindlessFeatureSupport& support) -> bool {
    constexpr std::array<VulkanBindlessRequirement, 4> kBaselineRequirements = {{
        {.tableRole = "BindlessSampledTextures",
         .tableKind = VulkanBindlessTableKind::SampledImage,
         .capacity = 1},
        {.tableRole = "BindlessStorageTextures",
         .tableKind = VulkanBindlessTableKind::StorageImage,
         .capacity = 1},
        {.tableRole = "BindlessBuffers",
         .tableKind = VulkanBindlessTableKind::StorageBuffer,
         .capacity = 1},
        {.tableRole = "BindlessSamplers",
         .tableKind = VulkanBindlessTableKind::Sampler,
         .capacity = 1},
    }};

    return std::all_of(kBaselineRequirements.begin(), kBaselineRequirements.end(),
                       [&support](const VulkanBindlessRequirement& requirement) {
                           return ValidateVulkanBindlessBaseline(support, requirement).IsOk();
                       });
}

[[nodiscard]] inline auto VulkanInstanceExtensionSupported(const char* extensionName)
    -> Result<bool> {
    std::uint32_t count = 0;
    VkResult result = vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(
            MakeVkError("vkEnumerateInstanceExtensionProperties(count)", result));
    }
    std::vector<VkExtensionProperties> extensions(count);
    result = vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data());
    if (result != VK_SUCCESS) {
        return Result<bool>::Err(
            MakeVkError("vkEnumerateInstanceExtensionProperties(list)", result));
    }
    return Result<bool>::Ok(std::any_of(
        extensions.begin(), extensions.end(), [extensionName](const VkExtensionProperties& item) {
            return std::strcmp(item.extensionName, extensionName) == 0;
        }));
}

} // namespace device_detail

struct VulkanDevice::Impl {
    ~Impl();

    void Destroy() noexcept;

    VulkanInstance instance_;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    std::uint32_t presentQueueFamily_ = 0;
    VkSurfaceKHR bootstrapSurface_ = VK_NULL_HANDLE;

    Format preferredDepthFormat_ = Format::Undefined;

    RHIFeatureProfile featureProfile_{};
    DeviceLostObserverRegistry deviceLostObservers_{};

    VulkanFrameExecutor frameExecutor_;
    VulkanResourceManager resourceManager_;
    VulkanDescriptorBinder descriptorBinder_;
    VulkanPipelineManager pipelineManager_;
    VulkanCopyService copyService_;
    std::unique_ptr<VulkanPresentationOwner> presentationOwner_;

    void RecordDeviceLost(std::string message);
    void RecordVkFailure(const char* operation, VkResult result);
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
};

} // namespace duct::rhi::vulkan
