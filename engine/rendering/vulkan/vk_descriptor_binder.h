#pragma once

#include "vk_descriptor.h"
#include "vk_descriptor_pool_manager.h"

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

class VulkanBuffer;
class VulkanSampler;
class VulkanTexture;

namespace detail {

[[nodiscard]] inline auto
ValidateBindGroupLayoutSlotCompatibility(std::span<const BindGroupLayoutHandle> pipelineLayoutSlots,
                                         std::uint32_t groupIndex,
                                         BindGroupLayoutHandle bindGroupLayout) -> Result<void> {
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

struct VulkanDescriptorBinderCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<Result<std::reference_wrapper<VulkanBuffer>>(BufferHandle)> getBuffer;
    std::function<Result<BufferInfo>(BufferHandle)> getBufferInfo;
    std::function<Result<std::reference_wrapper<VulkanTexture>>(TextureHandle)> getTexture;
    std::function<Result<TextureInfo>(TextureHandle)> getTextureInfo;
    std::function<Result<std::reference_wrapper<VulkanSampler>>(SamplerHandle)> getSampler;
};

struct VulkanDescriptorBinderInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    VulkanDescriptorBinderCallbacks callbacks;
};

class VulkanDescriptorBinder {
  public:
    VulkanDescriptorBinder() noexcept = default;
    ~VulkanDescriptorBinder();

    VulkanDescriptorBinder(const VulkanDescriptorBinder&) = delete;
    auto operator=(const VulkanDescriptorBinder&) -> VulkanDescriptorBinder& = delete;
    VulkanDescriptorBinder(VulkanDescriptorBinder&& other) noexcept = delete;
    auto operator=(VulkanDescriptorBinder&& other) noexcept -> VulkanDescriptorBinder& = delete;

    [[nodiscard]] auto Init(VulkanDescriptorBinderInitInfo info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
        -> Result<BindGroupLayoutHandle>;
    void DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept;
    [[nodiscard]] auto GetDescriptorLayout(BindGroupLayoutHandle handle)
        -> Result<std::reference_wrapper<VulkanDescriptorLayout>>;

    [[nodiscard]] auto AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle>;
    void FreeBindGroup(BindGroupHandle set) noexcept;
    [[nodiscard]] auto GetDescriptorSet(BindGroupHandle handle) -> Result<VkDescriptorSet>;
    [[nodiscard]] auto
    ValidateBindGroupBinding(std::uint32_t groupIndex,
                             std::span<const BindGroupLayoutHandle> pipelineLayoutSlots,
                             BindGroupHandle bindGroup) -> Result<VkDescriptorSet>;

    [[nodiscard]] auto UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void>;

  private:
    struct DescriptorLayoutEntry {
        VulkanDescriptorLayout layout;
        std::vector<BindGroupLayoutEntry> bindings;
        std::uint32_t generation = 0;
        bool inUse = false;
    };

    struct DescriptorSetEntry {
        VkDescriptorSet vkSet = VK_NULL_HANDLE;
        std::uint32_t descriptorPoolIndex = 0;
        BindGroupLayoutHandle layout;
        std::uint32_t generation = 0;
        bool inUse = false;
    };

    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    [[nodiscard]] auto GetDescriptorLayoutEntry(BindGroupLayoutHandle handle, const char* operation)
        -> Result<std::reference_wrapper<DescriptorLayoutEntry>>;
    [[nodiscard]] auto GetDescriptorSetEntry(BindGroupHandle handle, const char* operation)
        -> Result<std::reference_wrapper<DescriptorSetEntry>>;

    VkDevice device_ = VK_NULL_HANDLE;
    VulkanDescriptorBinderCallbacks callbacks_{};
    std::vector<DescriptorLayoutEntry> bindGroupLayouts_;
    std::vector<std::uint32_t> freeDescriptorLayoutIndices_;
    std::vector<DescriptorSetEntry> descriptorSets_;
    std::vector<std::uint32_t> freeDescriptorSetIndices_;
    VulkanDescriptorPoolManager descriptorPoolManager_;
};

} // namespace duct::rhi::vulkan
