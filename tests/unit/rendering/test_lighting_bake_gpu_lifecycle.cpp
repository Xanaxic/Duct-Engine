#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_runtime/irradiance_bake_gpu_volume.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

namespace {
// Commands are recorded, not shader-emulated. These tests control the RHI completion boundary;
// numerical shader/output correctness remains in the native lighting-bake integration tests.
class LightingGpuCompletion : public ::testing::Test {
  protected:
    duct::tests::rendering::MockDevice device;
    std::optional<duct::gpu_runtime::Runtime> gpu;
    std::optional<duct::shader::Library> library;
    duct::rhi::GpuRetirementToken rollback;
    duct::rhi::TextureHandle captureSource;
    std::size_t expectedFrameWaits = 0;
    duct::rhi::FrameResourceContext frame{.frameSlot = 0, .framesInFlight = 3, .frameSerial = 1};
    void SetUp() override {
        auto created = duct::gpu_runtime::Runtime::Create({.device = &device});
        ASSERT_TRUE(created.IsOk());
        gpu.emplace(std::move(created).Unwrap());
        auto loaded = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        ASSERT_TRUE(loaded.IsOk());
        library.emplace(std::move(loaded).Unwrap());
        auto image = gpu->CreateTexture({.width = 4,
                                         .height = 4,
                                         .format = duct::rhi::Format::R16G16B16A16_SFloat,
                                         .usage = duct::rhi::TextureUsage::Sampled |
                                                  duct::rhi::TextureUsage::TransferSrc |
                                                  duct::rhi::TextureUsage::TransferDst});
        ASSERT_TRUE(image.IsOk());
        captureSource = image.Unwrap();
        const std::array<std::byte, 128> zero{};
        auto upload = gpu->UploadTexture2D({.dst = captureSource,
                                            .width = 4,
                                            .height = 4,
                                            .format = duct::rhi::Format::R16G16B16A16_SFloat,
                                            .data = zero});
        ASSERT_TRUE(upload.IsOk());
        ASSERT_TRUE(gpu->ConsumeUpload(upload.Unwrap()).IsOk());
        auto proof = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                          "lighting completion rollback");
        ASSERT_TRUE(proof.IsOk());
        rollback = proof.Unwrap();
    }
    void TearDown() override {
        auto proof = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                          "lighting fixture shutdown");
        ASSERT_TRUE(proof.IsOk());
        ASSERT_TRUE(gpu->RetireTexture(captureSource, proof.Unwrap()).IsOk());
        gpu->CollectRetired();
        EXPECT_FALSE(gpu->CaptureLeakReport().HasLeaks());
        EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
        EXPECT_EQ(gpu->CaptureLedgerSnapshot().readbackQueueInFlightBytes, 0U);
        EXPECT_EQ(device.GetWaitIdleCount(), 0U);
        EXPECT_EQ(device.GetWaitForFrameCompletionCount(), expectedFrameWaits);
    }
    auto Package(const char* id) -> duct::Result<duct::shader::Package> {
        return library->FindVariantStage({.shader = {id}, .entryPoint = {"main"}},
                                         duct::shader::Stage::Compute, duct::rhi::Backend::Vulkan);
    }
    auto Token(std::uint64_t progress) -> duct::rhi::GpuRetirementToken {
        const auto value = duct::rhi::GpuProgressValue{rollback.progress.value + progress};
        if (value.value > device.GetLastSubmittedGpuProgress().value)
            device.MarkSubmittedGpuProgressForTest(value);
        return {.queue = duct::rhi::GpuQueueClass::Graphics,
                .progress = value,
                .frameSerial = frame.frameSerial};
    }
    auto Record(duct::frame_graph::Graph& graph) -> duct::Result<void> {
        auto compiled = graph.Compile();
        if (compiled.IsErr())
            ADD_FAILURE() << duct::FormatError(compiled.GetError());
        DUCT_TRY(std::move(compiled));
        duct::tests::rendering::MockCommandList commands;
        auto executed = graph.Execute(device, commands, {});
        if (executed.IsErr())
            ADD_FAILURE() << duct::FormatError(executed.GetError());
        return executed;
    }
    auto AppendFaces(duct::render_runtime::LightingBakeGpuProcessor& processor,
                     duct::frame_graph::Graph& graph, std::size_t cube, std::uint32_t begin = 0,
                     std::uint32_t end = 6) -> duct::Result<void> {
        using namespace duct;
        const auto source = graph.GetBuilder().ImportTexture(
            "Captured face", captureSource,
            {.width = 4,
             .height = 4,
             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc |
                      rhi::TextureUsage::TransferDst,
             .format = rhi::Format::R16G16B16A16_SFloat,
             .initialState = rhi::ResourceState::ShaderRead,
             .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
             .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
             .outputKind = frame_graph::FrameOutputKind::Offscreen,
             .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
        for (auto face = begin; face < end; ++face)
            DUCT_TRY(processor.AppendFace(graph, frame, cube, face, source));
        return Result<void>::Ok();
    }
    auto ReadbackBuffer(duct::frame_graph::Graph& graph) -> duct::rhi::BufferHandle {
        for (const auto& resource : graph.GetBuilder().GetResourceDeclarations())
            if (resource.buffer.IsValid() &&
                resource.bufferDesc.memoryUsage == duct::rhi::MemoryUsage::GpuToCpu)
                return resource.buffer;
        ADD_FAILURE() << "No readback buffer in the actual owner graph";
        return {};
    }
    auto Seed() -> duct::resource::IrradianceVolumeResourceDesc {
        return duct::tests::MakeUniformIrradianceVolume(
            {1, 2}, duct::resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2).Unwrap());
    }
    auto ReflectionMetadata() -> duct::resource::ReflectionProbeResourceDesc {
        duct::resource::ReflectionProbeResourceDesc desc;
        desc.probeId = {3, 4};
        desc.boxMin = {-1, -1, -1};
        desc.boxMax = {1, 1, 1};
        desc.blendDistance = .25F;
        return desc;
    }
};

