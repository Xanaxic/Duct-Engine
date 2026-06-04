#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>
#include <span>
#include <string>
#include <vector>

namespace {

// Minimal mock RHICommandList for unit testing.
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
    auto BindDescriptorSet(std::uint32_t, duct::rhi::PipelineHandle, duct::rhi::DescriptorSetHandle)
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

// --- Tests ---

TEST(FrameGraph, AddPassReturnsIncreasingHandle) {
    duct::frame_graph::FrameGraph graph;
    auto h0 = graph.AddPass(
        {.name = "pass0", .type = duct::frame_graph::PassType::Graphics, .execute = nullptr});
    auto h1 = graph.AddPass(
        {.name = "pass1", .type = duct::frame_graph::PassType::Compute, .execute = nullptr});
    auto h2 = graph.AddPass(
        {.name = "pass2", .type = duct::frame_graph::PassType::Copy, .execute = nullptr});
    EXPECT_TRUE(h0 == 0);
    EXPECT_TRUE(h1 == 1);
    EXPECT_TRUE(h2 == 2);
}

TEST(FrameGraph, CompileEmptyGraph) {
    duct::frame_graph::FrameGraph graph;
    auto result = graph.Compile();
    EXPECT_TRUE(result.IsOk());
}

TEST(FrameGraph, CompileSinglePass) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "single", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    EXPECT_TRUE(result.IsOk());
}

TEST(FrameGraph, CompileMultiplePasses) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "gbuffer",
                   .type = duct::frame_graph::PassType::Graphics,
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    graph.AddPass({.name = "lighting",
                   .type = duct::frame_graph::PassType::Compute,
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    graph.AddPass({.name = "tonemap",
                   .type = duct::frame_graph::PassType::Graphics,
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    EXPECT_TRUE(result.IsOk());
}

TEST(FrameGraph, CompileDuplicateNameFails) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "duplicate", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    graph.AddPass(
        {.name = "duplicate", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, CompileEmptyNameFails) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, CompileNullCallbackFails) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "no_callback", .execute = nullptr});
    auto result = graph.Compile();
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ExecuteWithoutCompileFails) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "test", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    // Did NOT call Compile()
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ExecuteCompiledEmptyGraph) {
    duct::frame_graph::FrameGraph graph;
    auto compileResult = graph.Compile();
    EXPECT_TRUE(compileResult.IsOk());
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    EXPECT_TRUE(result.IsOk());
}

TEST(FrameGraph, ExecuteSinglePass) {
    duct::frame_graph::FrameGraph graph;
    bool executed = false;
    graph.AddPass({.name = "test_pass", .execute = [&](ExecuteContext& ctx) {
                       executed = true;
                       EXPECT_TRUE(ctx.device.GetBackend() == duct::rhi::Backend::Vulkan);
                       return duct::Result<void>::Ok();
                   }});
    EXPECT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;
    EXPECT_TRUE(graph.Execute(device, cmdList).IsOk());
    EXPECT_TRUE(executed);
}

TEST(FrameGraph, ExecuteMultiplePassesInOrder) {
    duct::frame_graph::FrameGraph graph;
    std::vector<int> order;
    graph.AddPass({.name = "first", .execute = [&](ExecuteContext&) {
                       order.push_back(1);
                       return duct::Result<void>::Ok();
                   }});
    graph.AddPass({.name = "second", .execute = [&](ExecuteContext&) {
                       order.push_back(2);
                       return duct::Result<void>::Ok();
                   }});
    graph.AddPass({.name = "third", .execute = [&](ExecuteContext&) {
                       order.push_back(3);
                       return duct::Result<void>::Ok();
                   }});
    EXPECT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;
    EXPECT_TRUE(graph.Execute(device, cmdList).IsOk());
    EXPECT_TRUE(order.size() == 3);
    EXPECT_TRUE(order[0] == 1);
    EXPECT_TRUE(order[1] == 2);
    EXPECT_TRUE(order[2] == 3);
}

TEST(FrameGraph, ExecuteStopsAtFirstFailure) {
    duct::frame_graph::FrameGraph graph;
    bool secondExecuted = false;
    graph.AddPass({.name = "fail_pass", .execute = [](ExecuteContext&) {
                       return duct::Result<void>::Err(duct::ErrorCode::DeviceLost, "device lost");
                   }});
    graph.AddPass({.name = "should_not_run", .execute = [&](ExecuteContext&) {
                       secondExecuted = true;
                       return duct::Result<void>::Ok();
                   }});
    EXPECT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::DeviceLost);
    EXPECT_TRUE(!secondExecuted);
    auto msg = std::string(result.GetMessage());
    EXPECT_TRUE(msg.find("fail_pass") != std::string::npos);
}

