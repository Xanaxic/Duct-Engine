#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_residency/render_residency_state.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <future>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

using duct::gpu_runtime::BindlessResourceKind;
using duct::gpu_runtime::BindlessSlotDesc;
using duct::gpu_runtime::BindlessTableCapacities;
using duct::gpu_runtime::DescriptorKind;
using duct::gpu_runtime::DescriptorPoolCapacities;
using duct::gpu_runtime::DescriptorScope;
using duct::gpu_runtime::DescriptorSlotDesc;
using duct::gpu_runtime::GpuAllocationDesc;
using duct::gpu_runtime::GpuAllocationResourceKind;
using duct::gpu_runtime::GpuAllocationStrategy;
using duct::gpu_runtime::GpuAllocationUsage;
using duct::gpu_runtime::GpuBufferUploadRequest;
using duct::gpu_runtime::GpuReadbackDesc;
using duct::gpu_runtime::GpuResourceSubrange;
using duct::gpu_runtime::GpuRuntime;
using duct::gpu_runtime::GpuRuntimeCreateDesc;
using duct::gpu_runtime::GpuRuntimeSetupDiagnostic;
using duct::gpu_runtime::GpuRuntimeSetupFeature;
using duct::gpu_runtime::GpuTextureUploadLayoutDesc;
using duct::gpu_runtime::GpuTextureUploadRequest;
using duct::gpu_runtime::GpuTicketState;
using duct::gpu_runtime::GpuUploadBatch;
using duct::gpu_runtime::GpuUploadBatchState;
using duct::gpu_runtime::GpuUploadDesc;
using duct::gpu_runtime::GpuUploadResourceKind;
using duct::gpu_runtime::GpuUploadVisibilityProof;
using duct::gpu_runtime::QueueOwnershipTransfer;
using duct::gpu_runtime::RuntimeBindGroupDesc;
using duct::gpu_runtime::UploadPath;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::GpuMemoryHeapBudget;
using duct::rhi::GpuMemoryPressureLevel;
using duct::rhi::GpuProgressValue;
using duct::rhi::GpuQueueClass;
using duct::rhi::GpuRetirementToken;
using duct::rhi::RhiResourceLeakReport;
using duct::tests::rendering::MockDevice;

TEST(GpuRuntimeTargets, RuntimeSkeletonCompilesAgainstRhiOnlyCreateDesc) {
    MockDevice device;
    GpuRuntimeCreateDesc desc{
        .device = &device,
        .debugName = "unit gpu runtime",
    };

    auto runtimeResult = GpuRuntime::Create(desc);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    EXPECT_EQ(runtimeResult.Unwrap().GetDevice().GetBackend(), duct::rhi::Backend::Vulkan);
}

TEST(GpuRuntimeTargets, RenderResidencySkeletonExposesTypedRuntimeState) {
    duct::render_residency::RenderResidencyMetrics metrics;
    EXPECT_EQ(metrics.residentMeshCount, 0u);
    EXPECT_EQ(std::string_view(duct::render_residency::ToString(
                  duct::render_residency::RenderResidencyState::Missing)),
              std::string_view("Missing"));
}

