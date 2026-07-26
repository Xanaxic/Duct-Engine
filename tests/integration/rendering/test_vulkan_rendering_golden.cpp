// Integration test: minimal rendering golden smoke through the public FrameGraph / RHI contract.
//
// Goal: prove that a rendering result is machine-readable end-to-end, with
// NO window screenshot and NO private VkImage/VkBuffer access.
//
// Pipeline (all public API):
//   1. Create an offscreen color texture (ColorAttachment | TransferSrc).
//   2. Render a deterministic clear-to-color into it via FrameGraph: BeginRendering targets the
//      texture (RenderingAttachmentTargetKind::Texture), LoadOp::Clear writes the whole attachment,
//      finalState = CopySrc so the texture ends in a transfer-readable layout. No shader/draw is
//      needed — a clear is the most deterministic output (no shader variables, spec §7 "从最简单的
//      能锁住‘渲染结果可由机器读取’的输出开始").
//   3. CopyTextureToBuffer copies a small centered region into a GpuToCpu readback buffer.
//   4. ReadBuffer reads the pixels back to CPU.
//   5. Compare byte-for-byte against the expected clear color.
//
// Determinism / oracle: the clear channels are exact k/255 multiples, so the UNORM quantization
// (round(clampedFloat * 255)) lands on an integer with no half-LSB rounding boundary — the readback
// bytes are exact across GPU vendors, so this uses exact byte comparison rather than a threshold.
// No magic numbers: the region stride/size is computed as width * bytesPerPixel (D6
// tightly-packed), and the expected bytes are named constexpr constants.
//
// Environment absence (no present-capable adapter / device / window) skips cleanly. A render or
// readback path that exists but produces wrong bytes is an engine failure, not a skip.

#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/presentation_clear_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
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

// Offscreen render target geometry. R8G8B8A8_UNorm: 4 bytes per pixel.
constexpr std::uint32_t kTextureWidth = 64;
constexpr std::uint32_t kTextureHeight = 64;
constexpr std::size_t kBytesPerPixel = 4; // R8G8B8A8_UNorm

// Centered readback region. A clear fills the whole attachment uniformly, so any region has the
// same color; reading a small centered block exercises the region offset path (spec §7 "readback
// 小区域像素 (按 D6 tightly-packed 取像素偏移)") without depending on full-frame size.
constexpr std::uint32_t kRegionWidth = 4;
constexpr std::uint32_t kRegionHeight = 4;
constexpr std::uint32_t kRegionOffsetX = (kTextureWidth - kRegionWidth) / 2;
constexpr std::uint32_t kRegionOffsetY = (kTextureHeight - kRegionHeight) / 2;

// D6: tightly-packed row layout — stride is width * bytesPerPixel with no row padding, computed
// explicitly (no magic numbers).
constexpr std::size_t kReadbackRowStride = static_cast<std::size_t>(kRegionWidth) * kBytesPerPixel;
constexpr std::size_t kReadbackBytes = kReadbackRowStride * kRegionHeight;

// Deterministic clear color. Each channel is an exact k/255 multiple so the float→UNORM
// quantization is unambiguous (k/255 * 255 == k, no rounding boundary) and the readback bytes are
// exact across vendors.
constexpr std::uint8_t kExpectedR = 64;
constexpr std::uint8_t kExpectedG = 128;
constexpr std::uint8_t kExpectedB = 192;
constexpr std::uint8_t kExpectedA = 255;

constexpr float kClearR = static_cast<float>(kExpectedR) / 255.0F;
constexpr float kClearG = static_cast<float>(kExpectedG) / 255.0F;
constexpr float kClearB = static_cast<float>(kExpectedB) / 255.0F;
constexpr float kClearA = static_cast<float>(kExpectedA) / 255.0F;

} // namespace

