#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#include <cassert>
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
    auto BindDescriptorSet(std::uint32_t,
                           duct::rhi::PipelineHandle,
                           duct::rhi::DescriptorSetHandle) -> duct::Result<void> override {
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

// Minimal mock RHIDevice for unit testing (no GPU required).
class MockDevice final : public duct::rhi::RHIDevice {
  public:
    [[nodiscard]] duct::rhi::Backend GetBackend() const noexcept override {
        return duct::rhi::Backend::Vulkan;
    }
    auto BeginFrame() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto ClearAndPresent(const duct::rhi::ClearColor&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto AbortFrame() noexcept -> void override {}
    void WaitIdle() noexcept override {}
    void OnFramebufferResize(std::uint32_t, std::uint32_t) override {}
    [[nodiscard]] auto GetSwapchain() const
        -> duct::Result<std::reference_wrapper<const duct::rhi::RHISwapchain>> override {
        return duct::Result<std::reference_wrapper<const duct::rhi::RHISwapchain>>::Err(
            duct::ErrorCode::InvalidData, "mock: no swapchain");
    }
    auto BeginCommandList() -> duct::Result<duct::rhi::RHICommandList*> override {
        return duct::Result<duct::rhi::RHICommandList*>::Err(duct::ErrorCode::InvalidData,
                                                             "mock: no command list");
    }
    auto CreateBuffer(const duct::rhi::BufferDesc&) -> duct::Result<duct::rhi::BufferHandle> override {
        return duct::Result<duct::rhi::BufferHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyBuffer(duct::rhi::BufferHandle) noexcept override {}
    auto GetBufferInfo(duct::rhi::BufferHandle) const -> duct::Result<duct::rhi::BufferInfo> override {
        return duct::Result<duct::rhi::BufferInfo>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto WriteBuffer(duct::rhi::BufferHandle, std::uint64_t, std::span<const std::byte>)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto CopyBuffer(duct::rhi::BufferHandle, duct::rhi::BufferHandle,
                    std::uint64_t, std::uint64_t, std::uint64_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto CopyBufferToTexture(duct::rhi::BufferHandle, duct::rhi::TextureHandle,
                              const duct::rhi::BufferTextureCopyRegion&)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto CreateDescriptorLayout(const duct::rhi::DescriptorLayoutDesc&)
        -> duct::Result<duct::rhi::DescriptorLayoutHandle> override {
        return duct::Result<duct::rhi::DescriptorLayoutHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyDescriptorLayout(duct::rhi::DescriptorLayoutHandle) noexcept override {}
    auto AllocateDescriptorSet(duct::rhi::DescriptorLayoutHandle)
        -> duct::Result<duct::rhi::DescriptorSetHandle> override {
        return duct::Result<duct::rhi::DescriptorSetHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void FreeDescriptorSet(duct::rhi::DescriptorSetHandle) noexcept override {}
    auto UpdateDescriptorSet(std::span<const duct::rhi::DescriptorWrite>)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    auto CreateShaderModule(const duct::rhi::ShaderModuleDesc&)
        -> duct::Result<duct::rhi::ShaderHandle> override {
        return duct::Result<duct::rhi::ShaderHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyShaderModule(duct::rhi::ShaderHandle) noexcept override {}
    auto CreatePipelineLayout(const duct::rhi::PipelineLayoutDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        return duct::Result<duct::rhi::PipelineHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyPipelineLayout(duct::rhi::PipelineHandle) noexcept override {}
    auto CreateGraphicsPipeline(const duct::rhi::GraphicsPipelineDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        return duct::Result<duct::rhi::PipelineHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyGraphicsPipeline(duct::rhi::PipelineHandle) noexcept override {}
    auto CreateTexture(const duct::rhi::TextureDesc&)
        -> duct::Result<duct::rhi::TextureHandle> override {
        return duct::Result<duct::rhi::TextureHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroyTexture(duct::rhi::TextureHandle) noexcept override {}
    auto CreateSampler(const duct::rhi::SamplerDesc&)
        -> duct::Result<duct::rhi::SamplerHandle> override {
        return duct::Result<duct::rhi::SamplerHandle>::Err(duct::ErrorCode::InvalidData, "mock");
    }
    void DestroySampler(duct::rhi::SamplerHandle) noexcept override {}
    auto SubmitAndPresent(duct::rhi::RHICommandList&)
        -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock");
    }
};

using duct::frame_graph::ExecuteContext;

// --- Tests ---

void TestAddPassReturnsIncreasingHandle() {
    duct::frame_graph::FrameGraph graph;
    auto h0 = graph.AddPass(
        {.name = "pass0", .type = duct::frame_graph::PassType::Graphics, .execute = nullptr});
    auto h1 = graph.AddPass(
        {.name = "pass1", .type = duct::frame_graph::PassType::Compute, .execute = nullptr});
    auto h2 = graph.AddPass(
        {.name = "pass2", .type = duct::frame_graph::PassType::Copy, .execute = nullptr});
    assert(h0 == 0);
    assert(h1 == 1);
    assert(h2 == 2);
}

void TestCompileEmptyGraph() {
    duct::frame_graph::FrameGraph graph;
    auto result = graph.Compile();
    assert(result.IsOk());
}

void TestCompileSinglePass() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "single",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    assert(result.IsOk());
}

void TestCompileMultiplePasses() {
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
    assert(result.IsOk());
}

void TestCompileDuplicateNameFails() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "duplicate",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    graph.AddPass({.name = "duplicate",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestCompileEmptyNameFails() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "", .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestCompileNullCallbackFails() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "no_callback", .execute = nullptr});
    auto result = graph.Compile();
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestExecuteWithoutCompileFails() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "test",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    // Did NOT call Compile()
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestExecuteCompiledEmptyGraph() {
    duct::frame_graph::FrameGraph graph;
    auto compileResult = graph.Compile();
    assert(compileResult.IsOk());
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    assert(result.IsOk());
}

void TestExecuteSinglePass() {
    duct::frame_graph::FrameGraph graph;
    bool executed = false;
    graph.AddPass({.name = "test_pass", .execute = [&](ExecuteContext& ctx) {
                       executed = true;
                       assert(ctx.device.GetBackend() == duct::rhi::Backend::Vulkan);
                       return duct::Result<void>::Ok();
                   }});
    assert(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;
    assert(graph.Execute(device, cmdList).IsOk());
    assert(executed);
}

void TestExecuteMultiplePassesInOrder() {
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
    assert(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;
    assert(graph.Execute(device, cmdList).IsOk());
    assert(order.size() == 3);
    assert(order[0] == 1);
    assert(order[1] == 2);
    assert(order[2] == 3);
}

void TestExecuteStopsAtFirstFailure() {
    duct::frame_graph::FrameGraph graph;
    bool secondExecuted = false;
    graph.AddPass({.name = "fail_pass", .execute = [](ExecuteContext&) {
                       return duct::Result<void>::Err(duct::ErrorCode::DeviceLost, "device lost");
                   }});
    graph.AddPass({.name = "should_not_run", .execute = [&](ExecuteContext&) {
                       secondExecuted = true;
                       return duct::Result<void>::Ok();
                   }});
    assert(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::DeviceLost);
    assert(!secondExecuted);
    auto msg = std::string(result.GetMessage());
    assert(msg.find("fail_pass") != std::string::npos);
}

void TestCompileThenResetThenCompile() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "pass1",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    auto r1 = graph.Compile();
    assert(r1.IsOk());

    graph.Reset();
    auto r2 = graph.Compile();
    assert(r2.IsOk());
}

void TestResetClearsCompiledFlag() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "test",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    assert(graph.Compile().IsOk());
    graph.Reset();
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    assert(result.IsErr());
}

void TestAddPassAfterCompileInvalidatesCompiledFlag() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "first",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    assert(graph.Compile().IsOk());
    graph.AddPass({.name = "second",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    assert(result.IsErr()); // Not re-compiled
}

void TestRecompileAfterAddingPass() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "first",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    assert(graph.Compile().IsOk());
    graph.AddPass({.name = "second",
                   .execute = [](ExecuteContext&) { return duct::Result<void>::Ok(); }});
    assert(graph.Compile().IsOk());
    MockDevice device;
    MockCommandList cmdList;
    assert(graph.Execute(device, cmdList).IsOk());
}

void TestPassHandleInvalidConstant() {
    assert(duct::frame_graph::kInvalidPassHandle == 0xFFFFFFFF);
}

void TestFrameGraphBuilderCreateTexture() {
    duct::frame_graph::FrameGraphBuilder builder;
    duct::frame_graph::FrameGraphTextureDesc desc{
        .width = 1280, .height = 720,
        .format = duct::rhi::Format::B8G8R8A8_SRGB,
    };
    auto handle = builder.CreateTexture(desc);
    // Texture handles start at 1; 0 is reserved for backbuffer.
    assert(handle == 1);
    auto handle2 = builder.CreateTexture(desc);
    assert(handle2 == 2);
}

void TestFrameGraphBuilderImportBackbuffer() {
    duct::frame_graph::FrameGraphBuilder builder;
    auto handle = builder.ImportBackbuffer("backbuffer");
    assert(handle == 0);
}

void TestFrameGraphBuilderReadWrite() {
    duct::frame_graph::FrameGraphBuilder builder;
    builder.BeginPass("test", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    // Backbuffer handle 0 can be read as ColorAttachment.
    builder.Read(0, duct::rhi::ResourceState::ColorAttachment);
    // Texture handle 1 can be written.
    builder.Write(1, duct::rhi::ResourceState::ColorAttachment);

    const auto& decls = builder.GetDeclarations();
    assert(decls.size() == 1);
    assert(decls[0].reads.size() == 1);
    assert(decls[0].writes.size() == 1);
    assert(decls[0].reads[0].resource == 0);
    assert(decls[0].reads[0].state == duct::rhi::ResourceState::ColorAttachment);
    assert(decls[0].writes[0].state == duct::rhi::ResourceState::ColorAttachment);
}

void TestFrameGraphBuilderSetColorAttachment() {
    duct::frame_graph::FrameGraphBuilder builder;
    builder.BeginPass("test", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    builder.SetColorAttachment(0, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);

    const auto& decls = builder.GetDeclarations();
    assert(decls.size() == 1);
    assert(decls[0].hasColorAttachment);
    assert(decls[0].colorAttachment == 0);
    assert(decls[0].colorLoadOp == duct::rhi::LoadOp::Clear);
    assert(decls[0].colorStoreOp == duct::rhi::StoreOp::Store);
}

void TestFrameGraphBuilderColorAttachmentCompilesWithBackbuffer() {
    // Verify that setting a color attachment to the backbuffer handle (0)
    // passes Compile() validation.
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    builder.BeginPass("test", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    builder.SetColorAttachment(0, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
    auto result = graph.Compile();
    assert(result.IsOk());
}

void TestFrameGraphBuilderInvalidColorAttachmentFailsCompile() {
    // Verify that an invalid color attachment handle fails Compile().
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    builder.BeginPass("test", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    builder.SetColorAttachment(duct::frame_graph::kInvalidResourceHandle,
                               duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
    auto result = graph.Compile();
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestFrameGraphBuilderMutationAfterCompileRequiresRecompile() {
    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    builder.BeginPass("first", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });
    assert(graph.Compile().IsOk());

    builder.BeginPass("second", duct::frame_graph::PassType::Graphics,
                      [](ExecuteContext&) { return duct::Result<void>::Ok(); });

    MockDevice device;
    MockCommandList cmdList;
    auto result = graph.Execute(device, cmdList);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestResourceHandleConstants() {
    assert(duct::frame_graph::kInvalidResourceHandle == 0xFFFFFFFF);
}

} // namespace

int main() {
    TestAddPassReturnsIncreasingHandle();
    TestCompileEmptyGraph();
    TestCompileSinglePass();
    TestCompileMultiplePasses();
    TestCompileDuplicateNameFails();
    TestCompileEmptyNameFails();
    TestCompileNullCallbackFails();
    TestExecuteWithoutCompileFails();
    TestExecuteCompiledEmptyGraph();
    TestExecuteSinglePass();
    TestExecuteMultiplePassesInOrder();
    TestExecuteStopsAtFirstFailure();
    TestCompileThenResetThenCompile();
    TestResetClearsCompiledFlag();
    TestAddPassAfterCompileInvalidatesCompiledFlag();
    TestRecompileAfterAddingPass();
    TestPassHandleInvalidConstant();
    TestFrameGraphBuilderCreateTexture();
    TestFrameGraphBuilderImportBackbuffer();
    TestFrameGraphBuilderReadWrite();
    TestFrameGraphBuilderSetColorAttachment();
    TestFrameGraphBuilderColorAttachmentCompilesWithBackbuffer();
    TestFrameGraphBuilderInvalidColorAttachmentFailsCompile();
    TestFrameGraphBuilderMutationAfterCompileRequiresRecompile();
    TestResourceHandleConstants();
    return 0;
}
