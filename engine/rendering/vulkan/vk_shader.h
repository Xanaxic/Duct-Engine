#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <string>

namespace duct::rhi::vulkan {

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
    static auto Create(VkDevice device, VkShaderStageFlagBits stage,
                       std::span<const std::byte> spirvBytes, const char* entryPoint,
                       const char* debugName = nullptr)
        -> Result<VulkanShaderModule>;

    [[nodiscard]] VkShaderModule GetVkShaderModule() const noexcept { return module_; }
    [[nodiscard]] VkShaderStageFlagBits GetStage() const noexcept { return stage_; }
    [[nodiscard]] const char* GetEntryPoint() const noexcept { return entryPoint_.c_str(); }
    [[nodiscard]] bool IsValid() const noexcept { return module_ != VK_NULL_HANDLE; }

  private:
    VulkanShaderModule(VkDevice device, VkShaderModule module, VkShaderStageFlagBits stage,
                       std::string entryPoint);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkShaderModule module_ = VK_NULL_HANDLE;
    VkShaderStageFlagBits stage_{};
    std::string entryPoint_ = "main";
};

} // namespace duct::rhi::vulkan