TEST(VulkanRenderingGoldenIntegration, ClearToColorReadbackMatchesExactBytes) {
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("vulkan-clear-readback-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();

    LogScope logScope;
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetError().Message();
    logScope.active = true;

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Vulkan Rendering Golden";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        GTEST_SKIP() << "Platform initialization failed.";
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Vulkan Rendering Golden Test";
    windowDesc.width = 320;
    windowDesc.height = 240;
    windowDesc.resizable = false;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        GTEST_SKIP() << "Window creation failed.";
    }
    auto window = std::move(windowResult).Unwrap();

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
        auto presentResult = duct::rhi::AdapterSupportsPresentation(adapter, window);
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

    auto deviceResult = duct::rhi::CreateRHIDevice(config, selectedAdapterResult.Unwrap(), window);
    ASSERT_TRUE(deviceResult.IsOk()) << deviceResult.GetError().Message();
    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);
    const auto primaryTarget = created.primaryPresentationTarget;
    ASSERT_EQ(device->GetBackend(), duct::rhi::Backend::Vulkan);

    constexpr duct::rhi::Format kColorFormat = duct::rhi::Format::R8G8B8A8_UNorm;

    // Offscreen color target: ColorAttachment so the frame graph can render into it, TransferSrc so
    // CopyTextureToBuffer can read it back. No Sampled needed — we never sample it.
    duct::rhi::TextureDesc texDesc{};
    texDesc.width = kTextureWidth;
    texDesc.height = kTextureHeight;
    texDesc.depth = 1;
    texDesc.mipLevels = 1;
    texDesc.arrayLayers = 1;
    texDesc.format = kColorFormat;
    texDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    texDesc.usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::TransferSrc;
    texDesc.samples = 1;
    texDesc.debugName = "golden_offscreen_color";

    auto textureResult = device->CreateTexture(texDesc);
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    const duct::rhi::TextureHandle offscreen = textureResult.Unwrap();

    // Readback buffer: GpuToCpu + TransferDst, sized to the tightly-packed region (D6).
    duct::rhi::BufferDesc readbackDesc{};
    readbackDesc.size = kReadbackBytes;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    readbackDesc.debugName = "golden_readback_dst";

    auto readbackBufferResult = device->CreateBuffer(readbackDesc);
    ASSERT_TRUE(readbackBufferResult.IsOk()) << readbackBufferResult.GetError().Message();
    const duct::rhi::BufferHandle readbackBuffer = readbackBufferResult.Unwrap();

    // ── Render the deterministic clear into the offscreen texture via the public FrameGraph ──
    //
    // The presentation batch acquires the primary target; SubmitAndPresent is the only public way
    // to submit the
    // frame command buffer, and it is what applies the offscreen texture's pending final layout
    // (CopySrc) into the device's layout tracking so CopyTextureToBuffer can snapshot it. The test
    // still records a tiny target clear-to-present pass below because SubmitAndPresent presents
    // the acquired image and Vulkan requires it to be in PRESENT layout. We never read the
    // presentation target.
    auto beginFrameResult = duct::tests::rendering::BeginPresentationFrame(*device, primaryTarget);
    if (beginFrameResult.IsErr()) {
        PrintResultError("BeginPresentationFrame", beginFrameResult);
        device->DestroyBuffer(readbackBuffer);
        device->DestroyTexture(offscreen);
        GTEST_SKIP() << "Presentation acquire failed (no presentable surface).";
    }
    auto active = std::move(beginFrameResult).Unwrap();
    ASSERT_EQ(active.acquired.size(), 1U);
    const auto acquired = active.acquired.front();

    auto cmdListResult = device->BeginCommandList();
    ASSERT_TRUE(cmdListResult.IsOk()) << cmdListResult.GetError().Message();
    auto* cmdList = cmdListResult.Unwrap();

    auto recBegin = cmdList->Begin();
    ASSERT_TRUE(recBegin.IsOk()) << recBegin.GetError().Message();

    duct::frame_graph::FrameGraph graph;
    auto passResult = graph.GetBuilder().BeginPass(
        "golden_clear", duct::frame_graph::PassType::Graphics,
        [&](duct::frame_graph::ExecuteContext& ctx) -> duct::Result<void> {
            duct::rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind =
                duct::rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = offscreen;
            renderingInfo.colorAttachment.format = kColorFormat;
            renderingInfo.colorAttachment.clearColor = {kClearR, kClearG, kClearB, kClearA};
            renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
            // End in a transfer-readable layout so the subsequent CopyTextureToBuffer can snapshot
            // and restore it (spec D5) without a hardcoded transition.
            renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::CopySrc;
            renderingInfo.renderWidth = kTextureWidth;
            renderingInfo.renderHeight = kTextureHeight;

            // Clear-only pass: BeginRendering performs the LoadOp::Clear across the whole
            // attachment, then EndRendering. No pipeline/draw is required for a deterministic
            // clear. Per the rendering-scope cleanup invariant, once BeginRendering succeeds every
            // error path must EndRendering before propagating — there is no intermediate step here,
            // so the single EndRendering on the success path is the only scope close needed.
            auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
            if (renderBegin.IsErr()) {
                return renderBegin;
            }
            return ctx.commandList.EndRendering();
        });
    ASSERT_TRUE(passResult.IsOk()) << passResult.GetError().Message();

    auto compileResult = graph.Compile();
    ASSERT_TRUE(compileResult.IsOk()) << compileResult.GetError().Message();

    auto executeResult = graph.Execute(*device, *cmdList, {});
    ASSERT_TRUE(executeResult.IsOk()) << executeResult.GetError().Message();

    duct::rhi::RenderingInfo presentInfo;
    presentInfo.colorAttachment.target.kind =
        duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
    presentInfo.colorAttachment.target.presentationTarget = acquired.target;
    presentInfo.colorAttachment.format = acquired.info.colorFormat;
    presentInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
    presentInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
    presentInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
    presentInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
    presentInfo.renderWidth = acquired.info.width;
    presentInfo.renderHeight = acquired.info.height;

    auto presentBegin = cmdList->BeginRendering(presentInfo);
    ASSERT_TRUE(presentBegin.IsOk()) << presentBegin.GetError().Message();
    auto presentEnd = cmdList->EndRendering();
    ASSERT_TRUE(presentEnd.IsOk()) << presentEnd.GetError().Message();

    auto recEnd = cmdList->End();
    ASSERT_TRUE(recEnd.IsOk()) << recEnd.GetError().Message();

    auto submitResult = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
        device->SubmitAndPresent(std::move(active.batch), *cmdList));
    ASSERT_TRUE(submitResult.IsOk()) << submitResult.GetError().Message();

    // Ensure the render submit has fully completed before the synchronous readback copy.
    device->WaitIdle();

    // ── Copy the centered region back and read it out (D6 tightly-packed) ──
    duct::rhi::BufferTextureCopyRegion readbackRegion{};
    readbackRegion.bufferOffset = 0;
    readbackRegion.bufferRowLength = 0;   // tightly packed
    readbackRegion.bufferImageHeight = 0; // tightly packed
    readbackRegion.subresource.mipLevel = 0;
    readbackRegion.subresource.arrayLayer = 0;
    readbackRegion.offsetX = kRegionOffsetX;
    readbackRegion.offsetY = kRegionOffsetY;
    readbackRegion.offsetZ = 0;
    readbackRegion.width = kRegionWidth;
    readbackRegion.height = kRegionHeight;
    readbackRegion.depth = 1;

    auto captureStarted = evidence.MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();

    auto copyToBufferResult =
        device->CopyTextureToBuffer(offscreen, readbackBuffer, readbackRegion);
    ASSERT_TRUE(copyToBufferResult.IsOk()) << copyToBufferResult.GetError().Message();

    std::vector<std::byte> readbackPixels(kReadbackBytes, std::byte{0});
    auto readResult = device->ReadBuffer(readbackBuffer, 0, std::span<std::byte>(readbackPixels));
    ASSERT_TRUE(readResult.IsOk()) << readResult.GetError().Message();

    // Build the expected tightly-packed region: every pixel is the clear color.
    std::array<std::uint8_t, kBytesPerPixel> expectedPixel{kExpectedR, kExpectedG, kExpectedB,
                                                           kExpectedA};
    std::vector<std::byte> expectedPixels(kReadbackBytes, std::byte{0});
    for (std::size_t i = 0; i < expectedPixels.size(); ++i) {
        expectedPixels[i] = std::byte{expectedPixel[i % kBytesPerPixel]};
    }

    std::vector<std::byte> diffPixels(kReadbackBytes, std::byte{0});
    for (std::size_t offset = 0; offset < readbackPixels.size(); offset += kBytesPerPixel) {
        for (std::size_t channel = 0; channel < kBytesPerPixel; ++channel) {
            const auto actual = std::to_integer<int>(readbackPixels[offset + channel]);
            const auto expected = std::to_integer<int>(expectedPixels[offset + channel]);
            diffPixels[offset + channel] =
                std::byte{static_cast<std::uint8_t>(std::abs(actual - expected))};
        }
        diffPixels[offset + 3U] = std::byte{0xFF};
    }

    auto actualEvidence =
        evidence.WriteRgba8Ppm("actual/clear.ppm", kRegionWidth, kRegionHeight, readbackPixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();
    auto expectedEvidence =
        evidence.WriteRgba8Ppm("expected/clear.ppm", kRegionWidth, kRegionHeight, expectedPixels);
    ASSERT_TRUE(expectedEvidence.IsOk()) << expectedEvidence.GetError().Message();
    auto diffEvidence =
        evidence.WriteRgba8Ppm("diff/clear.ppm", kRegionWidth, kRegionHeight, diffPixels);
    ASSERT_TRUE(diffEvidence.IsOk()) << diffEvidence.GetError().Message();
    const std::string comparisonMetadata = "{\n"
                                           "  \"schemaVersion\": 1,\n"
                                           "  \"comparison\": \"exact-rgba8\",\n"
                                           "  \"width\": " +
                                           std::to_string(kRegionWidth) +
                                           ",\n"
                                           "  \"height\": " +
                                           std::to_string(kRegionHeight) +
                                           ",\n"
                                           "  \"sourceOffsetX\": " +
                                           std::to_string(kRegionOffsetX) +
                                           ",\n"
                                           "  \"sourceOffsetY\": " +
                                           std::to_string(kRegionOffsetY) +
                                           ",\n"
                                           "  \"expectedRgba\": [64, 128, 192, 255]\n"
                                           "}\n";
    auto comparisonEvidence = evidence.WriteText("metadata/comparison.json", comparisonMetadata);
    ASSERT_TRUE(comparisonEvidence.IsOk()) << comparisonEvidence.GetError().Message();
    auto adapterEvidence = evidence.WriteAdapterMetadata(selectedAdapterResult.Unwrap());
    ASSERT_TRUE(adapterEvidence.IsOk()) << adapterEvidence.GetError().Message();
    auto evidenceReady = evidence.MarkEvidenceReady();
    ASSERT_TRUE(evidenceReady.IsOk()) << evidenceReady.GetError().Message();

    // Exact byte comparison — the chosen clear channels quantize unambiguously to these bytes.
    EXPECT_EQ(readbackPixels, expectedPixels);

    device->WaitIdle();
    device->DestroyBuffer(readbackBuffer);
    device->DestroyTexture(offscreen);
    auto evidenceCompleted = evidence.MarkCompleted();
    EXPECT_TRUE(evidenceCompleted.IsOk()) << evidenceCompleted.GetError().Message();
}
