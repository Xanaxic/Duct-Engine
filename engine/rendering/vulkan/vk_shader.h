#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>

namespace duct {
namespace rhi {
namespace vulkan {

// Vulkan shader module wrapper.
// Move-only. Destructor releases VkShaderModule.
class VulkanShaderModule {
public:
    VulkanShaderModule() noexcept = default;
    ~VulkanShaderModule();

    VulkanShaderModule(const VulkanShaderModule&) = delete;
    auto operator=(const VulkanShaderModule&) -> VulkanShaderModule& = delete;
    VulkanShaderModule(VulkanShaderModule&& other) noexcept;
    auto operator=(VulkanShaderModule&& other) noexcept -> VulkanShaderModule&;

    // Create from SPIR-V byte span. Validates magic number.
    // stage: VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_FRAGMENT_BIT, etc.
    static auto Create(VkDevice device,
                       VkShaderStageFlagBits stage,
                       std::span<const std::byte> spirvBytes,
                       const char* debugName = nullptr) -> Result<VulkanShaderModule>;

    [[nodiscard]] VkShaderModule GetVkShaderModule() const noexcept { return module_; }
    [[nodiscard]] VkShaderStageFlagBits GetStage() const noexcept { return stage_; }
    [[nodiscard]] bool IsValid() const noexcept { return module_ != VK_NULL_HANDLE; }

private:
    VulkanShaderModule(VkDevice device, VkShaderModule module, VkShaderStageFlagBits stage);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkShaderModule module_ = VK_NULL_HANDLE;
    VkShaderStageFlagBits stage_{};
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
