#include "engine/core/error/result.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <type_traits>
#include <vector>

namespace {

using duct::tests::rendering::MockDevice;

// ---------------------------------------------------------------------------
// UploadRequest — default construction
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, UploadRequestDefaults) {
    const duct::gpu::UploadRequest req;
    EXPECT_TRUE(!req.dst.IsValid());
    EXPECT_TRUE(req.dstOffset == 0);
    EXPECT_TRUE(req.data.empty());
}

// ---------------------------------------------------------------------------
// UploadRequest — populated fields
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, UploadRequestPopulated) {
    const std::byte payload[]{std::byte{0x01}, std::byte{0x02}, std::byte{0x03}};

    duct::rhi::BufferHandle handle(7, 1);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = 256;
    req.data = {payload, 3};

    EXPECT_TRUE(req.dst.IsValid());
    EXPECT_TRUE(req.dst.index == 7);
    EXPECT_TRUE(req.dst.generation == 1);
    EXPECT_TRUE(req.dstOffset == 256);
    EXPECT_TRUE(req.data.size() == 3);
    EXPECT_TRUE(req.data[0] == std::byte{0x01});
}

// ---------------------------------------------------------------------------
// UploadRequest — zero-length data span
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, UploadRequestEmptyData) {
    duct::rhi::BufferHandle handle(1, 0);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.data = {};

    EXPECT_TRUE(req.dst.IsValid());
    EXPECT_TRUE(req.data.empty());
}

// ---------------------------------------------------------------------------
// UploadRequest — large offset (no overflow)
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, UploadRequestLargeOffset) {
    const std::byte payload[]{std::byte{0xFF}};

    duct::rhi::BufferHandle handle(10, 2);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = 1024;
    req.data = {payload, 1};

    EXPECT_TRUE(req.dst.IsValid());
    EXPECT_TRUE(req.dstOffset == 1024);
    EXPECT_TRUE(req.data.size() == 1);
}

// ---------------------------------------------------------------------------
// UploadRequest — overflow detection
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, UploadRequestOverflow) {
    // offset + size wraps around — this is the validation the bridge checks
    const std::byte payload[]{std::byte{0x00}};

    duct::rhi::BufferHandle handle(1, 0);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = std::uint64_t(-1); // max uint64
    req.data = {payload, 1};           // offset + 1 overflows

    // The request struct itself doesn't validate — that's the bridge's job.
    // Verify the overflow condition is detectable:
    const bool overflows = (req.dstOffset + req.data.size() < req.dstOffset);
    EXPECT_TRUE(overflows);
}

// ---------------------------------------------------------------------------
// GPUResourceBridge — cannot create without a real device
// (We test the type system and error paths only, no GPU needed.)
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, GPUResourceBridgeMoveSemantics) {
    // Verify that GPUResourceBridge is move-constructible and
    // move-assignable (required by the unique_ptr factory pattern).
    static_assert(std::is_move_constructible_v<duct::gpu::GPUResourceBridge>,
                  "GPUResourceBridge must be move-constructible");
    static_assert(std::is_move_assignable_v<duct::gpu::GPUResourceBridge>,
                  "GPUResourceBridge must be move-assignable");

    // Verify non-copyable
    static_assert(!std::is_copy_constructible_v<duct::gpu::GPUResourceBridge>,
                  "GPUResourceBridge must not be copy-constructible");
    static_assert(!std::is_copy_assignable_v<duct::gpu::GPUResourceBridge>,
                  "GPUResourceBridge must not be copy-assignable");
}

// ---------------------------------------------------------------------------
// UploadRequest — span from vector
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, UploadRequestFromVector) {
    std::vector<std::byte> buffer(64, std::byte{0xAB});

    duct::rhi::BufferHandle handle(3, 1);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = 0;
    req.data = {buffer.data(), buffer.size()};

    EXPECT_TRUE(req.dst.IsValid());
    EXPECT_TRUE(req.data.size() == 64);
    EXPECT_TRUE(req.data[0] == std::byte{0xAB});
    EXPECT_TRUE(req.data[63] == std::byte{0xAB});
}

// ---------------------------------------------------------------------------
// UploadRequest — span from struct (simulating vertex data)
// ---------------------------------------------------------------------------

