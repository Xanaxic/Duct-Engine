#include "vk_copy_service.h"

#include "vk_buffer.h"
#include "vk_common.h"
#include "vk_resource_state.h"
#include "vk_sync.h"
#include "vk_texture.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

namespace {

[[nodiscard]] auto TextureCopyBytesPerPixel(Format format) -> Result<std::uint32_t> {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
    case Format::R8G8B8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R8G8B8A8_SRGB:
    case Format::R16G16_SFloat:
        return Result<std::uint32_t>::Ok(4);
    case Format::R16G16B16A16_SFloat:
        return Result<std::uint32_t>::Ok(8);
    case Format::Undefined:
    case Format::D32_SFloat:
    case Format::D16_UNorm:
        break;
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "CopyBufferToTexture: unsupported destination format",
                                      duct::ErrorSubsystem::Rendering);
}

// Bytes-per-pixel for the formats supported by texture readback:
// RGBA8/BGRA8 = R8G8B8A8/B8G8R8A8 UNorm/SRGB, RGBA16F = R16G16B16A16_SFloat,
// R16G16F = R16G16_SFloat.
// Depth/stencil and compressed formats use a different aspect mask / layout and are an explicit
// follow-up gap — they return an error rather than being silently mishandled.
[[nodiscard]] auto ReadbackBytesPerPixel(Format format) -> Result<std::uint32_t> {
    switch (format) {
    case Format::R8G8B8A8_UNorm:
    case Format::R8G8B8A8_SRGB:
    case Format::B8G8R8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R16G16_SFloat:
        return Result<std::uint32_t>::Ok(4);
    case Format::R16G16B16A16_SFloat:
        return Result<std::uint32_t>::Ok(8);
    case Format::Undefined:
    case Format::D32_SFloat:
    case Format::D16_UNorm:
        break;
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "CopyTextureToBuffer: unsupported source format for readback",
                                      duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(1u, baseExtent >> mipLevel);
}

[[nodiscard]] auto VulkanCallLabel(const char* operation, const char* copyOperation)
    -> std::string {
    std::string label = operation;
    label += " (";
    label += copyOperation;
    label += ")";
    return label;
}

} // namespace

VulkanCopyService::~VulkanCopyService() {
    Shutdown();
}

auto VulkanCopyService::Init(VulkanCopyServiceInitInfo info) -> Result<void> {
    Shutdown();

    device_ = info.device;
    graphicsQueue_ = info.graphicsQueue;
    graphicsQueueFamily_ = info.graphicsQueueFamily;
    callbacks_ = std::move(info.callbacks);

    if (device_ == VK_NULL_HANDLE) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData, "VulkanCopyService::Init: device is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (graphicsQueue_ == VK_NULL_HANDLE) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanCopyService::Init: graphics queue is null",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto callbackResult = ValidateCallbacks();
    if (callbackResult.IsErr()) {
        Shutdown();
        return callbackResult;
    }
    return Result<void>::Ok();
}