TEST(GpuRuntimeContracts, AllocationHandlesAreGenerationSafeAndLedgerDoesNotMirrorCommittedRhi) {
    MockDevice device;
    device.SetBufferDeviceAddressSupport(true);
    device.SetAccelerationStructureSupport(true);
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto first = runtime.TrackAllocation(GpuAllocationDesc{
        .size = 4096,
        .alignment = 256,
        .domain = GpuMemoryDomain::DeviceLocalHostVisible,
        .usage = GpuAllocationUsage::ShaderRead | GpuAllocationUsage::DeviceAddressable,
        .resourceKind = GpuAllocationResourceKind::PlacedTransientBuffer,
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

    auto release = runtime.ReleaseAllocation(first.Unwrap(), GpuRetirementToken{
                                                                 .queue = GpuQueueClass::Graphics,
                                                                 .progress = GpuProgressValue{21},
                                                                 .frameSerial = 1,
                                                             });
    EXPECT_TRUE(release.IsOk()) << release.GetError().Message();

    auto second = runtime.TrackAllocation(GpuAllocationDesc{
        .size = 1024,
        .alignment = 64,
        .domain = GpuMemoryDomain::AccelerationStructureScratch,
        .usage = GpuAllocationUsage::AccelerationStructureScratch,
        .resourceKind = GpuAllocationResourceKind::AccelerationStructureScratch,
        .debugName = "scratch",
    });
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_NE(second.Unwrap().index, first.Unwrap().index);

    auto staleRelease =
        runtime.ReleaseAllocation(first.Unwrap(), GpuRetirementToken{
                                                      .queue = GpuQueueClass::Graphics,
                                                      .progress = GpuProgressValue{22},
                                                      .frameSerial = 2,
                                                  });
    EXPECT_TRUE(staleRelease.IsErr());

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{21});
    runtime.CollectRetired();
    auto third = runtime.TrackAllocation(GpuAllocationDesc{
        .size = 512,
        .alignment = 64,
        .domain = GpuMemoryDomain::Upload,
        .usage = GpuAllocationUsage::Staging,
        .resourceKind = GpuAllocationResourceKind::StagingChunk,
        .debugName = "recycled staging",
    });
    ASSERT_TRUE(third.IsOk()) << third.GetError().Message();
    EXPECT_EQ(third.Unwrap().index, first.Unwrap().index);
    EXPECT_NE(third.Unwrap().generation, first.Unwrap().generation);
}

TEST(GpuRuntimeContracts, RetireAfterAlreadyCompletedWorkCoversRuntimeOwnedRhiHandles) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto buffer = runtime.CreateBuffer(duct::rhi::BufferDesc{
        .size = 128,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "retire helper buffer",
    });
    ASSERT_TRUE(buffer.IsOk()) << buffer.GetError().Message();
    EXPECT_TRUE(duct::gpu_runtime::RetireAfterAlreadyCompletedWork(runtime, buffer.Unwrap(),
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
    EXPECT_TRUE(duct::gpu_runtime::RetireAfterAlreadyCompletedWork(runtime, textureHandle,
                                                                   "retire helper texture")
                    .IsOk());
    EXPECT_TRUE(device.GetTextureDestroyed(textureHandle.index));

    const auto layout = duct::tests::rendering::CreateMockMaterialBindGroupLayout(device);
    auto bindGroup = runtime.AllocateBindGroup(RuntimeBindGroupDesc{
        .layout = layout,
        .scope = DescriptorScope::Global,
        .kind = DescriptorKind::SampledTexture,
        .debugName = "retire helper bind group",
    });
    ASSERT_TRUE(bindGroup.IsOk()) << bindGroup.GetError().Message();
    const auto bindGroupHandle = bindGroup.Unwrap();
    EXPECT_TRUE(duct::gpu_runtime::RetireAfterAlreadyCompletedWork(runtime, bindGroupHandle,
                                                                   "retire helper bind group")
                    .IsOk());
    EXPECT_TRUE(device.GetBindGroupFreed(bindGroupHandle.index));

    auto sampler = runtime.AcquireSampler(duct::rhi::SamplerDesc{
        .debugName = "retire helper sampler",
    });
    ASSERT_TRUE(sampler.IsOk()) << sampler.GetError().Message();
    const auto samplerHandle = sampler.Unwrap();
    EXPECT_TRUE(duct::gpu_runtime::RetireAfterAlreadyCompletedWork(runtime, samplerHandle,
                                                                   "retire helper sampler")
                    .IsOk());
    EXPECT_TRUE(device.GetSamplerDestroyed(samplerHandle.index));
}

TEST(GpuRuntimeContracts, RetireAfterAlreadyCompletedWorkRejectsCurrentFrameHazard) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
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
    auto duringFrame = duct::gpu_runtime::RetireAfterAlreadyCompletedWork(
        runtime, buffer.Unwrap(), "active frame retire helper buffer");
    EXPECT_TRUE(duringFrame.IsErr());
    EXPECT_EQ(device.GetDestroyedCount(), 0u);
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());

    auto afterAbort = duct::gpu_runtime::RetireAfterAlreadyCompletedWork(
        runtime, buffer.Unwrap(), "active frame retire helper buffer");
    EXPECT_TRUE(afterAbort.IsOk()) << afterAbort.GetError().Message();
    EXPECT_EQ(device.GetDestroyedCount(), 1u);
}

