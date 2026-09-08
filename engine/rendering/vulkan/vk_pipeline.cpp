#include "vk_pipeline.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <array>
#include <span>
#include <utility>

namespace duct::rhi::vulkan {

// ── Helpers ──────────────────────────────────────────────────────

// ── VulkanPipelineLayout ─────────────────────────────────────────

VulkanPipelineLayout::VulkanPipelineLayout(VkDevice device, VkPipelineLayout layout)
    : device_(device), layout_(layout) {}

VulkanPipelineLayout::~VulkanPipelineLayout() {
    Destroy();
}

VulkanPipelineLayout::VulkanPipelineLayout(VulkanPipelineLayout&& other) noexcept
    : device_(other.device_), layout_(other.layout_),
      pushConstantRanges_(std::move(other.pushConstantRanges_)) {
    other.device_ = VK_NULL_HANDLE;
    other.layout_ = VK_NULL_HANDLE;
    other.pushConstantRanges_.clear();
}

auto VulkanPipelineLayout::operator=(VulkanPipelineLayout&& other) noexcept
    -> VulkanPipelineLayout& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        layout_ = other.layout_;
        pushConstantRanges_ = std::move(other.pushConstantRanges_);
        other.device_ = VK_NULL_HANDLE;
        other.layout_ = VK_NULL_HANDLE;
        other.pushConstantRanges_.clear();
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanPipelineLayout::Create(VkDevice device,
                                  std::span<const VkDescriptorSetLayout> descriptorSetLayouts,
                                  std::span<const VkPushConstantRange> pushConstantRanges,
                                  std::span<const rhi::PushConstantRange> rhiPushConstantRanges,
                                  const char* debugName) -> Result<VulkanPipelineLayout> {
    VkPipelineLayoutCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    createInfo.setLayoutCount = static_cast<std::uint32_t>(descriptorSetLayouts.size());
    createInfo.pSetLayouts = descriptorSetLayouts.empty() ? nullptr : descriptorSetLayouts.data();
    createInfo.pushConstantRangeCount = static_cast<std::uint32_t>(pushConstantRanges.size());
    createInfo.pPushConstantRanges =
        pushConstantRanges.empty() ? nullptr : pushConstantRanges.data();

    VkPipelineLayout layout = VK_NULL_HANDLE;
    const VkResult result = vkCreatePipelineLayout(device, &createInfo, nullptr, &layout);
    if (result != VK_SUCCESS) {
        return Result<VulkanPipelineLayout>::Err(MakeVkError("vkCreatePipelineLayout", result));
    }

    // Debug naming (best-effort)
    if (debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_PIPELINE_LAYOUT,
                           reinterpret_cast<std::uint64_t>(layout), debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"}, "Pipeline layout created: name=%s",
                   debugName ? debugName : "(unnamed)");

    auto resultLayout = VulkanPipelineLayout(device, layout);
    resultLayout.pushConstantRanges_.assign(rhiPushConstantRanges.begin(),
                                            rhiPushConstantRanges.end());

    return Result<VulkanPipelineLayout>::Ok(std::move(resultLayout));
}

// ── Destroy ──────────────────────────────────────────────────────

void VulkanPipelineLayout::Destroy() noexcept {
    if (layout_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, layout_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
}

// ── VulkanGraphicsPipeline helpers ────────────────────────────────

// ── VulkanGraphicsPipeline ────────────────────────────────────────

VulkanGraphicsPipeline::VulkanGraphicsPipeline(VkDevice device, VkPipeline pipeline,
                                               VkFormat colorAttachmentFormat,
                                               VkFormat depthAttachmentFormat,
                                               bool depthWriteEnable)
    : device_(device), pipeline_(pipeline), colorAttachmentFormat_(colorAttachmentFormat),
      depthAttachmentFormat_(depthAttachmentFormat), depthWriteEnable_(depthWriteEnable) {}

VulkanGraphicsPipeline::~VulkanGraphicsPipeline() {
    Destroy();
}

VulkanGraphicsPipeline::VulkanGraphicsPipeline(VulkanGraphicsPipeline&& other) noexcept
    : device_(other.device_), pipeline_(other.pipeline_),
      colorAttachmentFormat_(other.colorAttachmentFormat_),
      depthAttachmentFormat_(other.depthAttachmentFormat_),
      depthWriteEnable_(other.depthWriteEnable_) {
    other.device_ = VK_NULL_HANDLE;
    other.pipeline_ = VK_NULL_HANDLE;
    other.colorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    other.depthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
}

auto VulkanGraphicsPipeline::operator=(VulkanGraphicsPipeline&& other) noexcept
    -> VulkanGraphicsPipeline& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        pipeline_ = other.pipeline_;
        colorAttachmentFormat_ = other.colorAttachmentFormat_;
        depthAttachmentFormat_ = other.depthAttachmentFormat_;
        depthWriteEnable_ = other.depthWriteEnable_;
        other.device_ = VK_NULL_HANDLE;
        other.pipeline_ = VK_NULL_HANDLE;
        other.colorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
        other.depthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    }
    return *this;
}

// ── Create ────────────────────────────────────────────────────────

