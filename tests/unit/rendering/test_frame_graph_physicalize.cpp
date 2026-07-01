// Unit tests for RF-11.2C Batch 3: transient resource pool, physicalize step, alias barrier
// emission in FrameGraph::Execute. These tests exercise the pool/physicalize/ledger-sink
// surface in isolation against the mock RHI device, without a real GpuRuntime. The product path
// (Batch 5) wires the same surface into ForwardRenderPipelineInstance.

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

#include <memory>
#include <unordered_map>

namespace {

using duct::frame_graph::FrameGraphAliasGroup;
using duct::frame_graph::FrameGraphPhysicalizationPlan;
using duct::frame_graph::FrameGraphResourceKind;
using duct::frame_graph::FrameGraphTransientAllocation;
using duct::frame_graph::ResourceHandle;
using duct::render::RenderFrameSlot;
using duct::render_transient_runtime::PhysicalizePolicy;
using duct::render_transient_runtime::PhysicalizeResult;
using duct::render_transient_runtime::TransientPlacedResource;
using duct::render_transient_runtime::TransientPlanKey;
using duct::render_transient_runtime::TransientPoolPolicy;
using duct::render_transient_runtime::TransientResourcePool;
using duct::tests::rendering::MockDevice;
using duct::tests::rendering::MockCommandList;

[[nodiscard]] auto MakeLifecycleBeginDesc() -> duct::render::RenderFrameBeginDesc {
    duct::render::RenderOutputDesc output;
    output.outputId = duct::render::RenderOutputId{"main"};
    output.surfaceId = duct::render::RenderSurfaceId{"surface"};
    output.kind = duct::render::RenderOutputKind::Swapchain;
    output.format = duct::rhi::Format::R8G8B8A8_UNorm;
    output.extent = duct::render::RenderExtent2D{1280, 720};
    output.extentPolicy = duct::render::RenderViewportExtentPolicy::SameFrameLayoutResolved;
    duct::render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(output);
    duct::render::RenderFrameBeginDesc beginDesc;
    beginDesc.kind = duct::render::RenderFrameKind::Scene;
    beginDesc.ownerToken = duct::render::OwnerThreadToken{1};
    beginDesc.outputSet = std::move(outputSet);
    return beginDesc;
}

// Fake ledger sink that records Track/Release calls without a real GpuRuntime. Each Track returns
// a monotonically-increasing handle. Release records the retire event so leak tests can assert it
// was called for every tracked allocation.
class FakeLedgerSink final : public duct::render_transient_runtime::ITransientLedgerSink {
  public:
    [[nodiscard]] auto Track(const duct::gpu_runtime::GpuAllocationDesc& desc)
        -> duct::Result<duct::gpu_runtime::GpuAllocationHandle> override {
        const auto index = static_cast<std::uint32_t>(tracked_.size() + 1);
        duct::gpu_runtime::GpuAllocationHandle handle{
            .index = index,
            .generation = 1,
            .kind = desc.resourceKind,
        };
        tracked_[index] = {handle, false};
        ++trackCount_;
        return duct::Result<duct::gpu_runtime::GpuAllocationHandle>::Ok(handle);
    }
    [[nodiscard]] auto Release(duct::gpu_runtime::GpuAllocationHandle handle,
                               duct::rhi::GpuRetirementToken /*token*/) -> duct::Result<void> override {
        auto it = tracked_.find(handle.index);
        if (it == tracked_.end()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "FakeLedgerSink: Release for unknown handle");
        }
        it->second.released = true;
        ++releaseCount_;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto TrackCount() const noexcept -> std::size_t { return trackCount_; }
    [[nodiscard]] auto ReleaseCount() const noexcept -> std::size_t { return releaseCount_; }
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
        duct::gpu_runtime::GpuAllocationHandle handle{};
        bool released = false;
    };
    std::unordered_map<std::uint32_t, Entry> tracked_;
    std::size_t trackCount_ = 0;
    std::size_t releaseCount_ = 0;
};

[[nodiscard]] auto MakeAliasGroup(std::uint32_t groupIndex, std::vector<ResourceHandle> members,
                                  std::uint64_t size, std::uint64_t alignment,
                                  std::uint32_t compatKey) -> FrameGraphAliasGroup {
    return FrameGraphAliasGroup{
        .groupIndex = groupIndex,
        .members = std::move(members),
        .mergedBackingSize = size,
        .mergedBackingAlignment = alignment,
        .mergedCompatibilityKey = compatKey,
        .budgetClass = duct::rhi::GpuMemoryBudgetClass::Transient,
    };
}

