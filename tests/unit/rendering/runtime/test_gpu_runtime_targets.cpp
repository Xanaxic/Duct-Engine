#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_residency/render_residency_state.h"
#include "engine/rendering/rhi/rhi_copy.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <future>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

using duct::gpu_runtime::AllocationDesc;
using duct::gpu_runtime::AllocationResourceKind;
using duct::gpu_runtime::AllocationStrategy;
using duct::gpu_runtime::AllocationUsage;
using duct::gpu_runtime::BindGroupDesc;
using duct::gpu_runtime::BindlessResourceKind;
using duct::gpu_runtime::BindlessSlotDesc;
using duct::gpu_runtime::BindlessTableCapacities;
using duct::gpu_runtime::BufferUploadRequest;
using duct::gpu_runtime::CreateDesc;
using duct::gpu_runtime::DescriptorKind;
using duct::gpu_runtime::DescriptorPoolCapacities;
using duct::gpu_runtime::DescriptorScope;
using duct::gpu_runtime::DescriptorSlotDesc;
using duct::gpu_runtime::QueueOwnershipTransfer;
using duct::gpu_runtime::ReadbackDesc;
using duct::gpu_runtime::ResourceSubrange;
using duct::gpu_runtime::Runtime;
using duct::gpu_runtime::SetupDiagnostic;
using duct::gpu_runtime::SetupFeature;
using duct::gpu_runtime::TextureUploadLayoutDesc;
using duct::gpu_runtime::TextureUploadRequest;
using duct::gpu_runtime::TicketState;
using duct::gpu_runtime::UploadBatch;
using duct::gpu_runtime::UploadBatchState;
using duct::gpu_runtime::UploadDesc;
using duct::gpu_runtime::UploadPath;
using duct::gpu_runtime::UploadResourceKind;
using duct::gpu_runtime::UploadTicket;
using duct::gpu_runtime::UploadVisibilityProof;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::GpuMemoryHeapBudget;
using duct::rhi::GpuMemoryPressureLevel;
using duct::rhi::GpuProgressValue;
using duct::rhi::GpuQueueClass;
using duct::rhi::GpuRetirementToken;
using duct::rhi::ResourceLeakReport;
using duct::tests::rendering::MockDevice;

TEST(GpuRuntimeTargets, TransferQueueGranularityIsPerAxisAndUsesCompressionBlocks) {
    using namespace duct::rhi;
    const TextureInfo image{
        .width = 18, .height = 14, .mipLevels = 5U, .format = Format::BC7_UNorm};
    const TextureCopyRegion whole{.width = 18, .height = 14};
    const TextureCopyRegion middle{
        .destinationOffsetX = 8, .destinationOffsetY = 4, .width = 8, .height = 4};
    const TextureCopyRegion rightEdge{
        .destinationOffsetX = 16, .destinationOffsetY = 4, .width = 2, .height = 4};
    const TextureCopyRegion bottomEdge{.destinationOffsetY = 12, .width = 8, .height = 2};
    const TextureCopyRegion tail{
        .destinationSubresource = {.mipLevel = 4}, .width = 1, .height = 1};
    EXPECT_TRUE(FitsImageTransferGranularity(image, whole, {0, 0, 0}));
    EXPECT_TRUE(FitsImageTransferGranularity(image, tail, {0, 0, 0}));
    EXPECT_FALSE(FitsImageTransferGranularity(image, middle, {0, 0, 0}));
    EXPECT_FALSE(FitsImageTransferGranularity(image, rightEdge, {0, 0, 0}));
    EXPECT_TRUE(FitsImageTransferGranularity(image, middle, {2, 1, 1}));
    EXPECT_TRUE(FitsImageTransferGranularity(image, rightEdge, {2, 1, 1}));
    EXPECT_TRUE(FitsImageTransferGranularity(image, bottomEdge, {2, 1, 1}));
    EXPECT_TRUE(FitsImageTransferGranularity(image, tail, {2, 1, 1}));
    EXPECT_FALSE(FitsImageTransferGranularity(image, middle, {2, 2, 1}));
    EXPECT_FALSE(FitsImageTransferGranularity(image, bottomEdge, {2, 2, 1}));
    auto shortInterior = middle;
    shortInterior.width = 4;
    EXPECT_FALSE(FitsImageTransferGranularity(image, shortInterior, {2, 1, 1}));
}

TEST(GpuRuntimeTargets, RuntimeSkeletonCompilesAgainstRhiOnlyCreateDesc) {
    MockDevice device;
    CreateDesc desc{
        .device = &device,
        .debugName = "unit gpu runtime",
    };

    auto runtimeResult = Runtime::Create(desc);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    EXPECT_EQ(runtimeResult.Unwrap().GetDevice().GetBackend(), duct::rhi::Backend::Vulkan);
}

TEST(GpuRuntimeTargets, RenderResidencySkeletonExposesTypedRuntimeState) {
    duct::render::ResidencyMetrics metrics;
    EXPECT_EQ(metrics.current.meshCount, 0u);
    EXPECT_EQ(
        std::string_view(duct::render_residency::ToString(duct::render_residency::State::Missing)),
        std::string_view("Missing"));
}

TEST(GpuRuntimeContracts, AllocationHandlesAreGenerationSafeAndLedgerSeparatesMirrorBytes) {
    MockDevice device;
    device.SetBufferDeviceAddressSupport(true);
    device.SetAccelerationStructureSupport(true);
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto first = runtime.TrackAllocation(AllocationDesc{
        .size = 4096,
        .alignment = 256,
        .domain = GpuMemoryDomain::DeviceLocalHostVisible,
        .usage = AllocationUsage::ShaderRead | AllocationUsage::DeviceAddressable,
        .resourceKind = AllocationResourceKind::PlacedTransientBuffer,
        .debugName = "placed transient",
    });
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    auto committed = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 128,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "committed rhi buffer",
    });
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();

    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.runtimeAllocationCount, 1u);
    EXPECT_EQ(snapshot.committedRhiResourceMirrorCount, 0u);
    EXPECT_EQ(snapshot.liveRuntimeAllocationBytes, 4096u);
    EXPECT_EQ(snapshot.committedRhiMirrorBytes, 0u);

    auto release = runtime.ReleaseAllocation(
        first.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{21}, 1));
    EXPECT_TRUE(release.IsOk()) << release.GetError().Message();

    auto second = runtime.TrackAllocation(AllocationDesc{
        .size = 1024,
        .alignment = 64,
        .domain = GpuMemoryDomain::AccelerationStructureScratch,
        .usage = AllocationUsage::AccelerationStructureScratch,
        .resourceKind = AllocationResourceKind::AccelerationStructureScratch,
        .debugName = "scratch",
    });
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_NE(second.Unwrap().index, first.Unwrap().index);

    auto staleRelease = runtime.ReleaseAllocation(
        first.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{22}, 2));
    EXPECT_TRUE(staleRelease.IsErr());

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{21});
    runtime.CollectRetired();
    auto third = runtime.TrackAllocation(AllocationDesc{
        .size = 512,
        .alignment = 64,
        .domain = GpuMemoryDomain::Upload,
        .usage = AllocationUsage::Staging,
        .resourceKind = AllocationResourceKind::StagingChunk,
        .debugName = "recycled staging",
    });
    ASSERT_TRUE(third.IsOk()) << third.GetError().Message();
    EXPECT_EQ(third.Unwrap().index, first.Unwrap().index);
    EXPECT_NE(third.Unwrap().generation, first.Unwrap().generation);
}

TEST(GpuRuntimeContracts, LedgerSeparatesLiveAllocationBytesFromCommittedRhiMirrorBytes) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto allocation = runtime.TrackAllocation(AllocationDesc{
        .size = 1024,
        .alignment = 64,
        .domain = GpuMemoryDomain::DeviceLocal,
        .usage = AllocationUsage::ShaderRead,
        .resourceKind = AllocationResourceKind::PlacedTransientBuffer,
        .debugName = "ledger split allocation",
    });
    ASSERT_TRUE(allocation.IsOk()) << allocation.GetError().Message();
    char bufferName[] = "ledger split committed buffer";
    char textureName[] = "ledger split committed texture";
    auto buffer = runtime.CreateBuffer(duct::rhi::BufferDesc{
        .size = 256,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = bufferName,
    });
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();
    auto texture = runtime.CreateTexture(duct::rhi::TextureDesc{
        .width = 4,
        .height = 4,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .debugName = textureName,
    });
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    bufferName[0] = 'X';
    textureName[0] = 'X';
    const auto report = runtime.CaptureLeakReport();
    EXPECT_TRUE(std::ranges::any_of(report.poolAllocations, [](const auto& r) {
        return r.handleKind == "Buffer" && r.debugName == "ledger split committed buffer";
    }));
    EXPECT_TRUE(std::ranges::any_of(report.poolAllocations, [](const auto& r) {
        return r.handleKind == "Texture" && r.debugName == "ledger split committed texture";
    }));

    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.runtimeAllocationCount, 1u);
    EXPECT_EQ(snapshot.liveRuntimeAllocationBytes, 1024u);
    EXPECT_EQ(snapshot.committedRhiResourceMirrorCount, 2u);
    EXPECT_EQ(snapshot.committedRhiMirrorBytes, 256u + 4u * 4u * 4u);

    ASSERT_TRUE(runtime
                    .ReleaseAllocation(allocation.Unwrap(),
                                       device.GraphicsRetirementToken(GpuProgressValue{5}, 1))
                    .IsOk());
    snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.runtimeAllocationLiveCount, 0u);
    EXPECT_EQ(snapshot.runtimeAllocationRetiringCount, 1u);
    EXPECT_EQ(snapshot.liveRuntimeAllocationBytes, 1024u);
    EXPECT_EQ(snapshot.committedRhiMirrorBytes, 320u);

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{5});
    runtime.CollectRetired();
    snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.runtimeAllocationCount, 0u);
    EXPECT_EQ(snapshot.liveRuntimeAllocationBytes, 0u);
    EXPECT_EQ(snapshot.committedRhiMirrorBytes, 320u);

    ASSERT_TRUE(duct::gpu_runtime::RetireAfterCompletedWork(runtime, buffer.Unwrap(),
                                                            "ledger split committed buffer")
                    .IsOk());
    ASSERT_TRUE(duct::gpu_runtime::RetireAfterCompletedWork(runtime, texture.Unwrap(),
                                                            "ledger split committed texture")
                    .IsOk());
    snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.committedRhiResourceMirrorCount, 0u);
    EXPECT_EQ(snapshot.committedRhiMirrorBytes, 0u);
    EXPECT_EQ(snapshot.liveRuntimeAllocationBytes, 0u);
}

TEST(GpuRuntimeContracts, RetireAfterAlreadyCompletedWorkCoversRuntimeOwnedRhiHandles) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto buffer = runtime.CreateBuffer(duct::rhi::BufferDesc{
        .size = 128,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "retire helper buffer",
    });
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();
    EXPECT_TRUE(duct::gpu_runtime::RetireAfterCompletedWork(runtime, buffer.Unwrap(),
                                                            "retire helper buffer")
                    .IsOk());
    EXPECT_EQ(device.GetDestroyedCount(), 1u);

    auto texture = runtime.CreateTexture(duct::rhi::TextureDesc{
        .width = 1,
        .height = 1,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .usage = duct::rhi::TextureUsage::Sampled,
        .debugName = "retire helper texture",
    });
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    const auto textureHandle = texture.Unwrap();
    EXPECT_TRUE(
        duct::gpu_runtime::RetireAfterCompletedWork(runtime, textureHandle, "retire helper texture")
            .IsOk());
    EXPECT_TRUE(device.GetTextureDestroyed(textureHandle.index));

    const auto layout = duct::tests::rendering::CreateMockMaterialBindGroupLayout(device);
    auto bindGroup = runtime.AllocateBindGroup(BindGroupDesc{
        .layout = layout,
        .scope = DescriptorScope::Global,
        .kind = DescriptorKind::SampledTexture,
        .debugName = "retire helper bind group",
    });
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();
    const auto bindGroupHandle = bindGroup.Unwrap();
    EXPECT_TRUE(duct::gpu_runtime::RetireAfterCompletedWork(runtime, bindGroupHandle,
                                                            "retire helper bind group")
                    .IsOk());
    EXPECT_TRUE(device.GetBindGroupFreed(bindGroupHandle.index));

    auto sampler = runtime.AcquireSampler(duct::rhi::SamplerDesc{
        .debugName = "retire helper sampler",
    });
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    const auto samplerHandle = sampler.Unwrap();
    EXPECT_TRUE(
        duct::gpu_runtime::RetireAfterCompletedWork(runtime, samplerHandle, "retire helper sampler")
            .IsOk());
    EXPECT_TRUE(device.GetSamplerDestroyed(samplerHandle.index));
}

TEST(GpuRuntimeContracts, BindGroupAndDescriptorOwnTheDiagnosticName) {
    MockDevice device;
    auto owner = Runtime::Create(CreateDesc{.device = &device}).Unwrap();
    auto layout = duct::tests::rendering::CreateMockMaterialBindGroupLayout(device);
    constexpr auto expected = "lighting";
    const auto group = [&] {
        std::string name = expected;
        auto allocated = owner.AllocateBindGroup({.layout = layout,
                                                  .scope = DescriptorScope::Global,
                                                  .kind = DescriptorKind::SampledTexture,
                                                  .debugName = name.c_str()});
        std::fill(name.begin(), name.end(), 'x');
        return allocated;
    }();
    ASSERT_TRUE(group.IsOk());
    EXPECT_EQ(owner.CountNamedBindings("", expected).second, 1U);
    EXPECT_EQ(std::ranges::count(owner.CaptureLeakReport().descriptorAllocations, expected,
                                 &duct::gpu_runtime::LiveRecord::debugName),
              1);
    ASSERT_TRUE(
        duct::gpu_runtime::RetireAfterCompletedWork(owner, group.Unwrap(), "lighting").IsOk());
    device.DestroyBindGroupLayout(layout);
}

TEST(GpuRuntimeContracts, RetireAfterAlreadyCompletedWorkRejectsCurrentFrameHazard) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto buffer = runtime.CreateBuffer(duct::rhi::BufferDesc{
        .size = 128,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "active frame retire helper buffer",
    });
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();

    auto begin = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto active = std::move(begin).Unwrap();
    auto duringFrame = duct::gpu_runtime::RetireAfterCompletedWork(
        runtime, buffer.Unwrap(), "active frame retire helper buffer");
    EXPECT_TRUE(duringFrame.IsErr());
    EXPECT_EQ(device.GetDestroyedCount(), 0u);
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());

    auto afterAbort = duct::gpu_runtime::RetireAfterCompletedWork(
        runtime, buffer.Unwrap(), "active frame retire helper buffer");
    EXPECT_TRUE(afterAbort.IsOk()) << afterAbort.GetError().Message();
    EXPECT_EQ(device.GetDestroyedCount(), 1u);
}

TEST(GpuRuntimeContracts, DeviceAddressableAllocationsRequireNamedGpuVaCapability) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    const auto unsupported = runtime.TrackAllocation(AllocationDesc{
        .size = 256,
        .alignment = 64,
        .domain = GpuMemoryDomain::DeviceLocal,
        .usage = AllocationUsage::ShaderRead | AllocationUsage::DeviceAddressable,
        .resourceKind = AllocationResourceKind::PlacedTransientBuffer,
        .debugName = "gpu-va-required",
    });
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_NE(std::string(unsupported.GetError().Message()).find("DeviceAddressable"),
              std::string::npos);

    const auto setupDiagnostics = runtime.CaptureSetupDiagnostics();
    const auto bdaDiagnostic =
        std::find_if(setupDiagnostics.begin(), setupDiagnostics.end(), [](const auto& diagnostic) {
            return diagnostic.feature == SetupFeature::BufferDeviceAddress && !diagnostic.supported;
        });
    ASSERT_NE(bdaDiagnostic, setupDiagnostics.end());
    EXPECT_NE(bdaDiagnostic->message.find("GPU virtual address"), std::string::npos);

    MockDevice supportedDevice;
    supportedDevice.SetBufferDeviceAddressSupport(true);
    auto supportedRuntimeResult = Runtime::Create(CreateDesc{
        .device = &supportedDevice,
    });
    ASSERT_TRUE(supportedRuntimeResult.IsOk()) << supportedRuntimeResult.GetError().Message();
    auto supported = supportedRuntimeResult.Unwrap().TrackAllocation(AllocationDesc{
        .size = 256,
        .alignment = 64,
        .domain = GpuMemoryDomain::DeviceLocal,
        .usage = AllocationUsage::ShaderRead | AllocationUsage::DeviceAddressable,
        .resourceKind = AllocationResourceKind::PlacedTransientBuffer,
        .debugName = "gpu-va-supported",
    });
    EXPECT_TRUE(supported.IsOk()) << supported.GetError().Message();
}

TEST(GpuRuntimeContracts, SparseTiledBindingIsIndependentUnsupportedFutureStrategy) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    static_assert(AllocationStrategy::SparseTiledBinding != AllocationStrategy::BackingBlockPlaced);

    auto unsupported = runtime.TrackAllocation(AllocationDesc{
        .size = 64ULL * 1024ULL,
        .alignment = 4096,
        .domain = GpuMemoryDomain::DeviceLocal,
        .usage = AllocationUsage::ShaderRead,
        .resourceKind = AllocationResourceKind::TiledTexture,
        .allocationStrategy = AllocationStrategy::SparseTiledBinding,
        .debugName = "future tiled texture pages",
    });
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_NE(std::string(unsupported.GetError().Message()).find("sparse/tiled"),
              std::string::npos);

    const auto setupDiagnostics = runtime.CaptureSetupDiagnostics();
    const auto sparseDiagnostic =
        std::find_if(setupDiagnostics.begin(), setupDiagnostics.end(), [](const auto& diagnostic) {
            return diagnostic.feature == SetupFeature::SparseTiledBinding && !diagnostic.supported;
        });
    ASSERT_NE(sparseDiagnostic, setupDiagnostics.end());
    EXPECT_NE(sparseDiagnostic->message.find("independent allocation strategy"), std::string::npos);
}

