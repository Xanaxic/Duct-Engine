#include "engine/core/error/error_code.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#include <gtest/gtest.h>

#ifdef CreateWindow
#undef CreateWindow
#endif

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

template <typename ResultT> void PrintResultError(const char* operation, const ResultT& result) {
    std::printf("[ERROR] %s failed: %.*s\n", operation,
                static_cast<int>(result.GetError().Message().size()),
                result.GetError().Message().data());
}

struct LiveD3D12Device {
    duct::platform::Platform platform;
    duct::platform::Window window;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    std::unique_ptr<duct::rhi::RHIDevice> device;
    duct::rhi::PresentationTargetHandle primaryPresentationTarget{};
};

[[nodiscard]] auto CreateLiveD3D12Device() -> duct::Result<LiveD3D12Device> {
    auto platformResult = duct::platform::Platform::Create(
        duct::platform::PlatformInitDesc{.appName = "Duct D3D12 FrameGraph Barrier Test"});
    if (platformResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(platformResult).TakeError());
    }
    auto platform = std::move(platformResult).Unwrap();

    auto windowResult = platform.CreateWindow(duct::platform::WindowDesc{
        .title = "Duct D3D12 FrameGraph Barrier Test",
        .width = 64,
        .height = 64,
        .vsync = duct::platform::VsyncMode::Off,
        .resizable = false,
        .highDpi = false,
        .surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly,
    });
    if (windowResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(windowResult).TakeError());
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig config{};
    config.preferredBackend = duct::rhi::Backend::D3D12;
    config.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
    config.enableDebugLabels = true;
    config.maxFramesInFlight = 1;

    auto deviceResult = duct::rhi::CreateRHIDevice(config, window);
    if (deviceResult.IsErr()) {
        return duct::Result<LiveD3D12Device>::Err(std::move(deviceResult).TakeError());
    }

    auto created = std::move(deviceResult).Unwrap();
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    validationDiagnostics.Arm(*created.device, duct::rhi::Backend::D3D12);
    return duct::Result<LiveD3D12Device>::Ok(LiveD3D12Device{
        .platform = std::move(platform),
        .window = std::move(window),
        .validationDiagnostics = std::move(validationDiagnostics),
        .device = std::move(created.device),
        .primaryPresentationTarget = created.primaryPresentationTarget,
    });
}

[[nodiscard]] auto MakeTextureDesc() -> duct::rhi::TextureDesc {
    return duct::rhi::TextureDesc{
        .width = 32,
        .height = 32,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .dimension = duct::rhi::TextureDimension::Texture2D,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .samples = 1,
        .debugName = "frame_graph_d3d12_color",
    };
}

[[nodiscard]] auto MakeBufferDesc() -> duct::rhi::BufferDesc {
    return duct::rhi::BufferDesc{
        .size = 4096,
        .usage = duct::rhi::BufferUsage::Storage | duct::rhi::BufferUsage::Uniform,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "frame_graph_d3d12_buffer",
    };
}

[[nodiscard]] auto MakeFrameGraphTextureDesc() -> duct::frame_graph::FrameGraphTextureDesc {
    return duct::frame_graph::FrameGraphTextureDesc{
        .width = 32,
        .height = 32,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "frame_graph_d3d12_color",
        .importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner,
        .lifetime = duct::frame_graph::FrameResourceLifetime::HistoryPersistent,
    };
}

[[nodiscard]] auto MakeFrameGraphBufferDesc() -> duct::frame_graph::FrameGraphBufferDesc {
    return duct::frame_graph::FrameGraphBufferDesc{
        .sizeBytes = 4096,
        .usage = duct::rhi::BufferUsage::Storage | duct::rhi::BufferUsage::Uniform,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "frame_graph_d3d12_buffer",
        .importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner,
        .lifetime = duct::frame_graph::FrameResourceLifetime::HistoryPersistent,
    };
}

[[nodiscard]] auto InitializedCommonHistory() -> duct::frame_graph::HistoryResourceDesc {
    return duct::frame_graph::HistoryResourceDesc{
        .initialized = true,
        .initialState = duct::frame_graph::FrameResourceState::Common,
        .lastProducedFrameSerial = 1,
        .lastProducedExtentSerial = 1,
    };
}

} // namespace