void VulkanCopyService::Shutdown() noexcept {
    DestroyTransientResources();
    callbacks_ = {};
    graphicsQueueFamily_ = 0;
    graphicsQueue_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

auto VulkanCopyService::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                                   std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    auto ready = ValidateReady("CopyBuffer");
    if (ready.IsErr()) {
        return ready;
    }

    if (size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "CopyBuffer: size must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto srcResult = callbacks_.getBuffer(src);
    if (srcResult.IsErr()) {
        return duct::PropagateError(std::move(srcResult).TakeError(), "CopyBuffer");
    }
    auto& srcBuffer = srcResult.Unwrap().get();
    auto srcInfoResult = callbacks_.getBufferInfo(src);
    if (srcInfoResult.IsErr()) {
        return duct::PropagateError(std::move(srcInfoResult).TakeError(), "CopyBuffer");
    }
    auto srcInfo = srcInfoResult.Unwrap();
    if (!HasAnyFlag(srcInfo.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto dstResult = callbacks_.getBuffer(dst);
    if (dstResult.IsErr()) {
        return duct::PropagateError(std::move(dstResult).TakeError(), "CopyBuffer");
    }
    auto& dstBuffer = dstResult.Unwrap().get();
    auto dstInfoResult = callbacks_.getBufferInfo(dst);
    if (dstInfoResult.IsErr()) {
        return duct::PropagateError(std::move(dstInfoResult).TakeError(), "CopyBuffer");
    }
    auto dstInfo = dstInfoResult.Unwrap();
    if (!HasAnyFlag(dstInfo.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (srcOffset > srcInfo.size || size > srcInfo.size - srcOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src range exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (dstOffset > dstInfo.size || size > dstInfo.size - dstOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst range exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto cmdResult = AllocateTransientCommandBuffer("CopyBuffer");
    if (cmdResult.IsErr()) {
        return Result<void>::Err(std::move(cmdResult).TakeError());
    }
    VkCommandBuffer cmdBuf = cmdResult.Unwrap();

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    VkResult result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkBeginCommandBuffer", result);
        FreeTransientCommandBuffer(cmdBuf);
        const auto label = VulkanCallLabel("vkBeginCommandBuffer", "CopyBuffer");
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }

    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = srcOffset;
    copyRegion.dstOffset = dstOffset;
    copyRegion.size = size;
    vkCmdCopyBuffer(cmdBuf, srcBuffer.GetVkBuffer(), dstBuffer.GetVkBuffer(), 1, &copyRegion);

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkEndCommandBuffer", result);
        FreeTransientCommandBuffer(cmdBuf);
        const auto label = VulkanCallLabel("vkEndCommandBuffer", "CopyBuffer");
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }

    auto submitResult = SubmitAndWait(cmdBuf, "CopyBuffer");
    FreeTransientCommandBuffer(cmdBuf);
    return submitResult;
}

auto VulkanCopyService::CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                            const BufferTextureCopyRegion& region) -> Result<void> {
    auto ready = ValidateReady("CopyBufferToTexture");
    if (ready.IsErr()) {
        return ready;
    }

    auto regionResult = rhi::Validate(region);
    if (regionResult.IsErr()) {
        return regionResult;
    }

    auto srcResult = callbacks_.getBuffer(src);
    if (srcResult.IsErr()) {
        return duct::PropagateError(std::move(srcResult).TakeError(), "CopyBufferToTexture");
    }
    auto& srcBuffer = srcResult.Unwrap().get();
    auto srcInfo = callbacks_.getBufferInfo(src);
    if (srcInfo.IsErr()) {
        return duct::PropagateError(std::move(srcInfo).TakeError(), "CopyBufferToTexture");
    }
    const auto srcBufferInfo = srcInfo.Unwrap();
    if (!HasAnyFlag(srcBufferInfo.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: src buffer must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto dstResult = callbacks_.getTexture(dst);
    if (dstResult.IsErr()) {
        return duct::PropagateError(std::move(dstResult).TakeError(), "CopyBufferToTexture");
    }
    auto& dstTexture = dstResult.Unwrap().get();
    auto dstInfoResult = callbacks_.getTextureInfo(dst);
    if (dstInfoResult.IsErr()) {
        return duct::PropagateError(std::move(dstInfoResult).TakeError(), "CopyBufferToTexture");
    }
    auto dstInfo = dstInfoResult.Unwrap();
    if (!HasAnyFlag(dstInfo.usage, TextureUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: dst texture must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto bppResult = TextureCopyBytesPerPixel(dstInfo.format);
    if (bppResult.IsErr()) {
        return Result<void>::Err(std::move(bppResult).TakeError());
    }
    const std::uint32_t bytesPerPixel = bppResult.Unwrap();

    if (region.subresource.mipLevel >= dstInfo.mipLevels) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: mipLevel exceeds texture mipLevels",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.subresource.arrayLayer >= dstInfo.arrayLayers) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: arrayLayer exceeds texture arrayLayers",
                                 duct::ErrorSubsystem::Rendering);
    }

    const std::uint32_t mipWidth = MipExtent(dstInfo.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MipExtent(dstInfo.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: region width exceeds texture bounds",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: region height exceeds texture bounds",
                                 duct::ErrorSubsystem::Rendering);
    }

    const std::uint64_t rowLength =
        region.bufferRowLength == 0 ? region.width : region.bufferRowLength;
    const std::uint64_t requiredTexels =
        (static_cast<std::uint64_t>(region.height) - 1U) * rowLength + region.width;
    const std::uint64_t requiredSize = requiredTexels * bytesPerPixel;
    if (region.bufferOffset + requiredSize < region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: bufferOffset + size overflow",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.bufferOffset > srcBufferInfo.size ||
        requiredSize > srcBufferInfo.size - region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: source range exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto oldLayoutResult = callbacks_.getTextureLayout(dst);
    if (oldLayoutResult.IsErr()) {
        return duct::PropagateError(std::move(oldLayoutResult).TakeError(), "CopyBufferToTexture");
    }
    const VkImageLayout oldLayout = oldLayoutResult.Unwrap();

    auto cmdResult = AllocateTransientCommandBuffer("CopyBufferToTexture");
    if (cmdResult.IsErr()) {
        return Result<void>::Err(std::move(cmdResult).TakeError());
    }
    VkCommandBuffer cmdBuf = cmdResult.Unwrap();

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    VkResult result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkBeginCommandBuffer", result);
        FreeTransientCommandBuffer(cmdBuf);
        const auto label = VulkanCallLabel("vkBeginCommandBuffer", "CopyBufferToTexture");
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }

    const VkPipelineStageFlags2 srcStage2 = PipelineStageForLayout2(oldLayout);
    const VkAccessFlags2 srcAccess2 = AccessMaskForLayout2(oldLayout);
    {
        const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
            VK_IMAGE_ASPECT_COLOR_BIT, 0, dstInfo.mipLevels, 0, dstInfo.arrayLayers);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            dstTexture.GetVkImage(), oldLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, srcStage2,
            srcAccess2, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    {
        VkBufferImageCopy copyRegion{};
        copyRegion.bufferOffset = region.bufferOffset;
        copyRegion.bufferRowLength = region.bufferRowLength;
        copyRegion.bufferImageHeight = region.bufferImageHeight;
        copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copyRegion.imageSubresource.mipLevel = region.subresource.mipLevel;
        copyRegion.imageSubresource.baseArrayLayer = region.subresource.arrayLayer;
        copyRegion.imageSubresource.layerCount = 1;
        copyRegion.imageOffset.x = static_cast<std::int32_t>(region.offsetX);
        copyRegion.imageOffset.y = static_cast<std::int32_t>(region.offsetY);
        copyRegion.imageOffset.z = static_cast<std::int32_t>(region.offsetZ);
        copyRegion.imageExtent.width = region.width;
        copyRegion.imageExtent.height = region.height;
        copyRegion.imageExtent.depth = region.depth;

        vkCmdCopyBufferToImage(cmdBuf, srcBuffer.GetVkBuffer(), dstTexture.GetVkImage(),
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);
    }

    constexpr VkImageLayout kUploadFinalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    {
        const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
            VK_IMAGE_ASPECT_COLOR_BIT, 0, dstInfo.mipLevels, 0, dstInfo.arrayLayers);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            dstTexture.GetVkImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kUploadFinalLayout,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            PipelineStageForLayout2(kUploadFinalLayout), AccessMaskForLayout2(kUploadFinalLayout),
            allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkEndCommandBuffer", result);
        FreeTransientCommandBuffer(cmdBuf);
        const auto label = VulkanCallLabel("vkEndCommandBuffer", "CopyBufferToTexture");
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }

    auto submitResult = SubmitAndWait(cmdBuf, "CopyBufferToTexture");
    if (submitResult.IsErr()) {
        FreeTransientCommandBuffer(cmdBuf);
        return submitResult;
    }

    callbacks_.setTextureLayout(dst, kUploadFinalLayout);
    FreeTransientCommandBuffer(cmdBuf);
    return Result<void>::Ok();
}

auto VulkanCopyService::ExecuteBlockingCopyBatch(std::span<const BlockingCopyCommand> commands)
    -> Result<BlockingCopyBatchCompletion> {
    auto ready = ValidateReady("ExecuteBlockingCopyBatch");
    if (ready.IsErr()) {
        return Result<BlockingCopyBatchCompletion>::Err(std::move(ready).TakeError());
    }
    if (commands.empty()) {
        return Result<BlockingCopyBatchCompletion>::Ok({});
    }

    struct PreparedBufferCopy {
        VulkanBuffer* src = nullptr;
        VulkanBuffer* dst = nullptr;
        VkBufferCopy region{};
    };
    struct PreparedTextureCopy {
        VulkanBuffer* src = nullptr;
        std::size_t textureIndex = 0;
        BufferTextureCopyRegion region{};
    };
    struct PreparedTexture {
        TextureHandle handle{};
        VulkanTexture* texture = nullptr;
        TextureInfo info{};
        VkImageLayout oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    };
    using PreparedCopy = std::variant<PreparedBufferCopy, PreparedTextureCopy>;

    std::vector<PreparedCopy> prepared;
    prepared.reserve(commands.size());
    std::vector<PreparedTexture> textures;
    textures.reserve(commands.size());
    std::vector<BufferHandle> sourceBuffers;
    sourceBuffers.reserve(commands.size());
    std::vector<BufferHandle> destinationBuffers;
    destinationBuffers.reserve(commands.size());

    const auto containsBuffer = [](std::span<const BufferHandle> handles, BufferHandle handle) {
        return std::ranges::any_of(handles, [&](BufferHandle candidate) {
            return candidate.index == handle.index && candidate.generation == handle.generation;
        });
    };
    const auto addUniqueBuffer = [&](std::vector<BufferHandle>& handles, BufferHandle handle) {
        if (!containsBuffer(handles, handle)) {
            handles.push_back(handle);
        }
    };

    auto prepareBuffer = [&](const BlockingBufferCopy& copy) -> Result<void> {
        if (copy.size == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: buffer copy size must be > 0",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto srcResult = callbacks_.getBuffer(copy.src);
        if (srcResult.IsErr()) {
            return duct::PropagateError(std::move(srcResult).TakeError(),
                                        "ExecuteBlockingCopyBatch buffer src");
        }
        auto dstResult = callbacks_.getBuffer(copy.dst);
        if (dstResult.IsErr()) {
            return duct::PropagateError(std::move(dstResult).TakeError(),
                                        "ExecuteBlockingCopyBatch buffer dst");
        }
        auto srcInfoResult = callbacks_.getBufferInfo(copy.src);
        if (srcInfoResult.IsErr()) {
            return duct::PropagateError(std::move(srcInfoResult).TakeError(),
                                        "ExecuteBlockingCopyBatch buffer src info");
        }
        auto dstInfoResult = callbacks_.getBufferInfo(copy.dst);
        if (dstInfoResult.IsErr()) {
            return duct::PropagateError(std::move(dstInfoResult).TakeError(),
                                        "ExecuteBlockingCopyBatch buffer dst info");
        }
        const auto srcInfo = srcInfoResult.Unwrap();
        const auto dstInfo = dstInfoResult.Unwrap();
        if (!HasAnyFlag(srcInfo.usage, BufferUsage::TransferSrc) ||
            !HasAnyFlag(dstInfo.usage, BufferUsage::TransferDst)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExecuteBlockingCopyBatch: buffer usage must include TransferSrc/TransferDst",
                duct::ErrorSubsystem::Rendering);
        }
        if (copy.srcOffset > srcInfo.size || copy.size > srcInfo.size - copy.srcOffset ||
            copy.dstOffset > dstInfo.size || copy.size > dstInfo.size - copy.dstOffset) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: buffer copy range out of bounds",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (copy.src.index == copy.dst.index && copy.src.generation == copy.dst.generation) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: same-buffer copies are unsupported",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (containsBuffer(destinationBuffers, copy.src) ||
            containsBuffer(sourceBuffers, copy.dst)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExecuteBlockingCopyBatch: a buffer cannot be both source and destination",
                duct::ErrorSubsystem::Rendering);
        }
        addUniqueBuffer(sourceBuffers, copy.src);
        addUniqueBuffer(destinationBuffers, copy.dst);
        prepared.emplace_back(PreparedBufferCopy{
            .src = &srcResult.Unwrap().get(),
            .dst = &dstResult.Unwrap().get(),
            .region =
                VkBufferCopy{
                    .srcOffset = copy.srcOffset,
                    .dstOffset = copy.dstOffset,
                    .size = copy.size,
                },
        });
        return Result<void>::Ok();
    };

    auto prepareTexture = [&](const BlockingBufferToTextureCopy& copy) -> Result<void> {
        auto regionValidation = rhi::Validate(copy.region);
        if (regionValidation.IsErr()) {
            return duct::PropagateError(std::move(regionValidation).TakeError(),
                                        "ExecuteBlockingCopyBatch texture region");
        }
        auto srcResult = callbacks_.getBuffer(copy.src);
        if (srcResult.IsErr()) {
            return duct::PropagateError(std::move(srcResult).TakeError(),
                                        "ExecuteBlockingCopyBatch texture src");
        }
        auto srcInfoResult = callbacks_.getBufferInfo(copy.src);
        if (srcInfoResult.IsErr()) {
            return duct::PropagateError(std::move(srcInfoResult).TakeError(),
                                        "ExecuteBlockingCopyBatch texture src info");
        }
        const auto srcInfo = srcInfoResult.Unwrap();
        if (!HasAnyFlag(srcInfo.usage, BufferUsage::TransferSrc)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExecuteBlockingCopyBatch: texture source must include TransferSrc",
                duct::ErrorSubsystem::Rendering);
        }
        if (containsBuffer(destinationBuffers, copy.src)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExecuteBlockingCopyBatch: a buffer cannot be both source and destination",
                duct::ErrorSubsystem::Rendering);
        }
        addUniqueBuffer(sourceBuffers, copy.src);
        auto dstResult = callbacks_.getTexture(copy.dst);
        if (dstResult.IsErr()) {
            return duct::PropagateError(std::move(dstResult).TakeError(),
                                        "ExecuteBlockingCopyBatch texture dst");
        }
        auto dstInfoResult = callbacks_.getTextureInfo(copy.dst);
        if (dstInfoResult.IsErr()) {
            return duct::PropagateError(std::move(dstInfoResult).TakeError(),
                                        "ExecuteBlockingCopyBatch texture dst info");
        }
        const auto dstInfo = dstInfoResult.Unwrap();
        if (!HasAnyFlag(dstInfo.usage, TextureUsage::TransferDst)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ExecuteBlockingCopyBatch: texture destination must include TransferDst",
                duct::ErrorSubsystem::Rendering);
        }
        auto bppResult = TextureCopyBytesPerPixel(dstInfo.format);
        if (bppResult.IsErr()) {
            return Result<void>::Err(std::move(bppResult).TakeError());
        }
        const auto& region = copy.region;
        if (region.subresource.mipLevel >= dstInfo.mipLevels ||
            region.subresource.arrayLayer >= dstInfo.arrayLayers) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: texture subresource out of bounds",
                                     duct::ErrorSubsystem::Rendering);
        }
        const std::uint32_t mipWidth = MipExtent(dstInfo.width, region.subresource.mipLevel);
        const std::uint32_t mipHeight = MipExtent(dstInfo.height, region.subresource.mipLevel);
        if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX ||
            region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: texture region out of bounds",
                                     duct::ErrorSubsystem::Rendering);
        }
        const std::uint64_t rowLength =
            region.bufferRowLength == 0 ? region.width : region.bufferRowLength;
        if (static_cast<std::uint64_t>(region.height) - 1U >
            (std::numeric_limits<std::uint64_t>::max() - region.width) / rowLength) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: texture source range overflows",
                                     duct::ErrorSubsystem::Rendering);
        }
        const std::uint64_t requiredTexels =
            (static_cast<std::uint64_t>(region.height) - 1U) * rowLength + region.width;
        if (requiredTexels > std::numeric_limits<std::uint64_t>::max() /
                                 static_cast<std::uint64_t>(bppResult.Unwrap())) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: texture source size overflows",
                                     duct::ErrorSubsystem::Rendering);
        }
        const std::uint64_t requiredSize =
            requiredTexels * static_cast<std::uint64_t>(bppResult.Unwrap());
        if (region.bufferOffset > srcInfo.size ||
            requiredSize > srcInfo.size - region.bufferOffset) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ExecuteBlockingCopyBatch: texture source range out of bounds",
                                     duct::ErrorSubsystem::Rendering);
        }

        auto textureIt = std::find_if(
            textures.begin(), textures.end(), [&](const PreparedTexture& preparedTexture) {
                return preparedTexture.handle.index == copy.dst.index &&
                       preparedTexture.handle.generation == copy.dst.generation;
            });
        std::size_t textureIndex = 0;
        if (textureIt == textures.end()) {
            auto oldLayoutResult = callbacks_.getTextureLayout(copy.dst);
            if (oldLayoutResult.IsErr()) {
                return duct::PropagateError(std::move(oldLayoutResult).TakeError(),
                                            "ExecuteBlockingCopyBatch texture layout");
            }
            textureIndex = textures.size();
            textures.push_back(PreparedTexture{
                .handle = copy.dst,
                .texture = &dstResult.Unwrap().get(),
                .info = dstInfo,
                .oldLayout = oldLayoutResult.Unwrap(),
            });
        } else {
            textureIndex = static_cast<std::size_t>(textureIt - textures.begin());
        }
        prepared.emplace_back(PreparedTextureCopy{
            .src = &srcResult.Unwrap().get(),
            .textureIndex = textureIndex,
            .region = region,
        });
        return Result<void>::Ok();
    };

    for (const auto& command : commands) {
        auto result = std::visit(
            [&](const auto& typed) -> Result<void> {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, BlockingBufferCopy>) {
                    return prepareBuffer(typed);
                } else {
                    return prepareTexture(typed);
                }
            },
            command);
        if (result.IsErr()) {
            return Result<BlockingCopyBatchCompletion>::Err(std::move(result).TakeError());
        }
    }

    auto cmdResult = AllocateTransientCommandBuffer("ExecuteBlockingCopyBatch");
    if (cmdResult.IsErr()) {
        return Result<BlockingCopyBatchCompletion>::Err(std::move(cmdResult).TakeError());
    }
    VkCommandBuffer cmdBuf = cmdResult.Unwrap();
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkResult result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkBeginCommandBuffer", result);
        FreeTransientCommandBuffer(cmdBuf);
        return Result<BlockingCopyBatchCompletion>::Err(
            MakeVkError("vkBeginCommandBuffer (ExecuteBlockingCopyBatch)", result));
    }

    for (const auto& texture : textures) {
        const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
            VK_IMAGE_ASPECT_COLOR_BIT, 0, texture.info.mipLevels, 0, texture.info.arrayLayers);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            texture.texture->GetVkImage(), texture.oldLayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            PipelineStageForLayout2(texture.oldLayout), AccessMaskForLayout2(texture.oldLayout),
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    for (const auto& copy : prepared) {
        std::visit(
            [&](const auto& typed) {
                using T = std::decay_t<decltype(typed)>;
                if constexpr (std::is_same_v<T, PreparedBufferCopy>) {
                    vkCmdCopyBuffer(cmdBuf, typed.src->GetVkBuffer(), typed.dst->GetVkBuffer(), 1,
                                    &typed.region);
                } else {
                    const auto& texture = textures[typed.textureIndex];
                    VkBufferImageCopy region{};
                    region.bufferOffset = typed.region.bufferOffset;
                    region.bufferRowLength = typed.region.bufferRowLength;
                    region.bufferImageHeight = typed.region.bufferImageHeight;
                    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                    region.imageSubresource.mipLevel = typed.region.subresource.mipLevel;
                    region.imageSubresource.baseArrayLayer = typed.region.subresource.arrayLayer;
                    region.imageSubresource.layerCount = 1;
                    region.imageOffset = {
                        static_cast<std::int32_t>(typed.region.offsetX),
                        static_cast<std::int32_t>(typed.region.offsetY),
                        static_cast<std::int32_t>(typed.region.offsetZ),
                    };
                    region.imageExtent = {
                        typed.region.width,
                        typed.region.height,
                        typed.region.depth,
                    };
                    vkCmdCopyBufferToImage(cmdBuf, typed.src->GetVkBuffer(),
                                           texture.texture->GetVkImage(),
                                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                }
            },
            copy);
    }

    constexpr VkImageLayout kUploadFinalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    for (const auto& texture : textures) {
        const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
            VK_IMAGE_ASPECT_COLOR_BIT, 0, texture.info.mipLevels, 0, texture.info.arrayLayers);
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            texture.texture->GetVkImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kUploadFinalLayout,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            PipelineStageForLayout2(kUploadFinalLayout), AccessMaskForLayout2(kUploadFinalLayout),
            allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkEndCommandBuffer", result);
        FreeTransientCommandBuffer(cmdBuf);
        return Result<BlockingCopyBatchCompletion>::Err(
            MakeVkError("vkEndCommandBuffer (ExecuteBlockingCopyBatch)", result));
    }
    auto submit = SubmitAndWait(cmdBuf, "ExecuteBlockingCopyBatch");
    if (submit.IsErr()) {
        FreeTransientCommandBuffer(cmdBuf);
        return Result<BlockingCopyBatchCompletion>::Err(std::move(submit).TakeError());
    }
    for (const auto& texture : textures) {
        callbacks_.setTextureLayout(texture.handle, kUploadFinalLayout);
    }
    FreeTransientCommandBuffer(cmdBuf);
    return Result<BlockingCopyBatchCompletion>::Ok(
        {.copyOperationCount = static_cast<std::uint64_t>(commands.size())});
}