TEST(GpuRuntimeContracts, SetupDiagnosticsExposeFutureUnsupportedFeatureTiers) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto unsupportedAs = runtime.TrackAllocation(AllocationDesc{
        .size = 4096,
        .alignment = 256,
        .domain = GpuMemoryDomain::AccelerationStructure,
        .usage = AllocationUsage::AccelerationStructureOutput,
        .resourceKind = AllocationResourceKind::AccelerationStructure,
        .debugName = "future blas",
    });
    ASSERT_TRUE(unsupportedAs.IsErr());
    EXPECT_NE(std::string(unsupportedAs.GetError().Message()).find("acceleration-structure"),
              std::string::npos);

    const auto diagnostics = runtime.CaptureSetupDiagnostics();
    const auto unsupportedFeature = [&diagnostics](SetupFeature feature) {
        return std::find_if(diagnostics.begin(), diagnostics.end(),
                            [feature](const SetupDiagnostic& diagnostic) {
                                return diagnostic.feature == feature && !diagnostic.supported;
                            });
    };

    const auto asDiagnostic = unsupportedFeature(SetupFeature::AccelerationStructure);
    ASSERT_NE(asDiagnostic, diagnostics.end());
    EXPECT_NE(asDiagnostic->message.find("BLAS/TLAS"), std::string::npos);

    const auto compressionDiagnostic = unsupportedFeature(SetupFeature::TextureCompression);
    ASSERT_NE(compressionDiagnostic, diagnostics.end());
    EXPECT_NE(compressionDiagnostic->message.find("block layout"), std::string::npos);

    const auto defragDiagnostic = unsupportedFeature(SetupFeature::DefragRelocation);
    ASSERT_NE(defragDiagnostic, diagnostics.end());
    EXPECT_NE(defragDiagnostic->message.find("descriptor-rebind"), std::string::npos);
}

TEST(GpuRuntimeContracts, MemoryBudgetProviderEvaluatesPressureWithoutAssetEvictionPolicy) {
    MockDevice device;
    duct::rhi::GpuMemoryBudgetSnapshot deterministicBudget;
    deterministicBudget.sampleSerial = 42;
    deterministicBudget.heaps.push_back(GpuMemoryHeapBudget{
        .domain = GpuMemoryDomain::DeviceLocal,
        .budgetClass = duct::rhi::GpuMemoryBudgetClass::Default,
        .usageBytes = 950,
        .budgetBytes = 1000,
        .pressureLevel = GpuMemoryPressureLevel::Critical,
        .budgetSupported = true,
        .debugName = "fake device-local heap",
    });

    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .budgetProvider = [&deterministicBudget] { return deterministicBudget; },
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto budget = runtime.CaptureMemoryBudgetSnapshot();
    EXPECT_EQ(budget.sampleSerial, 42u);
    EXPECT_EQ(budget.pressureLevel, GpuMemoryPressureLevel::Critical);
    ASSERT_EQ(budget.heaps.size(), 1U);
    EXPECT_EQ(budget.heaps[0].usageBytes, 950u);
    EXPECT_EQ(budget.heaps[0].budgetBytes, 1000u);

    auto diagnostics = runtime.CapturePressureDiagnostics();
    EXPECT_EQ(diagnostics.memoryBudget.pressureLevel, GpuMemoryPressureLevel::Critical);
    EXPECT_TRUE(diagnostics.evictionRequests.empty())
        << "L2 gpu_runtime must not choose asset-level eviction candidates";
}

TEST(GpuRuntimeContracts, LocalBudgetUsesOneProviderCallPerSecondAndNeverReusesFailedPressure) {
    using namespace std::chrono_literals;
    using duct::rhi::GpuMemoryDomain;
    MockDevice device;
    std::size_t calls = 0;
    duct::rhi::GpuMemoryBudgetSnapshot budget{.sampleSerial = 41,
                                              .heaps = {{.domain = GpuMemoryDomain::DeviceLocal,
                                                         .usageBytes = 0,
                                                         .budgetBytes = 1000,
                                                         .budgetSupported = true},
                                                        {.domain = GpuMemoryDomain::BackendPrivate,
                                                         .usageBytes = 950,
                                                         .budgetBytes = 1000,
                                                         .budgetSupported = true},
                                                        {.domain = GpuMemoryDomain::DeviceLocal,
                                                         .usageBytes = 10,
                                                         .budgetBytes = 200,
                                                         .budgetSupported = true}}};
    auto runtime = Runtime::Create({.device = &device,
                                    .budgetProvider =
                                        [&] {
                                            ++calls;
                                            return budget;
                                        }})
                       .Unwrap();
    const auto start = std::chrono::steady_clock::time_point{};
    for (int frame = 0; frame < 120; ++frame) {
        for (int view = 0; view < 3; ++view) {
            runtime.RefreshMemoryBudgetIfDue(start + frame * 8ms);
            EXPECT_EQ(runtime.CaptureMemoryBudgetSnapshot().sampleSerial, 41u);
            EXPECT_EQ(runtime.GetLocalVramBudget().revision, 1u);
        }
    }
    ASSERT_EQ(calls, 1u);
    EXPECT_EQ(runtime.GetLocalVramBudget().pressure, GpuMemoryPressureLevel::Normal);
    EXPECT_EQ(runtime.GetLocalVramBudget().growthHeadroomBytes, 190u);

    budget.heaps.resize(1);
    budget.sampleSerial = 42;
    const std::array steps{
        std::pair{0u, GpuMemoryPressureLevel::Normal},
        std::pair{800u, GpuMemoryPressureLevel::Warning},
        std::pair{900u, GpuMemoryPressureLevel::Critical},
        std::pair{1000u, GpuMemoryPressureLevel::OutOfBudget},
    };
    int second = 1;
    for (const auto [usage, pressure] : steps) {
        budget.heaps.front().usageBytes = usage;
        runtime.RefreshMemoryBudgetIfDue(start + second++ * 1s);
        auto local = runtime.GetLocalVramBudget();
        ASSERT_TRUE(local.available);
        EXPECT_EQ(local.pressure, pressure);
        EXPECT_EQ(local.usageBytes, usage);
        EXPECT_EQ(local.growthHeadroomBytes, 1000u - usage);
        EXPECT_EQ(runtime.CapturePressureDiagnostics().memoryBudget.sampleSerial, 42u);
    }
    budget.heaps.front().budgetBytes = 0;
    runtime.RefreshMemoryBudgetIfDue(start + 5s);
    EXPECT_FALSE(runtime.GetLocalVramBudget().available);
    EXPECT_EQ(runtime.GetLocalVramBudget().pressure, GpuMemoryPressureLevel::Normal);
    EXPECT_FALSE(runtime.CaptureMemoryBudgetSnapshot().diagnostics.empty());

    budget.heaps.front().budgetBytes = 1000;
    runtime.RefreshMemoryBudgetIfDue(start + 6s);
    ASSERT_TRUE(runtime.GetLocalVramBudget().available);
    device.NotifyDeviceLost();
    runtime.RefreshMemoryBudgetIfDue(start + 6100ms);
    EXPECT_EQ(calls, 7u);
    EXPECT_EQ(runtime.GetLocalVramBudget().revision, 8u);
    EXPECT_FALSE(runtime.GetLocalVramBudget().available);
    EXPECT_EQ(runtime.GetLocalVramBudget().pressure, GpuMemoryPressureLevel::Normal);
    EXPECT_FALSE(runtime.CaptureMemoryBudgetSnapshot().diagnostics.empty());
}

TEST(GpuRuntimeContracts, DedicatedBarPressureDoesNotLimitVramGrowthOrEvictAnAgedTexture) {
    constexpr std::uint64_t mib = 1024 * 1024;
    constexpr auto vram = 16 * 1024 * mib;
    constexpr auto bar = 214 * mib;
    MockDevice device;
    duct::rhi::GpuMemoryBudgetSnapshot budget{
        .heaps = {{.domain = GpuMemoryDomain::DeviceLocal,
                   .usageBytes = 1024 * mib,
                   .budgetBytes = vram,
                   .budgetSupported = true},
                  {.domain = GpuMemoryDomain::BackendPrivate,
                   .usageBytes = 1024 * mib,
                   .budgetBytes = 32 * 1024 * mib,
                   .budgetSupported = true},
                  {.domain = GpuMemoryDomain::DeviceLocalHostVisible,
                   .usageBytes = bar,
                   .budgetBytes = bar,
                   .budgetSupported = true}}};
    auto runtime = Runtime::Create({.device = &device, .budgetProvider = [&] { return budget; }});
    ASSERT_TRUE(runtime.IsOk()) << runtime.GetError().Message();
    const auto local = runtime.Unwrap().GetLocalVramBudget();
    ASSERT_TRUE(local.available);
    EXPECT_EQ(local.budgetBytes, vram);
    EXPECT_EQ(local.growthHeadroomBytes, vram - 1024 * mib);
    EXPECT_EQ(local.pressure, GpuMemoryPressureLevel::Normal);

    using duct::render_residency::Manager;
    auto layout = Manager::CreateEnvironmentBindGroupLayout(device);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    Manager residency(device, runtime.Unwrap(), layout.Unwrap());
    const duct::resource::TextureResource pixels(
        1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm, std::vector<std::byte>(4));
    auto uploaded = residency.GetOrUploadTexture(
        duct::resource::Handle<duct::resource::TextureResource>{1, 1}, pixels, {});
    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
    const duct::rhi::GpuProgressValue progress{device.GetLastSubmittedGpuProgress().value + 1};
    device.MarkSubmittedGpuProgressForTest(progress);
    device.MarkCompletedGpuProgressForTest(progress);
    const auto age = duct::render_residency::kMinimumEvictionAgeFrames;
    auto barPressure =
        residency.ApplyMemoryPressure(runtime.Unwrap().CaptureMemoryBudgetSnapshot(), age);
    ASSERT_TRUE(barPressure.IsOk()) << barPressure.GetError().Message();
    EXPECT_EQ(barPressure.Unwrap().evictionsPerformed, 0U);
    EXPECT_EQ(residency.Metrics().current.textureCount, 1U);

    // The same eligible texture is evicted when the actual VRAM heap has no headroom.
    budget.heaps.front().usageBytes = vram;
    auto vramPressure = residency.ApplyMemoryPressure(budget, age + 1);
    ASSERT_TRUE(vramPressure.IsOk()) << vramPressure.GetError().Message();
    EXPECT_EQ(vramPressure.Unwrap().evictionsPerformed, 1U);
    EXPECT_EQ(residency.Metrics().current.textureCount, 0U);
}

TEST(GpuRuntimeContracts, UnifiedHostVisibleVramStillProvidesLocalGrowth) {
    constexpr std::uint64_t gib = 1024ULL * 1024 * 1024;
    MockDevice device;
    auto runtime = Runtime::Create({
        .device = &device,
        .budgetProvider =
            [] {
                return duct::rhi::GpuMemoryBudgetSnapshot{
                    .heaps = {{.domain = GpuMemoryDomain::DeviceLocal,
                               .usageBytes = 2 * gib,
                               .budgetBytes = 8 * gib,
                               .budgetSupported = true}}};
            },
    });
    ASSERT_TRUE(runtime.IsOk()) << runtime.GetError().Message();
    const auto local = runtime.Unwrap().GetLocalVramBudget();
    ASSERT_TRUE(local.available);
    EXPECT_EQ(local.budgetBytes, 8 * gib);
    EXPECT_EQ(local.growthHeadroomBytes, 6 * gib);
}

TEST(GpuRuntimeContracts, TransientGrowthIsSharedAcrossSlotAllocationsUntilTheNextSample) {
    using namespace std::chrono_literals;
    MockDevice device;
    auto runtime = Runtime::Create({.device = &device,
                                    .budgetProvider =
                                        [] {
                                            duct::rhi::GpuMemoryBudgetSnapshot snapshot;
                                            snapshot.heaps = {{.usageBytes = 20,
                                                               .budgetBytes = 100,
                                                               .budgetSupported = true}};
                                            return snapshot;
                                        }})
                       .Unwrap();
    const auto start = std::chrono::steady_clock::time_point{};
    runtime.RefreshMemoryBudgetIfDue(start);
    const auto first = runtime.GetLocalVramBudget();
    ASSERT_TRUE(first.available);
    const auto allocate = [&](std::uint64_t bytes) {
        return device
            .AllocateBackingBlock({.size = bytes,
                                   .requiredResourceSize = bytes,
                                   .memoryTypeBits = 1,
                                   .allowedResourceKinds = duct::rhi::PlacedResourceKind::Buffer})
            .Unwrap();
    };
    EXPECT_EQ(runtime.RemainingTransientGrowth(first.revision), 80u);
    const auto slot0 = allocate(48);
    runtime.AccountTransientBacking(first.revision, 48); // Slot 0.
    runtime.AccountTransientBacking(first.revision, 0);  // Slot 1, all cache hits.
    EXPECT_EQ(runtime.RemainingTransientGrowth(first.revision), 32u);
    const auto slot1 = allocate(32);
    runtime.AccountTransientBacking(first.revision, 32); // Slot 1, fresh allocation.
    runtime.TrackBudgetAllocationRelease(slot0, first.revision, 48);
    EXPECT_EQ(runtime.RemainingTransientGrowth(first.revision), 0u);
    device.ReleaseBackingBlock(slot0);
    EXPECT_EQ(runtime.RemainingTransientGrowth(first.revision), 48u);
    EXPECT_EQ(runtime.RemainingTransientGrowth(first.revision), 48u);
    EXPECT_EQ(runtime.GetLocalVramBudget().growthHeadroomBytes, 80u);
    runtime.TrackBudgetAllocationRelease(slot1, first.revision, 32);
    runtime.RefreshMemoryBudgetIfDue(start + 1s);
    const auto next = runtime.GetLocalVramBudget();
    EXPECT_EQ(next.revision, first.revision + 1);
    runtime.AccountTransientBacking(first.revision, 40);
    runtime.AccountTransientBacking(next.revision, 11);
    device.ReleaseBackingBlock(slot1);
    EXPECT_EQ(runtime.RemainingTransientGrowth(next.revision), 69u);

    // Dedicated capacities have no backing handle; they obey the same native-release gate.
    const auto dedicated = device.CreateBuffer({.size = 16,
                                                .usage = duct::rhi::BufferUsage::Storage,
                                                .memoryUsage = duct::rhi::MemoryUsage::GpuOnly});
    ASSERT_TRUE(dedicated.IsOk());
    runtime.AccountTransientBacking(next.revision, 16);
    runtime.TrackBudgetAllocationRelease(dedicated.Unwrap(), next.revision, 16);
    EXPECT_EQ(runtime.RemainingTransientGrowth(next.revision), 53u);
    device.DestroyBuffer(dedicated.Unwrap());
    EXPECT_EQ(runtime.RemainingTransientGrowth(next.revision), 69u);
}

TEST(GpuRuntimeContracts, SplitLeakReportNamesPoolDescriptorAndTicketRecords) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    ASSERT_TRUE(runtime
                    .TrackAllocation(AllocationDesc{
                        .size = 2048,
                        .alignment = 256,
                        .domain = GpuMemoryDomain::Upload,
                        .usage = AllocationUsage::Staging,
                        .resourceKind = AllocationResourceKind::StagingChunk,
                        .debugName = "staging pool chunk",
                    })
                    .IsOk());
    ASSERT_TRUE(runtime
                    .TrackAllocation(AllocationDesc{
                        .size = 4096,
                        .alignment = 256,
                        .domain = GpuMemoryDomain::TransientFrame,
                        .usage = AllocationUsage::TransientAliasable,
                        .resourceKind = AllocationResourceKind::PlacedTransientBuffer,
                        .debugName = "transient alias slot",
                    })
                    .IsOk());
    ASSERT_TRUE(runtime
                    .AllocateDescriptor(DescriptorSlotDesc{
                        .scope = DescriptorScope::Global,
                        .kind = DescriptorKind::SampledTexture,
                        .debugName = "leaked material texture descriptor",
                    })
                    .IsOk());
    ASSERT_TRUE(runtime.StageUpload(UploadPath::StagingCopy, 512, "leaked upload ticket").IsOk());
    ASSERT_TRUE(runtime.EnqueueReadback(256, "leaked readback ticket").IsOk());

    auto report = runtime.CaptureLeakReport();
    EXPECT_TRUE(report.HasLeaks());
    ASSERT_EQ(report.poolAllocations.size(), 1U);
    EXPECT_EQ(report.poolAllocations[0].owner, std::string_view("GpuRuntime"));
    EXPECT_EQ(report.poolAllocations[0].handleKind, std::string_view("StagingChunk"));
    EXPECT_EQ(report.poolAllocations[0].debugName, std::string_view("staging pool chunk"));
    ASSERT_EQ(report.transientSuballocations.size(), 1U);
    EXPECT_EQ(report.transientSuballocations[0].handleKind,
              std::string_view("PlacedTransientBuffer"));
    EXPECT_EQ(report.transientSuballocations[0].debugName,
              std::string_view("transient alias slot"));
    ASSERT_EQ(report.descriptorAllocations.size(), 1U);
    EXPECT_EQ(report.descriptorAllocations[0].handleKind, std::string_view("Descriptor"));
    EXPECT_EQ(report.descriptorAllocations[0].debugName,
              std::string_view("leaked material texture descriptor"));
    ASSERT_EQ(report.uploadTickets.size(), 1U);
    EXPECT_EQ(report.uploadTickets[0].handleKind, std::string_view("UploadTicket"));
    ASSERT_EQ(report.readbackTickets.size(), 1U);
    EXPECT_EQ(report.readbackTickets[0].handleKind, std::string_view("ReadbackTicket"));
}

