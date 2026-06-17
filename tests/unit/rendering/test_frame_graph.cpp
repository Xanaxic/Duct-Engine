#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace {

class MockCommandList final : public duct::rhi::RHICommandList {
  public:
    auto Begin() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto End() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto BeginRendering(const duct::rhi::RenderingInfo&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto EndRendering() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto SetPipeline(duct::rhi::PipelineHandle) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetViewport(const duct::rhi::Viewport&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetScissor(const duct::rhi::ScissorRect&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetVertexBuffer(duct::rhi::BufferHandle, std::uint64_t) -> duct::Result<void> override {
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
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "not implemented");
    }
    auto DrawIndexed(std::uint32_t, std::uint32_t, std::uint32_t, std::int32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "not implemented");
    }
    auto PushConstants(duct::rhi::PipelineHandle, duct::rhi::ShaderStageMask, std::uint32_t,
                       std::span<const std::byte>) -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "not implemented");
    }
};

using duct::frame_graph::ExecuteContext;
using duct::tests::rendering::MockDevice;

auto OkCallback() -> duct::frame_graph::ExecuteCallback {
    return [](ExecuteContext&) { return duct::Result<void>::Ok(); };
}

auto MakeTextureDesc() -> duct::frame_graph::FrameGraphTextureDesc {
    return duct::frame_graph::FrameGraphTextureDesc{
        .width = 1280,
        .height = 720,
        .format = duct::rhi::Format::B8G8R8A8_SRGB,
        .debugName = "test_texture",
    };
}

TEST(FrameGraph, BeginPassRejectsEmptyName) {
    duct::frame_graph::FrameGraph graph;

    auto result = graph.GetBuilder().BeginPass("", duct::frame_graph::PassType::Graphics,
                                               OkCallback());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, BeginPassRejectsNullCallback) {
    duct::frame_graph::FrameGraph graph;

    auto result =
        graph.GetBuilder().BeginPass("no_callback", duct::frame_graph::PassType::Graphics, {});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, CompileEmptyGraphCreatesEmptyPlan) {
    duct::frame_graph::FrameGraph graph;

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetMessage();
    EXPECT_TRUE(plan.Unwrap().get().passes.empty());
    EXPECT_TRUE(plan.Unwrap().get().resources.empty());
}

