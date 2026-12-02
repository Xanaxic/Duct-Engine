#include "engine/core/error/result_macros.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace {

class MockCommandList final : public duct::rhi::CommandList {
  public:
    auto ResetTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto WriteTimestamp(duct::rhi::TimestampQueryPoolHandle, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto ResolveTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    struct Event {
        std::string name;
        duct::rhi::ResourceState before = duct::rhi::ResourceState::Undefined;
        duct::rhi::ResourceState after = duct::rhi::ResourceState::Undefined;
        duct::rhi::ShaderStageMask shaderReadSrcStages = duct::rhi::ShaderStageMask::Fragment;
        duct::rhi::ShaderStageMask shaderReadDstStages = duct::rhi::ShaderStageMask::Fragment;
        duct::rhi::ResourceBarrierKind barrierKind = duct::rhi::ResourceBarrierKind::Texture;
        duct::rhi::RenderingAttachmentTarget target{};
        duct::rhi::BufferHandle buffer{};
        duct::rhi::AccelerationStructureHandle accelerationStructure{};
    };

    auto Begin() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto End() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto BeginRendering(const duct::rhi::RenderingInfo&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto EndRendering() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto TransitionResources(std::span<const duct::rhi::ResourceBarrierDesc> barriers)
        -> duct::Result<void> override {
        for (const auto& barrier : barriers) {
            events.push_back(Event{
                .name = "transition",
                .before = barrier.before,
                .after = barrier.after,
                .shaderReadSrcStages = barrier.shaderReadSrcStages,
                .shaderReadDstStages = barrier.shaderReadDstStages,
                .barrierKind = barrier.kind,
                .target = barrier.texture,
                .buffer = barrier.buffer,
                .accelerationStructure = barrier.accelerationStructure,
            });
        }
        return duct::Result<void>::Ok();
    }
    auto CopyBufferToTexture(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                             std::uint32_t rowPitch, duct::rhi::TextureHandle dst,
                             const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        bufferTextureCopies.push_back({src, srcOffset, rowPitch, dst, region});
        return duct::Result<void>::Ok();
    }
    struct BufferTextureCopy {
        duct::rhi::BufferHandle src;
        std::uint64_t offset;
        std::uint32_t rowPitch;
        duct::rhi::TextureHandle dst;
        duct::rhi::TextureCopyRegion region;
    };
    std::vector<BufferTextureCopy> bufferTextureCopies;

    auto CopyTextureRegion(const duct::rhi::RenderingAttachmentTarget& source,
                           duct::rhi::TextureHandle destination,
                           const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        auto validation = duct::rhi::ValidateTextureCopyRegion(source, destination, region);
        if (validation.IsOk()) {
            textureCopyDestinations.push_back(destination);
        }
        return validation;
    }
    auto SetPipeline(duct::rhi::PipelineHandle) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetViewport(const duct::rhi::Viewport&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetScissor(const duct::rhi::ScissorRect&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetVertexBufferAt(std::uint32_t, duct::rhi::BufferHandle, std::uint64_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetBindGroup(std::uint32_t, duct::rhi::PipelineHandle, duct::rhi::BindGroupHandle)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto Draw(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetIndexBuffer(duct::rhi::BufferHandle, std::uint64_t) -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "not implemented",
                                       duct::ErrorSubsystem::Rendering);
    }
    auto DrawIndexed(std::uint32_t, std::uint32_t, std::uint32_t, std::int32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "not implemented",
                                       duct::ErrorSubsystem::Rendering);
    }
    auto PushConstants(duct::rhi::PipelineHandle, duct::rhi::ShaderStageMask, std::uint32_t,
                       std::span<const std::byte>) -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "not implemented",
                                       duct::ErrorSubsystem::Rendering);
    }

    std::vector<Event> events;
    std::vector<duct::rhi::TextureHandle> textureCopyDestinations;
};

using duct::frame_graph::ExecuteContext;
using duct::tests::rendering::MockDevice;

auto OkCallback() -> duct::frame_graph::ExecuteCallback {
    return [](ExecuteContext&) { return duct::Result<void>::Ok(); };
}

auto MakeTextureDesc() -> duct::frame_graph::TextureDesc {
    return duct::frame_graph::TextureDesc{
        .width = 1280,
        .height = 720,
        .usage = duct::rhi::TextureUsage::ColorAttachment,
        .format = duct::rhi::Format::B8G8R8A8_SRGB,
        .debugName = "test_texture",
    };
}

auto MakeImportedTextureDesc(
    duct::frame_graph::FrameOutputKind outputKind = duct::frame_graph::FrameOutputKind::Offscreen)
    -> duct::frame_graph::TextureDesc {
    auto desc = MakeTextureDesc();
    desc.initialState = duct::rhi::ResourceState::Common;
    desc.importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner;
    desc.lifetime = duct::frame_graph::FrameResourceLifetime::ImportedPersistent;
    desc.outputKind = outputKind;
    desc.outputPolicy = duct::frame_graph::FrameOutputPolicy::SameFrame;
    return desc;
}

auto MakePrimaryPresentationTarget() -> duct::rhi::PresentationTargetHandle {
    return duct::rhi::PresentationTargetHandle{0, 1};
}

auto MakePrimaryPresentationTargetInfo() -> duct::rhi::PresentationTargetInfo {
    return duct::rhi::PresentationTargetInfo{
        .windowId = duct::platform::WindowId{0, 1},
        .colorFormat = duct::rhi::Format::B8G8R8A8_SRGB,
        .width = 1280,
        .height = 720,
        .actualPresentMode = duct::rhi::PresentMode::Fifo,
        .pacingRole = duct::rhi::PresentationPacingRole::PrimaryFramePacer,
    };
}

auto MakeFrameResourceContext() -> duct::rhi::FrameResourceContext {
    return duct::rhi::FrameResourceContext{
        .frameSlot = 1,
        .framesInFlight = 2,
        .frameSerial = 3,
    };
}

auto ImportPrimaryPresentationTarget(duct::frame_graph::Builder& builder,
                                     const char* name = "primary_presentation_target")
    -> duct::Result<duct::frame_graph::ResourceHandle> {
    return builder.ImportPresentationTarget(name, MakePrimaryPresentationTarget(),
                                            MakePrimaryPresentationTargetInfo(),
                                            MakeFrameResourceContext());
}

auto MakeBufferDesc() -> duct::frame_graph::BufferDesc {
    duct::frame_graph::BufferDesc desc;
    desc.sizeBytes = 4096;
    desc.usage = duct::rhi::BufferUsage::Storage | duct::rhi::BufferUsage::TransferDst;
    desc.memoryUsage = duct::rhi::MemoryUsage::GpuOnly;
    desc.initialState = duct::rhi::ResourceState::Common;
    desc.debugName = "test_buffer";
    return desc;
}

auto MakeImportedBufferDesc() -> duct::frame_graph::BufferDesc {
    auto desc = MakeBufferDesc();
    desc.importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner;
    desc.lifetime = duct::frame_graph::FrameResourceLifetime::ImportedPersistent;
    return desc;
}

TEST(FrameGraph, LateQueueValidationReplacesThePreviousCompileDump) {
    namespace fg = duct::frame_graph;
    for (bool acquire : {true, false}) {
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        ASSERT_TRUE(builder
                        .BeginPass("healthy", fg::PassType::Graphics, OkCallback(),
                                   {.hasSideEffects = true})
                        .IsOk());
        ASSERT_TRUE(graph.Compile().IsOk());
        EXPECT_EQ(&graph.GetLastDebugDump(), &graph.GetCompilePlan().Unwrap().get().debugDump);
        if (acquire)
            builder.AcquireSubmittedRelease({});
        else
            builder.ExportBufferOwnership({});
        auto failed = graph.Compile();
        ASSERT_TRUE(failed.IsErr());
        EXPECT_TRUE(graph.GetCompilePlan().IsErr());
        EXPECT_NE(graph.GetLastDebugDump().text.find(failed.GetError().Message()),
                  std::string::npos);
    }
}

TEST(FrameGraph, BeginPassRejectsEmptyName) {
    duct::frame_graph::Graph graph;

    auto result =
        graph.GetBuilder().BeginPass("", duct::frame_graph::PassType::Graphics, OkCallback());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, BeginPassRejectsNullCallback) {
    duct::frame_graph::Graph graph;

    auto result =
        graph.GetBuilder().BeginPass("no_callback", duct::frame_graph::PassType::Graphics, {});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, CreateResourceDeclarationsRejectInvalidDescriptors) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();

    auto invalidTexture = MakeTextureDesc();
    invalidTexture.width = 0;
    EXPECT_TRUE(builder.CreateTexture(invalidTexture).IsErr());

    auto invalidFormat = MakeTextureDesc();
    invalidFormat.format = duct::rhi::Format::Undefined;
    EXPECT_TRUE(builder.CreateTexture(invalidFormat).IsErr());

    auto invalidBuffer = MakeBufferDesc();
    invalidBuffer.sizeBytes = 0;
    EXPECT_TRUE(builder.CreateBuffer(invalidBuffer).IsErr());

    auto invalidUsage = MakeBufferDesc();
    invalidUsage.usage = duct::rhi::BufferUsage::None;
    EXPECT_TRUE(builder.CreateBuffer(invalidUsage).IsErr());

    EXPECT_TRUE(
        builder.CreateAccelerationStructure({.sizeBytes = 0, .debugName = "bad_as"}).IsErr());
    EXPECT_TRUE(builder.CreateScratchBuffer({.sizeBytes = 0, .debugName = "bad_scratch"}).IsErr());
}

TEST(FrameGraph, CompileEmptyGraphCreatesEmptyPlan) {
    duct::frame_graph::Graph graph;

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    EXPECT_TRUE(plan.Unwrap().get().passes.empty());
    EXPECT_TRUE(plan.Unwrap().get().resources.empty());
}

TEST(FrameGraph, PhysicalizationRequirementNeedsCompiledGraph) {
    duct::frame_graph::Graph graph;

    auto requirement = graph.RequiresTransientPhysicalization();

    ASSERT_TRUE(requirement.IsErr());
    EXPECT_EQ(requirement.GetError().Code(), duct::ErrorCode::InvalidState);
}

TEST(FrameGraph, CompiledEmptyGraphDoesNotRequirePhysicalization) {
    duct::frame_graph::Graph graph;
    ASSERT_TRUE(graph.Compile().IsOk());

    auto requirement = graph.RequiresTransientPhysicalization();

    ASSERT_TRUE(requirement.IsOk()) << requirement.GetError().Message();
    EXPECT_FALSE(requirement.Unwrap());
}