auto VulkanCopyService::ReadBuffer(BufferHandle handle, std::uint64_t offset,
                                   std::span<std::byte> dst) -> Result<void> {
    auto ready = ValidateReady("ReadBuffer");
    if (ready.IsErr()) {
        return ready;
    }

    if (dst.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: empty destination span",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto bufferResult = callbacks_.getBuffer(handle);
    if (bufferResult.IsErr()) {
        return duct::PropagateError(std::move(bufferResult).TakeError(), "ReadBuffer");
    }
    auto& buffer = bufferResult.Unwrap().get();
    auto bufferInfoResult = callbacks_.getBufferInfo(handle);
    if (bufferInfoResult.IsErr()) {
        return duct::PropagateError(std::move(bufferInfoResult).TakeError(), "ReadBuffer");
    }
    const auto bufferInfo = bufferInfoResult.Unwrap();

    if (bufferInfo.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ReadBuffer: buffer must be MemoryUsage::GpuToCpu",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (offset + dst.size() < offset) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: offset + size overflow",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset + dst.size() > bufferInfo.size) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: read exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }

    const VkResult waitResult = vkDeviceWaitIdle(device_);
    if (waitResult != VK_SUCCESS) {
        RecordVkFailure("vkDeviceWaitIdle", waitResult);
        return Result<void>::Err(MakeVkError("vkDeviceWaitIdle (ReadBuffer)", waitResult));
    }
    callbacks_.markDeviceIdleAfterExternalWait();

    auto mapResult = buffer.Map();
    if (mapResult.IsErr()) {
        return duct::PropagateError(std::move(mapResult).TakeError(), "ReadBuffer");
    }

    const auto* mappedPtr = static_cast<const std::byte*>(mapResult.Unwrap()) + offset;
    std::memcpy(dst.data(), mappedPtr, dst.size());
    buffer.Unmap();

    return Result<void>::Ok();
}