TEST(RhiDiagnostics, CommittedAndBackingResourceLeaksAreReportedSeparately) {
    MockDevice device;
    auto committed = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 256,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "leaked committed vertex buffer",
    });
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    auto backing = device.AllocateBackingBlock(duct::rhi::BackingBlockDesc{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = duct::rhi::PlacedResourceKind::Buffer,
        .debugName = "leaked backing block",
    });
    ASSERT_TRUE(backing.IsOk()) << backing.GetError().Message();

    ResourceLeakReport report = device.CaptureResourceLeakReport();
    EXPECT_TRUE(report.HasLeaks());
    ASSERT_EQ(report.committedResources.size(), 1U);
    EXPECT_EQ(report.committedResources[0].owner, std::string_view("RHI"));
    EXPECT_EQ(report.committedResources[0].handleKind, std::string_view("Buffer"));
    EXPECT_EQ(report.committedResources[0].debugName,
              std::string_view("leaked committed vertex buffer"));
    ASSERT_EQ(report.backingResources.size(), 1U);
    EXPECT_EQ(report.backingResources[0].handleKind, std::string_view("BackingBlock"));
    EXPECT_EQ(report.backingResources[0].debugName, std::string_view("leaked backing block"));

    device.DestroyBuffer(committed.Unwrap());
    device.ReleaseBackingBlock(backing.Unwrap());
    EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
}

TEST(GpuRuntimeContracts, DescriptorAndBindlessStateRejectStaleAndExhaustedHandles) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .descriptorPools =
            DescriptorPoolCapacities{
                .global = 1,
                .frame = 1,
                .transient = 1,
            },
        .bindlessTables =
            BindlessTableCapacities{
                .sampledTextures = 1,
                .storageTextures = 1,
                .buffers = 1,
                .samplers = 1,
            },
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto descriptor = runtime.AllocateDescriptor(DescriptorSlotDesc{
        .scope = DescriptorScope::Global,
        .kind = DescriptorKind::SampledTexture,
        .debugName = "albedo descriptor",
    });
    ASSERT_TRUE(descriptor.IsOk()) << descriptor.GetError().Message();
    EXPECT_TRUE(runtime
                    .AllocateDescriptor(DescriptorSlotDesc{
                        .scope = DescriptorScope::Global,
                        .kind = DescriptorKind::SampledTexture,
                    })
                    .IsErr());
    auto frameDescriptor = runtime.AllocateDescriptor(DescriptorSlotDesc{
        .scope = DescriptorScope::Frame,
        .kind = DescriptorKind::UniformBuffer,
        .debugName = "frame constants",
    });
    EXPECT_TRUE(frameDescriptor.IsOk()) << frameDescriptor.GetError().Message();

    auto write = runtime.BeginDescriptorWrite(descriptor.Unwrap());
    ASSERT_TRUE(write.IsOk()) << write.GetError().Message();
    EXPECT_TRUE(runtime.BeginDescriptorWrite(descriptor.Unwrap()).IsErr());
    EXPECT_TRUE(runtime.CommitDescriptorWrite(write.Unwrap()).IsOk());

    auto retired = runtime.RetireDescriptor(descriptor.Unwrap(),
                                            device.GraphicsRetirementToken(GpuProgressValue{7}, 1));
    EXPECT_TRUE(retired.IsOk()) << retired.GetError().Message();
    EXPECT_TRUE(runtime
                    .AllocateDescriptor(DescriptorSlotDesc{
                        .scope = DescriptorScope::Global,
                        .kind = DescriptorKind::SampledTexture,
                    })
                    .IsErr());
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{7});
    runtime.CollectRetired();

    auto recycled = runtime.AllocateDescriptor(DescriptorSlotDesc{
        .scope = DescriptorScope::Global,
        .kind = DescriptorKind::SampledTexture,
    });
    ASSERT_TRUE(recycled.IsOk()) << recycled.GetError().Message();
    EXPECT_EQ(recycled.Unwrap().index, descriptor.Unwrap().index);
    EXPECT_NE(recycled.Unwrap().generation, descriptor.Unwrap().generation);
    EXPECT_TRUE(runtime
                    .RetireDescriptor(descriptor.Unwrap(),
                                      device.GraphicsRetirementToken(GpuProgressValue{8}, 2))
                    .IsErr());

    auto bindless = runtime.AllocateBindlessSlot(BindlessSlotDesc{
        .kind = BindlessResourceKind::SampledTexture,
        .debugName = "bindless albedo",
    });
    ASSERT_TRUE(bindless.IsOk()) << bindless.GetError().Message();
    EXPECT_TRUE(runtime
                    .AllocateBindlessSlot(BindlessSlotDesc{
                        .kind = BindlessResourceKind::SampledTexture,
                    })
                    .IsErr());
    const auto sampled = duct::tests::rendering::CreateMockSampledTexture(device);
    EXPECT_TRUE(runtime.UpdateBindlessSlot(bindless.Unwrap(), {.texture = sampled}).IsOk());
    EXPECT_TRUE(runtime
                    .FreeBindlessSlot(bindless.Unwrap(),
                                      device.GraphicsRetirementToken(GpuProgressValue{9}, 3))
                    .IsOk());
}

TEST(GpuRuntimeContracts, IndexedMaterialVersionsPinRowsAndKeepAbortedRangesDirty) {
    using duct::gpu_runtime::MaterialRowHandle;
    MockDevice device;
    device.EnableIndexedMaterials();
    auto runtimeResult = Runtime::Create({.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();
    const auto initialized = runtime.EnsureIndexedMaterialTable(MaterialRowHandle::kStride,
                                                                MaterialRowHandle::kCapacity);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    const auto& identity = device.GetMockBuffer(runtime.IndexedSelectorBuffer()).storage;
    constexpr auto capacity = MaterialRowHandle::kCapacity;
    ASSERT_EQ(identity.size(), 2 * capacity * sizeof(std::uint32_t));
    for (const auto index : {0U, capacity - 1, capacity, 2 * capacity - 1}) {
        std::uint32_t word = 0;
        std::memcpy(&word, identity.data() + index * sizeof(word), sizeof(word));
        EXPECT_EQ(word, (index % capacity) | (index >= capacity ? 0x80000000U : 0U));
    }
    const auto texture = duct::tests::rendering::CreateMockSampledTexture(device);
    auto slot = runtime.AllocateBindlessSlot({.kind = BindlessResourceKind::SampledTexture});
    ASSERT_TRUE(slot.IsOk()) << slot.GetError().Message();
    auto row = runtime.AllocateIndexedRow();
    ASSERT_TRUE(row.IsOk()) << row.GetError().Message();
    const std::array<std::byte, MaterialRowHandle::kStride> data{std::byte{1}};
    const auto handle = slot.Unwrap();
    EXPECT_TRUE(runtime.WriteIndexedRow(row.Unwrap(), data, {&handle, 1}).IsErr());
    ASSERT_TRUE(runtime.UpdateBindlessSlot(handle, {.texture = texture}).IsOk());
    ASSERT_TRUE(runtime.WriteIndexedRow(row.Unwrap(), data, {&handle, 1}).IsOk());
    EXPECT_TRUE(runtime.FreeBindlessSlot(handle, {}).IsErr());

    const duct::rhi::FrameResourceContext first{.framesInFlight = 2, .frameSerial = 1};
    device.SetFailNextWriteBuffer(true);
    EXPECT_TRUE(runtime.PrepareIndexedVersion(first).IsErr());
    auto recorded = runtime.PrepareIndexedVersion(first);
    ASSERT_TRUE(recorded.IsOk()) << recorded.GetError().Message();
    auto shared = runtime.PrepareIndexedVersion(first);
    ASSERT_TRUE(shared.IsOk()) << shared.GetError().Message();
    EXPECT_EQ(recorded.Unwrap().Group(), shared.Unwrap().Group());
    const auto writes = device.GetBindGroupWrites(recorded.Unwrap().Group());
    ASSERT_FALSE(writes.empty());
    EXPECT_TRUE(device.UpdateBindGroup(std::span{&writes.back(), 1}).IsErr());
    auto second = first;
    ++second.frameSerial;
    EXPECT_TRUE(runtime.PrepareIndexedVersion(second).IsErr());
    runtime.CancelIndexedVersion(std::move(shared).Unwrap());
    runtime.CancelIndexedVersion(std::move(recorded).Unwrap());

    auto retry = runtime.PrepareIndexedVersion(second);
    ASSERT_TRUE(retry.IsOk()) << retry.GetError().Message();
    duct::tests::rendering::MockCommandList commands;
    ASSERT_TRUE(runtime.EncodeIndexedCopies(retry.Unwrap(), commands).IsOk());
    ASSERT_EQ(commands.recordedBufferCopies.size(), 1U);
    EXPECT_EQ(commands.recordedBufferCopies[0].size, data.size());
    auto fence = device.GraphicsRetirementToken({7}, 2);
    fence.Include(
        {duct::rhi::FrontierAt({GpuQueueClass::Copy, 8, device.QueueDeviceGeneration()}), 2});
    ASSERT_TRUE(runtime.SubmitIndexedVersion(std::move(retry).Unwrap(), fence).IsOk());
    auto third = second;
    ++third.frameSerial;
    EXPECT_TRUE(runtime.PrepareIndexedVersion(third).IsErr());
    device.MarkCompletedGpuProgressForTest({fence.frontier.values[0]});
    EXPECT_TRUE(runtime.PrepareIndexedVersion(third).IsErr());
    device.MarkCompletedCopyForTest(8);
    auto copySecond = runtime.PrepareIndexedVersion(third);
    ASSERT_TRUE(copySecond.IsOk()) << copySecond.GetError().Message();
    auto secondUse = device.GraphicsRetirementToken({9}, third.frameSerial);
    secondUse.Include(
        {duct::rhi::FrontierAt({GpuQueueClass::Copy, 100, device.QueueDeviceGeneration()}),
         third.frameSerial});
    ASSERT_TRUE(runtime.SubmitIndexedVersion(std::move(copySecond).Unwrap(), secondUse).IsOk());
    auto fourth = third;
    ++fourth.frameSerial;
    device.MarkCompletedCopyForTest(100);
    EXPECT_TRUE(runtime.PrepareIndexedVersion(fourth).IsErr());
    device.MarkCompletedGpuProgressForTest({9});
    auto stable = runtime.PrepareIndexedVersion(fourth);
    ASSERT_TRUE(stable.IsOk()) << stable.GetError().Message();
    commands.recordedBufferCopies.clear();
    ASSERT_TRUE(runtime.EncodeIndexedCopies(stable.Unwrap(), commands).IsOk());
    EXPECT_TRUE(commands.recordedBufferCopies.empty());
    ASSERT_TRUE(runtime.FreeIndexedRow(row.Unwrap()).IsOk());
    ASSERT_TRUE(runtime.FreeBindlessSlot(handle, {}).IsOk());
    runtime.CollectRetired();
    auto other = runtime.AllocateIndexedRow();
    ASSERT_TRUE(other.IsOk());
    EXPECT_NE(other.Unwrap().index, row.Unwrap().index);
    runtime.CancelIndexedVersion(std::move(stable).Unwrap());
    runtime.CollectRetired();
    auto recycled = runtime.AllocateIndexedRow();
    ASSERT_TRUE(recycled.IsOk());
    EXPECT_EQ(recycled.Unwrap().index, row.Unwrap().index);
    EXPECT_NE(recycled.Unwrap().generation, row.Unwrap().generation);
    EXPECT_TRUE(runtime.UpdateBindlessSlot(handle, {.texture = texture}).IsErr());
    device.DestroyTexture(texture);
}

TEST(GpuRuntimeContracts, IndexedMaterialSlotsReuseSubmittedSnapshotsUntilRowsOrSlotsChange) {
    using namespace duct::gpu_runtime;
    MockDevice device;
    device.EnableIndexedMaterials();
    auto created = Runtime::Create({.device = &device});
    ASSERT_TRUE(created.IsOk()) << duct::FormatError(created.GetError());
    auto& runtime = created.Unwrap();
    const auto initialized = runtime.EnsureIndexedMaterialTable(MaterialRowHandle::kStride,
                                                                MaterialRowHandle::kCapacity);
    ASSERT_TRUE(initialized.IsOk()) << duct::FormatError(initialized.GetError());
    const auto imageA = duct::tests::rendering::CreateMockSampledTexture(device);
    const auto imageB = duct::tests::rendering::CreateMockSampledTexture(device);
    const auto slotA = runtime.AllocateBindlessSlot({.kind = BindlessResourceKind::SampledTexture});
    const auto slotB = runtime.AllocateBindlessSlot({.kind = BindlessResourceKind::SampledTexture});
    const auto sampler = runtime.AllocateBindlessSlot({.kind = BindlessResourceKind::Sampler});
    const auto base = runtime.AcquireSampler({});
    const auto biased = runtime.AcquireSampler({.mipLodBias = 1.0F});
    ASSERT_TRUE(slotA.IsOk());
    ASSERT_TRUE(slotB.IsOk());
    ASSERT_TRUE(sampler.IsOk());
    ASSERT_TRUE(base.IsOk());
    ASSERT_TRUE(biased.IsOk());
    ASSERT_TRUE(runtime.UpdateBindlessSlot(slotA.Unwrap(), {.texture = imageA}).IsOk());
    ASSERT_TRUE(runtime.UpdateBindlessSlot(slotB.Unwrap(), {.texture = imageB}).IsOk());
    ASSERT_TRUE(runtime.UpdateSamplerPair(sampler.Unwrap(), base.Unwrap(), base.Unwrap()).IsOk());
    const std::array dependencies{slotA.Unwrap(), sampler.Unwrap()};
    std::array<MaterialRowHandle, 3> rows;
    std::array<std::byte, MaterialRowHandle::kStride> row{std::byte{1}};
    for (auto& handle : rows) {
        const auto allocated = runtime.AllocateIndexedRow();
        ASSERT_TRUE(allocated.IsOk());
        handle = allocated.Unwrap();
        ASSERT_TRUE(runtime.WriteIndexedRow(handle, row, dependencies).IsOk());
    }
    std::uint64_t serial = 0;
    const auto record = [&](std::uint32_t slot, std::uint64_t rowCopies, std::uint64_t writes,
                            bool rebuild, bool submit = true) {
        SCOPED_TRACE(::testing::Message() << "slot " << slot << ", serial " << (serial + 1));
        const duct::rhi::FrameResourceContext frame{
            .frameSlot = slot, .framesInFlight = 2, .frameSerial = ++serial};
        const auto before = runtime.CaptureLedgerSnapshot();
        const auto buffers = runtime.GetIndexedVersionBuffers(frame);
        ASSERT_TRUE(buffers.IsOk());
        EXPECT_EQ(buffers.Unwrap().hasDirtyRows, rowCopies != 0);
        auto lease = runtime.PrepareIndexedVersion(frame);
        ASSERT_TRUE(lease.IsOk()) << duct::FormatError(lease.GetError());
        duct::tests::rendering::MockCommandList commands;
        ASSERT_TRUE(runtime.EncodeIndexedCopies(lease.Unwrap(), commands).IsOk());
        std::uint64_t copied = 0;
        for (const auto& copy : commands.recordedBufferCopies)
            copied += copy.size;
        EXPECT_EQ(copied, rowCopies * row.size());
        if (submit) {
            ASSERT_TRUE(runtime
                            .SubmitIndexedVersion(std::move(lease).Unwrap(),
                                                  device.GraphicsRetirementToken({serial}, serial))
                            .IsOk());
            device.MarkCompletedGpuProgressForTest({serial});
        } else {
            runtime.CancelIndexedVersion(std::move(lease).Unwrap());
        }
        runtime.CollectRetired();
        const auto after = runtime.CaptureLedgerSnapshot();
        EXPECT_EQ(after.indexedMaterialSnapshotBuilds - before.indexedMaterialSnapshotBuilds,
                  rebuild ? 1U : 0U);
        EXPECT_EQ(after.indexedMaterialRowCopies - before.indexedMaterialRowCopies,
                  submit ? rowCopies : 0U);
        EXPECT_EQ(after.indexedMaterialDescriptorWrites - before.indexedMaterialDescriptorWrites,
                  writes);
    };
    ASSERT_NO_FATAL_FAILURE(record(0, 3, 3, true));
    ASSERT_NO_FATAL_FAILURE(record(1, 3, 3, true));
    for (std::uint32_t frame = 0; frame < 6; ++frame)
        ASSERT_NO_FATAL_FAILURE(record(frame % 2, 0, 0, false));

    row.front() = std::byte{2};
    ASSERT_TRUE(runtime.WriteIndexedRow(rows[0], row, dependencies).IsOk());
    ASSERT_NO_FATAL_FAILURE(record(0, 1, 0, true, false));
    ASSERT_NO_FATAL_FAILURE(record(0, 1, 0, true));
    ASSERT_NO_FATAL_FAILURE(record(0, 0, 0, false));

    const std::array replacement{slotB.Unwrap(), sampler.Unwrap()};
    ASSERT_TRUE(runtime.WriteIndexedRow(rows[0], row, replacement).IsOk());
    ASSERT_NO_FATAL_FAILURE(record(0, 1, 1, true));
    ASSERT_TRUE(runtime.UpdateBindlessSlot(slotB.Unwrap(), {.texture = imageA}).IsOk());
    ASSERT_NO_FATAL_FAILURE(record(0, 0, 1, true));
    ASSERT_TRUE(runtime.UpdateSamplerPair(sampler.Unwrap(), base.Unwrap(), biased.Unwrap()).IsOk());
    ASSERT_NO_FATAL_FAILURE(record(0, 0, 2, true));
    ASSERT_TRUE(runtime.FreeIndexedRow(rows[1]).IsOk());
    ASSERT_TRUE(runtime.FreeIndexedRow(rows[2]).IsOk());
    ASSERT_NO_FATAL_FAILURE(record(0, 0, 0, true));
    ASSERT_TRUE(runtime.FreeBindlessSlot(slotA.Unwrap(), {}).IsOk());
    runtime.CollectRetired();
    ASSERT_NO_FATAL_FAILURE(record(0, 0, 0, true));
    ASSERT_NO_FATAL_FAILURE(record(0, 0, 0, false));
    const auto token =
        device.IssueCompletedRetirementToken(GpuQueueClass::Graphics, "indexed residency");
    ASSERT_TRUE(token.IsOk());
    ASSERT_TRUE(
        runtime.RetireResidency({.row = rows[0], .slots = replacement}, token.Unwrap()).IsOk());
    runtime.CollectRetired();
    ASSERT_NO_FATAL_FAILURE(record(0, 0, 0, true));
    ASSERT_NO_FATAL_FAILURE(record(0, 0, 0, false));
    device.DestroyTexture(imageA);
    device.DestroyTexture(imageB);
}

TEST(GpuRuntimeContracts, BindGroupWritesBlockConcurrentRetirementUntilCommit) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    const std::array layoutEntries{
        duct::rhi::BindGroupLayoutEntry{
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
        duct::rhi::BindGroupLayoutEntry{
            .binding = 1,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
    };
    auto layout = device.CreateBindGroupLayout(duct::rhi::BindGroupLayoutDesc{
        .bindings = layoutEntries,
        .debugName = "frame layout",
    });
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();

    auto bindGroup = runtime.AllocateBindGroup(BindGroupDesc{
        .layout = layout.Unwrap(),
        .scope = DescriptorScope::Global,
        .kind = DescriptorKind::UniformBuffer,
        .debugName = "frame bind group",
    });
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();

    auto uniform = runtime.CreateBuffer(duct::rhi::BufferDesc{
        .size = 64,
        .usage = duct::rhi::BufferUsage::Uniform,
        .memoryUsage = duct::rhi::MemoryUsage::CpuToGpu,
        .debugName = "frame uniform",
    });
    ASSERT_TRUE(uniform.IsOk()) << uniform.GetError().Message();

    bool retireRejectedDuringWrite = false;
    device.SetUpdateBindGroupCallback(
        [&runtime, &device, handle = bindGroup.Unwrap(), &retireRejectedDuringWrite] {
            auto retire = runtime.RetireBindGroup(
                handle, device.GraphicsRetirementToken(GpuProgressValue{42}, 1));
            retireRejectedDuringWrite = retire.IsErr();
        });

    const std::array writes{
        duct::rhi::BindGroupWrite{
            .bindGroup = bindGroup.Unwrap(),
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .buffer =
                duct::rhi::BufferBinding{
                    .buffer = uniform.Unwrap(),
                    .offset = 0,
                    .range = 64,
                },
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = bindGroup.Unwrap(),
            .binding = 1,
            .type = duct::rhi::BindingType::UniformBuffer,
            .buffer =
                duct::rhi::BufferBinding{
                    .buffer = uniform.Unwrap(),
                    .offset = 0,
                    .range = 64,
                },
        },
    };
    auto update = runtime.UpdateBindGroup(writes);
    EXPECT_TRUE(update.IsOk()) << update.GetError().Message();
    EXPECT_TRUE(retireRejectedDuringWrite);

    auto retireAfterCommit = runtime.RetireBindGroup(
        bindGroup.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{43}, 2));
    EXPECT_TRUE(retireAfterCommit.IsOk()) << retireAfterCommit.GetError().Message();
}

TEST(GpuRuntimeContracts, DescriptorAndBindlessExhaustionDiagnosticsNameScopeTypeAndHighWater) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .descriptorPools =
            DescriptorPoolCapacities{
                .global = 1,
                .frame = 2,
                .transient = 3,
            },
        .bindlessTables =
            BindlessTableCapacities{
                .sampledTextures = 1,
                .storageTextures = 2,
                .buffers = 3,
                .samplers = 4,
            },
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    ASSERT_TRUE(runtime
                    .AllocateDescriptor(DescriptorSlotDesc{
                        .scope = DescriptorScope::Global,
                        .kind = DescriptorKind::SampledTexture,
                    })
                    .IsOk());
    auto descriptorExhausted = runtime.AllocateDescriptor(DescriptorSlotDesc{
        .scope = DescriptorScope::Global,
        .kind = DescriptorKind::SampledTexture,
    });
    ASSERT_TRUE(descriptorExhausted.IsErr());
    EXPECT_EQ(descriptorExhausted.GetError().Code(), duct::ErrorCode::DescriptorPoolExhausted);
    const std::string descriptorMessage{descriptorExhausted.GetError().Message()};
    EXPECT_NE(descriptorMessage.find("scope=Global"), std::string::npos);
    EXPECT_NE(descriptorMessage.find("type=SampledTexture"), std::string::npos);
    EXPECT_NE(descriptorMessage.find("capacity=1"), std::string::npos);
    EXPECT_NE(descriptorMessage.find("highWater=1"), std::string::npos);

    ASSERT_TRUE(runtime
                    .AllocateBindlessSlot(BindlessSlotDesc{
                        .kind = BindlessResourceKind::SampledTexture,
                    })
                    .IsOk());
    auto bindlessExhausted = runtime.AllocateBindlessSlot(BindlessSlotDesc{
        .kind = BindlessResourceKind::SampledTexture,
    });
    ASSERT_TRUE(bindlessExhausted.IsErr());
    EXPECT_EQ(bindlessExhausted.GetError().Code(), duct::ErrorCode::DescriptorPoolExhausted);
    const std::string bindlessMessage{bindlessExhausted.GetError().Message()};
    EXPECT_NE(bindlessMessage.find("table=BindlessSampledTextures"), std::string::npos);
    EXPECT_NE(bindlessMessage.find("type=SampledTexture"), std::string::npos);
    EXPECT_NE(bindlessMessage.find("capacity=1"), std::string::npos);
    EXPECT_NE(bindlessMessage.find("highWater=1"), std::string::npos);
}

TEST(GpuRuntimeContracts, SamplerCacheReusesDescriptorsAndDestroysAfterRetirement) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    duct::rhi::SamplerDesc desc;
    desc.minFilter = duct::rhi::FilterMode::Linear;
    desc.magFilter = duct::rhi::FilterMode::Linear;
    desc.maxLod = 8.0F;
    desc.debugName = "linear repeat";

    auto first = runtime.AcquireSampler(desc);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto second = runtime.AcquireSampler(desc);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(first.Unwrap(), second.Unwrap());
    EXPECT_EQ(device.GetSamplerCreateCount(), 1u);

    auto releaseFirst = runtime.ReleaseSampler(
        first.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{11}, 4));
    EXPECT_TRUE(releaseFirst.IsOk()) << releaseFirst.GetError().Message();
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{11});
    runtime.CollectRetired();
    EXPECT_FALSE(device.GetSamplerDestroyed(first.Unwrap().index));

    auto releaseSecond = runtime.ReleaseSampler(
        second.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{12}, 5));
    EXPECT_TRUE(releaseSecond.IsOk()) << releaseSecond.GetError().Message();
    runtime.CollectRetired();
    EXPECT_FALSE(device.GetSamplerDestroyed(first.Unwrap().index));
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{12});
    runtime.CollectRetired();
    EXPECT_TRUE(device.GetSamplerDestroyed(first.Unwrap().index));
}

