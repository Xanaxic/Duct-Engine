#include "engine/rendering/vulkan/vk_command_list.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/rhi/rhi_barrier_batch.h"
#include "engine/rendering/rhi/rhi_copy.h"

#include "engine/rendering/vulkan/pipeline/vk_pipeline.h"
#include "engine/rendering/vulkan/vk_buffer.h"
#include "engine/rendering/vulkan/vk_common.h"
#include "engine/rendering/vulkan/vk_device.h"
#include "engine/rendering/vulkan/vk_texture.h"
#include "vk_sync.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <type_traits>

namespace duct::rhi::vulkan {

CommandList::CommandList(Device& device, VkCommandBuffer commandBuffer, GpuQueueClass channel,
                         bool presentation)
    : device_(device), commandBuffer_(commandBuffer), channel_(channel),
      presentation_(presentation) {}

namespace {

template <typename Handle>
[[nodiscard]] auto NativeHandleValue(Handle handle) noexcept -> std::uintptr_t {
    if constexpr (std::is_pointer_v<Handle>) {
        return reinterpret_cast<std::uintptr_t>(handle);
    } else {
        return static_cast<std::uintptr_t>(handle);
    }
}

[[nodiscard]] auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(baseExtent >> mipLevel, 1u);
}

[[nodiscard]] auto StagesCoveredByRange(ShaderStageMask requested,
                                        ShaderStageMask available) noexcept -> bool {
    const auto requestedBits = static_cast<std::uint32_t>(requested);
    const auto availableBits = static_cast<std::uint32_t>(available);
    return (requestedBits & ~availableBits) == 0;
}

[[nodiscard]] auto FindLatestPendingPresentationLayout(
    std::span<const std::pair<PresentationTargetHandle, VkImageLayout>> layouts,
    PresentationTargetHandle target) noexcept -> std::optional<VkImageLayout> {
    for (auto it = layouts.rbegin(); it != layouts.rend(); ++it) {
        if (it->first == target) {
            return it->second;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto ValidatePushConstantRangeCoverage(const PipelineLayout& layout,
                                                     ShaderStageMask stages, std::uint32_t offset,
                                                     std::span<const std::byte> data)
    -> Result<void> {

    const auto end = static_cast<std::uint64_t>(offset) + static_cast<std::uint64_t>(data.size());
    for (const auto& range : layout.GetPushConstantRanges()) {
        const auto rangeEnd =
            static_cast<std::uint64_t>(range.offset) + static_cast<std::uint64_t>(range.size);
        if (offset >= range.offset && end <= rangeEnd &&
            StagesCoveredByRange(stages, range.stages)) {
            return Result<void>::Ok();
        }
    }

    return Result<void>::Err(
        ErrorCode::InvalidData,
        "PushConstants: stages/offset/size are not covered by pipeline layout ranges",
        duct::ErrorSubsystem::Rendering);
}

static void RecordImageTransition(VkCommandBuffer commandBuffer, VkImage image,
                                  VkImageLayout oldLayout, VkImageLayout newLayout,
                                  VkImageAspectFlags aspect) noexcept {
    if (oldLayout == newLayout) {
        return;
    }

    const VkImageMemoryBarrier2 barrier =
        MakeImageBarrier2(image, oldLayout, newLayout, PipelineStageForLayout2(oldLayout),
                          AccessMaskForLayout2(oldLayout), PipelineStageForLayout2(newLayout),
                          AccessMaskForLayout2(newLayout), ImageSubresourceRange(aspect));
    CmdImageBarrier2(commandBuffer, barrier);
}

// Conservative src/dst scopes for aliasing barriers. The ResourceAliasingBarrierDesc does not
// carry per-use stage/access masks (aliasing is a memory-reuse hazard, not a state transition),
// so the backend uses a conservative superset that is correct for any prior write and any
// subsequent read/write. Tighter scopes are a future optimizer's concern, not a correctness gap.
constexpr VkPipelineStageFlags2 kAliasingSrcStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
constexpr VkAccessFlags2 kAliasingSrcAccess = VK_ACCESS_2_MEMORY_WRITE_BIT;
constexpr VkPipelineStageFlags2 kAliasingDstStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
constexpr VkAccessFlags2 kAliasingDstAccess =
    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;

} // namespace

auto CommandList::PredictedTextureLayout(TextureHandle texture) const noexcept
    -> std::optional<VkImageLayout> {
    auto predicted = detail::FindLatestPendingTextureLayout(pendingTextureLayouts_, texture);
    return predicted ? predicted
                     : detail::FindLatestPendingTextureLayout(entryTextureLayouts_, texture);
}

auto CommandList::ExpectBatchEntryStates(std::span<const ResourceBarrierDesc> states)
    -> Result<void> {
    DUCT_ASSERT(isRecording_ && !isInRendering_, "Expected batch layouts precede recording");
    for (const auto& state : states) {
        if (state.kind == ResourceBarrierKind::Texture) {
            DUCT_ASSERT(state.texture.kind == RenderingAttachmentTargetKind::Texture,
                        "Vulkan predicts layouts for ordinary images only");
            entryTextureLayouts_.emplace_back(state.texture.texture, ToVkImageLayout(state.before));
        }
    }
    return Result<void>::Ok();
}

auto CommandList::ValidateBatchEntryStates(const BatchTextureLayouts& priorLayouts) const
    -> Result<void> {
    for (const auto& [texture, expected] : entryTextureLayouts_) {
        auto actual = priorLayouts.find(texture);
        VkImageLayout layout;
        if (actual != priorLayouts.end()) {
            layout = actual->second;
        } else {
            DUCT_TRY_ASSIGN(layout, device_.GetTextureLayout(texture));
        }
        if (layout != expected)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Vulkan producer did not establish the expected image layout",
                                     ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// ── Begin / End ──────────────────────────────────────────────────

auto CommandList::Begin() -> Result<void> {
    if (isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Command list already recording",
                                 duct::ErrorSubsystem::Rendering);
    }

    pendingTextureLayouts_.clear();
    entryTextureLayouts_.clear();
    queueHandoffs_.clear();
    timestampRanges_.clear();
    isExecutable_ = false;
    pendingPresentationLayouts_.clear();
    activeTargetKind_ = ActiveTargetKind::None;
    activePresentationTarget_.Reset();
    activeTexture_.Reset();
    activeImage_ = VK_NULL_HANDLE;
    activeFinalLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    activeHasDepth_ = false;
    activeDepthImage_ = VK_NULL_HANDLE;
    activeDepthTexture_.Reset();
    activeDepthFinalLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    activeColorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    activeDepthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    hasBoundGraphicsPipeline_ = false;
    vertexBindingSizes_.fill(0);
    computeLayout_.Reset();
    boundPipelineColorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    boundPipelineDepthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    boundPipelineWritesDepth_ = false;
    activeExternalTransitions_ = false;

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    VkResult result = vkBeginCommandBuffer(commandBuffer_, &beginInfo);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVkError("vkBeginCommandBuffer", result));
    }

    isRecording_ = true;
    return Result<void>::Ok();
}

auto CommandList::End() -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Must call EndRendering before End",
                                 duct::ErrorSubsystem::Rendering);
    }

    VkResult result = vkEndCommandBuffer(commandBuffer_);
    if (result != VK_SUCCESS) {
        return Result<void>::Err(MakeVkError("vkEndCommandBuffer", result));
    }

    isRecording_ = false;
    isExecutable_ = true;
    return Result<void>::Ok();
}

// ── Rendering ────────────────────────────────────────────────────

