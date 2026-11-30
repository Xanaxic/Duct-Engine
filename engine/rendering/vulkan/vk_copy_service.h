#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_copy.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>

namespace duct::rhi::vulkan {

class Buffer;
class Texture;

struct CopyServiceCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<void(const char*, VkResult)> recordVkFailure;
    std::function<bool()> isFrameInProgress;
    std::function<void()> markDeviceIdleAfterExternalWait;
    std::function<Result<std::reference_wrapper<Buffer>>(BufferHandle)> getBuffer;
    std::function<Result<BufferInfo>(BufferHandle)> getBufferInfo;
    std::function<Result<std::reference_wrapper<Texture>>(TextureHandle)> getTexture;
    std::function<Result<TextureInfo>(TextureHandle)> getTextureInfo;
    std::function<Result<VkImageLayout>(TextureHandle)> getTextureLayout;
    std::function<void(TextureHandle, VkImageLayout)> setTextureLayout;
};

struct CopyServiceInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily = 0;
    CopyServiceCallbacks callbacks;
};

class CopyService {
  public:
    CopyService() noexcept = default;
    ~CopyService();

    CopyService(const CopyService&) = delete;
    auto operator=(const CopyService&) -> CopyService& = delete;
    CopyService(CopyService&& other) noexcept = delete;
    auto operator=(CopyService&& other) noexcept -> CopyService& = delete;

    [[nodiscard]] auto Init(CopyServiceInitInfo info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                                  std::uint64_t dstOffset, std::uint64_t size) -> Result<void>;
    [[nodiscard]] auto CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                           const BufferTextureCopyRegion& region) -> Result<void>;
    [[nodiscard]] auto ExecuteBlockingCopyBatch(std::span<const BlockingCopyCommand> commands)
        -> Result<BlockingCopyBatchCompletion>;
    [[nodiscard]] auto ReadBuffer(BufferHandle handle, std::uint64_t offset,
                                  std::span<std::byte> dst) -> Result<void>;
    [[nodiscard]] auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                           const BufferTextureCopyRegion& region) -> Result<void>;

  private:
    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    [[nodiscard]] auto ValidateReady(const char* operation) const -> Result<void>;
    [[nodiscard]] auto EnsureTransientResources() -> Result<void>;
    void DestroyTransientResources() noexcept;
    [[nodiscard]] auto AllocateTransientCommandBuffer(const char* operation)
        -> Result<VkCommandBuffer>;
    void FreeTransientCommandBuffer(VkCommandBuffer& commandBuffer) noexcept;
    [[nodiscard]] auto SubmitAndWait(VkCommandBuffer commandBuffer, const char* operation,
                                     std::uint64_t* waitNanoseconds = nullptr) -> Result<void>;
    void RecordVkFailure(const char* operation, VkResult result) const;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    [[nodiscard]] auto IsFrameInProgress() const noexcept -> bool;

    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    VkCommandPool transientCommandPool_ = VK_NULL_HANDLE;
    VkFence transientFence_ = VK_NULL_HANDLE;
    CopyServiceCallbacks callbacks_{};
};

} // namespace duct::rhi::vulkan