TEST(GpuRuntimeContracts, SamplerPendingRetireReacquireCreatesDistinctHandle) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    duct::rhi::SamplerDesc desc;
    desc.minFilter = duct::rhi::FilterMode::Linear;
    desc.magFilter = duct::rhi::FilterMode::Linear;
    desc.maxLod = 1.0F;
    desc.debugName = "linear";

    auto first = runtime.AcquireSampler(desc);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto release = runtime.ReleaseSampler(first.Unwrap(),
                                          device.GraphicsRetirementToken(GpuProgressValue{31}, 1));
    ASSERT_TRUE(release.IsOk()) << release.GetError().Message();

    auto second = runtime.AcquireSampler(desc);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_NE(first.Unwrap(), second.Unwrap());
    EXPECT_EQ(device.GetSamplerCreateCount(), 2U);
    EXPECT_FALSE(device.GetSamplerDestroyed(first.Unwrap().index));

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{31});
    runtime.CollectRetired();
    EXPECT_TRUE(device.GetSamplerDestroyed(first.Unwrap().index));
    EXPECT_FALSE(device.GetSamplerDestroyed(second.Unwrap().index));
}

TEST(GpuRuntimeContracts, UploadReadbackAndRetirementStateMachinesRejectIllegalTransitions) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto upload = runtime.StageUpload(UploadPath::StagingCopy, 512, "mesh upload");
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), TicketState::Staged);
    EXPECT_TRUE(runtime.MarkUploadResident(upload.Unwrap(), {}).IsErr());

    auto synchronousUpload = runtime.StageUpload(UploadPath::StagingCopy, 64, "sync mesh upload");
    ASSERT_TRUE(synchronousUpload.IsOk()) << synchronousUpload.GetError().Message();
    EXPECT_TRUE(runtime
                    .MarkUploadResident(synchronousUpload.Unwrap(),
                                        UploadVisibilityProof{
                                            .synchronousCopyComplete = true,
                                        })
                    .IsOk());
    EXPECT_EQ(runtime.GetUploadState(synchronousUpload.Unwrap()).Unwrap(), TicketState::Resident);
    EXPECT_TRUE(runtime.ConsumeUpload(synchronousUpload.Unwrap()).IsOk());

    EXPECT_TRUE(runtime
                    .AdvanceUploadSubmittedFromWorker(
                        upload.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{3}, 1))
                    .IsErr());
    EXPECT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(
                        upload.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{3}, 1))
                    .IsOk());
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), TicketState::Submitted);
    runtime.CollectRetired();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), TicketState::WaitingForGpu);
    runtime.CollectRetired();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), TicketState::WaitingForGpu);
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{3});
    runtime.CollectRetired();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), TicketState::Resident);

    auto readback = runtime.EnqueueReadback(128, "readback");
    ASSERT_TRUE(readback.IsOk()) << readback.GetError().Message();
    EXPECT_TRUE(runtime.MarkReadbackReady(readback.Unwrap()).IsErr());
    EXPECT_TRUE(runtime
                    .SubmitReadback(readback.Unwrap(),
                                    device.GraphicsRetirementToken(GpuProgressValue{4}, 2))
                    .IsOk());
    EXPECT_TRUE(runtime.ConsumeReadback(readback.Unwrap()).IsErr());
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{4});
    runtime.CollectRetired();
    EXPECT_TRUE(runtime.ConsumeReadback(readback.Unwrap()).IsOk());
}

TEST(GpuRuntimeContracts, StagingAndReadbackRetireOnlyAfterBothQueuePoints) {
    for (bool graphicsFirst : {false, true}) {
        SCOPED_TRACE(graphicsFirst);
        const duct::rhi::GpuProgressValue graphics{graphicsFirst ? 100U : 3U};
        const std::uint64_t copy = graphicsFirst ? 3U : 100U;
        MockDevice device;
        MockDevice unrelated;
        auto created = Runtime::Create(CreateDesc{
            .device = &device, .stagingRingCapacityBytes = 64, .stagingRingAlignment = 16});
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto& runtime = created.Unwrap();
        const auto upload = runtime.StageUpload(UploadPath::StagingCopy, 64, "shared copy");
        const auto readback = runtime.EnqueueReadback(64, "shared readback");
        ASSERT_TRUE(upload.IsOk());
        ASSERT_TRUE(readback.IsOk());
        auto token = device.GraphicsRetirementToken(graphics, 1);
        token.frontier = Join(
            token.frontier,
            duct::rhi::FrontierAt({GpuQueueClass::Copy, copy, device.QueueDeviceGeneration()}));
        EXPECT_TRUE(runtime.SubmitReadback(readback.Unwrap(), {}).IsErr());
        EXPECT_TRUE(
            runtime.SubmitReadback(readback.Unwrap(), unrelated.GraphicsRetirementToken(graphics))
                .IsErr());
        ASSERT_TRUE(runtime.SubmitReadback(readback.Unwrap(), token).IsOk());
        ASSERT_TRUE(runtime.AdvanceUploadSubmittedByRenderOwner(upload.Unwrap(), token).IsOk());
        device.MarkCompletedGpuProgressForTest({graphicsFirst ? graphics.value : 0});
        device.MarkCompletedCopyForTest(graphicsFirst ? 0 : copy);
        runtime.CollectRetired();
        EXPECT_TRUE(runtime.StageUpload(UploadPath::StagingCopy, 64, "in flight").IsErr());
        EXPECT_TRUE(runtime.ConsumeReadback(readback.Unwrap()).IsErr());

        device.MarkCompletedGpuProgressForTest(graphics);
        device.MarkCompletedCopyForTest(copy);
        runtime.CollectRetired();
        EXPECT_TRUE(runtime.ConsumeReadback(readback.Unwrap()).IsOk());
        EXPECT_TRUE(runtime.ConsumeUpload(upload.Unwrap()).IsOk());
        const auto reused = runtime.StageUpload(UploadPath::StagingCopy, 64, "reused span");
        ASSERT_TRUE(reused.IsOk()) << reused.GetError().Message();
        EXPECT_EQ(runtime.GetUploadInfo(reused.Unwrap()).Unwrap().stagingOffset, 0U);
    }
}

TEST(GpuRuntimeContracts, StagingRingFullReturnsRetryDiagnosticAndReusesAfterRetirement) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 64,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto first = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "first staging chunk",
    });
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto firstInfo = runtime.GetUploadInfo(first.Unwrap());
    ASSERT_TRUE(firstInfo.IsOk()) << firstInfo.GetError().Message();
    EXPECT_EQ(firstInfo.Unwrap().stagingOffset, 0u);
    EXPECT_EQ(firstInfo.Unwrap().stagingAllocatedBytes, 32u);

    EXPECT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(
                        first.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{10}, 1))
                    .IsOk());

    auto second = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 48},
        .size = 48,
        .debugName = "second staging chunk",
    });
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), duct::ErrorCode::OutOfMemory);
    const std::string diagnostic{second.GetError().Message()};
    EXPECT_NE(diagnostic.find("staging ring full"), std::string::npos);
    EXPECT_NE(diagnostic.find("capacity=64"), std::string::npos);
    EXPECT_NE(diagnostic.find("inFlight=32"), std::string::npos);
    EXPECT_NE(diagnostic.find("retryAfterFrontier=(10,0,0)"), std::string::npos);

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{10});
    runtime.CollectRetired();
    second = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 48},
        .size = 48,
        .debugName = "second staging chunk after retire",
    });
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingCapacityBytes, 64u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 48u);

    auto alignedRuntimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 128,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(alignedRuntimeResult.IsOk()) << alignedRuntimeResult.GetError().Message();
    auto& alignedRuntime = alignedRuntimeResult.Unwrap();
    auto small = alignedRuntime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 16},
        .size = 16,
        .alignment = 16,
        .debugName = "small staging chunk",
    });
    ASSERT_TRUE(small.IsOk()) << small.GetError().Message();
    auto aligned = alignedRuntime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 16},
        .size = 16,
        .alignment = 64,
        .debugName = "aligned staging chunk",
    });
    ASSERT_TRUE(aligned.IsOk()) << aligned.GetError().Message();
    auto alignedInfo = alignedRuntime.GetUploadInfo(aligned.Unwrap());
    ASSERT_TRUE(alignedInfo.IsOk()) << alignedInfo.GetError().Message();
    EXPECT_EQ(alignedInfo.Unwrap().stagingOffset % 64u, 0u);
}

TEST(GpuRuntimeContracts, CompletedStagingUploadCyclesReclaimRingRecords) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 256,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    constexpr std::uint32_t kConcurrentUploads = 4;
    constexpr std::uint32_t kCycles = 16;
    std::array<UploadTicket, kConcurrentUploads> tickets{};
    for (std::uint32_t cycle = 0; cycle < kCycles; ++cycle) {
        for (std::uint32_t slot = 0; slot < kConcurrentUploads; ++slot) {
            auto ticket = runtime.StageUpload(UploadDesc{
                .path = UploadPath::StagingCopy,
                .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 32},
                .size = 32,
                .debugName = "cycle staging chunk",
            });
            ASSERT_TRUE(ticket.IsOk()) << ticket.GetError().Message();
            tickets[slot] = ticket.Unwrap();
        }
        for (std::uint32_t slot = 0; slot < kConcurrentUploads; ++slot) {
            ASSERT_TRUE(
                runtime
                    .AdvanceUploadSubmittedByRenderOwner(
                        tickets[slot],
                        device.GraphicsRetirementToken(
                            GpuProgressValue{cycle * kConcurrentUploads + slot + 1}, cycle + 1))
                    .IsOk());
        }
        device.MarkCompletedGpuProgressForTest(GpuProgressValue{(cycle + 1) * kConcurrentUploads});
        runtime.CollectRetired();
        for (const auto ticket : tickets) {
            ASSERT_TRUE(runtime.ConsumeUpload(ticket).IsOk());
        }
    }

    const auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 0u);
    EXPECT_EQ(snapshot.stagingRingRecordCount, 0u);
    EXPECT_LE(snapshot.stagingRingRecordCapacity, kConcurrentUploads);
}