[[nodiscard]] auto MakeAllocation(ResourceHandle resource, std::uint32_t groupIndex,
                                   std::uint64_t size, std::uint64_t alignment,
                                   std::uint64_t offset, std::uint32_t compatKey,
                                   FrameGraphResourceKind kind)
    -> FrameGraphTransientAllocation {
    return FrameGraphTransientAllocation{
        .resource = resource,
        .allocationIndex = 0,
        .lifetimeInterval{},
        .aliasesPhysicalMemory = false,
        .aliasGroupIndex = groupIndex,
        .backingBlockSize = size,
        .backingBlockAlignment = alignment,
        .backingBlockOffset = offset,
        .placedResourceKind = kind,
        .budgetClass = duct::rhi::GpuMemoryBudgetClass::Transient,
        .initializationPolicy = duct::frame_graph::FrameGraphTransientInitializationPolicy::Discard,
        .compatibilityKey = compatKey,
    };
}

[[nodiscard]] auto MakePhysicalizationPlan(
    std::vector<FrameGraphAliasGroup> groups, std::vector<FrameGraphTransientAllocation> allocations)
    -> FrameGraphPhysicalizationPlan {
    FrameGraphPhysicalizationPlan plan;
    plan.policy = duct::frame_graph::FrameGraphAliasPolicy::PhysicalAliasingEnabled;
    plan.aliasGroups = std::move(groups);
    plan.allocations = std::move(allocations);
    return plan;
}

[[nodiscard]] auto MakePool(std::uint32_t framesInFlight,
                            TransientPoolPolicy policy = {}) -> std::unique_ptr<TransientResourcePool> {
    auto pool = std::make_unique<TransientResourcePool>();
    auto init = pool->Initialize(framesInFlight, policy);
    EXPECT_TRUE(init.IsOk()) << init.GetMessage();
    return pool;
}

// Build a FrameGraph with one transient color-attachment texture, compile it, and run the
// physicalization planner. Returns the compile plan + physicalization plan for feeding Physicalize.
// `width`/`height` drive the texture desc; varying them between two frames exercises resize.
struct BuiltGraph {
    duct::frame_graph::FrameGraphCompilePlan compilePlan;
    duct::frame_graph::FrameGraphPhysicalizationPlan physPlan;
    ResourceHandle transient = duct::frame_graph::kInvalidResourceHandle;
};