auto VulkanGraphicsPipeline::Create(const CreateInfo& info) -> Result<VulkanGraphicsPipeline> {
    // Validate inputs
    if (info.device == VK_NULL_HANDLE) {
        return Result<VulkanGraphicsPipeline>::Err(ErrorCode::InvalidData,
                                                   "VulkanGraphicsPipeline::Create: device is null",
                                                   duct::ErrorSubsystem::Rendering);
    }
    if (info.vertexShader == VK_NULL_HANDLE) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: vertex shader is null",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.fragmentShader == VK_NULL_HANDLE) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: fragment shader is null",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.vertexEntryPoint == nullptr || info.vertexEntryPoint[0] == '\0') {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: vertex entry point is empty",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.fragmentEntryPoint == nullptr || info.fragmentEntryPoint[0] == '\0') {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: fragment entry point is empty",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.pipelineLayout == VK_NULL_HANDLE) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: pipeline layout is null",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.colorAttachmentFormat == VK_FORMAT_UNDEFINED) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData,
            "VulkanGraphicsPipeline::Create: color attachment format is undefined",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.width == 0 || info.height == 0) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: width/height must be > 0",
            duct::ErrorSubsystem::Rendering);
    }

    // Shader stages
    VkPipelineShaderStageCreateInfo shaderStages[2]{};

    shaderStages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaderStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    shaderStages[0].module = info.vertexShader;
    shaderStages[0].pName = info.vertexEntryPoint;

    shaderStages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaderStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    shaderStages[1].module = info.fragmentShader;
    shaderStages[1].pName = info.fragmentEntryPoint;

    // Vertex input state
    VkPipelineVertexInputStateCreateInfo vertexInputInfo{};
    vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInputInfo.vertexBindingDescriptionCount =
        static_cast<uint32_t>(info.vertexBindings.size());
    vertexInputInfo.pVertexBindingDescriptions =
        info.vertexBindings.empty() ? nullptr : info.vertexBindings.data();
    vertexInputInfo.vertexAttributeDescriptionCount =
        static_cast<uint32_t>(info.vertexAttributes.size());
    vertexInputInfo.pVertexAttributeDescriptions =
        info.vertexAttributes.empty() ? nullptr : info.vertexAttributes.data();

    // Input assembly
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = info.topology;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    // Dynamic rendering pipeline create info
    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachmentFormats = &info.colorAttachmentFormat;
    if (info.depthAttachmentFormat != VK_FORMAT_UNDEFINED) {
        renderingInfo.depthAttachmentFormat = info.depthAttachmentFormat;
    }

    // Dynamic state (viewport + scissor)
    std::array<VkDynamicState, 2> dynamicStates = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
    };

    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    // Viewport state (counts only — actual viewport/scissor set dynamically)
    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    // Rasterization state
    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_FALSE;
    rasterizer.lineWidth = 1.0f;

    // Multisample state
    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    multisampling.sampleShadingEnable = VK_FALSE;

    // Depth-stencil state (optional — only when depthAttachmentFormat is set).
    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = info.depthTestEnable ? VK_TRUE : VK_FALSE;
    depthStencil.depthWriteEnable = info.depthWriteEnable ? VK_TRUE : VK_FALSE;
    depthStencil.depthCompareOp = info.depthCompareOp;
    depthStencil.depthBoundsTestEnable = VK_FALSE;
    depthStencil.stencilTestEnable = VK_FALSE;
    depthStencil.minDepthBounds = 0.0f;
    depthStencil.maxDepthBounds = 1.0f;

    // Color blend state — controlled by caller via CreateInfo.colorBlendAttachment.
    const VkPipelineColorBlendAttachmentState& colorBlendAttachment = info.colorBlendAttachment;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable = VK_FALSE;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments = &colorBlendAttachment;

    // Assemble and create
    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.pNext = &renderingInfo; // Dynamic rendering
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = shaderStages;
    pipelineInfo.pVertexInputState = &vertexInputInfo;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState =
        (info.depthAttachmentFormat != VK_FORMAT_UNDEFINED) ? &depthStencil : nullptr;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = info.pipelineLayout;
    pipelineInfo.renderPass = VK_NULL_HANDLE; // Dynamic rendering — no render pass
    pipelineInfo.subpass = 0;
    pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;
    pipelineInfo.basePipelineIndex = -1;

    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult result = vkCreateGraphicsPipelines(info.device, VK_NULL_HANDLE, 1, &pipelineInfo,
                                                nullptr, &pipeline);
    if (result != VK_SUCCESS) {
        return Result<VulkanGraphicsPipeline>::Err(
            MakeVkError("vkCreateGraphicsPipelines", result));
    }

    // Debug naming (best-effort)
    if (info.debugName) {
        SetDebugObjectName(info.device, VK_OBJECT_TYPE_PIPELINE,
                           reinterpret_cast<std::uint64_t>(pipeline), info.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"}, "Graphics pipeline created: name=%s",
                   info.debugName ? info.debugName : "(unnamed)");

    return Result<VulkanGraphicsPipeline>::Ok(
        VulkanGraphicsPipeline(info.device, pipeline, info.colorAttachmentFormat,
                               info.depthAttachmentFormat, info.depthWriteEnable));
}

// ── Destroy ───────────────────────────────────────────────────────

void VulkanGraphicsPipeline::Destroy() noexcept {
    if (pipeline_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, pipeline_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    pipeline_ = VK_NULL_HANDLE;
    colorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    depthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
}

} // namespace duct::rhi::vulkan
