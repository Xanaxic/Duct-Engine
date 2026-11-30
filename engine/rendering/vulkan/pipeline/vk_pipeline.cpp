#include "vk_pipeline.h"

#include "engine/rendering/vulkan/vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <array>
#include <chrono>
#include <span>
#include <utility>

namespace duct::rhi::vulkan {

namespace {

template <typename Info, typename Create>
auto CreateNativePipeline(VkDevice device, Info& info, VkPipeline& pipeline,
                          PipelineCreation* creation, Create create) -> VkResult {
    if (creation && creation->prewarm &&
        (!creation->recipe ||
         !std::ranges::binary_search(creation->seedDirectory, creation->recipe->Signature())))
        return VK_SUCCESS;
    VkPipelineCreationFeedbackCreateInfo feedback{
        VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO};
    if (creation && creation->cache != VK_NULL_HANDLE) {
        feedback.pNext = info.pNext;
        feedback.pPipelineCreationFeedback = &creation->feedback;
        info.pNext = &feedback;
    }
    const auto begin = std::chrono::steady_clock::now();
    const auto result =
        create(device, creation ? creation->cache : VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    if (creation) {
        creation->attempted = true;
        creation->result = result;
        creation->elapsedNs =
            static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                           std::chrono::steady_clock::now() - begin)
                                           .count());
    }
    return result;
}

} // namespace

// ── VulkanPipelineLayout ─────────────────────────────────────────

PipelineLayout::PipelineLayout(VkDevice device, VkPipelineLayout layout)
    : device_(device), layout_(layout) {}

PipelineLayout::~PipelineLayout() {
    Destroy();
}

PipelineLayout::PipelineLayout(PipelineLayout&& other) noexcept
    : device_(other.device_), layout_(other.layout_),
      pushConstantRanges_(std::move(other.pushConstantRanges_)) {
    other.device_ = VK_NULL_HANDLE;
    other.layout_ = VK_NULL_HANDLE;
    other.pushConstantRanges_.clear();
}

auto PipelineLayout::operator=(PipelineLayout&& other) noexcept -> PipelineLayout& {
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

auto PipelineLayout::Create(VkDevice device,
                            std::span<const VkDescriptorSetLayout> descriptorSetLayouts,
                            std::span<const VkPushConstantRange> pushConstantRanges,
                            std::span<const rhi::PushConstantRange> rhiPushConstantRanges,
                            const char* debugName) -> Result<PipelineLayout> {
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
        return Result<PipelineLayout>::Err(MakeVkError("vkCreatePipelineLayout", result));
    }

    // Debug naming (best-effort)
    if (debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_PIPELINE_LAYOUT,
                           reinterpret_cast<std::uint64_t>(layout), debugName);
    }

    DUCT_LOG_VERBOSE(log::Category{"Vulkan"}, "Pipeline layout created: name=%s",
                     debugName ? debugName : "(unnamed)");

    auto resultLayout = PipelineLayout(device, layout);
    resultLayout.pushConstantRanges_.assign(rhiPushConstantRanges.begin(),
                                            rhiPushConstantRanges.end());

    return Result<PipelineLayout>::Ok(std::move(resultLayout));
}

// ── Destroy ──────────────────────────────────────────────────────

void PipelineLayout::Destroy() noexcept {
    if (layout_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, layout_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
}

// ── VulkanGraphicsPipeline helpers ────────────────────────────────

// ── VulkanGraphicsPipeline ────────────────────────────────────────

GraphicsPipeline::GraphicsPipeline(VkDevice device, VkPipeline pipeline,
                                   VkFormat colorAttachmentFormat, VkFormat depthAttachmentFormat,
                                   bool depthWriteEnable)
    : device_(device), pipeline_(pipeline), colorAttachmentFormat_(colorAttachmentFormat),
      depthAttachmentFormat_(depthAttachmentFormat), depthWriteEnable_(depthWriteEnable) {}

GraphicsPipeline::~GraphicsPipeline() {
    Destroy();
}

GraphicsPipeline::GraphicsPipeline(GraphicsPipeline&& other) noexcept
    : device_(other.device_), pipeline_(other.pipeline_),
      colorAttachmentFormat_(other.colorAttachmentFormat_),
      depthAttachmentFormat_(other.depthAttachmentFormat_),
      depthWriteEnable_(other.depthWriteEnable_), vertexStrides_(other.vertexStrides_) {
    other.device_ = VK_NULL_HANDLE;
    other.pipeline_ = VK_NULL_HANDLE;
    other.colorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    other.depthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
}

auto GraphicsPipeline::operator=(GraphicsPipeline&& other) noexcept -> GraphicsPipeline& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        pipeline_ = other.pipeline_;
        colorAttachmentFormat_ = other.colorAttachmentFormat_;
        depthAttachmentFormat_ = other.depthAttachmentFormat_;
        depthWriteEnable_ = other.depthWriteEnable_;
        vertexStrides_ = other.vertexStrides_;
        other.device_ = VK_NULL_HANDLE;
        other.pipeline_ = VK_NULL_HANDLE;
        other.colorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
        other.depthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    }
    return *this;
}