[[nodiscard]] auto BuildSingleTransientTexturePhysPlan(MockDevice& device, std::uint32_t width,
                                                       std::uint32_t height) -> BuiltGraph {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    const auto transient = builder
                               .CreateTexture(duct::frame_graph::FrameGraphTextureDesc{
                                   .width = width,
                                   .height = height,
                                   .usage = duct::rhi::TextureUsage::ColorAttachment,
                                   .format = duct::rhi::Format::B8G8R8A8_SRGB,
                                   .debugName = "transient_color",
                               })
                               .Unwrap();
    EXPECT_TRUE(builder
                    .BeginPass("write_transparent", duct::frame_graph::PassType::Graphics,
                               [](duct::frame_graph::ExecuteContext&) {
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    EXPECT_TRUE(builder
                    .SetColorAttachment(transient, duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());

    auto compile = graph.Compile();
    EXPECT_TRUE(compile.IsOk()) << compile.GetMessage();
    auto compilePlanResult = graph.GetCompilePlan();
    EXPECT_TRUE(compilePlanResult.IsOk()) << compilePlanResult.GetMessage();
    auto compilePlan = std::move(compilePlanResult).Unwrap().get();

    duct::frame_graph::FrameGraphTransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = false, // single-member groups; aliasing off keeps the test focused
        .debugNamePrefix = "test",
    };
    auto physPlanResult =
        duct::frame_graph::BuildPhysicalizationPlan(compilePlan, device, budget);
    EXPECT_TRUE(physPlanResult.IsOk()) << physPlanResult.GetMessage();
    return BuiltGraph{
        .compilePlan = compilePlan,
        .physPlan = std::move(physPlanResult).Unwrap(),
        .transient = transient,
    };
}

} // namespace

// ── Pool basics ────────────────────────────────────────────────────────────

TEST(TransientResourcePool, InitializeRejectsZeroFrames) {
    TransientResourcePool pool;
    auto result = pool.Initialize(0);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(TransientResourcePool, LookupOnEmptySlotReturnsNull) {
    auto pool = MakePool(2);
    TransientPlanKey key;
    key.aliasGroupMembers = {1, 2};
    key.mergedBackingSize = 1024;
    auto lookup = pool->Lookup(RenderFrameSlot{0}, key);
    ASSERT_TRUE(lookup.IsOk());
    EXPECT_EQ(lookup.Unwrap(), nullptr);
}

TEST(TransientResourcePool, LookupRejectsOutOfRangeSlot) {
    auto pool = MakePool(2);
    TransientPlanKey key;
    auto lookup = pool->Lookup(RenderFrameSlot{5}, key);
    ASSERT_TRUE(lookup.IsErr());
    EXPECT_EQ(lookup.GetError(), duct::ErrorCode::InvalidData);
}

// ── Physicalize + pool reuse steady-state ──────────────────────────────────

TEST(Physicalize, FirstFrameAllocatesFreshBackingBlockAndPlacedResources) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    ASSERT_FALSE(built.physPlan.aliasGroups.empty());

    PhysicalizePolicy policy;
    auto result = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink,
                              RenderFrameSlot{0}, policy);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    auto phys = std::move(result).Unwrap();
    EXPECT_EQ(phys.newlyAllocatedBackingBlocks, 1u);
    EXPECT_EQ(phys.newlyCreatedPlacedResources, 1u);
    EXPECT_FALSE(phys.reusedAllFromPool);
    EXPECT_EQ(device->GetAllocateBackingBlockCount(), 1u);
    EXPECT_EQ(device->GetCreatePlacedTextureCount(), 1u);
    EXPECT_EQ(sink.TrackCount(), 1u);
    EXPECT_EQ(phys.physicalization.textureHandles.size(), 1u);
    EXPECT_TRUE(phys.physicalization.textureHandles.contains(built.transient));

    (void)pool->Destroy(*device, sink, duct::rhi::GpuRetirementToken{});
}

TEST(Physicalize, SecondFrameReusesSlotZeroNewAllocations) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    ASSERT_FALSE(built.physPlan.aliasGroups.empty());

    PhysicalizePolicy policy;
    auto first = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink,
                             RenderFrameSlot{0}, policy);
    ASSERT_TRUE(first.IsOk()) << first.GetMessage();
    (void)std::move(first).Unwrap();

    // Mark slot retired before second physicalize — the lifecycle would normally do this via
    // OnFrameSlotRetired. Directly simulate retirement on the pool.
    auto stateResult = pool->SlotState(RenderFrameSlot{0});
    ASSERT_TRUE(stateResult.IsOk());
    auto [inUse, everAllocated] = stateResult.Unwrap();
    ASSERT_TRUE(inUse);
    ASSERT_TRUE(everAllocated);

    // Manually simulate retirement. We expose this by going through the lifecycle subscription
    // path: register the pool to a lifecycle, then MarkGpuFenceRetired the slot.
    duct::render::RenderFrameLifecycleDesc lifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::ExplicitRenderThread,
        .ownerToken{1},
    };
    auto lifecycleCreate = duct::render::RenderFrameLifecycle::Create(lifecycleDesc);
    ASSERT_TRUE(lifecycleCreate.IsOk()) << lifecycleCreate.GetMessage();
    auto lifecycle = std::move(lifecycleCreate).Unwrap();
    ASSERT_TRUE(pool->SubscribeTo(lifecycle).IsOk());

    // Drive a frame to mark the slot in-flight, then retire it. BeginFrame serial=1, slot=(1-1)%2=0.
    auto token = lifecycle.BeginFrame(MakeLifecycleBeginDesc());
    ASSERT_TRUE(token.IsOk());
    ASSERT_TRUE(lifecycle.AcquireOutputs(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.Submit(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(duct::render::RenderFrameSerial{1}).IsOk());

    // Slot 0 should now be retired.
    auto stateAfter = pool->SlotState(RenderFrameSlot{0});
    ASSERT_TRUE(stateAfter.IsOk());
    auto [inUseAfter, _] = stateAfter.Unwrap();
    EXPECT_FALSE(inUseAfter);

    // Second physicalize with the SAME plan should retire-zero new allocations.
    auto second = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink,
                              RenderFrameSlot{0}, policy);
    ASSERT_TRUE(second.IsOk()) << second.GetMessage();
    auto phys2 = std::move(second).Unwrap();
    EXPECT_EQ(phys2.newlyAllocatedBackingBlocks, 0u);
    EXPECT_EQ(phys2.newlyCreatedPlacedResources, 0u);
    EXPECT_TRUE(phys2.reusedAllFromPool);
    EXPECT_EQ(device->GetAllocateBackingBlockCount(), 1u); // unchanged from frame 1
    EXPECT_EQ(device->GetCreatePlacedTextureCount(), 1u);  // unchanged from frame 1
    EXPECT_TRUE(phys2.physicalization.textureHandles.contains(built.transient));

    (void)pool->UnsubscribeFrom(lifecycle);
    (void)pool->Destroy(*device, sink, duct::rhi::GpuRetirementToken{});
}