TEST(GpuRuntimeContracts, DeviceAddressableAllocationsRequireNamedGpuVaCapability) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    const auto unsupported = runtime.TrackAllocation(GpuAllocationDesc{
        .size = 256,
        .alignment = 64,
        .domain = GpuMemoryDomain::DeviceLocal,
        .usage = GpuAllocationUsage::ShaderRead | GpuAllocationUsage::DeviceAddressable,
        .resourceKind = GpuAllocationResourceKind::PlacedTransientBuffer,
        .debugName = "gpu-va-required",
    });
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_NE(std::string(unsupported.GetError().Message()).find("DeviceAddressable"),
              std::string::npos);

    const auto setupDiagnostics = runtime.CaptureSetupDiagnostics();
    const auto bdaDiagnostic =
        std::find_if(setupDiagnostics.begin(), setupDiagnostics.end(), [](const auto& diagnostic) {
            return diagnostic.feature == GpuRuntimeSetupFeature::BufferDeviceAddress &&
                   !diagnostic.supported;
        });
    ASSERT_NE(bdaDiagnostic, setupDiagnostics.end());
    EXPECT_NE(bdaDiagnostic->message.find("GPU virtual address"), std::string::npos);

    MockDevice supportedDevice;
    supportedDevice.SetBufferDeviceAddressSupport(true);
    auto supportedRuntimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
        .device = &supportedDevice,
    });
    ASSERT_TRUE(supportedRuntimeResult.IsOk()) << supportedRuntimeResult.GetError().Message();
    auto supported = supportedRuntimeResult.Unwrap().TrackAllocation(GpuAllocationDesc{
        .size = 256,
        .alignment = 64,
        .domain = GpuMemoryDomain::DeviceLocal,
        .usage = GpuAllocationUsage::ShaderRead | GpuAllocationUsage::DeviceAddressable,
        .resourceKind = GpuAllocationResourceKind::PlacedTransientBuffer,
        .debugName = "gpu-va-supported",
    });
    EXPECT_TRUE(supported.IsOk()) << supported.GetError().Message();
}

TEST(GpuRuntimeContracts, SparseTiledBindingIsIndependentUnsupportedFutureStrategy) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    static_assert(GpuAllocationStrategy::SparseTiledBinding !=
                  GpuAllocationStrategy::BackingBlockPlaced);

    auto unsupported = runtime.TrackAllocation(GpuAllocationDesc{
        .size = 64ULL * 1024ULL,
        .alignment = 4096,
        .domain = GpuMemoryDomain::DeviceLocal,
        .usage = GpuAllocationUsage::ShaderRead,
        .resourceKind = GpuAllocationResourceKind::TiledTexture,
        .allocationStrategy = GpuAllocationStrategy::SparseTiledBinding,
        .debugName = "future tiled texture pages",
    });
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_NE(std::string(unsupported.GetError().Message()).find("sparse/tiled"),
              std::string::npos);

    const auto setupDiagnostics = runtime.CaptureSetupDiagnostics();
    const auto sparseDiagnostic =
        std::find_if(setupDiagnostics.begin(), setupDiagnostics.end(), [](const auto& diagnostic) {
            return diagnostic.feature == GpuRuntimeSetupFeature::SparseTiledBinding &&
                   !diagnostic.supported;
        });
    ASSERT_NE(sparseDiagnostic, setupDiagnostics.end());
    EXPECT_NE(sparseDiagnostic->message.find("independent allocation strategy"), std::string::npos);
}

TEST(GpuRuntimeContracts, SetupDiagnosticsExposeFutureUnsupportedFeatureTiers) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto unsupportedAs = runtime.TrackAllocation(GpuAllocationDesc{
        .size = 4096,
        .alignment = 256,
        .domain = GpuMemoryDomain::AccelerationStructure,
        .usage = GpuAllocationUsage::AccelerationStructureOutput,
        .resourceKind = GpuAllocationResourceKind::AccelerationStructure,
        .debugName = "future blas",
    });
    ASSERT_TRUE(unsupportedAs.IsErr());
    EXPECT_NE(std::string(unsupportedAs.GetError().Message()).find("acceleration-structure"),
              std::string::npos);

    const auto diagnostics = runtime.CaptureSetupDiagnostics();
    const auto unsupportedFeature = [&diagnostics](GpuRuntimeSetupFeature feature) {
        return std::find_if(diagnostics.begin(), diagnostics.end(),
                            [feature](const GpuRuntimeSetupDiagnostic& diagnostic) {
                                return diagnostic.feature == feature && !diagnostic.supported;
                            });
    };

    const auto asDiagnostic = unsupportedFeature(GpuRuntimeSetupFeature::AccelerationStructure);
    ASSERT_NE(asDiagnostic, diagnostics.end());
    EXPECT_NE(asDiagnostic->message.find("BLAS/TLAS"), std::string::npos);

    const auto compressionDiagnostic =
        unsupportedFeature(GpuRuntimeSetupFeature::TextureCompression);
    ASSERT_NE(compressionDiagnostic, diagnostics.end());
    EXPECT_NE(compressionDiagnostic->message.find("block layout"), std::string::npos);

    const auto defragDiagnostic = unsupportedFeature(GpuRuntimeSetupFeature::DefragRelocation);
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

    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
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