// ── Create ────────────────────────────────────────────────────────

auto GraphicsPipeline::Create(const CreateInfo& info, PipelineCreation* creation)
    -> Result<GraphicsPipeline> {
    // Validate inputs
    if (info.device == VK_NULL_HANDLE) {
        return Result<GraphicsPipeline>::Err(ErrorCode::InvalidData,
                                             "VulkanGraphicsPipeline::Create: device is null",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (info.vertexShader == VK_NULL_HANDLE) {
        return Result<GraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: vertex shader is null",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.fragmentShader == VK_NULL_HANDLE &&
        info.colorAttachmentFormat != VK_FORMAT_UNDEFINED) {
        return Result<GraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: fragment shader is null",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.vertexEntryPoint == nullptr || info.vertexEntryPoint[0] == '\0') {
        return Result<GraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: vertex entry point is empty",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.fragmentShader != VK_NULL_HANDLE &&
        (info.fragmentEntryPoint == nullptr || info.fragmentEntryPoint[0] == '\0')) {
        return Result<GraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: fragment entry point is empty",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.pipelineLayout == VK_NULL_HANDLE) {
        return Result<GraphicsPipeline>::Err(
            ErrorCode::InvalidData, "VulkanGraphicsPipeline::Create: pipeline layout is null",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.colorAttachmentFormat == VK_FORMAT_UNDEFINED &&
        info.depthAttachmentFormat == VK_FORMAT_UNDEFINED) {
        return Result<GraphicsPipeline>::Err(
            ErrorCode::InvalidData,
            "VulkanGraphicsPipeline::Create: requires a color or depth attachment format",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.width == 0 || info.height == 0) {
        return Result<GraphicsPipeline>::Err(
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
    renderingInfo.colorAttachmentCount = info.colorAttachmentFormat == VK_FORMAT_UNDEFINED ? 0 : 1;
    renderingInfo.pColorAttachmentFormats =
        renderingInfo.colorAttachmentCount == 0 ? nullptr : &info.colorAttachmentFormat;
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
    rasterizer.polygonMode = info.polygonMode;
    rasterizer.cullMode = info.cullMode;
    rasterizer.frontFace = info.frontFace;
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
    colorBlending.attachmentCount = renderingInfo.colorAttachmentCount;
    colorBlending.pAttachments =
        renderingInfo.colorAttachmentCount == 0 ? nullptr : &colorBlendAttachment;

    // Assemble and create
    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.pNext = &renderingInfo; // Dynamic rendering
    pipelineInfo.stageCount = info.fragmentShader == VK_NULL_HANDLE ? 1 : 2;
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

    if (creation && creation->recipe) {
        auto& key = *creation->recipe;
        key.Put(pipelineInfo.flags);
        key.Put(inputAssembly.topology);
        key.Put(inputAssembly.primitiveRestartEnable);
        key.Put(renderingInfo.viewMask);
        key.Put(renderingInfo.colorAttachmentCount);
        key.Put(info.colorAttachmentFormat);
        key.Put(renderingInfo.depthAttachmentFormat);
        key.Put(renderingInfo.stencilAttachmentFormat);
        key.Put(viewportState.viewportCount);
        key.Put(viewportState.scissorCount);
        for (const auto state : dynamicStates)
            key.Put(state);
        key.Put(rasterizer.depthClampEnable);
        key.Put(rasterizer.rasterizerDiscardEnable);
        key.Put(rasterizer.polygonMode);
        key.Put(rasterizer.cullMode);
        key.Put(rasterizer.frontFace);
        key.Put(rasterizer.depthBiasEnable);
        key.Float(rasterizer.depthBiasConstantFactor);
        key.Float(rasterizer.depthBiasClamp);
        key.Float(rasterizer.depthBiasSlopeFactor);
        key.Float(rasterizer.lineWidth);
        key.Put(multisampling.rasterizationSamples);
        key.Put(multisampling.sampleShadingEnable);
        key.Put(multisampling.pSampleMask ? *multisampling.pSampleMask : UINT32_MAX);
        key.Float(multisampling.minSampleShading);
        key.Put(multisampling.alphaToCoverageEnable);
        key.Put(multisampling.alphaToOneEnable);
        key.Put(depthStencil.depthTestEnable);
        key.Put(depthStencil.depthWriteEnable);
        key.Put(depthStencil.depthCompareOp);
        key.Put(depthStencil.stencilTestEnable);
        key.Put(depthStencil.depthBoundsTestEnable);
        key.Float(depthStencil.minDepthBounds);
        key.Float(depthStencil.maxDepthBounds);
        for (const auto& face : {depthStencil.front, depthStencil.back}) {
            key.Put(face.failOp);
            key.Put(face.passOp);
            key.Put(face.depthFailOp);
            key.Put(face.compareOp);
            key.Put(face.compareMask);
            key.Put(face.writeMask);
            key.Put(face.reference);
        }
        key.Put(colorBlending.logicOpEnable);
        key.Put(colorBlending.logicOp);
        for (const auto blendConstant : colorBlending.blendConstants)
            key.Float(blendConstant);
        if (renderingInfo.colorAttachmentCount != 0) {
            key.Put(colorBlendAttachment.blendEnable);
            key.Put(colorBlendAttachment.srcColorBlendFactor);
            key.Put(colorBlendAttachment.dstColorBlendFactor);
            key.Put(colorBlendAttachment.colorBlendOp);
            key.Put(colorBlendAttachment.srcAlphaBlendFactor);
            key.Put(colorBlendAttachment.dstAlphaBlendFactor);
            key.Put(colorBlendAttachment.alphaBlendOp);
            key.Put(colorBlendAttachment.colorWriteMask);
        }
        for (const auto& attribute : info.vertexAttributes)
            key.Put(attribute.format);
        key.Put(pipelineInfo.subpass);
    }
    VkPipeline pipeline = VK_NULL_HANDLE;
    const auto result = CreateNativePipeline(info.device, pipelineInfo, pipeline, creation,
                                             vkCreateGraphicsPipelines);
    if (creation && creation->prewarm && !creation->attempted)
        return Result<GraphicsPipeline>::Ok({});
    if (result != VK_SUCCESS) {
        return Result<GraphicsPipeline>::Err(MakeVkError("vkCreateGraphicsPipelines", result));
    }

    // Debug naming (best-effort)
    if (info.debugName) {
        SetDebugObjectName(info.device, VK_OBJECT_TYPE_PIPELINE,
                           reinterpret_cast<std::uint64_t>(pipeline), info.debugName);
    }

    DUCT_LOG_VERBOSE(log::Category{"Vulkan"}, "Graphics pipeline created: name=%s",
                     info.debugName ? info.debugName : "(unnamed)");

    GraphicsPipeline resultPipeline(info.device, pipeline, info.colorAttachmentFormat,
                                    info.depthAttachmentFormat, info.depthWriteEnable);
    for (const auto& binding : info.vertexBindings)
        resultPipeline.vertexStrides_[binding.binding] = binding.stride;
    return Result<GraphicsPipeline>::Ok(std::move(resultPipeline));
}

// ── Destroy ───────────────────────────────────────────────────────

void GraphicsPipeline::Destroy() noexcept {
    if (pipeline_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, pipeline_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    pipeline_ = VK_NULL_HANDLE;
    colorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    depthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
}

ComputePipeline::~ComputePipeline() {
    if (pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, pipeline_, nullptr);
    }
}

ComputePipeline::ComputePipeline(ComputePipeline&& other) noexcept
    : device_(other.device_), pipeline_(std::exchange(other.pipeline_, VK_NULL_HANDLE)),
      layout_(other.layout_) {}

auto ComputePipeline::operator=(ComputePipeline&& other) noexcept -> ComputePipeline& {
    if (this != &other) {
        if (pipeline_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, pipeline_, nullptr);
        }
        device_ = other.device_;
        pipeline_ = std::exchange(other.pipeline_, VK_NULL_HANDLE);
        layout_ = other.layout_;
    }
    return *this;
}

auto ComputePipeline::Create(VkDevice device, VkShaderModule shader, const char* entryPoint,
                             VkPipelineLayout layout, PipelineHandle layoutHandle,
                             const char* debugName, PipelineCreation* creation)
    -> Result<ComputePipeline> {
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = shader;
    info.stage.pName = entryPoint;
    info.layout = layout;
    if (creation && creation->recipe)
        creation->recipe->Put(info.flags);
    ComputePipeline pipeline;
    pipeline.device_ = device;
    const auto result =
        CreateNativePipeline(device, info, pipeline.pipeline_, creation, vkCreateComputePipelines);
    if (creation && creation->prewarm && !creation->attempted)
        return Result<ComputePipeline>::Ok({});
    if (result != VK_SUCCESS) {
        return Result<ComputePipeline>::Err(MakeVkError("vkCreateComputePipelines", result));
    }
    pipeline.layout_ = layoutHandle;
    if (debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_PIPELINE,
                           reinterpret_cast<std::uint64_t>(pipeline.pipeline_), debugName);
    }
    return Result<ComputePipeline>::Ok(std::move(pipeline));
}

} // namespace duct::rhi::vulkan