auto CommandList::BeginRendering(const RenderingInfo& info) -> Result<void> {
    if (channel_ != GpuQueueClass::Graphics ||
        (!presentation_ && info.hasColor &&
         info.colorAttachment.target.kind == RenderingAttachmentTargetKind::PresentationTarget))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Rendering requires a compatible Vulkan command list",
                                 ErrorSubsystem::Rendering);
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Already in rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto validation = detail::ValidateRenderingInfo(info);
    if (validation.IsErr()) {
        return validation;
    }

    VkImage targetImage = VK_NULL_HANDLE;
    VkImageView targetImageView = VK_NULL_HANDLE;
    VkExtent2D renderExtent{info.renderWidth, info.renderHeight};
    VkImageLayout oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    ActiveTargetKind targetKind = ActiveTargetKind::None;
    PresentationTargetHandle targetPresentationTarget{};
    TextureHandle targetTexture{};

    if (info.hasColor) {
        if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::Texture) {
            const TextureHandle textureHandle = info.colorAttachment.target.texture;
            auto textureInfo = device_.GetTextureInfo(textureHandle);
            if (textureInfo.IsErr()) {
                return duct::PropagateError(std::move(textureInfo).TakeError(), "BeginRendering");
            }
            const TextureInfo infoValue = textureInfo.Unwrap();
            if (!HasAnyFlag(infoValue.usage, TextureUsage::ColorAttachment)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: texture target must have ColorAttachment usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (infoValue.format != info.colorAttachment.format) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: texture target format does not match attachment format",
                    duct::ErrorSubsystem::Rendering);
            }
            if (info.renderWidth > infoValue.width || info.renderHeight > infoValue.height) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BeginRendering: render extent exceeds texture extent",
                                         duct::ErrorSubsystem::Rendering);
            }

            auto textureResult = device_.GetTexture(textureHandle);
            if (textureResult.IsErr()) {
                return duct::PropagateError(std::move(textureResult).TakeError(), "BeginRendering");
            }
            if (auto pendingLayout = PredictedTextureLayout(textureHandle);
                pendingLayout.has_value()) {
                oldLayout = *pendingLayout;
            } else {
                auto layoutResult = device_.GetTextureLayout(textureHandle);
                if (layoutResult.IsErr()) {
                    return duct::PropagateError(std::move(layoutResult).TakeError(),
                                                "BeginRendering");
                }
                oldLayout = layoutResult.Unwrap();
            }
            auto& texture = textureResult.Unwrap().get();
            targetImage = texture.GetVkImage();
            targetImageView = texture.GetVkImageView();
            finalLayout = ToVkImageLayout(info.colorAttachment.finalState);
            if (finalLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BeginRendering: unsupported texture finalState",
                                         duct::ErrorSubsystem::Rendering);
            }
            targetKind = ActiveTargetKind::Texture;
            targetTexture = textureHandle;
        } else {
            targetKind = ActiveTargetKind::PresentationTarget;
            targetPresentationTarget = info.colorAttachment.target.presentationTarget;
            auto bindingResult = device_.ResolveActivePresentationImage(targetPresentationTarget);
            if (bindingResult.IsErr()) {
                return duct::PropagateError(std::move(bindingResult).TakeError(), "BeginRendering");
            }
            const PresentationImageBinding binding = bindingResult.Unwrap();
            targetImage = binding.image;
            targetImageView = binding.imageView;
            oldLayout = binding.layout;
            if (auto pending = FindLatestPendingPresentationLayout(pendingPresentationLayouts_,
                                                                   targetPresentationTarget);
                pending.has_value()) {
                oldLayout = *pending;
            }
            if (binding.format != ToVkFormat(info.colorAttachment.format)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: presentation target format does not match attachment format",
                    duct::ErrorSubsystem::Rendering);
            }
            if (info.colorAttachment.finalState != ResourceState::Present) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "BeginRendering: presentation target must end in Present",
                                         duct::ErrorSubsystem::Rendering);
            }
            if (info.renderWidth > binding.extent.width ||
                info.renderHeight > binding.extent.height) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "BeginRendering: render extent exceeds presentation target",
                    duct::ErrorSubsystem::Rendering);
            }
        }
    }

    bool hasDepth = false;
    VkImage depthImage = VK_NULL_HANDLE;
    VkImageView depthImageView = VK_NULL_HANDLE;
    TextureHandle depthTexture{};
    VkImageLayout depthOldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout depthFinalLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (info.hasDepth) {
        if (info.depthAttachment.target.kind != RenderingAttachmentTargetKind::Texture) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: depth attachment target must be Texture",
                                     duct::ErrorSubsystem::Rendering);
        }
        const TextureHandle depthHandle = info.depthAttachment.target.texture;

        auto depthInfoResult = device_.GetTextureInfo(depthHandle);
        if (depthInfoResult.IsErr()) {
            return duct::PropagateError(std::move(depthInfoResult).TakeError(), "BeginRendering");
        }
        const TextureInfo depthInfo = depthInfoResult.Unwrap();
        auto depthValidation = detail::ValidateDepthAttachment(info, depthInfo);
        if (depthValidation.IsErr()) {
            return depthValidation;
        }

        auto depthTextureResult = device_.GetTexture(depthHandle);
        if (depthTextureResult.IsErr()) {
            return duct::PropagateError(std::move(depthTextureResult).TakeError(),
                                        "BeginRendering");
        }
        auto& depthTextureRef = depthTextureResult.Unwrap().get();

        if (auto pendingLayout = PredictedTextureLayout(depthHandle); pendingLayout.has_value()) {
            depthOldLayout = *pendingLayout;
        } else {
            auto layoutResult = device_.GetTextureLayout(depthHandle);
            if (layoutResult.IsErr()) {
                return duct::PropagateError(std::move(layoutResult).TakeError(), "BeginRendering");
            }
            depthOldLayout = layoutResult.Unwrap();
        }

        depthFinalLayout = ToVkImageLayout(info.depthAttachment.finalState);
        if (depthFinalLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: unsupported depth finalState",
                                     duct::ErrorSubsystem::Rendering);
        }
        hasDepth = true;
        depthImage = depthTextureRef.GetVkImage();
        depthImageView = depthTextureRef.GetVkImageView();
        depthTexture = depthHandle;
    }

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
    renderingInfo.colorAttachmentCount = info.hasColor ? 1 : 0;
    renderingInfo.pColorAttachments = info.hasColor ? &colorAttachment : nullptr;

    VkRenderingAttachmentInfo depthAttachmentInfo{};
    VkClearValue depthClearValue{};

    if (info.hasColor && info.transitionPolicy == RenderingTransitionPolicy::Automatic) {
        RecordImageTransition(commandBuffer_, targetImage, oldLayout,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        if (targetKind == ActiveTargetKind::PresentationTarget) {
            pendingPresentationLayouts_.push_back(
                {targetPresentationTarget, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
        }
    }

    if (hasDepth) {
        if (info.transitionPolicy == RenderingTransitionPolicy::Automatic) {
            RecordImageTransition(commandBuffer_, depthImage, depthOldLayout, depthFinalLayout,
                                  VK_IMAGE_ASPECT_DEPTH_BIT);
        }

        depthClearValue.depthStencil.depth = info.depthAttachment.clearDepth;

        depthAttachmentInfo.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depthAttachmentInfo.imageView = depthImageView;
        depthAttachmentInfo.imageLayout = depthFinalLayout;
        depthAttachmentInfo.loadOp = ToVkLoadOp(info.depthAttachment.loadOp);
        depthAttachmentInfo.storeOp = ToVkStoreOp(info.depthAttachment.storeOp);
        depthAttachmentInfo.clearValue = depthClearValue;

        renderingInfo.pDepthAttachment = &depthAttachmentInfo;
    }

    vkCmdBeginRendering(commandBuffer_, &renderingInfo);
    activeTargetKind_ = targetKind;
    activePresentationTarget_ = targetPresentationTarget;
    activeTexture_ = targetTexture;
    activeImage_ = targetImage;
    activeFinalLayout_ = finalLayout;
    activeHasDepth_ = hasDepth;
    activeDepthImage_ = depthImage;
    activeDepthTexture_ = depthTexture;
    activeDepthFinalLayout_ = depthFinalLayout;
    activeColorAttachmentFormat_ =
        info.hasColor ? ToVkFormat(info.colorAttachment.format) : VK_FORMAT_UNDEFINED;
    activeDepthAttachmentFormat_ =
        hasDepth ? ToVkFormat(info.depthAttachment.format) : VK_FORMAT_UNDEFINED;
    activeExternalTransitions_ = info.transitionPolicy == RenderingTransitionPolicy::External;
    isInRendering_ = true;
    return Result<void>::Ok();
}

auto CommandList::EndRendering() -> Result<void> {
    if (!isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Not in rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }

    vkCmdEndRendering(commandBuffer_);

    if (!activeExternalTransitions_ && activeTargetKind_ != ActiveTargetKind::None) {
        RecordImageTransition(commandBuffer_, activeImage_,
                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, activeFinalLayout_,
                              VK_IMAGE_ASPECT_COLOR_BIT);
        if (activeTargetKind_ == ActiveTargetKind::Texture) {
            pendingTextureLayouts_.push_back({activeTexture_, activeFinalLayout_});
        } else if (activeTargetKind_ == ActiveTargetKind::PresentationTarget) {
            pendingPresentationLayouts_.push_back({activePresentationTarget_, activeFinalLayout_});
        }
    }

    // Depth target transition and pending layout recording.
    if (activeHasDepth_) {
        if (!activeExternalTransitions_) {
            RecordImageTransition(commandBuffer_, activeDepthImage_, activeDepthFinalLayout_,
                                  activeDepthFinalLayout_, VK_IMAGE_ASPECT_DEPTH_BIT);
            pendingTextureLayouts_.push_back({activeDepthTexture_, activeDepthFinalLayout_});
        }
    }

    activeTargetKind_ = ActiveTargetKind::None;
    activePresentationTarget_.Reset();
    activeTexture_.Reset();
    activeImage_ = VK_NULL_HANDLE;
    activeFinalLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    activeHasDepth_ = false;
    activeDepthImage_ = VK_NULL_HANDLE;
    activeDepthTexture_.Reset();
    activeDepthFinalLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
    activeColorAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    activeDepthAttachmentFormat_ = VK_FORMAT_UNDEFINED;
    activeExternalTransitions_ = false;
    isInRendering_ = false;
    return Result<void>::Ok();
}

auto CommandList::BuildAccelerationStructure(const AccelerationStructureBuildDesc& desc)
    -> Result<void> {
    if (!isRecording_ || isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Vulkan AS build must record outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    return device_.RecordAccelerationStructureBuild(commandBuffer_, desc);
}

auto CommandList::TransitionResources(std::span<const ResourceBarrierDesc> barriers)
    -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "TransitionResources: command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransitionResources: cannot transition inside rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto validation = ValidateResourceBarrierBatch(barriers);
    if (validation.IsErr()) {
        return validation;
    }

    // Prepare the whole batch before recording or publishing pending layouts. A stale handle
    // or unsupported barrier later in the batch must leave the command list unchanged.
    std::vector<NativeBarrier> prepared;
    std::vector<std::size_t> aliasImageTransitions;
    prepared.reserve(barriers.size());
    decltype(pendingTextureLayouts_) textureLayouts;
    decltype(pendingPresentationLayouts_) presentationLayouts;
    std::vector<QueueHandoff> handoffs;
    for (const auto& barrier : barriers) {
        const bool handoff = barrier.releaseQueue != barrier.acquireQueue;
        auto sourceFamily = VK_QUEUE_FAMILY_IGNORED;
        auto destFamily = VK_QUEUE_FAMILY_IGNORED;
        if (handoff) {
            const auto topology = device_.GetQueueTopology();
            if (QueueIndex(barrier.releaseQueue) >= kGpuQueueCount ||
                QueueIndex(barrier.acquireQueue) >= kGpuQueueCount ||
                topology.Resolve(barrier.releaseQueue) != barrier.releaseQueue ||
                topology.Resolve(barrier.acquireQueue) != barrier.acquireQueue ||
                (channel_ != barrier.releaseQueue && channel_ != barrier.acquireQueue) ||
                barrier.before == ResourceState::Undefined ||
                barrier.after == ResourceState::Undefined ||
                (barrier.kind != ResourceBarrierKind::Buffer &&
                 (barrier.kind != ResourceBarrierKind::Texture ||
                  barrier.texture.kind != RenderingAttachmentTargetKind::Texture))) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Invalid exclusive queue-family ownership barrier",
                                         ErrorSubsystem::Rendering);
            }
            sourceFamily = device_.WorkQueueFamily(barrier.releaseQueue);
            destFamily = device_.WorkQueueFamily(barrier.acquireQueue);
            if (sourceFamily == destFamily) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Exclusive handoff requires different queue families",
                                         ErrorSubsystem::Rendering);
            }
            handoffs.push_back({
                .texture = barrier.texture.texture,
                .buffer = barrier.buffer,
                .before = barrier.before,
                .after = barrier.after,
                .release = barrier.releaseQueue,
                .acquire = barrier.acquireQueue,
            });
        }
        const auto applyOwnership = [&](auto& native) {
            if (!handoff)
                return;
            native.srcQueueFamilyIndex = sourceFamily;
            native.dstQueueFamilyIndex = destFamily;
            if (channel_ == barrier.releaseQueue) {
                if (channel_ == GpuQueueClass::Copy && barrier.before == ResourceState::CopyDst)
                    native.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
                native.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
                native.dstAccessMask = VK_ACCESS_2_NONE;
            } else {
                native.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
                native.srcAccessMask = VK_ACCESS_2_NONE;
            }
        };
        if (barrier.kind == ResourceBarrierKind::Aliasing) {
            DUCT_TRY_ASSIGN(auto native, PrepareAliasingBarrier(barrier.aliasing));
            if (barrier.aliasing.after.kind == AliasedResourceKind::Texture) {
                // An image barrier scopes accesses to the new image, not to another
                // object bound to those bytes. Publish old writes before changing its layout.
                prepared.emplace_back(VkMemoryBarrier2{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                                       .srcStageMask = kAliasingSrcStage,
                                                       .srcAccessMask = kAliasingSrcAccess,
                                                       .dstStageMask = kAliasingDstStage,
                                                       .dstAccessMask = kAliasingDstAccess});
                aliasImageTransitions.push_back(prepared.size());
                textureLayouts.push_back({barrier.aliasing.after.texture, VK_IMAGE_LAYOUT_GENERAL});
            }
            prepared.push_back(std::move(native));
            continue;
        }

        if (barrier.kind == ResourceBarrierKind::Buffer) {
            DUCT_TRY_ASSIGN(auto buffer, device_.GetBuffer(barrier.buffer));
            VkBufferMemoryBarrier2 native{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
            const auto source = BufferBarrierScope(barrier.before, barrier.shaderReadSrcStages);
            const auto destination = BufferBarrierScope(barrier.after, barrier.shaderReadDstStages);
            native.srcStageMask = source.first;
            native.srcAccessMask = source.second;
            native.dstStageMask = destination.first;
            native.dstAccessMask = destination.second;
            native.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            native.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            native.buffer = buffer.get().GetVkBuffer();
            native.size = VK_WHOLE_SIZE;
            applyOwnership(native);
            prepared.emplace_back(native);
            continue;
        }
        if (barrier.kind == ResourceBarrierKind::AccelerationStructure) {
            DUCT_TRY(
                device_.GetAccelerationStructureInfo(barrier.accelerationStructure).Map([](auto) {
                }));
            const auto scope = [](ResourceState state, ShaderStageMask stages) {
                using Scope = std::pair<VkPipelineStageFlags2, VkAccessFlags2>;
                if (state == ResourceState::AccelerationStructureBuild)
                    return Scope{VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                                 VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR};
                if (state == ResourceState::AccelerationStructureRead) {
                    return Scope{HasAnyFlag(stages, ShaderStageMask::Compute)
                                     ? VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                                     : VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                                 VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR};
                }
                return Scope{VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
            };
            const auto [srcStage, srcAccess] = scope(barrier.before, barrier.shaderReadSrcStages);
            const auto [dstStage, dstAccess] = scope(barrier.after, barrier.shaderReadDstStages);
            prepared.emplace_back(VkMemoryBarrier2{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                                   .srcStageMask = srcStage,
                                                   .srcAccessMask = srcAccess,
                                                   .dstStageMask = dstStage,
                                                   .dstAccessMask = dstAccess});
            continue;
        }

        const VkImageLayout requestedOldLayout = ToVkImageLayout(barrier.before);
        const VkImageLayout newLayout = ToVkImageLayout(barrier.after);
        if (requestedOldLayout == VK_IMAGE_LAYOUT_UNDEFINED &&
            barrier.before != ResourceState::Undefined) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TransitionResources: unsupported source state",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (newLayout == VK_IMAGE_LAYOUT_UNDEFINED && barrier.after != ResourceState::Undefined) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TransitionResources: unsupported destination state",
                                     duct::ErrorSubsystem::Rendering);
        }

        if (barrier.texture.kind == RenderingAttachmentTargetKind::PresentationTarget) {
            if (!presentation_)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Standalone lists do not transition presentation images",
                                         ErrorSubsystem::Rendering);
            if (barrier.textureRange.baseMipLevel != 0 || barrier.textureRange.mipLevelCount != 0 ||
                barrier.textureRange.baseArrayLayer != 0 ||
                barrier.textureRange.arrayLayerCount != 0) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "TransitionResources: presentation barrier must not specify a texture range",
                    ErrorSubsystem::Rendering);
            }
            const PresentationTargetHandle target = barrier.texture.presentationTarget;
            auto bindingResult = device_.ResolveActivePresentationImage(target);
            if (bindingResult.IsErr()) {
                return duct::PropagateError(std::move(bindingResult).TakeError(),
                                            "TransitionResources");
            }
            const auto binding = bindingResult.Unwrap();
            VkImageLayout oldLayout = binding.layout;
            auto pending = FindLatestPendingPresentationLayout(presentationLayouts, target);
            if (!pending.has_value()) {
                pending = FindLatestPendingPresentationLayout(pendingPresentationLayouts_, target);
            }
            if (pending.has_value()) {
                oldLayout = *pending;
            }
            prepared.emplace_back(MakeImageBarrier2(
                binding.image, oldLayout, newLayout,
                PipelineStageForLayout2(oldLayout, barrier.shaderReadSrcStages),
                AccessMaskForLayout2(oldLayout),
                PipelineStageForLayout2(newLayout, barrier.shaderReadDstStages),
                AccessMaskForLayout2(newLayout), ImageSubresourceRange(VK_IMAGE_ASPECT_COLOR_BIT)));
            presentationLayouts.push_back({target, newLayout});
            continue;
        }

        const TextureHandle textureHandle = barrier.texture.texture;
        auto textureInfo = device_.GetTextureInfo(textureHandle);
        if (textureInfo.IsErr()) {
            return duct::PropagateError(std::move(textureInfo).TakeError(), "TransitionResources");
        }
        DUCT_TRY(ValidateTextureBarrierRange(barrier.textureRange, textureInfo.Unwrap(),
                                             "TransitionResources"));
        auto textureResult = device_.GetTexture(textureHandle);
        if (textureResult.IsErr()) {
            return duct::PropagateError(std::move(textureResult).TakeError(),
                                        "TransitionResources");
        }

        VkImageLayout oldLayout = requestedOldLayout;
        auto pending = detail::FindLatestPendingTextureLayout(textureLayouts, textureHandle);
        if (!pending.has_value()) {
            pending = PredictedTextureLayout(textureHandle);
        }
        if (pending.has_value()) {
            oldLayout = *pending;
        } else {
            auto layoutResult = device_.GetTextureLayout(textureHandle);
            if (layoutResult.IsErr()) {
                return duct::PropagateError(std::move(layoutResult).TakeError(),
                                            "TransitionResources");
            }
            oldLayout = layoutResult.Unwrap();
        }

        auto& texture = textureResult.Unwrap().get();
        const VkImageAspectFlags aspect = detail::DepthAspectForFormat(textureInfo.Unwrap().format);
        const bool srcStorage = barrier.before == ResourceState::ShaderWrite;
        const bool dstStorage = barrier.after == ResourceState::ShaderWrite;
        const bool storageTexture = HasAnyFlag(textureInfo.Unwrap().usage, TextureUsage::Storage);
        const auto readAccess = [storageTexture](VkImageLayout layout) {
            return storageTexture && layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                       ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT
                       : AccessMaskForLayout2(layout);
        };
        if (handoff && channel_ == barrier.releaseQueue && oldLayout != requestedOldLayout)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Queue release source layout does not match this list",
                                     ErrorSubsystem::Rendering);
        // The acquire repeat describes the producer's old/new pair, even when this list is
        // recorded before the producer is submitted. Do not derive either side from live layout.
        if (handoff)
            oldLayout = requestedOldLayout;
        auto native = MakeImageBarrier2(
            texture.GetVkImage(), oldLayout, newLayout,
            srcStorage ? VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                       : PipelineStageForLayout2(oldLayout, barrier.shaderReadSrcStages),
            srcStorage ? VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT : readAccess(oldLayout),
            dstStorage ? VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                       : PipelineStageForLayout2(newLayout, barrier.shaderReadDstStages),
            dstStorage
                ? (VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
                : readAccess(newLayout),
            ImageSubresourceRange(aspect, 0, VK_REMAINING_MIP_LEVELS, 0,
                                  textureInfo.Unwrap().dimension == TextureDimension::Texture3D
                                      ? 1U
                                      : VK_REMAINING_ARRAY_LAYERS));
        applyOwnership(native);
        prepared.emplace_back(native);
        if (!handoff || channel_ == barrier.acquireQueue)
            textureLayouts.push_back({textureHandle, newLayout});
    }
    // Allocate before recording: publication must not fail after native commands were appended.
    if (!handoffs.empty())
        queueHandoffs_.reserve(queueHandoffs_.size() + handoffs.size());
    // Grow geometrically so many small batches do not reallocate the entire frame each time.
    if (pendingTextureLayouts_.size() + textureLayouts.size() > pendingTextureLayouts_.capacity()) {
        pendingTextureLayouts_.reserve(
            std::max(pendingTextureLayouts_.capacity() * 2,
                     pendingTextureLayouts_.size() + textureLayouts.size()));
    }
    if (pendingPresentationLayouts_.size() + presentationLayouts.size() >
        pendingPresentationLayouts_.capacity()) {
        pendingPresentationLayouts_.reserve(
            std::max(pendingPresentationLayouts_.capacity() * 2,
                     pendingPresentationLayouts_.size() + presentationLayouts.size()));
    }
    // One vkCmdPipelineBarrier2 is a single submission point, so barriers inside it are not
    // ordered against each other. Split when a VkImage or VkBuffer repeats so an alias barrier
    // still precedes that resource's later transition. Distinct handles share one call.
    std::vector<BarrierBatchKey> batchKeys;
    batchKeys.reserve(prepared.size());
    for (std::size_t i = 0; i < prepared.size(); ++i) {
        if (std::ranges::binary_search(aliasImageTransitions, i + 1)) {
            // Give the availability barrier and its image transition the same batching
            // key, forcing a dependency chain across vkCmdPipelineBarrier2 calls.
            const auto& image = std::get<VkImageMemoryBarrier2>(prepared[i + 1]);
            batchKeys.push_back(
                {.kind = BarrierBatchKind::Image, .handle = NativeHandleValue(image.image)});
            continue;
        }
        const auto& native = prepared[i];
        std::visit(
            [&](const auto& barrier) {
                using Barrier = std::decay_t<decltype(barrier)>;
                if constexpr (std::is_same_v<Barrier, VkImageMemoryBarrier2>) {
                    batchKeys.push_back({.kind = BarrierBatchKind::Image,
                                         .handle = NativeHandleValue(barrier.image)});
                } else if constexpr (std::is_same_v<Barrier, VkBufferMemoryBarrier2>) {
                    batchKeys.push_back({.kind = BarrierBatchKind::Buffer,
                                         .handle = NativeHandleValue(barrier.buffer)});
                } else {
                    batchKeys.push_back({.kind = BarrierBatchKind::Buffer, .handle = 0});
                }
            },
            native);
    }
    std::vector<VkImageMemoryBarrier2> imageBarriers;
    std::vector<VkBufferMemoryBarrier2> bufferBarriers;
    std::vector<VkMemoryBarrier2> memoryBarriers;
    memoryBarriers.reserve(prepared.size());
    imageBarriers.reserve(prepared.size());
    bufferBarriers.reserve(prepared.size());
    for (const auto segment : BarrierBatchSegments(batchKeys)) {
        imageBarriers.clear();
        bufferBarriers.clear();
        memoryBarriers.clear();
        for (std::size_t index = segment.first; index < segment.second; ++index) {
            std::visit(
                [&](const auto& barrier) {
                    using Barrier = std::decay_t<decltype(barrier)>;
                    if constexpr (std::is_same_v<Barrier, VkImageMemoryBarrier2>) {
                        imageBarriers.push_back(barrier);
                    } else if constexpr (std::is_same_v<Barrier, VkBufferMemoryBarrier2>) {
                        bufferBarriers.push_back(barrier);
                    } else {
                        memoryBarriers.push_back(barrier);
                    }
                },
                prepared[index]);
        }
        if (imageBarriers.empty() && bufferBarriers.empty() && memoryBarriers.empty()) {
            continue;
        }
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        if (!imageBarriers.empty()) {
            dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(imageBarriers.size());
            dependency.pImageMemoryBarriers = imageBarriers.data();
        }
        if (!bufferBarriers.empty()) {
            dependency.bufferMemoryBarrierCount = static_cast<std::uint32_t>(bufferBarriers.size());
            dependency.pBufferMemoryBarriers = bufferBarriers.data();
        }
        if (!memoryBarriers.empty()) {
            dependency.memoryBarrierCount = static_cast<std::uint32_t>(memoryBarriers.size());
            dependency.pMemoryBarriers = memoryBarriers.data();
        }
        vkCmdPipelineBarrier2(commandBuffer_, &dependency);
    }
    pendingTextureLayouts_.insert(pendingTextureLayouts_.end(), textureLayouts.begin(),
                                  textureLayouts.end());
    queueHandoffs_.insert(queueHandoffs_.end(), handoffs.begin(), handoffs.end());
    pendingPresentationLayouts_.insert(pendingPresentationLayouts_.end(),
                                       presentationLayouts.begin(), presentationLayouts.end());
    return Result<void>::Ok();
}

