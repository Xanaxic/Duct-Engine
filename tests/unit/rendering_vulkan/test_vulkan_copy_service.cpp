#include "engine/rendering/vulkan/vk_buffer.h"
#include "engine/rendering/vulkan/vk_copy_service.h"
#include "engine/rendering/vulkan/vk_texture.h"

#include <array>
#include <cstddef>
#include <functional>
#include <gtest/gtest.h>
#include <string>
#include <string_view>

namespace {

using duct::ErrorCode;
using duct::Result;
using duct::rhi::BlockingBufferCopy;
using duct::rhi::BlockingCopyCommand;
using duct::rhi::BufferHandle;
using duct::rhi::BufferInfo;
using duct::rhi::BufferTextureCopyRegion;
using duct::rhi::TextureHandle;
using duct::rhi::TextureInfo;
using duct::rhi::vulkan::Buffer;
using duct::rhi::vulkan::CopyService;
using duct::rhi::vulkan::CopyServiceCallbacks;
using duct::rhi::vulkan::CopyServiceInitInfo;
using duct::rhi::vulkan::Texture;

struct CopyServiceProbe {
    bool frameInProgress = true;
    bool resourceLookupCalled = false;
    bool markedIdle = false;
};

[[nodiscard]] auto FakeDevice() noexcept -> VkDevice {
    return reinterpret_cast<VkDevice>(1);
}

[[nodiscard]] auto FakeQueue() noexcept -> VkQueue {
    return reinterpret_cast<VkQueue>(1);
}

[[nodiscard]] auto MakeCallbacks(CopyServiceProbe& probe) -> CopyServiceCallbacks {
    return CopyServiceCallbacks{
        .isDeviceLost = []() -> bool { return false; },
        .deviceLostMessage = [](const char* operation) -> std::string {
            std::string message = operation;
            message += ": device lost";
            return message;
        },
        .recordVkFailure = [](const char*, VkResult) {},
        .isFrameInProgress = [&probe]() -> bool { return probe.frameInProgress; },
        .markDeviceIdleAfterExternalWait = [&probe]() { probe.markedIdle = true; },
        .getBuffer = [&probe](BufferHandle) -> Result<std::reference_wrapper<Buffer>> {
            probe.resourceLookupCalled = true;
            static Buffer buffer;
            return Result<std::reference_wrapper<Buffer>>::Ok(std::ref(buffer));
        },
        .getBufferInfo = [&probe](BufferHandle) -> Result<BufferInfo> {
            probe.resourceLookupCalled = true;
            return Result<BufferInfo>::Err(ErrorCode::InvalidData, "unexpected buffer lookup",
                                           duct::ErrorSubsystem::Rendering);
        },
        .getTexture = [&probe](TextureHandle) -> Result<std::reference_wrapper<Texture>> {
            probe.resourceLookupCalled = true;
            static Texture texture;
            return Result<std::reference_wrapper<Texture>>::Ok(std::ref(texture));
        },
        .getTextureInfo = [&probe](TextureHandle) -> Result<TextureInfo> {
            probe.resourceLookupCalled = true;
            return Result<TextureInfo>::Err(ErrorCode::InvalidData, "unexpected texture lookup",
                                            duct::ErrorSubsystem::Rendering);
        },
        .getTextureLayout = [&probe](TextureHandle) -> Result<VkImageLayout> {
            probe.resourceLookupCalled = true;
            return Result<VkImageLayout>::Err(ErrorCode::InvalidData, "unexpected layout lookup",
                                              duct::ErrorSubsystem::Rendering);
        },
        .setTextureLayout = [&probe](TextureHandle,
                                     VkImageLayout) { probe.resourceLookupCalled = true; },
    };
}

void InitActiveFrameService(CopyService& service, CopyServiceProbe& probe) {
    auto init = service.Init(CopyServiceInitInfo{
        .device = FakeDevice(),
        .graphicsQueue = FakeQueue(),
        .graphicsQueueFamily = 0,
        .callbacks = MakeCallbacks(probe),
    });
    EXPECT_TRUE(init.IsOk()) << init.GetError().Message();
}

void ExpectActiveFrameError(const Result<void>& result) {
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_TRUE(std::string_view(result.GetError().Message()).find("frame is in progress") !=
                std::string_view::npos);
}

} // namespace

TEST(VulkanCopyService, CopyBufferRejectsActiveFrameBeforeResourceLookup) {
    CopyServiceProbe probe;
    CopyService service;
    InitActiveFrameService(service, probe);

    auto result = service.CopyBuffer(BufferHandle{1, 1}, BufferHandle{2, 1}, 0, 0, 16);

    ExpectActiveFrameError(result);
    EXPECT_FALSE(probe.resourceLookupCalled);
    EXPECT_FALSE(probe.markedIdle);
}

TEST(VulkanCopyService, CopyBufferToTextureRejectsActiveFrameBeforeResourceLookup) {
    CopyServiceProbe probe;
    CopyService service;
    InitActiveFrameService(service, probe);

    auto result = service.CopyBufferToTexture(BufferHandle{1, 1}, TextureHandle{2, 1}, {});

    ExpectActiveFrameError(result);
    EXPECT_FALSE(probe.resourceLookupCalled);
    EXPECT_FALSE(probe.markedIdle);
}

TEST(VulkanCopyService, ReadBufferRejectsActiveFrameBeforeResourceLookup) {
    CopyServiceProbe probe;
    CopyService service;
    InitActiveFrameService(service, probe);
    std::array<std::byte, 4> bytes{};

    auto result = service.ReadBuffer(BufferHandle{1, 1}, 0, bytes);

    ExpectActiveFrameError(result);
    EXPECT_FALSE(probe.resourceLookupCalled);
    EXPECT_FALSE(probe.markedIdle);
}

TEST(VulkanCopyService, CopyTextureToBufferRejectsActiveFrameBeforeResourceLookup) {
    CopyServiceProbe probe;
    CopyService service;
    InitActiveFrameService(service, probe);

    auto result = service.CopyTextureToBuffer(TextureHandle{1, 1}, BufferHandle{2, 1}, {});

    ExpectActiveFrameError(result);
    EXPECT_FALSE(probe.resourceLookupCalled);
    EXPECT_FALSE(probe.markedIdle);
}

TEST(VulkanCopyService, BlockingCopyBatchRejectsActiveFrameBeforeResourceLookup) {
    CopyServiceProbe probe;
    CopyService service;
    InitActiveFrameService(service, probe);
    const std::array<BlockingCopyCommand, 1> commands{
        BlockingBufferCopy{
            .src = BufferHandle{1, 1},
            .dst = BufferHandle{2, 1},
            .size = 16,
        },
    };

    auto result = service.ExecuteBlockingCopyBatch(commands);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_TRUE(std::string_view(result.GetError().Message()).find("frame is in progress") !=
                std::string_view::npos);
    EXPECT_FALSE(probe.resourceLookupCalled);
    EXPECT_FALSE(probe.markedIdle);
}
