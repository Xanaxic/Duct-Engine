#pragma once

#include "engine/rendering/vulkan/device/vk_instance.h"
#include "engine/rendering/vulkan/execution/vk_frame_executor.h"
#include "engine/rendering/vulkan/pipeline/vk_pipeline_manager.h"
#include "engine/rendering/vulkan/presentation/vk_presentation_owner_internal.h"
#include "engine/rendering/vulkan/resources/vk_resource_manager.h"
#include "engine/rendering/vulkan/vk_common.h"
#include "engine/rendering/vulkan/vk_copy_service.h"
#include "engine/rendering/vulkan/vk_descriptor_binder.h"
#include "engine/rendering/vulkan/vk_device.h"
#include "engine/rendering/vulkan/vk_physical_device.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

namespace device_detail {

[[nodiscard]] inline auto EvaluateIndexedTable(FeatureProfile& profile,
                                               const PhysicalDeviceInfo& info, const Config& config)
    -> IndexedTableLimit {
    if (!config.indexedTable)
        return {"indexedTableReservation", 1, 0};
    const auto& f = info.features12;
    const auto& p = info.descriptorIndexingProperties;
    auto& limits = profile.limits;
    const auto& table = *config.indexedTable;
    limits.maxIndexedFragmentSampledTextures =
        std::min(p.maxDescriptorSetUpdateAfterBindSampledImages,
                 p.maxPerStageDescriptorUpdateAfterBindSampledImages);
    limits.maxIndexedFragmentSamplers = std::min(p.maxDescriptorSetUpdateAfterBindSamplers,
                                                 p.maxPerStageDescriptorUpdateAfterBindSamplers);
    limits.maxIndexedFragmentReadOnlyBuffers =
        std::min(p.maxDescriptorSetUpdateAfterBindStorageBuffers,
                 p.maxPerStageDescriptorUpdateAfterBindStorageBuffers);
    const auto descriptors = std::uint64_t{1} + table.sampledTextures + table.samplers;
    const std::array requirements{
        IndexedTableLimit{"shaderSampledImageArrayNonUniformIndexing", 1,
                          f.shaderSampledImageArrayNonUniformIndexing},
        IndexedTableLimit{"descriptorBindingSampledImageUpdateAfterBind", 1,
                          f.descriptorBindingSampledImageUpdateAfterBind},
        IndexedTableLimit{"descriptorBindingPartiallyBound", 1, f.descriptorBindingPartiallyBound},
        IndexedTableLimit{"maxBoundDescriptorSets", 4, profile.maxBindGroups},
        IndexedTableLimit{"indexedTableVersions", 1, config.maxFramesInFlight},
        IndexedTableLimit{"maxStorageBufferRange", table.storageBufferBytes,
                          limits.maxStorageBufferRange},
        IndexedTableLimit{"indexedSampledTextures", table.sampledTextures,
                          limits.maxIndexedFragmentSampledTextures},
        IndexedTableLimit{"indexedSamplers", table.samplers, limits.maxIndexedFragmentSamplers},
        IndexedTableLimit{"indexedReadOnlyStorageBuffers", 1,
                          limits.maxIndexedFragmentReadOnlyBuffers},
        IndexedTableLimit{"maxPerStageUpdateAfterBindResources", 1ULL + table.sampledTextures,
                          p.maxPerStageUpdateAfterBindResources},
        IndexedTableLimit{"maxUpdateAfterBindDescriptorsInAllPools",
                          config.maxFramesInFlight * descriptors,
                          p.maxUpdateAfterBindDescriptorsInAllPools}};
    for (const auto& limit : requirements) {
        if (limit.required > limit.available)
            return limit;
    }
    limits.indexedTableVersions = config.maxFramesInFlight;
    profile.supportsIndexedMaterialTable = true;
    profile.supportsSeparateTextureSampler = true;
    return {};
}

[[nodiscard]] inline auto BuildBindlessFeatureSupport(const PhysicalDeviceInfo& info) noexcept
    -> BindlessFeatureSupport {
    const auto& features12 = info.features12;
    const auto& properties = info.descriptorIndexingProperties;
    return BindlessFeatureSupport{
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

[[nodiscard]] inline auto SupportsBindlessBaseline(const BindlessFeatureSupport& support) -> bool {
    constexpr std::array<BindlessRequirement, 4> kBaselineRequirements = {{
        {.tableRole = "BindlessSampledTextures",
         .tableKind = BindlessTableKind::SampledImage,
         .capacity = 1},
        {.tableRole = "BindlessStorageTextures",
         .tableKind = BindlessTableKind::StorageImage,
         .capacity = 1},
        {.tableRole = "BindlessBuffers",
         .tableKind = BindlessTableKind::StorageBuffer,
         .capacity = 1},
        {.tableRole = "BindlessSamplers", .tableKind = BindlessTableKind::Sampler, .capacity = 1},
    }};

    return std::all_of(kBaselineRequirements.begin(), kBaselineRequirements.end(),
                       [&support](const BindlessRequirement& requirement) {
                           return ValidateBindlessBaseline(support, requirement).IsOk();
                       });
}

[[nodiscard]] inline auto InstanceExtensionSupported(const char* extensionName) -> Result<bool> {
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

struct VulkanAsInputs {
    VkAccelerationStructureBuildGeometryInfoKHR info{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    std::vector<VkAccelerationStructureGeometryKHR> geometries;
    std::vector<std::uint32_t> counts;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;

    [[nodiscard]] auto Native() const noexcept -> VkAccelerationStructureBuildGeometryInfoKHR {
        auto result = info;
        result.geometryCount = static_cast<std::uint32_t>(geometries.size());
        result.pGeometries = geometries.data();
        return result;
    }
};

struct Device::Impl {
    ~Impl();

    void Destroy() noexcept;
    [[nodiscard]] auto AbortActivePresentationBatch() -> Result<void>;

    Instance instance_;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    std::uint32_t presentQueueFamily_ = 0;
    VkSurfaceKHR bootstrapSurface_ = VK_NULL_HANDLE;

    Format preferredDepthFormat_ = Format::Undefined;

    FeatureProfile featureProfile_{};
    bool timestampClockCalibration_ = false;
    bool copyTimestampReset_ = false;
    PFN_vkGetCalibratedTimestampsEXT calibratedTimestamps_ = nullptr;
    std::optional<VkTimeDomainEXT> timestampHostDomain_;
    auto InitializeTimestampClock() -> Result<void>;
    struct TimestampPool {
        VkQueryPool pool = VK_NULL_HANDLE;
        std::uint32_t generation = 1;
        std::uint32_t count = 0;
        GpuQueueClass queue = GpuQueueClass::Graphics;
        std::vector<std::uint8_t> resolved;
        std::vector<QueuePoint> progress;
    };
    std::vector<TimestampPool> timestampPools_;
    auto GetTimestampPool(TimestampQueryPoolHandle pool, std::uint32_t first, std::uint32_t count)
        -> Result<VkQueryPool>;
    DeviceLostObserverRegistry deviceLostObservers_{};

    FrameExecutor frameExecutor_;
    ResourceManager resourceManager_;
    DescriptorBinder descriptorBinder_;
    PipelineManager pipelineManager_;
    CopyService copyService_;
    std::unique_ptr<PresentationOwner> presentationOwner_;

    struct AccelerationStructure {
        VkAccelerationStructureKHR native = VK_NULL_HANDLE;
        Buffer backing;
        AccelerationStructureInfo info;
        std::uint32_t generation = 0;
        std::string debugName;
    };
    std::vector<AccelerationStructure> accelerationStructures_;
    PFN_vkCreateAccelerationStructureKHR createAs_ = nullptr;
    PFN_vkDestroyAccelerationStructureKHR destroyAs_ = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR getAsSizes_ = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR commandBuildAs_ = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR getAsAddress_ = nullptr;

    [[nodiscard]] auto GetAccelerationStructure(AccelerationStructureHandle) const
        -> Result<std::reference_wrapper<const AccelerationStructure>>;
    [[nodiscard]] auto MakeAsInputs(const AccelerationStructureBuildInputs&, bool sizesOnly = false)
        -> Result<VulkanAsInputs>;
    [[nodiscard]] auto AsBuildSizes(const VulkanAsInputs&) const
        -> Result<AccelerationStructureBuildSizes>;
    [[nodiscard]] auto GetBufferAddress(BufferHandle handle) -> Result<VkDeviceAddress>;

    void RecordTrackingFailure(std::string message);
    void RecordVkFailure(const char* operation, VkResult result);
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
};

} // namespace duct::rhi::vulkan
