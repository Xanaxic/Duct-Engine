#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include <gtest/gtest.h>

namespace {

using duct::ErrorCode;
using duct::rhi::DomainForMemoryUsage;
using duct::rhi::GpuAllocationDomain;
using duct::rhi::GpuAllocationResourceKind;
using duct::rhi::GpuMappingCoherency;
using duct::rhi::GpuMemoryBudgetClass;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::GpuMemoryPressureLevel;
using duct::rhi::MemoryUsage;
using duct::rhi::vulkan::BuildGpuAllocationPolicy;
using duct::rhi::vulkan::BuildMemoryBudgetSnapshot;
using duct::rhi::vulkan::GpuAllocationCreateInfo;
using duct::rhi::vulkan::GpuAllocatorStats;
using duct::rhi::vulkan::GpuBudgetSnapshot;
using duct::rhi::vulkan::IsMappableDomain;
using duct::rhi::vulkan::MappingCoherencyForMemoryProperties;
using duct::rhi::vulkan::MemoryPropertyFlagsForDomain;
using duct::rhi::vulkan::SelectMemoryType;

[[nodiscard]] auto MakeMemoryProperties() -> VkPhysicalDeviceMemoryProperties {
    VkPhysicalDeviceMemoryProperties properties{};
    properties.memoryTypeCount = 4;
    properties.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    properties.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    properties.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                              VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    properties.memoryTypes[3].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    return properties;
}

TEST(VulkanGpuAllocator, MapsMemoryUsageToDomains) {
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuOnly), GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::CpuToGpu), GpuAllocationDomain::Upload);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuToCpu), GpuAllocationDomain::Readback);
}

TEST(VulkanGpuAllocator, MapsDomainsToRequiredMemoryProperties) {
    const VkMemoryPropertyFlags deviceLocalHostVisible =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    const VkMemoryPropertyFlags hostVisibleCoherent =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    EXPECT_EQ(MemoryPropertyFlagsForDomain(GpuAllocationDomain::DeviceLocal),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(GpuAllocationDomain::TransientFrame),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(GpuAllocationDomain::BackendPrivate),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(GpuAllocationDomain::DeviceLocalHostVisible),
              deviceLocalHostVisible);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(GpuAllocationDomain::Upload), hostVisibleCoherent);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(GpuAllocationDomain::Readback), hostVisibleCoherent);

    EXPECT_FALSE(IsMappableDomain(GpuAllocationDomain::DeviceLocal));
    EXPECT_TRUE(IsMappableDomain(GpuAllocationDomain::DeviceLocalHostVisible));
    EXPECT_TRUE(IsMappableDomain(GpuAllocationDomain::Upload));
    EXPECT_TRUE(IsMappableDomain(GpuAllocationDomain::Readback));
}

