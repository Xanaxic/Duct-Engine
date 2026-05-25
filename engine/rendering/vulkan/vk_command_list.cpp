#include "vk_command_list.h"

#include "vk_buffer.h"
#include "vk_common.h"
#include "vk_device.h"
#include "vk_pipeline.h"
#include "vk_texture.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>

namespace duct::rhi::vulkan {

VulkanCommandList::VulkanCommandList(VulkanDevice& device, VkCommandBuffer commandBuffer,
                                     VkImage currentImage, VkImageView currentImageView,
                                     VkExtent2D swapchainExtent)
    : device_(device), commandBuffer_(commandBuffer), currentImage_(currentImage),
      currentImageView_(currentImageView), swapchainExtent_(swapchainExtent) {}

namespace {

[[nodiscard]] auto StagesCoveredByRange(ShaderStageMask requested,
                                        ShaderStageMask available) noexcept -> bool {
    const auto requestedBits = static_cast<std::uint32_t>(requested);
    const auto availableBits = static_cast<std::uint32_t>(available);
    return (requestedBits & ~availableBits) == 0;
}

[[nodiscard]] auto ValidatePushConstantRangeCoverage(
    const VulkanPipelineLayout& layout,
    ShaderStageMask stages,
    std::uint32_t offset,
    std::span<const std::byte> data) -> Result<void> {

    const auto end = static_cast<std::uint64_t>(offset) + static_cast<std::uint64_t>(data.size());
    for (const auto& range : layout.GetPushConstantRanges()) {
        const auto rangeEnd =
            static_cast<std::uint64_t>(range.offset) + static_cast<std::uint64_t>(range.size);
        if (offset >= range.offset && end <= rangeEnd && StagesCoveredByRange(stages, range.stages)) {
            return Result<void>::Ok();
        }
    }

    return Result<void>::Err(
        ErrorCode::InvalidData,
        "PushConstants: stages/offset/size are not covered by pipeline layout ranges");
}

[[nodiscard]] auto ValidateRenderingInfo(const RenderingInfo& info) -> Result<void> {
    if (info.colorAttachment.format == Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment format is undefined");
    }
    if (info.renderWidth == 0 || info.renderHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: render extent must be non-zero");
    }
    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::Texture &&
        info.colorAttachment.finalState == ResourceState::Present) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: texture target finalState must not be Present");
    }
    return Result<void>::Ok();
}

static void RecordImageTransition(VkCommandBuffer commandBuffer, VkImage image,
                                  VkImageLayout oldLayout, VkImageLayout newLayout) noexcept {
    if (oldLayout == newLayout) {
        return;
    }

    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = AccessMaskForLayout(oldLayout);
    barrier.dstAccessMask = AccessMaskForLayout(newLayout);

    vkCmdPipelineBarrier(commandBuffer, PipelineStageForLayout(oldLayout),
                         PipelineStageForLayout(newLayout), 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);
}

} // namespace

// ── Begin / End ──────────────────────────────────────────────────

auto VulkanCommandList::Begin() -> Result<void> {
    if (isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list already recording");
    }

    pendingTextureLayouts_.clear();

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    VkResult result = vkBeginCommandBuffer(commandBuffer_, &beginInfo);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkBeginCommandBuffer", result));
    }

    isRecording_ = true;
    return Result<void>::Ok();
}

auto VulkanCommandList::End() -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }
    if (isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Must call EndRendering before End");
    }

    VkResult result = vkEndCommandBuffer(commandBuffer_);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(VkResultToErrorCode(result),
                                 BuildVkErrorMessage("vkEndCommandBuffer", result));
    }

    isRecording_ = false;
    return Result<void>::Ok();
}

// ── Rendering ────────────────────────────────────────────────────