struct Vec3 {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};

TEST(GpuBridgeTypes, UploadRequestFromStructArray) {
    alignas(Vec3) const std::byte data[sizeof(Vec3) * 3]{};

    duct::rhi::BufferHandle handle(5, 0);
    duct::gpu::UploadRequest req;
    req.dst = handle;
    req.dstOffset = 0;
    req.data = {data, sizeof(data)};

    EXPECT_TRUE(req.data.size() == sizeof(Vec3) * 3);
    EXPECT_TRUE(req.data.size() == 36); // 3 * 12 bytes
}

// ---------------------------------------------------------------------------
// BufferHandle interaction — invalid handle rejected by bridge
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, InvalidHandleRejected) {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridgeResult.IsOk());

    duct::rhi::BufferHandle invalid;
    duct::gpu::UploadRequest req;
    req.dst = invalid;
    req.data = {reinterpret_cast<const std::byte*>("test"), 4};

    auto result = bridgeResult.Unwrap()->UploadBuffer(req);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(GpuBridgeTypes, UploadBufferOverflowRejected) {
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridgeResult.IsOk());

    const std::byte payload[]{std::byte{0x00}};
    duct::gpu::UploadRequest req;
    req.dst = duct::rhi::BufferHandle(1, 0);
    req.dstOffset = std::uint64_t(-1);
    req.data = {payload, 1};

    auto result = bridgeResult.Unwrap()->UploadBuffer(req);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(GpuBridgeTypes, UploadBufferRejectedByMockDevice) {
    // A valid upload request with a handle from the mock device should still fail
    // because the mock device returns errors for all resource operations.
    MockDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridgeResult.IsOk());

    const std::byte payload[]{std::byte{0x01}, std::byte{0x02}};
    duct::gpu::UploadRequest req;
    req.dst = duct::rhi::BufferHandle(1, 0);
    req.data = {payload, 2};

    auto result = bridgeResult.Unwrap()->UploadBuffer(req);
    // Mock device returns InvalidData from GetBufferInfo, which the bridge propagates.
    EXPECT_TRUE(result.IsErr());
}

// ---------------------------------------------------------------------------
// MemoryUsage enum — host-visible types
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, MemoryUsageEnum) {
    using duct::rhi::MemoryUsage;

    // Verify enum values exist and are distinct
    EXPECT_TRUE(MemoryUsage::GpuOnly != MemoryUsage::CpuToGpu);
    EXPECT_TRUE(MemoryUsage::GpuOnly != MemoryUsage::GpuToCpu);
    EXPECT_TRUE(MemoryUsage::CpuToGpu != MemoryUsage::GpuToCpu);

    // Verify the underlying type is uint8_t (compact)
    static_assert(std::is_same_v<std::underlying_type_t<MemoryUsage>, std::uint8_t>,
                  "MemoryUsage underlying type must be uint8_t");
}

// ---------------------------------------------------------------------------
// BufferDesc — CpuToGpu buffer description
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, BufferDescCpuToGpu) {
    duct::rhi::BufferDesc desc;
    desc.size = 1024;
    desc.usage = duct::rhi::BufferUsage::Vertex;
    desc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    desc.debugName = "test_vertex_buffer";

    EXPECT_TRUE(desc.size == 1024);
    EXPECT_TRUE(desc.memoryUsage == duct::rhi::MemoryUsage::CpuToGpu);
    EXPECT_TRUE(duct::rhi::HasAnyFlag(desc.usage, duct::rhi::BufferUsage::Vertex));

    // Validate should pass
    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

// ---------------------------------------------------------------------------
// BufferDesc — GpuOnly buffer description
// ---------------------------------------------------------------------------

TEST(GpuBridgeTypes, BufferDescGpuOnly) {
    duct::rhi::BufferDesc desc;
    desc.size = 2048;
    desc.usage = duct::rhi::BufferUsage::Storage;
    desc.memoryUsage = duct::rhi::MemoryUsage::GpuOnly;

    EXPECT_TRUE(desc.memoryUsage == duct::rhi::MemoryUsage::GpuOnly);

    auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

} // namespace
