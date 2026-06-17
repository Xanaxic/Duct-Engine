#include "vk_descriptor_pool_manager.h"

#include "vk_common.h"

#include <vulkan/vulkan.h>

#include <array>
#include <string>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto IsPoolCapacityFailure(VkResult result) noexcept -> bool {
    return result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL;
}

auto DefaultCreatePool(void*, VkDevice device, const VkDescriptorPoolCreateInfo& createInfo,
                       VkDescriptorPool* pool) -> VkResult {
    return vkCreateDescriptorPool(device, &createInfo, nullptr, pool);
}

auto DefaultAllocateSet(void*, VkDevice device, const VkDescriptorSetAllocateInfo& allocateInfo,
                        VkDescriptorSet* set) -> VkResult {
    return vkAllocateDescriptorSets(device, &allocateInfo, set);
}

auto DefaultFreeSet(void*, VkDevice device, VkDescriptorPool pool,
                    std::uint32_t descriptorSetCount,
                    const VkDescriptorSet* sets) -> VkResult {
    return vkFreeDescriptorSets(device, pool, descriptorSetCount, sets);
}

void DefaultDestroyPool(void*, VkDevice device, VkDescriptorPool pool) {
    vkDestroyDescriptorPool(device, pool, nullptr);
}

[[nodiscard]] auto ValidateDescriptorPoolCallbacks(
    const VulkanDescriptorPoolCallbacks& callbacks) -> Result<void> {
    if (!callbacks.createPool || !callbacks.allocateSet || !callbacks.freeSet ||
        !callbacks.destroyPool) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanDescriptorPoolCallbacks must provide every callback");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BuildExhaustedMessage(const VulkanDescriptorPoolBudget& budget,
                                         std::uint32_t poolCount) -> std::string {
    return "Descriptor pool exhausted: " + FormatDescriptorPoolBudget(budget, poolCount);
}

} // namespace

auto DefaultVulkanDescriptorPoolCallbacks() -> VulkanDescriptorPoolCallbacks {
    VulkanDescriptorPoolCallbacks callbacks{};
    callbacks.createPool = DefaultCreatePool;
    callbacks.allocateSet = DefaultAllocateSet;
    callbacks.freeSet = DefaultFreeSet;
    callbacks.destroyPool = DefaultDestroyPool;
    return callbacks;
}

auto ValidateDescriptorPoolBudget(const VulkanDescriptorPoolBudget& budget) -> Result<void> {
    if (budget.maxPools == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanDescriptorPoolBudget.maxPools must be greater than 0");
    }
    if (budget.setsPerPool == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanDescriptorPoolBudget.setsPerPool must be greater than 0");
    }
    if (budget.uniformBuffersPerPool == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "VulkanDescriptorPoolBudget.uniformBuffersPerPool must be greater than 0");
    }
    if (budget.combinedImageSamplersPerPool == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "VulkanDescriptorPoolBudget.combinedImageSamplersPerPool must be greater than 0");
    }
    return Result<void>::Ok();
}

auto FormatDescriptorPoolBudget(const VulkanDescriptorPoolBudget& budget,
                                std::uint32_t livePoolCount) -> std::string {
    return "pools=" + std::to_string(livePoolCount) + "/" + std::to_string(budget.maxPools) +
           ", setsPerPool=" + std::to_string(budget.setsPerPool) +
           ", uniformBuffersPerPool=" + std::to_string(budget.uniformBuffersPerPool) +
           ", combinedImageSamplersPerPool=" +
           std::to_string(budget.combinedImageSamplersPerPool);
}

VulkanDescriptorPoolManager::VulkanDescriptorPoolManager(
    VkDevice device, VulkanDescriptorPoolBudget budget, VulkanDescriptorPoolCallbacks callbacks)
    : device_(device), budget_(budget), callbacks_(callbacks) {}

VulkanDescriptorPoolManager::~VulkanDescriptorPoolManager() {
    Destroy();
}

VulkanDescriptorPoolManager::VulkanDescriptorPoolManager(
    VulkanDescriptorPoolManager&& other) noexcept
    : device_(other.device_),
      budget_(other.budget_),
      callbacks_(other.callbacks_),
      pools_(std::move(other.pools_)) {
    other.device_ = VK_NULL_HANDLE;
    other.pools_.clear();
}

auto VulkanDescriptorPoolManager::operator=(VulkanDescriptorPoolManager&& other) noexcept
    -> VulkanDescriptorPoolManager& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        budget_ = other.budget_;
        callbacks_ = other.callbacks_;
        pools_ = std::move(other.pools_);
        other.device_ = VK_NULL_HANDLE;
        other.pools_.clear();
    }
    return *this;
}

auto VulkanDescriptorPoolManager::Create(VkDevice device, VulkanDescriptorPoolBudget budget,
                                         VulkanDescriptorPoolCallbacks callbacks)
    -> Result<VulkanDescriptorPoolManager> {
    if (device == VK_NULL_HANDLE) {
        return Result<VulkanDescriptorPoolManager>::Err(
            ErrorCode::InvalidData, "VulkanDescriptorPoolManager requires a valid VkDevice");
    }

    auto budgetResult = ValidateDescriptorPoolBudget(budget);
    if (budgetResult.IsErr()) {
        return Result<VulkanDescriptorPoolManager>::Err(
            budgetResult.GetError(), std::string(budgetResult.GetMessage()));
    }

    auto callbackResult = ValidateDescriptorPoolCallbacks(callbacks);
    if (callbackResult.IsErr()) {
        return Result<VulkanDescriptorPoolManager>::Err(
            callbackResult.GetError(), std::string(callbackResult.GetMessage()));
    }

    return Result<VulkanDescriptorPoolManager>::Ok(
        VulkanDescriptorPoolManager(device, budget, callbacks));
}