TEST(GpuRuntimeContracts, SplitLeakReportNamesPoolDescriptorAndTicketRecords) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    ASSERT_TRUE(runtime
                    .TrackAllocation(GpuAllocationDesc{
                        .size = 2048,
                        .alignment = 256,
                        .domain = GpuMemoryDomain::Upload,
                        .usage = GpuAllocationUsage::Staging,
                        .resourceKind = GpuAllocationResourceKind::StagingChunk,
                        .debugName = "staging pool chunk",
                    })
                    .IsOk());
    ASSERT_TRUE(runtime
                    .TrackAllocation(GpuAllocationDesc{
                        .size = 4096,
                        .alignment = 256,
                        .domain = GpuMemoryDomain::TransientFrame,
                        .usage = GpuAllocationUsage::TransientAliasable,
                        .resourceKind = GpuAllocationResourceKind::PlacedTransientBuffer,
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
    auto backing = device.AllocateBackingBlock(duct::rhi::RhiBackingBlockDesc{
        .size = 4096,
        .alignment = 256,
        .requiredResourceSize = 4096,
        .requiredResourceAlignment = 256,
        .memoryTypeBits = 0x1,
        .domain = GpuMemoryDomain::DeviceLocal,
        .allowedResourceKinds = duct::rhi::RhiPlacedResourceKind::Buffer,
        .debugName = "leaked backing block",
    });
    ASSERT_TRUE(backing.IsOk()) << backing.GetError().Message();

    RhiResourceLeakReport report = device.CaptureResourceLeakReport();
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
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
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

    auto retired =
        runtime.RetireDescriptor(descriptor.Unwrap(), GpuRetirementToken{
                                                          .queue = GpuQueueClass::Graphics,
                                                          .progress = GpuProgressValue{7},
                                                          .frameSerial = 1,
                                                      });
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
                                      GpuRetirementToken{
                                          .queue = GpuQueueClass::Graphics,
                                          .progress = GpuProgressValue{8},
                                          .frameSerial = 2,
                                      })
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
    EXPECT_TRUE(runtime.UpdateBindlessSlot(bindless.Unwrap()).IsOk());
    EXPECT_TRUE(runtime
                    .FreeBindlessSlot(bindless.Unwrap(),
                                      GpuRetirementToken{
                                          .queue = GpuQueueClass::Graphics,
                                          .progress = GpuProgressValue{9},
                                          .frameSerial = 3,
                                      })
                    .IsOk());
}

TEST(GpuRuntimeContracts, BindGroupWritesBlockConcurrentRetirementUntilCommit) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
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

    auto bindGroup = runtime.AllocateBindGroup(RuntimeBindGroupDesc{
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
        [&runtime, handle = bindGroup.Unwrap(), &retireRejectedDuringWrite] {
            auto retire = runtime.RetireBindGroup(handle, GpuRetirementToken{
                                                              .queue = GpuQueueClass::Graphics,
                                                              .progress = GpuProgressValue{42},
                                                              .frameSerial = 1,
                                                          });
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

    auto retireAfterCommit =
        runtime.RetireBindGroup(bindGroup.Unwrap(), GpuRetirementToken{
                                                        .queue = GpuQueueClass::Graphics,
                                                        .progress = GpuProgressValue{43},
                                                        .frameSerial = 2,
                                                    });
    EXPECT_TRUE(retireAfterCommit.IsOk()) << retireAfterCommit.GetError().Message();
}

TEST(GpuRuntimeContracts, DescriptorAndBindlessExhaustionDiagnosticsNameScopeTypeAndHighWater) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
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
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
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

    auto releaseFirst = runtime.ReleaseSampler(first.Unwrap(), GpuRetirementToken{
                                                                   .queue = GpuQueueClass::Graphics,
                                                                   .progress = GpuProgressValue{11},
                                                                   .frameSerial = 4,
                                                               });
    EXPECT_TRUE(releaseFirst.IsOk()) << releaseFirst.GetError().Message();
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{11});
    runtime.CollectRetired();
    EXPECT_FALSE(device.GetSamplerDestroyed(first.Unwrap().index));

    auto releaseSecond =
        runtime.ReleaseSampler(second.Unwrap(), GpuRetirementToken{
                                                    .queue = GpuQueueClass::Graphics,
                                                    .progress = GpuProgressValue{12},
                                                    .frameSerial = 5,
                                                });
    EXPECT_TRUE(releaseSecond.IsOk()) << releaseSecond.GetError().Message();
    runtime.CollectRetired();
    EXPECT_FALSE(device.GetSamplerDestroyed(first.Unwrap().index));
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{12});
    runtime.CollectRetired();
    EXPECT_TRUE(device.GetSamplerDestroyed(first.Unwrap().index));
}

