#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <vulkan/vulkan.h>

namespace duct::rhi::vulkan {

class Buffer;
class Texture;
class Sampler;

// RAII wrapper for VkDescriptorSetLayout.
class DescriptorLayout {
  public:
    DescriptorLayout() noexcept = default;
    ~DescriptorLayout();

    DescriptorLayout(const DescriptorLayout&) = delete;
    auto operator=(const DescriptorLayout&) -> DescriptorLayout& = delete;
    DescriptorLayout(DescriptorLayout&& other) noexcept;
    auto operator=(DescriptorLayout&& other) noexcept -> DescriptorLayout&;

    static auto Create(VkDevice device, const BindGroupLayoutDesc& desc)
        -> Result<DescriptorLayout>;

    [[nodiscard]] VkDescriptorSetLayout GetVkDescriptorSetLayout() const noexcept {
        return layout_;
    }
    [[nodiscard]] bool IsValid() const noexcept { return layout_ != VK_NULL_HANDLE; }
    [[nodiscard]] auto Digest() const noexcept -> const core::Sha256Digest& { return digest_; }

  private:
    DescriptorLayout(VkDevice device, VkDescriptorSetLayout layout);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    core::Sha256Digest digest_;
};

} // namespace duct::rhi::vulkan