TEST(FrameGraph, CompileThenResetThenCompile) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "pass1", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto r1 = graph.Compile();
    EXPECT_TRUE(r1.IsOk());

    graph.Reset();
    auto r2 = graph.Compile();
    EXPECT_TRUE(r2.IsOk());
}

TEST(FrameGraph, ResetClearsCompiledFlag) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "test", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    EXPECT_TRUE(graph.Compile().IsOk());
    graph.Reset();
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    EXPECT_TRUE(result.IsErr());
}

TEST(FrameGraph, AddPassAfterCompileInvalidatesCompiledFlag) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "first", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    EXPECT_TRUE(graph.Compile().IsOk());
    graph.AddPass(
        {.name = "second", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    EXPECT_TRUE(result.IsErr()); // Not re-compiled
}

TEST(FrameGraph, RecompileAfterAddingPass) {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "first", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    EXPECT_TRUE(graph.Compile().IsOk());
    graph.AddPass(
        {.name = "second", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    EXPECT_TRUE(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;
    EXPECT_TRUE(graph.Execute(device, cmdList).IsOk());
}

TEST(FrameGraph, PassHandleInvalidConstant) {
    EXPECT_TRUE(duct::frame_graph::kInvalidPassHandle == 0xFFFFFFFF);
}

TEST(FrameGraph, FrameGraphBuilderCreateTexture) {
    duct::frame_graph::FrameGraphBuilder builder;
    duct::frame_graph::FrameGraphTextureDesc desc{
        .width = 1280,
        .height = 720,
        .format = duct::rhi::Format::B8G8R8A8_SRGB,
    };
    auto handle = builder.CreateTexture(desc);
    // Texture handles start at 1; 0 is reserved for backbuffer.
    EXPECT_TRUE(handle == 1);
    auto handle2 = builder.CreateTexture(desc);
    EXPECT_TRUE(handle2 == 2);
}

TEST(FrameGraph, FrameGraphBuilderImportBackbuffer) {
    duct::frame_graph::FrameGraphBuilder builder;
    auto handle = builder.ImportBackbuffer("backbuffer");
    EXPECT_TRUE(handle == 0);
}

TEST(FrameGraph, FrameGraphBuilderReadWrite) {
    duct::frame_graph::FrameGraphBuilder builder;
    builder.BeginPass("test", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    // Backbuffer handle 0 can be read as ColorAttachment.
    builder.Read(0, duct::rhi::ResourceState::ColorAttachment);
    // Texture handle 1 can be written.
    builder.Write(1, duct::rhi::ResourceState::ColorAttachment);

    const auto& decls = builder.GetDeclarations();
    EXPECT_TRUE(decls.size() == 1);
    EXPECT_TRUE(decls[0].reads.size() == 1);
    EXPECT_TRUE(decls[0].writes.size() == 1);
    EXPECT_TRUE(decls[0].reads[0].resource == 0);
    EXPECT_TRUE(decls[0].reads[0].state == duct::rhi::ResourceState::ColorAttachment);
    EXPECT_TRUE(decls[0].writes[0].state == duct::rhi::ResourceState::ColorAttachment);
}

TEST(FrameGraph, FrameGraphBuilderSetColorAttachment) {
    duct::frame_graph::FrameGraphBuilder builder;
    builder.BeginPass("test", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    builder.SetColorAttachment(0, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);

    const auto& decls = builder.GetDeclarations();
    EXPECT_TRUE(decls.size() == 1);
    EXPECT_TRUE(decls[0].hasColorAttachment);
    EXPECT_TRUE(decls[0].colorAttachment == 0);
    EXPECT_TRUE(decls[0].colorLoadOp == duct::rhi::LoadOp::Clear);
    EXPECT_TRUE(decls[0].colorStoreOp == duct::rhi::StoreOp::Store);
}

TEST(FrameGraph, FrameGraphBuilderColorAttachmentCompilesWithBackbuffer) {
    // Verify that setting a color attachment to the backbuffer handle (0)
    // passes Compile() validation.
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    builder.BeginPass("test", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    builder.SetColorAttachment(0, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
    auto result = graph.Compile();
    EXPECT_TRUE(result.IsOk());
}

TEST(FrameGraph, FrameGraphBuilderInvalidColorAttachmentFailsCompile) {
    // Verify that an invalid color attachment handle fails Compile().
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    builder.BeginPass("test", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    builder.SetColorAttachment(duct::frame_graph::kInvalidResourceHandle, duct::rhi::LoadOp::Clear,
                               duct::rhi::StoreOp::Store);
    auto result = graph.Compile();
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, FrameGraphBuilderMutationAfterCompileRequiresRecompile) {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    builder.BeginPass("first", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    EXPECT_TRUE(graph.Compile().IsOk());

    builder.BeginPass("second", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });

    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(FrameGraph, ResourceHandleConstants) {
    EXPECT_TRUE(duct::frame_graph::kInvalidResourceHandle == 0xFFFFFFFF);
}

} // namespace
