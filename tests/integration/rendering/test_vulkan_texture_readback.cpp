// Integration test: deterministic Vulkan texture readback through the public RHI contract.
// Uploads known pixels to a GPU texture, copies the texture back into a GpuToCpu readback buffer
// via CopyTextureToBuffer, reads the bytes out via ReadBuffer, and compares byte-for-byte.
//
// Coverage:
//   1. RGBA8 (R8G8B8A8_UNorm) 2D, mip 0 / layer 0           — exact bytes.
//   2. BGRA8 (B8G8R8A8_UNorm) 2D, mip 0 / layer 0           — exact bytes.
//   3. RGBA16F (R16G16B16A16_SFloat) 2D, mip 0 / layer 0    — exact bytes, raw half bit patterns.
//   4. RGBA16F cube, non-zero face + non-zero mip           — exact bytes, proves
//      BufferTextureCopyRegion::subresource.{arrayLayer,mipLevel} addressing on both upload and
//      readback.
//
// Row layout is v0 tightly-packed (see RHIDevice::CopyTextureToBuffer / spec D6): the row stride
// is computed explicitly as width * bytesPerPixel with no row padding — no magic numbers. The
// per-format bytesPerPixel are named constants at each call site.
//
// The upload path is the public CopyBufferToTexture (the same verbatim-byte upload the RGBA8 case
// established), so the source bytes are a trustworthy exact-bytes oracle. RGBA16F sources are built
// from explicit 16-bit half bit patterns and compared as raw bytes — never as approximate floats.
//
// Environment absence (no present-capable adapter / device / window) skips cleanly. A readback
// path that exists but returns wrong bytes is an engine failure, not a skip.

#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetError().Message().size()),
                result.GetError().Message().data());
}

struct LogScope {
    ~LogScope() {
        if (active) {
            (void)duct::log::Shutdown();
        }
    }

    bool active = false;
};

// Per-format bytes-per-pixel (spec §5.2). Named so the tightly-packed stride math (D6) is never a
// magic number.
constexpr std::size_t kRgba8BytesPerPixel = 4;   // R8G8B8A8/B8G8R8A8
constexpr std::size_t kRgba16fBytesPerPixel = 8; // R16G16B16A16_SFloat (4 components * 2 bytes)

// Mip extent at a given level, matching the backend's MipExtent (max(1, base >> mip)).
[[nodiscard]] std::uint32_t MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) {
    return (std::max)(1u, baseExtent >> mipLevel);
}

// Encode a 16-bit half bit pattern into two little-endian bytes appended to out.
void AppendHalfLE(std::vector<std::byte>& out, std::uint16_t halfBits) {
    out.push_back(std::byte{static_cast<unsigned char>(halfBits & 0xFFu)});
    out.push_back(std::byte{static_cast<unsigned char>((halfBits >> 8u) & 0xFFu)});
}

} // namespace

// Fixture: brings up platform/window/adapter/device once per test and exposes a byte-exact
// upload->readback helper. Environment absence skips in SetUp; engine failures are fatal.
class VulkanTextureReadbackIntegration : public ::testing::Test {
  protected:
    void SetUp() override {
        auto logResult = duct::log::Init();
        ASSERT_TRUE(logResult.IsOk()) << logResult.GetError().Message();
        logScope_.active = true;

        duct::platform::PlatformInitDesc platformDesc;
        platformDesc.appName = "Duct Test - Vulkan Texture Readback";

        auto platformResult = duct::platform::Platform::Create(platformDesc);
        if (platformResult.IsErr()) {
            PrintResultError("Platform::Create", platformResult);
            GTEST_SKIP() << "Platform initialization failed.";
        }
        platform_.emplace(std::move(platformResult).Unwrap());

        duct::platform::WindowDesc windowDesc;
        windowDesc.title = "Vulkan Texture Readback Test";
        windowDesc.width = 320;
        windowDesc.height = 240;
        windowDesc.resizable = false;

        auto windowResult = platform_->CreateWindow(windowDesc);
        if (windowResult.IsErr()) {
            PrintResultError("Platform::CreateWindow", windowResult);
            GTEST_SKIP() << "Window creation failed.";
        }
        window_.emplace(std::move(windowResult).Unwrap());

        duct::rhi::RHIConfig config;
        config.validationPolicy = duct::rhi::RHIValidationPolicy::Optional;
        config.enableDebugLabels = true;
        config.maxFramesInFlight = 2;
        config.preferredBackend = duct::rhi::Backend::Vulkan;

        auto adaptersResult = duct::rhi::EnumerateAdapters(config);
        if (adaptersResult.IsErr()) {
            PrintResultError("EnumerateAdapters(Vulkan)", adaptersResult);
            GTEST_SKIP() << "Vulkan adapter enumeration failed.";
        }

        std::vector<duct::rhi::AdapterInfo> presentCapableAdapters;
        for (const duct::rhi::AdapterInfo& adapter : adaptersResult.Unwrap()) {
            if (!adapter.supportsRequiredFeatures) {
                continue;
            }
            auto presentResult = duct::rhi::AdapterSupportsPresentation(adapter, *window_);
            ASSERT_TRUE(presentResult.IsOk()) << presentResult.GetError().Message();
            if (presentResult.Unwrap()) {
                presentCapableAdapters.push_back(adapter);
            }
        }

        if (presentCapableAdapters.empty()) {
            GTEST_SKIP() << "No present-capable Vulkan adapter found.";
        }

        auto selectedAdapterResult = duct::rhi::SelectDefaultAdapter(presentCapableAdapters);
        ASSERT_TRUE(selectedAdapterResult.IsOk()) << selectedAdapterResult.GetError().Message();

        auto deviceResult =
            duct::rhi::CreateRHIDevice(config, selectedAdapterResult.Unwrap(), *window_);
        ASSERT_TRUE(deviceResult.IsOk()) << deviceResult.GetError().Message();
        auto created = std::move(deviceResult).Unwrap();
        device_ = std::move(created.device);
        primaryPresentationTarget_ = created.primaryPresentationTarget;
        ASSERT_NE(device_, nullptr);
        ASSERT_EQ(device_->GetBackend(), duct::rhi::Backend::Vulkan);
    }