TEST_F(LightingGpuCompletion, ThreeUnretiredBatchesKeepTheirOwnStatisticsAndReuseOnlyRetiredSlot) {
    using namespace duct;
    auto package = Package("render_runtime.lighting_bake");
    ASSERT_TRUE(package.IsOk());
    auto created = render_runtime::LightingBakeGpuProcessor::Create(
        *gpu, package.Unwrap(), 4, 1, render_runtime::LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto processor = std::move(created).Unwrap();
    std::array<rhi::BufferHandle, 4> buffers{};
    std::uint64_t progressBase = 0;
    const auto recordBatch = [&](std::size_t cube) -> Result<void> {
        frame.frameSerial = progressBase + cube + 1;
        frame.frameSlot = static_cast<std::uint32_t>((frame.frameSerial - 1) % 3);
        frame_graph::Graph graph;
        DUCT_TRY(AppendFaces(*processor, graph, cube));
        DUCT_TRY(processor->AppendProcess(
            graph, frame, rollback,
            {.operation = render_runtime::LightingBakeGpuOperation::Relocation,
             .cube = cube,
             .probe = static_cast<std::uint32_t>(10 + cube)}));
        DUCT_TRY(processor->AppendReadback(graph));
        DUCT_TRY(Record(graph));
        buffers[cube] = ReadbackBuffer(graph);
        // Deliberately distinct completed GPU statistics, supplied at the mocked RHI boundary.
        const std::array<float, 8> statistics{
            float(cube) / 8, float(cube + 1), float(cube + 2), 0, 0, 0, 0, 0};
        DUCT_TRY(device.WriteBuffer(buffers[cube], 0, std::as_bytes(std::span{statistics})));
        return processor->FinishFrame(Token(progressBase + cube + 1));
    };
    for (std::size_t cube = 0; cube < 3; ++cube)
        ASSERT_TRUE(recordBatch(cube).IsOk());
    EXPECT_NE(buffers[0], buffers[1]);
    EXPECT_NE(buffers[1], buffers[2]);
    EXPECT_FALSE(processor->ReadyForBatch());
    auto pending = processor->Poll();
    ASSERT_TRUE(pending.IsOk());
    EXPECT_TRUE(pending.Unwrap().empty());
    EXPECT_EQ(device.GetReadBufferCount(), 0U);
    frame_graph::Graph blocked;
    auto fourth =
        processor->AppendProcess(blocked, frame, rollback,
                                 {.operation = render_runtime::LightingBakeGpuOperation::Relocation,
                                  .cube = 3,
                                  .probe = 13});
    ASSERT_TRUE(fourth.IsErr());
    EXPECT_EQ(fourth.GetError().Code(), ErrorCode::InvalidState);
    device.MarkCompletedGpuProgressForTest(Token(1).progress);
    auto first = processor->Poll();
    ASSERT_TRUE(first.IsOk());
    ASSERT_EQ(first.Unwrap().size(), 1U);
    EXPECT_EQ(first.Unwrap()[0].probe, 10U);
    EXPECT_FLOAT_EQ(first.Unwrap()[0].visibility.nearestFront, 1);
    ASSERT_TRUE(recordBatch(3).IsOk());
    EXPECT_EQ(buffers[3], buffers[0]);
    EXPECT_EQ(device.GetReadBufferCount(), 1U);
    device.MarkCompletedGpuProgressForTest(Token(4).progress);
    auto rest = processor->Poll();
    ASSERT_TRUE(rest.IsOk());
    ASSERT_EQ(rest.Unwrap().size(), 3U);
    std::sort(rest.Unwrap().begin(), rest.Unwrap().end(),
              [](const auto& a, const auto& b) { return a.probe < b.probe; });
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(rest.Unwrap()[i].probe, 11U + i);
        EXPECT_FLOAT_EQ(rest.Unwrap()[i].visibility.nearestFront, float(i + 2));
    }
    EXPECT_TRUE(processor->IsComplete());
    progressBase = 4;
    for (std::size_t cube = 0; cube < 3; ++cube)
        ASSERT_TRUE(recordBatch(cube).IsOk());
    processor->Cancel();
    ASSERT_TRUE(processor->Poll().IsOk());
    EXPECT_FALSE(processor->IsComplete());
    EXPECT_EQ(device.GetReadBufferCount(), 4U);
    device.MarkCompletedGpuProgressForTest(Token(7).progress);
    ASSERT_TRUE(processor->Poll().IsOk());
    EXPECT_TRUE(processor->IsComplete());
    EXPECT_EQ(device.GetReadBufferCount(), 4U); // Cancellation consumes without a native read.
    ASSERT_TRUE(processor->Restart().IsOk());

    frame.frameSerial = 8;
    frame.frameSlot = 1;
    frame_graph::Graph partial;
    ASSERT_TRUE(AppendFaces(*processor, partial, 0, 0, 1).IsOk());
    ASSERT_TRUE(Record(partial).IsOk());
    ASSERT_TRUE(processor->FinishFrame(Token(8)).IsOk());
    frame.frameSerial = 9;
    frame.frameSlot = 2;
    frame_graph::Graph aborted;
    ASSERT_TRUE(AppendFaces(*processor, aborted, 0, 1, 2).IsOk());
    ASSERT_TRUE(processor->FinishFrame(std::nullopt).IsOk());
    EXPECT_FALSE(processor->IsComplete()); // The first face's real progress is still retained.
    frame.frameSerial = 10;
    frame.frameSlot = 0;
    frame_graph::Graph retry;
    ASSERT_TRUE(AppendFaces(*processor, retry, 0, 1, 6).IsOk());
    ASSERT_TRUE(
        processor
            ->AppendProcess(retry, frame, rollback,
                            {.operation = render_runtime::LightingBakeGpuOperation::Relocation,
                             .cube = 0,
                             .probe = 77})
            .IsOk());
    ASSERT_TRUE(processor->AppendReadback(retry).IsOk());
    ASSERT_TRUE(Record(retry).IsOk()); // Last face, processing and statistics in one graph.
    ASSERT_TRUE(processor->FinishFrame(Token(9)).IsOk());
    auto waiting = processor->Poll();
    ASSERT_TRUE(waiting.IsOk());
    EXPECT_TRUE(waiting.Unwrap().empty());
    device.MarkCompletedGpuProgressForTest(Token(9).progress);
    auto retried = processor->Poll();
    ASSERT_TRUE(retried.IsOk());
    ASSERT_EQ(retried.Unwrap().size(), 1U);
    EXPECT_EQ(retried.Unwrap()[0].probe, 77U);
    EXPECT_TRUE(processor->IsComplete());
    ASSERT_TRUE(processor->Shutdown().IsOk());
}