auto CommandList::CopyBufferToTexture(BufferHandle src, std::uint64_t srcOffset,
                                      std::uint32_t srcRowPitchBytes, TextureHandle dst,
                                      const TextureCopyRegion& dstRegion) -> Result<void> {
    if (!isRecording_ || isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: must record outside a rendering pass",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(const auto sourceInfo, device_.GetBufferInfo(src));
    DUCT_TRY_ASSIGN(const auto destinationInfo, device_.GetTextureInfo(dst));
    const auto& limits = device_.GetFeatureProfile().limits;
    DUCT_TRY_ASSIGN(const auto texelBytes,
                    ValidateBufferTextureUpload(sourceInfo, srcOffset, srcRowPitchBytes,
                                                destinationInfo, dstRegion,
                                                limits.textureUploadOffsetAlignment,
                                                limits.textureUploadRowPitchAlignment));
    if (channel_ == GpuQueueClass::Copy &&
        !FitsImageTransferGranularity(
            destinationInfo, dstRegion,
            device_.GetQueueTopology().channels[QueueIndex(channel_)].imageTransferGranularity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: region exceeds queue transfer granularity",
                                 ErrorSubsystem::Rendering);
    }
    auto layout = PredictedTextureLayout(dst);
    if (!layout) {
        DUCT_TRY_ASSIGN(const auto currentLayout, device_.GetTextureLayout(dst));
        layout = currentLayout;
    }
    if (*layout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: destination requires CopyDst state",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto source, device_.GetBuffer(src));
    DUCT_TRY_ASSIGN(auto destination, device_.GetTexture(dst));
    VkBufferImageCopy copy{};
    copy.bufferOffset = srcOffset;
    copy.bufferRowLength =
        srcRowPitchBytes / texelBytes * FormatBlockLayout(destinationInfo.format).blockWidth;
    if (dstRegion.slicePitch != 0)
        copy.bufferImageHeight =
            static_cast<std::uint32_t>(dstRegion.slicePitch / srcRowPitchBytes);
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, dstRegion.destinationSubresource.mipLevel,
                             dstRegion.destinationSubresource.arrayLayer, 1};
    copy.imageOffset = {static_cast<std::int32_t>(dstRegion.destinationOffsetX),
                        static_cast<std::int32_t>(dstRegion.destinationOffsetY),
                        static_cast<std::int32_t>(dstRegion.destinationOffsetZ)};
    copy.imageExtent = {dstRegion.width, dstRegion.height, dstRegion.depth};
    vkCmdCopyBufferToImage(commandBuffer_, source.get().GetVkBuffer(),
                           destination.get().GetVkImage(), *layout, 1, &copy);
    return Result<void>::Ok();
}

auto CommandList::CopyTextureToBuffer(TextureHandle src, BufferHandle dst, std::uint32_t rowPitch)
    -> Result<void> {
    if (!isRecording_ || isInRendering_)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CopyTextureToBuffer: must record outside rendering",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto sourceInfo, device_.GetTextureInfo(src));
    DUCT_TRY_ASSIGN(auto destinationInfo, device_.GetBufferInfo(dst));
    if (IsDepthFormat(sourceInfo.format) && channel_ != GpuQueueClass::Graphics)
        return Result<void>::Err(ErrorCode::InvalidData, "Depth readback requires Graphics",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(
        auto texelBytes,
        ValidateTextureReadback(sourceInfo, destinationInfo, rowPitch,
                                device_.GetFeatureProfile().limits.bufferCopyRowPitchAlignment));
    auto layout = PredictedTextureLayout(src);
    if (!layout) {
        DUCT_TRY_ASSIGN(auto current, device_.GetTextureLayout(src));
        layout = current;
    }
    if (*layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CopyTextureToBuffer: source requires CopySrc",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto source, device_.GetTexture(src));
    DUCT_TRY_ASSIGN(auto destination, device_.GetBuffer(dst));
    VkBufferImageCopy region{};
    region.bufferRowLength =
        rowPitch / texelBytes * FormatBlockLayout(sourceInfo.format).blockWidth;
    const VkImageAspectFlags aspect =
        IsDepthFormat(sourceInfo.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource = {aspect, 0, 0, 1};
    region.imageExtent = {sourceInfo.width, sourceInfo.height, 1};
    vkCmdCopyImageToBuffer(commandBuffer_, source.get().GetVkImage(), *layout,
                           destination.get().GetVkBuffer(), 1, &region);
    return Result<void>::Ok();
}

auto CommandList::CopyTextureRegion(const RenderingAttachmentTarget& source,
                                    TextureHandle destination, const TextureCopyRegion& region)
    -> Result<void> {
    if (!isRecording_ || isInRendering_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: command list must record outside a rendering pass",
            duct::ErrorSubsystem::Rendering);
    }
    auto validation = ValidateTextureCopyRegion(source, destination, region);
    if (validation.IsErr()) {
        return validation;
    }

    auto destinationInfoResult = device_.GetTextureInfo(destination);
    if (destinationInfoResult.IsErr()) {
        return duct::PropagateError(std::move(destinationInfoResult).TakeError(),
                                    "CopyTextureRegion destination");
    }
    auto destinationTextureResult = device_.GetTexture(destination);
    if (destinationTextureResult.IsErr()) {
        return duct::PropagateError(std::move(destinationTextureResult).TakeError(),
                                    "CopyTextureRegion destination");
    }
    const TextureInfo destinationInfo = destinationInfoResult.Unwrap();
    if (!HasAnyFlag(destinationInfo.usage, TextureUsage::TransferDst)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: destination texture requires TransferDst usage",
            duct::ErrorSubsystem::Rendering);
    }

    VkImage sourceImage = VK_NULL_HANDLE;
    VkImageLayout sourceLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    TextureInfo sourceInfo{};
    if (source.kind == RenderingAttachmentTargetKind::PresentationTarget) {
        if (!presentation_)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Standalone lists do not read presentation images",
                                     ErrorSubsystem::Rendering);
        auto bindingResult = device_.ResolveActivePresentationImage(source.presentationTarget);
        if (bindingResult.IsErr()) {
            return duct::PropagateError(std::move(bindingResult).TakeError(),
                                        "CopyTextureRegion source");
        }
        const auto binding = bindingResult.Unwrap();
        if (!binding.transferSource) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "CopyTextureRegion: presentation target was not created for transfer source",
                duct::ErrorSubsystem::Rendering);
        }
        sourceImage = binding.image;
        sourceLayout = binding.layout;
        if (auto pending = FindLatestPendingPresentationLayout(pendingPresentationLayouts_,
                                                               source.presentationTarget);
            pending.has_value()) {
            sourceLayout = *pending;
        }
        sourceInfo = TextureInfo{
            .width = binding.extent.width,
            .height = binding.extent.height,
            .depth = 1,
            .mipLevels = 1,
            .arrayLayers = 1,
            .format = binding.colorFormat,
            .dimension = TextureDimension::Texture2D,
            .usage = TextureUsage::TransferSrc,
            .samples = 1,
        };
    } else {
        auto sourceInfoResult = device_.GetTextureInfo(source.texture);
        auto sourceTextureResult = device_.GetTexture(source.texture);
        if (sourceInfoResult.IsErr() || sourceTextureResult.IsErr()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "CopyTextureRegion: source texture is unavailable",
                                     duct::ErrorSubsystem::Rendering);
        }
        sourceInfo = sourceInfoResult.Unwrap();
        if (!HasAnyFlag(sourceInfo.usage, TextureUsage::TransferSrc)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "CopyTextureRegion: source texture requires TransferSrc usage",
                                     duct::ErrorSubsystem::Rendering);
        }
        sourceImage = sourceTextureResult.Unwrap().get().GetVkImage();
        if (auto pending = PredictedTextureLayout(source.texture); pending.has_value()) {
            sourceLayout = *pending;
        } else {
            auto layout = device_.GetTextureLayout(source.texture);
            if (layout.IsErr()) {
                return Result<void>::Err(std::move(layout).TakeError());
            }
            sourceLayout = layout.Unwrap();
        }
    }

    VkImageLayout destinationLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (auto pending = PredictedTextureLayout(destination); pending.has_value()) {
        destinationLayout = *pending;
    } else {
        auto layout = device_.GetTextureLayout(destination);
        if (layout.IsErr()) {
            return Result<void>::Err(std::move(layout).TakeError());
        }
        destinationLayout = layout.Unwrap();
    }
    if (sourceLayout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL ||
        destinationLayout != VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: source/destination must be in CopySrc/CopyDst states",
            duct::ErrorSubsystem::Rendering);
    }
    if (sourceInfo.format != destinationInfo.format || sourceInfo.samples != 1 ||
        destinationInfo.samples != 1 || sourceInfo.dimension != TextureDimension::Texture2D ||
        destinationInfo.dimension != TextureDimension::Texture2D) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: textures must be matching single-sample 2D formats",
            duct::ErrorSubsystem::Rendering);
    }

    const bool invalidSubresource =
        region.sourceSubresource.mipLevel >= sourceInfo.mipLevels ||
        region.sourceSubresource.arrayLayer >= sourceInfo.arrayLayers ||
        region.destinationSubresource.mipLevel >= destinationInfo.mipLevels ||
        region.destinationSubresource.arrayLayer >= destinationInfo.arrayLayers;
    if (invalidSubresource) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: subresource is out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto sourceWidth = MipExtent(sourceInfo.width, region.sourceSubresource.mipLevel);
    const auto sourceHeight = MipExtent(sourceInfo.height, region.sourceSubresource.mipLevel);
    const auto destinationWidth =
        MipExtent(destinationInfo.width, region.destinationSubresource.mipLevel);
    const auto destinationHeight =
        MipExtent(destinationInfo.height, region.destinationSubresource.mipLevel);
    const bool outOfBounds = region.sourceOffsetX > sourceWidth ||
                             region.width > sourceWidth - region.sourceOffsetX ||
                             region.sourceOffsetY > sourceHeight ||
                             region.height > sourceHeight - region.sourceOffsetY ||
                             region.destinationOffsetX > destinationWidth ||
                             region.width > destinationWidth - region.destinationOffsetX ||
                             region.destinationOffsetY > destinationHeight ||
                             region.height > destinationHeight - region.destinationOffsetY;
    if (IsDepthFormat(sourceInfo.format) &&
        (channel_ != GpuQueueClass::Graphics || region.width != sourceWidth ||
         region.height != sourceHeight || region.width != destinationWidth ||
         region.height != destinationHeight))
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Depth copies require whole matching subresources on Graphics outside rendering",
            ErrorSubsystem::Rendering);
    if (outOfBounds || region.depth != 1 || region.sourceOffsetZ != 0 ||
        region.destinationOffsetZ != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: region exceeds a 2D texture subresource",
                                 duct::ErrorSubsystem::Rendering);
    }

    const auto block = FormatBlockLayout(sourceInfo.format);
    if (!block.IsRegionAligned(region.sourceOffsetX, region.sourceOffsetY, region.width,
                               region.height, sourceWidth, sourceHeight) ||
        !block.IsRegionAligned(region.destinationOffsetX, region.destinationOffsetY, region.width,
                               region.height, destinationWidth, destinationHeight)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: region is not block aligned or at the mip edge",
            duct::ErrorSubsystem::Rendering);
    }

    VkImageCopy2 copy{};
    copy.sType = VK_STRUCTURE_TYPE_IMAGE_COPY_2;
    copy.srcSubresource = VkImageSubresourceLayers{
        .aspectMask = detail::DepthAspectForFormat(sourceInfo.format),
        .mipLevel = region.sourceSubresource.mipLevel,
        .baseArrayLayer = region.sourceSubresource.arrayLayer,
        .layerCount = 1,
    };
    copy.srcOffset = VkOffset3D{static_cast<std::int32_t>(region.sourceOffsetX),
                                static_cast<std::int32_t>(region.sourceOffsetY), 0};
    copy.dstSubresource = VkImageSubresourceLayers{
        .aspectMask = detail::DepthAspectForFormat(sourceInfo.format),
        .mipLevel = region.destinationSubresource.mipLevel,
        .baseArrayLayer = region.destinationSubresource.arrayLayer,
        .layerCount = 1,
    };
    copy.dstOffset = VkOffset3D{static_cast<std::int32_t>(region.destinationOffsetX),
                                static_cast<std::int32_t>(region.destinationOffsetY), 0};
    copy.extent = VkExtent3D{region.width, region.height, 1};

    VkCopyImageInfo2 info{};
    info.sType = VK_STRUCTURE_TYPE_COPY_IMAGE_INFO_2;
    info.srcImage = sourceImage;
    info.srcImageLayout = sourceLayout;
    info.dstImage = destinationTextureResult.Unwrap().get().GetVkImage();
    info.dstImageLayout = destinationLayout;
    info.regionCount = 1;
    info.pRegions = &copy;
    vkCmdCopyImage2(commandBuffer_, &info);
    return Result<void>::Ok();
}