TEST(GpuRuntimeContracts, StagingRingWrapsIntoCanceledGapWithoutReclaimingInFlightRanges) {
    MockDevice device;
    auto runtime = Runtime::Create(CreateDesc{.device = &device,
                                              .stagingRingCapacityBytes = 64,
                                              .stagingRingAlignment = 16})
                       .Unwrap();
    const auto stage = [&](std::uint64_t size) {
        return runtime.StageUpload(UploadPath::StagingCopy, size, "wrap fixture");
    };
    auto first = stage(16);
    auto second = stage(16);
    auto canceled = stage(16);
    auto last = stage(16);
    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(second.IsOk());
    ASSERT_TRUE(canceled.IsOk());
    ASSERT_TRUE(last.IsOk());
    EXPECT_EQ(runtime.GetUploadInfo(last.Unwrap()).Unwrap().stagingOffset, 48U);
    auto full = stage(16);
    ASSERT_TRUE(full.IsErr());
    const auto initial = runtime.CaptureLedgerSnapshot().stagingRing;
    ASSERT_TRUE(initial.lastBackpressure);
    EXPECT_TRUE(initial.lastBackpressure->retryAfterFrontier.IsEmpty());
    EXPECT_EQ(initial.lastBackpressure->largestContiguousBytes, 0U);
    EXPECT_EQ(initial.creationCount, 0U);
    ASSERT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(
                        first.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{10}, 1))
                    .IsOk());
    ASSERT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(
                        second.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{11}, 2))
                    .IsOk());
    ASSERT_TRUE(runtime.FailUpload(canceled.Unwrap()).IsOk());
    auto wrapped = stage(16);
    ASSERT_TRUE(wrapped.IsOk());
    EXPECT_EQ(runtime.GetUploadInfo(wrapped.Unwrap()).Unwrap().stagingOffset, 32U);
    const auto afterWrap = runtime.CaptureLedgerSnapshot().stagingRing;
    EXPECT_EQ(afterWrap.wrapCount, 1U);
    EXPECT_EQ(afterWrap.rollbackReleasedBytes, 16U);
    EXPECT_EQ(afterWrap.submittedBytes, 32U);
    EXPECT_EQ(afterWrap.reservedBytes, 32U);
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{10});
    runtime.CollectRetired();
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRing.submittedBytes, 16U);
    EXPECT_EQ(runtime.GetUploadState(second.Unwrap()).Unwrap(), TicketState::WaitingForGpu);
}

TEST(GpuRuntimeContracts, StagingRangeReservationFollowsResidentProofBeforeReuse) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 64,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto pending = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 48},
        .size = 48,
        .debugName = "pending staging chunk",
    });
    ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
    auto blocked = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "blocked staging chunk",
    });
    ASSERT_TRUE(blocked.IsErr());
    EXPECT_EQ(blocked.GetError().Code(), duct::ErrorCode::OutOfMemory);
    EXPECT_NE(std::string{blocked.GetError().Message()}.find("inFlight=48"), std::string::npos);

    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingRecordCount, 1u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 48u);

    ASSERT_TRUE(runtime
                    .MarkUploadResident(pending.Unwrap(),
                                        UploadVisibilityProof{.synchronousCopyComplete = true})
                    .IsOk());
    snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingRecordCount, 0u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 0u);

    auto reused = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 48},
        .size = 48,
        .debugName = "reused staging chunk",
    });
    ASSERT_TRUE(reused.IsOk()) << reused.GetError().Message();
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRingRecordCount, 1u);
}

TEST(GpuRuntimeContracts, FailedStagingUploadsReleaseRangeOnlyWithoutPendingGpuWork) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 64,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto unsubmitted = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "unsubmitted failure",
    });
    ASSERT_TRUE(unsubmitted.IsOk()) << unsubmitted.GetError().Message();
    ASSERT_TRUE(runtime.FailUpload(unsubmitted.Unwrap()).IsOk());
    ASSERT_TRUE(runtime.FailUpload(unsubmitted.Unwrap()).IsOk());
    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingRecordCount, 0u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 0u);

    auto submitted = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 48},
        .size = 48,
        .debugName = "submitted failure",
    });
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(
                        submitted.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{9}, 1))
                    .IsOk());
    ASSERT_TRUE(runtime.FailUpload(submitted.Unwrap()).IsOk());
    ASSERT_TRUE(runtime.FailUpload(submitted.Unwrap()).IsOk());
    snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingRecordCount, 1u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 48u);

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{9});
    runtime.CollectRetired();
    snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingRecordCount, 0u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 0u);
}

TEST(GpuRuntimeContracts, StaleUploadTicketDoesNotReleaseReusedStagingRange) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 64,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto first = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "first generation",
    });
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(runtime
                    .MarkUploadResident(first.Unwrap(),
                                        UploadVisibilityProof{.synchronousCopyComplete = true})
                    .IsOk());
    ASSERT_TRUE(runtime.ConsumeUpload(first.Unwrap()).IsOk());

    auto second = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "second generation",
    });
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(second.Unwrap().index, first.Unwrap().index);
    EXPECT_NE(second.Unwrap().generation, first.Unwrap().generation);

    EXPECT_TRUE(runtime
                    .MarkUploadResident(first.Unwrap(),
                                        UploadVisibilityProof{.synchronousCopyComplete = true})
                    .IsErr());
    EXPECT_TRUE(runtime.ConsumeUpload(first.Unwrap()).IsErr());
    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingRecordCount, 1u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 32u);

    ASSERT_TRUE(runtime
                    .MarkUploadResident(second.Unwrap(),
                                        UploadVisibilityProof{.synchronousCopyComplete = true})
                    .IsOk());
    snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingRecordCount, 0u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 0u);
}

TEST(GpuRuntimeContracts, UploadBufferCyclesKeepStagingRecordStorageBounded) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 128,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto gpuBuffer = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 32,
        .usage = duct::rhi::BufferUsage::Vertex | duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
    });
    ASSERT_TRUE(gpuBuffer.IsOk()) << gpuBuffer.GetError().Message();

    constexpr std::uint32_t kCycles = 24;
    std::array<std::byte, 32> bytes{};
    for (std::uint32_t cycle = 0; cycle < kCycles; ++cycle) {
        auto upload = runtime.UploadBuffer(BufferUploadRequest{
            .dst = gpuBuffer.Unwrap(),
            .data = bytes,
        });
        ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
        ASSERT_TRUE(runtime.ConsumeUpload(upload.Unwrap()).IsOk());
    }

    const auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 0u);
    EXPECT_EQ(snapshot.stagingRingRecordCount, 0u);
    EXPECT_LE(snapshot.stagingRingRecordCapacity, 1u);
}

TEST(GpuRuntimeContracts, DirectWriteRequiresRetiredLastUseAndComputesNonCoherentFlushRange) {
    MockDevice device;
    device.SetDeviceLimits(duct::rhi::DeviceLimits{
        .nonCoherentAtomSize = 64,
        .bufferCopyOffsetAlignment = 4,
        .bufferCopyRowPitchAlignment = 16,
    });
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto directWithoutLastUse = runtime.StageUpload(UploadDesc{
        .path = UploadPath::DirectWriteDeviceLocalHostVisible,
        .target =
            ResourceSubrange{
                .kind = UploadResourceKind::Buffer,
                .byteOffset = 3,
                .byteSize = 17,
                .resident = true,
            },
        .size = 17,
        .mappingCoherency = duct::rhi::GpuMappingCoherency::ExplicitFlushRequired,
        .debugName = "resident direct write without last-use",
    });
    ASSERT_TRUE(directWithoutLastUse.IsErr());
    EXPECT_NE(
        std::string{directWithoutLastUse.GetError().Message()}.find("explicit last-use progress"),
        std::string::npos);

    auto directBlocked = runtime.StageUpload(UploadDesc{
        .path = UploadPath::DirectWriteDeviceLocalHostVisible,
        .target =
            ResourceSubrange{
                .kind = UploadResourceKind::Buffer,
                .byteOffset = 3,
                .byteSize = 17,
                .lastUse = device.GraphicsRetirementToken({12}).frontier,
                .resident = true,
            },
        .size = 17,
        .mappingCoherency = duct::rhi::GpuMappingCoherency::ExplicitFlushRequired,
        .debugName = "blocked direct write",
    });
    ASSERT_TRUE(directBlocked.IsErr());
    EXPECT_NE(std::string{directBlocked.GetError().Message()}.find(
                  "direct-write update requires retired"),
              std::string::npos);

    auto stagingFallback = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target =
            ResourceSubrange{
                .kind = UploadResourceKind::Buffer,
                .byteOffset = 3,
                .byteSize = 17,
                .lastUse = device.GraphicsRetirementToken({12}).frontier,
                .resident = true,
            },
        .size = 17,
        .debugName = "staging fallback",
    });
    EXPECT_TRUE(stagingFallback.IsOk()) << stagingFallback.GetError().Message();

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{12});
    auto direct = runtime.StageUpload(UploadDesc{
        .path = UploadPath::DirectWriteDeviceLocalHostVisible,
        .target =
            ResourceSubrange{
                .kind = UploadResourceKind::Buffer,
                .byteOffset = 3,
                .byteSize = 17,
                .lastUse = device.GraphicsRetirementToken({12}).frontier,
                .resident = true,
            },
        .size = 17,
        .mappingCoherency = duct::rhi::GpuMappingCoherency::ExplicitFlushRequired,
        .debugName = "retired direct write",
    });
    ASSERT_TRUE(direct.IsOk()) << direct.GetError().Message();
    auto info = runtime.GetUploadInfo(direct.Unwrap());
    ASSERT_TRUE(info.IsOk()) << info.GetError().Message();
    EXPECT_TRUE(info.Unwrap().flushRequired);
    EXPECT_EQ(info.Unwrap().flushOffset, 0u);
    EXPECT_EQ(info.Unwrap().flushSize, 64u);
    EXPECT_TRUE(runtime.MarkUploadResident(direct.Unwrap(), {}).IsErr());
    EXPECT_TRUE(runtime
                    .MarkUploadResident(direct.Unwrap(),
                                        UploadVisibilityProof{
                                            .directWriteVisible = true,
                                            .nonCoherentRangeFlushed = true,
                                            .flushOffset = 64,
                                            .flushSize = 64,
                                        })
                    .IsErr());
    auto resident = runtime.MarkUploadResident(direct.Unwrap(), UploadVisibilityProof{
                                                                    .directWriteVisible = true,
                                                                    .nonCoherentRangeFlushed = true,
                                                                    .flushOffset = 0,
                                                                    .flushSize = 64,
                                                                });
    EXPECT_TRUE(resident.IsOk()) << resident.GetError().Message();
    EXPECT_TRUE(runtime.ConsumeUpload(direct.Unwrap()).IsOk());
}

TEST(GpuRuntimeContracts, ReadbackLeaseOwnsMappedLifetimeAndInvalidatesNonCoherentRange) {
    MockDevice device;
    device.SetDeviceLimits(duct::rhi::DeviceLimits{.nonCoherentAtomSize = 128});
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto readback = runtime.EnqueueReadback(ReadbackDesc{
        .size = 96,
        .mappingCoherency = duct::rhi::GpuMappingCoherency::ExplicitInvalidateRequired,
        .debugName = "readback",
    });
    ASSERT_TRUE(readback.IsOk()) << readback.GetError().Message();
    EXPECT_TRUE(runtime.BeginReadbackAccess(readback.Unwrap()).IsErr());

    EXPECT_TRUE(runtime
                    .SubmitReadback(readback.Unwrap(),
                                    device.GraphicsRetirementToken(GpuProgressValue{4}, 2))
                    .IsOk());
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{4});
    runtime.CollectRetired();

    auto lease = runtime.BeginReadbackAccess(readback.Unwrap());
    ASSERT_TRUE(lease.IsOk()) << lease.GetError().Message();
    EXPECT_TRUE(lease.Unwrap().invalidateRequired);
    EXPECT_EQ(lease.Unwrap().invalidateOffset, 0u);
    EXPECT_EQ(lease.Unwrap().invalidateSize, 128u);
    EXPECT_TRUE(runtime.ConsumeReadback(readback.Unwrap()).IsErr());
    EXPECT_TRUE(runtime.EndReadbackAccess(lease.Unwrap()).IsOk());
    EXPECT_TRUE(runtime.EndReadbackAccess(lease.Unwrap()).IsErr());
}

TEST(GpuRuntimeContracts, TextureUploadLayoutAndOwnershipTransferContractsAreExplicit) {
    MockDevice device;
    device.SetDeviceLimits(duct::rhi::DeviceLimits{
        .bufferCopyOffsetAlignment = 4,
        .bufferCopyRowPitchAlignment = 16,
    });
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto padded = runtime.ValidateTextureUploadLayout(TextureUploadLayoutDesc{
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .width = 3,
        .height = 2,
        .rowPitch = 16,
        .slicePitch = 32,
    });
    ASSERT_TRUE(padded.IsOk()) << padded.GetError().Message();
    EXPECT_EQ(padded.Unwrap().rowPitch, 16u);
    EXPECT_EQ(padded.Unwrap().slicePitch, 32u);
    EXPECT_EQ(padded.Unwrap().copyRowPitch, 16u);
    EXPECT_EQ(padded.Unwrap().copySlicePitch, 32u);
    EXPECT_FALSE(padded.Unwrap().requiresStagingRepack);

    auto tightSource = runtime.ValidateTextureUploadLayout(TextureUploadLayoutDesc{
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .width = 3,
        .height = 2,
    });
    ASSERT_TRUE(tightSource.IsOk()) << tightSource.GetError().Message();
    EXPECT_EQ(tightSource.Unwrap().rowPitch, 12u);
    EXPECT_EQ(tightSource.Unwrap().slicePitch, 24u);
    EXPECT_EQ(tightSource.Unwrap().requiredBytes, 24u);
    EXPECT_EQ(tightSource.Unwrap().copyRowPitch, 16u);
    EXPECT_EQ(tightSource.Unwrap().copySlicePitch, 32u);
    EXPECT_EQ(tightSource.Unwrap().copyRequiredBytes, 32u);
    EXPECT_TRUE(tightSource.Unwrap().requiresStagingRepack);

    auto depth = runtime.ValidateTextureUploadLayout(TextureUploadLayoutDesc{
        .format = duct::rhi::Format::D32_SFloat,
        .width = 1,
        .height = 1,
    });
    ASSERT_TRUE(depth.IsErr());
    EXPECT_NE(std::string{depth.GetError().Message()}.find("depth/stencil"), std::string::npos);

    auto compressed = runtime.ValidateTextureUploadLayout(TextureUploadLayoutDesc{
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .width = 4,
        .height = 4,
        .blockCompressed = true,
        .blockWidth = 4,
        .blockHeight = 4,
        .bytesPerBlock = 16,
    });
    ASSERT_TRUE(compressed.IsErr());
    EXPECT_NE(std::string{compressed.GetError().Message()}.find("block-compressed"),
              std::string::npos);

    auto textureUpload = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target =
            ResourceSubrange{
                .kind = UploadResourceKind::Texture,
                .textureDesc =
                    duct::rhi::TextureDesc{
                        .width = 8,
                        .height = 8,
                        .mipLevels = 4,
                        .arrayLayers = 6,
                        .format = duct::rhi::Format::R8G8B8A8_UNorm,
                        .dimension = duct::rhi::TextureDimension::TextureCube,
                        .usage =
                            duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
                    },
                .subresource = duct::rhi::TextureSubresource{.mipLevel = 2, .arrayLayer = 5},
                .byteSize = 64,
            },
        .size = 64,
        .ownershipTransfer =
            QueueOwnershipTransfer{
                .required = true,
                .sourceQueue = GpuQueueClass::Copy,
                .destinationQueue = GpuQueueClass::Graphics,
                .sourceFamilyIndex = 2,
                .destinationFamilyIndex = 0,
            },
        .debugName = "cube mip upload",
    });
    ASSERT_TRUE(textureUpload.IsOk()) << textureUpload.GetError().Message();
    auto info = runtime.GetUploadInfo(textureUpload.Unwrap());
    ASSERT_TRUE(info.IsOk()) << info.GetError().Message();
    EXPECT_TRUE(info.Unwrap().ownershipTransfer.required);
    EXPECT_EQ(info.Unwrap().ownershipTransfer.sourceFamilyIndex, 2u);
    EXPECT_EQ(info.Unwrap().ownershipTransfer.destinationFamilyIndex, 0u);
}

TEST(GpuRuntimeContracts, RuntimeTextureUploadSupportsPaddedRowsAndConsumedTicketIsNotLeak) {
    MockDevice device;
    device.SetDeviceLimits(duct::rhi::DeviceLimits{
        .bufferCopyOffsetAlignment = 4,
        .bufferCopyRowPitchAlignment = 16,
    });
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto texture = device.CreateTexture(duct::rhi::TextureDesc{
        .width = 3,
        .height = 2,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .debugName = "padded upload texture",
    });
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    std::vector<std::byte> pixels(32, std::byte{0x5a});

    auto upload = runtime.UploadTexture2D(TextureUploadRequest{
        .dst = texture.Unwrap(),
        .width = 3,
        .height = 2,
        .rowPitch = 16,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .data = pixels,
        .debugName = "padded texture upload",
    });
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), TicketState::Resident);
    ASSERT_TRUE(runtime.ConsumeUpload(upload.Unwrap()).IsOk());
    EXPECT_TRUE(runtime.CaptureLeakReport().uploadTickets.empty());
}

TEST(GpuRuntimeContracts, RuntimeTextureUploadRepacksTightSourceRowsForAlignedCopy) {
    MockDevice device;
    device.SetDeviceLimits(duct::rhi::DeviceLimits{
        .bufferCopyOffsetAlignment = 4,
        .bufferCopyRowPitchAlignment = 16,
    });
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto texture = device.CreateTexture(duct::rhi::TextureDesc{
        .width = 3,
        .height = 2,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .debugName = "tight source upload texture",
    });
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    std::array<std::byte, 24> pixels{};
    for (std::size_t index = 0; index < pixels.size(); ++index) {
        pixels[index] = static_cast<std::byte>(index + 1U);
    }

    auto upload = runtime.UploadTexture2D(TextureUploadRequest{
        .dst = texture.Unwrap(),
        .width = 3,
        .height = 2,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .data = pixels,
        .debugName = "tight source texture upload",
    });
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    auto info = runtime.GetUploadInfo(upload.Unwrap());
    ASSERT_TRUE(info.IsOk()) << info.GetError().Message();
    EXPECT_EQ(info.Unwrap().size, 32u);
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), TicketState::Resident);
    ASSERT_TRUE(runtime.ConsumeUpload(upload.Unwrap()).IsOk());

    const auto& storage = device.GetTextureStorage(texture.Unwrap());
    ASSERT_GE(storage.size(), pixels.size());
    EXPECT_TRUE(std::equal(pixels.begin(), pixels.end(), storage.begin()));
}

