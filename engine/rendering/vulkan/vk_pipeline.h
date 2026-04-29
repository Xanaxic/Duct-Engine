#pragma once

#include "engine/core/error/result.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>

namespace duct {
namespace rhi {
namespace vulkan {

// Vulkan pipeline layout wrapper.
// Move-only. Destructor releases VkPipelineLayout.
class VulkanPipelineLayout {
public:
    VulkanPipelineLayout() noexcept = default;
    ~VulkanPipelineLayout();

    VulkanPipelineLayout(const VulkanPipelineLayout&) = delete;
    auto operator=(const VulkanPipelineLayout&) -> VulkanPipelineLayout& = delete;
    VulkanPipelineLayout(VulkanPipelineLayout&& other) noexcept;
    auto operator=(VulkanPipelineLayout&& other) noexcept -> VulkanPipelineLayout&;

    // Create a pipeline layout with descriptor set layouts.
    static auto Create(VkDevice device,
                       std::span<const VkDescriptorSetLayout> descriptorSetLayouts,
                       const char* debugName = nullptr) -> Result<VulkanPipelineLayout>;

    [[nodiscard]] VkPipelineLayout GetVkPipelineLayout() const noexcept { return layout_; }
    [[nodiscard]] bool IsValid() const noexcept { return layout_ != VK_NULL_HANDLE; }

private:
    VulkanPipelineLayout(VkDevice device, VkPipelineLayout layout);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
};

// Vulkan graphics pipeline wrapper.
// Uses dynamic rendering (Vulkan 1.3), dynamic viewport/scissor state.
// v0: single color attachment, no depth, no blending configuration.
class VulkanGraphicsPipeline {
public:
    VulkanGraphicsPipeline() noexcept = default;
    ~VulkanGraphicsPipeline();

    VulkanGraphicsPipeline(const VulkanGraphicsPipeline&) = delete;
    auto operator=(const VulkanGraphicsPipeline&) -> VulkanGraphicsPipeline& = delete;
    VulkanGraphicsPipeline(VulkanGraphicsPipeline&& other) noexcept;
    auto operator=(VulkanGraphicsPipeline&& other) noexcept -> VulkanGraphicsPipeline&;

    struct CreateInfo {
        VkDevice device = VK_NULL_HANDLE;
        VkShaderModule vertexShader = VK_NULL_HANDLE;
        VkShaderModule fragmentShader = VK_NULL_HANDLE;
        VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
        VkFormat colorAttachmentFormat = VK_FORMAT_UNDEFINED;
        VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        std::vector<VkVertexInputBindingDescription> vertexBindings;
        std::vector<VkVertexInputAttributeDescription> vertexAttributes;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        const char* debugName = nullptr;
    };

    static auto Create(const CreateInfo& info) -> Result<VulkanGraphicsPipeline>;

    [[nodiscard]] VkPipeline GetVkPipeline() const noexcept { return pipeline_; }
    [[nodiscard]] bool IsValid() const noexcept { return pipeline_ != VK_NULL_HANDLE; }

private:
    VulkanGraphicsPipeline(VkDevice device, VkPipeline pipeline);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