    void TearDown() override {
        if (device_) {
            device_->WaitIdle();
            device_.reset();
        }
        window_.reset();
        platform_.reset();
    }

    // Upload `sourcePixels` into (targetArrayLayer, targetMipLevel) of a freshly created texture,
    // copy that subresource back into a GpuToCpu buffer, read it out, and compare byte-for-byte.
    // The region extent is the mip extent of the target level; `sourcePixels` must already be
    // tightly packed for that extent (asserted here against width * bytesPerPixel, proving D6).
    void RunExactBytesReadback(duct::rhi::Format format, duct::rhi::TextureDimension dimension,
                               std::uint32_t baseWidth, std::uint32_t baseHeight,
                               std::uint32_t arrayLayers, std::uint32_t mipLevels,
                               std::uint32_t targetArrayLayer, std::uint32_t targetMipLevel,
                               std::size_t bytesPerPixel,
                               const std::vector<std::byte>& sourcePixels, const char* debugName) {
        ASSERT_NE(device_, nullptr);

        const std::uint32_t regionWidth = MipExtent(baseWidth, targetMipLevel);
        const std::uint32_t regionHeight = MipExtent(baseHeight, targetMipLevel);

        // D6: tightly-packed row stride and total bytes computed explicitly — no magic numbers.
        const std::size_t rowStride = static_cast<std::size_t>(regionWidth) * bytesPerPixel;
        const std::size_t imageBytes = rowStride * static_cast<std::size_t>(regionHeight);
        ASSERT_EQ(sourcePixels.size(), imageBytes)
            << "source must be tightly packed (width*bytesPerPixel*height) for " << debugName;

        // Texture: sampled + transfer src/dst so we can upload and read back.
        duct::rhi::TextureDesc texDesc{};
        texDesc.width = baseWidth;
        texDesc.height = baseHeight;
        texDesc.depth = 1;
        texDesc.mipLevels = mipLevels;
        texDesc.arrayLayers = arrayLayers;
        texDesc.format = format;
        texDesc.dimension = dimension;
        texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferSrc |
                        duct::rhi::TextureUsage::TransferDst;
        texDesc.samples = 1;
        texDesc.debugName = debugName;

        auto textureResult = device_->CreateTexture(texDesc);
        ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
        const duct::rhi::TextureHandle texture = textureResult.Unwrap();

        // Upload staging buffer: CpuToGpu + TransferSrc.
        duct::rhi::BufferDesc uploadDesc{};
        uploadDesc.size = imageBytes;
        uploadDesc.usage = duct::rhi::BufferUsage::TransferSrc;
        uploadDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
        uploadDesc.debugName = "readback_upload";

        auto uploadBufferResult = device_->CreateBuffer(uploadDesc);
        ASSERT_TRUE(uploadBufferResult.IsOk()) << uploadBufferResult.GetError().Message();
        const duct::rhi::BufferHandle uploadBuffer = uploadBufferResult.Unwrap();

        auto writeResult =
            device_->WriteBuffer(uploadBuffer, 0, std::span<const std::byte>(sourcePixels));
        ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();

        duct::rhi::BufferTextureCopyRegion uploadRegion{};
        uploadRegion.bufferOffset = 0;
        uploadRegion.bufferRowLength = 0;   // tightly packed (D6)
        uploadRegion.bufferImageHeight = 0; // tightly packed (D6)
        uploadRegion.subresource.mipLevel = targetMipLevel;
        uploadRegion.subresource.arrayLayer = targetArrayLayer;
        uploadRegion.width = regionWidth;
        uploadRegion.height = regionHeight;
        uploadRegion.depth = 1;

        auto uploadCopyResult = device_->CopyBufferToTexture(uploadBuffer, texture, uploadRegion);
        ASSERT_TRUE(uploadCopyResult.IsOk()) << uploadCopyResult.GetError().Message();

        // Readback buffer: GpuToCpu + TransferDst.
        duct::rhi::BufferDesc readbackDesc{};
        readbackDesc.size = imageBytes;
        readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
        readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
        readbackDesc.debugName = "readback_dst";

        auto readbackBufferResult = device_->CreateBuffer(readbackDesc);
        ASSERT_TRUE(readbackBufferResult.IsOk()) << readbackBufferResult.GetError().Message();
        const duct::rhi::BufferHandle readbackBuffer = readbackBufferResult.Unwrap();

        // Texture -> readback buffer from the same subresource, tightly packed (D6).
        duct::rhi::BufferTextureCopyRegion readbackRegion{};
        readbackRegion.bufferOffset = 0;
        readbackRegion.bufferRowLength = 0;   // tightly packed (D6)
        readbackRegion.bufferImageHeight = 0; // tightly packed (D6)
        readbackRegion.subresource.mipLevel = targetMipLevel;
        readbackRegion.subresource.arrayLayer = targetArrayLayer;
        readbackRegion.width = regionWidth;
        readbackRegion.height = regionHeight;
        readbackRegion.depth = 1;

        auto copyToBufferResult =
            device_->CopyTextureToBuffer(texture, readbackBuffer, readbackRegion);
        ASSERT_TRUE(copyToBufferResult.IsOk()) << copyToBufferResult.GetError().Message();

        // Read the bytes out into a CPU span and compare byte-for-byte.
        std::vector<std::byte> readbackPixels(imageBytes, std::byte{0});
        auto readResult =
            device_->ReadBuffer(readbackBuffer, 0, std::span<std::byte>(readbackPixels));
        ASSERT_TRUE(readResult.IsOk()) << readResult.GetError().Message();

        EXPECT_EQ(readbackPixels, sourcePixels)
            << "byte mismatch for " << debugName << " (layer " << targetArrayLayer << ", mip "
            << targetMipLevel << ", " << regionWidth << "x" << regionHeight << ", " << bytesPerPixel
            << " bpp)";

        device_->WaitIdle();
        device_->DestroyBuffer(readbackBuffer);
        device_->DestroyBuffer(uploadBuffer);
        device_->DestroyTexture(texture);
    }