auto VulkanCommandList::BeginRendering(const RenderingInfo& info) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }
    if (isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Already in rendering pass");
    }
    auto validation = ValidateRenderingInfo(info);
    if (validation.IsErr()) {
        return validation;
    }

    VkImage targetImage = currentImage_;
    VkImageView targetImageView = currentImageView_;
    VkExtent2D renderExtent{info.renderWidth, info.renderHeight};
    VkImageLayout oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    activeTargetKind_ = ActiveTargetKind::Swapchain;
    activeTexture_.Reset();

    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::Texture) {
        const TextureHandle textureHandle = info.colorAttachment.target.texture;
        auto textureInfo = device_.GetTextureInfo(textureHandle);
        if (textureInfo.IsErr()) {
            return Result<void>::Err(textureInfo.GetError(),
                                     "BeginRendering: " +
                                         std::string(textureInfo.GetMessage()));
        }
        const TextureInfo infoValue = textureInfo.Unwrap();
        if (!HasAnyFlag(infoValue.usage, TextureUsage::ColorAttachment)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "BeginRendering: texture target must have ColorAttachment usage");
        }
        if (infoValue.format != info.colorAttachment.format) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "BeginRendering: texture target format does not match attachment format");
        }
        if (info.renderWidth > infoValue.width || info.renderHeight > infoValue.height) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: render extent exceeds texture extent");
        }

        auto textureResult = device_.GetTexture(textureHandle);
        if (textureResult.IsErr()) {
            return Result<void>::Err(textureResult.GetError(),
                                     "BeginRendering: " +
                                         std::string(textureResult.GetMessage()));
        }
        if (auto pendingLayout =
                detail::FindLatestPendingTextureLayout(pendingTextureLayouts_, textureHandle);
            pendingLayout.has_value()) {
            oldLayout = *pendingLayout;
        } else {
            auto layoutResult = device_.GetTextureLayout(textureHandle);
            if (layoutResult.IsErr()) {
                return Result<void>::Err(layoutResult.GetError(),
                                         "BeginRendering: " +
                                             std::string(layoutResult.GetMessage()));
            }
            oldLayout = layoutResult.Unwrap();
        }
        auto& texture = textureResult.Unwrap().get();
        targetImage = texture.GetVkImage();
        targetImageView = texture.GetVkImageView();
        finalLayout = ToVkImageLayout(info.colorAttachment.finalState);
        if (finalLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: unsupported texture finalState");
        }
        activeTargetKind_ = ActiveTargetKind::Texture;
        activeTexture_ = textureHandle;
    } else {
        if (info.colorAttachment.finalState != ResourceState::Present) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: swapchain target must end in Present");
        }
        if (info.renderWidth > swapchainExtent_.width || info.renderHeight > swapchainExtent_.height) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: render extent exceeds swapchain extent");
        }
    }

    RecordImageTransition(commandBuffer_, targetImage, oldLayout,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    // Build color attachment.
    VkClearValue clearValue{};
    clearValue.color = {{info.colorAttachment.clearColor.r, info.colorAttachment.clearColor.g,
                         info.colorAttachment.clearColor.b, info.colorAttachment.clearColor.a}};

    VkRenderingAttachmentInfo colorAttachment{};
    colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    colorAttachment.imageView = targetImageView;
    colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorAttachment.loadOp = ToVkLoadOp(info.colorAttachment.loadOp);
    colorAttachment.storeOp = ToVkStoreOp(info.colorAttachment.storeOp);
    colorAttachment.clearValue = clearValue;

    VkRenderingInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    renderingInfo.renderArea = {{0, 0}, renderExtent};
    renderingInfo.layerCount = 1;
    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachments = &colorAttachment;

    vkCmdBeginRendering(commandBuffer_, &renderingInfo);
    activeImage_ = targetImage;
    activeFinalLayout_ = finalLayout;
    isInRendering_ = true;
    return Result<void>::Ok();
}

auto VulkanCommandList::EndRendering() -> Result<void> {
    if (!isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Not in rendering pass");
    }

    vkCmdEndRendering(commandBuffer_);

    RecordImageTransition(commandBuffer_, activeImage_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          activeFinalLayout_);
    if (activeTargetKind_ == ActiveTargetKind::Texture) {
        pendingTextureLayouts_.push_back({activeTexture_, activeFinalLayout_});
    }

    activeTargetKind_ = ActiveTargetKind::None;
    activeTexture_.Reset();
    activeImage_ = VK_NULL_HANDLE;
    activeFinalLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    isInRendering_ = false;
    return Result<void>::Ok();
}

// ── Pipeline ─────────────────────────────────────────────────────

auto VulkanCommandList::SetPipeline(PipelineHandle pipeline) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }

    auto vulkanPipeline = device_.GetGraphicsPipeline(pipeline);
    if (vulkanPipeline.IsErr()) {
        return Result<void>::Err(vulkanPipeline.GetError(),
                                 std::string(vulkanPipeline.GetMessage()));
    }

    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      vulkanPipeline.Unwrap().get().GetVkPipeline());
    return Result<void>::Ok();
}

// ── Viewport / Scissor ───────────────────────────────────────────

auto VulkanCommandList::SetViewport(const Viewport& viewport) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }

    VkViewport vp{};
    vp.x = viewport.x;
    vp.y = viewport.y;
    vp.width = viewport.width;
    vp.height = viewport.height;
    vp.minDepth = viewport.minDepth;
    vp.maxDepth = viewport.maxDepth;

    vkCmdSetViewport(commandBuffer_, 0, 1, &vp);
    return Result<void>::Ok();
}

auto VulkanCommandList::SetScissor(const ScissorRect& rect) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }

    VkRect2D scissor{};
    scissor.offset = {rect.x, rect.y};
    scissor.extent = {rect.width, rect.height};

    vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
    return Result<void>::Ok();
}

