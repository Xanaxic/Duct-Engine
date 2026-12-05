// Unit tests for transient frame-graph physicalization, the persistent transient pool, and
// aliasing-barrier emission in FrameGraph::Execute. These tests exercise the
// pool/physicalize/ledger-sink surface in isolation against the mock RHI device.

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using duct::frame_graph::PhysicalizationPlan;
using duct::frame_graph::ResourceHandle;
using duct::render::FrameSlot;
using duct::render_transient_runtime::PhysicalizePolicy;
using duct::render_transient_runtime::PhysicalizeResult;
using duct::render_transient_runtime::TransientPlacedResource;
using duct::render_transient_runtime::TransientPlanKey;
using duct::render_transient_runtime::TransientPoolPolicy;
using duct::render_transient_runtime::TransientResourcePool;
using duct::tests::rendering::MockCommandList;
using duct::tests::rendering::MockDevice;

[[nodiscard]] auto CompletedToken(std::uint64_t progress = 1, std::uint64_t frameSerial = 1)
    -> duct::rhi::GpuRetirementToken {
    return duct::rhi::GpuRetirementToken{
        .frontier = duct::rhi::FrontierAt({duct::rhi::GpuQueueClass::Graphics, progress, 1}),
        .frameSerial = frameSerial,
    };
}

[[nodiscard]] auto MakeLifecycleBeginDesc() -> duct::render::FrameBeginDesc {
    duct::render::OutputDesc output;
    output.outputId = duct::render::OutputId{"main"};
    output.surfaceId = duct::render::SurfaceId{"surface"};
    output.kind = duct::render::OutputKind::Swapchain;
    output.format = duct::rhi::Format::R8G8B8A8_UNorm;
    output.extent = duct::render::Extent2D{1280, 720};
    output.extentPolicy = duct::render::ViewportExtentPolicy::SameFrameLayoutResolved;
    duct::render::OutputSetDesc outputSet;
    outputSet.outputs.push_back(output);
    duct::render::FrameBeginDesc beginDesc;
    beginDesc.kind = duct::render::FrameKind::Scene;
    beginDesc.ownerToken = duct::render::OwnerThreadToken{1};
    beginDesc.outputSet = std::move(outputSet);
    return beginDesc;
}

// Fake ledger sink that records Track/Release calls without a real GpuRuntime. Each Track returns
// a monotonically-increasing handle. Release records the retire event so leak tests can assert it
// was called for every tracked allocation.
class FakeLedgerSink final : public duct::render_transient_runtime::ITransientLedgerSink {
  public:
    [[nodiscard]] auto Track(const duct::gpu_runtime::AllocationDesc& desc)
        -> duct::Result<duct::gpu_runtime::AllocationHandle> override {
        const auto index = static_cast<std::uint32_t>(tracked_.size() + 1);
        duct::gpu_runtime::AllocationHandle handle{
            .index = index,
            .generation = 1,
            .kind = desc.resourceKind,
        };
        tracked_[index] = {handle, false};
        ++trackCount_;
        return duct::Result<duct::gpu_runtime::AllocationHandle>::Ok(handle);
    }
    [[nodiscard]] auto Release(duct::gpu_runtime::AllocationHandle handle,
                               duct::rhi::GpuRetirementToken token) -> duct::Result<void> override {
        ++releaseAttemptCount_;
        if (failReleaseOnCall_ > 0 && releaseAttemptCount_ == failReleaseOnCall_) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "FakeLedgerSink: injected release failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (!token.IsValid()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "FakeLedgerSink: Release requires a valid token",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto it = tracked_.find(handle.index);
        if (it == tracked_.end()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "FakeLedgerSink: Release for unknown handle",
                                           duct::ErrorSubsystem::Rendering);
        }
        it->second.released = true;
        ++releaseCount_;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto TrackCount() const noexcept -> std::size_t { return trackCount_; }
    [[nodiscard]] auto ReleaseCount() const noexcept -> std::size_t { return releaseCount_; }
    [[nodiscard]] auto ReleaseAttemptCount() const noexcept -> std::size_t {
        return releaseAttemptCount_;
    }
    void SetFailReleaseOnCall(std::size_t index) noexcept { failReleaseOnCall_ = index; }
    [[nodiscard]] auto AllReleased() const noexcept -> bool {
        for (const auto& [_, state] : tracked_) {
            if (!state.released) {
                return false;
            }
        }
        return true;
    }

  private:
    struct Entry {
        duct::gpu_runtime::AllocationHandle handle{};
        bool released = false;
    };
    std::unordered_map<std::uint32_t, Entry> tracked_;
    std::size_t trackCount_ = 0;
    std::size_t releaseCount_ = 0;
    std::size_t releaseAttemptCount_ = 0;
    std::size_t failReleaseOnCall_ = 0;
};

[[nodiscard]] auto MakePool(std::uint32_t framesInFlight, TransientPoolPolicy policy = {})
    -> std::unique_ptr<TransientResourcePool> {
    auto pool = std::make_unique<TransientResourcePool>();
    auto init = pool->Initialize(framesInFlight, policy);
    EXPECT_TRUE(init.IsOk()) << init.GetError().Message();
    return pool;
}

// Build a FrameGraph with one transient color-attachment texture, compile it, and run the
// physicalization planner. Returns the compile plan + physicalization plan for feeding Physicalize.
// `width`/`height` drive the texture desc; varying them between two frames exercises resize.
struct BuiltGraph {
    duct::frame_graph::CompilePlan compilePlan;
    duct::frame_graph::PhysicalizationPlan physPlan;
    ResourceHandle transient = duct::frame_graph::kInvalidResourceHandle;
};