auto CommandList::PrepareAliasingBarrier(const ResourceAliasingBarrierDesc& desc)
    -> Result<NativeBarrier> {
    // Validate the before-resource (if present) is resolvable. The barrier uses oldLayout=
    // UNDEFINED which discards prior content regardless of the before-resource's image, but the
    // before handle must still resolve to a live Vulkan resource to prove the alias pair is real.
    if (desc.before.IsValid()) {
        if (desc.before.kind == AliasedResourceKind::Texture) {
            auto beforeTexture = device_.GetTexture(desc.before.texture);
            if (beforeTexture.IsErr()) {
                return duct::PropagateError(std::move(beforeTexture).TakeError(),
                                            "TransitionResources aliasing");
            }
        } else if (desc.before.kind == AliasedResourceKind::Buffer) {
            auto beforeBuffer = device_.GetBuffer(desc.before.buffer);
            if (beforeBuffer.IsErr()) {
                return duct::PropagateError(std::move(beforeBuffer).TakeError(),
                                            "TransitionResources aliasing");
            }
        }
    }

    if (desc.after.kind == AliasedResourceKind::Texture) {
        auto textureInfo = device_.GetTextureInfo(desc.after.texture);
        if (textureInfo.IsErr()) {
            return duct::PropagateError(std::move(textureInfo).TakeError(),
                                        "TransitionResources aliasing");
        }
        auto textureResult = device_.GetTexture(desc.after.texture);
        if (textureResult.IsErr()) {
            return duct::PropagateError(std::move(textureResult).TakeError(),
                                        "TransitionResources aliasing");
        }
        auto& texture = textureResult.Unwrap().get();
        const VkImageAspectFlags aspect = detail::DepthAspectForFormat(textureInfo.Unwrap().format);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            texture.GetVkImage(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            kAliasingSrcStage, kAliasingSrcAccess, kAliasingDstStage, kAliasingDstAccess,
            ImageSubresourceRange(aspect, 0, VK_REMAINING_MIP_LEVELS, 0,
                                  VK_REMAINING_ARRAY_LAYERS));
        return Result<NativeBarrier>::Ok(barrier);
    }

    if (desc.after.kind == AliasedResourceKind::Buffer) {
        auto bufferResult = device_.GetBuffer(desc.after.buffer);
        if (bufferResult.IsErr()) {
            return duct::PropagateError(std::move(bufferResult).TakeError(),
                                        "TransitionResources aliasing");
        }
        return Result<NativeBarrier>::Ok(
            VkMemoryBarrier2{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                             .srcStageMask = kAliasingSrcStage,
                             .srcAccessMask = kAliasingSrcAccess,
                             .dstStageMask = kAliasingDstStage,
                             .dstAccessMask = kAliasingDstAccess});
    }

    return Result<NativeBarrier>::Err(
        ErrorCode::InvalidData,
        "TransitionResources aliasing: after resource kind must be Buffer or "
        "Texture",
        duct::ErrorSubsystem::Rendering);
}