TEST(GpuRuntimeContracts, UploadSubmissionDiagnosticsSeparateDirectWritesFromBlockingCopies) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto directBuffer = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 16,
        .usage = duct::rhi::BufferUsage::Uniform,
        .memoryUsage = duct::rhi::MemoryUsage::CpuToGpu,
    });
    ASSERT_TRUE(directBuffer.IsOk()) << directBuffer.GetError().Message();
    auto gpuBuffer = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 16,
        .usage = duct::rhi::BufferUsage::Vertex | duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
    });
    ASSERT_TRUE(gpuBuffer.IsOk()) << gpuBuffer.GetError().Message();

    std::array<std::byte, 16> bytes{};
    auto directUpload = runtime.UploadBuffer(BufferUploadRequest{
        .dst = directBuffer.Unwrap(),
        .data = bytes,
    });
    ASSERT_TRUE(directUpload.IsOk()) << directUpload.GetError().Message();
    ASSERT_TRUE(runtime.ConsumeUpload(directUpload.Unwrap()).IsOk());

    auto stagingUpload = runtime.UploadBuffer(BufferUploadRequest{
        .dst = gpuBuffer.Unwrap(),
        .data = bytes,
    });
    ASSERT_TRUE(stagingUpload.IsOk()) << stagingUpload.GetError().Message();
    ASSERT_TRUE(runtime.ConsumeUpload(stagingUpload.Unwrap()).IsOk());

    const auto diagnostics = runtime.CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(diagnostics.directWriteOperationCount, 1U);
    EXPECT_EQ(diagnostics.directWriteBytes, bytes.size());
    EXPECT_EQ(diagnostics.stagingCopyOperationCount, 1U);
    EXPECT_EQ(diagnostics.stagingCopyBytes, bytes.size());
    EXPECT_EQ(diagnostics.blockingSubmissionCount, 1U);
    EXPECT_GT(diagnostics.blockingSubmissionNanoseconds, 0U);
    EXPECT_EQ(diagnostics.maxCopyOperationsPerSubmission, 1U);
}

static_assert(!std::is_copy_constructible_v<UploadBatch>);
static_assert(!std::is_copy_assignable_v<UploadBatch>);
static_assert(std::is_move_constructible_v<UploadBatch>);
static_assert(std::is_move_assignable_v<UploadBatch>);

TEST(GpuRuntimeUploadBatch, EmptySubmitIsTerminalWithoutRhiSubmission) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();
    auto batchResult = runtime.BeginUploadBatch("empty");
    ASSERT_TRUE(batchResult.IsOk()) << batchResult.GetError().Message();
    auto batch = std::move(batchResult).Unwrap();

    auto submit = runtime.SubmitUploadBatch(batch);

    ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();
    EXPECT_EQ(submit.Unwrap().copyOperationCount, 0u);
    EXPECT_EQ(batch.GetState(), UploadBatchState::Submitted);
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 0u);
    EXPECT_TRUE(runtime.SubmitUploadBatch(batch).IsErr());
    EXPECT_TRUE(runtime.AbortUploadBatch(batch).IsErr());
}

TEST(GpuRuntimeUploadBatch, VolumeAcceptsLogicalTailAndRejectsOutOfBoundsZ) {
    using namespace duct::rhi;
    MockDevice device;
    auto created = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto& runtime = created.Unwrap();
    auto image = device.CreateTexture({.width = 5,
                                       .height = 3,
                                       .depth = 5,
                                       .format = Format::R8G8B8A8_UNorm,
                                       .dimension = TextureDimension::Texture3D,
                                       .usage = TextureUsage::TransferDst});
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    auto opened = runtime.BeginUploadBatch("volume upload");
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    auto& batch = opened.Unwrap();
    const std::array<std::byte, 64> bytes{};
    TextureUploadRequest request{.dst = image.Unwrap(),
                                 .destinationOffsetZ = 4,
                                 .width = 2,
                                 .height = 2,
                                 .depth = 2,
                                 .rowPitch = 16,
                                 .slicePitch = 40,
                                 .format = Format::R8G8B8A8_UNorm,
                                 .data = bytes};
    EXPECT_TRUE(runtime.QueueUpload(batch, request).IsErr());
    request.destinationOffsetZ = 3;
    request.data = std::span{bytes}.first(63);
    EXPECT_TRUE(runtime.QueueUpload(batch, request).IsErr());
    request.data = bytes;
    const auto queued = runtime.QueueUpload(batch, request);
    ASSERT_TRUE(queued.IsOk()) << queued.GetError().Message();
    EXPECT_TRUE(runtime.UploadTexture2D(request).IsErr());
    EXPECT_TRUE(runtime.AbortUploadBatch(batch).IsOk());
    device.DestroyTexture(image.Unwrap());
}

TEST(GpuRuntimeUploadBatch, MeasuresAdmittedCopiesIncludingAlignmentAndOversizeRows) {
    using namespace duct;
    MockDevice device;
    device.SetDeviceLimits(
        rhi::DeviceLimits{.bufferCopyOffsetAlignment = 64, .bufferCopyRowPitchAlignment = 16});
    auto gpu = Runtime::Create(CreateDesc{.device = &device, .stagingRingAlignment = 16}).Unwrap();
    const auto buffer =
        device.CreateBuffer({.size = 8, .usage = rhi::BufferUsage::TransferDst}).Unwrap();
    const auto texture = device
                             .CreateTexture({.width = 5,
                                             .height = 2,
                                             .format = rhi::Format::R8G8B8A8_UNorm,
                                             .usage = rhi::TextureUsage::TransferDst})
                             .Unwrap();
    std::array<std::byte, 40> pixels{};
    const BufferUploadRequest word{.dst = buffer, .data = std::span(pixels).first(4)};
    const TextureUploadRequest image{.dst = texture,
                                     .width = 5,
                                     .height = 2,
                                     .format = rhi::Format::R8G8B8A8_UNorm,
                                     .data = pixels};
    auto batch = gpu.BeginUploadBatch().Unwrap();
    EXPECT_EQ(gpu.MeasureUploadBatch(batch).Unwrap(), 0U);
    ASSERT_TRUE(gpu.QueueUpload(batch, word).IsOk());
    EXPECT_EQ(gpu.MeasureUploadBatch(batch).Unwrap(), 4U);
    ASSERT_TRUE(gpu.QueueUpload(batch, image).IsOk());
    // 4 bytes, then 60 bytes of placement padding and two 32-byte rows.
    EXPECT_EQ(gpu.MeasureUploadBatch(batch).Unwrap(), 128U);
    ASSERT_TRUE(gpu.QueueUpload(batch, word).IsOk());
    EXPECT_EQ(gpu.MeasureUploadBatch(batch).Unwrap(), 132U);
    EXPECT_TRUE(gpu.QueueUpload(
                       batch, BufferUploadRequest{.dst = buffer, .dstOffset = 8, .data = word.data})
                    .IsErr());
    EXPECT_EQ(gpu.MeasureUploadBatch(batch).Unwrap(), 132U);
    ASSERT_TRUE(gpu.AbortUploadBatch(batch).IsOk());
    EXPECT_TRUE(gpu.MeasureUploadBatch(batch).IsErr());

    const std::array<gpu_runtime::UploadSource, 1> source{image};
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto fresh = gpu.BeginUploadBatch().Unwrap();
        auto deferred = gpu.QueueUploadPrefix(fresh, source, {}, 8, false).Unwrap();
        EXPECT_EQ(deferred.offset, 0U);
        EXPECT_EQ(gpu.MeasureUploadBatch(fresh).Unwrap(), 0U);
        auto admitted = gpu.QueueUploadPrefix(fresh, source, deferred, 8, true).Unwrap();
        EXPECT_EQ(admitted.offset, 1U);
        EXPECT_FALSE(admitted.complete);
        EXPECT_EQ(gpu.MeasureUploadBatch(fresh).Unwrap(), 32U);
        auto stopped = gpu.QueueUploadPrefix(fresh, source, admitted, 8, true).Unwrap();
        EXPECT_EQ(stopped.offset, admitted.offset);
        EXPECT_EQ(gpu.MeasureUploadBatch(fresh).Unwrap(), 32U);
        ASSERT_TRUE(gpu.AbortUploadBatch(fresh).IsOk());
    }
    device.DestroyTexture(texture);
    device.DestroyBuffer(buffer);
}

TEST(GpuRuntimeUploadBatch, OwnsQueuedDataAndSubmitsMixedCopiesOnce) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto bufferResult = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 4,
        .usage = duct::rhi::BufferUsage::TransferSrc | duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
    });
    ASSERT_TRUE(bufferResult.IsOk()) << bufferResult.GetError().Message();
    const auto buffer = std::move(bufferResult).Unwrap();
    auto textureResult = device.CreateTexture(duct::rhi::TextureDesc{
        .width = 1,
        .height = 1,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
    });
    ASSERT_TRUE(textureResult.IsOk()) << textureResult.GetError().Message();
    const auto texture = std::move(textureResult).Unwrap();

    auto batchResult = runtime.BeginUploadBatch("mixed");
    ASSERT_TRUE(batchResult.IsOk()) << batchResult.GetError().Message();
    auto batch = std::move(batchResult).Unwrap();
    std::array<std::byte, 4> bufferBytes{std::byte{0x01}, std::byte{0x02}, std::byte{0x03},
                                         std::byte{0x04}};
    std::array<std::byte, 4> textureBytes{std::byte{0x11}, std::byte{0x12}, std::byte{0x13},
                                          std::byte{0x14}};
    ASSERT_TRUE(runtime
                    .QueueUpload(batch,
                                 BufferUploadRequest{
                                     .dst = buffer,
                                     .data = bufferBytes,
                                 })
                    .IsOk());
    ASSERT_TRUE(runtime
                    .QueueUpload(batch,
                                 TextureUploadRequest{
                                     .dst = texture,
                                     .width = 1,
                                     .height = 1,
                                     .format = duct::rhi::Format::R8G8B8A8_UNorm,
                                     .data = textureBytes,
                                 })
                    .IsOk());
    bufferBytes.fill(std::byte{0});
    textureBytes.fill(std::byte{0});

    auto submit = runtime.SubmitUploadBatch(batch);

    ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();
    EXPECT_EQ(submit.Unwrap().copyOperationCount, 2u);
    EXPECT_EQ(submit.Unwrap().uploadedBytes, 8u);
    ASSERT_EQ(submit.Unwrap().tickets.size(), 2u);
    ASSERT_EQ(batch.GetTickets().size(), 2u);
    for (const auto ticket : submit.Unwrap().tickets) {
        auto state = runtime.GetUploadState(ticket);
        ASSERT_TRUE(state.IsOk()) << state.GetError().Message();
        EXPECT_EQ(state.Unwrap(), TicketState::Resident);
    }
    ASSERT_TRUE(runtime.ConsumeUploadBatch(batch).IsOk());
    EXPECT_TRUE(runtime.ConsumeUploadBatch(batch).IsErr());
    for (const auto ticket : submit.Unwrap().tickets) {
        auto state = runtime.GetUploadState(ticket);
        ASSERT_TRUE(state.IsOk()) << state.GetError().Message();
        EXPECT_EQ(state.Unwrap(), TicketState::Consumed);
    }
    EXPECT_EQ(batch.GetState(), UploadBatchState::Submitted);
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 1u);
    const auto& textureStorage = device.GetTextureStorage(texture);
    ASSERT_GE(textureStorage.size(), 4u);
    EXPECT_EQ(std::vector<std::byte>(textureStorage.begin(), textureStorage.begin() + 4),
              (std::vector<std::byte>{std::byte{0x11}, std::byte{0x12}, std::byte{0x13},
                                      std::byte{0x14}}));

    auto readbackResult = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 4,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuToCpu,
    });
    ASSERT_TRUE(readbackResult.IsOk()) << readbackResult.GetError().Message();
    const auto readback = std::move(readbackResult).Unwrap();
    ASSERT_TRUE(device.CopyBuffer(buffer, readback, 0, 0, 4).IsOk());
    std::array<std::byte, 4> actual{};
    ASSERT_TRUE(device.ReadBuffer(readback, 0, actual).IsOk());
    EXPECT_EQ(actual, (std::array<std::byte, 4>{std::byte{0x01}, std::byte{0x02}, std::byte{0x03},
                                                std::byte{0x04}}));

    const auto diagnostics = runtime.CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(diagnostics.stagingCopyOperationCount, 2u);
    EXPECT_EQ(diagnostics.stagingCopyBytes, 8u);
    EXPECT_EQ(diagnostics.blockingSubmissionCount, 1u);
    EXPECT_EQ(diagnostics.maxCopyOperationsPerSubmission, 2u);
}

TEST(GpuRuntimeUploadBatch, AbortAndSubmissionFailureAreExactlyOnceTerminalStates) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();
    auto bufferResult = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 4,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
    });
    ASSERT_TRUE(bufferResult.IsOk()) << bufferResult.GetError().Message();
    const auto buffer = std::move(bufferResult).Unwrap();
    const std::array<std::byte, 4> bytes{};

    auto abortedResult = runtime.BeginUploadBatch("aborted");
    ASSERT_TRUE(abortedResult.IsOk()) << abortedResult.GetError().Message();
    auto aborted = std::move(abortedResult).Unwrap();
    ASSERT_TRUE(
        runtime.QueueUpload(aborted, BufferUploadRequest{.dst = buffer, .data = bytes}).IsOk());
    ASSERT_TRUE(runtime.AbortUploadBatch(aborted).IsOk());
    EXPECT_EQ(aborted.GetState(), UploadBatchState::Aborted);
    EXPECT_TRUE(runtime.AbortUploadBatch(aborted).IsErr());
    EXPECT_TRUE(runtime.SubmitUploadBatch(aborted).IsErr());
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 0u);

    auto failedResult = runtime.BeginUploadBatch("failed");
    ASSERT_TRUE(failedResult.IsOk()) << failedResult.GetError().Message();
    auto failed = std::move(failedResult).Unwrap();
    ASSERT_TRUE(
        runtime.QueueUpload(failed, BufferUploadRequest{.dst = buffer, .data = bytes}).IsOk());
    device.SetFailNextCopyBatch(true);
    EXPECT_TRUE(runtime.SubmitUploadBatch(failed).IsErr());
    EXPECT_EQ(failed.GetState(), UploadBatchState::Failed);
    ASSERT_EQ(failed.GetTickets().size(), 1u);
    auto failedTicketState = runtime.GetUploadState(failed.GetTickets().front());
    ASSERT_TRUE(failedTicketState.IsOk()) << failedTicketState.GetError().Message();
    EXPECT_EQ(failedTicketState.Unwrap(), TicketState::Failed);
    EXPECT_TRUE(runtime.SubmitUploadBatch(failed).IsErr());
    EXPECT_TRUE(runtime.AbortUploadBatch(failed).IsErr());
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 1u);
}

TEST(GpuRuntimeUploadBatch, StagingSubmissionFailureRollsBackStagedTicketsAndKeepsPrimaryError) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto bufferResult = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 8,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
    });
    ASSERT_TRUE(bufferResult.IsOk()) << bufferResult.GetError().Message();
    const auto buffer = bufferResult.Unwrap();
    const std::array<std::byte, 4> bytes{};

    const auto queueTwoCopies = [&](UploadBatch& batch) {
        EXPECT_TRUE(
            runtime.QueueUpload(batch, BufferUploadRequest{.dst = buffer, .data = bytes}).IsOk());
        EXPECT_TRUE(
            runtime
                .QueueUpload(batch,
                             BufferUploadRequest{.dst = buffer, .dstOffset = 4, .data = bytes})
                .IsOk());
    };
    const auto expectStagingFailure =
        [&](UploadBatch& batch, duct::Result<duct::gpu_runtime::UploadBatchCompletion> submit,
            std::string_view expectedContext) {
            ASSERT_TRUE(submit.IsErr());
            EXPECT_EQ(submit.GetError().Code(), duct::ErrorCode::InvalidData);
            EXPECT_NE(std::string(submit.GetError().Message()).find("mock: "), std::string::npos);
            bool sawContext = false;
            for (const auto& context : submit.GetError().Contexts()) {
                sawContext |= context.message == expectedContext;
            }
            EXPECT_TRUE(sawContext) << "missing context: " << expectedContext;
            EXPECT_EQ(batch.GetState(), UploadBatchState::Failed);
            ASSERT_EQ(batch.GetTickets().size(), 2u);
            for (const auto ticket : batch.GetTickets()) {
                auto state = runtime.GetUploadState(ticket);
                ASSERT_TRUE(state.IsOk()) << state.GetError().Message();
                EXPECT_EQ(state.Unwrap(), TicketState::Failed);
            }
            const auto snapshot = runtime.CaptureLedgerSnapshot();
            EXPECT_EQ(snapshot.uploadTicketCount, 0u);
            EXPECT_EQ(snapshot.stagingRingRecordCount, 0u);
            EXPECT_EQ(snapshot.stagingRingInFlightBytes, 0u);
        };

    {
        auto batchResult = runtime.BeginUploadBatch("staging create failure");
        ASSERT_TRUE(batchResult.IsOk()) << batchResult.GetError().Message();
        auto batch = std::move(batchResult).Unwrap();
        queueTwoCopies(batch);
        device.SetFailNextCreateBuffer(true);
        expectStagingFailure(batch, runtime.SubmitUploadBatch(batch),
                             "GpuRuntime::SubmitUploadBatch: staging creation failed");
    }
    {
        auto batchResult = runtime.BeginUploadBatch("staging write failure");
        ASSERT_TRUE(batchResult.IsOk()) << batchResult.GetError().Message();
        auto batch = std::move(batchResult).Unwrap();
        queueTwoCopies(batch);
        device.SetFailNextWriteBuffer(true);
        expectStagingFailure(batch, runtime.SubmitUploadBatch(batch),
                             "GpuRuntime::SubmitUploadBatch: staging write failed");
    }
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 0u);

    auto recycled = runtime.StageUpload(UploadPath::StagingCopy, 32, "recycled after failed batch");
    ASSERT_TRUE(recycled.IsOk()) << recycled.GetError().Message();
    EXPECT_EQ(runtime.GetUploadState(recycled.Unwrap()).Unwrap(), TicketState::Staged);
    auto recycledInfo = runtime.GetUploadInfo(recycled.Unwrap());
    ASSERT_TRUE(recycledInfo.IsOk()) << recycledInfo.GetError().Message();
    EXPECT_EQ(recycledInfo.Unwrap().stagingAllocatedBytes, 256u);
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().uploadTicketCount, 1u);
}

