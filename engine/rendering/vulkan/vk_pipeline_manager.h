#pragma once

#include "vk_descriptor.h"
#include "vk_pipeline.h"
#include "vk_shader.h"

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

struct VulkanPipelineManagerCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<Result<std::reference_wrapper<VulkanDescriptorLayout>>(BindGroupLayoutHandle)>
        getDescriptorLayout;
};

struct VulkanPipelineManagerInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    std::uint32_t maxBindGroups = 0;
    std::uint32_t maxPushConstantBytes = 0;
    VulkanPipelineManagerCallbacks callbacks;
};

class VulkanPipelineManager {
  public:
    VulkanPipelineManager() noexcept = default;
    ~VulkanPipelineManager();

    VulkanPipelineManager(const VulkanPipelineManager&) = delete;
    auto operator=(const VulkanPipelineManager&) -> VulkanPipelineManager& = delete;
    VulkanPipelineManager(VulkanPipelineManager&& other) noexcept = delete;
    auto operator=(VulkanPipelineManager&& other) noexcept -> VulkanPipelineManager& = delete;

    [[nodiscard]] auto Init(VulkanPipelineManagerInitInfo info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle>;
    void DestroyShaderModule(ShaderHandle handle) noexcept;
    [[nodiscard]] auto GetShaderModule(ShaderHandle handle)
        -> Result<std::reference_wrapper<VulkanShaderModule>>;

    [[nodiscard]] auto CreatePipelineLayout(const PipelineLayoutDesc& desc)
        -> Result<PipelineHandle>;
    void DestroyPipelineLayout(PipelineHandle handle) noexcept;
    [[nodiscard]] auto GetPipelineLayout(PipelineHandle handle)
        -> Result<std::reference_wrapper<VulkanPipelineLayout>>;
    [[nodiscard]] auto GetPipelineLayoutBindGroupLayouts(PipelineHandle handle) const
        -> Result<std::reference_wrapper<const std::vector<BindGroupLayoutHandle>>>;

    [[nodiscard]] auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
        -> Result<PipelineHandle>;
    void DestroyGraphicsPipeline(PipelineHandle handle) noexcept;
    [[nodiscard]] auto GetGraphicsPipeline(PipelineHandle handle)
        -> Result<std::reference_wrapper<VulkanGraphicsPipeline>>;

  private:
    struct ShaderEntry {
        VulkanShaderModule shader;
        std::uint32_t generation = 0;
    };

    struct PipelineLayoutEntry {
        VulkanPipelineLayout layout;
        std::vector<BindGroupLayoutHandle> bindGroupLayouts;
        std::uint32_t generation = 0;
    };

    struct PipelineEntry {
        VulkanGraphicsPipeline pipeline;
        std::uint32_t generation = 0;
    };

    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;

    VkDevice device_ = VK_NULL_HANDLE;
    std::uint32_t maxBindGroups_ = 0;
    std::uint32_t maxPushConstantBytes_ = 0;
    VulkanPipelineManagerCallbacks callbacks_{};
    std::vector<ShaderEntry> shaders_;
    std::vector<std::uint32_t> freeShaderIndices_;
    std::vector<PipelineLayoutEntry> pipelineLayouts_;
    std::vector<std::uint32_t> freePipelineLayoutIndices_;
    std::vector<PipelineEntry> pipelines_;
    std::vector<std::uint32_t> freePipelineIndices_;
};

} // namespace duct::rhi::vulkan