[[nodiscard]] auto BuildSingleTransientTexturePhysPlan(
    MockDevice& device, std::uint32_t width, std::uint32_t height,
    duct::rhi::Format format = duct::rhi::Format::B8G8R8A8_SRGB,
    std::optional<duct::rhi::TextureOptimizedClearValue> optimizedClearValue = std::nullopt)
    -> BuiltGraph {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto transient = builder
                               .CreateTexture(duct::frame_graph::TextureDesc{
                                   .width = width,
                                   .height = height,
                                   .usage = duct::rhi::TextureUsage::ColorAttachment,
                                   .format = format,
                                   .optimizedClearValue = optimizedClearValue,
                                   .debugName = "transient_color",
                               })
                               .Unwrap();
    EXPECT_TRUE(
        builder
            .BeginPass("write_transparent", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    EXPECT_TRUE(
        builder.SetColorAttachment(transient, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    auto compile = graph.Compile();
    EXPECT_TRUE(compile.IsOk()) << compile.GetError().Message();
    auto compilePlanResult = graph.GetCompilePlan();
    EXPECT_TRUE(compilePlanResult.IsOk()) << compilePlanResult.GetError().Message();
    auto compilePlan = std::move(compilePlanResult).Unwrap().get();

    duct::frame_graph::TransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = false, // single-member groups; aliasing off keeps the test focused
        .debugNamePrefix = "test",
    };
    auto physPlanResult = duct::frame_graph::BuildPhysicalizationPlan(compilePlan, device, budget);
    EXPECT_TRUE(physPlanResult.IsOk()) << physPlanResult.GetError().Message();
    return BuiltGraph{
        .compilePlan = compilePlan,
        .physPlan = std::move(physPlanResult).Unwrap(),
        .transient = transient,
    };
}

[[nodiscard]] auto BuildSingleTransientBufferPhysPlan(MockDevice& device,
                                                      duct::rhi::BufferUsage usage,
                                                      std::uint64_t bytes = 4096,
                                                      std::uint64_t extraBytes = 0) -> BuiltGraph {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto transient = builder
                               .CreateBuffer(duct::frame_graph::BufferDesc{
                                   .sizeBytes = bytes,
                                   .usage = usage,
                                   .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
                                   .debugName = "transient_buffer",
                               })
                               .Unwrap();
    EXPECT_TRUE(
        builder
            .BeginPass("write_buffer", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    EXPECT_TRUE(builder
                    .Write(transient, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    if (extraBytes != 0) {
        const auto extra = builder
                               .CreateBuffer(duct::frame_graph::BufferDesc{
                                   .sizeBytes = extraBytes,
                                   .usage = usage,
                                   .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
                                   .debugName = "extra_buffer",
                               })
                               .Unwrap();
        EXPECT_TRUE(builder
                        .Write(extra, duct::rhi::ResourceState::ShaderWrite,
                               duct::frame_graph::FrameAccessStage::ComputeShader,
                               duct::frame_graph::FrameQueueIntent::Graphics)
                        .IsOk());
    }

    auto compile = graph.Compile();
    EXPECT_TRUE(compile.IsOk()) << compile.GetError().Message();
    auto compilePlanResult = graph.GetCompilePlan();
    EXPECT_TRUE(compilePlanResult.IsOk()) << compilePlanResult.GetError().Message();
    auto compilePlan = std::move(compilePlanResult).Unwrap().get();

    duct::frame_graph::TransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = false,
        .debugNamePrefix = "buffer_test",
    };
    auto physPlanResult = duct::frame_graph::BuildPhysicalizationPlan(compilePlan, device, budget);
    EXPECT_TRUE(physPlanResult.IsOk()) << physPlanResult.GetError().Message();
    return BuiltGraph{
        .compilePlan = compilePlan,
        .physPlan = std::move(physPlanResult).Unwrap(),
        .transient = transient,
    };
}

void MarkLifecycleSlotRetiredForTest(TransientResourcePool& pool, FrameSlot slot) {
    duct::render::FrameLifecycleDesc lifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::ExplicitRenderThread,
        .ownerToken{1},
    };
    auto lifecycleCreate = duct::render::FrameLifecycle::Create(lifecycleDesc);
    ASSERT_TRUE(lifecycleCreate.IsOk()) << lifecycleCreate.GetError().Message();
    auto lifecycle = std::move(lifecycleCreate).Unwrap();
    ASSERT_TRUE(pool.SubscribeTo(lifecycle).IsOk());

    auto token = lifecycle.BeginFrame(MakeLifecycleBeginDesc());
    ASSERT_TRUE(token.IsOk());
    ASSERT_TRUE(lifecycle.AcquireOutputs(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(duct::render::FrameSerial{slot.value + 1}).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(duct::render::FrameSerial{slot.value + 1}).IsOk());
    ASSERT_TRUE(pool.UnsubscribeFrom(lifecycle).IsOk());
}

void RetirePoolSlot(TransientResourcePool& pool, FrameSlot slot, FakeLedgerSink& sink,
                    std::uint64_t progress = 10) {
    ASSERT_TRUE(pool.Submit(slot, sink, CompletedToken(progress, slot.value + 1)).IsOk());
    MarkLifecycleSlotRetiredForTest(pool, slot);
}

} // namespace

// ── Pool basics ────────────────────────────────────────────────────────────

TEST(Physicalize, AliasNeedsCausalOrderNotJustDisjointPassIndices) {
    namespace fg = duct::frame_graph;
    using namespace duct::rhi;
    const auto build = [](bool dependent) {
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        const fg::TextureDesc desc{.width = 8,
                                   .height = 8,
                                   .usage =
                                       TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
                                   .format = Format::R8G8B8A8_UNorm};
        const auto a = builder.CreateTexture(desc);
        const auto b = builder.CreateTexture(desc);
        EXPECT_TRUE(a.IsOk());
        EXPECT_TRUE(b.IsOk());
        const auto shared =
            builder.ImportBuffer("copy dependency", BufferHandle{17, 1},
                                 {.sizeBytes = 16,
                                  .usage = BufferUsage::TransferDst | BufferUsage::Storage,
                                  .initialState = ResourceState::Common,
                                  .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                  .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
        const auto ok = [](fg::ExecuteContext&) { return duct::Result<void>::Ok(); };
        EXPECT_TRUE(builder.BeginPass("clear a", fg::PassType::Graphics, ok).IsOk());
        EXPECT_TRUE(builder.SetColorAttachment(a.Unwrap(), LoadOp::Clear, StoreOp::Store).IsOk());
        EXPECT_TRUE(builder
                        .BeginPass("copy", fg::PassType::Copy, ok,
                                   {.hasSideEffects = true, .preferredQueue = GpuQueueClass::Copy})
                        .IsOk());
        EXPECT_TRUE(builder
                        .Read(a.Unwrap(), ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                              fg::FrameQueueIntent::Copy)
                        .IsOk());
        if (dependent)
            EXPECT_TRUE(builder
                            .Write(shared, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                                   fg::FrameQueueIntent::Copy)
                            .IsOk());
        EXPECT_TRUE(
            builder.BeginPass("clear b", fg::PassType::Graphics, ok, {.hasSideEffects = true})
                .IsOk());
        if (dependent)
            EXPECT_TRUE(builder
                            .Read(shared, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                  fg::FrameQueueIntent::Graphics)
                            .IsOk());
        EXPECT_TRUE(builder.SetColorAttachment(b.Unwrap(), LoadOp::Clear, StoreOp::Store).IsOk());
        QueueTopology topology;
        topology.actual[QueueIndex(GpuQueueClass::Copy)] = GpuQueueClass::Copy;
        topology.channels[QueueIndex(GpuQueueClass::Copy)].copy = true;
        EXPECT_TRUE(graph.Compile(topology).IsOk());
        return graph;
    };

    MockDevice device;
    auto independentGraph = build(false);
    fg::PhysicalizationLayoutCache cache;
    fg::TransientMemoryDiagnostics stats;
    auto concurrent =
        cache.Resolve(independentGraph.GetCompilePlan().Unwrap().get(), device, 1, stats);
    EXPECT_EQ(stats.planRebuildCount, 1U);
    ASSERT_TRUE(concurrent.IsOk()) << duct::FormatError(concurrent.GetError());
    ASSERT_EQ(concurrent.Unwrap().get().placements.size(), 2U);
    EXPECT_NE(concurrent.Unwrap().get().placements[0].offset,
              concurrent.Unwrap().get().placements[1].offset);
    EXPECT_TRUE(concurrent.Unwrap().get().handoffs.empty());
    auto graph = build(true);
    const auto& compiled = graph.GetCompilePlan().Unwrap().get();
    auto ordered = cache.Resolve(compiled, device, 1, stats);
    EXPECT_EQ(stats.planRebuildCount, 2U);
    ASSERT_TRUE(ordered.IsOk()) << duct::FormatError(ordered.GetError());
    ASSERT_EQ(ordered.Unwrap().get().blocks.size(), 1U);
    EXPECT_EQ(ordered.Unwrap().get().blocks[0].members.size(), 2U);
    auto pool = MakePool(2);
    FakeLedgerSink sink;
    auto placement = Physicalize(compiled, ordered.Unwrap().get(), *pool, device, sink,
                                 FrameSlot{0}, CompletedToken(), {.enablePhysicalAliasing = true});
    ASSERT_TRUE(placement.IsOk()) << duct::FormatError(placement.GetError());
    const auto& physical = placement.Unwrap().physicalization;
    ASSERT_EQ(physical.aliasBarriers.size(), 1U);
    const auto handoff = compiled.queuePlan.passBatches[physical.aliasBarriers[0].afterPassIndex];
    for (const auto& batch : compiled.queuePlan.batches) {
        MockCommandList commands;
        auto result = graph.ExecuteBatch(device, batch.batchId, commands, physical);
        ASSERT_TRUE(result.IsOk()) << duct::FormatError(result.GetError());
        EXPECT_EQ(std::ranges::count(commands.recordedBarriers, ResourceBarrierKind::Aliasing,
                                     &ResourceBarrierDesc::kind),
                  batch.batchId == handoff ? 1 : 0);
    }
    pool->Destroy(device, sink, CompletedToken());
    EXPECT_TRUE(sink.AllReleased());
}

TEST(TransientResourcePool, InitializeRejectsZeroFrames) {
    TransientResourcePool pool;
    auto result = pool.Initialize(0);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(TransientResourcePool, LookupOnEmptySlotReturnsNull) {
    auto pool = MakePool(2);
    TransientPlanKey key;
    key.aliasGroupMembers = {1, 2};
    key.mergedBackingSize = 1024;
    auto lookup = pool->Lookup(FrameSlot{0}, key);
    ASSERT_TRUE(lookup.IsOk());
    EXPECT_EQ(lookup.Unwrap(), nullptr);
}

TEST(TransientResourcePool, AuxiliaryQueueAndFrameSlotMustBothRetireBeforeReuse) {
    for (bool graphicsFirst : {false, true}) {
        SCOPED_TRACE(graphicsFirst);
        auto device = std::make_unique<MockDevice>();
        FakeLedgerSink sink;
        auto pool = MakePool(2);
        auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
        const auto rollback = device->GraphicsRetirementToken({1}, 1);
        ASSERT_TRUE(Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink,
                                FrameSlot{0}, rollback, {})
                        .IsOk());
        auto both = device->GraphicsRetirementToken({2}, 1);
        both.frontier =
            Join(both.frontier, duct::rhi::FrontierAt({duct::rhi::GpuQueueClass::Copy, 7,
                                                       device->QueueDeviceGeneration()}));
        ASSERT_TRUE(pool->Submit(FrameSlot{0}, sink, both).IsOk());
        if (graphicsFirst)
            MarkLifecycleSlotRetiredForTest(*pool, FrameSlot{0});
        else
            device->MarkCompletedCopyForTest(7);

        pool->CollectRetiredSlot(FrameSlot{0}, *device);
        EXPECT_TRUE(pool->SlotState(FrameSlot{0}).Unwrap().first);

        if (graphicsFirst)
            device->MarkCompletedCopyForTest(7);
        else
            MarkLifecycleSlotRetiredForTest(*pool, FrameSlot{0});
        pool->CollectRetiredSlot(FrameSlot{0}, *device);
        EXPECT_FALSE(pool->SlotState(FrameSlot{0}).Unwrap().first);
        EXPECT_TRUE(pool->ReleaseSlotResources(FrameSlot{0}, *device, sink, both).IsOk());
    }
}

TEST(TransientResourcePool, DirectFrameRequiresWholeNativeFrontierBeforeReusingSlot) {
    namespace rhi = duct::rhi;
    MockDevice device;
    FakeLedgerSink sink;
    auto pool = MakePool(1);
    const auto built = BuildSingleTransientTexturePhysPlan(device, 64, 64);
    constexpr FrameSlot slot{0};
    const auto complete = device.GraphicsRetirementToken({1}, 1);
    const auto prepare = [&] {
        return Physicalize(built.compilePlan, built.physPlan, *pool, device, sink, slot, complete,
                           {});
    };
    ASSERT_TRUE(prepare().IsOk());
    auto submitted = device.GraphicsRetirementToken({2}, 1);
    submitted.frontier =
        Join(submitted.frontier,
             rhi::FrontierAt({rhi::GpuQueueClass::Copy, 3, device.QueueDeviceGeneration()}));
    ASSERT_TRUE(pool->Submit(slot, sink, submitted).IsOk());
    device.MarkCompletedGpuProgressForTest({2});
    EXPECT_TRUE(prepare().IsErr());
    EXPECT_EQ(device.GetAllocateBackingBlockCount(), 1U);
    device.MarkCompletedCopyForTest(3);
    const auto reused = prepare();
    ASSERT_TRUE(reused.IsOk()) << duct::FormatError(reused.GetError());
    EXPECT_TRUE(reused.Unwrap().reusedAllFromPool);
    pool->Destroy(device, sink, submitted);
    EXPECT_TRUE(sink.AllReleased());
}

TEST(TransientResourcePool, LookupRejectsOutOfRangeSlot) {
    auto pool = MakePool(2);
    TransientPlanKey key;
    auto lookup = pool->Lookup(FrameSlot{5}, key);
    ASSERT_TRUE(lookup.IsErr());
    EXPECT_EQ(lookup.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(TransientResourcePool, EqualFootprintsDoNotMakeVolumeShapesInterchangeable) {
    TransientPlanKey key;
    key.aliasGroupMembers = {0};
    key.mergedBackingSize = 65536;
    key.members = {{.placedSize = 65536,
                    .width = 17,
                    .height = 9,
                    .dimension = duct::rhi::TextureDimension::Texture3D,
                    .format = duct::rhi::Format::R16G16B16A16_SFloat}};

    auto candidate = key;
    candidate.members.front().dimension = duct::rhi::TextureDimension::Texture2D;
    EXPECT_NE(candidate, key) << "A depth-one volume still needs a 3D view";
    candidate = key;
    candidate.members.front().depth = 5;
    EXPECT_NE(candidate, key)
        << "Two volumes can fit the same allocation but have different Z extents";
}

TEST(TransientResourcePool, RetirementNotificationDoesNotRecycleNeverSubmittedActiveFresh) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);
    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    PhysicalizePolicy policy;

    auto first = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                             CompletedToken(), policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    MarkLifecycleSlotRetiredForTest(*pool, FrameSlot{0});

    auto retry = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                             CompletedToken(), policy);
    ASSERT_TRUE(retry.IsErr());
    EXPECT_NE(std::string(retry.GetError().Message()).find("poisoned"), std::string::npos);

    (void)pool->Destroy(*device, sink, CompletedToken());
}

TEST(TransientResourcePool, RetirementNotificationDoesNotRecycleNeverSubmittedActiveReused) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);
    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    PhysicalizePolicy policy;

    auto first = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                             CompletedToken(), policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    RetirePoolSlot(*pool, FrameSlot{0}, sink);

    auto reused = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                              CompletedToken(), policy);
    ASSERT_TRUE(reused.IsOk()) << reused.GetError().Message();
    ASSERT_TRUE(reused.Unwrap().reusedAllFromPool);

    MarkLifecycleSlotRetiredForTest(*pool, FrameSlot{0});

    auto retry = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                             CompletedToken(), policy);
    ASSERT_TRUE(retry.IsErr());
    EXPECT_NE(std::string(retry.GetError().Message()).find("poisoned"), std::string::npos);

    (void)pool->Destroy(*device, sink, CompletedToken());
}

// ── Physicalize + pool reuse steady-state ──────────────────────────────────

TEST(Physicalize, FirstFrameAllocatesFreshBackingBlockAndPlacedResources) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    ASSERT_FALSE(built.physPlan.blocks.empty());

    PhysicalizePolicy policy;
    auto result = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                              CompletedToken(), policy);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto phys = std::move(result).Unwrap();
    EXPECT_EQ(phys.newlyAllocatedBackingBlocks, 1u);
    EXPECT_EQ(phys.newlyCreatedPlacedResources, 1u);
    EXPECT_FALSE(phys.reusedAllFromPool);
    EXPECT_EQ(device->GetAllocateBackingBlockCount(), 1u);
    EXPECT_EQ(device->GetCreatePlacedTextureCount(), 1u);
    EXPECT_EQ(sink.TrackCount(), 1u);
    EXPECT_EQ(phys.physicalization.textureHandles.size(), 1u);
    EXPECT_TRUE(phys.physicalization.textureHandles.contains(built.transient));

    (void)pool->Destroy(*device, sink, CompletedToken());
}

TEST(Physicalize, GrowthAdmissionCountsOnlyReusableBackingBeforeAllocating) {
    MockDevice device;
    device.SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);
    constexpr auto usage = duct::rhi::BufferUsage::Storage;
    const auto base = BuildSingleTransientBufferPhysPlan(device, usage, 48);
    auto mixed = BuildSingleTransientBufferPhysPlan(device, usage, 48, 16);
    ASSERT_TRUE(Physicalize(base.compilePlan, base.physPlan, *pool, device, sink, FrameSlot{0},
                            CompletedToken(), {})
                    .IsOk());
    RetirePoolSlot(*pool, FrameSlot{0}, sink);

    PhysicalizePolicy capped{.growthBudgetBytes = 15, .sampleRevision = 9};
    duct::frame_graph::TransientMemoryDiagnostics stats;
    const auto denied = Physicalize(mixed.compilePlan, mixed.physPlan, *pool, device, sink,
                                    FrameSlot{0}, CompletedToken(), capped, &stats);
    ASSERT_TRUE(denied.IsErr());
    EXPECT_EQ(denied.GetError().Code(), duct::ErrorCode::OutOfGPUMemory);
    EXPECT_NE(denied.GetError().Message().find(
                  "slot=0 requiredTotal=64 reusable=48 fresh=16 headroom=15 sampleRevision=9"),
              std::string::npos);
    EXPECT_EQ(device.GetAllocateBackingBlockCount(), 1U);
    EXPECT_EQ(stats.newBackingBytes, 0U);
    EXPECT_FALSE(pool->HasQueuedResources());

    capped.growthBudgetBytes = 16;
    ASSERT_TRUE(Physicalize(mixed.compilePlan, mixed.physPlan, *pool, device, sink, FrameSlot{0},
                            CompletedToken(), capped, &stats)
                    .IsOk());
    EXPECT_EQ(stats.reusedBackingBytes, 48U);
    EXPECT_EQ(stats.newBackingBytes, 16U);
    EXPECT_EQ(device.GetAllocateBackingBlockCount(), 2U);
    pool->Destroy(device, sink, CompletedToken());
}