TEST_F(LightingGpuCompletion, ProcessorNativeReadFailureAllowsCancelPollRestartAndShutdown) {
    using namespace duct;
    auto package = Package("render_runtime.lighting_bake");
    ASSERT_TRUE(package.IsOk());
    auto created = render_runtime::LightingBakeGpuProcessor::Create(
        *gpu, package.Unwrap(), 4, 1, render_runtime::LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(created.IsOk());
    auto processor = std::move(created).Unwrap();
    frame_graph::Graph graph;
    ASSERT_TRUE(AppendFaces(*processor, graph, 0).IsOk());
    ASSERT_TRUE(
        processor
            ->AppendProcess(graph, frame, rollback,
                            {.operation = render_runtime::LightingBakeGpuOperation::Relocation,
                             .cube = 0,
                             .probe = 91})
            .IsOk());
    ASSERT_TRUE(processor->AppendReadback(graph).IsOk());
    ASSERT_TRUE(Record(graph).IsOk());
    ASSERT_TRUE(processor->FinishFrame(Token(1)).IsOk());
    device.MarkCompletedGpuProgressForTest(Token(1).progress);
    device.SetFailNextReadBuffer(true);
    auto failed = processor->Poll();
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_EQ(failed.GetError().Message(), "mock: read buffer failure");
    EXPECT_FALSE(device.IsDeviceLost());
    processor->Cancel();
    ASSERT_TRUE(processor->Poll().IsOk());
    EXPECT_TRUE(processor->IsComplete());
    ASSERT_TRUE(processor->Restart().IsOk());
    EXPECT_TRUE(processor->ReadyForBatch());
    ASSERT_TRUE(processor->Shutdown().IsOk());
}

TEST_F(LightingGpuCompletion,
       VolumeReadAndDataValidationFailuresConsumeAndRetireBeforePropagation) {
    using namespace duct;
    std::uint64_t iteration = 0;
    for (bool nativeFailure : {true, false}) {
        frame.frameSerial = ++iteration;
        frame.frameSlot = static_cast<std::uint32_t>(iteration - 1);
        auto created = render_runtime::IrradianceBakeGpuVolume::Create(*gpu, Seed());
        ASSERT_TRUE(created.IsOk());
        auto volume = std::move(created).Unwrap();
        volume->RequestExport();
        frame_graph::Graph graph;
        ASSERT_TRUE(volume->AppendExport(graph, frame, rollback).IsOk());
        const auto buffer = ReadbackBuffer(graph);
        ASSERT_TRUE(Record(graph).IsOk());
        if (!nativeFailure) {
            // The native read succeeds but the exported E atlas contains a NaN half.
            const std::array invalid{std::byte{0}, std::byte{0x7e}};
            ASSERT_TRUE(device.WriteBuffer(buffer, 0, invalid).IsOk());
        }
        ASSERT_TRUE(volume->FinishFrame(frame, Token(iteration)).IsOk());
        device.MarkCompletedGpuProgressForTest(Token(iteration).progress);
        device.SetFailNextReadBuffer(nativeFailure);
        auto failed = volume->Poll();
        ASSERT_TRUE(failed.IsErr());
        EXPECT_EQ(failed.GetError().Code(),
                  nativeFailure ? ErrorCode::BackendFailure : ErrorCode::InvalidData);
        volume->Cancel();
        ASSERT_TRUE(volume->Poll().IsOk());
        ASSERT_TRUE(volume->Shutdown().IsOk());
        gpu->CollectRetired();
        EXPECT_TRUE(device.GetBufferDestroyed(buffer.index));
        EXPECT_TRUE(gpu->CaptureLeakReport().readbackTickets.empty());
    }
}

TEST_F(LightingGpuCompletion, ReflectionImagesAndEncoderCloseNativeReadFailures) {
    using namespace duct;
    const std::array metadata{ReflectionMetadata()};
    auto created = render_runtime::ReflectionBakeGpuImages::Create(*gpu, metadata, 4, 1);
    ASSERT_TRUE(created.IsOk());
    auto images = std::move(created).Unwrap();
    ASSERT_TRUE(images->RequestExport(0).IsOk());
    frame_graph::Graph graph;
    ASSERT_TRUE(images->AppendExport(graph, frame, rollback).IsOk());
    ASSERT_TRUE(Record(graph).IsOk());
    ASSERT_TRUE(images->FinishFrame(frame, Token(1)).IsOk());
    device.MarkCompletedGpuProgressForTest(Token(1).progress);
    device.SetFailNextReadBuffer(true);
    auto failed = images->Poll();
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::BackendFailure);
    images->Cancel();
    ASSERT_TRUE(images->Poll().IsOk());
    ASSERT_TRUE(images->Shutdown().IsOk());
    auto package = Package("render_runtime.reflection_cube_encode");
    ASSERT_TRUE(package.IsOk());
    auto encoding = render_runtime::ReflectionCubeEncoder::Create(*gpu, package.Unwrap());
    ASSERT_TRUE(encoding.IsOk());
    auto encoder = std::move(encoding).Unwrap();
    auto encodingImages = render_runtime::ReflectionBakeGpuImages::Create(*gpu, metadata, 4, 1);
    ASSERT_TRUE(encodingImages.IsOk());
    auto sourceImages = std::move(encodingImages).Unwrap();
    const auto sources = sourceImages->Sources(0);
    ASSERT_TRUE(encoder->StartGpu(sources).IsOk());
    frame.frameSerial = 2;
    frame.frameSlot = 1;
    frame_graph::Graph encodingGraph;
    ASSERT_TRUE(encoder->AppendCommands(encodingGraph, frame, rollback).IsOk());
    ASSERT_TRUE(Record(encodingGraph).IsOk());
    ASSERT_TRUE(encoder->FinishFrame(Token(2)).IsOk());
    device.MarkCompletedGpuProgressForTest(Token(2).progress);
    device.SetFailNextReadBuffer(true);
    failed = encoder->Poll();
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::BackendFailure);
    encoder->Cancel();
    ASSERT_TRUE(encoder->Poll().IsOk());
    EXPECT_TRUE(encoder->IsRetired());
    ASSERT_TRUE(encoder->StartGpu(sources).IsOk());
    encoder->Cancel();
    ASSERT_TRUE(encoder->Poll().IsOk());
    ASSERT_TRUE(encoder->Shutdown().IsOk());
    ASSERT_TRUE(sourceImages->Shutdown().IsOk());
}

