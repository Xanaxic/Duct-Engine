#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_residency/render_residency_state.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <atomic>
#include <future>
#include <string_view>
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
using duct::gpu_runtime::GpuAllocationUsage;
using duct::gpu_runtime::GpuRuntime;
using duct::gpu_runtime::GpuRuntimeCreateDesc;
using duct::gpu_runtime::GpuTicketState;
using duct::gpu_runtime::UploadPath;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::GpuProgressValue;
using duct::rhi::GpuQueueClass;
using duct::rhi::GpuRetirementToken;
using duct::tests::rendering::MockDevice;

TEST(GpuRuntimeTargets, RuntimeSkeletonCompilesAgainstRhiOnlyCreateDesc) {
    MockDevice device;
    GpuRuntimeCreateDesc desc{
        .device = &device,
        .debugName = "unit gpu runtime",
    };

    auto runtimeResult = GpuRuntime::Create(desc);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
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
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    auto& runtime = runtimeResult.Unwrap();

    auto first = runtime.TrackAllocation(GpuAllocationDesc{
        .size = 4096,
        .alignment = 256,
        .domain = GpuMemoryDomain::DeviceLocalHostVisible,
        .usage = GpuAllocationUsage::ShaderRead | GpuAllocationUsage::DeviceAddressable,
        .resourceKind = GpuAllocationResourceKind::PlacedTransientBuffer,
        .debugName = "placed transient",
    });
    ASSERT_TRUE(first.IsOk()) << first.GetMessage();

    auto committed = device.CreateBuffer(duct::rhi::BufferDesc{
        .size = 128,
        .usage = duct::rhi::BufferUsage::TransferDst,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "committed rhi buffer",
    });
    ASSERT_TRUE(committed.IsOk()) << committed.GetMessage();

    auto snapshot = runtime.CaptureLedgerSnapshot();
    EXPECT_EQ(snapshot.runtimeAllocationCount, 1u);
    EXPECT_EQ(snapshot.committedRhiResourceMirrorCount, 0u);
    EXPECT_EQ(snapshot.liveRuntimeAllocationBytes, 4096u);

    auto release = runtime.ReleaseAllocation(first.Unwrap());
    EXPECT_TRUE(release.IsOk()) << release.GetMessage();

    auto second = runtime.TrackAllocation(GpuAllocationDesc{
        .size = 1024,
        .alignment = 64,
        .domain = GpuMemoryDomain::AccelerationStructureScratch,
        .usage = GpuAllocationUsage::AccelerationStructureScratch,
        .resourceKind = GpuAllocationResourceKind::AccelerationStructureScratch,
        .debugName = "scratch",
    });
    ASSERT_TRUE(second.IsOk()) << second.GetMessage();
    EXPECT_EQ(second.Unwrap().index, first.Unwrap().index);
    EXPECT_NE(second.Unwrap().generation, first.Unwrap().generation);

    auto staleRelease = runtime.ReleaseAllocation(first.Unwrap());
    EXPECT_TRUE(staleRelease.IsErr());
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
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    auto& runtime = runtimeResult.Unwrap();

    auto descriptor = runtime.AllocateDescriptor(DescriptorSlotDesc{
        .scope = DescriptorScope::Global,
        .kind = DescriptorKind::SampledTexture,
        .debugName = "albedo descriptor",
    });
    ASSERT_TRUE(descriptor.IsOk()) << descriptor.GetMessage();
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
    EXPECT_TRUE(frameDescriptor.IsOk()) << frameDescriptor.GetMessage();

    auto write = runtime.BeginDescriptorWrite(descriptor.Unwrap());
    ASSERT_TRUE(write.IsOk()) << write.GetMessage();
    EXPECT_TRUE(runtime.BeginDescriptorWrite(descriptor.Unwrap()).IsErr());
    EXPECT_TRUE(runtime.CommitDescriptorWrite(write.Unwrap()).IsOk());

    auto retired =
        runtime.RetireDescriptor(descriptor.Unwrap(), GpuRetirementToken{
                                                          .queue = GpuQueueClass::Graphics,
                                                          .progress = GpuProgressValue{7},
                                                          .frameSerial = 1,
                                                      });
    EXPECT_TRUE(retired.IsOk()) << retired.GetMessage();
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
    ASSERT_TRUE(recycled.IsOk()) << recycled.GetMessage();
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
    ASSERT_TRUE(bindless.IsOk()) << bindless.GetMessage();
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
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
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
    EXPECT_EQ(descriptorExhausted.GetError(), duct::ErrorCode::DescriptorPoolExhausted);
    const std::string descriptorMessage{descriptorExhausted.GetMessage()};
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
    EXPECT_EQ(bindlessExhausted.GetError(), duct::ErrorCode::DescriptorPoolExhausted);
    const std::string bindlessMessage{bindlessExhausted.GetMessage()};
    EXPECT_NE(bindlessMessage.find("table=BindlessSampledTextures"), std::string::npos);
    EXPECT_NE(bindlessMessage.find("type=SampledTexture"), std::string::npos);
    EXPECT_NE(bindlessMessage.find("capacity=1"), std::string::npos);
    EXPECT_NE(bindlessMessage.find("highWater=1"), std::string::npos);
}