// ── Resize forces reallocation ─────────────────────────────────────────────

TEST(Physicalize, ResizeForcesReallocation) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built1 = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    ASSERT_FALSE(built1.physPlan.aliasGroups.empty());

    PhysicalizePolicy policy;
    auto first = Physicalize(built1.compilePlan, built1.physPlan, *pool, *device, sink,
                             RenderFrameSlot{0}, policy);
    ASSERT_TRUE(first.IsOk()) << first.GetMessage();
    (void)std::move(first).Unwrap();

    // Manually retire slot 0.
    duct::render::RenderFrameLifecycleDesc lifecycleDesc{
        .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::ExplicitRenderThread,
        .ownerToken{1},
    };
    auto lifecycleCreate = duct::render::RenderFrameLifecycle::Create(lifecycleDesc);
    ASSERT_TRUE(lifecycleCreate.IsOk());
    auto lifecycle = std::move(lifecycleCreate).Unwrap();
    ASSERT_TRUE(pool->SubscribeTo(lifecycle).IsOk());
    auto token = lifecycle.BeginFrame(MakeLifecycleBeginDesc());
    ASSERT_TRUE(token.IsOk());
    ASSERT_TRUE(lifecycle.AcquireOutputs(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.Submit(token.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(duct::render::RenderFrameSerial{1}).IsOk());

    // A second physicalize with a LARGER texture (256x256) should fail at Store because the
    // cached key is incompatible — the caller must ReleaseSlotResources first. This is the
    // documented pool contract: a topology/size change requires explicit eviction.
    auto built2 = BuildSingleTransientTexturePhysPlan(*device, 256, 256);
    auto second = Physicalize(built2.compilePlan, built2.physPlan, *pool, *device, sink,
                              RenderFrameSlot{0}, policy);
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError(), duct::ErrorCode::InvalidData);

    // After ReleaseSlotResources the second physicalize succeeds with a new backing block.
    ASSERT_TRUE(pool
                    ->ReleaseSlotResources(RenderFrameSlot{0}, *device, sink,
                                          duct::rhi::GpuRetirementToken{})
                    .IsOk());
    auto third = Physicalize(built2.compilePlan, built2.physPlan, *pool, *device, sink,
                             RenderFrameSlot{0}, policy);
    ASSERT_TRUE(third.IsOk()) << third.GetMessage();
    auto phys3 = std::move(third).Unwrap();
    EXPECT_EQ(phys3.newlyAllocatedBackingBlocks, 1u);
    // Total AllocateBackingBlock calls: frame-1 fresh (1) + frame-2 retry after
    // ReleaseSlotResources (1) = 2. The mismatch path short-circuits before allocation thanks to
    // SlotHoldsIncompatibleKey, so no backing block was wasted on the rejected second attempt.
    EXPECT_EQ(device->GetAllocateBackingBlockCount(), 2u);

    (void)pool->UnsubscribeFrom(lifecycle);
    (void)pool->Destroy(*device, sink, duct::rhi::GpuRetirementToken{});
}

// ── Failed physicalize leaves no leak ──────────────────────────────────────

TEST(Physicalize, FailedCreatePlacedTextureRollsBackWithoutLeak) {
    auto device = std::make_unique<MockDevice>();
    device->SetPlacedResourceCompatibilityMask(0x1);
    device->SetFailNextCreatePlacedTexture(true);
    FakeLedgerSink sink;
    auto pool = MakePool(2);

    auto built = BuildSingleTransientTexturePhysPlan(*device, 64, 64);
    ASSERT_FALSE(built.physPlan.aliasGroups.empty());

    PhysicalizePolicy policy;
    auto result = Physicalize(built.compilePlan, built.physPlan, *pool, *device, sink,
                              RenderFrameSlot{0}, policy);
    ASSERT_TRUE(result.IsErr());

    // A backing block was allocated and then rolled back. The pool slot must not be everAllocated
    // — the Store never happened, and rollback destroyed the orphan backing block + ledger state.
    auto state = pool->SlotState(RenderFrameSlot{0});
    ASSERT_TRUE(state.IsOk());
    auto [inUse, everAllocated] = state.Unwrap();
    EXPECT_FALSE(inUse);
    EXPECT_FALSE(everAllocated);

    // The ledger should have zero outstanding tracks (we tracked nothing on this frame because
    // CreatePlacedTexture failed before the track step).
    EXPECT_EQ(sink.TrackCount(), 0u);

    (void)pool->Destroy(*device, sink, duct::rhi::GpuRetirementToken{});
}