TEST(GpuRuntimeContracts, SamplerPendingRetireReacquireCreatesDistinctHandle) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    duct::rhi::SamplerDesc desc;
    desc.minFilter = duct::rhi::FilterMode::Linear;
    desc.magFilter = duct::rhi::FilterMode::Linear;
    desc.maxLod = 1.0F;
    desc.debugName = "linear";

    auto first = runtime.AcquireSampler(desc);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto release = runtime.ReleaseSampler(first.Unwrap(), GpuRetirementToken{
                                                              .queue = GpuQueueClass::Graphics,
                                                              .progress = GpuProgressValue{31},
                                                              .frameSerial = 1,
                                                          });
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
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto upload = runtime.StageUpload(UploadPath::StagingCopy, 512, "mesh upload");
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), GpuTicketState::Staged);
    EXPECT_TRUE(runtime.MarkUploadResident(upload.Unwrap(), {}).IsErr());

    auto synchronousUpload = runtime.StageUpload(UploadPath::StagingCopy, 64, "sync mesh upload");
    ASSERT_TRUE(synchronousUpload.IsOk()) << synchronousUpload.GetError().Message();
    EXPECT_TRUE(runtime
                    .MarkUploadResident(synchronousUpload.Unwrap(),
                                        GpuUploadVisibilityProof{
                                            .synchronousCopyComplete = true,
                                        })
                    .IsOk());
    EXPECT_EQ(runtime.GetUploadState(synchronousUpload.Unwrap()).Unwrap(),
              GpuTicketState::Resident);
    EXPECT_TRUE(runtime.ConsumeUpload(synchronousUpload.Unwrap()).IsOk());

    EXPECT_TRUE(runtime
                    .AdvanceUploadSubmittedFromWorker(upload.Unwrap(),
                                                      GpuRetirementToken{
                                                          .queue = GpuQueueClass::Copy,
                                                          .progress = GpuProgressValue{3},
                                                          .frameSerial = 1,
                                                      })
                    .IsErr());
    EXPECT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(upload.Unwrap(),
                                                         GpuRetirementToken{
                                                             .queue = GpuQueueClass::Copy,
                                                             .progress = GpuProgressValue{3},
                                                             .frameSerial = 1,
                                                         })
                    .IsOk());
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), GpuTicketState::Submitted);
    runtime.CollectRetired();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), GpuTicketState::WaitingForGpu);
    runtime.CollectRetired();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), GpuTicketState::WaitingForGpu);
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{3});
    runtime.CollectRetired();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), GpuTicketState::Resident);

    auto readback = runtime.EnqueueReadback(128, "readback");
    ASSERT_TRUE(readback.IsOk()) << readback.GetError().Message();
    EXPECT_TRUE(runtime.MarkReadbackReady(readback.Unwrap()).IsErr());
    EXPECT_TRUE(runtime
                    .SubmitReadback(readback.Unwrap(),
                                    GpuRetirementToken{
                                        .queue = GpuQueueClass::Copy,
                                        .progress = GpuProgressValue{4},
                                        .frameSerial = 2,
                                    })
                    .IsOk());
    EXPECT_TRUE(runtime.ConsumeReadback(readback.Unwrap()).IsErr());
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{4});
    runtime.CollectRetired();
    EXPECT_TRUE(runtime.ConsumeReadback(readback.Unwrap()).IsOk());
}

TEST(GpuRuntimeContracts, StagingRingFullReturnsRetryDiagnosticAndReusesAfterRetirement) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 64,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto first = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "first staging chunk",
    });
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto firstInfo = runtime.GetUploadInfo(first.Unwrap());
    ASSERT_TRUE(firstInfo.IsOk()) << firstInfo.GetError().Message();
    EXPECT_EQ(firstInfo.Unwrap().stagingOffset, 0u);
    EXPECT_EQ(firstInfo.Unwrap().stagingAllocatedBytes, 32u);

    EXPECT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(first.Unwrap(),
                                                         GpuRetirementToken{
                                                             .queue = GpuQueueClass::Copy,
                                                             .progress = GpuProgressValue{10},
                                                             .frameSerial = 1,
                                                         })
                    .IsOk());

    auto second = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = 48},
        .size = 48,
        .debugName = "second staging chunk",
    });
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), duct::ErrorCode::OutOfMemory);
    const std::string diagnostic{second.GetError().Message()};
    EXPECT_NE(diagnostic.find("staging ring full"), std::string::npos);
    EXPECT_NE(diagnostic.find("capacity=64"), std::string::npos);
    EXPECT_NE(diagnostic.find("inFlight=32"), std::string::npos);
    EXPECT_NE(diagnostic.find("retryAfterProgress=10"), std::string::npos);

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{10});
    runtime.CollectRetired();
    second = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = 48},
        .size = 48,
        .debugName = "second staging chunk after retire",
    });
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.stagingRingCapacityBytes, 64u);
    EXPECT_EQ(snapshot.stagingRingInFlightBytes, 48u);

    auto alignedRuntimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 128,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(alignedRuntimeResult.IsOk()) << alignedRuntimeResult.GetError().Message();
    auto& alignedRuntime = alignedRuntimeResult.Unwrap();
    auto small = alignedRuntime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = 16},
        .size = 16,
        .alignment = 16,
        .debugName = "small staging chunk",
    });
    ASSERT_TRUE(small.IsOk()) << small.GetError().Message();
    auto aligned = alignedRuntime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = 16},
        .size = 16,
        .alignment = 64,
        .debugName = "aligned staging chunk",
    });
    ASSERT_TRUE(aligned.IsOk()) << aligned.GetError().Message();
    auto alignedInfo = alignedRuntime.GetUploadInfo(aligned.Unwrap());
    ASSERT_TRUE(alignedInfo.IsOk()) << alignedInfo.GetError().Message();
    EXPECT_EQ(alignedInfo.Unwrap().stagingOffset % 64u, 0u);
}