TEST(Physicalize, DeferredBackingReleaseRestoresSameSampleGrowthAcrossSlots) {
    MockDevice device;
    device.SetPlacedResourceCompatibilityMask(0x1);
    auto original = BuildSingleTransientTexturePhysPlan(device, 64, 64);
    // Equal capacity alone does not make memory type masks compatible.
    device.SetPlacedResourceCompatibilityMask(0x2);
    auto replacement = BuildSingleTransientTexturePhysPlan(device, 64, 64);
    device.SetPlacedResourceCompatibilityMask(0x1);
    const auto bytes = original.physPlan.blocks[0].capacity;
    ASSERT_EQ(replacement.physPlan.blocks[0].capacity, bytes);
    auto runtime =
        duct::gpu_runtime::Runtime::Create(
            {.device = &device,
             .budgetProvider =
                 [bytes] {
                     duct::rhi::GpuMemoryBudgetSnapshot snapshot;
                     snapshot.heaps = {{.budgetBytes = 3 * bytes, .budgetSupported = true}};
                     return snapshot;
                 }})
            .Unwrap();
    duct::render_transient_runtime::GpuRuntimeLedgerSink sink(runtime);
    auto lifecycle = duct::render::FrameLifecycle::Create(
                         {.framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1}})
                         .Unwrap();
    auto pool = MakePool(2);
    ASSERT_TRUE(pool->SubscribeTo(lifecycle).IsOk());
    const auto sample = runtime.GetLocalVramBudget();
    ASSERT_TRUE(sample.available);
    const auto allocate = [&](BuiltGraph& built, FrameSlot slot) {
        return Physicalize(built.compilePlan, built.physPlan, *pool, device, sink, slot,
                           device.GraphicsRetirementToken({1}, 1),
                           {.reconcileCachedBlocks = true,
                            .deferRhiResourceRelease = true,
                            .growthBudgetBytes = runtime.RemainingTransientGrowth(sample.revision),
                            .sampleRevision = sample.revision});
    };
    for (const auto slot : {FrameSlot{0}, FrameSlot{1}}) {
        const auto frame = lifecycle.BeginFrame(MakeLifecycleBeginDesc()).Unwrap();
        ASSERT_EQ(frame.GetFrameSlot().Unwrap().value, slot.value);
        const auto serial = frame.GetFrameSerial().Unwrap();
        ASSERT_TRUE(lifecycle.AcquireOutputs(frame).IsOk());
        ASSERT_TRUE(lifecycle.BeginGraphBuild(frame).IsOk());
        ASSERT_TRUE(allocate(original, slot).IsOk());
        ASSERT_TRUE(lifecycle.PrepareSubmission(frame).IsOk());
        ASSERT_TRUE(
            pool->Submit(slot, sink, device.GraphicsRetirementToken({serial.value}, serial.value))
                .IsOk());
        ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(serial).IsOk());
        ASSERT_TRUE(lifecycle.RetireFrame(serial).IsOk());
        ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(serial).IsOk());
    }
    device.SetPlacedResourceCompatibilityMask(0x2);
    ASSERT_EQ(runtime.RemainingTransientGrowth(sample.revision), bytes);
    ASSERT_TRUE(allocate(replacement, FrameSlot{0}).IsOk());
    ASSERT_TRUE(pool->HasQueuedResources());
    EXPECT_EQ(runtime.RemainingTransientGrowth(sample.revision), 0U);
    auto denied = allocate(replacement, FrameSlot{1});
    ASSERT_TRUE(denied.IsErr());
    EXPECT_EQ(denied.GetError().Code(), duct::ErrorCode::OutOfGPUMemory);
    EXPECT_EQ(device.GetAllocateBackingBlockCount(), 3U);

    ASSERT_TRUE(
        pool->ReleaseQueuedResources(device, sink, device.GraphicsRetirementToken({1}, 1)).IsOk());
    EXPECT_EQ(runtime.RemainingTransientGrowth(sample.revision), bytes);
    ASSERT_TRUE(allocate(replacement, FrameSlot{1}).IsOk());
    EXPECT_EQ(runtime.RemainingTransientGrowth(sample.revision), 0U);
    pool->Destroy(device, sink, device.GraphicsRetirementToken({2}, 2));
    EXPECT_EQ(runtime.RemainingTransientGrowth(sample.revision), 3 * bytes);
}

TEST(Physicalize, CriticalTrimQueuesOnlyUnusedRetiredEntriesInTheAcquiredSlot) {
    MockDevice device;
    device.SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);
    constexpr auto usage = duct::rhi::BufferUsage::Storage;
    const auto both = BuildSingleTransientBufferPhysPlan(device, usage, 48, 16);
    auto base = BuildSingleTransientBufferPhysPlan(device, usage, 48);
    for (const auto slot : {FrameSlot{0}, FrameSlot{1}})
        ASSERT_TRUE(Physicalize(both.compilePlan, both.physPlan, *pool, device, sink, slot,
                                CompletedToken(), {})
                        .IsOk());
    RetirePoolSlot(*pool, FrameSlot{0}, sink);
    const PhysicalizePolicy policy{.reconcileCachedBlocks = true,
                                   .deferRhiResourceRelease = true,
                                   .trimUnusedCachedEntries = true,
                                   .growthBudgetBytes = 0};
    duct::frame_graph::TransientMemoryDiagnostics stats;
    ASSERT_TRUE(Physicalize(base.compilePlan, base.physPlan, *pool, device, sink, FrameSlot{0},
                            CompletedToken(), policy, &stats)
                    .IsOk());
    EXPECT_EQ(stats.reusedBackingBytes, 48U);
    EXPECT_EQ(stats.newBackingBytes, 0U);
    EXPECT_EQ(stats.trimmedCachedBytes, 16U);
    EXPECT_EQ(device.GetAllocateBackingBlockCount(), 4U);
    EXPECT_EQ(device.CaptureResourceLeakReport().backingResources.size(), 4U);
    ASSERT_TRUE(pool->ReleaseQueuedResources(device, sink, CompletedToken()).IsOk());
    EXPECT_EQ(device.CaptureResourceLeakReport().backingResources.size(), 3U);
    pool->Destroy(device, sink, CompletedToken());
}

TEST(Physicalize, RejectsInvalidRollbackTokenBeforeTrackingTransientResources) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    PhysicalizePolicy policy;
    auto result = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                              duct::rhi::GpuRetirementToken{}, policy);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(sink.TrackCount(), 0U);

    auto state = pool->SlotState(FrameSlot{0});
    ASSERT_TRUE(state.IsOk());
    auto [inUse, everAllocated] = state.Unwrap();
    EXPECT_FALSE(inUse);
    EXPECT_FALSE(everAllocated);
}

TEST(TransientResourcePool, AbortSlotResourcesPropagatesLedgerReleaseFailure) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    PhysicalizePolicy policy;
    auto result = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                              CompletedToken(), policy);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    auto abort =
        pool->AbortSlotResources(FrameSlot{0}, *device, sink, duct::rhi::GpuRetirementToken{});
    ASSERT_TRUE(abort.IsErr());
    EXPECT_EQ(abort.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(abort.GetError().Message()).find("valid token"), std::string::npos);
    EXPECT_EQ(sink.ReleaseCount(), 0U);

    (void)pool->Destroy(*device, sink, CompletedToken());
}

TEST(TransientResourcePool, LedgerReleaseFailureAggregatesAndReleasesRemainingRecords) {
    MockDevice device;
    FakeLedgerSink sink;
    sink.SetFailReleaseOnCall(1);
    auto pool = MakePool(1);

    auto first = sink.Track(duct::gpu_runtime::AllocationDesc{});
    ASSERT_TRUE(first.IsOk());
    auto second = sink.Track(duct::gpu_runtime::AllocationDesc{});
    ASSERT_TRUE(second.IsOk());
    TransientPlanKey key;
    key.aliasGroupMembers = {1, 2};
    key.mergedBackingSize = 4096;
    std::vector<duct::render_transient_runtime::TransientLedgerRecord> records;
    records.push_back(duct::render_transient_runtime::TransientLedgerRecord{
        .resource = 1, .allocation = first.Unwrap()});
    records.push_back(duct::render_transient_runtime::TransientLedgerRecord{
        .resource = 2, .allocation = second.Unwrap()});
    ASSERT_TRUE(
        pool->Store(FrameSlot{0}, key, duct::rhi::BackingBlockHandle{}, {}, std::move(records))
            .IsOk());

    auto abort = pool->AbortSlotResources(FrameSlot{0}, device, sink, CompletedToken());

    ASSERT_TRUE(abort.IsErr());
    EXPECT_EQ(abort.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(abort.GetError().Message()).find("injected release failure"),
              std::string::npos);
    EXPECT_EQ(sink.ReleaseAttemptCount(), 2U);
    EXPECT_EQ(sink.ReleaseCount(), 1U);
    EXPECT_FALSE(sink.AllReleased());
    EXPECT_FALSE(pool->RetiredEntries(FrameSlot{0}).IsOk());
    auto retried = pool->AbortSlotResources(FrameSlot{0}, device, sink, CompletedToken());
    ASSERT_TRUE(retried.IsOk()) << retried.GetError().Message();
    EXPECT_TRUE(sink.AllReleased());
    EXPECT_EQ(sink.ReleaseAttemptCount(), 3U);
    EXPECT_EQ(sink.ReleaseCount(), 2U);
    (void)pool->Destroy(device, sink, CompletedToken());
}

TEST(Physicalize, SecondFrameReusesSlotZeroNewAllocations) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    ASSERT_FALSE(built.physPlan.blocks.empty());

    PhysicalizePolicy policy;
    auto first = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                             CompletedToken(), policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto firstPhysicalization = std::move(first).Unwrap();
    ASSERT_TRUE(firstPhysicalization.physicalization.initialStates.contains(built.transient));
    EXPECT_EQ(firstPhysicalization.physicalization.initialStates.at(built.transient),
              duct::rhi::ResourceState::Undefined);

    // Mark slot retired before second physicalize — the lifecycle would normally do this via
    // OnFrameSlotRetired. Directly simulate retirement on the pool.
    auto stateResult = pool->SlotState(FrameSlot{0});
    ASSERT_TRUE(stateResult.IsOk());
    auto [inUse, everAllocated] = stateResult.Unwrap();
    ASSERT_TRUE(inUse);
    ASSERT_TRUE(everAllocated);
    ASSERT_TRUE(pool->Submit(FrameSlot{0}, sink, CompletedToken()).IsOk());

    // Manually simulate retirement. We expose this by going through the lifecycle subscription
    // path: register the pool to a lifecycle, then MarkGpuFenceRetired the slot.
    duct::render::FrameLifecycleDesc lifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::ExplicitRenderThread,
        .ownerToken{1},
    };
    auto lifecycleCreate = duct::render::FrameLifecycle::Create(lifecycleDesc);
    ASSERT_TRUE(lifecycleCreate.IsOk()) << lifecycleCreate.GetError().Message();
    auto lifecycle = std::move(lifecycleCreate).Unwrap();
    ASSERT_TRUE(pool->SubscribeTo(lifecycle).IsOk());

    // Drive a frame to mark the slot in-flight, then retire it. BeginFrame serial=1,
    // slot=(1-1)%2=0.
    auto token = lifecycle.BeginFrame(MakeLifecycleBeginDesc());
    ASSERT_TRUE(token.IsOk());
    ASSERT_TRUE(lifecycle.AcquireOutputs(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(duct::render::FrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(duct::render::FrameSerial{1}).IsOk());

    // Slot 0 should now be retired.
    auto stateAfter = pool->SlotState(FrameSlot{0});
    ASSERT_TRUE(stateAfter.IsOk());
    auto [inUseAfter, _] = stateAfter.Unwrap();
    EXPECT_FALSE(inUseAfter);

    // Second physicalize with the SAME plan should retire-zero new allocations.
    policy.growthBudgetBytes = 0;
    policy.sampleRevision = 17;
    policy.trimUnusedCachedEntries = true;
    duct::frame_graph::TransientMemoryDiagnostics memory;
    auto second = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                              CompletedToken(), policy, &memory);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto secondPhysicalization = std::move(second).Unwrap();
    EXPECT_EQ(secondPhysicalization.newlyAllocatedBackingBlocks, 0u);
    EXPECT_EQ(secondPhysicalization.newlyCreatedPlacedResources, 0u);
    EXPECT_TRUE(secondPhysicalization.reusedAllFromPool);
    EXPECT_EQ(device->GetAllocateBackingBlockCount(), 1u); // unchanged from frame 1
    EXPECT_EQ(device->GetCreatePlacedTextureCount(), 1u);  // unchanged from frame 1
    EXPECT_EQ(memory.sampleRevision, 17u);
    EXPECT_EQ(memory.growthBudgetBytes, 0u);
    EXPECT_GT(memory.requiredBackingBytes, 0u);
    EXPECT_EQ(memory.reusedBackingBytes, memory.requiredBackingBytes);
    EXPECT_EQ(memory.newBackingBytes, 0u);
    EXPECT_EQ(memory.trimmedCachedBytes, 0u);
    EXPECT_TRUE(secondPhysicalization.physicalization.textureHandles.contains(built.transient));
    ASSERT_TRUE(secondPhysicalization.physicalization.initialStates.contains(built.transient));
    EXPECT_EQ(secondPhysicalization.physicalization.initialStates.at(built.transient),
              duct::rhi::ResourceState::ColorAttachment);

    (void)pool->UnsubscribeFrom(lifecycle);
    (void)pool->Destroy(*device, sink, CompletedToken());
}