TEST_F(LightingGpuCompletion, PartialCubeAbortRetainsSubmittedFrameForShutdownWait) {
    using namespace duct;
    auto package = Package("render_runtime.lighting_bake");
    ASSERT_TRUE(package.IsOk());
    auto created = render_runtime::LightingBakeGpuProcessor::Create(
        *gpu, package.Unwrap(), 4, 1, render_runtime::LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(created.IsOk());
    auto processor = std::move(created).Unwrap();
    frame.frameSerial = 8;
    frame.frameSlot = 1;
    const auto submittedFrame = frame;
    frame_graph::Graph partial;
    ASSERT_TRUE(AppendFaces(*processor, partial, 0, 0, 1).IsOk());
    ASSERT_TRUE(Record(partial).IsOk());
    ASSERT_TRUE(processor->FinishFrame(Token(1)).IsOk());
    frame.frameSerial = 9;
    frame.frameSlot = 2;
    frame_graph::Graph aborted;
    ASSERT_TRUE(AppendFaces(*processor, aborted, 0, 1, 2).IsOk());
    ASSERT_TRUE(processor->FinishFrame(std::nullopt).IsOk());
    processor->Cancel();
    device.SetFailNextWaitForFrameCompletion(true);
    ++expectedFrameWaits;
    auto waited = processor->Shutdown();
    ASSERT_TRUE(waited.IsErr());
    EXPECT_EQ(device.GetLastWaitForFrameCompletionContext().frameSerial,
              submittedFrame.frameSerial);
    EXPECT_EQ(device.GetLastWaitForFrameCompletionContext().frameSlot, submittedFrame.frameSlot);
    // A failed wait keeps resources owned. Recovery uses the original submitted progress.
    device.MarkCompletedGpuProgressForTest(Token(1).progress);
    ASSERT_TRUE(processor->Shutdown().IsOk());
}

TEST_F(LightingGpuCompletion, CloneSourcesSurviveAbortAndSubmitButRetireAfterTheCopyCompletes) {
    using namespace duct;
    auto created = render_runtime::IrradianceBakeGpuVolume::Create(*gpu, Seed());
    ASSERT_TRUE(created.IsOk());
    auto current = std::move(created).Unwrap();
    gpu->CollectRetired();
    const auto liveResources = gpu->CaptureLedgerSnapshot().committedRhiResourceMirrorCount;
    for (std::uint64_t round = 1; round <= 3; ++round) {
        SCOPED_TRACE(round);
        std::weak_ptr previous = current;
        auto cloned = render_runtime::IrradianceBakeGpuVolume::Clone(current);
        ASSERT_TRUE(cloned.IsOk());
        auto next = std::move(cloned).Unwrap();
        current.reset();
        EXPECT_FALSE(previous.expired());
        frame.frameSerial = round;
        frame.frameSlot = static_cast<std::uint32_t>(round - 1);
        {
            frame_graph::Graph aborted;
            ASSERT_TRUE(next->AppendPrepare(aborted).IsOk());
            ASSERT_TRUE(next->FinishFrame(frame, std::nullopt).IsOk());
        }
        ASSERT_TRUE(next->Poll().IsOk());
        EXPECT_FALSE(previous.expired()); // The retry still needs the source.
        frame_graph::Graph graph;
        ASSERT_TRUE(next->AppendPrepare(graph).IsOk());
        ASSERT_TRUE(Record(graph).IsOk());
        const auto submitted = Token(round);
        ASSERT_TRUE(next->FinishFrame(frame, submitted).IsOk());
        if (round == 3)
            next->Cancel(); // Submitted cancellation must not release the source too soon.
        ASSERT_TRUE(next->Poll().IsOk());
        EXPECT_FALSE(previous.expired());
        device.MarkCompletedGpuProgressForTest(submitted.progress);
        ASSERT_TRUE(next->Poll().IsOk());
        EXPECT_TRUE(previous.expired());
        gpu->CollectRetired();
        EXPECT_EQ(gpu->CaptureLedgerSnapshot().committedRhiResourceMirrorCount, liveResources);
        current = std::move(next);
    }
    ASSERT_TRUE(current->Shutdown().IsOk());
}

TEST_F(LightingGpuCompletion, RetainedCompletePreviewDropsCopyHistoryButKeepsBorrowedGeometry) {
    using namespace duct;
    auto initialized = render_runtime::IrradianceBakeGpuVolume::Create(*gpu, Seed());
    ASSERT_TRUE(initialized.IsOk());
    auto seed = std::move(initialized).Unwrap();
    std::weak_ptr seedLifetime = seed;
    const auto geometry = seed->View().images[1].texture;
    auto cloned = render_runtime::IrradianceBakeGpuVolume::Clone(seed);
    ASSERT_TRUE(cloned.IsOk());
    auto preview = std::move(cloned).Unwrap();
    frame_graph::Graph first;
    ASSERT_TRUE(preview->AppendPrepare(first).IsOk());
    ASSERT_TRUE(Record(first).IsOk());
    ASSERT_TRUE(preview->FinishFrame(frame, Token(1)).IsOk());
    seed.reset();
    auto borrowed = render_runtime::IrradianceBakeGpuVolume::Create(*gpu, Seed(), preview);
    ASSERT_TRUE(borrowed.IsOk());
    auto work = std::move(borrowed).Unwrap();
    EXPECT_NE(work->View().images[1].texture, geometry); // This borrows the preview, not its seed.
    EXPECT_EQ(work->View().images[1].texture, preview->View().images[1].texture);
    frame.frameSerial = 2;
    frame.frameSlot = 1;
    frame_graph::Graph second;
    ASSERT_TRUE(work->AppendPrepare(second).IsOk());
    ASSERT_TRUE(Record(second).IsOk());
    ASSERT_TRUE(work->FinishFrame(frame, Token(2)).IsOk());
    std::weak_ptr previewLifetime = preview;
    device.MarkCompletedGpuProgressForTest(Token(2).progress);
    ASSERT_TRUE(work->Poll().IsOk());
    EXPECT_TRUE(seedLifetime.expired()); // Recursively release the completed copy ancestors.
    preview.reset();
    EXPECT_FALSE(previewLifetime.expired()); // Its geometry image is still borrowed.
    frame.frameSerial = 3;
    frame.frameSlot = 2;
    work->MarkUsed(frame, Token(3));
    device.MarkCompletedGpuProgressForTest(Token(3).progress);
    ASSERT_TRUE(work->Shutdown().IsOk());
    EXPECT_TRUE(previewLifetime.expired());
}
} // namespace
