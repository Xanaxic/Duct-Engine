// Integration (GPU smoke): editor grid floor overlay draw path (PR 8, E6.7).
//
// Validates the load-bearing NEW GPU capability the grid overlay needs:
//   * a LineList graphics pipeline (the first PrimitiveTopology::LineList
//     pipeline in the codebase), and
//   * uploading EditorDebugDrawList grid vertices to a CpuToGpu vertex buffer and
//     issuing a line Draw through the frame graph.
//
// The grid geometry comes from EditorDebugDrawList::AddGridXZ (the same primitive
// the editor builds each frame). This smoke proves the LineList pipeline + line
// vertex upload + line draw execute on a real device; it does NOT assert the
// world-space visual placement, which additionally requires a view-projection
// grid shader that does not yet exist (see PR report). The clip-space triangle
// shaders are reused here only to exercise the pipeline/draw plumbing.
//
// Requires a Vulkan-capable GPU. This target is registered DISABLED unless
// DUCT_ENABLE_GPU_TESTS is set; on machines without a device it is NOT EXECUTED.
//
// Return semantics (matching the other rendering smokes):
//   0 + SKIP:  environment missing (no GPU / no display)
//   0 + OK:    draw path executed
//   1 + FAIL:  engine logic failure
//   2 + CONFIG: shader files not found

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/ui/editor_framework/editor_debug_draw_list.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "../../../../shaders"
#endif

namespace {

// EditorDebugLineVertex layout: pos Float32x3 @0, _pad @12, color Float32x4 @16.
static_assert(sizeof(duct::editor::EditorDebugLineVertex) == 32);

auto ReadSpirvFile(const char* path) -> duct::Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::FileNotFound, std::string("Could not open SPIR-V file: ") + path);
    }
    auto size = file.tellg();
    if (size <= 0) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::FileCorrupted, std::string("SPIR-V file is empty: ") + path);
    }
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::FileCorrupted, std::string("Could not read SPIR-V file: ") + path);
    }
    return duct::Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

// Build the grid line vertices on the CPU (theme colours irrelevant to the GPU
// smoke — use opaque white so the draw is visible if inspected).
auto BuildGridVertices() -> std::vector<duct::editor::EditorDebugLineVertex> {
    duct::editor::EditorDebugDrawList list;
    const duct::math::float4 white{1.0F, 1.0F, 1.0F, 1.0F};
    list.AddGridXZ(/*spacingMinor=*/1.0F, /*halfLineCount=*/10, white, white, white, white);
    return list.GetVertices();
}