TEST(Physicalize, FinalStateUsesLastBarrierThenFallsBackToInitialState) {
    namespace rhi = duct::rhi;
    MockDevice device;
    FakeLedgerSink sink;
    auto pool = MakePool(1);
    auto built = BuildSingleTransientTexturePhysPlan(device, 64, 64);
    auto& compile = built.compilePlan;
    const auto handle = built.transient;
    const auto slot = FrameSlot{0};
    const auto run = [&] {
        return Physicalize(compile, built.physPlan, *pool, device, sink, slot, CompletedToken(),
                           {});
    };

    ASSERT_FALSE(compile.barriers.empty());
    auto lastBarrier = compile.barriers.back();
    ASSERT_EQ(lastBarrier.resource, handle);
    lastBarrier.dstState = rhi::ResourceState::ShaderRead;
    compile.barriers.push_back(lastBarrier);
    ASSERT_TRUE(run().IsOk());
    RetirePoolSlot(*pool, slot, sink);

    compile.barriers.clear();
    auto& record = compile.resources[compile.resourceIndexByHandle[handle]];
    record.initialState = rhi::ResourceState::CopySrc;
    auto canceled = run();
    ASSERT_TRUE(canceled.IsOk()) << canceled.GetError().Message();
    EXPECT_EQ(canceled.Unwrap().physicalization.initialStates.at(handle),
              rhi::ResourceState::ShaderRead);
    ASSERT_TRUE(pool->AbortSlotResources(slot, device, sink, CompletedToken()).IsOk());
    auto submitted = run();
    ASSERT_TRUE(submitted.IsOk());
    EXPECT_EQ(submitted.Unwrap().physicalization.initialStates.at(handle),
              rhi::ResourceState::ShaderRead);
    RetirePoolSlot(*pool, slot, sink);

    auto next = run();
    ASSERT_TRUE(next.IsOk());
    EXPECT_EQ(next.Unwrap().physicalization.initialStates.at(handle), rhi::ResourceState::CopySrc);
    RetirePoolSlot(*pool, slot, sink);
    record.initialState = rhi::ResourceState::Undefined;
    const auto invalid = run();
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(invalid.GetError().Message().find("no concrete final state"), std::string::npos);
    pool->Destroy(device, sink, CompletedToken());
    EXPECT_TRUE(sink.AllReleased());
}