// ── Pipeline ─────────────────────────────────────────────────────

auto CommandList::ValidateBoundGraphicsPipeline() const -> Result<void> {
    if (!hasBoundGraphicsPipeline_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Draw requires a graphics pipeline bound",
                                 duct::ErrorSubsystem::Rendering);
    }
    for (std::size_t i = 0; i < vertexStrides_.size(); ++i) {
        if (vertexStrides_[i] > vertexBindingSizes_[i])
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Draw vertex stream is missing or smaller than the stride",
                                     ErrorSubsystem::Rendering);
    }
    if (activeHasDepth_ &&
        activeDepthFinalLayout_ == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL &&
        boundPipelineWritesDepth_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Draw: read-only depth attachment rejects depth-writing pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    return detail::ValidatePipelineAttachmentFormats(
        activeColorAttachmentFormat_, activeHasDepth_, activeDepthAttachmentFormat_,
        boundPipelineColorAttachmentFormat_, boundPipelineDepthAttachmentFormat_);
}

auto CommandList::SetComputePipeline(PipelineHandle pipeline) -> Result<void> {
    if (!isRecording_ || isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SetComputePipeline: must record outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto native, device_.GetComputePipeline(pipeline));
    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE, native.get().GetVkPipeline());
    device_.ObservePipelineBind(pipeline);
    computeLayout_ = native.get().Layout();
    hasBoundGraphicsPipeline_ = false;
    return Result<void>::Ok();
}

