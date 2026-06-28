#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

struct VulkanDescriptorPoolBudget {
    std::uint32_t setsPerPool = 64;
    std::uint32_t uniformBuffersPerPool = 64;
    std::uint32_t combinedImageSamplersPerPool = 64;
    std::uint32_t maxPools = 8;
};

struct VulkanDescriptorSetAllocation {
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::uint32_t poolIndex = 0;
};

struct VulkanBindlessFeatureSupport {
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

enum class VulkanBindlessTableKind : std::uint8_t {
    SampledImage,
    StorageImage,
    StorageBuffer,
    Sampler,
};

struct VulkanBindlessRequirement {
    const char* tableRole = nullptr;
    VulkanBindlessTableKind tableKind = VulkanBindlessTableKind::SampledImage;
    std::uint32_t capacity = 0;
};

// Backend-private Vulkan call seam used by unit tests to exercise pool growth without a device.
// Runtime code uses DefaultVulkanDescriptorPoolCallbacks().
struct VulkanDescriptorPoolCallbacks {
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

[[nodiscard]] auto DefaultVulkanDescriptorPoolCallbacks() -> VulkanDescriptorPoolCallbacks;
[[nodiscard]] auto ValidateDescriptorPoolBudget(const VulkanDescriptorPoolBudget& budget)
    -> Result<void>;
[[nodiscard]] auto FormatDescriptorPoolBudget(const VulkanDescriptorPoolBudget& budget,
                                              std::uint32_t livePoolCount) -> std::string;
[[nodiscard]] auto VulkanBindlessTableKindName(VulkanBindlessTableKind kind) noexcept -> const
    char*;
[[nodiscard]] auto ValidateVulkanBindlessBaseline(const VulkanBindlessFeatureSupport& support,
                                                  const VulkanBindlessRequirement& requirement)
    -> Result<void>;

class VulkanDescriptorPoolManager {
  public:
    VulkanDescriptorPoolManager() noexcept = default;
    ~VulkanDescriptorPoolManager();

    VulkanDescriptorPoolManager(const VulkanDescriptorPoolManager&) = delete;
    auto operator=(const VulkanDescriptorPoolManager&) -> VulkanDescriptorPoolManager& = delete;
    VulkanDescriptorPoolManager(VulkanDescriptorPoolManager&& other) noexcept;
    auto operator=(VulkanDescriptorPoolManager&& other) noexcept -> VulkanDescriptorPoolManager&;

    static auto
    Create(VkDevice device, VulkanDescriptorPoolBudget budget = {},
           VulkanDescriptorPoolCallbacks callbacks = DefaultVulkanDescriptorPoolCallbacks())
        -> Result<VulkanDescriptorPoolManager>;

    void Destroy() noexcept;

    // Allocates explicit bind groups from bounded growable pools. This is deliberately not a
    // bindless/global/frame pool abstraction; it only removes the old hard single-pool ceiling.
    auto Allocate(VkDescriptorSetLayout layout) -> Result<VulkanDescriptorSetAllocation>;
    void Free(VulkanDescriptorSetAllocation allocation) noexcept;

    [[nodiscard]] bool IsValid() const noexcept { return device_ != VK_NULL_HANDLE; }
    [[nodiscard]] std::uint32_t PoolCount() const noexcept {
        return static_cast<std::uint32_t>(pools_.size());
    }
    [[nodiscard]] const VulkanDescriptorPoolBudget& Budget() const noexcept { return budget_; }

  private:
    struct PoolRecord {
        VkDescriptorPool pool = VK_NULL_HANDLE;
    };

    VulkanDescriptorPoolManager(VkDevice device, VulkanDescriptorPoolBudget budget,
                                VulkanDescriptorPoolCallbacks callbacks);

    auto CreatePool() -> Result<void>;

    VkDevice device_ = VK_NULL_HANDLE;
    VulkanDescriptorPoolBudget budget_{};
    VulkanDescriptorPoolCallbacks callbacks_ = DefaultVulkanDescriptorPoolCallbacks();
    std::vector<PoolRecord> pools_;
};

} // namespace duct::rhi::vulkan