TEST(GpuRuntimeContracts, DirectWriteRequiresRetiredLastUseAndComputesNonCoherentFlushRange) {
    MockDevice device;
    device.SetDeviceLimits(duct::rhi::RHIDeviceLimits{
        .nonCoherentAtomSize = 64,
        .bufferCopyOffsetAlignment = 4,
        .bufferCopyRowPitchAlignment = 16,
    });
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto directWithoutLastUse = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::DirectWriteDeviceLocalHostVisible,
        .target =
            GpuResourceSubrange{
                .kind = GpuUploadResourceKind::Buffer,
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

    auto directBlocked = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::DirectWriteDeviceLocalHostVisible,
        .target =
            GpuResourceSubrange{
                .kind = GpuUploadResourceKind::Buffer,
                .byteOffset = 3,
                .byteSize = 17,
                .lastUseProgress = GpuProgressValue{12},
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

    auto stagingFallback = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target =
            GpuResourceSubrange{
                .kind = GpuUploadResourceKind::Buffer,
                .byteOffset = 3,
                .byteSize = 17,
                .lastUseProgress = GpuProgressValue{12},
                .resident = true,
            },
        .size = 17,
        .debugName = "staging fallback",
    });
    EXPECT_TRUE(stagingFallback.IsOk()) << stagingFallback.GetError().Message();

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{12});
    auto direct = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::DirectWriteDeviceLocalHostVisible,
        .target =
            GpuResourceSubrange{
                .kind = GpuUploadResourceKind::Buffer,
                .byteOffset = 3,
                .byteSize = 17,
                .lastUseProgress = GpuProgressValue{12},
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
                                        GpuUploadVisibilityProof{
                                            .directWriteVisible = true,
                                            .nonCoherentRangeFlushed = true,
                                            .flushOffset = 64,
                                            .flushSize = 64,
                                        })
                    .IsErr());
    auto resident = runtime.MarkUploadResident(direct.Unwrap(), GpuUploadVisibilityProof{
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
    device.SetDeviceLimits(duct::rhi::RHIDeviceLimits{.nonCoherentAtomSize = 128});
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto readback = runtime.EnqueueReadback(GpuReadbackDesc{
        .size = 96,
        .mappingCoherency = duct::rhi::GpuMappingCoherency::ExplicitInvalidateRequired,
        .debugName = "readback",
    });
    ASSERT_TRUE(readback.IsOk()) << readback.GetError().Message();
    EXPECT_TRUE(runtime.BeginReadbackAccess(readback.Unwrap()).IsErr());

    EXPECT_TRUE(runtime
                    .SubmitReadback(readback.Unwrap(),
                                    GpuRetirementToken{
                                        .queue = GpuQueueClass::Copy,
                                        .progress = GpuProgressValue{4},
                                        .frameSerial = 2,
                                    })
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
    device.SetDeviceLimits(duct::rhi::RHIDeviceLimits{
        .bufferCopyOffsetAlignment = 4,
        .bufferCopyRowPitchAlignment = 16,
    });
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();

    auto padded = runtime.ValidateTextureUploadLayout(GpuTextureUploadLayoutDesc{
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

    auto tightSource = runtime.ValidateTextureUploadLayout(GpuTextureUploadLayoutDesc{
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

    auto depth = runtime.ValidateTextureUploadLayout(GpuTextureUploadLayoutDesc{
        .format = duct::rhi::Format::D32_SFloat,
        .width = 1,
        .height = 1,
    });
    ASSERT_TRUE(depth.IsErr());
    EXPECT_NE(std::string{depth.GetError().Message()}.find("depth/stencil"), std::string::npos);

    auto compressed = runtime.ValidateTextureUploadLayout(GpuTextureUploadLayoutDesc{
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

    auto textureUpload = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target =
            GpuResourceSubrange{
                .kind = GpuUploadResourceKind::Texture,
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
    device.SetDeviceLimits(duct::rhi::RHIDeviceLimits{
        .bufferCopyOffsetAlignment = 4,
        .bufferCopyRowPitchAlignment = 16,
    });
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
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

    auto upload = runtime.UploadTexture2D(GpuTextureUploadRequest{
        .dst = texture.Unwrap(),
        .width = 3,
        .height = 2,
        .rowPitch = 16,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .data = pixels,
        .debugName = "padded texture upload",
    });
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), GpuTicketState::Resident);
    ASSERT_TRUE(runtime.ConsumeUpload(upload.Unwrap()).IsOk());
    EXPECT_TRUE(runtime.CaptureLeakReport().uploadTickets.empty());
}

TEST(GpuRuntimeContracts, RuntimeTextureUploadRepacksTightSourceRowsForAlignedCopy) {
    MockDevice device;
    device.SetDeviceLimits(duct::rhi::RHIDeviceLimits{
        .bufferCopyOffsetAlignment = 4,
        .bufferCopyRowPitchAlignment = 16,
    });
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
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

    auto upload = runtime.UploadTexture2D(GpuTextureUploadRequest{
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
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), GpuTicketState::Resident);
    ASSERT_TRUE(runtime.ConsumeUpload(upload.Unwrap()).IsOk());

    const auto& storage = device.GetTextureStorage(texture.Unwrap());
    ASSERT_GE(storage.size(), pixels.size());
    EXPECT_TRUE(std::equal(pixels.begin(), pixels.end(), storage.begin()));
}

TEST(GpuRuntimeContracts, UploadSubmissionDiagnosticsSeparateDirectWritesFromBlockingCopies) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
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
    auto directUpload = runtime.UploadBuffer(GpuBufferUploadRequest{
        .dst = directBuffer.Unwrap(),
        .data = bytes,
    });
    ASSERT_TRUE(directUpload.IsOk()) << directUpload.GetError().Message();
    ASSERT_TRUE(runtime.ConsumeUpload(directUpload.Unwrap()).IsOk());

    auto stagingUpload = runtime.UploadBuffer(GpuBufferUploadRequest{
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

static_assert(!std::is_copy_constructible_v<GpuUploadBatch>);
static_assert(!std::is_copy_assignable_v<GpuUploadBatch>);
static_assert(std::is_move_constructible_v<GpuUploadBatch>);
static_assert(std::is_move_assignable_v<GpuUploadBatch>);

TEST(GpuRuntimeUploadBatch, EmptySubmitIsTerminalWithoutRhiSubmission) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();
    auto batchResult = runtime.BeginUploadBatch("empty");
    ASSERT_TRUE(batchResult.IsOk()) << batchResult.GetError().Message();
    auto batch = std::move(batchResult).Unwrap();

    auto submit = runtime.SubmitUploadBatch(batch);

    ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();
    EXPECT_EQ(submit.Unwrap().copyOperationCount, 0u);
    EXPECT_EQ(batch.GetState(), GpuUploadBatchState::Submitted);
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 0u);
    EXPECT_TRUE(runtime.SubmitUploadBatch(batch).IsErr());
    EXPECT_TRUE(runtime.AbortUploadBatch(batch).IsErr());
}

TEST(GpuRuntimeUploadBatch, OwnsQueuedDataAndSubmitsMixedCopiesOnce) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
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
                                 GpuBufferUploadRequest{
                                     .dst = buffer,
                                     .data = bufferBytes,
                                 })
                    .IsOk());
    ASSERT_TRUE(runtime
                    .QueueUpload(batch,
                                 GpuTextureUploadRequest{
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
        EXPECT_EQ(state.Unwrap(), GpuTicketState::Resident);
    }
    ASSERT_TRUE(runtime.ConsumeUploadBatch(batch).IsOk());
    EXPECT_TRUE(runtime.ConsumeUploadBatch(batch).IsErr());
    for (const auto ticket : submit.Unwrap().tickets) {
        auto state = runtime.GetUploadState(ticket);
        ASSERT_TRUE(state.IsOk()) << state.GetError().Message();
        EXPECT_EQ(state.Unwrap(), GpuTicketState::Consumed);
    }
    EXPECT_EQ(batch.GetState(), GpuUploadBatchState::Submitted);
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
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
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
        runtime.QueueUpload(aborted, GpuBufferUploadRequest{.dst = buffer, .data = bytes}).IsOk());
    ASSERT_TRUE(runtime.AbortUploadBatch(aborted).IsOk());
    EXPECT_EQ(aborted.GetState(), GpuUploadBatchState::Aborted);
    EXPECT_TRUE(runtime.AbortUploadBatch(aborted).IsErr());
    EXPECT_TRUE(runtime.SubmitUploadBatch(aborted).IsErr());
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 0u);

    auto failedResult = runtime.BeginUploadBatch("failed");
    ASSERT_TRUE(failedResult.IsOk()) << failedResult.GetError().Message();
    auto failed = std::move(failedResult).Unwrap();
    ASSERT_TRUE(
        runtime.QueueUpload(failed, GpuBufferUploadRequest{.dst = buffer, .data = bytes}).IsOk());
    device.SetFailNextCopyBatch(true);
    EXPECT_TRUE(runtime.SubmitUploadBatch(failed).IsErr());
    EXPECT_EQ(failed.GetState(), GpuUploadBatchState::Failed);
    ASSERT_EQ(failed.GetTickets().size(), 1u);
    auto failedTicketState = runtime.GetUploadState(failed.GetTickets().front());
    ASSERT_TRUE(failedTicketState.IsOk()) << failedTicketState.GetError().Message();
    EXPECT_EQ(failedTicketState.Unwrap(), GpuTicketState::Failed);
    EXPECT_TRUE(runtime.SubmitUploadBatch(failed).IsErr());
    EXPECT_TRUE(runtime.AbortUploadBatch(failed).IsErr());
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 1u);
}

TEST(GpuRuntimeUploadBatch, MoveInvalidatesSourceAndPreservesOpenBatch) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();
    auto batchResult = runtime.BeginUploadBatch("move");
    ASSERT_TRUE(batchResult.IsOk()) << batchResult.GetError().Message();
    auto source = std::move(batchResult).Unwrap();

    auto destination = std::move(source);

    EXPECT_EQ(source.GetState(), GpuUploadBatchState::Invalid);
    EXPECT_EQ(destination.GetState(), GpuUploadBatchState::Open);
    EXPECT_TRUE(runtime.SubmitUploadBatch(source).IsErr());
    EXPECT_TRUE(runtime.AbortUploadBatch(destination).IsOk());
}

TEST(GpuRuntimeUploadBatch, OversizedSingleUploadFailsWithoutSilentBatchSplitting) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
        .device = &device,
        .stagingRingCapacityBytes = 64,
        .stagingRingAlignment = 16,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto& runtime = runtimeResult.Unwrap();
    auto bufferResult = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 65,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
    });
    ASSERT_TRUE(bufferResult.IsOk()) << bufferResult.GetError().Message();
    auto batchResult = runtime.BeginUploadBatch("oversized");
    ASSERT_TRUE(batchResult.IsOk()) << batchResult.GetError().Message();
    auto batch = std::move(batchResult).Unwrap();
    const std::array<std::byte, 65> bytes{};

    auto queue = runtime.QueueUpload(
        batch, GpuBufferUploadRequest{.dst = bufferResult.Unwrap(), .data = bytes});

    ASSERT_TRUE(queue.IsErr());
    EXPECT_EQ(queue.GetError().Code(), duct::ErrorCode::OutOfMemory);
    EXPECT_EQ(batch.GetState(), GpuUploadBatchState::Open);
    EXPECT_TRUE(runtime.AbortUploadBatch(batch).IsOk());
    EXPECT_EQ(device.GetCopyBatchSubmissionCount(), 0U);
}