    LogScope logScope_;
    std::optional<duct::platform::Platform> platform_;
    std::optional<duct::platform::Window> window_;
    std::unique_ptr<duct::rhi::RHIDevice> device_;
    duct::rhi::PresentationTargetHandle primaryPresentationTarget_{};
};

// Case 1: RGBA8 2D, mip 0 / layer 0, exact bytes.
TEST_F(VulkanTextureReadbackIntegration, ReadsBackDeterministicRgba8Bytes) {
    constexpr std::uint32_t kWidth = 4;
    constexpr std::uint32_t kHeight = 4;
    constexpr std::size_t kImageBytes =
        static_cast<std::size_t>(kWidth) * kRgba8BytesPerPixel * kHeight;

    std::vector<std::byte> sourcePixels(kImageBytes, std::byte{0});
    for (std::size_t i = 0; i < sourcePixels.size(); ++i) {
        sourcePixels[i] = std::byte{static_cast<unsigned char>((i * 7u + 3u) & 0xFFu)};
    }

    RunExactBytesReadback(duct::rhi::Format::R8G8B8A8_UNorm, duct::rhi::TextureDimension::Texture2D,
                          kWidth, kHeight, /*arrayLayers=*/1, /*mipLevels=*/1,
                          /*targetArrayLayer=*/0, /*targetMipLevel=*/0, kRgba8BytesPerPixel,
                          sourcePixels, "readback_rgba8");
}

// Case 2: BGRA8 2D, mip 0 / layer 0, exact bytes. This locks the readback support set to the
// same 8-bit color formats accepted by CopyBufferToTexture and the mock backend.
TEST_F(VulkanTextureReadbackIntegration, ReadsBackDeterministicBgra8Bytes) {
    constexpr std::uint32_t kWidth = 4;
    constexpr std::uint32_t kHeight = 4;
    constexpr std::size_t kImageBytes =
        static_cast<std::size_t>(kWidth) * kRgba8BytesPerPixel * kHeight;

    std::vector<std::byte> sourcePixels(kImageBytes, std::byte{0});
    for (std::size_t i = 0; i < sourcePixels.size(); ++i) {
        sourcePixels[i] = std::byte{static_cast<unsigned char>((i * 13u + 5u) & 0xFFu)};
    }

    RunExactBytesReadback(duct::rhi::Format::B8G8R8A8_UNorm, duct::rhi::TextureDimension::Texture2D,
                          kWidth, kHeight, /*arrayLayers=*/1, /*mipLevels=*/1,
                          /*targetArrayLayer=*/0, /*targetMipLevel=*/0, kRgba8BytesPerPixel,
                          sourcePixels, "readback_bgra8");
}