TEST(FrameGraph, CulledOnlyTransientGraphDoesNotRequirePhysicalization) {
    // The only transient is written by a side-effect-free pass whose output nobody consumes, so
    // the pass is culled. Post-cull demand is zero: the requirement query and the physicalization
    // planner must agree that there is nothing to physicalize.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto culled = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(
        builder.BeginPass("unused_output", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(culled, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();
    EXPECT_TRUE(plan.execution.passes.empty());
    EXPECT_TRUE(plan.aliasPlan.allocations.empty());

    auto requirement = graph.RequiresTransientPhysicalization();
    ASSERT_TRUE(requirement.IsOk()) << requirement.GetError().Message();
    EXPECT_FALSE(requirement.Unwrap());

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto physPlan = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(physPlan.IsOk()) << physPlan.GetError().Message();
    EXPECT_TRUE(physPlan.Unwrap().blocks.empty());
    EXPECT_TRUE(physPlan.Unwrap().placements.empty());
}

TEST(FrameGraph, GetCompilePlanBeforeCompileFails) {
    duct::frame_graph::Graph graph;

    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsErr());
    EXPECT_EQ(plan.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, CompileSingleBuilderPassCreatesPlan) {
    duct::frame_graph::Graph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("single", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().get().passes.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().passes[0].name, "single");
    EXPECT_EQ(plan.Unwrap().get().passes[0].type, duct::frame_graph::PassType::Graphics);
}

TEST(FrameGraph, CompileDuplicateNameFails) {
    duct::frame_graph::Graph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("duplicate", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("duplicate", duct::frame_graph::PassType::Compute, OkCallback())
                    .IsOk());

    auto result = graph.Compile();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ExecuteWithoutCompileFails) {
    duct::frame_graph::Graph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    MockDevice device;
    MockCommandList cmdList;

    auto result = graph.Execute(device, cmdList, {});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ExecuteCompiledEmptyGraph) {
    duct::frame_graph::Graph graph;
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;

    auto result = graph.Execute(device, cmdList, {});

    EXPECT_TRUE(result.IsOk());
}

TEST(FrameGraph, ExecuteSinglePass) {
    duct::frame_graph::Graph graph;
    bool executed = false;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("test_pass", duct::frame_graph::PassType::Graphics,
                               [&](ExecuteContext& ctx) {
                                   executed = true;
                                   EXPECT_EQ(ctx.device.GetBackend(), duct::rhi::Backend::Vulkan);
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;

    EXPECT_TRUE(graph.Execute(device, cmdList, {}).IsOk());
    EXPECT_TRUE(executed);
}

TEST(FrameGraph, ExecuteMultiplePassesInPlanOrder) {
    duct::frame_graph::Graph graph;
    std::vector<int> order;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("first", duct::frame_graph::PassType::Graphics,
                               [&](ExecuteContext&) {
                                   order.push_back(1);
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("second", duct::frame_graph::PassType::Compute,
                               [&](ExecuteContext&) {
                                   order.push_back(2);
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("third", duct::frame_graph::PassType::Copy,
                               [&](ExecuteContext&) {
                                   order.push_back(3);
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;

    EXPECT_TRUE(graph.Execute(device, cmdList, {}).IsOk());
    ASSERT_EQ(order.size(), 3U);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 3);
}

TEST(FrameGraph, ExecutionOrderIsDeclarationOrderForDiamondDependencies) {
    // Passes 1 and 2 both consume pass 0's output independently, and pass 3 consumes both. A
    // topological schedule could legally run 2 before 1; the model's contract is declaration
    // order plus culling, so the observed order must stay 0, 1, 2, 3.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto source =
        builder.ImportBuffer("Source", duct::rhi::BufferHandle{41, 1}, MakeImportedBufferDesc());
    const auto left =
        builder.ImportBuffer("Left", duct::rhi::BufferHandle{42, 1}, MakeImportedBufferDesc());
    const auto right =
        builder.ImportBuffer("Right", duct::rhi::BufferHandle{43, 1}, MakeImportedBufferDesc());
    std::vector<int> order;

    ASSERT_TRUE(builder
                    .BeginPass("produce_source", duct::frame_graph::PassType::Compute,
                               [&](ExecuteContext&) {
                                   order.push_back(0);
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(source, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(builder
                    .BeginPass("produce_left", duct::frame_graph::PassType::Compute,
                               [&](ExecuteContext&) {
                                   order.push_back(1);
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(source, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::ComputeShader,
                          duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(left, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(builder
                    .BeginPass("produce_right", duct::frame_graph::PassType::Compute,
                               [&](ExecuteContext&) {
                                   order.push_back(2);
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(source, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::ComputeShader,
                          duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(right, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(builder
                    .BeginPass("consume_both", duct::frame_graph::PassType::Compute,
                               [&](ExecuteContext&) {
                                   order.push_back(3);
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(left, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::ComputeShader,
                          duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(right, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::ComputeShader,
                          duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    ASSERT_EQ(planResult.Unwrap().get().execution.passes.size(), 4U);

    MockDevice device;
    MockCommandList cmdList;
    ASSERT_TRUE(graph.Execute(device, cmdList, {}).IsOk());
    ASSERT_EQ(order.size(), 4U);
    EXPECT_EQ(order[0], 0);
    EXPECT_EQ(order[1], 1);
    EXPECT_EQ(order[2], 2);
    EXPECT_EQ(order[3], 3);
}

TEST(FrameGraph, CyclicPassDependenciesCannotBeExpressed) {
    // A cycle would need one pass to consume a resource another pass writes later in declaration
    // order. The model has no topological scheduler: it rejects the backward edge at Compile
    // instead of reordering, so cyclic graphs are not expressible.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto firstOutput = builder.CreateBuffer(MakeBufferDesc()).Unwrap();
    const auto secondOutput = builder.CreateBuffer(MakeBufferDesc()).Unwrap();

    ASSERT_TRUE(builder
                    .BeginPass("first", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(secondOutput, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::ComputeShader,
                          duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(firstOutput, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("second", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(firstOutput, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::ComputeShader,
                          duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(secondOutput, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    auto result = graph.Compile();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("read before write"),
              std::string::npos);
}

TEST(FrameGraph, ExecuteStopsAtFirstFailureAndReportsPassName) {
    duct::frame_graph::Graph graph;
    bool secondExecuted = false;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("fail_pass", duct::frame_graph::PassType::Graphics,
                               [](ExecuteContext&) {
                                   return duct::Result<void>::Err(duct::ErrorCode::DeviceLost,
                                                                  "device lost",
                                                                  duct::ErrorSubsystem::Rendering);
                               })
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("should_not_run", duct::frame_graph::PassType::Graphics,
                               [&](ExecuteContext&) {
                                   secondExecuted = true;
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;

    auto result = graph.Execute(device, cmdList, {});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::DeviceLost);
    EXPECT_TRUE(!secondExecuted);
    EXPECT_NE(duct::FormatError(result.GetError()).find("fail_pass"), std::string::npos);
}

TEST(FrameGraph, MutationAfterCompileInvalidatesPlanAndExecute) {
    duct::frame_graph::Graph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("first", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("second", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    MockDevice device;
    MockCommandList cmdList;

    EXPECT_TRUE(graph.GetCompilePlan().IsErr());
    EXPECT_TRUE(graph.Execute(device, cmdList, {}).IsErr());
}

TEST(FrameGraph, ResetClearsCompiledPlan) {
    duct::frame_graph::Graph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());

    graph.Reset();

    EXPECT_TRUE(graph.GetCompilePlan().IsErr());
}

TEST(FrameGraph, ReadWriteAndAttachmentWithoutActivePassFail) {
    duct::frame_graph::Builder builder;

    EXPECT_TRUE(builder
                    .Read(0, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsErr());
    EXPECT_TRUE(builder
                    .Write(0, duct::rhi::ResourceState::ColorAttachment,
                           duct::frame_graph::FrameAccessStage::ColorAttachment,
                           duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsErr());
    EXPECT_TRUE(
        builder.SetColorAttachment(0, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store).IsErr());
}

TEST(FrameGraph, BackbufferHandleRequiresExplicitImport) {
    duct::frame_graph::Builder builder;
    ASSERT_TRUE(
        builder.BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());

    auto result = builder.Read(0, duct::rhi::ResourceState::ShaderRead,
                               duct::frame_graph::FrameAccessStage::FragmentShader,
                               duct::frame_graph::FrameQueueIntent::Graphics);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(std::string(result.GetError().Message()).find("test"), std::string::npos);
    EXPECT_NE(std::string(result.GetError().Message()).find("Read"), std::string::npos);
    EXPECT_NE(std::string(result.GetError().Message()).find("0"), std::string::npos);
}

TEST(FrameGraph, ImportedPresentationTargetCanBeReferencedByPlan) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto backbuffer = ImportPrimaryPresentationTarget(builder, "primary").Unwrap();
    ASSERT_EQ(backbuffer, 0U);
    ASSERT_TRUE(
        builder.BeginPass("present", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().get().resources.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].handle, backbuffer);
    EXPECT_EQ(plan.Unwrap().get().resources[0].kind,
              duct::frame_graph::ResourceKind::ImportedPresentationTarget);
    EXPECT_EQ(plan.Unwrap().get().resources[0].presentationTarget, MakePrimaryPresentationTarget());
    ASSERT_EQ(plan.Unwrap().get().passes.size(), 1U);
    EXPECT_EQ(duct::frame_graph::GetColorAttachments(plan.Unwrap().get().passes[0]).size(), 1U);
}

TEST(FrameGraph, ImportedTextureCanBeReferencedByPlan) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto texture = duct::rhi::TextureHandle{41, 7};
    const auto imported = builder.ImportTexture("SceneColor", texture, MakeImportedTextureDesc());
    ASSERT_NE(imported, duct::frame_graph::kInvalidResourceHandle);
    ASSERT_TRUE(
        builder.BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(builder
                    .Read(imported, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().get().resources.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].handle, imported);
    EXPECT_EQ(plan.Unwrap().get().resources[0].kind,
              duct::frame_graph::ResourceKind::ImportedTexture);
    EXPECT_EQ(plan.Unwrap().get().resources[0].name, "SceneColor");
    EXPECT_EQ(plan.Unwrap().get().resources[0].texture, texture);
    EXPECT_EQ(plan.Unwrap().get().resources[0].lastReaderPassIndex, 0U);
}

TEST(FrameGraph, TransferPassClosesPresentationSnapshotCopyStates) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto backbuffer = ImportPrimaryPresentationTarget(builder).Unwrap();
    auto snapshotDesc = MakeImportedTextureDesc();
    snapshotDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    const duct::rhi::TextureHandle snapshot{51, 2};
    const auto snapshotResource = builder.ImportTexture("resize_snapshot", snapshot, snapshotDesc);
    ASSERT_TRUE(
        builder
            .BeginPass(
                "capture_resize_snapshot", duct::frame_graph::PassType::Copy,
                [snapshot](ExecuteContext& context) {
                    return context.commandList.CopyTextureRegion(
                        duct::rhi::RenderingAttachmentTarget{
                            .kind = duct::rhi::RenderingAttachmentTargetKind::PresentationTarget,
                            .presentationTarget = MakePrimaryPresentationTarget(),
                        },
                        snapshot,
                        duct::rhi::TextureCopyRegion{.width = 1280, .height = 720, .depth = 1});
                },
                {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(builder
                    .Read(backbuffer, duct::rhi::ResourceState::CopySrc,
                          duct::frame_graph::FrameAccessStage::Transfer,
                          duct::frame_graph::FrameQueueIntent::Copy)
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(snapshotResource, duct::rhi::ResourceState::CopyDst,
                           duct::frame_graph::FrameAccessStage::Transfer,
                           duct::frame_graph::FrameQueueIntent::Copy)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList commandList;
    ASSERT_TRUE(graph.Execute(device, commandList, {}).IsOk());
    ASSERT_EQ(commandList.textureCopyDestinations.size(), 1u);
    EXPECT_EQ(commandList.textureCopyDestinations[0], snapshot);
    ASSERT_GE(commandList.events.size(), 2u);
    EXPECT_EQ(commandList.events[0].after, duct::rhi::ResourceState::CopySrc);
    EXPECT_EQ(commandList.events[1].after, duct::rhi::ResourceState::CopyDst);
}

TEST(FrameGraph, NewlyCreatedImportedSnapshotAllowsExplicitDiscardBeforeCopyWrite) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    auto snapshotDesc = MakeImportedTextureDesc();
    snapshotDesc.initialState = duct::rhi::ResourceState::Undefined;
    snapshotDesc.discardContentsBeforeFirstWrite = true;
    snapshotDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    const auto snapshot = builder.ImportTexture("new_snapshot", {91, 1}, snapshotDesc);
    ASSERT_TRUE(builder
                    .BeginPass("initialize_snapshot", duct::frame_graph::PassType::Copy,
                               OkCallback(), {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(snapshot, duct::rhi::ResourceState::CopyDst,
                           duct::frame_graph::FrameAccessStage::Transfer,
                           duct::frame_graph::FrameQueueIntent::Copy)
                    .IsOk());
    EXPECT_TRUE(graph.Compile().IsOk());
}

TEST(FrameGraph, NewlyCreatedImportedLutAllowsExplicitDiscardBeforeStorageWrite) {
    using namespace duct;
    namespace fg = frame_graph;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    auto desc = MakeImportedTextureDesc();
    desc.initialState = rhi::ResourceState::Undefined;
    desc.discardContentsBeforeFirstWrite = true;
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage;
    const auto lut = builder.ImportTexture("new_lut", {91, 1}, desc);
    ASSERT_TRUE(builder
                    .BeginPass("initialize_lut", fg::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(lut, rhi::ResourceState::ShaderWrite,
                           fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                    .IsOk());
    EXPECT_TRUE(graph.Compile().IsOk());
}

TEST(FrameGraph, DiscardBeforeFirstWriteRejectsRead) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    auto snapshotDesc = MakeImportedTextureDesc();
    snapshotDesc.initialState = duct::rhi::ResourceState::Undefined;
    snapshotDesc.discardContentsBeforeFirstWrite = true;
    snapshotDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    const auto snapshot = builder.ImportTexture("invalid_new_snapshot", {92, 1}, snapshotDesc);
    ASSERT_TRUE(builder
                    .BeginPass("read_uninitialized_snapshot", duct::frame_graph::PassType::Graphics,
                               OkCallback(), {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(snapshot, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    EXPECT_TRUE(graph.Compile().IsErr());
}

TEST(FrameGraph, ImportedTextureRequiresConcreteInitialState) {
    duct::frame_graph::Graph graph;
    auto desc = MakeImportedTextureDesc();
    desc.initialState = duct::rhi::ResourceState::Undefined;
    const auto texture =
        graph.GetBuilder().ImportTexture("SceneColor", duct::rhi::TextureHandle{42, 7}, desc);
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .Read(texture, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto result = graph.Compile();

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(std::string(result.GetError().Message()).find("initial state"), std::string::npos);
}

TEST(FrameGraph, TransientBufferCanBeDeclaredAndReferencedByPlan) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto buffer = builder.CreateBuffer(MakeBufferDesc()).Unwrap();
    ASSERT_NE(buffer, duct::frame_graph::kInvalidResourceHandle);
    ASSERT_TRUE(builder
                    .BeginPass("compute", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(buffer, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().get().resources.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].kind,
              duct::frame_graph::ResourceKind::TransientBuffer);
    EXPECT_EQ(plan.Unwrap().get().resources[0].sizeBytes, 4096U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].bufferUsage,
              duct::rhi::BufferUsage::Storage | duct::rhi::BufferUsage::TransferDst);
    EXPECT_EQ(plan.Unwrap().get().resources[0].firstWriterPassIndex, 0U);
    auto requirement = graph.RequiresTransientPhysicalization();
    ASSERT_TRUE(requirement.IsOk()) << requirement.GetError().Message();
    EXPECT_TRUE(requirement.Unwrap());
}

TEST(FrameGraph, ImportedBufferRequiresOwnershipSizeUsageAndValidHandle) {
    duct::frame_graph::Graph missingOwnershipGraph;
    auto invalid = MakeImportedBufferDesc();
    invalid.importedOwnership = duct::frame_graph::ImportedResourceOwnership::Unknown;
    const auto missingOwnership = missingOwnershipGraph.GetBuilder().ImportBuffer(
        "FrameConstants", duct::rhi::BufferHandle{5, 1}, invalid);
    ASSERT_TRUE(
        missingOwnershipGraph.GetBuilder()
            .BeginPass("read_constants", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(missingOwnershipGraph.GetBuilder()
                    .Read(missingOwnership, duct::rhi::ResourceState::UniformBuffer,
                          duct::frame_graph::FrameAccessStage::VertexShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto missingOwnershipResult = missingOwnershipGraph.Compile();

    ASSERT_TRUE(missingOwnershipResult.IsErr());
    EXPECT_NE(std::string(missingOwnershipResult.GetError().Message()).find("ownership"),
              std::string::npos);

    duct::frame_graph::Graph zeroSizeGraph;
    auto zeroSize = MakeImportedBufferDesc();
    zeroSize.sizeBytes = 0;
    const auto zeroSizeBuffer = zeroSizeGraph.GetBuilder().ImportBuffer(
        "FrameConstants", duct::rhi::BufferHandle{6, 1}, zeroSize);
    ASSERT_TRUE(
        zeroSizeGraph.GetBuilder()
            .BeginPass("read_constants", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(zeroSizeGraph.GetBuilder()
                    .Read(zeroSizeBuffer, duct::rhi::ResourceState::UniformBuffer,
                          duct::frame_graph::FrameAccessStage::VertexShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto zeroSizeResult = zeroSizeGraph.Compile();

    ASSERT_TRUE(zeroSizeResult.IsErr());
    EXPECT_NE(std::string(zeroSizeResult.GetError().Message()).find("zero size"),
              std::string::npos);

    duct::frame_graph::Graph invalidHandleGraph;
    const auto invalidHandle = invalidHandleGraph.GetBuilder().ImportBuffer(
        "FrameConstants", duct::rhi::BufferHandle{}, MakeImportedBufferDesc());
    ASSERT_TRUE(
        invalidHandleGraph.GetBuilder()
            .BeginPass("read_constants", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(invalidHandleGraph.GetBuilder()
                    .Read(invalidHandle, duct::rhi::ResourceState::UniformBuffer,
                          duct::frame_graph::FrameAccessStage::VertexShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto invalidHandleResult = invalidHandleGraph.Compile();

    ASSERT_TRUE(invalidHandleResult.IsErr());
    EXPECT_NE(
        std::string(invalidHandleResult.GetError().Message()).find("invalid RHI buffer handle"),
        std::string::npos);

    duct::frame_graph::Graph missingInitialStateGraph;
    auto missingInitialStateDesc = MakeImportedBufferDesc();
    missingInitialStateDesc.initialState = duct::rhi::ResourceState::Undefined;
    const auto missingInitialState = missingInitialStateGraph.GetBuilder().ImportBuffer(
        "FrameConstants", duct::rhi::BufferHandle{8, 1}, missingInitialStateDesc);
    ASSERT_TRUE(
        missingInitialStateGraph.GetBuilder()
            .BeginPass("read_constants", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(missingInitialStateGraph.GetBuilder()
                    .Read(missingInitialState, duct::rhi::ResourceState::UniformBuffer,
                          duct::frame_graph::FrameAccessStage::VertexShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto missingInitialStateResult = missingInitialStateGraph.Compile();

    ASSERT_TRUE(missingInitialStateResult.IsErr());
    EXPECT_NE(std::string(missingInitialStateResult.GetError().Message()).find("initial state"),
              std::string::npos);
}

TEST(FrameGraph, ExecuteContextResolvesOnlyDeclaredBufferIntent) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto bufferHandle = duct::rhi::BufferHandle{12, 4};
    const auto resource =
        builder.ImportHistoryBuffer("FrameConstants", bufferHandle, MakeImportedBufferDesc(),
                                    duct::frame_graph::HistoryResourceDesc{
                                        .initialized = true,
                                        .initialState = duct::rhi::ResourceState::UniformBuffer,
                                        .lastProducedFrameSerial = 1,
                                    });
    bool executed = false;
    ASSERT_TRUE(builder
                    .BeginPass("read_constants", duct::frame_graph::PassType::Graphics,
                               [&](ExecuteContext& ctx) {
                                   executed = true;
                                   auto read = ctx.ResolveBuffer(
                                       resource, duct::frame_graph::FrameAccessIntent::Read);
                                   if (read.IsErr()) {
                                       return duct::Result<void>::Err(std::move(read).TakeError());
                                   }
                                   EXPECT_EQ(read.Unwrap(), bufferHandle);
                                   EXPECT_TRUE(
                                       ctx.ResolveBuffer(
                                              resource, duct::frame_graph::FrameAccessIntent::Write)
                                           .IsErr());
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(resource, duct::rhi::ResourceState::UniformBuffer,
                          duct::frame_graph::FrameAccessStage::VertexShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;

    EXPECT_TRUE(graph.Execute(device, cmdList, {}).IsOk());
    EXPECT_TRUE(executed);
}

TEST(FrameGraph, ExecuteAppliesImportedBufferWriteReadBarriersThroughBatchedResourceTransitions) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto buffer = builder.ImportBuffer("FrameConstants", duct::rhi::BufferHandle{15, 2},
                                             MakeImportedBufferDesc());
    ASSERT_TRUE(
        builder.BeginPass("write_constants", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(builder
                    .Write(buffer, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::FragmentShader,
                           duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("read_constants", duct::frame_graph::PassType::Graphics,
                               OkCallback(), {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(buffer, duct::rhi::ResourceState::UniformBuffer,
                          duct::frame_graph::FrameAccessStage::VertexShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();
    ASSERT_FALSE(plan.barriers.empty());
    EXPECT_EQ(plan.barriers[0].resource, buffer);

    MockDevice device;
    MockCommandList cmdList;
    ASSERT_TRUE(graph.Execute(device, cmdList, {}).IsOk());

    ASSERT_EQ(cmdList.events.size(), 2U);
    EXPECT_EQ(cmdList.events[0].barrierKind, duct::rhi::ResourceBarrierKind::Buffer);
    EXPECT_EQ(cmdList.events[0].buffer, duct::rhi::BufferHandle(15, 2));
    EXPECT_EQ(cmdList.events[0].before, duct::rhi::ResourceState::Common);
    EXPECT_EQ(cmdList.events[0].after, duct::rhi::ResourceState::ShaderWrite);
    EXPECT_EQ(cmdList.events[1].barrierKind, duct::rhi::ResourceBarrierKind::Buffer);
    EXPECT_EQ(cmdList.events[1].buffer, duct::rhi::BufferHandle(15, 2));
    EXPECT_EQ(cmdList.events[1].before, duct::rhi::ResourceState::ShaderWrite);
    EXPECT_EQ(cmdList.events[1].after, duct::rhi::ResourceState::UniformBuffer);
}

TEST(FrameGraph, DepthAttachmentAppearsInCompilePlan) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    auto depthDesc = MakeImportedTextureDesc();
    depthDesc.format = duct::rhi::Format::D32_SFloat;
    depthDesc.debugName = "SceneDepth";
    const auto depth =
        builder.ImportTexture("SceneDepth", duct::rhi::TextureHandle{42, 1}, depthDesc);
    ASSERT_TRUE(
        builder.BeginPass("scene_color", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(
        builder.SetDepthAttachment(depth, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::DontCare)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().get().passes.size(), 1U);
    const auto& uses = plan.Unwrap().get().passes[0].uses;
    ASSERT_EQ(uses.size(), 1U);
    EXPECT_EQ(uses[0].kind, duct::frame_graph::UseKind::DepthAttachment);
    EXPECT_EQ(uses[0].resource, depth);
    EXPECT_EQ(uses[0].state, duct::rhi::ResourceState::DepthWrite);
    EXPECT_EQ(plan.Unwrap().get().resources[0].firstWriterPassIndex, 0U);
}

TEST(FrameGraph, DepthReadAttachmentAppearsAsReadUseAndTransitionsFromDepthWrite) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    auto depthDesc = MakeImportedTextureDesc();
    depthDesc.format = duct::rhi::Format::D32_SFloat;
    depthDesc.debugName = "SceneDepth";
    const auto depth =
        builder.ImportTexture("SceneDepth", duct::rhi::TextureHandle{43, 1}, depthDesc);

    ASSERT_TRUE(
        builder.BeginPass("opaque_depth", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(
        builder.SetDepthAttachment(depth, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("transparent_depth_read", duct::frame_graph::PassType::Graphics,
                               OkCallback(), {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetDepthReadAttachment(depth, duct::rhi::LoadOp::Load, duct::rhi::StoreOp::None)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().get().passes.size(), 2U);
    const auto& transparentUses = plan.Unwrap().get().passes[1].uses;
    ASSERT_EQ(transparentUses.size(), 1U);
    EXPECT_EQ(transparentUses[0].kind, duct::frame_graph::UseKind::DepthReadAttachment);
    EXPECT_EQ(transparentUses[0].intent, duct::frame_graph::FrameAccessIntent::Read);
    EXPECT_EQ(transparentUses[0].state, duct::rhi::ResourceState::DepthRead);
    EXPECT_EQ(plan.Unwrap().get().resources[0].firstWriterPassIndex, 0U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].lastReaderPassIndex, 1U);

    ASSERT_EQ(plan.Unwrap().get().barriers.size(), 2U);
    EXPECT_EQ(plan.Unwrap().get().barriers[0].dstState, duct::rhi::ResourceState::DepthWrite);
    EXPECT_EQ(plan.Unwrap().get().barriers[1].srcState, duct::rhi::ResourceState::DepthWrite);
    EXPECT_EQ(plan.Unwrap().get().barriers[1].dstState, duct::rhi::ResourceState::DepthRead);

    MockDevice device;
    MockCommandList commandList;
    ASSERT_TRUE(graph.Execute(device, commandList, {}).IsOk());
    ASSERT_EQ(commandList.events.size(), 2U);
    EXPECT_EQ(commandList.events[1].before, duct::rhi::ResourceState::DepthWrite);
    EXPECT_EQ(commandList.events[1].after, duct::rhi::ResourceState::DepthRead);
}

TEST(FrameGraph, DepthReadAttachmentRejectsWriteLikeLoadStoreOps) {
    duct::frame_graph::Builder builder;
    const auto depth = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("transparent_depth_read", duct::frame_graph::PassType::Graphics,
                               OkCallback())
                    .IsOk());

    auto clearResult = builder.SetDepthReadAttachment(depth, duct::rhi::LoadOp::Clear,
                                                      duct::rhi::StoreOp::DontCare);
    EXPECT_TRUE(clearResult.IsErr());

    auto storeResult =
        builder.SetDepthReadAttachment(depth, duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store);
    EXPECT_TRUE(storeResult.IsErr());

    auto discardResult = builder.SetDepthReadAttachment(depth, duct::rhi::LoadOp::Load,
                                                        duct::rhi::StoreOp::DontCare);
    EXPECT_TRUE(discardResult.IsErr());
    auto discardLoad = builder.SetDepthReadAttachment(depth, duct::rhi::LoadOp::DontCare,
                                                      duct::rhi::StoreOp::None);
    EXPECT_TRUE(discardLoad.IsErr());
}

TEST(FrameGraph, TextureReadAccessAppearsInCompilePlan) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto texture = builder.ImportTexture("SampleInput", duct::rhi::TextureHandle{44, 1},
                                               MakeImportedTextureDesc());
    ASSERT_TRUE(
        builder.BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(builder
                    .Read(texture, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().get().resources.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].handle, texture);
    EXPECT_EQ(plan.Unwrap().get().resources[0].kind,
              duct::frame_graph::ResourceKind::ImportedTexture);
    const auto reads = duct::frame_graph::GetReads(plan.Unwrap().get().passes[0]);
    ASSERT_EQ(reads.size(), 1U);
    EXPECT_EQ(reads[0].resource, texture);
    EXPECT_EQ(plan.Unwrap().get().resources[0].lastReaderPassIndex, 0U);
}

TEST(FrameGraph, InvalidTextureDescFailsDeclaration) {
    duct::frame_graph::Graph graph;
    auto invalid = MakeTextureDesc();
    invalid.width = 0;

    auto result = graph.GetBuilder().CreateTexture(invalid);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ReadRejectsInvalidState) {
    duct::frame_graph::Builder builder;
    const auto texture = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(
        builder.BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());

    auto result = builder.Read(texture, duct::rhi::ResourceState::Undefined,
                               duct::frame_graph::FrameAccessStage::FragmentShader,
                               duct::frame_graph::FrameQueueIntent::Graphics);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, SamePassConflictingResourceAccessFailsFast) {
    duct::frame_graph::Builder builder;
    const auto texture = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(
        builder.BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(builder
                    .Read(texture, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto result = builder.Write(texture, duct::rhi::ResourceState::ColorAttachment,
                                duct::frame_graph::FrameAccessStage::ColorAttachment,
                                duct::frame_graph::FrameQueueIntent::Graphics);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("test"), std::string::npos);
    EXPECT_NE(std::string(result.GetError().Message()).find("Write"), std::string::npos);
}

TEST(FrameGraph, ResourceHandleConstantIsInvalidSentinel) {
    EXPECT_EQ(duct::frame_graph::kInvalidResourceHandle, 0xFFFFFFFFU);
}

TEST(FrameGraph, ReadRequiresExplicitStageAndQueueIntent) {
    duct::frame_graph::Builder builder;
    const auto texture = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(
        builder.BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());

    auto result = builder.Read(texture, duct::rhi::ResourceState::ShaderRead,
                               duct::frame_graph::FrameAccessStage::Unknown,
                               duct::frame_graph::FrameQueueIntent::Graphics);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("stage"), std::string::npos);
}

TEST(FrameGraph, ImportPresentationTargetValidatesIdentityExtentFrameAndUniqueness) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();

    auto invalidTarget = builder.ImportPresentationTarget(
        "invalid_target", {}, MakePrimaryPresentationTargetInfo(), MakeFrameResourceContext());
    ASSERT_TRUE(invalidTarget.IsErr());
    EXPECT_EQ(invalidTarget.GetError().Code(), duct::ErrorCode::InvalidData);

    auto zeroExtentInfo = MakePrimaryPresentationTargetInfo();
    zeroExtentInfo.width = 0;
    auto zeroExtent = builder.ImportPresentationTarget(
        "zero_extent", MakePrimaryPresentationTarget(), zeroExtentInfo, MakeFrameResourceContext());
    ASSERT_TRUE(zeroExtent.IsErr());
    EXPECT_EQ(zeroExtent.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidFrame = MakeFrameResourceContext();
    invalidFrame.framesInFlight = 0;
    auto missingFrame =
        builder.ImportPresentationTarget("invalid_frame", MakePrimaryPresentationTarget(),
                                         MakePrimaryPresentationTargetInfo(), invalidFrame);
    ASSERT_TRUE(missingFrame.IsErr());
    EXPECT_EQ(missingFrame.GetError().Code(), duct::ErrorCode::InvalidData);

    ASSERT_TRUE(ImportPrimaryPresentationTarget(builder).IsOk());
    auto duplicate = ImportPrimaryPresentationTarget(builder, "duplicate_primary");
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), duct::ErrorCode::AlreadyExists);

    auto followerInfo = MakePrimaryPresentationTargetInfo();
    followerInfo.windowId = duct::platform::WindowId{1, 1};
    followerInfo.width = 800;
    followerInfo.height = 600;
    followerInfo.pacingRole = duct::rhi::PresentationPacingRole::Follower;
    auto follower =
        builder.ImportPresentationTarget("follower", duct::rhi::PresentationTargetHandle{1, 1},
                                         followerInfo, MakeFrameResourceContext());
    ASSERT_TRUE(follower.IsOk());
    EXPECT_NE(follower.Unwrap(), 0U);
}

TEST(FrameGraph, ViewportOneFrameLatencyPolicyOnlyValidForViewportOutput) {
    duct::frame_graph::Graph graph;
    auto viewport = MakeImportedTextureDesc(duct::frame_graph::FrameOutputKind::Viewport);
    viewport.outputPolicy = duct::frame_graph::FrameOutputPolicy::OneFrameLatencyViewport;
    viewport.frameSerial = 8;
    viewport.lastProducedFrameSerial = 7;
    viewport.extentSerial = 2;
    viewport.lastProducedExtentSerial = 2;
    const auto resource =
        graph.GetBuilder().ImportTexture("ViewportColor", duct::rhi::TextureHandle{9, 1}, viewport);
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .Read(resource, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    EXPECT_TRUE(graph.Compile().IsOk());

    duct::frame_graph::Graph invalidGraph;
    auto offscreen = viewport;
    offscreen.outputKind = duct::frame_graph::FrameOutputKind::Offscreen;
    const auto invalidResource = invalidGraph.GetBuilder().ImportTexture(
        "OffscreenHistory", duct::rhi::TextureHandle{10, 1}, offscreen);
    ASSERT_TRUE(invalidGraph.GetBuilder()
                    .BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(invalidGraph.GetBuilder()
                    .Read(invalidResource, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto result = invalidGraph.Compile();

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(std::string(result.GetError().Message()).find("viewport"), std::string::npos);
}

TEST(FrameGraph, StaleViewportOutputExtentFailsCompileWhenRepresented) {
    duct::frame_graph::Graph graph;
    auto viewport = MakeImportedTextureDesc(duct::frame_graph::FrameOutputKind::Viewport);
    viewport.outputPolicy = duct::frame_graph::FrameOutputPolicy::OneFrameLatencyViewport;
    viewport.frameSerial = 8;
    viewport.lastProducedFrameSerial = 7;
    viewport.extentSerial = 3;
    viewport.lastProducedExtentSerial = 2;
    const auto resource =
        graph.GetBuilder().ImportTexture("ViewportColor", duct::rhi::TextureHandle{9, 1}, viewport);
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .Read(resource, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto result = graph.Compile();

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(std::string(result.GetError().Message()).find("stale"), std::string::npos);
}

TEST(FrameGraph, CompilePlanSynthesizesResourceLifetimeBarriersAndFinalState) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto sceneColor = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto backbuffer = ImportPrimaryPresentationTarget(builder).Unwrap();
    ASSERT_TRUE(
        builder.BeginPass("scene", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(sceneColor, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(
        builder.BeginPass("present", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(builder
                    .Read(sceneColor, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    ASSERT_EQ(plan.execution.passes.size(), 2U);
    ASSERT_EQ(plan.barriers.size(), 4U);
    EXPECT_EQ(plan.barriers[0].beforePassIndex, 0U);
    EXPECT_EQ(plan.barriers[0].resource, sceneColor);
    EXPECT_EQ(plan.barriers[0].srcState, duct::rhi::ResourceState::Undefined);
    EXPECT_EQ(plan.barriers[0].dstState, duct::rhi::ResourceState::ColorAttachment);
    EXPECT_EQ(plan.barriers[1].beforePassIndex, 1U);
    EXPECT_EQ(plan.barriers[1].srcState, duct::rhi::ResourceState::ColorAttachment);
    EXPECT_EQ(plan.barriers[1].dstState, duct::rhi::ResourceState::ShaderRead);
    EXPECT_EQ(plan.barriers[2].resource, backbuffer);
    EXPECT_EQ(plan.barriers[2].beforePassIndex, 1U);
    EXPECT_EQ(plan.barriers[2].dstState, duct::rhi::ResourceState::ColorAttachment);
    EXPECT_EQ(plan.barriers[3].resource, backbuffer);
    EXPECT_EQ(plan.barriers[3].beforePassIndex, duct::frame_graph::kInvalidPassIndex);
    EXPECT_EQ(plan.barriers[3].dstState, duct::rhi::ResourceState::Present);
    EXPECT_EQ(plan.resources[0].lifetimeInterval.firstUsePassIndex, 0U);
    EXPECT_EQ(plan.resources[0].lifetimeInterval.lastUsePassIndex, 1U);
}

TEST(FrameGraph, ExecuteAppliesTextureBarriersBeforePassAndFinalState) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    auto outputDesc = MakeImportedTextureDesc(duct::frame_graph::FrameOutputKind::Viewport);
    outputDesc.outputPolicy = duct::frame_graph::FrameOutputPolicy::SameFrame;
    const auto output =
        builder.ImportTexture("viewport", duct::rhi::TextureHandle{44, 1}, outputDesc);
    std::vector<std::string> callbacks;

    ASSERT_TRUE(builder
                    .BeginPass("scene", duct::frame_graph::PassType::Graphics,
                               [&](ExecuteContext& ctx) {
                                   callbacks.push_back("scene");
                                   static_cast<MockCommandList&>(ctx.commandList)
                                       .events.push_back(MockCommandList::Event{.name = "scene"});
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(output, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());

    MockDevice device;
    MockCommandList cmdList;
    ASSERT_TRUE(graph.Execute(device, cmdList, {}).IsOk());

    ASSERT_EQ(callbacks.size(), 1U);
    EXPECT_EQ(callbacks[0], "scene");
    ASSERT_EQ(cmdList.events.size(), 3U);
    EXPECT_EQ(cmdList.events[0].name, "transition");
    EXPECT_EQ(cmdList.events[0].barrierKind, duct::rhi::ResourceBarrierKind::Texture);
    EXPECT_EQ(cmdList.events[0].target.kind, duct::rhi::RenderingAttachmentTargetKind::Texture);
    EXPECT_EQ(cmdList.events[0].target.texture, duct::rhi::TextureHandle(44, 1));
    EXPECT_EQ(cmdList.events[0].before, duct::rhi::ResourceState::Common);
    EXPECT_EQ(cmdList.events[0].after, duct::rhi::ResourceState::ColorAttachment);
    EXPECT_EQ(cmdList.events[1].name, "scene");
    EXPECT_EQ(cmdList.events[2].name, "transition");
    EXPECT_EQ(cmdList.events[2].target.texture, duct::rhi::TextureHandle(44, 1));
    EXPECT_EQ(cmdList.events[2].before, duct::rhi::ResourceState::ColorAttachment);
    EXPECT_EQ(cmdList.events[2].after, duct::rhi::ResourceState::ShaderRead);
}

TEST(FrameGraph, ShaderReadExitKeepsTheStageThatEnteredTheRead) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto texture = builder.ImportTexture("SampledColor", duct::rhi::TextureHandle{50, 1},
                                               MakeImportedTextureDesc());
    ASSERT_TRUE(
        builder.BeginPass("write", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(texture, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(
        builder.BeginPass("vertex_read", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(builder
                    .Read(texture, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::VertexShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(
        builder.BeginPass("write_again", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(texture, duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& barriers = planResult.Unwrap().get().barriers;
    const duct::frame_graph::Barrier* entered = nullptr;
    const duct::frame_graph::Barrier* left = nullptr;
    for (const auto& barrier : barriers) {
        if (barrier.resource != texture) {
            continue;
        }
        if (entered == nullptr && barrier.srcState == duct::rhi::ResourceState::ColorAttachment &&
            barrier.dstState == duct::rhi::ResourceState::ShaderRead) {
            entered = &barrier;
        }
        if (barrier.srcState == duct::rhi::ResourceState::ShaderRead &&
            barrier.dstState == duct::rhi::ResourceState::ColorAttachment) {
            left = &barrier;
        }
    }
    ASSERT_NE(entered, nullptr);
    ASSERT_NE(left, nullptr);
    EXPECT_EQ(entered->dstShaderReadStages, duct::rhi::ShaderStageMask::Vertex);
    EXPECT_EQ(left->srcShaderReadStages, duct::rhi::ShaderStageMask::Vertex);

    MockDevice device;
    MockCommandList cmdList;
    ASSERT_TRUE(graph.Execute(device, cmdList, {}).IsOk());
    const MockCommandList::Event* enteredEvent = nullptr;
    const MockCommandList::Event* leftEvent = nullptr;
    for (const auto& event : cmdList.events) {
        if (event.name != "transition" || event.target.texture != duct::rhi::TextureHandle{50, 1}) {
            continue;
        }
        if (enteredEvent == nullptr && event.before == duct::rhi::ResourceState::ColorAttachment &&
            event.after == duct::rhi::ResourceState::ShaderRead) {
            enteredEvent = &event;
        }
        if (event.before == duct::rhi::ResourceState::ShaderRead &&
            event.after == duct::rhi::ResourceState::ColorAttachment) {
            leftEvent = &event;
        }
    }
    ASSERT_NE(enteredEvent, nullptr);
    ASSERT_NE(leftEvent, nullptr);
    EXPECT_EQ(enteredEvent->shaderReadDstStages, duct::rhi::ShaderStageMask::Vertex);
    EXPECT_EQ(leftEvent->shaderReadSrcStages, duct::rhi::ShaderStageMask::Vertex);
}

TEST(FrameGraph, ShaderReadExitUnionsStagesUsedWhileTheStateStays) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto texture = builder.ImportTexture("SampledColor", duct::rhi::TextureHandle{51, 1},
                                               MakeImportedTextureDesc());
    ASSERT_TRUE(
        builder.BeginPass("write", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(texture, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(
        builder.BeginPass("vertex_read", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(builder
                    .Read(texture, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::VertexShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(
        builder.BeginPass("fragment_read", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(builder
                    .Read(texture, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(
        builder.BeginPass("write_again", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(texture, duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();
    const duct::frame_graph::Barrier* firstRead = nullptr;
    for (const auto& barrier : plan.barriers) {
        if (barrier.resource != texture)
            continue;
        EXPECT_NE(barrier.beforePassIndex, 2U);
        if (barrier.beforePassIndex == 1U)
            firstRead = &barrier;
    }
    ASSERT_NE(firstRead, nullptr);
    EXPECT_EQ(firstRead->srcState, duct::rhi::ResourceState::ColorAttachment);
    EXPECT_EQ(firstRead->dstState, duct::rhi::ResourceState::ShaderRead);
    EXPECT_EQ(firstRead->dstShaderReadStages,
              duct::rhi::ShaderStageMask::Vertex | duct::rhi::ShaderStageMask::Fragment);
    const duct::frame_graph::Barrier* left = nullptr;
    for (const auto& barrier : plan.barriers) {
        if (barrier.resource == texture &&
            barrier.srcState == duct::rhi::ResourceState::ShaderRead &&
            barrier.dstState == duct::rhi::ResourceState::ColorAttachment) {
            left = &barrier;
        }
    }
    ASSERT_NE(left, nullptr);
    EXPECT_EQ(left->srcShaderReadStages,
              duct::rhi::ShaderStageMask::Vertex | duct::rhi::ShaderStageMask::Fragment);

    MockDevice device;
    MockCommandList cmdList;
    ASSERT_TRUE(graph.Execute(device, cmdList, {}).IsOk());
    const MockCommandList::Event* leftEvent = nullptr;
    for (const auto& event : cmdList.events) {
        if (event.before == duct::rhi::ResourceState::ShaderRead &&
            event.after == duct::rhi::ResourceState::ColorAttachment) {
            leftEvent = &event;
        }
    }
    ASSERT_NE(leftEvent, nullptr);
    EXPECT_EQ(leftEvent->shaderReadSrcStages,
              duct::rhi::ShaderStageMask::Vertex | duct::rhi::ShaderStageMask::Fragment);
}

TEST(FrameGraph, ImportedShaderReadCarriesTheProducerScopeIntoTheNextGraph) {
    namespace fg = duct::frame_graph;
    using duct::rhi::ResourceState;
    using duct::rhi::ShaderStageMask;
    for (const auto reader :
         {fg::FrameAccessStage::FragmentShader, fg::FrameAccessStage::VertexShader}) {
        fg::Graph graph;
        auto desc = MakeImportedTextureDesc();
        desc.initialState = ResourceState::ShaderRead;
        desc.initialShaderReadStages = ShaderStageMask::Compute;
        auto& builder = graph.GetBuilder();
        const auto texture = builder.ImportTexture("Previous round", {52, 1}, desc);
        ASSERT_TRUE(
            builder
                .BeginPass("sample", fg::PassType::Graphics, OkCallback(), {.hasSideEffects = true})
                .IsOk());
        ASSERT_TRUE(
            builder.Read(texture, ResourceState::ShaderRead, reader, fg::FrameQueueIntent::Graphics)
                .IsOk());
        ASSERT_TRUE(graph.Compile().IsOk());
        MockDevice device;
        MockCommandList commands;
        ASSERT_TRUE(graph.Execute(device, commands, {}).IsOk());
        ASSERT_EQ(commands.events.size(), 1U);
        EXPECT_EQ(commands.events[0].before, ResourceState::ShaderRead);
        EXPECT_EQ(commands.events[0].after, ResourceState::ShaderRead);
        EXPECT_EQ(commands.events[0].shaderReadSrcStages, ShaderStageMask::Compute);
        EXPECT_EQ(commands.events[0].shaderReadDstStages, fg::ShaderReadStagesFor(reader));
    }
}

TEST(FrameGraph, ColorAttachmentWriteIsVisibleToComputeAndFragmentReaders) {
    namespace fg = duct::frame_graph;
    using duct::rhi::ResourceState;
    using duct::rhi::ShaderStageMask;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto texture = builder.CreateTexture(MakeTextureDesc());
    ASSERT_TRUE(texture.IsOk());
    const auto normal = texture.Unwrap();
    ASSERT_TRUE(builder.BeginPass("prepass", fg::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(normal, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    for (const auto stage :
         {fg::FrameAccessStage::ComputeShader, fg::FrameAccessStage::FragmentShader}) {
        const bool compute = stage == fg::FrameAccessStage::ComputeShader;
        ASSERT_TRUE(builder
                        .BeginPass(compute ? "compute" : "fragment",
                                   compute ? fg::PassType::Compute : fg::PassType::Graphics,
                                   OkCallback(), {.hasSideEffects = true})
                        .IsOk());
        ASSERT_TRUE(
            builder.Read(normal, ResourceState::ShaderRead, stage, fg::FrameQueueIntent::Graphics)
                .IsOk());
    }
    ASSERT_TRUE(graph.Compile().IsOk());
    const auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk());
    const auto& barriers = plan.Unwrap().get().barriers;
    EXPECT_EQ(std::ranges::count_if(barriers,
                                    [&](const auto& barrier) {
                                        return barrier.resource == normal &&
                                               barrier.dstState == ResourceState::ShaderRead;
                                    }),
              1);
    const auto transition = std::ranges::find_if(barriers, [&](const auto& barrier) {
        return barrier.resource == normal && barrier.srcState == ResourceState::ColorAttachment &&
               barrier.dstState == ResourceState::ShaderRead;
    });
    ASSERT_NE(transition, barriers.end());
    EXPECT_EQ(transition->dstShaderReadStages,
              ShaderStageMask::Compute | ShaderStageMask::Fragment);
}

TEST(FrameGraph, ExportedShaderReadIncludesTheNextReadersEvenIfTheLayoutAlreadyMatches) {
    namespace fg = duct::frame_graph;
    using duct::rhi::ResourceState;
    using duct::rhi::ShaderStageMask;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    auto desc = MakeImportedTextureDesc();
    desc.finalShaderReadStages = ShaderStageMask::Vertex | ShaderStageMask::Fragment;
    const auto texture = builder.ImportTexture("Produced atlas", {53, 1}, desc);
    ASSERT_TRUE(builder.BeginPass("write", fg::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(texture, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("compute_read", fg::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(texture, ResourceState::ShaderRead, fg::FrameAccessStage::ComputeShader,
                          fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList commands;
    ASSERT_TRUE(graph.Execute(device, commands, {}).IsOk());
    ASSERT_GE(commands.events.size(), 3U);
    const auto& exported = commands.events.back();
    EXPECT_EQ(exported.before, ResourceState::ShaderRead);
    EXPECT_EQ(exported.after, ResourceState::ShaderRead);
    EXPECT_EQ(exported.shaderReadSrcStages, ShaderStageMask::Compute);
    EXPECT_EQ(exported.shaderReadDstStages, ShaderStageMask::Vertex | ShaderStageMask::Fragment);
}

TEST(FrameGraph, OffscreenDepthExportsOnlyExplicitNextFrameReadersWithoutSameFrameReads) {
    namespace fg = duct::frame_graph;
    using namespace duct::rhi;
    constexpr auto readers = ShaderStageMask::Fragment | ShaderStageMask::Compute;
    for (const auto stages : {ShaderStageMask::None, readers}) {
        SCOPED_TRACE(static_cast<unsigned>(stages));
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        auto desc = MakeImportedTextureDesc();
        desc.format = Format::D32_SFloat;
        desc.usage = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled;
        desc.initialState = ResourceState::Common;
        desc.finalShaderReadStages = stages;
        const auto depth = builder.ImportTexture("persistent depth", {54, 1}, desc);
        ASSERT_TRUE(builder.BeginPass("clear depth", fg::PassType::Graphics, OkCallback()).IsOk());
        ASSERT_TRUE(builder.SetDepthAttachment(depth, LoadOp::Clear, StoreOp::Store).IsOk());
        const auto compiled = graph.Compile();
        ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
        const auto plan = graph.GetCompilePlan();
        ASSERT_TRUE(plan.IsOk());
        const auto& barriers = plan.Unwrap().get().barriers;
        const auto final = std::ranges::find_if(barriers, [&](const auto& barrier) {
            return barrier.resource == depth && barrier.beforePassIndex == fg::kInvalidPassIndex;
        });
        if (stages == ShaderStageMask::None) {
            EXPECT_EQ(final, barriers.end());
        } else {
            ASSERT_NE(final, barriers.end());
            EXPECT_EQ(final->srcState, ResourceState::DepthWrite);
            EXPECT_EQ(final->dstState, ResourceState::ShaderRead);
            EXPECT_EQ(final->dstShaderReadStages, readers);
        }
    }
}

TEST(FrameGraph, ImportedShaderReadRejectsAnEmptyProducerScope) {
    duct::frame_graph::Graph graph;
    auto desc = MakeImportedTextureDesc();
    desc.initialState = duct::rhi::ResourceState::ShaderRead;
    desc.initialShaderReadStages = duct::rhi::ShaderStageMask::None;
    graph.GetBuilder().ImportTexture("Missing visibility", {54, 1}, desc);
    EXPECT_TRUE(graph.Compile().IsErr());
}

TEST(FrameGraph, ExecuteAppliesImportedBufferBarriersThroughBatchedResourceTransitions) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    auto bufferDesc = MakeBufferDesc();
    bufferDesc.importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner;
    bufferDesc.lifetime = duct::frame_graph::FrameResourceLifetime::ImportedPersistent;
    const auto buffer =
        builder.ImportBuffer("history_buffer", duct::rhi::BufferHandle(7, 1), bufferDesc);

    ASSERT_TRUE(builder
                    .BeginPass("write_buffer", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(buffer, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());

    MockDevice device;
    MockCommandList cmdList;
    ASSERT_TRUE(graph.Execute(device, cmdList, {}).IsOk());

    ASSERT_EQ(cmdList.events.size(), 1U);
    EXPECT_EQ(cmdList.events[0].barrierKind, duct::rhi::ResourceBarrierKind::Buffer);
    EXPECT_EQ(cmdList.events[0].buffer, duct::rhi::BufferHandle(7, 1));
    EXPECT_EQ(cmdList.events[0].before, duct::rhi::ResourceState::Common);
    EXPECT_EQ(cmdList.events[0].after, duct::rhi::ResourceState::ShaderWrite);
}

TEST(FrameGraph, TransientBufferBarrierFailsExplicitlyWhenPhysicalBackingIsAbsent) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto buffer = builder.CreateBuffer(MakeBufferDesc()).Unwrap();

    ASSERT_TRUE(builder
                    .BeginPass("write_buffer", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(buffer, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());

    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList, {});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("physical buffer handle"),
              std::string::npos);
    EXPECT_NE(graph.GetLastDebugDump().text.find("physical buffer handle"), std::string::npos);
    EXPECT_NE(graph.GetLastDebugDump().text.find("write_buffer"), std::string::npos);
}

TEST(FrameGraph, ExecuteBarrierResolutionFailureLeavesNoPartiallyEmittedBatch) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto imported = builder.ImportBuffer("FrameConstants", duct::rhi::BufferHandle{31, 1},
                                               MakeImportedBufferDesc());
    const auto transient = builder.CreateBuffer(MakeBufferDesc()).Unwrap();
    bool failingPassExecuted = false;

    ASSERT_TRUE(builder
                    .BeginPass("write_imported", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(imported, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_transient", duct::frame_graph::PassType::Compute,
                               [&](ExecuteContext&) {
                                   failingPassExecuted = true;
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(transient, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());

    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList, {});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("physical buffer handle"),
              std::string::npos);
    EXPECT_FALSE(failingPassExecuted);
    // The first pass's resolvable barrier batch was emitted; the failing pass's batch resolved
    // none of its barriers and must not emit a partial transition.
    EXPECT_EQ(cmdList.events.size(), 1U);
    EXPECT_EQ(cmdList.events[0].buffer, (duct::rhi::BufferHandle{31, 1}));
    EXPECT_NE(graph.GetLastDebugDump().text.find("write_transient"), std::string::npos);
}

TEST(FrameGraph, ExecuteAppliesPresentationBarriersBeforePassAndFinalPresent) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto backbuffer = ImportPrimaryPresentationTarget(builder).Unwrap();

    ASSERT_TRUE(builder
                    .BeginPass("present", duct::frame_graph::PassType::Graphics,
                               [](ExecuteContext& ctx) {
                                   static_cast<MockCommandList&>(ctx.commandList)
                                       .events.push_back(MockCommandList::Event{.name = "present"});
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());

    MockDevice device;
    MockCommandList cmdList;
    ASSERT_TRUE(graph.Execute(device, cmdList, {}).IsOk());

    ASSERT_EQ(cmdList.events.size(), 3U);
    EXPECT_EQ(cmdList.events[0].target.kind,
              duct::rhi::RenderingAttachmentTargetKind::PresentationTarget);
    EXPECT_EQ(cmdList.events[0].target.presentationTarget, MakePrimaryPresentationTarget());
    EXPECT_EQ(cmdList.events[0].before, duct::rhi::ResourceState::Present);
    EXPECT_EQ(cmdList.events[0].after, duct::rhi::ResourceState::ColorAttachment);
    EXPECT_EQ(cmdList.events[1].name, "present");
    EXPECT_EQ(cmdList.events[2].target.kind,
              duct::rhi::RenderingAttachmentTargetKind::PresentationTarget);
    EXPECT_EQ(cmdList.events[2].target.presentationTarget, MakePrimaryPresentationTarget());
    EXPECT_EQ(cmdList.events[2].before, duct::rhi::ResourceState::ColorAttachment);
    EXPECT_EQ(cmdList.events[2].after, duct::rhi::ResourceState::Present);
}

TEST(FrameGraph, ExecuteRejectsLiveTransientTextureBarrierWithoutPhysicalResource) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto transient = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    bool executed = false;
    ASSERT_TRUE(builder
                    .BeginPass("transient_output", duct::frame_graph::PassType::Graphics,
                               [&](ExecuteContext&) {
                                   executed = true;
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(transient, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());

    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList, {});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("physical texture"), std::string::npos);
    EXPECT_FALSE(executed);
}

TEST(FrameGraph, ReusedTransientPhysicalStateReplacesLogicalUndefinedBarrierSource) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto transient = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("reuse_transient_output", duct::frame_graph::PassType::Graphics,
                               OkCallback(), {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(transient, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());

    duct::frame_graph::Physicalization physicalization;
    physicalization.textureHandles.emplace(transient, duct::rhi::TextureHandle{71, 3});
    physicalization.initialStates.emplace(transient, duct::rhi::ResourceState::ShaderRead);

    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList, physicalization);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_EQ(cmdList.events.size(), 1U);
    EXPECT_EQ(cmdList.events[0].before, duct::rhi::ResourceState::ShaderRead);
    EXPECT_EQ(cmdList.events[0].after, duct::rhi::ResourceState::ColorAttachment);
}

TEST(FrameGraph, CompileProducesConservativeNoReuseAliasPolicy) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_second", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    EXPECT_EQ(plan.aliasPlan.policy, duct::frame_graph::AliasPolicy::ConservativeNoReuse);
    ASSERT_EQ(plan.aliasPlan.allocations.size(), 2U);
    EXPECT_EQ(plan.aliasPlan.allocations[0].resource, first);
    EXPECT_EQ(plan.aliasPlan.allocations[0].allocationIndex, 0U);
    EXPECT_FALSE(plan.aliasPlan.allocations[0].aliasesPhysicalMemory);
    EXPECT_EQ(plan.aliasPlan.allocations[0].aliasGroupIndex,
              duct::frame_graph::kInvalidResourceIndex);
    EXPECT_EQ(plan.aliasPlan.allocations[1].resource, second);
    EXPECT_EQ(plan.aliasPlan.allocations[1].allocationIndex, 1U);
    EXPECT_FALSE(plan.aliasPlan.allocations[1].aliasesPhysicalMemory);
    EXPECT_EQ(plan.aliasPlan.allocations[1].aliasGroupIndex,
              duct::frame_graph::kInvalidResourceIndex);
}

TEST(FrameGraph, TransientReadBeforeWriteFailsWithDebugDump) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto texture = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(
        builder.BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(builder
                    .Read(texture, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    const auto result = graph.Compile();

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(std::string(result.GetError().Message()).find("read before write"),
              std::string::npos);
    EXPECT_NE(graph.GetLastDebugDump().text.find("sample"), std::string::npos);
    EXPECT_NE(graph.GetLastDebugDump().text.find("read before write"), std::string::npos);
}

TEST(FrameGraph, VolumeShapeSurvivesTransientAndHistoryCompilation) {
    namespace fg = duct::frame_graph;
    using namespace duct::rhi;
    fg::Graph graph;
    auto& b = graph.GetBuilder();
    fg::TextureDesc desc{.width = 17,
                         .height = 9,
                         .depth = 5,
                         .mipLevels = 3,
                         .dimension = TextureDimension::Texture3D,
                         .usage = TextureUsage::Storage | TextureUsage::Sampled,
                         .format = Format::R16G16B16A16_SFloat};
    desc.arrayLayers = 2;
    EXPECT_TRUE(b.CreateTexture(desc).IsErr());
    desc.arrayLayers = 1;
    const auto volume = b.CreateTexture(desc);
    ASSERT_TRUE(volume.IsOk()) << volume.GetError().Message();
    desc.importedOwnership = fg::ImportedResourceOwnership::ExternalOwner;
    const auto history = b.ImportHistoryTexture("volume_history", TextureHandle{21, 1}, desc,
                                                {.initialized = true,
                                                 .initialState = ResourceState::ShaderRead,
                                                 .lastProducedFrameSerial = 1});
    ASSERT_TRUE(
        b.BeginPass("produce_volume", fg::PassType::Compute, OkCallback(), {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(b.Read(history, ResourceState::ShaderRead, fg::FrameAccessStage::ComputeShader,
                       fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(b.Write(volume.Unwrap(), ResourceState::ShaderWrite,
                        fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                    .IsOk());
    const auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    const auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_EQ(plan.Unwrap().get().resources.size(), 2U);
    for (const auto& record : plan.Unwrap().get().resources) {
        EXPECT_EQ(record.dimension, TextureDimension::Texture3D);
        EXPECT_EQ(record.depth, 5U);
        EXPECT_EQ(record.mipLevels, 3U);
    }
}

TEST(FrameGraph, HistoryTextureReadRequiresInitializedProducerState) {
    duct::frame_graph::Graph graph;
    auto desc = MakeTextureDesc();
    desc.importedOwnership = duct::frame_graph::ImportedResourceOwnership::ExternalOwner;
    desc.extentSerial = 11;
    const auto history = graph.GetBuilder().ImportHistoryTexture(
        "taa_history", duct::rhi::TextureHandle{21, 1}, desc,
        duct::frame_graph::HistoryResourceDesc{
            .initialized = true,
            .initialState = duct::rhi::ResourceState::ShaderRead,
            .lastProducedFrameSerial = 10,
            .lastProducedExtentSerial = 11,
        });
    ASSERT_TRUE(
        graph.GetBuilder()
            .BeginPass("sample_history", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .Read(history, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();
    ASSERT_EQ(plan.resources.size(), 1U);
    EXPECT_EQ(plan.resources[0].kind, duct::frame_graph::ResourceKind::HistoryTexture);
    EXPECT_TRUE(plan.resources[0].historyInitialized);
    EXPECT_EQ(plan.resources[0].initialState, duct::rhi::ResourceState::ShaderRead);

    duct::frame_graph::Graph uninitializedGraph;
    const auto uninitialized = uninitializedGraph.GetBuilder().ImportHistoryTexture(
        "taa_history", duct::rhi::TextureHandle{22, 1}, desc,
        duct::frame_graph::HistoryResourceDesc{});
    ASSERT_TRUE(
        uninitializedGraph.GetBuilder()
            .BeginPass("sample_history", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(uninitializedGraph.GetBuilder()
                    .Read(uninitialized, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto uninitializedResult = uninitializedGraph.Compile();

    ASSERT_TRUE(uninitializedResult.IsErr());
    EXPECT_NE(std::string(uninitializedResult.GetError().Message()).find("initialized history"),
              std::string::npos);

    duct::frame_graph::Graph staleGraph;
    const auto stale = staleGraph.GetBuilder().ImportHistoryTexture(
        "taa_history", duct::rhi::TextureHandle{23, 1}, desc,
        duct::frame_graph::HistoryResourceDesc{
            .initialized = true,
            .initialState = duct::rhi::ResourceState::ShaderRead,
            .lastProducedFrameSerial = 10,
            .lastProducedExtentSerial = 10,
        });
    ASSERT_TRUE(
        staleGraph.GetBuilder()
            .BeginPass("sample_history", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(staleGraph.GetBuilder()
                    .Read(stale, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    auto staleResult = staleGraph.Compile();

    ASSERT_TRUE(staleResult.IsErr());
    EXPECT_NE(std::string(staleResult.GetError().Message()).find("stale history"),
              std::string::npos);
}

TEST(FrameGraph, HistoryFirstWriteUsesDeclaredStateWithoutAProducer) {
    using namespace duct;
    namespace fg = frame_graph;
    fg::Graph graph;
    auto desc = MakeTextureDesc();
    desc.usage = rhi::TextureUsage::Storage | rhi::TextureUsage::Sampled;
    desc.importedOwnership = fg::ImportedResourceOwnership::ExternalOwner;
    auto& builder = graph.GetBuilder();
    const auto history = builder.ImportHistoryTexture(
        "AO history", rhi::TextureHandle{21, 1}, desc,
        {.initialized = false, .initialState = rhi::ResourceState::Common});
    ASSERT_TRUE(builder
                    .BeginPass("seed_history", fg::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(history, rhi::ResourceState::ShaderWrite,
                           fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    const auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk());
    const auto* resource = fg::FindResourceRecord(plan.Unwrap().get(), history);
    ASSERT_NE(resource, nullptr);
    EXPECT_FALSE(resource->historyInitialized);
    EXPECT_EQ(resource->initialState, rhi::ResourceState::Common);
}

TEST(FrameGraph, UnusedOutputPassIsCulledButSideEffectAndPresentPassesRemainExecutable) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto unused = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto backbuffer = ImportPrimaryPresentationTarget(builder).Unwrap();
    std::vector<std::string> executed;
    ASSERT_TRUE(builder
                    .BeginPass("unused_output", duct::frame_graph::PassType::Graphics,
                               [&](ExecuteContext&) {
                                   executed.push_back("unused_output");
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(unused, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("side_effect", duct::frame_graph::PassType::Compute,
                               [&](ExecuteContext&) {
                                   executed.push_back("side_effect");
                                   return duct::Result<void>::Ok();
                               },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("present", duct::frame_graph::PassType::Graphics,
                               [&](ExecuteContext&) {
                                   executed.push_back("present");
                                   return duct::Result<void>::Ok();
                               })
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();
    ASSERT_EQ(plan.culling.size(), 3U);
    EXPECT_EQ(plan.culling[0].reason, duct::frame_graph::PassCullReason::UnusedOutputs);
    EXPECT_EQ(plan.culling[1].reason, duct::frame_graph::PassCullReason::ExplicitSideEffect);
    EXPECT_EQ(plan.culling[2].reason, duct::frame_graph::PassCullReason::PresentOutput);
    ASSERT_EQ(plan.execution.passes.size(), 2U);

    MockDevice device;
    MockCommandList cmdList;
    ASSERT_TRUE(graph.Execute(device, cmdList, {}).IsOk());
    ASSERT_EQ(executed.size(), 2U);
    EXPECT_EQ(executed[0], "side_effect");
    EXPECT_EQ(executed[1], "present");
}

TEST(FrameGraph, BatchesKeepIndependentPassesAndJoinReadersOfOnePhysicalImport) {
    namespace fg = duct::frame_graph;
    using namespace duct::rhi;
    using enum fg::FrameAccessStage;
    using QueueIntent = fg::FrameQueueIntent;
    GpuQueueClass gfx = GpuQueueClass::Graphics;
    GpuQueueClass comp = GpuQueueClass::Compute;
    GpuQueueClass transfer = GpuQueueClass::Copy;
    QueueTopology topology;
    topology.actual = {gfx, comp, transfer};
    topology.channels[1].compute = true;
    topology.channels[2].copy = true;

    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const fg::BufferDesc desc{.sizeBytes = 256,
                              .usage = BufferUsage::Storage | BufferUsage::TransferDst,
                              .initialState = ResourceState::ShaderRead,
                              .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                              .lifetime = fg::FrameResourceLifetime::ImportedPersistent};
    const auto main = builder.ImportBuffer("main view", BufferHandle{7, 3}, desc);
    const auto second = builder.ImportBuffer("second view", BufferHandle{7, 3}, desc);

    ASSERT_TRUE(builder.BeginPass("early graphics", fg::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(builder.Read(main, ResourceState::ShaderRead, FragmentShader, QueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(
        builder.BeginPass("compute", fg::PassType::Compute, OkCallback(), {.preferredQueue = comp})
            .IsOk());
    ASSERT_TRUE(builder.Read(second, ResourceState::ShaderRead, ComputeShader, QueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("copy after reads", fg::PassType::Copy, OkCallback(),
                               {.hasSideEffects = true, .preferredQueue = transfer})
                    .IsOk());
    ASSERT_TRUE(builder.Write(main, ResourceState::CopyDst, Transfer, QueueIntent::Copy).IsOk());
    ASSERT_TRUE(builder.BeginPass("late graphics", fg::PassType::Graphics, OkCallback()).IsOk());
    ASSERT_TRUE(
        builder.Read(second, ResourceState::ShaderRead, FragmentShader, QueueIntent::Graphics)
            .IsOk());
    ASSERT_TRUE(builder.BeginPass("graphics tail", fg::PassType::Graphics, OkCallback()).IsOk());

    ASSERT_TRUE(graph.Compile(topology).IsOk());
    const auto& plan = graph.GetCompilePlan().Unwrap().get().queuePlan;
    ASSERT_EQ(plan.batches.size(), 4U);
    EXPECT_FALSE(fg::HappensBefore(plan, 0, 1));
    EXPECT_FALSE(fg::HappensBefore(plan, 1, 0));
    EXPECT_TRUE(fg::HappensBefore(plan, 0, 2));
    EXPECT_TRUE(fg::HappensBefore(plan, 1, 2));
    EXPECT_TRUE(fg::HappensBefore(plan, 2, 3));
    EXPECT_EQ(plan.passBatches[3], plan.passBatches[4]);
    EXPECT_FALSE(std::ranges::any_of(plan.syncPoints,
                                     [](const auto& point) { return point.beforePassIndex == 1; }));

    // Exclusive ownership adds the read/read edge; forced folding removes queue batches.
    topology.exclusiveQueueOwnership = true;
    ASSERT_TRUE(graph.Compile(topology).IsOk());
    EXPECT_TRUE(fg::HappensBefore(graph.GetCompilePlan().Unwrap().get().queuePlan, 0, 1));
    ASSERT_TRUE(graph.Compile().IsOk());
    EXPECT_TRUE(graph.GetCompilePlan().Unwrap().get().queuePlan.batches.empty());
}

TEST(FrameGraph, QueueExportPublishesOnlyAfterTheLastReaderSubmits) {
    namespace fg = duct::frame_graph;
    using namespace duct::rhi;
    using enum fg::FrameAccessStage;
    using QueueIntent = fg::FrameQueueIntent;

    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto table =
        builder.ImportBuffer("cluster table", BufferHandle{7, 3},
                             {.sizeBytes = 256,
                              .usage = BufferUsage::Storage | BufferUsage::TransferDst,
                              .initialState = ResourceState::Common,
                              .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                              .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    ASSERT_TRUE(
        builder.BeginPass("shadow", fg::PassType::Graphics, OkCallback(), {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("local copy", fg::PassType::Copy, OkCallback(),
                               {.preferredQueue = GpuQueueClass::Compute})
                    .IsOk());
    ASSERT_TRUE(
        builder.Write(table, ResourceState::CopyDst, Transfer, QueueIntent::Compute).IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("cluster", fg::PassType::Compute, OkCallback(),
                               {.preferredQueue = GpuQueueClass::Compute})
                    .IsOk());
    ASSERT_TRUE(builder.ReadWriteStorage(table).IsOk());
    ASSERT_TRUE(
        builder.BeginPass("fog", fg::PassType::Compute, OkCallback(), {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(builder.Read(table, ResourceState::ShaderRead, ComputeShader, QueueIntent::Graphics)
                    .IsOk());
    std::optional<fg::SubmittedQueueRelease> returned;
    builder.ExportBufferOwnership({.resource = table,
                                   .destination = GpuQueueClass::Compute,
                                   .state = ResourceState::CopyDst,
                                   .onSubmitted = [&](auto release) { returned = release; }});

    QueueTopology topology;
    topology.actual[QueueIndex(GpuQueueClass::Compute)] = GpuQueueClass::Compute;
    topology.channels[QueueIndex(GpuQueueClass::Compute)].compute = true;
    topology.channels[QueueIndex(GpuQueueClass::Compute)].copy = true;
    topology.exclusiveQueueOwnership = true;
    ASSERT_TRUE(graph.Compile(topology).IsOk());
    const auto& plan = graph.GetCompilePlan().Unwrap().get().queuePlan;
    ASSERT_EQ(plan.batches.size(), 3U);
    EXPECT_EQ(plan.passBatches[1], plan.passBatches[2]);
    EXPECT_FALSE(fg::HappensBefore(plan, plan.passBatches[2], plan.passBatches[0]));
    EXPECT_TRUE(fg::HappensBefore(plan, plan.passBatches[2], plan.passBatches[3]));
    MockDevice device;
    MockCommandList list;
    ASSERT_TRUE(graph.ExecuteBatch(device, plan.passBatches[3], list, {}).IsOk());
    EXPECT_FALSE(returned);
    ASSERT_TRUE(
        graph.NotifyBatchSubmitted(plan.passBatches[2], {GpuQueueClass::Compute, 5, 1}).IsOk());
    EXPECT_FALSE(returned);
    const QueuePoint graphics{GpuQueueClass::Graphics, 9, 1};
    ASSERT_TRUE(graph.NotifyBatchSubmitted(plan.passBatches[3], graphics).IsOk());
    ASSERT_TRUE(returned);
    EXPECT_EQ(FrontierAt(returned->point), FrontierAt(graphics));
    EXPECT_EQ(returned->before, ResourceState::ShaderRead);
    EXPECT_EQ(returned->after, ResourceState::CopyDst);
}

TEST(FrameGraph, QueueHazardProducesSyncPlan) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto buffer = builder.CreateBuffer(MakeBufferDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("compute_write", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.preferredQueue = duct::rhi::GpuQueueClass::Compute})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(buffer, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("graphics_read", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(buffer, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    using duct::rhi::GpuQueueClass;
    duct::rhi::QueueTopology topology;
    topology.actual[1] = GpuQueueClass::Compute;
    topology.channels[1].compute = true;
    ASSERT_TRUE(graph.Compile(topology).IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    ASSERT_EQ(plan.queuePlan.batches.size(), 2U);
    EXPECT_EQ(plan.queuePlan.batches[0].queue, GpuQueueClass::Compute);
    EXPECT_EQ(plan.queuePlan.batches[1].predecessors, std::vector<std::uint32_t>{0});
    ASSERT_EQ(plan.queuePlan.syncPoints.size(), 1U);
    EXPECT_EQ(plan.queuePlan.syncPoints[0].resource, buffer);
    EXPECT_EQ(plan.queuePlan.syncPoints[0].producerBatch, 0U);
    EXPECT_EQ(plan.queuePlan.syncPoints[0].consumerBatch, 1U);
    EXPECT_EQ(plan.queuePlan.syncPoints[0].before, duct::rhi::ResourceState::ShaderWrite);
    EXPECT_EQ(plan.queuePlan.syncPoints[0].after, duct::rhi::ResourceState::ShaderRead);
    EXPECT_EQ(plan.queuePlan.syncPoints[0].srcQueue, duct::frame_graph::FrameQueueIntent::Compute);
    EXPECT_EQ(plan.queuePlan.syncPoints[0].dstQueue, duct::frame_graph::FrameQueueIntent::Graphics);

    MockDevice device;
    MockCommandList cmdList;
    auto execute = graph.Execute(device, cmdList, {});

    ASSERT_TRUE(execute.IsErr());
    EXPECT_EQ(execute.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(execute.GetError().Message()).find("queue sync"), std::string::npos);
}

TEST(FrameGraph, AccelerationStructureBuildReadBarrierAndScratchLifetimeAreValidated) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto accel =
        builder.CreateAccelerationStructure({.sizeBytes = 8192, .debugName = "TLAS"}).Unwrap();
    const auto scratch =
        builder.CreateScratchBuffer({.sizeBytes = 4096, .debugName = "TLAS_scratch"}).Unwrap();
    ASSERT_TRUE(
        builder.BeginPass("build_tlas", duct::frame_graph::PassType::Compute, OkCallback()).IsOk());
    ASSERT_TRUE(builder.BuildAccelerationStructure(accel, scratch).IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("trace", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .ReadAccelerationStructure(accel,
                                               duct::frame_graph::FrameAccessStage::ComputeShader,
                                               duct::frame_graph::FrameQueueIntent::Compute)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    const auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();
    ASSERT_EQ(plan.accelerationStructureBarriers.size(), 1U);
    EXPECT_EQ(plan.accelerationStructureBarriers[0].resource, accel);
    EXPECT_EQ(plan.accelerationStructureBarriers[0].scratch, scratch);
    ASSERT_EQ(plan.barriers.size(), 3U);
    EXPECT_EQ(plan.barriers[0].dstState, duct::rhi::ResourceState::AccelerationStructureBuild);
    EXPECT_EQ(plan.barriers[0].dstState, duct::rhi::ResourceState::AccelerationStructureBuild);
    EXPECT_EQ(plan.barriers[1].resource, scratch);
    EXPECT_EQ(plan.barriers[1].dstState, duct::rhi::ResourceState::AccelerationStructureScratch);
    EXPECT_EQ(plan.barriers[1].dstState, duct::rhi::ResourceState::AccelerationStructureScratch);
    EXPECT_EQ(plan.barriers[2].srcState, duct::rhi::ResourceState::AccelerationStructureBuild);
    EXPECT_EQ(plan.barriers[2].dstState, duct::rhi::ResourceState::AccelerationStructureRead);
    EXPECT_EQ(plan.barriers[2].dstState, duct::rhi::ResourceState::AccelerationStructureRead);
    EXPECT_EQ(plan.resources[1].lifetimeInterval.firstUsePassIndex, 0U);
    EXPECT_EQ(plan.resources[1].lifetimeInterval.lastUsePassIndex, 0U);
    EXPECT_EQ(plan.resources[1].bufferUsage, duct::rhi::BufferUsage::AccelerationStructureScratch |
                                                 duct::rhi::BufferUsage::DeviceAddressable);
    EXPECT_EQ(plan.resources[1].memoryUsage, duct::rhi::MemoryUsage::GpuOnly);

    duct::frame_graph::Graph invalidGraph;
    auto& invalidBuilder = invalidGraph.GetBuilder();
    auto invalidScratch =
        invalidBuilder.CreateScratchBuffer({.sizeBytes = 0, .debugName = "bad_scratch"});
    ASSERT_TRUE(invalidScratch.IsErr());
    EXPECT_NE(std::string(invalidScratch.GetError().Message()).find("ScratchBuffer"),
              std::string::npos);

    duct::frame_graph::Graph wrongKindGraph;
    auto& wrongKindBuilder = wrongKindGraph.GetBuilder();
    const auto notAccelerationStructure =
        wrongKindBuilder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto validScratch =
        wrongKindBuilder.CreateScratchBuffer({.sizeBytes = 4096, .debugName = "TLAS_scratch"})
            .Unwrap();
    ASSERT_TRUE(
        wrongKindBuilder.BeginPass("build_tlas", duct::frame_graph::PassType::Compute, OkCallback())
            .IsOk());
    ASSERT_TRUE(
        wrongKindBuilder.BuildAccelerationStructure(notAccelerationStructure, validScratch).IsOk());

    auto wrongKindResult = wrongKindGraph.Compile();

    ASSERT_TRUE(wrongKindResult.IsErr());
    EXPECT_NE(
        std::string(wrongKindResult.GetError().Message()).find("acceleration-structure resource"),
        std::string::npos);
}

TEST(FrameGraph, ReimportsBuiltTlasForReadWithoutTransientStorageOrASecondBuild) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const duct::rhi::AccelerationStructureHandle tlas{1, 9};
    const duct::frame_graph::AccelerationStructureResourceDesc desc{
        .sizeBytes = 4096,
        .initialState = duct::rhi::ResourceState::AccelerationStructureRead,
        .initialReadStages = duct::rhi::ShaderStageMask::Compute};
    const auto imported = builder.ImportAccelerationStructure("TLAS", tlas, desc);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto alias = builder.ImportAccelerationStructure("TLAS", tlas, desc);
    ASSERT_TRUE(alias.IsOk()) << alias.GetError().Message();
    EXPECT_EQ(alias.Unwrap(), imported.Unwrap());
    ASSERT_TRUE(builder
                    .BeginPass("Trace", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .ReadAccelerationStructure(imported.Unwrap(),
                                               duct::frame_graph::FrameAccessStage::ComputeShader,
                                               duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    const auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    const auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    EXPECT_EQ(plan.Unwrap().get().resources.size(), 1U);
    EXPECT_TRUE(plan.Unwrap().get().barriers.empty());
    EXPECT_TRUE(plan.Unwrap().get().aliasPlan.allocations.empty());
}

TEST(FrameGraph, ExternalAsBuildWriteIsSynchronizedAcrossGraphs) {
    using namespace duct;
    frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto tlas = builder.ImportAccelerationStructure(
        "Built TLAS", {1, 9},
        {.sizeBytes = 4096, .initialState = rhi::ResourceState::AccelerationStructureBuild});
    ASSERT_TRUE(tlas.IsOk()) << FormatError(tlas.GetError());
    ASSERT_TRUE(builder
                    .BeginPass("Trace", frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .ReadAccelerationStructure(tlas.Unwrap(),
                                               frame_graph::FrameAccessStage::ComputeShader,
                                               frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    const auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << FormatError(compiled.GetError());
    const auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk());
    const auto& barriers = plan.Unwrap().get().barriers;
    ASSERT_EQ(barriers.size(), 1U);
    EXPECT_EQ(barriers.front().resource, tlas.Unwrap());
    EXPECT_EQ(barriers.front().srcState, rhi::ResourceState::AccelerationStructureBuild);
    EXPECT_EQ(barriers.front().dstState, rhi::ResourceState::AccelerationStructureRead);
    EXPECT_EQ(barriers.front().dstShaderReadStages, rhi::ShaderStageMask::Compute);
    EXPECT_TRUE(plan.Unwrap().get().aliasPlan.allocations.empty());
}

TEST(FrameGraph, AccelerationStructureBarrierFailsExplicitlyWhenPhysicalBackingIsAbsent) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto accel =
        builder.CreateAccelerationStructure({.sizeBytes = 8192, .debugName = "TLAS"}).Unwrap();
    const auto scratch =
        builder.CreateScratchBuffer({.sizeBytes = 4096, .debugName = "TLAS_scratch"}).Unwrap();

    ASSERT_TRUE(builder
                    .BeginPass("build_tlas", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder.BuildAccelerationStructure(accel, scratch).IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());

    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList, {});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(
        std::string(result.GetError().Message()).find("physical acceleration-structure handle"),
        std::string::npos);
}

// ── Physicalization planner tests ──────────────────────────────────────────

TEST(Physicalization, NonOverlappingTexturesShareAliasGroup) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_second", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();
    EXPECT_EQ(physPlan.policy, duct::frame_graph::AliasPolicy::PhysicalAliasingEnabled);
    ASSERT_EQ(physPlan.blocks.size(), 1U);
    EXPECT_EQ(physPlan.blocks[0].members.size(), 2U);
    ASSERT_EQ(physPlan.placements.size(), 2U);
    EXPECT_EQ(physPlan.placements[0].blockIndex, 0U);
    EXPECT_EQ(physPlan.placements[1].blockIndex, 0U);
    EXPECT_TRUE(physPlan.placements[0].aliasesPhysicalMemory);
    EXPECT_TRUE(physPlan.placements[1].aliasesPhysicalMemory);
}

TEST(Physicalization, OverlappingTexturesDoNotShareAliasGroup) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    // Pass 0: produce first (color attachment) with side effects — keeps the pass live.
    ASSERT_TRUE(builder
                    .BeginPass("produce_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    // Pass 1: read first AND produce second — both textures are live in this pass, so their
    // lifetimes overlap and they cannot share an alias group.
    ASSERT_TRUE(builder
                    .BeginPass("use_first_produce_second", duct::frame_graph::PassType::Graphics,
                               OkCallback(), {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(first, duct::rhi::ResourceState::ShaderRead,
                          duct::frame_graph::FrameAccessStage::FragmentShader,
                          duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();
    // Overlapping lifetimes may pack into one block at separate offsets.
    ASSERT_EQ(physPlan.placements.size(), 2U);
    EXPECT_TRUE(physPlan.handoffs.empty());
    EXPECT_NE(physPlan.placements[0].offset, physPlan.placements[1].offset);
    for (const auto& alloc : physPlan.placements) {
        EXPECT_FALSE(alloc.aliasesPhysicalMemory);
    }
}

TEST(Physicalization, IndependentComputeReaderPreventsOverlappingPlacementUntilGraphicsJoinsIt) {
    namespace fg = duct::frame_graph;
    using namespace duct::rhi;
    using Stage = fg::FrameAccessStage;
    using Queue = fg::FrameQueueIntent;

    QueueTopology topology;
    topology.actual[QueueIndex(GpuQueueClass::Compute)] = GpuQueueClass::Compute;
    topology.channels[QueueIndex(GpuQueueClass::Compute)].compute = true;

    for (const bool joinCompute : {false, true}) {
        SCOPED_TRACE(joinCompute);
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        auto sampledAttachment = MakeTextureDesc();
        sampledAttachment.usage = sampledAttachment.usage | TextureUsage::Sampled;
        const auto first = builder.CreateTexture(sampledAttachment).Unwrap();
        const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
        const auto completion =
            builder.ImportBuffer("compute results", BufferHandle{13, 1},
                                 {.sizeBytes = 256,
                                  .usage = BufferUsage::Storage,
                                  .initialState = ResourceState::ShaderRead,
                                  .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                                  .lifetime = fg::FrameResourceLifetime::ImportedPersistent});

        ASSERT_TRUE(builder.BeginPass("clear first", fg::PassType::Graphics, OkCallback()).IsOk());
        ASSERT_TRUE(builder.SetColorAttachment(first, LoadOp::Clear, StoreOp::Store).IsOk());
        ASSERT_TRUE(
            builder
                .BeginPass("consume first", fg::PassType::Compute, OkCallback(),
                           {.hasSideEffects = true, .preferredQueue = GpuQueueClass::Compute})
                .IsOk());
        ASSERT_TRUE(
            builder.Read(first, ResourceState::ShaderRead, Stage::ComputeShader, Queue::Compute)
                .IsOk());
        ASSERT_TRUE(
            builder
                .Write(completion, ResourceState::ShaderWrite, Stage::ComputeShader, Queue::Compute)
                .IsOk());
        ASSERT_TRUE(builder
                        .BeginPass("clear second", fg::PassType::Graphics, OkCallback(),
                                   {.hasSideEffects = true})
                        .IsOk());
        if (joinCompute)
            ASSERT_TRUE(builder
                            .Read(completion, ResourceState::ShaderRead, Stage::FragmentShader,
                                  Queue::Graphics)
                            .IsOk());
        ASSERT_TRUE(builder.SetColorAttachment(second, LoadOp::Clear, StoreOp::Store).IsOk());
        ASSERT_TRUE(graph.Compile(topology).IsOk());
        const auto& compile = graph.GetCompilePlan().Unwrap().get();
        ASSERT_FALSE(compile.queuePlan.batches.empty());
        EXPECT_EQ(fg::HappensBefore(compile.queuePlan, 1, 2), joinCompute);

        MockDevice device;
        auto result = fg::BuildPhysicalizationPlan(compile, device, {});
        ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        const auto& placed = result.Unwrap();
        ASSERT_EQ(placed.blocks.size(), 1U);
        ASSERT_EQ(placed.placements.size(), 2U);
        EXPECT_EQ(placed.placements[0].offset == placed.placements[1].offset, joinCompute);
        ASSERT_EQ(placed.handoffs.size(), joinCompute ? 1U : 0U);
        if (joinCompute) {
            EXPECT_EQ(placed.handoffs[0].beforeResources, std::vector{first});
            EXPECT_EQ(placed.handoffs[0].afterResource, second);
            EXPECT_EQ(placed.handoffs[0].activationPass, 2U);
        }
    }
}

TEST(Physicalization, RhiMergeRejectionSplitsAliasGroup) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_second", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    // Give the two textures incompatible Vulkan masks so MergePlacedRequirements rejects the union.
    device.SetBackend(duct::rhi::Backend::Vulkan);
    int callCount = 0;
    device.SetTextureMaskProvider(
        [&callCount](const duct::rhi::TextureDesc&, duct::rhi::GpuMemoryDomain) {
            ++callCount;
            return callCount == 1 ? std::uint32_t{0b0010} : std::uint32_t{0b0001};
        });

    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();
    // RHI merge rejected → two sole-occupant groups instead of one shared group.
    EXPECT_GE(physPlan.blocks.size(), 2U);
    bool sawRhiRejectionReason = false;
    for (const auto& group : physPlan.blocks) {
        EXPECT_EQ(group.members.size(), 1U);
        if (std::string_view(group.rejectionReason ? group.rejectionReason : "")
                .find("memoryTypeBits") != std::string::npos) {
            sawRhiRejectionReason = true;
        }
    }
    EXPECT_TRUE(sawRhiRejectionReason)
        << "A sole-occupant group split by an RHI merge rejection must carry the device's reason";
    const auto dump = duct::frame_graph::BuildDebugDump(plan, {}, &physPlan);
    EXPECT_NE(dump.text.find("rejected:"), std::string::npos);
    EXPECT_NE(dump.text.find("memoryTypeBits"), std::string::npos);
}

TEST(Physicalization, BudgetExceededFailsWithDiagnostic) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto tex = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_tex", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder.SetColorAttachment(tex, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    budget.transientBudgetBytes = 1; // impossibly small
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(std::string(result.GetError().Message()).find("budget exceeded"), std::string::npos);

    // Without a configured static limit the layout can be built. Per-frame budget
    // admission belongs to Physicalize, after the retired pool entries are known.
    budget.transientBudgetBytes = 0;
    auto dynamic = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(dynamic.IsOk()) << dynamic.GetError().Message();
    ASSERT_FALSE(dynamic.Unwrap().blocks.empty());
}

TEST(Physicalization, FullOverwriteCannotInitializeANativeColorAttachmentByUavWrite) {
    namespace fg = duct::frame_graph;
    using namespace duct::rhi;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto target =
        builder.CreateTexture({.width = 16,
                               .height = 16,
                               .usage = TextureUsage::ColorAttachment | TextureUsage::Storage,
                               .format = Format::R8G8B8A8_UNorm});
    ASSERT_TRUE(target.IsOk());
    ASSERT_TRUE(builder.BeginPass("compute", fg::PassType::Compute, OkCallback()).IsOk());
    const auto write =
        builder.Write(target.Unwrap(), ResourceState::ShaderWrite,
                      fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics, true);
    ASSERT_TRUE(write.IsErr());
    EXPECT_TRUE(builder.GetDeclarations().back().uses.empty());
}

TEST(Physicalization, AliasingDisabledProducesSoleOccupantGroups) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_second", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = false;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();
    EXPECT_EQ(physPlan.policy, duct::frame_graph::AliasPolicy::ConservativeNoReuse);
    for (const auto& group : physPlan.blocks) {
        EXPECT_EQ(group.members.size(), 1U);
    }
    for (const auto& alloc : physPlan.placements) {
        EXPECT_FALSE(alloc.aliasesPhysicalMemory);
    }
}

TEST(Physicalization, CulledPassDoesNotExtendAliasGrouping) {
    // A pass that writes to a texture but whose output is never consumed gets culled. The
    // surviving texture's lifetime interval must reflect only live passes, so it can alias with
    // another texture whose lifetime is in a different live pass range.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto culledTex = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto survivor = builder.CreateTexture(MakeTextureDesc()).Unwrap();

    // Pass 0: writes culledTex (output unused → culled). Mark side-effect-free.
    ASSERT_TRUE(
        builder.BeginPass("produce_culled", duct::frame_graph::PassType::Graphics, OkCallback())
            .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(culledTex, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    // Pass 1: writes survivor with side effects (kept).
    ASSERT_TRUE(builder
                    .BeginPass("produce_survivor", duct::frame_graph::PassType::Graphics,
                               OkCallback(), {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(survivor, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    // Verify pass 0 was culled.
    bool pass0Culled = false;
    for (const auto& diag : plan.culling) {
        if (diag.passIndex == 0 &&
            diag.reason == duct::frame_graph::PassCullReason::UnusedOutputs) {
            pass0Culled = true;
        }
    }
    EXPECT_TRUE(pass0Culled);

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    // culledTex should have no lifetime interval (no live use) and thus not appear in the plan.
    const auto& physPlan = result.Unwrap();
    for (const auto& alloc : physPlan.placements) {
        EXPECT_NE(alloc.resource, culledTex);
    }
}

// ── Alias initialization enforcement ────────────────────────────────────────

TEST(Physicalization, ClearLoadOpAllowsAliasing) {
    // Two non-overlapping color-attachment textures with LoadOp::Clear both prove their first
    // use fully initializes the backing range, so they can share an alias group.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_second", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();
    ASSERT_EQ(physPlan.blocks.size(), 1U);
    EXPECT_EQ(physPlan.blocks[0].members.size(), 2U);
    for (const auto& alloc : physPlan.placements) {
        EXPECT_TRUE(alloc.aliasesPhysicalMemory);
    }
}

TEST(Physicalization, LoadLoadOpRejectsAliasing) {
    // A color attachment with LoadOp::Load does NOT prove initialization — it reads prior
    // content. Two such resources cannot share an alias group even if lifetimes don't overlap.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("load_second", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    // LoadOp::Load reads prior content — no initialization proof.
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();
    // Load preserves its own bytes and can only share the block at a separate offset.
    ASSERT_EQ(physPlan.placements.size(), 2U);
    EXPECT_TRUE(physPlan.handoffs.empty());
    EXPECT_NE(physPlan.placements[0].offset, physPlan.placements[1].offset);
    for (const auto& alloc : physPlan.placements) {
        EXPECT_FALSE(alloc.aliasesPhysicalMemory);
    }
}

TEST(Physicalization, LoadFirstThenClearSecondDoesNotAlias) {
    // Alias eligibility is a property of every member in the group, not only the candidate being
    // inserted. A Load first-use member cannot become aliasable just because a later member clears.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto loadFirst = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto clearSecond = builder.CreateTexture(MakeTextureDesc()).Unwrap();

    ASSERT_TRUE(builder
                    .BeginPass("load_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(loadFirst, duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(builder
                    .BeginPass("clear_second", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(clearSecond, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();

    ASSERT_EQ(physPlan.placements.size(), 2U);
    EXPECT_TRUE(physPlan.handoffs.empty());
    EXPECT_NE(physPlan.placements[0].offset, physPlan.placements[1].offset);
    for (const auto& alloc : physPlan.placements) {
        EXPECT_FALSE(alloc.aliasesPhysicalMemory);
    }
}

TEST(Physicalization, GenericWriteDoesNotProveFullOverwrite) {
    // A generic Write use (not a color/depth attachment with clear/discard) cannot prove it
    // fully overwrites the backing range. The planner must reject aliasing for such resources.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    auto desc = MakeTextureDesc();
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.usage = desc.usage | duct::rhi::TextureUsage::Storage;
    const auto first = builder.CreateTexture(desc).Unwrap();
    const auto second = builder.CreateTexture(desc).Unwrap();
    // Pass 0: clear first (safe init).
    ASSERT_TRUE(builder
                    .BeginPass("clear_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    // Pass 1: generic Write to second (no full-overwrite proof).
    ASSERT_TRUE(builder
                    .BeginPass("write_second", duct::frame_graph::PassType::Compute, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Write(second, duct::rhi::ResourceState::ShaderWrite,
                           duct::frame_graph::FrameAccessStage::ComputeShader,
                           duct::frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();
    // second's first use is a generic Write → Uninitialized → cannot alias.
    // Space can still be shared by a non-overlapping placement.
    ASSERT_EQ(physPlan.placements.size(), 2U);
    EXPECT_TRUE(physPlan.handoffs.empty());
    EXPECT_NE(physPlan.placements[0].offset, physPlan.placements[1].offset);
    for (const auto& alloc : physPlan.placements) {
        EXPECT_FALSE(alloc.aliasesPhysicalMemory);
    }
}

TEST(Physicalization, DontCareLoadOpAllowsAliasing) {
    // LoadOp::DontCare declares the backing range content is discarded — safe for aliasing.
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto first = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    const auto second = builder.CreateTexture(MakeTextureDesc()).Unwrap();
    ASSERT_TRUE(builder
                    .BeginPass("write_first", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
            .IsOk());
    ASSERT_TRUE(builder
                    .BeginPass("write_second", duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(
        builder.SetColorAttachment(second, duct::rhi::LoadOp::DontCare, duct::rhi::StoreOp::Store)
            .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    MockDevice device;
    duct::frame_graph::TransientBudgetInput budget{};
    budget.enableAliasing = true;
    auto result = duct::frame_graph::BuildPhysicalizationPlan(plan, device, budget);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& physPlan = result.Unwrap();
    ASSERT_EQ(physPlan.blocks.size(), 1U);
    EXPECT_EQ(physPlan.blocks[0].members.size(), 2U);
    for (const auto& alloc : physPlan.placements) {
        EXPECT_TRUE(alloc.aliasesPhysicalMemory);
    }
}

} // namespace

TEST(FrameGraph, ExecutionOwnerKeepsRecordedCallbackAliveUntilReset) {
    duct::frame_graph::Graph graph;
    auto owner = std::make_shared<int>(42);
    std::weak_ptr<int> weak = owner;
    int observed = 0;
    ASSERT_TRUE(graph.RetainExecutionOwner(owner).IsOk());
    ASSERT_TRUE(
        graph.GetBuilder()
            .BeginPass("borrowed_callback", duct::frame_graph::PassType::Graphics,
                       [borrow = owner.get(), &observed](duct::frame_graph::ExecuteContext&) {
                           observed = *borrow;
                           return duct::Result<void>::Ok();
                       },
                       {.hasSideEffects = true})
            .IsOk());
    owner.reset();
    EXPECT_FALSE(weak.expired());
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList commands;
    ASSERT_TRUE(graph.Execute(device, commands, {}).IsOk());
    EXPECT_EQ(observed, 42);
    graph.Reset();
    EXPECT_TRUE(weak.expired());
}

TEST(FrameGraph, TimingOwnerScopeRestoresOnFailureAndMetadataFollowsLivePasses) {
    using duct::profiler::Owner;
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    ASSERT_TRUE(
        builder.BeginPass("scene", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    const auto buildPreview = [&]() -> duct::Result<void> {
        auto preview = builder.WithDefaultOwner(Owner::Editor);
        DUCT_TRY(builder.BeginPass("preview", duct::frame_graph::PassType::Graphics, OkCallback()));
        {
            auto nested = builder.WithDefaultOwner(Owner::Scene);
            DUCT_TRY(
                builder.BeginPass("nested", duct::frame_graph::PassType::Graphics, OkCallback()));
        }
        DUCT_TRY(builder.BeginPass("explicit", duct::frame_graph::PassType::Graphics, OkCallback(),
                                   {.owner = Owner::Scene}));
        DUCT_TRY(builder.BeginPass("editor", duct::frame_graph::PassType::Graphics, OkCallback()));
        const auto unused = builder.CreateTexture(MakeTextureDesc()).Unwrap();
        DUCT_TRY(builder.BeginPass("culled", duct::frame_graph::PassType::Graphics, OkCallback()));
        DUCT_TRY(builder.SetColorAttachment(unused, duct::rhi::LoadOp::Clear,
                                            duct::rhi::StoreOp::Store));
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "view build failed",
                                       duct::ErrorSubsystem::Rendering);
    };
    EXPECT_TRUE(buildPreview().IsErr());
    ASSERT_TRUE(
        builder.BeginPass("after", duct::frame_graph::PassType::Graphics, OkCallback()).IsOk());
    const auto& declarations = builder.GetDeclarations();
    ASSERT_EQ(declarations.size(), 7U);
    EXPECT_EQ(declarations[0].owner, Owner::Scene);
    EXPECT_EQ(declarations[1].owner, Owner::Editor);
    EXPECT_EQ(declarations[2].owner, Owner::Scene);
    EXPECT_EQ(declarations[3].owner, Owner::Scene);
    EXPECT_EQ(declarations[4].owner, Owner::Editor);
    EXPECT_EQ(declarations[6].owner, Owner::Scene);
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList commands;
    std::vector<duct::frame_graph::PassTimingMetadata> metadata;
    bool truncated = false;
    duct::frame_graph::PassTimestamps timestamps{
        .pool = {0, 1}, .passLimit = 6, .passes = &metadata, .truncated = &truncated};
    ASSERT_TRUE(graph.Execute(device, commands, {}, &timestamps).IsOk());
    ASSERT_EQ(metadata.size(), 6U);
    EXPECT_FALSE(truncated);
    EXPECT_EQ(metadata[5].name, "after");
    EXPECT_EQ(metadata[5].owner, Owner::Scene);
    metadata.clear();
    timestamps.passLimit = 5;
    ASSERT_TRUE(graph.Execute(device, commands, {}, &timestamps).IsOk());
    ASSERT_EQ(metadata.size(), 5U);
    EXPECT_TRUE(truncated);
    EXPECT_EQ(metadata[0].name, "scene");
    EXPECT_EQ(metadata[1].name, "preview");
    EXPECT_EQ(metadata[1].owner, Owner::Editor);
    EXPECT_EQ(metadata[2].name, "nested");
    EXPECT_EQ(metadata[3].name, "explicit");
    EXPECT_EQ(metadata[4].name, "editor");
}

TEST(FrameGraph, DisplayNameMetadataOwnsRegistrationAndRestoresViewContextAfterFailure) {
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    std::string label = "Scene color";
    const auto buildPreview = [&]() -> duct::Result<void> {
        auto names = builder.WithDisplayNamePrefix("Thumbnail");
        DUCT_TRY(builder.BeginPass("scene_color/editor.thumbnail.preview",
                                   duct::frame_graph::PassType::Graphics, OkCallback(),
                                   {.displayName = label}));
        {
            auto nested = builder.WithDisplayNamePrefix("Nested");
            DUCT_TRY(builder.BeginPass("nested", duct::frame_graph::PassType::Graphics,
                                       OkCallback(), {.displayName = "Tonemap"}));
        }
        DUCT_TRY(builder.BeginPass("unnamed", duct::frame_graph::PassType::Graphics, OkCallback()));
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "view build failed",
                                       duct::ErrorSubsystem::Rendering);
    };
    EXPECT_TRUE(buildPreview().IsErr());
    label.assign("reused input");
    ASSERT_TRUE(builder
                    .BeginPass("scene_color/editor.viewport.0",
                               duct::frame_graph::PassType::Graphics, OkCallback(),
                               {.displayName = "Scene color"})
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList commands;
    std::vector<duct::frame_graph::PassTimingMetadata> metadata;
    duct::frame_graph::PassTimestamps timestamps{
        .pool = {0, 1}, .passLimit = 64, .passes = &metadata};
    ASSERT_TRUE(graph.Execute(device, commands, {}, &timestamps).IsOk());
    graph.Reset();
    ASSERT_EQ(metadata.size(), 4U);
    EXPECT_EQ(metadata[0].name, "scene_color/editor.thumbnail.preview");
    EXPECT_EQ(metadata[0].displayName, "Thumbnail · Scene color");
    EXPECT_EQ(metadata[1].displayName, "Nested · Tonemap");
    EXPECT_EQ(metadata[2].displayName, "unnamed");
    EXPECT_EQ(metadata[3].displayName, "Scene color");
}

TEST(FrameGraph, ImportedBufferExportsToItsOwnerStateWithoutAReadyPass) {
    using namespace duct;
    frame_graph::Graph graph;
    auto desc = MakeBufferDesc();
    desc.initialState = rhi::ResourceState::CopySrc;
    desc.finalState = rhi::ResourceState::CopySrc;
    desc.usage = rhi::BufferUsage::TransferSrc | rhi::BufferUsage::TransferDst;
    desc.importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner;
    desc.lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent;
    const auto buffer = graph.GetBuilder().ImportBuffer("atlas mirror", {1, 1}, desc);
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("write mirror", frame_graph::PassType::Copy, OkCallback(),
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .Write(buffer, rhi::ResourceState::CopyDst,
                           frame_graph::FrameAccessStage::Transfer,
                           frame_graph::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    const auto plan = graph.GetCompilePlan();
    ASSERT_TRUE(plan.IsOk());
    ASSERT_EQ(plan.Unwrap().get().passes.size(), 1U);
    const auto& barriers = plan.Unwrap().get().barriers;
    ASSERT_EQ(barriers.size(), 2U);
    EXPECT_EQ(barriers.back().srcState, rhi::ResourceState::CopyDst);
    EXPECT_EQ(barriers.back().dstState, rhi::ResourceState::CopySrc);
    EXPECT_EQ(barriers.back().beforePassIndex, frame_graph::kInvalidPassIndex);
}

TEST(FrameGraph, ReadOnlyMipCopySourceReturnsToShaderReadWithoutADraw) {
    using namespace duct;
    namespace fg = frame_graph;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    const auto image =
        builder.ImportTexture("published mips", rhi::TextureHandle{3, 1},
                              {.width = 8,
                               .height = 8,
                               .mipLevels = 4,
                               .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc,
                               .format = rhi::Format::BC7_UNorm,
                               .initialState = rhi::ResourceState::ShaderRead,
                               .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                               .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                               .outputKind = fg::FrameOutputKind::Offscreen,
                               .outputPolicy = fg::FrameOutputPolicy::SameFrame,
                               .finalShaderReadStages = rhi::ShaderStageMask::Fragment});
    ASSERT_TRUE(
        builder.BeginPass("copy", fg::PassType::Copy, OkCallback(), {.hasSideEffects = true})
            .IsOk());
    ASSERT_TRUE(builder
                    .Read(image, rhi::ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                          fg::FrameQueueIntent::Graphics)
                    .IsOk());
    auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << FormatError(compiled.GetError());
    const auto& barriers = graph.GetCompilePlan().Unwrap().get().barriers;
    ASSERT_EQ(barriers.size(), 2U);
    EXPECT_EQ(barriers.front().srcState, rhi::ResourceState::ShaderRead);
    EXPECT_EQ(barriers.front().dstState, rhi::ResourceState::CopySrc);
    EXPECT_EQ(barriers.back().srcState, rhi::ResourceState::CopySrc);
    EXPECT_EQ(barriers.back().dstState, rhi::ResourceState::ShaderRead);
}

TEST(FrameGraph, ConsecutiveCopyWritesNeedAMemoryDependencyWithoutALayoutChange) {
    using namespace duct;
    for (bool buffer : {false, true}) {
        frame_graph::Graph graph;
        auto& b = graph.GetBuilder();
        frame_graph::ResourceHandle target;
        if (buffer) {
            auto desc = MakeBufferDesc();
            desc.initialState = rhi::ResourceState::Common;
            desc.importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner;
            desc.lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent;
            target = b.ImportBuffer("mirror", {1, 1}, desc);
        } else {
            auto desc = MakeTextureDesc();
            desc.initialState = rhi::ResourceState::ShaderRead;
            desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
            desc.importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner;
            desc.lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent;
            desc.outputKind = frame_graph::FrameOutputKind::Offscreen;
            desc.outputPolicy = frame_graph::FrameOutputPolicy::SameFrame;
            target = b.ImportTexture("atlas", {1, 1}, desc);
        }
        for (std::uint32_t copy = 0; copy < 2; ++copy) {
            ASSERT_TRUE(b.BeginPass(std::to_string(copy), frame_graph::PassType::Copy, OkCallback(),
                                    {.hasSideEffects = true})
                            .IsOk());
            ASSERT_TRUE(b.Write(target, rhi::ResourceState::CopyDst,
                                frame_graph::FrameAccessStage::Transfer,
                                frame_graph::FrameQueueIntent::Graphics)
                            .IsOk());
        }
        ASSERT_TRUE(graph.Compile().IsOk());
        const auto plan = graph.GetCompilePlan();
        ASSERT_TRUE(plan.IsOk());
        EXPECT_TRUE(std::ranges::any_of(plan.Unwrap().get().barriers,
                                        [](const auto& barrier) {
                                            return barrier.beforePassIndex == 1 &&
                                                   barrier.srcState ==
                                                       rhi::ResourceState::CopyDst &&
                                                   barrier.dstState == rhi::ResourceState::CopyDst;
                                        }))
            << "resource kind=" << (buffer ? "buffer" : "texture");
    }
}

TEST(Physicalization, RejectsOverflowInTotalLogicalBytes) {
    namespace fg = duct::frame_graph;
    namespace rhi = duct::rhi;
    fg::Graph graph;
    auto& builder = graph.GetBuilder();
    auto first = builder.CreateBuffer(
        {.sizeBytes = std::uint64_t{1} << 63, .usage = rhi::BufferUsage::Storage});
    auto second = builder.CreateBuffer(
        {.sizeBytes = std::uint64_t{1} << 63, .usage = rhi::BufferUsage::Storage});
    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(second.IsOk());
    ASSERT_TRUE(
        builder
            .BeginPass("write both", fg::PassType::Compute, OkCallback(), {.hasSideEffects = true})
            .IsOk());
    for (const auto resource : {first.Unwrap(), second.Unwrap()})
        ASSERT_TRUE(builder
                        .Write(resource, rhi::ResourceState::ShaderWrite,
                               fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                        .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    auto result = fg::BuildPhysicalizationPlan(graph.GetCompilePlan().Unwrap().get(), device, {});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("overflow"), std::string_view::npos);
}