TEST(GpuRuntimeContracts, SamplerCacheReusesDescriptorsAndDestroysAfterRetirement) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    auto& runtime = runtimeResult.Unwrap();

    duct::rhi::SamplerDesc desc;
    desc.minFilter = duct::rhi::FilterMode::Linear;
    desc.magFilter = duct::rhi::FilterMode::Linear;
    desc.maxLod = 8.0F;
    desc.debugName = "linear repeat";

    auto first = runtime.AcquireSampler(desc);
    ASSERT_TRUE(first.IsOk()) << first.GetMessage();
    auto second = runtime.AcquireSampler(desc);
    ASSERT_TRUE(second.IsOk()) << second.GetMessage();
    EXPECT_EQ(first.Unwrap(), second.Unwrap());
    EXPECT_EQ(device.GetSamplerCreateCount(), 1u);

    auto releaseFirst = runtime.ReleaseSampler(first.Unwrap(), GpuRetirementToken{
                                                                   .queue = GpuQueueClass::Graphics,
                                                                   .progress = GpuProgressValue{11},
                                                                   .frameSerial = 4,
                                                               });
    EXPECT_TRUE(releaseFirst.IsOk()) << releaseFirst.GetMessage();
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{11});
    runtime.CollectRetired();
    EXPECT_FALSE(device.GetSamplerDestroyed(first.Unwrap().index));

    auto releaseSecond =
        runtime.ReleaseSampler(second.Unwrap(), GpuRetirementToken{
                                                    .queue = GpuQueueClass::Graphics,
                                                    .progress = GpuProgressValue{12},
                                                    .frameSerial = 5,
                                                });
    EXPECT_TRUE(releaseSecond.IsOk()) << releaseSecond.GetMessage();
    runtime.CollectRetired();
    EXPECT_FALSE(device.GetSamplerDestroyed(first.Unwrap().index));
    device.MarkCompletedGpuProgressForTest(GpuProgressValue{12});
    runtime.CollectRetired();
    EXPECT_TRUE(device.GetSamplerDestroyed(first.Unwrap().index));
}

TEST(GpuRuntimeContracts, UploadReadbackAndRetirementStateMachinesRejectIllegalTransitions) {
    MockDevice device;
    auto runtimeResult = GpuRuntime::Create(GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    auto& runtime = runtimeResult.Unwrap();

    auto upload = runtime.StageUpload(UploadPath::StagingCopy, 512, "mesh upload");
    ASSERT_TRUE(upload.IsOk()) << upload.GetMessage();
    EXPECT_EQ(runtime.GetUploadState(upload.Unwrap()).Unwrap(), GpuTicketState::Staged);
    EXPECT_TRUE(runtime.MarkUploadResident(upload.Unwrap()).IsErr());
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
    ASSERT_TRUE(readback.IsOk()) << readback.GetMessage();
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
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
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