// Case 3: RGBA16F 2D, mip 0 / layer 0, exact bytes built from explicit half bit patterns.
TEST_F(VulkanTextureReadbackIntegration, ReadsBackDeterministicRgba16fBytes) {
    constexpr std::uint32_t kWidth = 4;
    constexpr std::uint32_t kHeight = 4;
    constexpr std::size_t kComponentsPerPixel = 4; // R, G, B, A
    constexpr std::size_t kImageBytes =
        static_cast<std::size_t>(kWidth) * kRgba16fBytesPerPixel * kHeight;

    // Deterministic 16-bit half bit patterns (NOT compared as floats — raw bytes only). Cycle a
    // table of representative IEEE-754 binary16 encodings so the byte stream is fixed and varied.
    constexpr std::uint16_t kHalfTable[] = {
        0x0000, // +0.0
        0x3C00, // +1.0
        0x4000, // +2.0
        0xC000, // -2.0
        0x3555, // ~0.333
        0x7BFF, // max normal half
        0x8000, // -0.0
        0xBC00, // -1.0
    };
    constexpr std::size_t kHalfTableCount = sizeof(kHalfTable) / sizeof(kHalfTable[0]);

    std::vector<std::byte> sourcePixels;
    sourcePixels.reserve(kImageBytes);
    const std::size_t totalComponents =
        static_cast<std::size_t>(kWidth) * kHeight * kComponentsPerPixel;
    for (std::size_t c = 0; c < totalComponents; ++c) {
        const std::uint16_t halfBits =
            static_cast<std::uint16_t>(kHalfTable[(c * 3u + 1u) % kHalfTableCount] + (c & 0x7u));
        AppendHalfLE(sourcePixels, halfBits);
    }
    ASSERT_EQ(sourcePixels.size(), kImageBytes);

    RunExactBytesReadback(duct::rhi::Format::R16G16B16A16_SFloat,
                          duct::rhi::TextureDimension::Texture2D, kWidth, kHeight,
                          /*arrayLayers=*/1, /*mipLevels=*/1, /*targetArrayLayer=*/0,
                          /*targetMipLevel=*/0, kRgba16fBytesPerPixel, sourcePixels,
                          "readback_rgba16f");
}

// Case 4: RGBA16F cube, non-zero face + non-zero mip, exact bytes. Proves
// BufferTextureCopyRegion::subresource.{arrayLayer,mipLevel} addressing on upload and readback.
TEST_F(VulkanTextureReadbackIntegration, ReadsBackDeterministicCubeFaceMipBytes) {
    constexpr std::uint32_t kCubeExtent = 4; // 4x4 base => mips 0(4),1(2),2(1)
    constexpr std::uint32_t kCubeMipLevels = 3;
    constexpr std::uint32_t kCubeArrayLayers = 6;
    constexpr std::uint32_t kTargetFace = 3; // non-zero face
    constexpr std::uint32_t kTargetMip = 1;  // non-zero mip => 2x2 region
    constexpr std::size_t kComponentsPerPixel = 4;

    const std::uint32_t mipExtent = MipExtent(kCubeExtent, kTargetMip); // 2
    const std::size_t imageBytes =
        static_cast<std::size_t>(mipExtent) * kRgba16fBytesPerPixel * mipExtent;

    // Deterministic half bit patterns, seeded with face/mip so a wrong subresource is detectable.
    std::vector<std::byte> sourcePixels;
    sourcePixels.reserve(imageBytes);
    const std::size_t totalComponents =
        static_cast<std::size_t>(mipExtent) * mipExtent * kComponentsPerPixel;
    for (std::size_t c = 0; c < totalComponents; ++c) {
        const std::uint16_t halfBits = static_cast<std::uint16_t>(0x3C00u + (kTargetFace << 8u) +
                                                                  (kTargetMip << 4u) + (c & 0xFu));
        AppendHalfLE(sourcePixels, halfBits);
    }
    ASSERT_EQ(sourcePixels.size(), imageBytes);

    RunExactBytesReadback(duct::rhi::Format::R16G16B16A16_SFloat,
                          duct::rhi::TextureDimension::TextureCube, kCubeExtent, kCubeExtent,
                          kCubeArrayLayers, kCubeMipLevels, kTargetFace, kTargetMip,
                          kRgba16fBytesPerPixel, sourcePixels, "readback_cube_face_mip");
}