TEST(GpuRuntimeUploadBatch, MoveInvalidatesSourceAndPreservesOpenBatch) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();
    auto batchResult = runtime.BeginUploadBatch("move");
    ASSERT_TRUE(batchResult.IsOk()) << batchResult.GetError().Message();
    auto source = std::move(batchResult).Unwrap();

    auto destination = std::move(source);

    EXPECT_EQ(source.GetState(), UploadBatchState::Invalid);
    EXPECT_EQ(destination.GetState(), UploadBatchState::Open);
    EXPECT_TRUE(runtime.SubmitUploadBatch(source).IsErr());
    EXPECT_TRUE(runtime.AbortUploadBatch(destination).IsOk());
}

TEST(GpuRuntimeUploadBatch, FrameCopyCancellationDoesNotReleasePreviouslySubmittedSlices) {
    using namespace duct;
    MockDevice device;
    auto runtime =
        Runtime::Create(
            {.device = &device, .stagingRingCapacityBytes = 64, .stagingRingAlignment = 4})
            .Unwrap();
    const auto target =
        device.CreateBuffer({.size = 128, .usage = rhi::BufferUsage::TransferDst}).Unwrap();
    const std::array<std::byte, 48> source{};
    auto first = runtime.BeginUploadBatch("first graphics frame").Unwrap();
    ASSERT_TRUE(runtime.QueueUpload(first, {.dst = target, .data = source}).IsOk());
    auto prepared = runtime.PrepareFrameUploads(first, 64);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    EXPECT_EQ(prepared.Unwrap().status, gpu_runtime::FrameUploadStatus::Complete);
    EXPECT_EQ(prepared.Unwrap().footprintBytes, 48U);
    ASSERT_EQ(prepared.Unwrap().plan.Copies().size(), 1U);
    tests::rendering::MockCommandList commands;
    ASSERT_TRUE(runtime.EncodeFrameUploads(prepared.Unwrap().plan, commands).IsOk());
    const auto progress = rhi::GpuProgressValue{10};
    device.MarkSubmittedGpuProgressForTest(progress);
    ASSERT_TRUE(runtime
                    .SubmitFrameUploads(std::move(prepared.Unwrap().plan),
                                        device.GraphicsRetirementToken(progress, 1))
                    .IsOk());
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRing.submittedBytes, 48U);

    auto next = runtime.BeginUploadBatch("second graphics frame").Unwrap();
    ASSERT_TRUE(runtime.QueueUpload(next, {.dst = target, .dstOffset = 48, .data = source}).IsOk());
    auto limited = runtime.PrepareFrameUploads(next, 64);
    ASSERT_TRUE(limited.IsOk()) << FormatError(limited.GetError());
    EXPECT_EQ(limited.Unwrap().status, gpu_runtime::FrameUploadStatus::RingBusy);
    EXPECT_EQ(limited.Unwrap().retryAfterFrontier,
              device.GraphicsRetirementToken(progress).frontier);
    EXPECT_EQ(limited.Unwrap().footprintBytes, 16U);
    runtime.CancelFrameUploads(std::move(limited.Unwrap().plan));
    const auto ring = runtime.CaptureLedgerSnapshot().stagingRing;
    EXPECT_EQ(ring.reservedBytes, 0U);
    EXPECT_EQ(ring.submittedBytes, 48U);
    EXPECT_EQ(ring.rollbackReleasedBytes, 16U);
    EXPECT_EQ(ring.creationCount, 1U);
    EXPECT_EQ(runtime.CaptureUploadSubmissionDiagnostics().blockingSubmissionCount, 0U);

    device.MarkCompletedGpuProgressForTest(progress);
    runtime.CollectRetired();
    auto retried = runtime.PrepareFrameUploads(next, 64);
    ASSERT_TRUE(retried.IsOk()) << FormatError(retried.GetError());
    EXPECT_EQ(retried.Unwrap().status, gpu_runtime::FrameUploadStatus::Complete);
    EXPECT_EQ(retried.Unwrap().footprintBytes, 48U);
    runtime.CancelFrameUploads(std::move(retried.Unwrap().plan));
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRing.occupiedBytes, 0U);
}

TEST(GpuRuntimeUploadBatch, CopyReceiptRetainsOnlyItsSharesWhenGraphicsAborts) {
    using namespace duct;
    MockDevice device;
    auto runtime =
        Runtime::Create(
            {.device = &device, .stagingRingCapacityBytes = 64, .stagingRingAlignment = 4})
            .Unwrap();
    const auto target =
        device.CreateBuffer({.size = 64, .usage = rhi::BufferUsage::TransferDst}).Unwrap();
    const std::array<std::byte, 16> bytes{};
    auto batch = runtime.BeginUploadBatch("shared frame copy budget").Unwrap();
    for (const auto offset : {0U, 16U, 32U}) {
        ASSERT_TRUE(
            runtime.QueueUpload(batch, {.dst = target, .dstOffset = offset, .data = bytes}).IsOk());
    }
    auto preparation = runtime.PrepareFrameUploads(batch, 48).Unwrap();
    ASSERT_EQ(preparation.status, gpu_runtime::FrameUploadStatus::Complete);
    const std::array<std::uint8_t, 3> mask{1, 0, 1};
    auto copy = runtime.SplitCopyQueueUploads(preparation.plan, mask);
    ASSERT_TRUE(copy.IsOk()) << FormatError(copy.GetError());
    ASSERT_EQ(copy.Unwrap().Copies().size(), 2U);
    ASSERT_EQ(preparation.plan.Copies().size(), 1U);
    tests::rendering::MockCommandList recorded;
    ASSERT_TRUE(
        runtime.EncodeFrameUploads(copy.Unwrap(), recorded, rhi::GpuQueueClass::Copy).IsOk());
    ASSERT_TRUE(runtime.EncodeFrameUploads(preparation.plan, recorded).IsOk());
    device.MarkSubmittedCopyForTest(4);
    const auto point =
        rhi::FrontierAt({rhi::GpuQueueClass::Copy, 4, device.QueueDeviceGeneration()});
    ASSERT_TRUE(runtime.SubmitFrameUploads(std::move(copy.Unwrap()), {.frontier = point}).IsOk());
    runtime.CancelFrameUploads(std::move(preparation.plan));

    const auto prefix = runtime.CaptureLedgerSnapshot().stagingRing;
    EXPECT_EQ(prefix.submittedBytes, 32U);
    EXPECT_EQ(prefix.reservedBytes, 0U);
    EXPECT_EQ(prefix.rollbackReleasedBytes, 16U);
    device.MarkCompletedGpuProgressForTest({100});
    runtime.CollectRetired();
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRing.submittedBytes, 32U);
    device.MarkCompletedCopyForTest(4);
    runtime.CollectRetired();
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRing.occupiedBytes, 0U);
}

TEST(GpuRuntimeUploadBatch, StreamsThreeAndAHalfChunksThroughBothEntrypoints) {
    using namespace duct;
    constexpr std::size_t cap = 1U << 20;
    constexpr std::size_t size = cap * 7 / 2;
    constexpr std::size_t offset = 64;
    for (const bool batched : {false, true}) {
        SCOPED_TRACE(batched);
        MockDevice device;
        std::vector<std::uint64_t> allocations;
        auto runtimeResult =
            Runtime::Create(CreateDesc{.device = &device,
                                       .stagingRingCapacityBytes = cap,
                                       .uploadStagingAllocationProbe = [&](const auto& desc) {
                                           allocations.push_back(desc.size);
                                           EXPECT_LE(desc.size, cap);
                                           return Result<void>::Ok();
                                       }});
        ASSERT_TRUE(runtimeResult.IsOk()) << FormatError(runtimeResult.GetError());
        auto& runtime = runtimeResult.Unwrap();
        const auto destination = device
                                     .CreateBuffer({.size = size + offset,
                                                    .usage = rhi::BufferUsage::TransferSrc |
                                                             rhi::BufferUsage::TransferDst,
                                                    .memoryUsage = rhi::MemoryUsage::GpuOnly})
                                     .Unwrap();
        std::vector<std::byte> source(size);
        for (std::size_t i = 0; i < source.size(); ++i)
            source[i] = static_cast<std::byte>((i ^ (i >> 11U) ^ (i >> 20U)) & 255U);
        const BufferUploadRequest request{.dst = destination, .dstOffset = offset, .data = source};
        if (batched) {
            auto batch = runtime.BeginUploadBatch("large buffer").Unwrap();
            ASSERT_TRUE(runtime.QueueUpload(batch, request).IsOk());
            const auto submitted = runtime.SubmitUploadBatch(batch);
            ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
            EXPECT_EQ(submitted.Unwrap().copyOperationCount, 4U);
            EXPECT_EQ(submitted.Unwrap().uploadedBytes, size);
            ASSERT_EQ(submitted.Unwrap().tickets.size(), 1U);
            ASSERT_TRUE(runtime.ConsumeUploadBatch(batch).IsOk());
        } else {
            const auto ticket = runtime.UploadBuffer(request);
            ASSERT_TRUE(ticket.IsOk()) << FormatError(ticket.GetError());
            EXPECT_EQ(runtime.GetUploadInfo(ticket.Unwrap()).Unwrap().size, size);
            ASSERT_TRUE(runtime.ConsumeUpload(ticket.Unwrap()).IsOk());
        }
        EXPECT_EQ(allocations, (std::vector<std::uint64_t>{cap}));
        const auto diagnostics = runtime.CaptureUploadSubmissionDiagnostics();
        EXPECT_EQ(diagnostics.blockingSubmissionCount, 4U);
        EXPECT_EQ(diagnostics.stagingCopyOperationCount, 4U);
        EXPECT_EQ(diagnostics.maxCopyOperationsPerSubmission, 1U);
        EXPECT_EQ(diagnostics.stagingCopyBytes, size);
        const auto readback = device
                                  .CreateBuffer({.size = size,
                                                 .usage = rhi::BufferUsage::TransferDst,
                                                 .memoryUsage = rhi::MemoryUsage::GpuToCpu})
                                  .Unwrap();
        ASSERT_TRUE(device.CopyBuffer(destination, readback, offset, 0, size).IsOk());
        std::vector<std::byte> actual(size);
        ASSERT_TRUE(device.ReadBuffer(readback, 0, actual).IsOk());
        EXPECT_TRUE(actual == source);
    }
}

TEST(GpuRuntimeUploadBatch, PreservesCompressedRowsAndVolumeSlicesAcrossMixedChunks) {
    using namespace duct;
    constexpr std::size_t cap = 1U << 20;
    constexpr std::uint32_t width = 1024, bcHeight = 1044, volumeHeight = 300;
    constexpr std::uint32_t depth = 2;
    constexpr auto bc = rhi::Format::BC7_UNorm;
    constexpr auto rgba = rhi::Format::R8G8B8A8_UNorm;
    const auto block = rhi::FormatBlockLayout(bc);
    const auto bcBytes = block.RowBytes(width) * block.Rows(bcHeight);
    constexpr std::size_t volumeBytes = width * volumeHeight * depth * 4U;
    constexpr std::size_t bufferBytes = cap * 5 / 4;
    const auto pattern = [](std::size_t bytes, unsigned seed) {
        std::vector<std::byte> data(bytes);
        for (std::size_t i = 0; i < bytes; ++i)
            data[i] = static_cast<std::byte>((i ^ (i >> 10U) ^ (i >> 18U) ^ seed) & 255U);
        return data;
    };
    MockDevice device;
    unsigned stagingAllocations = 0;
    auto runtime = Runtime::Create(CreateDesc{.device = &device,
                                              .stagingRingCapacityBytes = cap,
                                              .uploadStagingAllocationProbe =
                                                  [&](const auto& desc) {
                                                      ++stagingAllocations;
                                                      EXPECT_EQ(desc.size, cap);
                                                      return Result<void>::Ok();
                                                  }})
                       .Unwrap();
    auto batch = runtime.BeginUploadBatch("mixed large copies").Unwrap();
    const auto first =
        device.CreateBuffer({.size = bufferBytes, .usage = rhi::BufferUsage::TransferDst}).Unwrap();
    const auto second =
        device.CreateBuffer({.size = bufferBytes, .usage = rhi::BufferUsage::TransferDst}).Unwrap();
    const auto bcTexture = device
                               .CreateTexture({.width = width,
                                               .height = bcHeight,
                                               .format = bc,
                                               .usage = rhi::TextureUsage::TransferDst})
                               .Unwrap();
    const auto volume = device
                            .CreateTexture({.width = width,
                                            .height = volumeHeight,
                                            .depth = depth + 1,
                                            .format = rgba,
                                            .dimension = rhi::TextureDimension::Texture3D,
                                            .usage = rhi::TextureUsage::TransferDst})
                            .Unwrap();
    const auto a = pattern(bufferBytes, 0xa1), b = pattern(bufferBytes, 0xb2);
    const auto compressed = pattern(bcBytes, 0xc3), voxels = pattern(volumeBytes, 0xd4);
    ASSERT_TRUE(runtime.QueueUpload(batch, BufferUploadRequest{.dst = first, .data = a}).IsOk());
    ASSERT_TRUE(runtime
                    .QueueUpload(batch, TextureUploadRequest{.dst = bcTexture,
                                                             .width = width,
                                                             .height = bcHeight,
                                                             .format = bc,
                                                             .data = compressed})
                    .IsOk());
    ASSERT_TRUE(runtime.QueueUpload(batch, BufferUploadRequest{.dst = second, .data = b}).IsOk());
    ASSERT_TRUE(runtime
                    .QueueUpload(batch, TextureUploadRequest{.dst = volume,
                                                             .destinationOffsetZ = 1,
                                                             .width = width,
                                                             .height = volumeHeight,
                                                             .depth = depth,
                                                             .format = rgba,
                                                             .data = voxels})
                    .IsOk());
    const auto submitted = runtime.SubmitUploadBatch(batch);
    ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
    EXPECT_EQ(stagingAllocations, 1U);
    EXPECT_EQ(submitted.Unwrap().uploadedBytes, 2U * bufferBytes + bcBytes + volumeBytes);
    EXPECT_EQ(submitted.Unwrap().tickets.size(), 4U);
    const auto stats = runtime.CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(stats.stagingCopyBytes, submitted.Unwrap().uploadedBytes);
    EXPECT_EQ(stats.stagingCopyOperationCount, submitted.Unwrap().copyOperationCount);
    EXPECT_EQ(stats.blockingSubmissionCount, device.GetCopyBatchSubmissionCount());
    EXPECT_GT(stats.blockingSubmissionCount, 3U);
    EXPECT_GT(stats.maxCopyOperationsPerSubmission, 1U);
    EXPECT_TRUE(device.GetTextureStorage(bcTexture) == compressed);
    const auto& storage = device.GetTextureStorage(volume);
    ASSERT_EQ(storage.size(), volumeBytes + volumeBytes / depth);
    EXPECT_TRUE(std::ranges::equal(voxels, std::span(storage).last(volumeBytes)));
    ASSERT_TRUE(runtime.ConsumeUploadBatch(batch).IsOk());
}

TEST(GpuRuntimeUploadBatch, SecondChunkFailureNeverPublishesAnyTicket) {
    using namespace duct;
    constexpr std::size_t cap = 1U << 20;
    MockDevice device;
    auto runtime = Runtime::Create({.device = &device, .stagingRingCapacityBytes = cap}).Unwrap();
    auto batch = runtime.BeginUploadBatch("second chunk failure").Unwrap();
    const auto first =
        device.CreateBuffer({.size = cap, .usage = rhi::BufferUsage::TransferDst}).Unwrap();
    const auto second =
        device.CreateBuffer({.size = 2 * cap, .usage = rhi::BufferUsage::TransferDst}).Unwrap();
    const std::vector<std::byte> data(2 * cap, std::byte{0xa5});
    ASSERT_TRUE(runtime
                    .QueueUpload(batch, BufferUploadRequest{.dst = first,
                                                            .data = std::span(data).first(cap)})
                    .IsOk());
    ASSERT_TRUE(
        runtime.QueueUpload(batch, BufferUploadRequest{.dst = second, .data = data}).IsOk());
    device.SetFailCopyBatchNumber(2U);
    const auto result = runtime.SubmitUploadBatch(batch);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_NE(FormatError(result.GetError()).find("chunk 2"), std::string::npos);
    EXPECT_EQ(batch.GetState(), UploadBatchState::Failed);
    ASSERT_EQ(batch.GetTickets().size(), 2U);
    for (auto ticket : batch.GetTickets()) {
        const auto info = runtime.GetUploadInfo(ticket).Unwrap();
        EXPECT_EQ(info.state, TicketState::Failed);
        EXPECT_FALSE(info.targetResidencyPublished);
    }
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 2U);
    const auto diagnostics = runtime.CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(diagnostics.blockingSubmissionCount, 1U);
    EXPECT_EQ(diagnostics.stagingCopyOperationCount, 1U);
    EXPECT_EQ(diagnostics.stagingCopyBytes, cap);
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().uploadTicketCount, 0U);
}