auto CommandList::SetComputeBindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                                      BindGroupHandle bindGroup) -> Result<void> {
    if (!isRecording_ || isInRendering_ || !computeLayout_.IsValid() ||
        pipelineLayout != computeLayout_) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "SetComputeBindGroup: requires the bound compute pipeline layout outside rendering",
            ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto set,
                    device_.ValidateBindGroupBinding(groupIndex, pipelineLayout, bindGroup));
    DUCT_TRY_ASSIGN(auto layout, device_.GetPipelineLayout(pipelineLayout));
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_COMPUTE,
                            layout.get().GetVkPipelineLayout(), groupIndex, 1, &set, 0, nullptr);
    return Result<void>::Ok();
}

auto CommandList::Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> Result<void> {
    if (!isRecording_ || isInRendering_ || !computeLayout_.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Dispatch: requires a compute pipeline outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    if (x == 0 || y == 0 || z == 0 || x > 65535 || y > 65535 || z > 65535) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Dispatch: group counts must be in [1,65535]",
                                 ErrorSubsystem::Rendering);
    }
    vkCmdDispatch(commandBuffer_, x, y, z);
    return Result<void>::Ok();
}

auto CommandList::CopyBufferRegion(BufferHandle src, std::uint64_t srcOffset, BufferHandle dst,
                                   std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    if (!isRecording_ || isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CopyBufferRegion: must record outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto source, device_.GetBufferInfo(src));
    DUCT_TRY_ASSIGN(auto destination, device_.GetBufferInfo(dst));
    DUCT_TRY(ValidateBufferRegionCopy(src, source, srcOffset, dst, destination, dstOffset, size));
    DUCT_TRY_ASSIGN(auto sourceBuffer, device_.GetBuffer(src));
    DUCT_TRY_ASSIGN(auto destinationBuffer, device_.GetBuffer(dst));
    VkBufferMemoryBarrier2 selfCopy{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    if (src == dst) {
        // One logical CopySrc/CopyDst state cannot describe both accesses to the same buffer.
        // Make this compound operation consume and publish both scopes without changing that state.
        selfCopy.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        selfCopy.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        selfCopy.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        selfCopy.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;
        selfCopy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        selfCopy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        selfCopy.buffer = sourceBuffer.get().GetVkBuffer();
        selfCopy.size = VK_WHOLE_SIZE;
        dependency.bufferMemoryBarrierCount = 1;
        dependency.pBufferMemoryBarriers = &selfCopy;
        vkCmdPipelineBarrier2(commandBuffer_, &dependency);
    }
    const VkBufferCopy region{srcOffset, dstOffset, size};
    vkCmdCopyBuffer(commandBuffer_, sourceBuffer.get().GetVkBuffer(),
                    destinationBuffer.get().GetVkBuffer(), 1, &region);
    if (src == dst) {
        selfCopy.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        selfCopy.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        selfCopy.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        selfCopy.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier2(commandBuffer_, &dependency);
    }
    return Result<void>::Ok();
}

auto CommandList::SetPipeline(PipelineHandle pipeline) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto vulkanPipeline = device_.GetGraphicsPipeline(pipeline);
    if (vulkanPipeline.IsErr()) {
        return Result<void>::Err(std::move(vulkanPipeline).TakeError());
    }
    auto& pipelineRef = vulkanPipeline.Unwrap().get();

    if (isInRendering_) {
        if (activeHasDepth_ &&
            activeDepthFinalLayout_ == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL &&
            pipelineRef.WritesDepth()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "SetPipeline: read-only depth rejects depth-writing pipeline",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto compatibility = detail::ValidatePipelineAttachmentFormats(
            activeColorAttachmentFormat_, activeHasDepth_, activeDepthAttachmentFormat_,
            pipelineRef.GetColorAttachmentFormat(), pipelineRef.GetDepthAttachmentFormat());
        if (compatibility.IsErr()) {
            return compatibility;
        }
    }

    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineRef.GetVkPipeline());
    device_.ObservePipelineBind(pipeline);
    computeLayout_.Reset();
    hasBoundGraphicsPipeline_ = true;
    boundPipelineColorAttachmentFormat_ = pipelineRef.GetColorAttachmentFormat();
    boundPipelineDepthAttachmentFormat_ = pipelineRef.GetDepthAttachmentFormat();
    boundPipelineWritesDepth_ = pipelineRef.WritesDepth();
    vertexStrides_ = pipelineRef.VertexStrides();
    return Result<void>::Ok();
}