auto VulkanCopyService::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                            const BufferTextureCopyRegion& region) -> Result<void> {
    auto ready = ValidateReady("CopyTextureToBuffer");
    if (ready.IsErr()) {
        return ready;
    }

    auto regionResult = rhi::Validate(region);
    if (regionResult.IsErr()) {
        return regionResult;
    }

    if (region.bufferRowLength != 0 && region.bufferRowLength != region.width) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: v0 tightly-packed only — bufferRowLength must be 0 or == width",
            duct::ErrorSubsystem::Rendering);
    }
    if (region.bufferImageHeight != 0 && region.bufferImageHeight != region.height) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: v0 tightly-packed only — bufferImageHeight must be 0 or == "
            "height",
            duct::ErrorSubsystem::Rendering);
    }

    auto srcResult = callbacks_.getTexture(src);
    if (srcResult.IsErr()) {
        return duct::PropagateError(std::move(srcResult).TakeError(), "CopyTextureToBuffer");
    }
    auto& srcTexture = srcResult.Unwrap().get();
    auto srcInfoResult = callbacks_.getTextureInfo(src);
    if (srcInfoResult.IsErr()) {
        return duct::PropagateError(std::move(srcInfoResult).TakeError(), "CopyTextureToBuffer");
    }
    const auto srcInfo = srcInfoResult.Unwrap();
    if (!HasAnyFlag(srcInfo.usage, TextureUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: src texture must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto bytesPerPixelResult = ReadbackBytesPerPixel(srcInfo.format);
    if (bytesPerPixelResult.IsErr()) {
        return Result<void>::Err(std::move(bytesPerPixelResult).TakeError());
    }
    const std::uint32_t bytesPerPixel = bytesPerPixelResult.Unwrap();

    auto dstResult = callbacks_.getBuffer(dst);
    if (dstResult.IsErr()) {
        return duct::PropagateError(std::move(dstResult).TakeError(), "CopyTextureToBuffer");
    }
    auto& dstBuffer = dstResult.Unwrap().get();
    auto dstInfo = callbacks_.getBufferInfo(dst);
    if (dstInfo.IsErr()) {
        return duct::PropagateError(std::move(dstInfo).TakeError(), "CopyTextureToBuffer");
    }
    const auto dstBufferInfo = dstInfo.Unwrap();
    if (!HasAnyFlag(dstBufferInfo.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: dst buffer must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (region.subresource.mipLevel >= srcInfo.mipLevels) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: mipLevel exceeds texture mipLevels",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.subresource.arrayLayer >= srcInfo.arrayLayers) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: arrayLayer exceeds texture arrayLayers",
                                 duct::ErrorSubsystem::Rendering);
    }
    const std::uint32_t mipWidth = MipExtent(srcInfo.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MipExtent(srcInfo.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: region width exceeds texture bounds",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: region height exceeds texture bounds",
                                 duct::ErrorSubsystem::Rendering);
    }

    const std::uint64_t rowStride =
        static_cast<std::uint64_t>(region.width) * static_cast<std::uint64_t>(bytesPerPixel);
    const std::uint64_t requiredSize = rowStride * static_cast<std::uint64_t>(region.height);
    if (region.bufferOffset + requiredSize < region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: bufferOffset + size overflow",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (region.bufferOffset > dstBufferInfo.size ||
        requiredSize > dstBufferInfo.size - region.bufferOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: destination range exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto oldLayoutResult = callbacks_.getTextureLayout(src);
    if (oldLayoutResult.IsErr()) {
        return duct::PropagateError(std::move(oldLayoutResult).TakeError(), "CopyTextureToBuffer");
    }
    const VkImageLayout oldLayout = oldLayoutResult.Unwrap();
    if (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: source texture layout is UNDEFINED — nothing to read back",
            duct::ErrorSubsystem::Rendering);
    }

    auto cmdResult = AllocateTransientCommandBuffer("CopyTextureToBuffer");
    if (cmdResult.IsErr()) {
        return Result<void>::Err(std::move(cmdResult).TakeError());
    }
    VkCommandBuffer cmdBuf = cmdResult.Unwrap();

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    VkResult result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkBeginCommandBuffer", result);
        FreeTransientCommandBuffer(cmdBuf);
        const auto label = VulkanCallLabel("vkBeginCommandBuffer", "CopyTextureToBuffer");
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }

    const VkImageSubresourceRange allSubresources = ImageSubresourceRange(
        VK_IMAGE_ASPECT_COLOR_BIT, 0, srcInfo.mipLevels, 0, srcInfo.arrayLayers);

    {
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            srcTexture.GetVkImage(), oldLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            PipelineStageForLayout2(oldLayout), AccessMaskForLayout2(oldLayout),
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    {
        VkBufferImageCopy copyRegion{};
        copyRegion.bufferOffset = region.bufferOffset;
        copyRegion.bufferRowLength = 0;
        copyRegion.bufferImageHeight = 0;
        copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copyRegion.imageSubresource.mipLevel = region.subresource.mipLevel;
        copyRegion.imageSubresource.baseArrayLayer = region.subresource.arrayLayer;
        copyRegion.imageSubresource.layerCount = 1;
        copyRegion.imageOffset.x = static_cast<std::int32_t>(region.offsetX);
        copyRegion.imageOffset.y = static_cast<std::int32_t>(region.offsetY);
        copyRegion.imageOffset.z = static_cast<std::int32_t>(region.offsetZ);
        copyRegion.imageExtent.width = region.width;
        copyRegion.imageExtent.height = region.height;
        copyRegion.imageExtent.depth = region.depth;

        vkCmdCopyImageToBuffer(cmdBuf, srcTexture.GetVkImage(),
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dstBuffer.GetVkBuffer(), 1,
                               &copyRegion);
    }

    {
        const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
            srcTexture.GetVkImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, oldLayout,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            PipelineStageForLayout2(oldLayout), AccessMaskForLayout2(oldLayout), allSubresources);
        CmdImageBarrier2(cmdBuf, barrier);
    }

    result = vkEndCommandBuffer(cmdBuf);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkEndCommandBuffer", result);
        FreeTransientCommandBuffer(cmdBuf);
        const auto label = VulkanCallLabel("vkEndCommandBuffer", "CopyTextureToBuffer");
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }

    auto submitResult = SubmitAndWait(cmdBuf, "CopyTextureToBuffer");
    FreeTransientCommandBuffer(cmdBuf);
    return submitResult;
}