TEST(VulkanGpuAllocator, BuildsDomainPoliciesForVmaPlacement) {
    const VkMemoryPropertyFlags deviceLocalHostVisible =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    const auto deviceLocal = BuildGpuAllocationPolicy(GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(deviceLocal.requiredFlags, 0U);
    EXPECT_EQ(deviceLocal.preferredFlags, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_FALSE(deviceLocal.mappable);

    const auto directWrite = BuildGpuAllocationPolicy(GpuAllocationDomain::DeviceLocalHostVisible);
    EXPECT_EQ(directWrite.requiredFlags, deviceLocalHostVisible);
    EXPECT_TRUE((directWrite.preferredFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0);
    EXPECT_TRUE(directWrite.mappable);

    const auto readback = BuildGpuAllocationPolicy(GpuAllocationDomain::Readback);
    EXPECT_TRUE((readback.requiredFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0);
    EXPECT_TRUE((readback.preferredFlags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0);
    EXPECT_TRUE(readback.mappable);
}

TEST(VulkanGpuAllocator, SelectsFirstCompatibleMemoryType) {
    const auto properties = MakeMemoryProperties();

    auto deviceLocal = SelectMemoryType(properties, 0b001, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    ASSERT_TRUE(deviceLocal.IsOk()) << deviceLocal.GetError().Message();
    EXPECT_EQ(deviceLocal.Unwrap(), 0U);

    auto upload = SelectMemoryType(properties, 0b110,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(upload.Unwrap(), 1U);
}

TEST(VulkanGpuAllocator, SelectMemoryTypeRejectsMissingProperties) {
    const auto properties = MakeMemoryProperties();

    auto result = SelectMemoryType(properties, 0b001, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::OutOfGPUMemory);
}

TEST(VulkanGpuAllocator, MappingCoherencyReflectsNativeMemoryProperties) {
    constexpr VkMemoryPropertyFlags kHostCoherent =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr VkMemoryPropertyFlags kHostNonCoherent = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;

    EXPECT_EQ(MappingCoherencyForMemoryProperties(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                                  GpuMemoryDomain::DeviceLocal),
              GpuMappingCoherency::NonMappable);
    EXPECT_EQ(MappingCoherencyForMemoryProperties(kHostCoherent, GpuMemoryDomain::Upload),
              GpuMappingCoherency::PersistentMapped);
    EXPECT_EQ(MappingCoherencyForMemoryProperties(kHostNonCoherent, GpuMemoryDomain::Upload),
              GpuMappingCoherency::ExplicitFlushRequired);
    EXPECT_EQ(MappingCoherencyForMemoryProperties(kHostNonCoherent, GpuMemoryDomain::Readback),
              GpuMappingCoherency::ExplicitInvalidateRequired);
    EXPECT_EQ(
        MappingCoherencyForMemoryProperties(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | kHostNonCoherent,
                                            GpuMemoryDomain::DeviceLocalHostVisible),
        GpuMappingCoherency::ExplicitFlushRequired);
}

TEST(VulkanGpuAllocator, StatsTrackLiveBytesByDomain) {
    GpuAllocatorStats stats;

    stats.RecordAllocation(GpuAllocationDomain::DeviceLocal, 256);
    stats.RecordAllocation(GpuAllocationDomain::Upload, 128);

    EXPECT_EQ(stats.liveAllocationCount, 2U);
    EXPECT_EQ(stats.liveBytes, 384U);
    EXPECT_EQ(stats.LiveBytesForDomain(GpuAllocationDomain::DeviceLocal), 256U);
    EXPECT_EQ(stats.LiveBytesForDomain(GpuAllocationDomain::Upload), 128U);
    EXPECT_EQ(stats.LiveBytesForDomain(GpuAllocationDomain::Readback), 0U);

    stats.RecordRelease(GpuAllocationDomain::DeviceLocal, 256);

    EXPECT_EQ(stats.liveAllocationCount, 1U);
    EXPECT_EQ(stats.liveBytes, 128U);
    EXPECT_EQ(stats.LiveBytesForDomain(GpuAllocationDomain::DeviceLocal), 0U);
    EXPECT_EQ(stats.LiveBytesForDomain(GpuAllocationDomain::Upload), 128U);
}

TEST(VulkanGpuAllocator, AllocationCreateInfoCarriesRf10Metadata) {
    GpuAllocationCreateInfo info{
        .size = 64,
        .memoryTypeBits = 0b001,
        .domain = GpuAllocationDomain::DeviceLocal,
        .resourceKind = GpuAllocationResourceKind::Buffer,
        .debugName = "metadata buffer",
        .budgetClass = GpuMemoryBudgetClass::Streaming,
    };

    EXPECT_STREQ(info.debugName, "metadata buffer");
    EXPECT_EQ(info.budgetClass, GpuMemoryBudgetClass::Streaming);
}

TEST(VulkanGpuAllocator, NonPreferredHeapPlacementEmitsPressureDiagnostic) {
    GpuAllocatorStats stats;

    stats.RecordNonPreferredHeapPlacement(GpuAllocationDomain::DeviceLocal,
                                          GpuAllocationResourceKind::Buffer,
                                          "streamed vertex buffer", 4096);

    EXPECT_EQ(stats.nonPreferredHeapPlacementCount, 1U);
    const auto diagnostics = stats.CapturePlacementDiagnostics();
    ASSERT_EQ(diagnostics.size(), 1U);
    EXPECT_EQ(diagnostics[0].pressureLevel, GpuMemoryPressureLevel::Warning);
    EXPECT_EQ(diagnostics[0].owner, std::string_view("RHI/Vulkan"));
    EXPECT_EQ(diagnostics[0].handleKind, std::string_view("Buffer"));
    EXPECT_EQ(diagnostics[0].debugName, std::string_view("streamed vertex buffer"));
}

TEST(VulkanGpuAllocator, MapsHeapBudgetsToPublicSnapshot) {
    GpuBudgetSnapshot sample;
    sample.supported = true;
    sample.heapCount = 2;
    sample.heapUsage[0] = 100;
    sample.heapBudget[0] = 1000;
    sample.heapUsage[1] = 60;
    sample.heapBudget[1] = 100;

    VkPhysicalDeviceMemoryProperties memoryProperties{};
    memoryProperties.memoryHeapCount = 2;
    memoryProperties.memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    memoryProperties.memoryHeaps[1].flags = 0;

    const auto budget = BuildMemoryBudgetSnapshot(sample, memoryProperties);

    ASSERT_EQ(budget.heaps.size(), 2U);
    EXPECT_EQ(budget.heaps[0].domain, GpuMemoryDomain::DeviceLocal);
    EXPECT_TRUE(budget.heaps[0].budgetSupported);
    EXPECT_EQ(budget.heaps[0].usageBytes, 100U);
    EXPECT_EQ(budget.heaps[0].budgetBytes, 1000U);
    EXPECT_EQ(budget.heaps[1].domain, GpuMemoryDomain::BackendPrivate);
    EXPECT_TRUE(budget.heaps[1].budgetSupported);
    EXPECT_EQ(budget.heaps[1].usageBytes, 60U);
    EXPECT_EQ(budget.heaps[1].budgetBytes, 100U);
    EXPECT_EQ(budget.totalUsageBytes, 160U);
    EXPECT_EQ(budget.totalBudgetBytes, 1100U);
    EXPECT_EQ(budget.pressureLevel, GpuMemoryPressureLevel::Normal);
}

TEST(VulkanGpuAllocator, SeparatesDedicatedBarFromVramEvenWhenVramAlsoHasAVisibleType) {
    constexpr VkDeviceSize mib = 1024 * 1024;
    constexpr auto local = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    constexpr auto visible =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    VkPhysicalDeviceMemoryProperties properties{};
    properties.memoryHeapCount = 3;
    properties.memoryHeaps[0] = {16 * 1024 * mib, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    properties.memoryHeaps[1] = {32 * 1024 * mib, 0};
    properties.memoryHeaps[2] = {214 * mib, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    properties.memoryTypeCount = 4;
    properties.memoryTypes[0] = {local, 0};
    properties.memoryTypes[1] = {visible, 1};
    properties.memoryTypes[2] = {local | visible, 0};
    properties.memoryTypes[3] = {local | visible, 2};
    const auto budget =
        BuildMemoryBudgetSnapshot({.supported = true,
                                   .heapCount = 3,
                                   .heapUsage = {1024 * mib, 1024 * mib, 212 * mib},
                                   .heapBudget = {16 * 1024 * mib, 32 * 1024 * mib, 214 * mib}},
                                  properties);
    ASSERT_EQ(budget.heaps.size(), 3U);
    EXPECT_EQ(budget.heaps[0].domain, GpuMemoryDomain::DeviceLocal);
    EXPECT_EQ(budget.heaps[0].budgetClass, GpuMemoryBudgetClass::Default);
    EXPECT_EQ(budget.heaps[0].budgetBytes, 16 * 1024 * mib);
    EXPECT_EQ(budget.heaps[1].domain, GpuMemoryDomain::BackendPrivate);
    EXPECT_EQ(budget.heaps[2].domain, GpuMemoryDomain::DeviceLocalHostVisible);
    EXPECT_EQ(budget.heaps[2].budgetBytes, 214 * mib);
    EXPECT_EQ(budget.heaps[2].debugName, "Vulkan heap 2 (device-local host-visible)");
}

TEST(VulkanGpuAllocator, RetainsHostVisibleVramWhenThereIsNoDedicatedDeviceOnlyHeap) {
    constexpr VkDeviceSize gib = 1024ULL * 1024 * 1024;
    VkPhysicalDeviceMemoryProperties properties{};
    properties.memoryHeapCount = 1;
    properties.memoryHeaps[0] = {16 * gib, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    properties.memoryTypeCount = 1;
    properties.memoryTypes[0] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                     VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                 0};
    const auto budget = BuildMemoryBudgetSnapshot(
        {.supported = true, .heapCount = 1, .heapUsage = {gib}, .heapBudget = {16 * gib}},
        properties);
    ASSERT_EQ(budget.heaps.size(), 1U);
    EXPECT_EQ(budget.heaps[0].domain, GpuMemoryDomain::DeviceLocal);
    EXPECT_TRUE(budget.heaps[0].budgetSupported);
    EXPECT_EQ(budget.heaps[0].budgetBytes - budget.heaps[0].usageBytes, 15 * gib);
}

TEST(VulkanGpuAllocator, UnsupportedBudgetSampleCarriesExplicitDiagnostic) {
    GpuBudgetSnapshot sample;
    sample.diagnostic = "VK_EXT_memory_budget unavailable";

    VkPhysicalDeviceMemoryProperties memoryProperties{};
    memoryProperties.memoryHeapCount = 1;
    memoryProperties.memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;

    const auto budget = BuildMemoryBudgetSnapshot(sample, memoryProperties);

    EXPECT_TRUE(budget.heaps.empty());
    EXPECT_EQ(budget.totalBudgetBytes, 0U);
    EXPECT_EQ(budget.pressureLevel, GpuMemoryPressureLevel::Normal);
    ASSERT_EQ(budget.diagnostics.size(), 1U);
    EXPECT_EQ(budget.diagnostics[0].kind, duct::rhi::GpuPressureDiagnosticKind::UnsupportedFeature);
    EXPECT_NE(budget.diagnostics[0].message.find("VK_EXT_memory_budget"), std::string::npos);
}

} // namespace