// ── Viewport / Scissor ───────────────────────────────────────────

auto CommandList::SetViewport(const Viewport& viewport) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }

    DUCT_TRY(rhi::Validate(viewport));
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

auto CommandList::SetScissor(const ScissorRect& rect) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }

    VkRect2D scissor{};
    scissor.offset = {rect.x, rect.y};
    scissor.extent = {rect.width, rect.height};

    vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
    return Result<void>::Ok();
}

// ── Vertex buffer ────────────────────────────────────────────────

auto CommandList::SetVertexBufferAt(std::uint32_t slot, BufferHandle buffer, std::uint64_t offset)
    -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (slot >= kVertexBufferSlots)
        return Result<void>::Err(ErrorCode::InvalidData, "SetVertexBufferAt: invalid slot",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(const auto info, device_.GetBufferInfo(buffer));
    if (!HasAnyFlag(info.usage, BufferUsage::Vertex) || offset >= info.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: requires Vertex usage and an in-bounds offset",
                                 ErrorSubsystem::Rendering);
    }
    auto vulkanBuffer = device_.GetBuffer(buffer);
    if (vulkanBuffer.IsErr()) {
        return Result<void>::Err(std::move(vulkanBuffer).TakeError());
    }

    VkBuffer vkBuf = vulkanBuffer.Unwrap().get().GetVkBuffer();
    VkDeviceSize vkOffset = static_cast<VkDeviceSize>(offset);
    vkCmdBindVertexBuffers(commandBuffer_, slot, 1, &vkBuf, &vkOffset);
    vertexBindingSizes_[slot] = info.size - offset;
    return Result<void>::Ok();
}