void VulkanDescriptorPoolManager::Destroy() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        for (auto& record : pools_) {
            if (record.pool != VK_NULL_HANDLE) {
                callbacks_.destroyPool(callbacks_.context, device_, record.pool);
                record.pool = VK_NULL_HANDLE;
            }
        }
    }
    pools_.clear();
    device_ = VK_NULL_HANDLE;
}

auto VulkanDescriptorPoolManager::CreatePool() -> Result<void> {
    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[0].descriptorCount = budget_.uniformBuffersPerPool;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = budget_.combinedImageSamplersPerPool;

    VkDescriptorPoolCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    createInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    createInfo.maxSets = budget_.setsPerPool;
    createInfo.poolSizeCount = static_cast<std::uint32_t>(poolSizes.size());
    createInfo.pPoolSizes = poolSizes.data();

    VkDescriptorPool pool = VK_NULL_HANDLE;
    const VkResult result = callbacks_.createPool(callbacks_.context, device_, createInfo, &pool);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkCreateDescriptorPool", result) + " (" +
                FormatDescriptorPoolBudget(budget_, PoolCount()) + ")");
    }
    if (pool == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::Unknown, "vkCreateDescriptorPool returned null pool");
    }

    pools_.push_back(PoolRecord{pool});
    return Result<void>::Ok();
}

auto VulkanDescriptorPoolManager::Allocate(VkDescriptorSetLayout layout)
    -> Result<VulkanDescriptorSetAllocation> {
    if (!IsValid()) {
        return Result<VulkanDescriptorSetAllocation>::Err(
            ErrorCode::InvalidData, "VulkanDescriptorPoolManager is not initialized");
    }
    if (layout == VK_NULL_HANDLE) {
        return Result<VulkanDescriptorSetAllocation>::Err(
            ErrorCode::InvalidData, "Descriptor set allocation requires a valid layout");
    }

    std::uint32_t nextPoolIndex = 0;
    while (true) {
        const std::uint32_t existingPoolCount = PoolCount();
        for (std::uint32_t poolIndex = nextPoolIndex; poolIndex < existingPoolCount;
             ++poolIndex) {
            VkDescriptorSetAllocateInfo allocateInfo{};
            allocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            allocateInfo.descriptorPool = pools_[poolIndex].pool;
            allocateInfo.descriptorSetCount = 1;
            allocateInfo.pSetLayouts = &layout;

            VkDescriptorSet set = VK_NULL_HANDLE;
            const VkResult result =
                callbacks_.allocateSet(callbacks_.context, device_, allocateInfo, &set);
            if (result == VK_SUCCESS) {
                return Result<VulkanDescriptorSetAllocation>::Ok(
                    VulkanDescriptorSetAllocation{set, poolIndex});
            }
            if (IsPoolCapacityFailure(result)) {
                nextPoolIndex = poolIndex + 1;
                continue;
            }
            return Result<VulkanDescriptorSetAllocation>::Err(
                VkResultToErrorCode(result),
                BuildVkErrorMessage("vkAllocateDescriptorSets", result) + " (" +
                    FormatDescriptorPoolBudget(budget_, PoolCount()) + ")");
        }

        if (PoolCount() >= budget_.maxPools) {
            return Result<VulkanDescriptorSetAllocation>::Err(
                ErrorCode::DescriptorPoolExhausted, BuildExhaustedMessage(budget_, PoolCount()));
        }

        auto createResult = CreatePool();
        if (createResult.IsErr()) {
            return Result<VulkanDescriptorSetAllocation>::Err(
                createResult.GetError(), std::string(createResult.GetMessage()));
        }

        const std::uint32_t newPoolIndex = PoolCount() - 1;
        VkDescriptorSetAllocateInfo allocateInfo{};
        allocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocateInfo.descriptorPool = pools_[newPoolIndex].pool;
        allocateInfo.descriptorSetCount = 1;
        allocateInfo.pSetLayouts = &layout;

        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkResult result =
            callbacks_.allocateSet(callbacks_.context, device_, allocateInfo, &set);
        if (result == VK_SUCCESS) {
            return Result<VulkanDescriptorSetAllocation>::Ok(
                VulkanDescriptorSetAllocation{set, newPoolIndex});
        }
        if (IsPoolCapacityFailure(result)) {
            nextPoolIndex = newPoolIndex + 1;
            continue;
        }
        return Result<VulkanDescriptorSetAllocation>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkAllocateDescriptorSets", result) + " (" +
                FormatDescriptorPoolBudget(budget_, PoolCount()) + ")");
    }
}

void VulkanDescriptorPoolManager::Free(VulkanDescriptorSetAllocation allocation) noexcept {
    if (!IsValid() || allocation.set == VK_NULL_HANDLE || allocation.poolIndex >= pools_.size()) {
        return;
    }

    const VkDescriptorPool pool = pools_[allocation.poolIndex].pool;
    callbacks_.freeSet(callbacks_.context, device_, pool, 1, &allocation.set);
}

} // namespace duct::rhi::vulkan