auto RunEditorGridOverlayGpu() -> int {
    std::printf("[INFO] test_editor_grid_overlay_gpu starting.\n");

    const auto gridVertices = BuildGridVertices();
    if (gridVertices.empty()) {
        std::printf("[FAIL] Grid produced no vertices.\n");
        return 1;
    }
    std::printf("[INFO] Grid built: %zu line vertices.\n", gridVertices.size());

    const char* vertPath = DUCT_SHADER_DIR "/triangle/triangle.vert.spv";
    const char* fragPath = DUCT_SHADER_DIR "/triangle/triangle.frag.spv";
    auto vertSpirv = ReadSpirvFile(vertPath);
    auto fragSpirv = ReadSpirvFile(fragPath);
    if (vertSpirv.IsErr() || fragSpirv.IsErr()) {
        std::printf("[FAIL] grid overlay shaders not found.\n");
        return 2;
    }

    auto logInit = duct::log::Init();
    if (logInit.IsErr()) {
        std::printf("[FAIL] log::Init failed.\n");
        return 1;
    }

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Editor Grid Overlay GPU";
    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        std::printf("[SKIP] Platform::Create failed (no display).\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Editor Grid Overlay GPU Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        std::printf("[SKIP] CreateWindow failed.\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        std::printf("[SKIP] CreateRHIDevice failed (no GPU device).\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto device = std::move(deviceResult).Unwrap();

    auto swapchainResult = device->GetSwapchain();
    if (swapchainResult.IsErr()) {
        std::printf("[FAIL] Swapchain query failed.\n");
        (void)duct::log::Shutdown();
        return 1;
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    const duct::rhi::Format swapchainFormat = swapchain.GetFormat();
    const std::uint32_t fbWidth = swapchain.GetWidth();
    const std::uint32_t fbHeight = swapchain.GetHeight();

    duct::rhi::ShaderModuleDesc vertDesc;
    vertDesc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    vertDesc.stage = duct::rhi::ShaderStage::Vertex;
    vertDesc.bytecode = std::span<const std::byte>(vertSpirv.Unwrap());
    vertDesc.debugName = "grid_vert";
    auto vertShader = device->CreateShaderModule(vertDesc);

    duct::rhi::ShaderModuleDesc fragDesc;
    fragDesc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    fragDesc.stage = duct::rhi::ShaderStage::Fragment;
    fragDesc.bytecode = std::span<const std::byte>(fragSpirv.Unwrap());
    fragDesc.debugName = "grid_frag";
    auto fragShader = device->CreateShaderModule(fragDesc);
    if (vertShader.IsErr() || fragShader.IsErr()) {
        std::printf("[FAIL] Shader module creation failed.\n");
        (void)duct::log::Shutdown();
        return 1;
    }

    duct::rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.debugName = "grid_layout";
    auto layout = device->CreatePipelineLayout(layoutDesc);
    if (layout.IsErr()) {
        std::printf("[FAIL] CreatePipelineLayout failed.\n");
        (void)duct::log::Shutdown();
        return 1;
    }

    // Vertex layout matches EditorDebugLineVertex: pos @0, colour (xyz) @16.
    duct::rhi::VertexAttributeDesc attrs[]{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = duct::rhi::VertexFormat::Float32x3, .offset = 16},
    };
    duct::rhi::VertexBufferLayoutDesc vbLayout{
        .binding = 0,
        .stride = sizeof(duct::editor::EditorDebugLineVertex),
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs, 2),
    };

    duct::rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertShader.Unwrap();
    pipelineDesc.fragmentShader = fragShader.Unwrap();
    pipelineDesc.pipelineLayout = layout.Unwrap();
    pipelineDesc.colorAttachmentFormat = swapchainFormat;
    // The new capability under test: a LineList topology pipeline.
    pipelineDesc.topology = duct::rhi::PrimitiveTopology::LineList;
    pipelineDesc.vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.debugName = "grid_line_pipeline";

    auto pipeline = device->CreateGraphicsPipeline(pipelineDesc);
    if (pipeline.IsErr()) {
        std::printf("[FAIL] CreateGraphicsPipeline (LineList) failed: %.*s\n",
                    static_cast<int>(pipeline.GetMessage().size()), pipeline.GetMessage().data());
        (void)duct::log::Shutdown();
        return 1;
    }
    std::printf("[INFO] LineList pipeline created.\n");

    const auto vertexBytes = std::as_bytes(std::span<const duct::editor::EditorDebugLineVertex>(
        gridVertices.data(), gridVertices.size()));
    duct::rhi::BufferDesc vbDesc;
    vbDesc.size = vertexBytes.size();
    vbDesc.usage = duct::rhi::BufferUsage::Vertex;
    vbDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    vbDesc.debugName = "grid_vb";
    auto vb = device->CreateBuffer(vbDesc);
    if (vb.IsErr()) {
        std::printf("[FAIL] CreateBuffer failed.\n");
        (void)duct::log::Shutdown();
        return 1;
    }
    if (auto w = device->WriteBuffer(vb.Unwrap(), 0, vertexBytes); w.IsErr()) {
        std::printf("[FAIL] WriteBuffer failed.\n");
        (void)duct::log::Shutdown();
        return 1;
    }
    const auto vertexCount = static_cast<std::uint32_t>(gridVertices.size());

    auto beginFrame = device->BeginFrame();
    if (beginFrame.IsErr()) {
        std::printf("[SKIP] BeginFrame failed.\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto cmdListResult = device->BeginCommandList();
    if (cmdListResult.IsErr()) {
        std::printf("[FAIL] BeginCommandList failed.\n");
        device->AbortFrame();
        (void)duct::log::Shutdown();
        return 1;
    }
    auto* cmdList = cmdListResult.Unwrap();
    if (auto b = cmdList->Begin(); b.IsErr()) {
        std::printf("[FAIL] CommandList::Begin failed.\n");
        device->AbortFrame();
        (void)duct::log::Shutdown();
        return 1;
    }

    duct::frame_graph::FrameGraph graph;
    auto passResult = graph.GetBuilder().BeginPass(
        "grid_overlay", duct::frame_graph::PassType::Graphics,
        [&](duct::frame_graph::ExecuteContext& ctx) -> duct::Result<void> {
            duct::rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.format = swapchainFormat;
            renderingInfo.colorAttachment.clearColor = {0.05F, 0.05F, 0.05F, 1.0F};
            renderingInfo.renderWidth = fbWidth;
            renderingInfo.renderHeight = fbHeight;
            if (auto r = ctx.commandList.BeginRendering(renderingInfo); r.IsErr()) {
                return r;
            }
            if (auto r = ctx.commandList.SetPipeline(pipeline.Unwrap()); r.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return r;
            }
            duct::rhi::Viewport viewport{
                0.0F, 0.0F, static_cast<float>(fbWidth), static_cast<float>(fbHeight), 0.0F, 1.0F};
            (void)ctx.commandList.SetViewport(viewport);
            duct::rhi::ScissorRect scissor{0, 0, fbWidth, fbHeight};
            (void)ctx.commandList.SetScissor(scissor);
            if (auto r = ctx.commandList.SetVertexBuffer(vb.Unwrap()); r.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return r;
            }
            if (auto r = ctx.commandList.Draw(vertexCount); r.IsErr()) {
                (void)ctx.commandList.EndRendering();
                return r;
            }
            return ctx.commandList.EndRendering();
        });
    if (passResult.IsErr()) {
        std::printf("[FAIL] BeginPass failed.\n");
        device->AbortFrame();
        (void)duct::log::Shutdown();
        return 1;
    }
    if (auto c = graph.Compile(); c.IsErr()) {
        std::printf("[FAIL] FrameGraph::Compile failed.\n");
        device->AbortFrame();
        (void)duct::log::Shutdown();
        return 1;
    }
    if (auto e = graph.Execute(*device, *cmdList, {}); e.IsErr()) {
        std::printf("[FAIL] FrameGraph::Execute failed: %.*s\n",
                    static_cast<int>(e.GetMessage().size()), e.GetMessage().data());
        device->AbortFrame();
        (void)duct::log::Shutdown();
        return 1;
    }
    if (auto e = cmdList->End(); e.IsErr()) {
        std::printf("[FAIL] CommandList::End failed.\n");
        device->AbortFrame();
        (void)duct::log::Shutdown();
        return 1;
    }
    if (auto s = device->SubmitAndPresent(*cmdList); s.IsErr()) {
        std::printf("[FAIL] SubmitAndPresent failed.\n");
        (void)duct::log::Shutdown();
        return 1;
    }

    device->WaitIdle();
    device->DestroyBuffer(vb.Unwrap());
    device->DestroyGraphicsPipeline(pipeline.Unwrap());
    device->DestroyPipelineLayout(layout.Unwrap());
    device->DestroyShaderModule(fragShader.Unwrap());
    device->DestroyShaderModule(vertShader.Unwrap());
    device.reset();
    (void)duct::log::Shutdown();

    std::printf("[OK] Grid overlay line draw executed (%u vertices) via LineList pipeline.\n",
                vertexCount);
    return 0;
}

} // namespace

TEST(EditorGridOverlayGpuIntegration, GridLineDrawPathExecutes) {
    EXPECT_EQ(RunEditorGridOverlayGpu(), 0);
}