// ── Bind group ───────────────────────────────────────────────

auto CommandList::SetBindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                               BindGroupHandle bindGroup) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto vkSet = device_.ValidateBindGroupBinding(groupIndex, pipelineLayout, bindGroup);
    if (vkSet.IsErr()) {
        return Result<void>::Err(std::move(vkSet).TakeError());
    }

    auto layout = device_.GetPipelineLayout(pipelineLayout);
    if (layout.IsErr()) {
        return Result<void>::Err(std::move(layout).TakeError());
    }

    VkDescriptorSet vkDescSet = vkSet.Unwrap();
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            layout.Unwrap().get().GetVkPipelineLayout(), groupIndex, 1, &vkDescSet,
                            0, nullptr);
    return Result<void>::Ok();
}

// ── Index buffer ─────────────────────────────────────────────────

auto CommandList::SetIndexBuffer(BufferHandle buffer, std::uint64_t offset) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto validation = ValidateIndexBufferBinding(buffer, offset);
    if (validation.IsErr()) {
        return validation;
    }

    DUCT_TRY_ASSIGN(const auto info, device_.GetBufferInfo(buffer));
    if (!HasAnyFlag(info.usage, BufferUsage::Index) || offset >= info.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: requires Index usage and an in-bounds offset",
                                 ErrorSubsystem::Rendering);
    }
    auto vulkanBuffer = device_.GetBuffer(buffer);
    if (vulkanBuffer.IsErr()) {
        return Result<void>::Err(std::move(vulkanBuffer).TakeError());
    }

    // v0: uint32 index type only.
    VkBuffer vkBuf = vulkanBuffer.Unwrap().get().GetVkBuffer();
    VkDeviceSize vkOffset = static_cast<VkDeviceSize>(offset);
    vkCmdBindIndexBuffer(commandBuffer_, vkBuf, vkOffset, VK_INDEX_TYPE_UINT32);
    return Result<void>::Ok();
}

// ── Draw ─────────────────────────────────────────────────────────

auto CommandList::Draw(std::uint32_t vertexCount, std::uint32_t instanceCount,
                       std::uint32_t firstVertex, std::uint32_t firstInstance) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData, "Draw requires an active rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto compatibility = ValidateBoundGraphicsPipeline();
    if (compatibility.IsErr()) {
        return compatibility;
    }

    vkCmdDraw(commandBuffer_, vertexCount, instanceCount, firstVertex, firstInstance);
    return Result<void>::Ok();
}

// ── Draw indexed ─────────────────────────────────────────────────

auto CommandList::DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount,
                              std::uint32_t firstIndex, std::int32_t vertexOffset,
                              std::uint32_t firstInstance) -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawIndexed requires an active rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto compatibility = ValidateBoundGraphicsPipeline();
    if (compatibility.IsErr()) {
        return compatibility;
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

auto CommandList::PushConstants(PipelineHandle pipelineLayout, ShaderStageMask stages,
                                std::uint32_t offset, std::span<const std::byte> data)
    -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto validation = ValidatePushConstantsArgs(pipelineLayout, stages, offset, data,
                                                device_.GetFeatureProfile().maxPushConstantBytes);
    if (validation.IsErr()) {
        return validation;
    }

    auto layout = device_.GetPipelineLayout(pipelineLayout);
    if (layout.IsErr()) {
        return Result<void>::Err(std::move(layout).TakeError());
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