TEST(GpuRuntimeUploadBatch, RejectsInvalidRangesAndAStagingBudgetSmallerThanOneTextureRow) {
    using namespace duct;
    MockDevice device;
    auto runtime = Runtime::Create({.device = &device, .stagingRingCapacityBytes = 64}).Unwrap();
    auto batch = runtime.BeginUploadBatch("invalid input").Unwrap();
    const auto dst =
        device.CreateBuffer({.size = 128, .usage = rhi::BufferUsage::TransferDst}).Unwrap();
    const std::array<std::byte, 128> data{};
    for (const auto& request :
         {BufferUploadRequest{.dst = dst, .data = std::span(data).first(65)},
          BufferUploadRequest{.dst = dst, .dstOffset = 2, .data = std::span(data).first(64)},
          BufferUploadRequest{.dst = dst, .dstOffset = 4, .data = data},
          BufferUploadRequest{.dst = dst,
                              .dstOffset = (std::numeric_limits<std::uint64_t>::max)() - 3,
                              .data = data}}) {
        ASSERT_TRUE(runtime.QueueUpload(batch, request).IsErr());
        EXPECT_EQ(runtime.QueueUpload(batch, request).GetError().Code(), ErrorCode::InvalidData);
        const auto direct = runtime.UploadBuffer(request);
        ASSERT_TRUE(direct.IsErr());
        EXPECT_EQ(direct.GetError().Code(), ErrorCode::InvalidData);
    }
    constexpr auto rgba = rhi::Format::R8G8B8A8_UNorm;
    const auto image =
        device
            .CreateTexture(
                {.width = 32, .height = 1, .format = rgba, .usage = rhi::TextureUsage::TransferDst})
            .Unwrap();
    const TextureUploadRequest request{
        .dst = image, .width = 32, .height = 1, .format = rgba, .data = data};
    const auto queued = runtime.QueueUpload(batch, request);
    ASSERT_TRUE(queued.IsErr());
    EXPECT_EQ(queued.GetError().Code(), ErrorCode::OutOfMemory);
    EXPECT_NE(FormatError(queued.GetError()).find("block row"), std::string::npos);
    const auto direct = runtime.UploadTexture2D(request);
    ASSERT_TRUE(direct.IsErr());
    EXPECT_EQ(direct.GetError().Code(), ErrorCode::OutOfMemory);
    EXPECT_EQ(batch.GetState(), UploadBatchState::Open);
    ASSERT_TRUE(runtime.AbortUploadBatch(batch).IsOk());
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 0U);
}

TEST(GpuRuntimeContracts, FailedUploadDoesNotPublishTargetResidencyAndReleasesStagingRecord) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .descriptorPools =
            DescriptorPoolCapacities{
                .global = 128,
                .frame = 128,
                .transient = 128,
            },
        .bindlessTables =
            BindlessTableCapacities{
                .sampledTextures = 128,
                .storageTextures = 128,
                .buffers = 128,
                .samplers = 128,
            },
        .stagingRingCapacityBytes = 64,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto upload = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "rollback",
    });
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRingInFlightBytes, 32u);

    ASSERT_TRUE(runtime.FailUpload(upload.Unwrap()).IsOk());
    auto info = runtime.GetUploadInfo(upload.Unwrap());
    ASSERT_TRUE(info.IsOk()) << info.GetError().Message();
    EXPECT_EQ(info.Unwrap().state, TicketState::Failed);
    EXPECT_FALSE(info.Unwrap().targetResidencyPublished);
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRingInFlightBytes, 0u);
    EXPECT_TRUE(runtime.MarkUploadResident(upload.Unwrap(), {}).IsErr());

    auto submitted = runtime.StageUpload(UploadDesc{
        .path = UploadPath::StagingCopy,
        .target = ResourceSubrange{.kind = UploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "submitted rollback",
    });
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(
                        submitted.Unwrap(), device.GraphicsRetirementToken(GpuProgressValue{20}, 2))
                    .IsOk());
    ASSERT_TRUE(runtime.FailUpload(submitted.Unwrap()).IsOk());
    EXPECT_FALSE(runtime.GetUploadInfo(submitted.Unwrap()).Unwrap().targetResidencyPublished);
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRingInFlightBytes, 32u);
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{20});
    runtime.CollectRetired();
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRingInFlightBytes, 0u);
}

TEST(GpuRuntimeContracts, PublicEntryPointsAreThreadSafe) {
    MockDevice device;
    auto runtimeResult = Runtime::Create(CreateDesc{
        .device = &device,
        .descriptorPools =
            DescriptorPoolCapacities{
                .global = 128,
                .frame = 128,
                .transient = 128,
            },
        .bindlessTables =
            BindlessTableCapacities{
                .sampledTextures = 128,
                .storageTextures = 128,
                .buffers = 128,
                .samplers = 128,
            },
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    constexpr std::uint32_t kWorkers = 8;
    constexpr std::uint32_t kIterations = 16;
    std::atomic_uint32_t successCount = 0;
    std::vector<std::future<void>> workers;
    workers.reserve(kWorkers);

    for (std::uint32_t worker = 0; worker < kWorkers; ++worker) {
        workers.push_back(std::async(std::launch::async, [&runtime, &successCount] {
            for (std::uint32_t i = 0; i < kIterations; ++i) {
                auto allocation = runtime.TrackAllocation(AllocationDesc{
                    .size = 64,
                    .alignment = 16,
                    .domain = GpuMemoryDomain::Upload,
                    .usage = AllocationUsage::Staging,
                    .resourceKind = AllocationResourceKind::StagingChunk,
                });
                if (allocation.IsOk()) {
                    successCount.fetch_add(1, std::memory_order_relaxed);
                }
                auto descriptor = runtime.AllocateDescriptor(DescriptorSlotDesc{
                    .scope = DescriptorScope::Frame,
                    .kind = DescriptorKind::UniformBuffer,
                });
                if (descriptor.IsOk()) {
                    auto token = runtime.BeginDescriptorWrite(descriptor.Unwrap());
                    if (token.IsOk()) {
                        EXPECT_TRUE(runtime.CommitDescriptorWrite(token.Unwrap()).IsOk());
                    }
                }
                auto upload = runtime.StageUpload(UploadPath::DirectWriteDeviceLocalHostVisible, 32,
                                                  "direct write");
                if (upload.IsOk()) {
                    successCount.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }));
    }
    for (auto& worker : workers) {
        worker.get();
    }

    EXPECT_EQ(successCount.load(std::memory_order_relaxed), kWorkers * kIterations * 2);
    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.runtimeAllocationCount, kWorkers * kIterations);
    EXPECT_EQ(snapshot.uploadTicketCount, kWorkers * kIterations);
}

TEST(GpuRuntimeContracts, ReadbackAbortReleasesOnlyUnsubmittedCapacityAndInvalidatesOldGeneration) {
    MockDevice device;
    auto created = Runtime::Create(CreateDesc{.device = &device, .readbackQueueCapacityBytes = 64});
    ASSERT_TRUE(created.IsOk());
    auto& runtime = created.Unwrap();
    auto first = runtime.EnqueueReadback(64, "aborted capture");
    ASSERT_TRUE(first.IsOk());
    EXPECT_TRUE(runtime.EnqueueReadback(1, "full").IsErr());
    ASSERT_TRUE(runtime.AbortReadback(first.Unwrap()).IsOk());
    auto second = runtime.EnqueueReadback(64, "submitted capture");
    ASSERT_TRUE(second.IsOk());
    EXPECT_NE(first.Unwrap(), second.Unwrap());
    EXPECT_TRUE(runtime.GetReadbackState(first.Unwrap()).IsErr());
    const GpuRetirementToken token = device.GraphicsRetirementToken(GpuProgressValue{4}, 2);
    ASSERT_TRUE(runtime.SubmitReadback(second.Unwrap(), token).IsOk());
    EXPECT_TRUE(runtime.AbortReadback(second.Unwrap()).IsErr());
    EXPECT_TRUE(runtime.ConsumeReadback(second.Unwrap()).IsErr());
    EXPECT_TRUE(runtime.EnqueueReadback(1, "still full").IsErr());
    device.MarkCompletedGpuProgressForTest({token.frontier.values[0]});
    runtime.CollectRetired();
    ASSERT_EQ(runtime.GetReadbackState(second.Unwrap()).Unwrap(), TicketState::Ready);
    ASSERT_TRUE(runtime.ConsumeReadback(second.Unwrap()).IsOk());
    EXPECT_TRUE(runtime.CaptureLeakReport().readbackTickets.empty());
}

} // namespace

TEST(GpuRuntimeContracts, CompressedTailMipsUseOneBlockRowWithPaddedStaging) {
    MockDevice device;
    device.SetDeviceLimits(duct::rhi::DeviceLimits{.bufferCopyRowPitchAlignment = 256});
    auto created = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(created.IsOk());
    auto& runtime = created.Unwrap();
    for (std::uint32_t size : {1U, 2U, 4U}) {
        auto layout = runtime.ValidateTextureUploadLayout(
            {.format = duct::rhi::Format::BC7_UNorm, .width = size, .height = size});
        ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
        EXPECT_EQ(layout.Unwrap().requiredBytes, 16U);
        EXPECT_EQ(layout.Unwrap().copyRowPitch, 256U);
        EXPECT_EQ(layout.Unwrap().copyRequiredBytes, 256U);
    }
}

TEST(GpuRuntimeContracts, CompressedUploadPreflightChecksBlockOffsetsAndBufferRange) {
    using namespace duct::rhi;
    const TextureInfo texture{.width = 8,
                              .height = 8,
                              .depth = 1,
                              .mipLevels = 4,
                              .arrayLayers = 6,
                              .format = Format::BC1_UNorm,
                              .dimension = TextureDimension::TextureCube,
                              .usage = TextureUsage::TransferDst};
    BufferInfo source{
        .size = 8, .usage = BufferUsage::TransferSrc, .memoryUsage = MemoryUsage::CpuToGpu};
    TextureCopyRegion region{
        .destinationSubresource = {.mipLevel = 3, .arrayLayer = 5}, .width = 1, .height = 1};
    auto valid = ValidateBufferTextureUpload(source, 0, 8, texture, region, 4, 1);
    ASSERT_TRUE(valid.IsOk()) << valid.GetError().Message();
    EXPECT_EQ(valid.Unwrap(), 8U);
    source.size = 7;
    EXPECT_TRUE(ValidateBufferTextureUpload(source, 0, 8, texture, region, 4, 1).IsErr());
    source.size = 64;
    region.destinationSubresource.mipLevel = 0;
    region.destinationOffsetX = 1;
    region.width = region.height = 4;
    EXPECT_TRUE(ValidateBufferTextureUpload(source, 0, 8, texture, region, 4, 1).IsErr());
}

TEST(GpuRuntimeContracts, MissingFormatCapabilityReportsAssetAndRequestedUsage) {
    using namespace duct::rhi;
    const TextureDesc texture{.width = 4,
                              .height = 4,
                              .format = Format::BC7_SRGB,
                              .debugName = "Content/test/base_color.ducttex"};
    auto missing = ValidateTextureFormatSupport(texture, {});
    ASSERT_TRUE(missing.IsErr());
    for (auto text : {"BC7_SRGB", "sampled", "Content/test/base_color.ducttex"})
        EXPECT_NE(missing.GetError().Message().find(text), std::string_view::npos);
    auto linear = ValidateTextureFormatSupport(texture, {true, false, true}, true);
    ASSERT_TRUE(linear.IsErr());
    EXPECT_NE(linear.GetError().Message().find("linear filter"), std::string_view::npos);
    auto cube = texture;
    cube.dimension = TextureDimension::TextureCube;
    auto unsupported = ValidateTextureFormatSupport(cube, {true, true, false});
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_NE(unsupported.GetError().Message().find("cube"), std::string_view::npos);
}

TEST(GpuRuntimeContracts, CompressedTextureLedgerCountsBlocksAcrossFacesAndTailMips) {
    using namespace duct::rhi;
    MockDevice device;
    auto created = Runtime::Create(CreateDesc{.device = &device});
    ASSERT_TRUE(created.IsOk());
    auto& runtime = created.Unwrap();
    auto texture = runtime.CreateTexture(
        TextureDesc{.width = 8,
                    .height = 8,
                    .mipLevels = 4,
                    .arrayLayers = 6,
                    .format = Format::BC1_UNorm,
                    .dimension = TextureDimension::TextureCube,
                    .usage = TextureUsage::Sampled | TextureUsage::TransferDst});
    ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
    // Each face has four blocks in mip 0 and one in each of the three remaining mips.
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().committedRhiMirrorBytes,
              6U * (4U + 1U + 1U + 1U) * 8U);
    ASSERT_TRUE(duct::gpu_runtime::RetireAfterCompletedWork(runtime, texture.Unwrap(),
                                                            "BC cube ledger test")
                    .IsOk());
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().committedRhiMirrorBytes, 0U);
}

namespace {
TEST(GpuRuntimeContracts, FinishReadbackRetainsUnconsumedFailuresAndClosesNativeFailure) {
    MockDevice device;
    auto created = Runtime::Create({.device = &device, .readbackQueueCapacityBytes = 16});
    ASSERT_TRUE(created.IsOk());
    auto gpu = std::move(created).Unwrap();
    auto allocated = gpu.CreateBuffer({.size = 16,
                                       .usage = duct::rhi::BufferUsage::TransferDst,
                                       .memoryUsage = duct::rhi::MemoryUsage::GpuToCpu});
    ASSERT_TRUE(allocated.IsOk());
    auto buffer = allocated.Unwrap();
    const auto originalBuffer = buffer;
    auto queued = gpu.EnqueueReadback({.size = 16, .buffer = buffer});
    ASSERT_TRUE(queued.IsOk());
    auto ticket = queued.Unwrap();
    const auto originalTicket = ticket;
    const GpuRetirementToken token = device.GraphicsRetirementToken(GpuProgressValue{5}, 1);
    ASSERT_TRUE(gpu.SubmitReadback(ticket, token).IsOk());
    std::array<std::byte, 16> bytes{};
    EXPECT_TRUE(gpu.FinishReadback(ticket, buffer, token, bytes).IsErr());
    EXPECT_EQ(ticket, originalTicket);
    EXPECT_EQ(buffer, originalBuffer);
    EXPECT_EQ(device.GetReadBufferCount(), 0U);
    device.MarkCompletedGpuProgressForTest({token.frontier.values[0]});
    EXPECT_TRUE(gpu.FinishReadback(ticket, buffer, token, std::span{bytes}.first(8)).IsErr());
    EXPECT_EQ(ticket, originalTicket);
    EXPECT_EQ(buffer, originalBuffer);
    device.SetFailNextReadBuffer(true);
    auto failed = gpu.FinishReadback(ticket, buffer, token, bytes);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), duct::ErrorCode::BackendFailure);
    EXPECT_EQ(failed.GetError().Message(), "mock: read buffer failure");
    EXPECT_FALSE(device.IsDeviceLost());
    EXPECT_FALSE(ticket.IsValid());
    EXPECT_FALSE(buffer.IsValid());
    gpu.CollectRetired();
    EXPECT_TRUE(device.GetBufferDestroyed(originalBuffer.index));
    EXPECT_TRUE(gpu.CaptureLeakReport().readbackTickets.empty());
    // Reusing the queue after a failed native read must not retain its consumed generation.
    auto retry = gpu.EnqueueReadback(16, "retry after native read failure");
    ASSERT_TRUE(retry.IsOk());
    ASSERT_TRUE(gpu.AbortReadback(retry.Unwrap()).IsOk());
}

TEST(GpuRuntimeContracts, FinishReadbackCanKeepReusableStorageOrDiscardOneShotStorage) {
    MockDevice device;
    auto created = Runtime::Create({.device = &device});
    ASSERT_TRUE(created.IsOk());
    auto gpu = std::move(created).Unwrap();
    auto allocated = gpu.CreateBuffer({.size = 4,
                                       .usage = duct::rhi::BufferUsage::TransferDst,
                                       .memoryUsage = duct::rhi::MemoryUsage::GpuToCpu});
    ASSERT_TRUE(allocated.IsOk());
    auto buffer = allocated.Unwrap();
    const std::array expected{std::byte{1}, std::byte{3}, std::byte{5}, std::byte{7}};
    ASSERT_TRUE(device.WriteBuffer(buffer, 0, expected).IsOk());
    const GpuRetirementToken token = device.GraphicsRetirementToken(GpuProgressValue{1}, 1);
    device.MarkCompletedGpuProgressForTest({token.frontier.values[0]});
    auto queued = gpu.EnqueueReadback({.size = 4, .buffer = buffer});
    ASSERT_TRUE(queued.IsOk());
    auto ticket = queued.Unwrap();
    ASSERT_TRUE(gpu.SubmitReadback(ticket, token).IsOk());
    std::array<std::byte, 4> bytes{};
    ASSERT_TRUE(gpu.FinishReadback(ticket, bytes).IsOk());
    EXPECT_EQ(bytes, expected);
    EXPECT_FALSE(ticket.IsValid());
    EXPECT_FALSE(device.GetBufferDestroyed(buffer.index));
    queued = gpu.EnqueueReadback({.size = 4, .buffer = buffer});
    ASSERT_TRUE(queued.IsOk());
    ticket = queued.Unwrap();
    ASSERT_TRUE(gpu.SubmitReadback(ticket, token).IsOk());
    ASSERT_TRUE(gpu.FinishReadback(ticket, buffer, token).IsOk());
    EXPECT_EQ(device.GetReadBufferCount(), 1U);
    EXPECT_FALSE(buffer.IsValid());
    EXPECT_FALSE(ticket.IsValid());
    gpu.CollectRetired();
    EXPECT_TRUE(gpu.CaptureLeakReport().readbackTickets.empty());
}
} // namespace