auto VulkanCopyService::ValidateCallbacks() const -> Result<void> {
    if (!callbacks_.isDeviceLost || !callbacks_.deviceLostMessage || !callbacks_.recordVkFailure ||
        !callbacks_.isFrameInProgress || !callbacks_.markDeviceIdleAfterExternalWait ||
        !callbacks_.getBuffer || !callbacks_.getBufferInfo || !callbacks_.getTexture ||
        !callbacks_.getTextureInfo || !callbacks_.getTextureLayout ||
        !callbacks_.setTextureLayout) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanCopyService::Init: missing required callback",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto VulkanCopyService::ValidateReady(const char* operation) const -> Result<void> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, DeviceLostMessage(operation),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsFrameInProgress()) {
        std::string message = operation;
        message += ": blocking copy/readback is not allowed while a frame is in progress";
        return Result<void>::Err(ErrorCode::InvalidData, std::move(message),
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto VulkanCopyService::EnsureTransientResources() -> Result<void> {
    if (transientCommandPool_ != VK_NULL_HANDLE && transientFence_ != VK_NULL_HANDLE) {
        return Result<void>::Ok();
    }
    DestroyTransientResources();

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = graphicsQueueFamily_;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    VkResult result = vkCreateCommandPool(device_, &poolInfo, nullptr, &transientCommandPool_);
    if (result != VK_SUCCESS) {
        transientCommandPool_ = VK_NULL_HANDLE;
        RecordVkFailure("vkCreateCommandPool", result);
        return Result<void>::Err(MakeVkError("vkCreateCommandPool", result));
    }

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    result = vkCreateFence(device_, &fenceInfo, nullptr, &transientFence_);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkCreateFence", result);
        DestroyTransientResources();
        return Result<void>::Err(MakeVkError("vkCreateFence", result));
    }

    return Result<void>::Ok();
}

void VulkanCopyService::DestroyTransientResources() noexcept {
    if (transientFence_ != VK_NULL_HANDLE) {
        vkDestroyFence(device_, transientFence_, nullptr);
        transientFence_ = VK_NULL_HANDLE;
    }
    if (transientCommandPool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device_, transientCommandPool_, nullptr);
        transientCommandPool_ = VK_NULL_HANDLE;
    }
}

