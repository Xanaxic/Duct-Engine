#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_pipeline_cache.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

namespace duct::rhi::vulkan {

struct PipelineCreation {
    VkPipelineCache cache = VK_NULL_HANDLE;
    VkPipelineCreationFeedback feedback{};
    VkResult result = VK_SUCCESS;
    std::uint64_t elapsedNs = 0;
    PipelineRecipeWriter* recipe = nullptr;
    std::span<const PipelineRecipeSignature> seedDirectory;
    bool prewarm = false;
    bool attempted = false;
};

// Vulkan pipeline layout wrapper.
// Move-only. Destructor releases VkPipelineLayout.
class PipelineLayout {
  public:
    PipelineLayout() noexcept = default;
    ~PipelineLayout();

    PipelineLayout(const PipelineLayout&) = delete;
    auto operator=(const PipelineLayout&) -> PipelineLayout& = delete;
    PipelineLayout(PipelineLayout&& other) noexcept;
    auto operator=(PipelineLayout&& other) noexcept -> PipelineLayout&;

    // Create a pipeline layout with bind group layouts and push constant ranges.
    static auto Create(VkDevice device, std::span<const VkDescriptorSetLayout> descriptorSetLayouts,
                       std::span<const VkPushConstantRange> pushConstantRanges,
                       std::span<const rhi::PushConstantRange> rhiPushConstantRanges,
                       const char* debugName = nullptr) -> Result<PipelineLayout>;

    [[nodiscard]] VkPipelineLayout GetVkPipelineLayout() const noexcept { return layout_; }
    [[nodiscard]] bool IsValid() const noexcept { return layout_ != VK_NULL_HANDLE; }
    [[nodiscard]] const std::vector<rhi::PushConstantRange>&
    GetPushConstantRanges() const noexcept {
        return pushConstantRanges_;
    }

  private:
    PipelineLayout(VkDevice device, VkPipelineLayout layout);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    std::vector<rhi::PushConstantRange> pushConstantRanges_{};
};

// Vulkan graphics pipeline wrapper.
// Uses dynamic rendering (Vulkan 1.3), dynamic viewport/scissor state.
// v0: single color attachment, optional depth attachment. Color blending is
// configurable per-pipeline via CreateInfo.colorBlendAttachment (default: disabled).
class GraphicsPipeline {
  public:
    GraphicsPipeline() noexcept = default;
    ~GraphicsPipeline();

    GraphicsPipeline(const GraphicsPipeline&) = delete;
    auto operator=(const GraphicsPipeline&) -> GraphicsPipeline& = delete;
    GraphicsPipeline(GraphicsPipeline&& other) noexcept;
    auto operator=(GraphicsPipeline&& other) noexcept -> GraphicsPipeline&;

    struct CreateInfo {
        VkDevice device = VK_NULL_HANDLE;
        VkShaderModule vertexShader = VK_NULL_HANDLE;
        VkShaderModule fragmentShader = VK_NULL_HANDLE;
        const char* vertexEntryPoint = "main";
        const char* fragmentEntryPoint = "main";
        VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
        VkFormat colorAttachmentFormat = VK_FORMAT_UNDEFINED;
        VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        std::vector<VkVertexInputBindingDescription> vertexBindings;
        std::vector<VkVertexInputAttributeDescription> vertexAttributes;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        // Depth state — all defaulted to depth-off.
        bool depthTestEnable = false;
        bool depthWriteEnable = false;
        VkCompareOp depthCompareOp = VK_COMPARE_OP_LESS;
        VkFormat depthAttachmentFormat = VK_FORMAT_UNDEFINED;
        // Color blend state — default: no blending.
        VkPipelineColorBlendAttachmentState colorBlendAttachment{};
        VkPolygonMode polygonMode = VK_POLYGON_MODE_FILL;
        VkCullModeFlags cullMode = VK_CULL_MODE_NONE;
        VkFrontFace frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        const char* debugName = nullptr;
    };

    static auto Create(const CreateInfo& info, PipelineCreation* creation = nullptr)
        -> Result<GraphicsPipeline>;

    [[nodiscard]] VkPipeline GetVkPipeline() const noexcept { return pipeline_; }
    [[nodiscard]] VkFormat GetColorAttachmentFormat() const noexcept {
        return colorAttachmentFormat_;
    }
    [[nodiscard]] VkFormat GetDepthAttachmentFormat() const noexcept {
        return depthAttachmentFormat_;
    }
    [[nodiscard]] auto VertexStrides() const noexcept -> const VertexBufferStrides& {
        return vertexStrides_;
    }
    [[nodiscard]] bool WritesDepth() const noexcept { return depthWriteEnable_; }
    [[nodiscard]] bool IsValid() const noexcept { return pipeline_ != VK_NULL_HANDLE; }

  private:
    GraphicsPipeline(VkDevice device, VkPipeline pipeline, VkFormat colorAttachmentFormat,
                     VkFormat depthAttachmentFormat, bool depthWriteEnable);
    void Destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkFormat colorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat depthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    bool depthWriteEnable_ = false;
    VertexBufferStrides vertexStrides_{};
};

class ComputePipeline {
  public:
    ComputePipeline() noexcept = default;
    ~ComputePipeline();
    ComputePipeline(const ComputePipeline&) = delete;
    auto operator=(const ComputePipeline&) -> ComputePipeline& = delete;
    ComputePipeline(ComputePipeline&& other) noexcept;
    auto operator=(ComputePipeline&& other) noexcept -> ComputePipeline&;
    static auto Create(VkDevice device, VkShaderModule shader, const char* entryPoint,
                       VkPipelineLayout layout, PipelineHandle layoutHandle, const char* debugName,
                       PipelineCreation* creation = nullptr) -> Result<ComputePipeline>;
    [[nodiscard]] auto GetVkPipeline() const noexcept -> VkPipeline { return pipeline_; }
    [[nodiscard]] auto Layout() const noexcept -> PipelineHandle { return layout_; }
    [[nodiscard]] auto IsValid() const noexcept -> bool { return pipeline_ != VK_NULL_HANDLE; }

  private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    PipelineHandle layout_{};
};

} // namespace duct::rhi::vulkan
