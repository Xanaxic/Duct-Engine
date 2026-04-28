#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#include <cassert>
#include <string>
#include <vector>

namespace {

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
    void WaitIdle() noexcept override {}
    void OnFramebufferResize(std::uint32_t, std::uint32_t) override {}
    [[nodiscard]] const duct::rhi::RHISwapchain* GetSwapchain() const noexcept override {
        return nullptr;
    }
    auto BeginCommandList() -> duct::Result<duct::rhi::RHICommandList*> override {
        return duct::Result<duct::rhi::RHICommandList*>::Err(duct::ErrorCode::InvalidData,
                                                             "mock: no command list");
    }
};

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
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    assert(result.IsOk());
}

void TestCompileMultiplePasses() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "gbuffer",
                   .type = duct::frame_graph::PassType::Graphics,
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    graph.AddPass({.name = "lighting",
                   .type = duct::frame_graph::PassType::Compute,
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    graph.AddPass({.name = "tonemap",
                   .type = duct::frame_graph::PassType::Graphics,
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    assert(result.IsOk());
}

void TestCompileDuplicateNameFails() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "duplicate",
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    graph.AddPass({.name = "duplicate",
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    auto result = graph.Compile();
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestCompileEmptyNameFails() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass(
        {.name = "", .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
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
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    // Did NOT call Compile()
    MockDevice device;
    auto result = graph.Execute(device);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestExecuteCompiledEmptyGraph() {
    duct::frame_graph::FrameGraph graph;
    auto compileResult = graph.Compile();
    assert(compileResult.IsOk());
    MockDevice device;
    auto result = graph.Execute(device);
    assert(result.IsOk());
}

void TestExecuteSinglePass() {
    duct::frame_graph::FrameGraph graph;
    bool executed = false;
    graph.AddPass({.name = "test_pass", .execute = [&](duct::rhi::RHIDevice& device) {
                       executed = true;
                       assert(device.GetBackend() == duct::rhi::Backend::Vulkan);
                       return duct::Result<void>::Ok();
                   }});
    assert(graph.Compile().IsOk());
    MockDevice device;
    assert(graph.Execute(device).IsOk());
    assert(executed);
}

void TestExecuteMultiplePassesInOrder() {
    duct::frame_graph::FrameGraph graph;
    std::vector<int> order;
    graph.AddPass({.name = "first", .execute = [&](duct::rhi::RHIDevice&) {
                       order.push_back(1);
                       return duct::Result<void>::Ok();
                   }});
    graph.AddPass({.name = "second", .execute = [&](duct::rhi::RHIDevice&) {
                       order.push_back(2);
                       return duct::Result<void>::Ok();
                   }});
    graph.AddPass({.name = "third", .execute = [&](duct::rhi::RHIDevice&) {
                       order.push_back(3);
                       return duct::Result<void>::Ok();
                   }});
    assert(graph.Compile().IsOk());
    MockDevice device;
    assert(graph.Execute(device).IsOk());
    assert(order.size() == 3);
    assert(order[0] == 1);
    assert(order[1] == 2);
    assert(order[2] == 3);
}

void TestExecuteStopsAtFirstFailure() {
    duct::frame_graph::FrameGraph graph;
    bool secondExecuted = false;
    graph.AddPass({.name = "fail_pass", .execute = [](duct::rhi::RHIDevice&) {
                       return duct::Result<void>::Err(duct::ErrorCode::DeviceLost, "device lost");
                   }});
    graph.AddPass({.name = "should_not_run", .execute = [&](duct::rhi::RHIDevice&) {
                       secondExecuted = true;
                       return duct::Result<void>::Ok();
                   }});
    assert(graph.Compile().IsOk());
    MockDevice device;
    auto result = graph.Execute(device);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::DeviceLost);
    assert(!secondExecuted);
    // Error message should contain the pass name
    auto msg = std::string(result.GetMessage());
    assert(msg.find("fail_pass") != std::string::npos);
}

void TestCompileThenResetThenCompile() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "pass1",
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    auto r1 = graph.Compile();
    assert(r1.IsOk());

    graph.Reset();
    // After reset, graph is empty — compiles fine
    auto r2 = graph.Compile();
    assert(r2.IsOk());
}

void TestResetClearsCompiledFlag() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "test",
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    assert(graph.Compile().IsOk());
    graph.Reset();
    // After reset, Execute should fail because compiled_ is false
    MockDevice device;
    auto result = graph.Execute(device);
    assert(result.IsErr());
}

void TestAddPassAfterCompileInvalidatesCompiledFlag() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "first",
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    assert(graph.Compile().IsOk());
    // Adding another pass should invalidate compiled state
    graph.AddPass({.name = "second",
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    MockDevice device;
    auto result = graph.Execute(device);
    assert(result.IsErr()); // Not re-compiled
}

void TestRecompileAfterAddingPass() {
    duct::frame_graph::FrameGraph graph;
    graph.AddPass({.name = "first",
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    assert(graph.Compile().IsOk());
    graph.AddPass({.name = "second",
                   .execute = [](duct::rhi::RHIDevice&) { return duct::Result<void>::Ok(); }});
    // Recompile
    assert(graph.Compile().IsOk());
    MockDevice device;
    assert(graph.Execute(device).IsOk());
}

void TestPassHandleInvalidConstant() {
    assert(duct::frame_graph::kInvalidPassHandle == 0xFFFFFFFF);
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
    return 0;
}
