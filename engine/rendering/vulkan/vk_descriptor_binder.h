#pragma once

#include "engine/rendering/vulkan/pipeline/vk_descriptor.h"
#include "engine/rendering/vulkan/vk_descriptor_pool_manager.h"

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

class Buffer;
class Sampler;
class Texture;

namespace detail {

[[nodiscard]] inline auto
ValidateBindGroupLayoutSlot(std::span<const BindGroupLayoutHandle> pipelineLayoutSlots,
                            std::uint32_t groupIndex, BindGroupLayoutHandle bindGroupLayout)
    -> Result<void> {
    if (!bindGroupLayout.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: bind group layout handle is invalid",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (groupIndex >= pipelineLayoutSlots.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: group index is outside pipeline layout slots",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (bindGroupLayout != pipelineLayoutSlots[groupIndex]) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetBindGroup: bind group layout does not match pipeline layout slot",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace detail

struct DescriptorBinderCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<Result<std::reference_wrapper<Buffer>>(BufferHandle)> getBuffer;
    std::function<Result<BufferInfo>(BufferHandle)> getBufferInfo;
    std::function<Result<std::reference_wrapper<Texture>>(TextureHandle)> getTexture;
    std::function<Result<TextureInfo>(TextureHandle)> getTextureInfo;
    std::function<Result<std::reference_wrapper<Sampler>>(SamplerHandle)> getSampler;
    std::function<Result<VkAccelerationStructureKHR>(AccelerationStructureHandle)> getTlas;
};

struct DescriptorBinderInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    VkDeviceSize uniformBufferOffsetAlignment = 1;
    VkDeviceSize maxUniformBufferRange = 0;
    VkDeviceSize storageBufferOffsetAlignment = 1;
    VkDeviceSize maxStorageBufferRange = 0;
    DescriptorBinderCallbacks callbacks;
    std::uint32_t indexedVersions = 0;
    IndexedTableReservation indexedTable{};
};

class DescriptorBinder {
  public:
    DescriptorBinder() noexcept = default;
    ~DescriptorBinder();

    DescriptorBinder(const DescriptorBinder&) = delete;
    auto operator=(const DescriptorBinder&) -> DescriptorBinder& = delete;
    DescriptorBinder(DescriptorBinder&& other) noexcept = delete;
    auto operator=(DescriptorBinder&& other) noexcept -> DescriptorBinder& = delete;

    [[nodiscard]] auto Init(DescriptorBinderInitInfo info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
        -> Result<BindGroupLayoutHandle>;
    void DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept;
    [[nodiscard]] auto GetDescriptorLayout(BindGroupLayoutHandle handle)
        -> Result<std::reference_wrapper<DescriptorLayout>>;

    [[nodiscard]] auto AllocateBindGroup(BindGroupLayoutHandle layout,
                                         std::optional<std::uint32_t> version = {})
        -> Result<BindGroupHandle>;
    void FreeBindGroup(BindGroupHandle set) noexcept;
    [[nodiscard]] auto SetIndexedBindGroupPublished(BindGroupHandle group, bool published)
        -> Result<void>;
    [[nodiscard]] auto GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet>;
    [[nodiscard]] auto
    ValidateBindGroupBinding(std::uint32_t groupIndex,
                             std::span<const BindGroupLayoutHandle> pipelineLayoutSlots,
                             BindGroupHandle bindGroup) -> Result<VkDescriptorSet>;

    [[nodiscard]] auto CountStorageImages(std::span<const BindGroupLayoutHandle> layouts)
        -> Result<std::uint64_t>;
    [[nodiscard]] auto ValidateIndexedPipelineLimits(std::span<const BindGroupLayoutHandle> layouts,
                                                     VkPhysicalDevice physicalDevice)
        -> Result<void>;
    [[nodiscard]] auto UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void>;

  private:
    struct DescriptorLayoutEntry {
        DescriptorLayout layout;
        std::vector<BindGroupLayoutEntry> bindings;
        std::uint32_t generation = 0;
        bool inUse = false;
        DescriptorLayoutMode mode = DescriptorLayoutMode::Conventional;
    };

    struct DescriptorSetEntry {
        std::vector<bool> initialized;
        VkDescriptorSet vkSet = VK_NULL_HANDLE;
        std::uint32_t descriptorPoolIndex = 0;
        BindGroupLayoutHandle layout;
        std::uint32_t generation = 0;
        bool inUse = false;
        std::optional<std::uint32_t> version;
        bool published = false;
    };

    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    [[nodiscard]] auto GetDescriptorLayoutEntry(BindGroupLayoutHandle handle, const char* operation)
        -> Result<std::reference_wrapper<DescriptorLayoutEntry>>;
    [[nodiscard]] auto GetDescriptorSetEntry(BindGroupHandle handle, const char* operation)
        -> Result<std::reference_wrapper<DescriptorSetEntry>>;

    VkDevice device_ = VK_NULL_HANDLE;
    VkDeviceSize uniformBufferOffsetAlignment_ = 1;
    VkDeviceSize maxUniformBufferRange_ = 0;
    VkDeviceSize storageBufferOffsetAlignment_ = 1;
    VkDeviceSize maxStorageBufferRange_ = 0;
    DescriptorBinderCallbacks callbacks_{};
    std::vector<DescriptorLayoutEntry> bindGroupLayouts_;
    std::vector<std::uint32_t> freeDescriptorLayoutIndices_;
    std::vector<DescriptorSetEntry> descriptorSets_;
    std::vector<std::uint32_t> freeDescriptorSetIndices_;
    DescriptorPoolManager descriptorPoolManager_;
    VkDescriptorPool indexedPool_ = VK_NULL_HANDLE;
    std::vector<bool> indexedVersions_;
    IndexedTableReservation indexedTable_{};
};

} // namespace duct::rhi::vulkan