TEST(FrameGraph, GetCompilePlanBeforeCompileFails) {
    duct::frame_graph::FrameGraph graph;

    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsErr());
    EXPECT_EQ(plan.GetError(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, CompileSingleBuilderPassCreatesPlan) {
    duct::frame_graph::FrameGraph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("single", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetMessage();
    ASSERT_EQ(plan.Unwrap().get().passes.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().passes[0].name, "single");
    EXPECT_EQ(plan.Unwrap().get().passes[0].type, duct::frame_graph::PassType::Graphics);
}

TEST(FrameGraph, CompileDuplicateNameFails) {
    duct::frame_graph::FrameGraph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("duplicate", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("duplicate", duct::frame_graph::PassType::Compute, OkCallback())
                    .IsOk());

    auto result = graph.Compile();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ExecuteWithoutCompileFails) {
    duct::frame_graph::FrameGraph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    MockDevice device;
    MockCommandList cmdList;

    auto result = graph.Execute(device, cmdList);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ExecuteCompiledEmptyGraph) {
    duct::frame_graph::FrameGraph graph;
    ASSERT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;

    auto result = graph.Execute(device, cmdList);

    EXPECT_TRUE(result.IsOk());
}

TEST(FrameGraph, ExecuteSinglePass) {
    duct::frame_graph::FrameGraph graph;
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

    EXPECT_TRUE(graph.Execute(device, cmdList).IsOk());
    EXPECT_TRUE(executed);
}

TEST(FrameGraph, ExecuteMultiplePassesInPlanOrder) {
    duct::frame_graph::FrameGraph graph;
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

    EXPECT_TRUE(graph.Execute(device, cmdList).IsOk());
    ASSERT_EQ(order.size(), 3U);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 3);
}

TEST(FrameGraph, ExecuteStopsAtFirstFailureAndReportsPassName) {
    duct::frame_graph::FrameGraph graph;
    bool secondExecuted = false;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("fail_pass", duct::frame_graph::PassType::Graphics,
                               [](ExecuteContext&) {
                                   return duct::Result<void>::Err(duct::ErrorCode::DeviceLost,
                                                                  "device lost");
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

    auto result = graph.Execute(device, cmdList);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::DeviceLost);
    EXPECT_TRUE(!secondExecuted);
    EXPECT_NE(std::string(result.GetMessage()).find("fail_pass"), std::string::npos);
}

TEST(FrameGraph, MutationAfterCompileInvalidatesPlanAndExecute) {
    duct::frame_graph::FrameGraph graph;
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
    EXPECT_TRUE(graph.Execute(device, cmdList).IsErr());
}

TEST(FrameGraph, ResetClearsCompiledPlan) {
    duct::frame_graph::FrameGraph graph;
    ASSERT_TRUE(graph.GetBuilder()
                    .BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());

    graph.Reset();

    EXPECT_TRUE(graph.GetCompilePlan().IsErr());
}

TEST(FrameGraph, ReadWriteAndAttachmentWithoutActivePassFail) {
    duct::frame_graph::FrameGraphBuilder builder;

    EXPECT_TRUE(builder.Read(0, duct::rhi::ResourceState::ShaderRead).IsErr());
    EXPECT_TRUE(builder.Write(0, duct::rhi::ResourceState::ColorAttachment).IsErr());
    EXPECT_TRUE(builder.SetColorAttachment(0, duct::rhi::LoadOp::Clear,
                                           duct::rhi::StoreOp::Store)
                    .IsErr());
}

TEST(FrameGraph, BackbufferHandleRequiresExplicitImport) {
    duct::frame_graph::FrameGraphBuilder builder;
    ASSERT_TRUE(builder.BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());

    auto result = builder.Read(0, duct::rhi::ResourceState::ShaderRead);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(std::string(result.GetMessage()).find("test"), std::string::npos);
    EXPECT_NE(std::string(result.GetMessage()).find("Read"), std::string::npos);
    EXPECT_NE(std::string(result.GetMessage()).find("0"), std::string::npos);
}

TEST(FrameGraph, ImportedBackbufferCanBeReferencedByPlan) {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    const auto backbuffer = builder.ImportBackbuffer("backbuffer");
    ASSERT_EQ(backbuffer, 0U);
    ASSERT_TRUE(builder.BeginPass("present", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(builder.SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear,
                                           duct::rhi::StoreOp::Store)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetMessage();
    ASSERT_EQ(plan.Unwrap().get().resources.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].handle, backbuffer);
    EXPECT_EQ(plan.Unwrap().get().resources[0].kind,
              duct::frame_graph::FrameGraphResourceKind::ImportedBackbuffer);
    ASSERT_EQ(plan.Unwrap().get().passes.size(), 1U);
    EXPECT_EQ(duct::frame_graph::GetColorAttachments(plan.Unwrap().get().passes[0]).size(), 1U);
}

TEST(FrameGraph, ImportedTextureCanBeReferencedByPlan) {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    const auto texture = duct::rhi::TextureHandle{41, 7};
    const auto imported = builder.ImportTexture("SceneColor", texture, MakeTextureDesc());
    ASSERT_NE(imported, duct::frame_graph::kInvalidResourceHandle);
    ASSERT_TRUE(builder.BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(builder.Read(imported, duct::rhi::ResourceState::ShaderRead).IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetMessage();
    ASSERT_EQ(plan.Unwrap().get().resources.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].handle, imported);
    EXPECT_EQ(plan.Unwrap().get().resources[0].kind,
              duct::frame_graph::FrameGraphResourceKind::ImportedTexture);
    EXPECT_EQ(plan.Unwrap().get().resources[0].name, "SceneColor");
    EXPECT_EQ(plan.Unwrap().get().resources[0].texture, texture);
    EXPECT_EQ(plan.Unwrap().get().resources[0].lastReaderPassIndex, 0U);
}

TEST(FrameGraph, DepthAttachmentAppearsInCompilePlan) {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto depthDesc = MakeTextureDesc();
    depthDesc.format = duct::rhi::Format::D32_SFloat;
    depthDesc.debugName = "SceneDepth";
    const auto depth =
        builder.ImportTexture("SceneDepth", duct::rhi::TextureHandle{42, 1}, depthDesc);
    ASSERT_TRUE(builder.BeginPass("scene_color", duct::frame_graph::PassType::Graphics,
                                  OkCallback())
                    .IsOk());
    ASSERT_TRUE(builder.SetDepthAttachment(depth, duct::rhi::LoadOp::Clear,
                                           duct::rhi::StoreOp::DontCare)
                    .IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetMessage();
    ASSERT_EQ(plan.Unwrap().get().passes.size(), 1U);
    const auto& uses = plan.Unwrap().get().passes[0].uses;
    ASSERT_EQ(uses.size(), 1U);
    EXPECT_EQ(uses[0].kind, duct::frame_graph::FrameGraphUseKind::DepthAttachment);
    EXPECT_EQ(uses[0].resource, depth);
    EXPECT_EQ(uses[0].state, duct::rhi::ResourceState::DepthWrite);
    EXPECT_EQ(plan.Unwrap().get().resources[0].firstWriterPassIndex, 0U);
}

TEST(FrameGraph, TextureReadAccessAppearsInCompilePlan) {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    const auto texture = builder.CreateTexture(MakeTextureDesc());
    ASSERT_TRUE(builder.BeginPass("sample", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(builder.Read(texture, duct::rhi::ResourceState::ShaderRead).IsOk());

    ASSERT_TRUE(graph.Compile().IsOk());
    auto plan = graph.GetCompilePlan();

    ASSERT_TRUE(plan.IsOk()) << plan.GetMessage();
    ASSERT_EQ(plan.Unwrap().get().resources.size(), 1U);
    EXPECT_EQ(plan.Unwrap().get().resources[0].handle, texture);
    EXPECT_EQ(plan.Unwrap().get().resources[0].kind,
              duct::frame_graph::FrameGraphResourceKind::TransientTexture);
    const auto reads = duct::frame_graph::GetReads(plan.Unwrap().get().passes[0]);
    ASSERT_EQ(reads.size(), 1U);
    EXPECT_EQ(reads[0].resource, texture);
    EXPECT_EQ(plan.Unwrap().get().resources[0].lastReaderPassIndex, 0U);
}

TEST(FrameGraph, InvalidTextureDescFailsCompile) {
    duct::frame_graph::FrameGraph graph;
    auto invalid = MakeTextureDesc();
    invalid.width = 0;
    graph.GetBuilder().CreateTexture(invalid);

    auto result = graph.Compile();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ReadRejectsInvalidState) {
    duct::frame_graph::FrameGraphBuilder builder;
    const auto texture = builder.CreateTexture(MakeTextureDesc());
    ASSERT_TRUE(builder.BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());

    auto result = builder.Read(texture, duct::rhi::ResourceState::Undefined);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, SamePassConflictingResourceAccessFailsFast) {
    duct::frame_graph::FrameGraphBuilder builder;
    const auto texture = builder.CreateTexture(MakeTextureDesc());
    ASSERT_TRUE(builder.BeginPass("test", duct::frame_graph::PassType::Graphics, OkCallback())
                    .IsOk());
    ASSERT_TRUE(builder.Read(texture, duct::rhi::ResourceState::ShaderRead).IsOk());

    auto result = builder.Write(texture, duct::rhi::ResourceState::ColorAttachment);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetMessage()).find("test"), std::string::npos);
    EXPECT_NE(std::string(result.GetMessage()).find("Write"), std::string::npos);
}

TEST(FrameGraph, ResourceHandleConstantIsInvalidSentinel) {
    EXPECT_EQ(duct::frame_graph::kInvalidResourceHandle, 0xFFFFFFFFU);
}

} // namespace