TEST(D3D12FrameGraphBarriers, ExecutesTextureAndBufferBarriersThroughFrameGraph) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    auto texture = device.CreateTexture(MakeTextureDesc());
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    auto buffer = device.CreateBuffer(MakeBufferDesc());
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();

    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    const auto importedTexture =
        builder.ImportHistoryTexture("FrameGraphD3D12Color", texture.Unwrap(),
                                     MakeFrameGraphTextureDesc(), InitializedCommonHistory());
    const auto importedBuffer =
        builder.ImportHistoryBuffer("FrameGraphD3D12Buffer", buffer.Unwrap(),
                                    MakeFrameGraphBufferDesc(), InitializedCommonHistory());

    bool texturePassExecuted = false;
    bool bufferPassExecuted = false;
    ASSERT_TRUE(builder
                    .BeginPass("write_color", duct::frame_graph::PassType::Graphics,
                               [&texturePassExecuted](duct::frame_graph::ExecuteContext&) {
                                   texturePassExecuted = true;
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(importedTexture, duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_buffer", duct::frame_graph::PassType::Graphics,
                               [&bufferPassExecuted](duct::frame_graph::ExecuteContext&) {
                                   bufferPassExecuted = true;
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(importedBuffer, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::FragmentShader,
                           duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    const auto compile = graph.Compile();
    ASSERT_TRUE(compile.IsOk()) << compile.GetError().Message();
    const auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    bool hasTextureBarrier = false;
    bool hasBufferBarrier = false;
    for (const duct::frame_graph::FrameGraphBarrier& barrier : plan.Unwrap().get().barriers) {
        hasTextureBarrier =
            hasTextureBarrier ||
            (barrier.resource == importedTexture &&
             barrier.srcState == duct::frame_graph::FrameResourceState::Common &&
             barrier.dstState == duct::frame_graph::FrameResourceState::ColorAttachment);
        hasBufferBarrier = hasBufferBarrier ||
                           (barrier.resource == importedBuffer &&
                            barrier.srcState == duct::frame_graph::FrameResourceState::Common &&
                            barrier.dstState == duct::frame_graph::FrameResourceState::ShaderWrite);
    }
    EXPECT_TRUE(hasTextureBarrier);
    EXPECT_TRUE(hasBufferBarrier);

    auto begin =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto active = std::move(begin).Unwrap();
    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    duct::rhi::RHICommandList* cmd = commandList.Unwrap();
    ASSERT_NE(cmd, nullptr);
    ASSERT_TRUE(cmd->Begin().IsOk());

    auto execute = graph.Execute(device, *cmd, {});
    ASSERT_TRUE(execute.IsOk()) << execute.GetError().Message();
    EXPECT_TRUE(texturePassExecuted);
    EXPECT_TRUE(bufferPassExecuted);
    ASSERT_TRUE(cmd->End().IsOk());
    auto submit = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
        device.SubmitAndPresent(std::move(active.batch), *cmd));
    ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();
    device.WaitIdle();

    device.DestroyBuffer(buffer.Unwrap());
    device.DestroyTexture(texture.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(D3D12FrameGraphBarriers, AccelerationStructureBarrierFailsBeforeCommonFallback) {
    auto setup = CreateLiveD3D12Device();
    if (setup.IsErr()) {
        PrintResultError("CreateLiveD3D12Device", setup);
        GTEST_SKIP() << setup.GetError().Message();
    }
    LiveD3D12Device live = std::move(setup).Unwrap();
    auto& device = *live.device;
    ASSERT_EQ(device.GetBackend(), duct::rhi::Backend::D3D12);

    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    const auto accel =
        builder.CreateAccelerationStructure({.sizeBytes = 8192, .debugName = "TLAS"}).Unwrap();
    const auto scratch =
        builder.CreateScratchBuffer({.sizeBytes = 4096, .debugName = "TLAS_scratch"}).Unwrap();

    ASSERT_TRUE(
        builder
            .BeginPass("build_tlas", duct::frame_graph::PassType::Compute,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(builder.BuildAccelerationStructure(accel, scratch).IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());

    auto begin =
        duct::tests::rendering::BeginPresentationFrame(device, live.primaryPresentationTarget);
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto active = std::move(begin).Unwrap();
    auto commandList = device.BeginCommandList();
    ASSERT_TRUE(commandList.IsOk()) << commandList.GetError().Message();
    duct::rhi::RHICommandList* cmd = commandList.Unwrap();
    ASSERT_NE(cmd, nullptr);
    ASSERT_TRUE(cmd->Begin().IsOk());

    auto execute = graph.Execute(device, *cmd, {});
    ASSERT_TRUE(execute.IsErr());
    EXPECT_EQ(execute.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string_view(execute.GetError().Message())
                  .find("physical acceleration-structure handle"),
              std::string_view::npos);
    EXPECT_EQ(std::string_view(execute.GetError().Message()).find("Common"),
              std::string_view::npos);
    EXPECT_NE(graph.GetLastDebugDump().text.find("physical acceleration-structure handle"),
              std::string::npos);

    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}