// ── Empty physicalization: transient resource access fails ────────────────

TEST(EmptyPhysicalization, TransientTextureAccessFailsWithRequiresPhysicalHandle) {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    const auto transient = builder
                               .CreateTexture(duct::frame_graph::FrameGraphTextureDesc{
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
                                   auto resolved =
                                       ctx.ResolveTexture(transient,
                                                          duct::frame_graph::FrameAccessIntent::Write);
                                   EXPECT_TRUE(resolved.IsErr());
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(transient, duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());

    auto compile = graph.Compile();
    ASSERT_TRUE(compile.IsOk()) << compile.GetMessage();

    MockDevice device;
    MockCommandList cmdList;
    auto execute = graph.Execute(device, cmdList, duct::frame_graph::FrameGraphPhysicalization{});
    // Empty physicalization: the transient color attachment has no backing handle. Execute
    // attempts to emit the attachment's transition barrier, which requires a physical handle,
    // and must fail explicitly per the FrameGraphPhysicalization contract.
    ASSERT_TRUE(execute.IsErr());
    EXPECT_EQ(execute.GetError(), duct::ErrorCode::InvalidData);
}

// ── Batch 4: aliasing barrier emission in Execute ──────────────────────────

// Two non-overlapping transient color-attachment textures with LoadOp::Clear can share an alias
// group. After Physicalize, Execute must emit a real ResourceBarrierKind::Aliasing barrier
// before the after-resource's first use — not just record a hazard in the plan.
TEST(PhysicalizeAliasingBarrier, ExecuteEmitsAliasingBarrierBeforeAfterResourceFirstUse) {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder
                           .CreateTexture(duct::frame_graph::FrameGraphTextureDesc{
                               .width = 128,
                               .height = 128,
                               .usage = duct::rhi::TextureUsage::ColorAttachment,
                               .format = duct::rhi::Format::B8G8R8A8_SRGB,
                               .debugName = "alias_first",
                           })
                           .Unwrap();
    const auto second = builder
                            .CreateTexture(duct::frame_graph::FrameGraphTextureDesc{
                                .width = 128,
                                .height = 128,
                                .usage = duct::rhi::TextureUsage::ColorAttachment,
                                .format = duct::rhi::Format::B8G8R8A8_SRGB,
                                .debugName = "alias_second",
                            })
                            .Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_first", duct::frame_graph::PassType::Graphics,
                               [](duct::frame_graph::ExecuteContext&) {
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(first, duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_second", duct::frame_graph::PassType::Graphics,
                               [](duct::frame_graph::ExecuteContext&) {
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(second, duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());

    auto compile = graph.Compile();
    ASSERT_TRUE(compile.IsOk()) << compile.GetMessage();
    auto compilePlanResult = graph.GetCompilePlan();
    ASSERT_TRUE(compilePlanResult.IsOk()) << compilePlanResult.GetMessage();
    auto& compilePlan = compilePlanResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::FrameGraphTransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = true,
        .debugNamePrefix = "alias_barrier_test",
    };
    auto physPlanResult =
        duct::frame_graph::BuildPhysicalizationPlan(compilePlan, device, budget);
    ASSERT_TRUE(physPlanResult.IsOk()) << physPlanResult.GetMessage();
    auto& physPlan = physPlanResult.Unwrap();

    // Verify the plan actually formed a shared alias group.
    ASSERT_EQ(physPlan.aliasGroups.size(), 1U);
    ASSERT_EQ(physPlan.aliasGroups[0].members.size(), 2U);

    auto pool = MakePool(2);
    FakeLedgerSink sink;
    duct::render_transient_runtime::PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .debugNamePrefix = "alias_barrier_test",
    };
    auto physicalizeResult = duct::render_transient_runtime::Physicalize(
        compilePlan, physPlan, *pool, device, sink, RenderFrameSlot{0}, policy);
    ASSERT_TRUE(physicalizeResult.IsOk()) << physicalizeResult.GetMessage();
    auto& physicalization = physicalizeResult.Unwrap().physicalization;

    // The physicalization must have produced at least one alias barrier.
    ASSERT_FALSE(physicalization.aliasBarriers.empty());

    // Execute the graph with the physicalization. The MockCommandList records every barrier.
    MockCommandList cmdList;
    auto execute = graph.Execute(device, cmdList, physicalization);
    ASSERT_TRUE(execute.IsOk()) << execute.GetMessage();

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

    (void)pool->Destroy(device, sink, duct::rhi::GpuRetirementToken{});
}