// ── Vertex buffer ────────────────────────────────────────────────

auto VulkanCommandList::SetVertexBuffer(BufferHandle buffer, std::uint64_t offset) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }

    auto vulkanBuffer = device_.GetBuffer(buffer);
    if (vulkanBuffer.IsErr()) {
        return Result<void>::Err(vulkanBuffer.GetError(), std::string(vulkanBuffer.GetMessage()));
    }

    VkBuffer vkBuf = vulkanBuffer.Unwrap().get().GetVkBuffer();
    VkDeviceSize vkOffset = static_cast<VkDeviceSize>(offset);
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &vkBuf, &vkOffset);
    return Result<void>::Ok();
}

// ── Descriptor set ───────────────────────────────────────────────

auto VulkanCommandList::BindDescriptorSet(std::uint32_t setIndex, PipelineHandle pipelineLayout,
                                          DescriptorSetHandle set) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }

    auto vkSet = device_.GetDescriptorSet(set);
    if (vkSet.IsErr()) {
        return Result<void>::Err(vkSet.GetError(), std::string(vkSet.GetMessage()));
    }

    auto layout = device_.GetPipelineLayout(pipelineLayout);
    if (layout.IsErr()) {
        return Result<void>::Err(layout.GetError(), std::string(layout.GetMessage()));
    }

    VkDescriptorSet vkDescSet = vkSet.Unwrap();
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            layout.Unwrap().get().GetVkPipelineLayout(), setIndex, 1, &vkDescSet, 0,
                            nullptr);
    return Result<void>::Ok();
}

// ── Index buffer ─────────────────────────────────────────────────

auto VulkanCommandList::SetIndexBuffer(BufferHandle buffer, std::uint64_t offset) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }

    auto validation = ValidateIndexBufferBinding(buffer, offset);
    if (validation.IsErr()) {
        return validation;
    }

    auto vulkanBuffer = device_.GetBuffer(buffer);
    if (vulkanBuffer.IsErr()) {
        return Result<void>::Err(vulkanBuffer.GetError(), std::string(vulkanBuffer.GetMessage()));
    }

    // v0: uint32 index type only.
    VkBuffer vkBuf = vulkanBuffer.Unwrap().get().GetVkBuffer();
    VkDeviceSize vkOffset = static_cast<VkDeviceSize>(offset);
    vkCmdBindIndexBuffer(commandBuffer_, vkBuf, vkOffset, VK_INDEX_TYPE_UINT32);
    return Result<void>::Ok();
}

// ── Draw ─────────────────────────────────────────────────────────

auto VulkanCommandList::Draw(std::uint32_t vertexCount, std::uint32_t instanceCount,
                             std::uint32_t firstVertex, std::uint32_t firstInstance)
    -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }

    vkCmdDraw(commandBuffer_, vertexCount, instanceCount, firstVertex, firstInstance);
    return Result<void>::Ok();
}

// ── Draw indexed ─────────────────────────────────────────────────

auto VulkanCommandList::DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount,
                                    std::uint32_t firstIndex, std::int32_t vertexOffset,
                                    std::uint32_t firstInstance) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }
    if (!isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawIndexed requires an active rendering pass");
    }

    auto validation = ValidateDrawIndexedArgs(indexCount, instanceCount);
    if (validation.IsErr()) {
        return validation;
    }

    vkCmdDrawIndexed(commandBuffer_, indexCount, instanceCount, firstIndex, vertexOffset,
                     firstInstance);
    return Result<void>::Ok();
}

// ── Push constants ───────────────────────────────────────────────

auto VulkanCommandList::PushConstants(PipelineHandle pipelineLayout, ShaderStageMask stages,
                                      std::uint32_t offset, std::span<const std::byte> data)
    -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list not recording");
    }

    auto validation =
        ValidatePushConstantsArgs(pipelineLayout, stages, offset, data, kMaxPushConstantBytes);
    if (validation.IsErr()) {
        return validation;
    }

    auto layout = device_.GetPipelineLayout(pipelineLayout);
    if (layout.IsErr()) {
        return Result<void>::Err(layout.GetError(), std::string(layout.GetMessage()));
    }
    auto& pipelineLayoutRef = layout.Unwrap().get();

    auto coverage = ValidatePushConstantRangeCoverage(pipelineLayoutRef, stages, offset, data);
    if (coverage.IsErr()) {
        return coverage;
    }

    VkShaderStageFlags vkStages = ToVkShaderStageFlags(stages);
    vkCmdPushConstants(commandBuffer_, pipelineLayoutRef.GetVkPipelineLayout(), vkStages, offset,
                       static_cast<std::uint32_t>(data.size()), data.data());
    return Result<void>::Ok();
}

} // namespace duct::rhi::vulkan
