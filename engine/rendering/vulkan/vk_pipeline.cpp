#include "vk_pipeline.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <array>

namespace duct {
namespace rhi {
namespace vulkan {

// ── Helpers ──────────────────────────────────────────────────────

static void SetPipelineLayoutDebugName(VkDevice device,
                                       VkPipelineLayout layout,
                                       const char* name) noexcept {
    if (!name || !device || layout == VK_NULL_HANDLE) return;

    auto func = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetDeviceProcAddr(device, "vkSetDebugUtilsObjectNameEXT"));
    if (!func) return;

    VkDebugUtilsObjectNameInfoEXT nameInfo{};
    nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    nameInfo.objectType = VK_OBJECT_TYPE_PIPELINE_LAYOUT;
    nameInfo.objectHandle = reinterpret_cast<std::uint64_t>(layout);
    nameInfo.pObjectName = name;
    func(device, &nameInfo);
}

// ── VulkanPipelineLayout ─────────────────────────────────────────

VulkanPipelineLayout::VulkanPipelineLayout(VkDevice device, VkPipelineLayout layout)
    : device_(device)
    , layout_(layout) {}

VulkanPipelineLayout::~VulkanPipelineLayout() {
    Destroy();
}

VulkanPipelineLayout::VulkanPipelineLayout(VulkanPipelineLayout&& other) noexcept
    : device_(other.device_)
    , layout_(other.layout_) {
    other.device_ = VK_NULL_HANDLE;
    other.layout_ = VK_NULL_HANDLE;
}

auto VulkanPipelineLayout::operator=(VulkanPipelineLayout&& other) noexcept -> VulkanPipelineLayout& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        layout_ = other.layout_;
        other.device_ = VK_NULL_HANDLE;
        other.layout_ = VK_NULL_HANDLE;
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanPipelineLayout::Create(VkDevice device,
                                  const char* debugName) -> Result<VulkanPipelineLayout> {
    // Empty pipeline layout — no descriptor sets, no push constants.
    VkPipelineLayoutCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    createInfo.setLayoutCount = 0;
    createInfo.pSetLayouts = nullptr;
    createInfo.pushConstantRangeCount = 0;
    createInfo.pPushConstantRanges = nullptr;

    VkPipelineLayout layout = VK_NULL_HANDLE;
    const VkResult result = vkCreatePipelineLayout(device, &createInfo, nullptr, &layout);
    if (result != VK_SUCCESS) {
        return Result<VulkanPipelineLayout>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkCreatePipelineLayout", result));
    }

    // Debug naming (best-effort)
    if (debugName) {
        SetPipelineLayoutDebugName(device, layout, debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"},
        "Pipeline layout created: name=%s",
        debugName ? debugName : "(unnamed)");

    return Result<VulkanPipelineLayout>::Ok(
        VulkanPipelineLayout(device, layout));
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

// Vertex layout: vec3 position (offset 0) + vec3 color (offset 12)
// Total stride: 24 bytes (6 floats = 3 + 3)
static constexpr std::uint32_t kTriangleVertexStride = 24; // 6 floats * 4 bytes

static auto GetVertexBindingDescription() -> VkVertexInputBindingDescription {
    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = kTriangleVertexStride;
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    return binding;
}

static auto GetVertexAttributeDescriptions() -> std::array<VkVertexInputAttributeDescription, 2> {
    VkVertexInputAttributeDescription posDesc{};
    posDesc.binding = 0;
    posDesc.location = 0;
    posDesc.format = VK_FORMAT_R32G32B32_SFLOAT;
    posDesc.offset = 0;

    VkVertexInputAttributeDescription colorDesc{};
    colorDesc.binding = 0;
    colorDesc.location = 1;
    colorDesc.format = VK_FORMAT_R32G32B32_SFLOAT;
    colorDesc.offset = 12; // 3 floats = 12 bytes

    return {posDesc, colorDesc};
}

static void SetPipelineDebugName(VkDevice device, VkPipeline pipeline, const char* name) {
    if (!name || !device || pipeline == VK_NULL_HANDLE) return;

    auto func = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetDeviceProcAddr(device, "vkSetDebugUtilsObjectNameEXT"));
    if (!func) return;

    VkDebugUtilsObjectNameInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    info.objectType = VK_OBJECT_TYPE_PIPELINE;
    info.objectHandle = reinterpret_cast<std::uint64_t>(pipeline);
    info.pObjectName = name;
    func(device, &info);
}

// ── VulkanGraphicsPipeline ────────────────────────────────────────

VulkanGraphicsPipeline::VulkanGraphicsPipeline(VkDevice device, VkPipeline pipeline)
    : device_(device)
    , pipeline_(pipeline) {}

VulkanGraphicsPipeline::~VulkanGraphicsPipeline() {
    Destroy();
}

VulkanGraphicsPipeline::VulkanGraphicsPipeline(VulkanGraphicsPipeline&& other) noexcept
    : device_(other.device_)
    , pipeline_(other.pipeline_) {
    other.device_ = VK_NULL_HANDLE;
    other.pipeline_ = VK_NULL_HANDLE;
}

auto VulkanGraphicsPipeline::operator=(VulkanGraphicsPipeline&& other) noexcept -> VulkanGraphicsPipeline& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        pipeline_ = other.pipeline_;
        other.device_ = VK_NULL_HANDLE;
        other.pipeline_ = VK_NULL_HANDLE;
    }
    return *this;
}

// ── Create ────────────────────────────────────────────────────────

auto VulkanGraphicsPipeline::Create(const CreateInfo& info) -> Result<VulkanGraphicsPipeline> {
    // Validate inputs
    if (info.device == VK_NULL_HANDLE) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: device is null");
    }
    if (info.vertexShader == VK_NULL_HANDLE) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: vertex shader is null");
    }
    if (info.fragmentShader == VK_NULL_HANDLE) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: fragment shader is null");
    }
    if (info.pipelineLayout == VK_NULL_HANDLE) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: pipeline layout is null");
    }
    if (info.colorAttachmentFormat == VK_FORMAT_UNDEFINED) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: color attachment format is undefined");
    }
    if (info.width == 0 || info.height == 0) {
        return Result<VulkanGraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: width/height must be > 0");
    }

    // Shader stages
    VkPipelineShaderStageCreateInfo shaderStages[2]{};

    shaderStages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaderStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    shaderStages[0].module = info.vertexShader;
    shaderStages[0].pName = "main";

    shaderStages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaderStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    shaderStages[1].module = info.fragmentShader;
    shaderStages[1].pName = "main";

    // Vertex input state
    auto bindingDesc = GetVertexBindingDescription();
    auto attributeDescs = GetVertexAttributeDescriptions();

    VkPipelineVertexInputStateCreateInfo vertexInputInfo{};
    vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInputInfo.vertexBindingDescriptionCount = 1;
    vertexInputInfo.pVertexBindingDescriptions = &bindingDesc;
    vertexInputInfo.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributeDescs.size());
    vertexInputInfo.pVertexAttributeDescriptions = attributeDescs.data();

    // Input assembly
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    // Dynamic rendering pipeline create info
    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachmentFormats = &info.colorAttachmentFormat;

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

    // Color blend state (single attachment, no blending)
    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.blendEnable = VK_FALSE;
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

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
    pipelineInfo.pDepthStencilState = nullptr; // No depth for v0
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = info.pipelineLayout;
    pipelineInfo.renderPass = VK_NULL_HANDLE; // Dynamic rendering — no render pass
    pipelineInfo.subpass = 0;
    pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;
    pipelineInfo.basePipelineIndex = -1;

    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult result = vkCreateGraphicsPipelines(info.device, VK_NULL_HANDLE, 1,
                                                &pipelineInfo, nullptr, &pipeline);
    if (result != VK_SUCCESS) {
        return Result<VulkanGraphicsPipeline>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkCreateGraphicsPipelines", result));
    }

    // Debug naming (best-effort)
    if (info.debugName) {
        SetPipelineDebugName(info.device, pipeline, info.debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"},
        "Graphics pipeline created: name=%s",
        info.debugName ? info.debugName : "(unnamed)");

    return Result<VulkanGraphicsPipeline>::Ok(
        VulkanGraphicsPipeline(info.device, pipeline));
}

// ── Destroy ───────────────────────────────────────────────────────

void VulkanGraphicsPipeline::Destroy() noexcept {
    if (pipeline_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, pipeline_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    pipeline_ = VK_NULL_HANDLE;
}

} // namespace vulkan
} // namespace rhi
} // namespace duct
