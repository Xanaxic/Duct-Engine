#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

struct DescriptorPoolBudget {
    std::uint32_t setsPerPool = 128;
    std::uint32_t uniformBuffersPerPool = 128;
    std::uint32_t combinedImageSamplersPerPool = 512;
    std::uint32_t maxPools = 16;
    std::uint32_t storageBuffersPerPool = 128;
    std::uint32_t storageImagesPerPool = 128;
    std::uint32_t accelerationStructuresPerPool = 0;
    std::uint32_t sampledImagesPerPool = 0;
    std::uint32_t samplersPerPool = 0;
};

struct DescriptorSetAllocation {
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::uint32_t poolIndex = 0;
};

struct BindlessFeatureSupport {
    bool descriptorIndexingFeatureSet = false;
    bool runtimeDescriptorArray = false;
    bool descriptorBindingPartiallyBound = false;
    bool descriptorBindingSampledImageUpdateAfterBind = false;
    bool descriptorBindingStorageBufferUpdateAfterBind = false;
    bool descriptorBindingStorageImageUpdateAfterBind = false;
    bool descriptorBindingVariableDescriptorCount = false;
    bool descriptorBindingUpdateUnusedWhilePending = false;
    bool shaderSampledImageArrayNonUniformIndexing = false;
    bool shaderStorageBufferArrayNonUniformIndexing = false;
    bool shaderStorageImageArrayNonUniformIndexing = false;
    std::uint32_t maxUpdateAfterBindSampledImages = 0;
    std::uint32_t maxUpdateAfterBindStorageImages = 0;
    std::uint32_t maxUpdateAfterBindStorageBuffers = 0;
    std::uint32_t maxUpdateAfterBindSamplers = 0;
};

enum class BindlessTableKind : std::uint8_t {
    SampledImage,
    StorageImage,
    StorageBuffer,
    Sampler,
};

struct BindlessRequirement {
    const char* tableRole = nullptr;
    BindlessTableKind tableKind = BindlessTableKind::SampledImage;
    std::uint32_t capacity = 0;
};

// Backend-private Vulkan call seam used by unit tests to exercise pool growth without a device.
// Runtime code uses DefaultDescriptorPoolCallbacks().
struct DescriptorPoolCallbacks {
    void* context = nullptr;
    VkResult (*createPool)(void* context, VkDevice device,
                           const VkDescriptorPoolCreateInfo& createInfo,
                           VkDescriptorPool* pool) = nullptr;
    VkResult (*allocateSet)(void* context, VkDevice device,
                            const VkDescriptorSetAllocateInfo& allocateInfo,
                            VkDescriptorSet* set) = nullptr;
    VkResult (*freeSet)(void* context, VkDevice device, VkDescriptorPool pool,
                        std::uint32_t descriptorSetCount, const VkDescriptorSet* sets) = nullptr;
    void (*destroyPool)(void* context, VkDevice device, VkDescriptorPool pool) = nullptr;
};

[[nodiscard]] auto DefaultDescriptorPoolCallbacks() -> DescriptorPoolCallbacks;
[[nodiscard]] auto ValidateDescriptorPoolBudget(const DescriptorPoolBudget& budget) -> Result<void>;
[[nodiscard]] auto FormatDescriptorPoolBudget(const DescriptorPoolBudget& budget,
                                              std::uint32_t livePoolCount) -> std::string;
[[nodiscard]] auto BindlessTableKindName(BindlessTableKind kind) noexcept -> const char*;
[[nodiscard]] auto ValidateBindlessBaseline(const BindlessFeatureSupport& support,
                                            const BindlessRequirement& requirement) -> Result<void>;

class DescriptorPoolManager {
  public:
    DescriptorPoolManager() noexcept = default;
    ~DescriptorPoolManager();

    DescriptorPoolManager(const DescriptorPoolManager&) = delete;
    auto operator=(const DescriptorPoolManager&) -> DescriptorPoolManager& = delete;
    DescriptorPoolManager(DescriptorPoolManager&& other) noexcept;
    auto operator=(DescriptorPoolManager&& other) noexcept -> DescriptorPoolManager&;

    static auto Create(VkDevice device, DescriptorPoolBudget budget = {},
                       DescriptorPoolCallbacks callbacks = DefaultDescriptorPoolCallbacks())
        -> Result<DescriptorPoolManager>;

    void Destroy() noexcept;

    // Allocates explicit bind groups from bounded growable pools. This is deliberately not a
    // bindless/global/frame pool abstraction; it only removes the old hard single-pool ceiling.
    auto Allocate(VkDescriptorSetLayout layout) -> Result<DescriptorSetAllocation>;
    void Free(DescriptorSetAllocation allocation) noexcept;

    [[nodiscard]] bool IsValid() const noexcept { return device_ != VK_NULL_HANDLE; }
    [[nodiscard]] std::uint32_t PoolCount() const noexcept {
        return static_cast<std::uint32_t>(pools_.size());
    }
    [[nodiscard]] const DescriptorPoolBudget& Budget() const noexcept { return budget_; }

  private:
    struct PoolRecord {
        VkDescriptorPool pool = VK_NULL_HANDLE;
    };

    DescriptorPoolManager(VkDevice device, DescriptorPoolBudget budget,
                          DescriptorPoolCallbacks callbacks);

    auto CreatePool() -> Result<void>;

    VkDevice device_ = VK_NULL_HANDLE;
    DescriptorPoolBudget budget_{};
    DescriptorPoolCallbacks callbacks_ = DefaultDescriptorPoolCallbacks();
    std::vector<PoolRecord> pools_;
};

} // namespace duct::rhi::vulkan