TEST(TransientResourcePool, CancelingNewerPreparedSlotDoesNotRetireOlderGpuSlot) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);
    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    PhysicalizePolicy policy;

    duct::render::FrameLifecycleDesc lifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 2},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::ExplicitRenderThread,
        .ownerToken{1},
    };
    auto lifecycleResult = duct::render::FrameLifecycle::Create(lifecycleDesc);
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();
    ASSERT_TRUE(pool->SubscribeTo(lifecycle).IsOk());

    auto firstPhysical = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink,
                                     FrameSlot{0}, CompletedToken(), policy);
    ASSERT_TRUE(firstPhysical.IsOk()) << firstPhysical.GetError().Message();
    ASSERT_TRUE(pool->Submit(FrameSlot{0}, sink, CompletedToken()).IsOk());
    auto first = lifecycle.BeginFrame(MakeLifecycleBeginDesc());
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(lifecycle.AcquireOutputs(first.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(first.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(first.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(duct::render::FrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(duct::render::FrameSerial{1}).IsOk());

    auto secondPhysical = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink,
                                      FrameSlot{1}, CompletedToken(), policy);
    ASSERT_TRUE(secondPhysical.IsOk()) << secondPhysical.GetError().Message();
    auto second = lifecycle.BeginFrame(MakeLifecycleBeginDesc());
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    ASSERT_TRUE(lifecycle.AcquireOutputs(second.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(second.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(second.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(duct::render::FrameSerial{2}).IsOk());

    // Product cancellation drops recorded resources before notifying a canceled frame.
    ASSERT_TRUE(pool->AbortSlotResources(FrameSlot{1}, *device, sink, CompletedToken()).IsOk());
    ASSERT_TRUE(lifecycle.CancelUnsubmittedFrame(duct::render::FrameSerial{2}).IsOk());
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 0U);
    EXPECT_TRUE(pool->SlotState(FrameSlot{0}).Unwrap().first);
    EXPECT_FALSE(pool->SlotState(FrameSlot{1}).Unwrap().first);

    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(duct::render::FrameSerial{1}).IsOk());
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 1U);
    EXPECT_FALSE(pool->SlotState(FrameSlot{0}).Unwrap().first);

    ASSERT_TRUE(pool->UnsubscribeFrom(lifecycle).IsOk());
    pool->Destroy(*device, sink, CompletedToken());
}

TEST(Physicalization, PoolHitStillEmitsAliasingBarrier) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder
                           .CreateTexture(duct::frame_graph::TextureDesc{
                               .width = 128,
                               .height = 128,
                               .usage = duct::rhi::TextureUsage::ColorAttachment,
                               .format = duct::rhi::Format::B8G8R8A8_SRGB,
                               .debugName = "pool_hit_alias_first",
                           })
                           .Unwrap();
    const auto second = builder
                            .CreateTexture(duct::frame_graph::TextureDesc{
                                .width = 128,
                                .height = 128,
                                .usage = duct::rhi::TextureUsage::ColorAttachment,
                                .format = duct::rhi::Format::B8G8R8A8_SRGB,
                                .debugName = "pool_hit_alias_second",
                            })
                            .Unwrap();
    ASSERT_TRUE(
        builder
            .BeginPass("write_first", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(
        builder
            .BeginPass("write_second", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto compilePlanResult = graph.GetCompilePlan();
    ASSERT_TRUE(compilePlanResult.IsOk()) << compilePlanResult.GetError().Message();
    const auto& compilePlan = compilePlanResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = true,
        .debugNamePrefix = "pool_hit_alias",
    };
    auto physPlanResult = duct::frame_graph::BuildPhysicalizationPlan(compilePlan, device, budget);
    ASSERT_TRUE(physPlanResult.IsOk()) << physPlanResult.GetError().Message();
    auto physPlan = std::move(physPlanResult).Unwrap();
    ASSERT_EQ(physPlan.blocks.size(), 1U);
    ASSERT_EQ(physPlan.blocks[0].members.size(), 2U);

    auto pool = MakePool(2);
    FakeLedgerSink sink;
    PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .debugNamePrefix = "pool_hit_alias",
    };

    auto firstPhysicalize = Physicalize(compilePlan, physPlan, *pool, device, sink, FrameSlot{0},
                                        CompletedToken(), policy);
    ASSERT_TRUE(firstPhysicalize.IsOk()) << firstPhysicalize.GetError().Message();
    ASSERT_FALSE(firstPhysicalize.Unwrap().physicalization.aliasBarriers.empty());

    RetirePoolSlot(*pool, FrameSlot{0}, sink);

    auto secondPhysicalize = Physicalize(compilePlan, physPlan, *pool, device, sink, FrameSlot{0},
                                         CompletedToken(), policy);
    ASSERT_TRUE(secondPhysicalize.IsOk()) << secondPhysicalize.GetError().Message();
    auto secondResult = std::move(secondPhysicalize).Unwrap();
    ASSERT_TRUE(secondResult.reusedAllFromPool);
    EXPECT_FALSE(secondResult.physicalization.aliasBarriers.empty())
        << "Pool-hit alias groups must emit the same real aliasing barrier as fresh groups";

    (void)pool->Destroy(device, sink, CompletedToken());
}

TEST(Physicalization, SameFootprintDifferentTextureFormatDoesNotReusePoolEntry) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto srgb =
        BuildSingleTransientTexturePhysPlan(*device, 64, 64, duct::rhi::Format::B8G8R8A8_SRGB);
    auto rgba =
        BuildSingleTransientTexturePhysPlan(*device, 64, 64, duct::rhi::Format::R8G8B8A8_UNorm);
    PhysicalizePolicy policy;
    auto first = Physicalize(srgb.compilePlan, srgb.physPlan, *pool, *device, sink, FrameSlot{0},
                             CompletedToken(), policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    RetirePoolSlot(*pool, FrameSlot{0}, sink);

    auto second = Physicalize(rgba.compilePlan, rgba.physPlan, *pool, *device, sink, FrameSlot{0},
                              CompletedToken(), policy);
    if (second.IsOk()) {
        auto secondResult = std::move(second).Unwrap();
        EXPECT_FALSE(secondResult.reusedAllFromPool)
            << "Texture format is part of the canonical placed-resource desc; equal footprint is "
               "not sufficient for pool reuse";
    } else {
        EXPECT_NE(std::string(second.GetError().Message()).find("incompatible"), std::string::npos);
    }

    (void)pool->Destroy(*device, sink, CompletedToken());
}

TEST(Physicalization, OptimizedClearValueFlowsIntoPlacedTextureDesc) {
    MockDevice device;
    const duct::rhi::TextureOptimizedClearValue clearValue{
        .color = {0.125F, 0.25F, 0.5F, 1.0F},
    };
    auto built = BuildSingleTransientTexturePhysPlan(device, 64, 64,
                                                     duct::rhi::Format::B8G8R8A8_SRGB, clearValue);

    const auto* resource =
        duct::frame_graph::FindResourceRecord(built.compilePlan, built.transient);
    ASSERT_NE(resource, nullptr);
    ASSERT_TRUE(resource->optimizedClearValue.has_value());
    EXPECT_FLOAT_EQ(resource->optimizedClearValue->color.r, clearValue.color.r);
    EXPECT_FLOAT_EQ(resource->optimizedClearValue->color.g, clearValue.color.g);
    EXPECT_FLOAT_EQ(resource->optimizedClearValue->color.b, clearValue.color.b);
    EXPECT_FLOAT_EQ(resource->optimizedClearValue->color.a, clearValue.color.a);

    auto pool = MakePool(2);
    FakeLedgerSink sink;
    auto physicalized = Physicalize(built.compilePlan, built.physPlan, *pool, device, sink,
                                    FrameSlot{0}, CompletedToken(), PhysicalizePolicy{});
    ASSERT_TRUE(physicalized.IsOk()) << physicalized.GetError().Message();

    const auto& placedDescs = device.GetPlacedTextureDescs();
    ASSERT_EQ(placedDescs.size(), 1U);
    ASSERT_TRUE(placedDescs[0].texture.optimizedClearValue.has_value());
    EXPECT_FLOAT_EQ(placedDescs[0].texture.optimizedClearValue->color.r, clearValue.color.r);
    EXPECT_FLOAT_EQ(placedDescs[0].texture.optimizedClearValue->color.g, clearValue.color.g);
    EXPECT_FLOAT_EQ(placedDescs[0].texture.optimizedClearValue->color.b, clearValue.color.b);
    EXPECT_FLOAT_EQ(placedDescs[0].texture.optimizedClearValue->color.a, clearValue.color.a);

    (void)pool->Destroy(device, sink, CompletedToken());
}

TEST(Physicalization, SameTextureWithDifferentOptimizedClearDoesNotReusePoolEntry) {
    MockDevice device;
    device.SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto black = BuildSingleTransientTexturePhysPlan(
        device, 64, 64, duct::rhi::Format::B8G8R8A8_SRGB,
        duct::rhi::TextureOptimizedClearValue{.color = {0.0F, 0.0F, 0.0F, 1.0F}});
    auto blue = BuildSingleTransientTexturePhysPlan(
        device, 64, 64, duct::rhi::Format::B8G8R8A8_SRGB,
        duct::rhi::TextureOptimizedClearValue{.color = {0.0F, 0.0F, 1.0F, 1.0F}});

    auto first = Physicalize(black.compilePlan, black.physPlan, *pool, device, sink, FrameSlot{0},
                             CompletedToken(), PhysicalizePolicy{});
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    RetirePoolSlot(*pool, FrameSlot{0}, sink);

    auto second = Physicalize(blue.compilePlan, blue.physPlan, *pool, device, sink, FrameSlot{0},
                              CompletedToken(), PhysicalizePolicy{});
    ASSERT_TRUE(second.IsErr())
        << "Creation-time optimized clear metadata must be part of the transient pool reuse key";
    EXPECT_NE(std::string(second.GetError().Message()).find("incompatible"), std::string::npos);

    (void)pool->Destroy(device, sink, CompletedToken());
}

TEST(Physicalization, SameFootprintDifferentBufferUsageDoesNotReusePoolEntry) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto storage = BuildSingleTransientBufferPhysPlan(*device, duct::rhi::BufferUsage::Storage);
    auto vertex = BuildSingleTransientBufferPhysPlan(*device, duct::rhi::BufferUsage::Vertex);
    PhysicalizePolicy policy;
    auto first = Physicalize(storage.compilePlan, storage.physPlan, *pool, *device, sink,
                             FrameSlot{0}, CompletedToken(), policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    RetirePoolSlot(*pool, FrameSlot{0}, sink);

    auto second = Physicalize(vertex.compilePlan, vertex.physPlan, *pool, *device, sink,
                              FrameSlot{0}, CompletedToken(), policy);
    if (second.IsOk()) {
        auto secondResult = std::move(second).Unwrap();
        EXPECT_FALSE(secondResult.reusedAllFromPool)
            << "Buffer usage is part of the canonical placed-resource desc; equal footprint is "
               "not sufficient for pool reuse";
    } else {
        EXPECT_NE(std::string(second.GetError().Message()).find("incompatible"), std::string::npos);
    }

    (void)pool->Destroy(*device, sink, CompletedToken());
}

TEST(Physicalization, GroupMembersKeepExactPlacedRequirements) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto small = builder
                           .CreateTexture(duct::frame_graph::TextureDesc{
                               .width = 64,
                               .height = 64,
                               .usage = duct::rhi::TextureUsage::ColorAttachment,
                               .format = duct::rhi::Format::B8G8R8A8_SRGB,
                               .debugName = "small_alias_member",
                           })
                           .Unwrap();
    const auto large = builder
                           .CreateTexture(duct::frame_graph::TextureDesc{
                               .width = 128,
                               .height = 64,
                               .usage = duct::rhi::TextureUsage::ColorAttachment,
                               .format = duct::rhi::Format::B8G8R8A8_SRGB,
                               .debugName = "large_alias_member",
                           })
                           .Unwrap();
    ASSERT_TRUE(
        builder
            .BeginPass("write_small", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(small, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(
        builder
            .BeginPass("write_large", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(large, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto compilePlanResult = graph.GetCompilePlan();
    ASSERT_TRUE(compilePlanResult.IsOk()) << compilePlanResult.GetError().Message();
    const auto& compilePlan = compilePlanResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = true,
        .debugNamePrefix = "exact_requirements",
    };
    auto physPlanResult = duct::frame_graph::BuildPhysicalizationPlan(compilePlan, device, budget);
    ASSERT_TRUE(physPlanResult.IsOk()) << physPlanResult.GetError().Message();
    auto physPlan = std::move(physPlanResult).Unwrap();
    ASSERT_EQ(physPlan.blocks.size(), 1U);
    ASSERT_EQ(physPlan.blocks[0].members.size(), 2U);

    auto pool = MakePool(2);
    FakeLedgerSink sink;
    PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .debugNamePrefix = "exact_requirements",
    };
    auto result = Physicalize(compilePlan, physPlan, *pool, device, sink, FrameSlot{0},
                              CompletedToken(), policy);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    const auto& placedDescs = device.GetPlacedTextureDescs();
    ASSERT_EQ(placedDescs.size(), 2U);
    EXPECT_EQ(placedDescs[0].requiredAllocationSize, 64U * 64U * 4U);
    EXPECT_EQ(placedDescs[1].requiredAllocationSize, 128U * 64U * 4U);

    (void)pool->Destroy(device, sink, CompletedToken());
}

// ── Resize forces reallocation ─────────────────────────────────────────────

TEST(Physicalize, ResizeForcesReallocation) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built1 = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    ASSERT_FALSE(built1.physPlan.blocks.empty());

    PhysicalizePolicy policy;
    auto first = Physicalize(built1.compilePlan, built1.physPlan, *pool, *device, sink,
                             FrameSlot{0}, CompletedToken(), policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    (void)std::move(first).Unwrap();

    // Manually retire slot 0.
    duct::render::FrameLifecycleDesc lifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::ExplicitRenderThread,
        .ownerToken{1},
    };
    auto lifecycleCreate = duct::render::FrameLifecycle::Create(lifecycleDesc);
    ASSERT_TRUE(lifecycleCreate.IsOk());
    auto lifecycle = std::move(lifecycleCreate).Unwrap();
    ASSERT_TRUE(pool->SubscribeTo(lifecycle).IsOk());
    auto token = lifecycle.BeginFrame(MakeLifecycleBeginDesc());
    ASSERT_TRUE(token.IsOk());
    ASSERT_TRUE(lifecycle.AcquireOutputs(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(duct::render::FrameSerial{1}).IsOk());
    ASSERT_TRUE(pool->Submit(FrameSlot{0}, sink, CompletedToken()).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(duct::render::FrameSerial{1}).IsOk());

    // A second physicalize with a LARGER texture (256x256) should fail at Store because the
    // cached key is incompatible — the caller must ReleaseSlotResources first. This is the
    // documented pool contract: a topology/size change requires explicit eviction.
    auto built2 = BuildSingleTransientTexturePhysPlan(*device, 256, 256);
    auto second = Physicalize(built2.compilePlan, built2.physPlan, *pool, *device, sink,
                              FrameSlot{0}, CompletedToken(), policy);
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), duct::ErrorCode::InvalidData);

    // After ReleaseSlotResources the second physicalize succeeds with a new backing block.
    ASSERT_TRUE(pool->ReleaseSlotResources(FrameSlot{0}, *device, sink, CompletedToken()).IsOk());
    auto third = Physicalize(built2.compilePlan, built2.physPlan, *pool, *device, sink,
                             FrameSlot{0}, CompletedToken(), policy);
    ASSERT_TRUE(third.IsOk()) << third.GetError().Message();
    auto thirdPhysicalization = std::move(third).Unwrap();
    EXPECT_EQ(thirdPhysicalization.newlyAllocatedBackingBlocks, 1u);
    // Total AllocateBackingBlock calls: frame-1 fresh (1) + frame-2 retry after
    // ReleaseSlotResources (1) = 2. The mismatch path short-circuits before allocation thanks to
    // The incompatible retired slot was rejected before allocating backing.
    EXPECT_EQ(device->GetAllocateBackingBlockCount(), 2u);

    (void)pool->UnsubscribeFrom(lifecycle);
    (void)pool->Destroy(*device, sink, CompletedToken());
}

TEST(Physicalize, DynamicGraphPolicyDefersRetiredSlotReleaseUntilSafeBoundary) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto initial = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    auto first = Physicalize(initial.compilePlan, initial.physPlan, *pool, *device, sink,
                             FrameSlot{0}, CompletedToken(), PhysicalizePolicy{});
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    duct::render::FrameLifecycleDesc lifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::ExplicitRenderThread,
        .ownerToken{1},
    };
    auto lifecycleCreate = duct::render::FrameLifecycle::Create(lifecycleDesc);
    ASSERT_TRUE(lifecycleCreate.IsOk());
    auto lifecycle = std::move(lifecycleCreate).Unwrap();
    ASSERT_TRUE(pool->SubscribeTo(lifecycle).IsOk());
    auto token = lifecycle.BeginFrame(MakeLifecycleBeginDesc());
    ASSERT_TRUE(token.IsOk());
    ASSERT_TRUE(lifecycle.AcquireOutputs(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(duct::render::FrameSerial{1}).IsOk());
    ASSERT_TRUE(pool->Submit(FrameSlot{0}, sink, CompletedToken()).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(duct::render::FrameSerial{1}).IsOk());

    auto resized = BuildSingleTransientTexturePhysPlan(*device, 256, 256);
    PhysicalizePolicy replace{.reconcileCachedBlocks = true,
                              .deferRhiResourceRelease = true,
                              .growthBudgetBytes = resized.physPlan.blocks[0].capacity - 1,
                              .sampleRevision = 8};
    duct::frame_graph::TransientMemoryDiagnostics memory;
    auto denied = Physicalize(resized.compilePlan, resized.physPlan, *pool, *device, sink,
                              FrameSlot{0}, CompletedToken(), replace, &memory);
    ASSERT_TRUE(denied.IsErr());
    EXPECT_EQ(denied.GetError().Code(), duct::ErrorCode::OutOfGPUMemory);
    EXPECT_NE(denied.GetError().Message().find("transient growth budget exceeded"),
              std::string::npos);
    EXPECT_NE(denied.GetError().Message().find("sampleRevision=8"), std::string::npos);
    EXPECT_EQ(memory.reusedBackingBytes, 0u);
    EXPECT_EQ(memory.newBackingBytes, 0u);
    EXPECT_FALSE(pool->HasQueuedResources());
    EXPECT_EQ(device->GetAllocateBackingBlockCount(), 1u);
    replace.growthBudgetBytes = memory.requiredBackingBytes;
    auto second = Physicalize(resized.compilePlan, resized.physPlan, *pool, *device, sink,
                              FrameSlot{0}, CompletedToken(), replace);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(device->GetAllocateBackingBlockCount(), 2U);
    EXPECT_EQ(second.Unwrap().newlyAllocatedBackingBlocks, 1U);
    EXPECT_TRUE(pool->HasQueuedResources());
    EXPECT_EQ(device->CaptureResourceLeakReport().backingResources.size(), 2U);

    ASSERT_TRUE(pool->ReleaseQueuedResources(*device, sink, CompletedToken()).IsOk());
    EXPECT_FALSE(pool->HasQueuedResources());
    EXPECT_EQ(device->CaptureResourceLeakReport().backingResources.size(), 1U);

    ASSERT_TRUE(pool->AbortSlotResources(FrameSlot{0}, *device, sink, CompletedToken()).IsOk());
    EXPECT_TRUE(device->CaptureResourceLeakReport().backingResources.empty());
    ASSERT_TRUE(pool->UnsubscribeFrom(lifecycle).IsOk());
    pool->Destroy(*device, sink, CompletedToken());
}

// ── Failed physicalize leaves no leak ──────────────────────────────────────

TEST(Physicalize, FailedCreatePlacedTextureRollsBackWithoutLeak) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    device->SetFailNextCreatePlacedTexture(true);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    ASSERT_FALSE(built.physPlan.blocks.empty());

    PhysicalizePolicy policy;
    auto result = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                              CompletedToken(), policy);
    ASSERT_TRUE(result.IsErr());

    // A backing block was allocated and then rolled back. The pool slot must not be everAllocated
    // — the Store never happened, and rollback destroyed the orphan backing block + ledger state.
    auto state = pool->SlotState(FrameSlot{0});
    ASSERT_TRUE(state.IsOk());
    auto [inUse, everAllocated] = state.Unwrap();
    EXPECT_FALSE(inUse);
    EXPECT_FALSE(everAllocated);

    // The ledger should have zero outstanding tracks (we tracked nothing on this frame because
    // CreatePlacedTexture failed before the track step).
    EXPECT_EQ(sink.TrackCount(), 0u);

    (void)pool->Destroy(*device, sink, CompletedToken());
}

TEST(TransientResourcePool, ReusedGroupFailureDoesNotDestroyCachedResources) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto cached = builder
                            .CreateTexture(duct::frame_graph::TextureDesc{
                                .width = 64,
                                .height = 64,
                                .usage = duct::rhi::TextureUsage::ColorAttachment,
                                .format = duct::rhi::Format::B8G8R8A8_SRGB,
                                .debugName = "cached_group",
                            })
                            .Unwrap();
    const auto later = builder
                           .CreateTexture(duct::frame_graph::TextureDesc{
                               .width = 32,
                               .height = 32,
                               .usage = duct::rhi::TextureUsage::ColorAttachment,
                               .format = duct::rhi::Format::B8G8R8A8_SRGB,
                               .debugName = "later_group",
                           })
                           .Unwrap();
    ASSERT_TRUE(
        builder
            .BeginPass("write_cached", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(cached, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(
        builder
            .BeginPass("write_later", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(later, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto compilePlanResult = graph.GetCompilePlan();
    ASSERT_TRUE(compilePlanResult.IsOk()) << compilePlanResult.GetError().Message();
    const auto& compilePlan = compilePlanResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = false,
        .debugNamePrefix = "reused_failure",
    };
    auto fullPlanResult = duct::frame_graph::BuildPhysicalizationPlan(compilePlan, device, budget);
    ASSERT_TRUE(fullPlanResult.IsOk()) << fullPlanResult.GetError().Message();
    auto fullPlan = std::move(fullPlanResult).Unwrap();
    ASSERT_GE(fullPlan.blocks.size(), 2U);

    PhysicalizationPlan cachedOnly;
    cachedOnly.policy = fullPlan.policy;
    cachedOnly.policyReason = fullPlan.policyReason;
    cachedOnly.blocks.push_back(fullPlan.blocks[0]);
    cachedOnly.blocks[0].memberIndices = {{.placement = 0, .requirement = 0}};
    for (const auto& alloc : fullPlan.placements) {
        if (alloc.blockIndex == fullPlan.blocks[0].blockIndex) {
            cachedOnly.placements.push_back(alloc);
        }
    }
    for (const auto& requirement : fullPlan.placedResourceRequirements) {
        if (requirement.resource == fullPlan.blocks[0].members[0]) {
            cachedOnly.placedResourceRequirements.push_back(requirement);
        }
    }
    ASSERT_EQ(cachedOnly.blocks[0].members[0], cached);
    ASSERT_EQ(cachedOnly.placements.size(), 1U);
    ASSERT_EQ(cachedOnly.placedResourceRequirements.size(), 1U);

    auto pool = MakePool(2);
    FakeLedgerSink sink;
    PhysicalizePolicy policy{
        .enablePhysicalAliasing = false,
        .debugNamePrefix = "reused_failure",
    };

    auto first = Physicalize(compilePlan, cachedOnly, *pool, device, sink, FrameSlot{0},
                             CompletedToken(), policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto firstResult = std::move(first).Unwrap();
    const auto cachedHandle = firstResult.physicalization.textureHandles.at(cached);
    ASSERT_TRUE(cachedHandle.IsValid());

    RetirePoolSlot(*pool, FrameSlot{0}, sink);

    device.SetFailCreatePlacedTextureOnCall(2);
    auto second = Physicalize(compilePlan, fullPlan, *pool, device, sink, FrameSlot{0},
                              CompletedToken(), policy);
    ASSERT_TRUE(second.IsErr());
    EXPECT_FALSE(device.GetTextureDestroyed(cachedHandle.index))
        << "Rollback after a pool hit may release fresh ledger records, but must not destroy "
           "cached RHI resources owned by the pool";

    (void)pool->Destroy(device, sink, CompletedToken());
}

TEST(TransientResourcePool, ReusedLedgerHandlesAreReleasedOnSubmitRetire) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);
    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    PhysicalizePolicy policy;

    auto first = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                             CompletedToken(), policy);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_EQ(sink.TrackCount(), 1U);

    RetirePoolSlot(*pool, FrameSlot{0}, sink);

    auto second = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink, FrameSlot{0},
                              CompletedToken(), policy);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_TRUE(second.Unwrap().reusedAllFromPool);
    ASSERT_EQ(sink.TrackCount(), 2U);

    RetirePoolSlot(*pool, FrameSlot{0}, sink);
    auto release = pool->ReleaseSlotResources(FrameSlot{0}, *device, sink, CompletedToken());
    ASSERT_TRUE(release.IsOk()) << release.GetError().Message();
    EXPECT_EQ(sink.ReleaseCount(), sink.TrackCount())
        << "Every pool-hit re-track handle needs a pool owner and must be released on "
           "submit/retire/release";
    EXPECT_TRUE(sink.AllReleased());

    (void)pool->Destroy(*device, sink, CompletedToken());
}

// ── Empty physicalization: transient resource access fails ────────────────

TEST(EmptyPhysicalization, TransientTextureAccessFailsWithRequiresPhysicalHandle) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto transient = builder
                               .CreateTexture(duct::frame_graph::TextureDesc{
                                   .width = 64,
                                   .height = 64,
                                   .usage = duct::rhi::TextureUsage::ColorAttachment,
                                   .format = duct::rhi::Format::B8G8R8A8_SRGB,
                                   .debugName = "transient_color",
                               })
                               .Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_transparent", duct::frame_graph::PassType::Graphics,
                               [transient](duct::frame_graph::ExecuteContext& ctx) {
                                   auto resolved = ctx.ResolveTexture(
                                       transient, duct::frame_graph::FrameAccessIntent::Write);
                                   EXPECT_TRUE(resolved.IsErr());
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(transient, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    auto compile = graph.Compile();
    ASSERT_TRUE(compile.IsOk()) << compile.GetError().Message();

    MockDevice device;
    MockCommandList cmdList;
    auto execute = graph.Execute(device, cmdList, duct::frame_graph::Physicalization{});
    // Empty physicalization: the transient color attachment has no backing handle. Execute
    // attempts to emit the attachment's transition barrier, which requires a physical handle,
    // and must fail explicitly per the Physicalization contract.
    ASSERT_TRUE(execute.IsErr());
    EXPECT_EQ(execute.GetError().Code(), duct::ErrorCode::InvalidData);
}

// ── Aliasing barrier emission in Execute ───────────────────────────────────

// Two non-overlapping transient color-attachment textures with LoadOp::Clear can share an alias
// group. After Physicalize, Execute must emit a real ResourceBarrierKind::Aliasing barrier
// before the after-resource's first use — not just record a hazard in the plan.
TEST(PhysicalizeAliasingBarrier, ExecuteEmitsAliasingBarrierBeforeAfterResourceFirstUse) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder
                           .CreateTexture(duct::frame_graph::TextureDesc{
                               .width = 128,
                               .height = 128,
                               .usage = duct::rhi::TextureUsage::ColorAttachment,
                               .format = duct::rhi::Format::B8G8R8A8_SRGB,
                               .debugName = "alias_first",
                           })
                           .Unwrap();
    const auto second = builder
                            .CreateTexture(duct::frame_graph::TextureDesc{
                                .width = 128,
                                .height = 128,
                                .usage = duct::rhi::TextureUsage::ColorAttachment,
                                .format = duct::rhi::Format::B8G8R8A8_SRGB,
                                .debugName = "alias_second",
                            })
                            .Unwrap();
    ASSERT_TRUE(
        builder
            .BeginPass("write_first", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(
        builder
            .BeginPass("write_second", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
                       {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    auto compile = graph.Compile();
    ASSERT_TRUE(compile.IsOk()) << compile.GetError().Message();
    auto compilePlanResult = graph.GetCompilePlan();
    ASSERT_TRUE(compilePlanResult.IsOk()) << compilePlanResult.GetError().Message();
    auto& compilePlan = compilePlanResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = true,
        .debugNamePrefix = "alias_barrier_test",
    };
    auto physPlanResult = duct::frame_graph::BuildPhysicalizationPlan(compilePlan, device, budget);
    ASSERT_TRUE(physPlanResult.IsOk()) << physPlanResult.GetError().Message();
    auto& physPlan = physPlanResult.Unwrap();

    // Verify the plan actually formed a shared alias group.
    ASSERT_EQ(physPlan.blocks.size(), 1U);
    ASSERT_EQ(physPlan.blocks[0].members.size(), 2U);

    auto pool = MakePool(2);
    FakeLedgerSink sink;
    duct::render_transient_runtime::PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .debugNamePrefix = "alias_barrier_test",
    };
    auto physicalizeResult = duct::render_transient_runtime::Physicalize(
        compilePlan, physPlan, *pool, device, sink, FrameSlot{0}, CompletedToken(), policy);
    ASSERT_TRUE(physicalizeResult.IsOk()) << physicalizeResult.GetError().Message();
    auto& physicalization = physicalizeResult.Unwrap().physicalization;

    // The physicalization must have produced at least one alias barrier.
    ASSERT_FALSE(physicalization.aliasBarriers.empty());

    // Each barrier pairs two placed members of the group: both refs are real placed Texture
    // handles (never the fresh-slot None shape), the range covers the merged backing block, and
    // emission is scheduled at the after-resource's first-use pass.
    ASSERT_EQ(physicalization.aliasBarriers.size(), 1U);
    const auto& alias = physicalization.aliasBarriers[0];
    EXPECT_TRUE(alias.before.IsValid());
    EXPECT_TRUE(alias.after.IsValid());
    EXPECT_EQ(alias.before.kind, duct::rhi::AliasedResourceKind::Texture);
    EXPECT_EQ(alias.after.kind, duct::rhi::AliasedResourceKind::Texture);
    EXPECT_EQ(alias.before.texture, physicalization.textureHandles.at(first));
    EXPECT_EQ(alias.after.texture, physicalization.textureHandles.at(second));
    EXPECT_EQ(alias.offset, 0U);
    EXPECT_EQ(alias.size, physPlan.handoffs[0].overlapSize);
    EXPECT_EQ(alias.aliasGroupIndex, physPlan.blocks[0].blockIndex);
    EXPECT_NE(alias.afterPassIndex, duct::frame_graph::kInvalidPassIndex);

    // Execute the graph with the physicalization. The MockCommandList records every barrier.
    MockCommandList cmdList;
    auto execute = graph.Execute(device, cmdList, physicalization);
    ASSERT_TRUE(execute.IsOk()) << execute.GetError().Message();

    // At least one recorded barrier must be an Aliasing barrier.
    bool foundAliasingBarrier = false;
    for (const auto& barrier : cmdList.recordedBarriers) {
        if (barrier.kind == duct::rhi::ResourceBarrierKind::Aliasing) {
            foundAliasingBarrier = true;
            break;
        }
    }
    EXPECT_TRUE(foundAliasingBarrier)
        << "Execute must emit a real Aliasing barrier before the after-resource's first use";

    (void)pool->Destroy(device, sink, CompletedToken());
}

TEST(FrameGraphPhysicalize, PacksTwoConcurrentHalvesBetweenFullBlockOwners) {
    namespace fg = duct::frame_graph;
    namespace rhi = duct::rhi;
    constexpr std::uint64_t MiB = 1024ULL * 1024;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto create = [&](std::uint32_t width, const char* name) {
        return builder
            .CreateTexture(
                {.width = width,
                 .height = 4096,
                 .usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled,
                 .format = rhi::Format::R8G8B8A8_UNorm,
                 .debugName = name})
            .Unwrap();
    };
    const auto first = create(6144, "whole first");
    const auto left = create(3072, "left");
    const auto right = create(3072, "right");
    const auto last = create(6144, "whole last");
    const auto pass = [&](const char* name, fg::ResourceHandle color,
                          fg::ResourceHandle read = fg::kInvalidResourceHandle) {
        ASSERT_TRUE(builder
                        .BeginPass(name, fg::PassType::Graphics,
                                   [](fg::ExecuteContext&) { return duct::Result<void>::Ok(); },
                                   {.hasSideEffects = true})
                        .IsOk());
        if (read != fg::kInvalidResourceHandle)
            ASSERT_TRUE(builder
                            .Read(read, rhi::ResourceState::ShaderRead,
                                  fg::FrameAccessStage::FragmentShader,
                                  fg::FrameQueueIntent::Graphics)
                            .IsOk());
        ASSERT_TRUE(
            builder.SetColorAttachment(color, rhi::LoadOp::Clear, rhi::StoreOp::Store).IsOk());
    };
    ASSERT_NO_FATAL_FAILURE(pass("first", first));
    ASSERT_NO_FATAL_FAILURE(pass("split left", left));
    ASSERT_NO_FATAL_FAILURE(pass("split right", right, left));
    ASSERT_NO_FATAL_FAILURE(pass("last", last));
    ASSERT_TRUE(graph.Compile().IsOk());
    const auto& compile = graph.GetCompilePlan().Unwrap().get();
    MockDevice device;
    fg::PhysicalizationLayoutCache cache;
    fg::TransientMemoryDiagnostics stats;
    auto planned = cache.Resolve(compile, device, 1, stats);
    ASSERT_TRUE(planned.IsOk()) << planned.GetError().Message();
    EXPECT_EQ(stats.planRebuildCount, 1U);
    const auto& plan = planned.Unwrap().get();
    EXPECT_EQ(plan.zeroOffsetReferenceBytes, 144 * MiB);
    EXPECT_EQ(plan.backingBytes, 96 * MiB);
    EXPECT_EQ(plan.occupiedBytes, 96 * MiB);
    ASSERT_EQ(plan.blocks.size(), 1U);
    ASSERT_EQ(plan.placements.size(), 4U);
    EXPECT_EQ(plan.placements[1].offset, 0U);
    EXPECT_EQ(plan.placements[2].offset, 48 * MiB);
    ASSERT_EQ(plan.handoffs.size(), 4U);
    std::vector<fg::ResourceHandle> lastPredecessors;
    for (const auto& handoff : plan.handoffs) {
        if (handoff.afterResource == last) {
            EXPECT_EQ(handoff.overlapSize, 48 * MiB);
            EXPECT_EQ(handoff.activationPass, 3U);
            lastPredecessors.insert(lastPredecessors.end(), handoff.beforeResources.begin(),
                                    handoff.beforeResources.end());
        }
    }
    EXPECT_EQ(lastPredecessors, (std::vector{left, right}));

    auto pool = MakePool(1);
    FakeLedgerSink sink;
    const PhysicalizePolicy policy{.enablePhysicalAliasing = true};
    auto fresh = Physicalize(compile, plan, *pool, device, sink, FrameSlot{0}, CompletedToken(),
                             policy, &stats);
    ASSERT_TRUE(fresh.IsOk()) << fresh.GetError().Message();
    EXPECT_EQ(fresh.Unwrap().physicalization.aliasBarriers.size(), 4U);
    ASSERT_GT(compile.barriers.size(), 1U);
    EXPECT_EQ(stats.finalStateBarrierVisits, compile.barriers.size());
    EXPECT_EQ(stats.logicalRequirementBytes, 288 * MiB);
    EXPECT_EQ(stats.plannedBlockBytes, 96 * MiB);
    EXPECT_EQ(stats.occupiedUnionBytes, 96 * MiB);
    EXPECT_EQ(stats.TimeReusedBytes(), 192 * MiB);
    EXPECT_EQ(stats.BlockHoleBytes(), 0U);
    EXPECT_DOUBLE_EQ(*stats.NetOccupancyRatio(), 1.0 / 3.0);
    EXPECT_DOUBLE_EQ(*stats.NetSavingsRatio(), 2.0 / 3.0);
    EXPECT_EQ(stats.freshBlockBytes, 96 * MiB);
    RetirePoolSlot(*pool, FrameSlot{0}, sink);
    stats = {};
    auto cached = cache.Resolve(compile, device, 1, stats);
    ASSERT_TRUE(cached.IsOk());
    EXPECT_EQ(stats.planCacheHitCount, 1U);
    EXPECT_EQ(stats.planRebuildCount, 0U);
    EXPECT_EQ(stats.nativeRequirementQueryCount, 0U);
    EXPECT_EQ(&cached.Unwrap().get(), &plan);
    auto reused = Physicalize(compile, cached.Unwrap().get(), *pool, device, sink, FrameSlot{0},
                              CompletedToken(), policy, &stats);
    ASSERT_TRUE(reused.IsOk()) << reused.GetError().Message();
    EXPECT_TRUE(reused.Unwrap().reusedAllFromPool);
    EXPECT_EQ(reused.Unwrap().newlyCreatedPlacedResources, 0U);
    EXPECT_EQ(stats.finalStateBarrierVisits, compile.barriers.size());
    EXPECT_EQ(stats.freshBlockBytes, 0U);
    EXPECT_EQ(stats.reusedBlockBytes, 96 * MiB);
    EXPECT_EQ(stats.aliasHandoffCount, 5U);
    const auto& bound = reused.Unwrap().physicalization;
    EXPECT_EQ(bound.textureHandles, fresh.Unwrap().physicalization.textureHandles);
    ASSERT_EQ(bound.aliasBarriers.size(), 5U);
    const auto wrap = std::ranges::find_if(
        bound.aliasBarriers, [](const auto& barrier) { return barrier.afterPassIndex == 0; });
    ASSERT_NE(wrap, bound.aliasBarriers.end());
    EXPECT_EQ(wrap->before.texture, bound.textureHandles.at(last));
    EXPECT_EQ(wrap->after.texture, bound.textureHandles.at(first));
    EXPECT_EQ(wrap->size, 96 * MiB);
    pool->Destroy(device, sink, CompletedToken());
    EXPECT_TRUE(sink.AllReleased());
}

TEST(FrameGraphPhysicalize, BuildScratchUsesPlacedDeviceAddressableBuffer) {
    namespace fg = duct::frame_graph;
    namespace rhi = duct::rhi;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto companion =
        builder.CreateBuffer({.sizeBytes = 8192, .usage = rhi::BufferUsage::Storage});
    ASSERT_TRUE(companion.IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("Keep prefix live", fg::PassType::Compute,
                               [](fg::ExecuteContext&) { return duct::Result<void>::Ok(); },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(companion.Unwrap(), rhi::ResourceState::ShaderWrite,
                           fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                    .IsOk());
    const auto result = builder.ImportAccelerationStructure("AS", {1, 1}, {.sizeBytes = 8192});
    const auto workspace = std::make_shared<const fg::ScratchWorkspace>(50ULL * 1024 * 1024);
    const auto scratch = builder.CreateScratchBuffer({.sizeBytes = 4096, .workspace = workspace});
    ASSERT_TRUE(result.IsOk());
    ASSERT_TRUE(scratch.IsOk());
    for (const auto* name : {"First build", "Next build"}) {
        ASSERT_TRUE(builder
                        .BeginPass(name, fg::PassType::Compute,
                                   [handle = scratch.Unwrap()](fg::ExecuteContext& ctx) {
                                       return ctx
                                           .ResolveBuffer(handle, fg::FrameAccessIntent::Write)
                                           .Map([](rhi::BufferHandle) {});
                                   },
                                   {.hasSideEffects = true})
                        .IsOk());
        ASSERT_TRUE(builder.BuildAccelerationStructure(result.Unwrap(), scratch.Unwrap()).IsOk());
    }
    ASSERT_TRUE(graph.Compile().IsOk());
    EXPECT_TRUE(graph.RequiresTransientPhysicalization().Unwrap());
    const auto& compile = graph.GetCompilePlan().Unwrap().get();
    MockDevice device;
    device.SetBufferDeviceAddressSupport(true);
    auto limits = device.GetFeatureProfile().limits;
    limits.placedBufferAlignment = 4096;
    limits.backingBlockAlignment = 65536;
    device.SetDeviceLimits(limits);
    auto planned = fg::BuildPhysicalizationPlan(compile, device, {});
    ASSERT_TRUE(planned.IsOk()) << planned.GetError().Message();
    ASSERT_EQ(planned.Unwrap().blocks.size(), 1U);
    EXPECT_FALSE(planned.Unwrap().blocks.front().sharedScratchWorkspace);
    EXPECT_EQ(planned.Unwrap().backingBytes, 65536U);
    const auto placement = std::ranges::find(planned.Unwrap().placements, scratch.Unwrap(),
                                             &fg::TransientPlacement::resource);
    ASSERT_NE(placement, planned.Unwrap().placements.end());
    EXPECT_EQ(placement->offset, 8192U);
    const auto requirement =
        std::ranges::find(planned.Unwrap().placedResourceRequirements, scratch.Unwrap(),
                          &fg::PlacedResourceRequirement::resource);
    ASSERT_NE(requirement, planned.Unwrap().placedResourceRequirements.end());
    const auto usage = requirement->bufferDesc.usage;
    EXPECT_TRUE(rhi::HasAnyFlag(usage, rhi::BufferUsage::AccelerationStructureScratch));
    EXPECT_TRUE(rhi::HasAnyFlag(usage, rhi::BufferUsage::DeviceAddressable));

    auto pool = MakePool(1);
    FakeLedgerSink sink;
    const auto bound = Physicalize(compile, planned.Unwrap(), *pool, device, sink, FrameSlot{0},
                                   CompletedToken(), PhysicalizePolicy{});
    ASSERT_TRUE(bound.IsOk()) << bound.GetError().Message();
    const auto handle = bound.Unwrap().physicalization.bufferHandles.at(scratch.Unwrap());
    MockCommandList list;
    ASSERT_TRUE(graph.Execute(device, list, bound.Unwrap().physicalization).IsOk());
    EXPECT_EQ(std::ranges::count_if(
                  list.recordedBarriers,
                  [handle](const rhi::ResourceBarrierDesc& barrier) {
                      return barrier.buffer == handle &&
                             barrier.before == rhi::ResourceState::AccelerationStructureScratch &&
                             barrier.after == rhi::ResourceState::AccelerationStructureScratch;
                  }),
              1);
    pool->Destroy(device, sink, CompletedToken());
    EXPECT_TRUE(sink.AllReleased());
}

TEST(FrameGraphPhysicalize, BakeWorkspaceFollowsRetiredBuildsAcrossSlotsAndReleasesOnCancel) {
    namespace fg = duct::frame_graph;
    namespace rhi = duct::rhi;
    constexpr std::uint64_t workspaceBytes = 50ULL * 1024 * 1024;
    auto workspace = std::make_shared<const fg::ScratchWorkspace>(workspaceBytes);
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto accel = builder.ImportAccelerationStructure("result", {1, 1}, {.sizeBytes = 8192});
    const auto scratch = builder.CreateScratchBuffer({.sizeBytes = 4096, .workspace = workspace});
    ASSERT_TRUE(builder
                    .BeginPass("Build", fg::PassType::Compute,
                               [](auto&) { return duct::Result<void>::Ok(); },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder.BuildAccelerationStructure(accel.Unwrap(), scratch.Unwrap()).IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    const auto& compile = graph.GetCompilePlan().Unwrap().get();
    MockDevice device;
    device.SetBufferDeviceAddressSupport(true);
    const auto plan = fg::BuildPhysicalizationPlan(compile, device, {});
    ASSERT_TRUE(plan.IsOk()) << duct::FormatError(plan.GetError());
    ASSERT_EQ(plan.Unwrap().backingBytes, workspaceBytes);
    auto pool = MakePool(2);
    FakeLedgerSink sink;
    auto policy = PhysicalizePolicy{.growthBudgetBytes = workspaceBytes, .sampleRevision = 1};
    fg::TransientMemoryDiagnostics stats;
    const auto complete = device.GraphicsRetirementToken({1}, 1);
    const auto prepare = [&](FrameSlot slot) {
        return Physicalize(compile, plan.Unwrap(), *pool, device, sink, slot, complete, policy,
                           &stats);
    };
    const auto first = prepare(FrameSlot{0});
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());
    const auto handle = first.Unwrap().physicalization.bufferHandles.at(scratch.Unwrap());
    EXPECT_EQ(stats.scratchRequestedBytes, 4096U);
    EXPECT_EQ(stats.scratchPeakPhysicalGrowthBytes, workspaceBytes);
    const auto build = device.GraphicsRetirementToken({2}, 1);
    ASSERT_TRUE(pool->Submit(FrameSlot{0}, sink, build).IsOk());
    EXPECT_FALSE(pool->SlotState(FrameSlot{0}).Unwrap().second);
    policy.growthBudgetBytes = 0;
    EXPECT_TRUE(prepare(FrameSlot{1}).IsErr());
    device.MarkCompletedGpuProgressForTest({2});
    const auto next = prepare(FrameSlot{1});
    ASSERT_TRUE(next.IsOk()) << duct::FormatError(next.GetError());
    EXPECT_EQ(next.Unwrap().physicalization.bufferHandles.at(scratch.Unwrap()), handle);
    EXPECT_EQ(stats.freshBlockBytes, 0U);
    EXPECT_EQ(stats.scratchPeakPhysicalGrowthBytes, 0U);
    EXPECT_EQ(device.GetAllocateBackingBlockCount(), 1U);
    ASSERT_TRUE(pool->AbortSlotResources(FrameSlot{1}, device, sink, build).IsOk());
    EXPECT_FALSE(device.IsBufferReleased(handle));
    workspace.reset();
    device.SetFailNextCompletedToken(true);
    ASSERT_TRUE(pool->ReleaseExpiredScratchWorkspace(device, sink).IsOk());
    EXPECT_TRUE(device.IsBufferReleased(handle));
    EXPECT_TRUE(device.CaptureResourceLeakReport().backingResources.empty());
    EXPECT_TRUE(sink.AllReleased());
}

TEST(FrameGraphPhysicalize, DeviceLossDoesNotRecycleSubmittedBakeWorkspace) {
    namespace fg = duct::frame_graph;
    MockDevice device;
    device.SetBufferDeviceAddressSupport(true);
    auto pool = MakePool(2);
    FakeLedgerSink sink;
    auto lease = std::make_shared<const fg::ScratchWorkspace>(4096U);
    fg::Graph graph;
    auto& b = graph.GetBuilder();
    const auto result = b.ImportAccelerationStructure("result", {1, 1}, {.sizeBytes = 8192});
    const auto scratch = b.CreateScratchBuffer({.sizeBytes = 4096, .workspace = lease});
    ASSERT_TRUE(result.IsOk());
    ASSERT_TRUE(scratch.IsOk());
    ASSERT_TRUE(b.BeginPass("AS build", fg::PassType::Compute,
                            [](auto&) { return duct::Result<void>::Ok(); },
                            {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(b.BuildAccelerationStructure(result.Unwrap(), scratch.Unwrap()).IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    const auto& compile = graph.GetCompilePlan().Unwrap().get();
    const auto plan = fg::BuildPhysicalizationPlan(compile, device, {});
    ASSERT_TRUE(plan.IsOk());
    const auto pending = Physicalize(compile, plan.Unwrap(), *pool, device, sink, FrameSlot{0},
                                     CompletedToken(), {});
    ASSERT_TRUE(pending.IsOk());
    const auto buffer = pending.Unwrap().physicalization.bufferHandles.at(scratch.Unwrap());
    ASSERT_TRUE(pool->Submit(FrameSlot{0}, sink, device.GraphicsRetirementToken({2}, 1)).IsOk());
    device.NotifyDeviceLost();
    const auto reused = Physicalize(compile, plan.Unwrap(), *pool, device, sink, FrameSlot{1},
                                    CompletedToken(), {});
    ASSERT_TRUE(reused.IsErr());
    EXPECT_EQ(reused.GetError().Code(), duct::ErrorCode::DeviceLost);
    lease.reset();
    ASSERT_TRUE(pool->ReleaseExpiredScratchWorkspace(device, sink).IsOk());
    EXPECT_FALSE(device.IsBufferReleased(buffer));
    pool.reset(); // The dead device generation owns native teardown, not CPU retirement.
    EXPECT_TRUE(sink.AllReleased());
}

TEST(FrameGraphPhysicalize, FullOverwriteProofControlsAliasingAndInvalidatesLayout) {
    namespace fg = duct::frame_graph;
    namespace rhi = duct::rhi;
    const auto compile = [](bool fullOverwrite, std::uint32_t side, const char* name) {
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        for (unsigned i = 0; i < 2; ++i) {
            const auto target = builder.CreateTexture({.width = side,
                                                       .height = side,
                                                       .usage = rhi::TextureUsage::Storage,
                                                       .format = rhi::Format::R8G8B8A8_UNorm,
                                                       .debugName = name});
            EXPECT_TRUE(target.IsOk());
            EXPECT_TRUE(builder
                            .BeginPass(std::string(name) + std::to_string(i), fg::PassType::Compute,
                                       [](auto&) { return duct::Result<void>::Ok(); },
                                       {.hasSideEffects = true})
                            .IsOk());
            EXPECT_TRUE(builder
                            .Write(target.Unwrap(), rhi::ResourceState::ShaderWrite,
                                   fg::FrameAccessStage::ComputeShader,
                                   fg::FrameQueueIntent::Graphics, fullOverwrite)
                            .IsOk());
        }
        EXPECT_TRUE(graph.Compile().IsOk());
        return fg::CompilePlan(graph.GetCompilePlan().Unwrap().get());
    };
    MockDevice device;
    device.SetBackend(rhi::Backend::Vulkan);
    fg::PhysicalizationLayoutCache cache;
    const auto ordinary = compile(false, 512, "plain write");
    fg::TransientMemoryDiagnostics cold{};
    const auto initial = cache.Resolve(ordinary, device, 1, cold);
    ASSERT_TRUE(initial.IsOk());
    EXPECT_TRUE(initial.Unwrap().get().handoffs.empty());
    EXPECT_EQ(cold.planRebuildCount, 1U);
    EXPECT_EQ(cold.nativeRequirementQueryCount, 2U);

    const auto proof = compile(true, 512, "full overwrite");
    fg::TransientMemoryDiagnostics changed{};
    const auto packed = cache.Resolve(proof, device, 1, changed);
    ASSERT_TRUE(packed.IsOk());
    ASSERT_EQ(packed.Unwrap().get().handoffs.size(), 1U);
    EXPECT_EQ(changed.planRebuildCount, 1U);
    EXPECT_EQ(changed.nativeRequirementQueryCount, 2U);

    const auto renamed = compile(true, 512, "renamed");
    fg::TransientMemoryDiagnostics hot{};
    ASSERT_TRUE(cache.Resolve(renamed, device, 1, hot).IsOk());
    EXPECT_EQ(hot.planCacheHitCount, 1U);
    EXPECT_EQ(hot.planRebuildCount, 0U);
    EXPECT_EQ(hot.nativeRequirementQueryCount, 0U);

    const auto larger = compile(true, 640, "larger");
    fg::TransientMemoryDiagnostics resized{};
    ASSERT_TRUE(cache.Resolve(larger, device, 1, resized).IsOk());
    EXPECT_EQ(resized.planRebuildCount, 1U);
    EXPECT_EQ(resized.nativeRequirementQueryCount, 2U);
    const auto tiny = compile(true, 64, "small packed images");
    fg::TransientMemoryDiagnostics small{};
    const auto smallLayout = cache.Resolve(tiny, device, 1, small);
    ASSERT_TRUE(smallLayout.IsOk());
    EXPECT_TRUE(smallLayout.Unwrap().get().handoffs.empty());
    ASSERT_EQ(smallLayout.Unwrap().get().blocks.size(), 1U);
    EXPECT_NE(smallLayout.Unwrap().get().placements[0].offset,
              smallLayout.Unwrap().get().placements[1].offset);

    fg::TransientMemoryDiagnostics recreated{};
    ASSERT_TRUE(cache.Resolve(larger, device, 2, recreated).IsOk());
    EXPECT_EQ(recreated.planRebuildCount, 1U);
}

TEST(Physicalize, RetiredResizeRebindsOnlyChangedChildrenWithZeroGrowth) {
    MockDevice device;
    auto pool = MakePool(1);
    FakeLedgerSink sink;
    namespace fg = duct::frame_graph;
    namespace rhi = duct::rhi;
    const auto build = [&](unsigned width, unsigned height) {
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        const auto target = builder.CreateTexture({.width = width,
                                                   .height = height,
                                                   .usage = rhi::TextureUsage::ColorAttachment,
                                                   .format = rhi::Format::R8G8B8A8_UNorm});
        const auto fixed = builder.CreateBuffer({.sizeBytes = 4096,
                                                 .usage = rhi::BufferUsage::Storage,
                                                 .memoryUsage = rhi::MemoryUsage::GpuOnly});
        EXPECT_TRUE(target.IsOk());
        EXPECT_TRUE(fixed.IsOk());
        EXPECT_TRUE(builder
                        .BeginPass("render", fg::PassType::Graphics,
                                   [](auto&) { return duct::Result<void>::Ok(); },
                                   {.hasSideEffects = true})
                        .IsOk());
        EXPECT_TRUE(
            builder.SetColorAttachment(target.Unwrap(), rhi::LoadOp::Clear, rhi::StoreOp::Store)
                .IsOk());
        EXPECT_TRUE(builder
                        .Write(fixed.Unwrap(), rhi::ResourceState::ShaderWrite,
                               fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                        .IsOk());
        EXPECT_TRUE(graph.Compile().IsOk());
        const auto& compiled = graph.GetCompilePlan().Unwrap().get();
        auto planned = fg::BuildPhysicalizationPlan(compiled, device, {.enableAliasing = false});
        EXPECT_TRUE(planned.IsOk());
        return BuiltGraph{compiled, std::move(planned).Unwrap(), target.Unwrap()};
    };
    const auto initial = build(256, 256);
    const auto resized = build(224, 192);
    constexpr FrameSlot kSlot{0};
    const PhysicalizePolicy policy{.enablePhysicalAliasing = true,
                                   .reconcileCachedBlocks = true,
                                   .deferRhiResourceRelease = true};
    const auto before = Physicalize(initial.compilePlan, initial.physPlan, *pool, device, sink,
                                    kSlot, CompletedToken(), policy);
    ASSERT_TRUE(before.IsOk()) << duct::FormatError(before.GetError());
    const auto& bound = before.Unwrap().physicalization;
    const auto oldTexture = bound.textureHandles.at(initial.transient);
    const auto fixed = bound.bufferHandles.begin()->second;
    RetirePoolSlot(*pool, kSlot, sink);

    auto flatBudget = policy;
    flatBudget.growthBudgetBytes = 0;
    device.SetFailNextCreatePlacedTexture(true);
    const auto failed = Physicalize(resized.compilePlan, resized.physPlan, *pool, device, sink,
                                    kSlot, CompletedToken(), flatBudget);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_FALSE(device.IsTextureReleased(oldTexture));
    EXPECT_FALSE(device.IsBufferReleased(fixed));
    EXPECT_EQ(device.GetAllocateBackingBlockCount(), 2U);

    duct::frame_graph::TransientMemoryDiagnostics stats;
    const auto after = Physicalize(resized.compilePlan, resized.physPlan, *pool, device, sink,
                                   kSlot, CompletedToken(), flatBudget, &stats);
    ASSERT_TRUE(after.IsOk()) << duct::FormatError(after.GetError());
    EXPECT_EQ(after.Unwrap().newlyAllocatedBackingBlocks, 0U);
    EXPECT_EQ(after.Unwrap().newlyCreatedPlacedResources, 1U);
    EXPECT_EQ(stats.freshBlockBytes, 0U);
    EXPECT_GT(stats.reusedBlockBytes, stats.plannedBlockBytes);
    EXPECT_NE(after.Unwrap().physicalization.textureHandles.at(resized.transient), oldTexture);
    EXPECT_EQ(after.Unwrap().physicalization.bufferHandles.begin()->second, fixed);
    ASSERT_TRUE(pool->ReleaseQueuedResources(device, sink, CompletedToken()).IsOk());
    EXPECT_TRUE(device.IsTextureReleased(oldTexture));
    EXPECT_FALSE(device.IsBufferReleased(fixed));
    pool->Destroy(device, sink, CompletedToken());
    EXPECT_TRUE(sink.AllReleased());
}