TEST(GpuRuntimeContracts, FailedUploadDoesNotPublishTargetResidencyAndReleasesStagingRecord) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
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

    auto upload = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "rollback",
    });
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRingInFlightBytes, 32u);

    ASSERT_TRUE(runtime.FailUpload(upload.Unwrap()).IsOk());
    auto info = runtime.GetUploadInfo(upload.Unwrap());
    ASSERT_TRUE(info.IsOk()) << info.GetError().Message();
    EXPECT_EQ(info.Unwrap().state, GpuTicketState::Failed);
    EXPECT_FALSE(info.Unwrap().targetResidencyPublished);
    EXPECT_EQ(runtime.CaptureLedgerSnapshot().stagingRingInFlightBytes, 0u);
    EXPECT_TRUE(runtime.MarkUploadResident(upload.Unwrap(), {}).IsErr());

    auto submitted = runtime.StageUpload(GpuUploadDesc{
        .path = UploadPath::StagingCopy,
        .target = GpuResourceSubrange{.kind = GpuUploadResourceKind::Buffer, .byteSize = 32},
        .size = 32,
        .debugName = "submitted rollback",
    });
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_TRUE(runtime
                    .AdvanceUploadSubmittedByRenderOwner(submitted.Unwrap(),
                                                         GpuRetirementToken{
                                                             .queue = GpuQueueClass::Copy,
                                                             .progress = GpuProgressValue{20},
                                                             .frameSerial = 2,
                                                         })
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
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{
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
                auto allocation = runtime.TrackAllocation(GpuAllocationDesc{
                    .size = 64,
                    .alignment = 16,
                    .domain = GpuMemoryDomain::Upload,
                    .usage = GpuAllocationUsage::Staging,
                    .resourceKind = GpuAllocationResourceKind::StagingChunk,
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

} // namespace