auto VulkanCopyService::AllocateTransientCommandBuffer(const char* operation)
    -> Result<VkCommandBuffer> {
    auto transientResult = EnsureTransientResources();
    if (transientResult.IsErr()) {
        return Result<VkCommandBuffer>::Err(std::move(transientResult).TakeError());
    }

    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = transientCommandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    const VkResult result = vkAllocateCommandBuffers(device_, &allocInfo, &cmdBuf);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkAllocateCommandBuffers", result);
        const auto label = VulkanCallLabel("vkAllocateCommandBuffers", operation);
        return Result<VkCommandBuffer>::Err(MakeVkError(label.c_str(), result));
    }
    return Result<VkCommandBuffer>::Ok(cmdBuf);
}

void VulkanCopyService::FreeTransientCommandBuffer(VkCommandBuffer& commandBuffer) noexcept {
    if (commandBuffer != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(device_, transientCommandPool_, 1, &commandBuffer);
        commandBuffer = VK_NULL_HANDLE;
    }
}

auto VulkanCopyService::SubmitAndWait(VkCommandBuffer commandBuffer, const char* operation)
    -> Result<void> {
    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = commandBuffer;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo;

    VkResult result = vkResetFences(device_, 1, &transientFence_);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkResetFences", result);
        const auto label = VulkanCallLabel("vkResetFences", operation);
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }

    result = vkQueueSubmit2(graphicsQueue_, 1, &submitInfo2, transientFence_);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkQueueSubmit2", result);
        const auto label = VulkanCallLabel("vkQueueSubmit2", operation);
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }

    result = vkWaitForFences(device_, 1, &transientFence_, VK_TRUE, UINT64_MAX);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkWaitForFences", result);
        const auto label = VulkanCallLabel("vkWaitForFences", operation);
        return Result<void>::Err(MakeVkError(label.c_str(), result));
    }
    return Result<void>::Ok();
}

void VulkanCopyService::RecordVkFailure(const char* operation, VkResult result) const {
    callbacks_.recordVkFailure(operation, result);
}

auto VulkanCopyService::IsDeviceLost() const noexcept -> bool {
    return callbacks_.isDeviceLost();
}

auto VulkanCopyService::DeviceLostMessage(const char* operation) const -> std::string {
    return callbacks_.deviceLostMessage(operation);
}

auto VulkanCopyService::IsFrameInProgress() const noexcept -> bool {
    return callbacks_.isFrameInProgress();
}

} // namespace duct::rhi::vulkan
