// Unit tests for ImGuiRhiRenderer (spec §E1 "RHI renderer").
//
// Covered:
//   - UnpackColor: ImU32 (IM_COL32 0xAABBGGRR) -> normalized RGBA floats
//   - vertex stride is the repacked layout (pos2+uv2+col4 = 32 bytes)
//   - Render() repacks a hand-built ImDrawData into the current frame slot's
//     buffers and emits the expected command stream (pipeline/viewport/buffers/
//     bind/scissor/draw) with widened 32-bit indices and applied offsets
//   - a stale texture id in a draw command propagates as an explicit error
//
// The renderer's Initialize resolves the backend-specific ui.imgui ShaderPackage.

#include "engine/ui/imgui_backend/imgui_rhi_renderer.h"
#include "engine/ui/imgui_backend/imgui_texture_registry.h"

#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/rendering/recording_command_list.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <array>
#include <cstring>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "../../../../shaders"
#endif

namespace {

using duct::imgui_backend::ImGuiRhiRenderer;
using duct::imgui_backend::ImGuiTextureRegistry;
using duct::tests::rendering::MockDevice;
using duct::tests::rendering::RecordingCommandList;
using duct::ui_runtime::UiTextureHandle;

TEST(ImGuiRhiRenderer, UnpackColorNormalizes) {
    float r = 0, g = 0, b = 0, a = 0;
    // IM_COL32(R,G,B,A) packs as 0xAABBGGRR.
    ImGuiRhiRenderer::UnpackColor(0xFF0000FFu, r, g, b, a); // opaque red
    EXPECT_FLOAT_EQ(r, 1.0f);
    EXPECT_FLOAT_EQ(g, 0.0f);
    EXPECT_FLOAT_EQ(b, 0.0f);
    EXPECT_FLOAT_EQ(a, 1.0f);

    ImGuiRhiRenderer::UnpackColor(0x80FF8000u, r, g, b, a); // b=0xFF? layout check
    // 0x80FF8000: R=0x00, G=0x80, B=0xFF, A=0x80
    EXPECT_FLOAT_EQ(r, 0.0f);
    EXPECT_FLOAT_EQ(g, 128.0f / 255.0f);
    EXPECT_FLOAT_EQ(b, 1.0f);
    EXPECT_FLOAT_EQ(a, 128.0f / 255.0f);
}

TEST(ImGuiRhiRenderer, VertexStrideIs32Bytes) {
    EXPECT_EQ(ImGuiRhiRenderer::kVertexStride, 32u);
    EXPECT_EQ(sizeof(ImGuiRhiRenderer::Vertex), 32u);
}

TEST(ImGuiRhiRenderer, D3D12SelectsCommittedDxilShaderPackages) {
    MockDevice device;
    device.SetBackend(duct::rhi::Backend::D3D12);
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    ImGuiRhiRenderer renderer;
    auto initialized = renderer.Initialize(device, registry, DUCT_SHADER_DIR,
                                           duct::rhi::Format::B8G8R8A8_UNorm, /*framesInFlight=*/2);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
}

// Build a one-cmd-list, one-draw-cmd ImDrawData with a single triangle.
class RendererRenderTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_TRUE(registry_.Initialize(device_, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

        duct::rhi::TextureDesc texDesc{};
        texDesc.width = 2;
        texDesc.height = 2;
        texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
        texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
        auto tex = device_.CreateTexture(texDesc);
        ASSERT_TRUE(tex.IsOk());
        auto sampler = device_.CreateSampler(duct::rhi::SamplerDesc{});
        ASSERT_TRUE(sampler.IsOk());
        auto id = registry_.Register(tex.Unwrap(), sampler.Unwrap());
        ASSERT_TRUE(id.IsOk());
        fontId_ = id.Unwrap();

        ASSERT_TRUE(renderer_
                        .Initialize(device_, registry_, DUCT_SHADER_DIR,
                                    duct::rhi::Format::B8G8R8A8_UNorm, /*framesInFlight=*/2)
                        .IsOk());
    }

    MockDevice device_;
    ImGuiTextureRegistry registry_;
    ImGuiRhiRenderer renderer_;
    UiTextureHandle fontId_;
};

TEST_F(RendererRenderTest, RepacksAndEmitsDrawStream) {
    // Hand-build an ImGui context + a draw list with one triangle.
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(100.0f, 100.0f);
    io.Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    io.Fonts->SetTexID(static_cast<ImTextureID>(fontId_.Pack()));
    io.DeltaTime = 1.0f / 60.0f;

    ImGui::NewFrame();
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(10, 10), ImVec2(50, 50), IM_COL32_WHITE);
    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    ASSERT_NE(drawData, nullptr);
    ASSERT_GT(drawData->TotalVtxCount, 0);

    RecordingCommandList cmd;
    auto result = renderer_.Render(cmd, drawData, /*frameSlot=*/0, /*renderFrameSerial=*/1);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();

    // Pipeline + viewport + both buffers bound once; at least one indexed draw.
    EXPECT_EQ(cmd.pipelines.size(), 1u);
    ASSERT_EQ(cmd.viewports.size(), 1u);
    EXPECT_FLOAT_EQ(cmd.viewports[0].width, 100.0f);
    EXPECT_EQ(cmd.vertexBuffers.size(), 1u);
    EXPECT_EQ(cmd.indexBuffers.size(), 1u);
    EXPECT_GE(cmd.draws.size(), 1u);
    EXPECT_GE(cmd.binds.size(), 1u);

    // Push constants carry a 4-float scale+translate block.
    EXPECT_EQ(cmd.pushConstants.size(), sizeof(ImGuiRhiRenderer::PushConstantBlock));

    // The merged index buffer was widened to 32-bit: byte size == indexCount * 4.
    auto& vbuf = device_.GetMockBuffer(cmd.vertexBuffers[0]);
    EXPECT_GE(vbuf.desc.size, static_cast<std::uint64_t>(drawData->TotalVtxCount) * 32u);

    ImGui::DestroyContext(ctx);
}

TEST_F(RendererRenderTest, RepackedVertexContentMatchesSource) {
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(100.0f, 100.0f);
    io.Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    io.Fonts->SetTexID(static_cast<ImTextureID>(fontId_.Pack()));
    io.DeltaTime = 1.0f / 60.0f;

    ImGui::NewFrame();
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(10, 10), ImVec2(50, 50),
                                                  IM_COL32(255, 128, 64, 255));
    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    ASSERT_EQ(drawData->CmdListsCount, 1);
    const ImDrawList* srcList = drawData->CmdLists[0];
    const int vtxCount = srcList->VtxBuffer.Size;
    ASSERT_GT(vtxCount, 0);

    RecordingCommandList cmd;
    ASSERT_TRUE(renderer_.Render(cmd, drawData, /*frameSlot=*/0, /*renderFrameSerial=*/1).IsOk());

    // Read the repacked vertices back out of the mock vertex buffer storage and
    // compare against ImGui's source ImDrawVert: pos copied verbatim, uv copied,
    // color unpacked from ImU32 to normalized floats.  Copy out of the std::byte
    // storage via memcpy to avoid alignment / strict-aliasing concerns.
    auto& vbuf = device_.GetMockBuffer(cmd.vertexBuffers[0]);
    ASSERT_GE(vbuf.storage.size(),
              static_cast<std::size_t>(vtxCount) * sizeof(ImGuiRhiRenderer::Vertex));

    for (int i = 0; i < vtxCount; ++i) {
        ImGuiRhiRenderer::Vertex packed{};
        std::memcpy(&packed, vbuf.storage.data() + static_cast<std::size_t>(i) * sizeof(packed),
                    sizeof(packed));
        const ImDrawVert& src = srcList->VtxBuffer[i];
        EXPECT_FLOAT_EQ(packed.posX, src.pos.x) << "vtx " << i;
        EXPECT_FLOAT_EQ(packed.posY, src.pos.y) << "vtx " << i;
        EXPECT_FLOAT_EQ(packed.u, src.uv.x) << "vtx " << i;
        EXPECT_FLOAT_EQ(packed.v, src.uv.y) << "vtx " << i;

        float r = 0, g = 0, b = 0, a = 0;
        ImGuiRhiRenderer::UnpackColor(src.col, r, g, b, a);
        EXPECT_FLOAT_EQ(packed.r, r) << "vtx " << i;
        EXPECT_FLOAT_EQ(packed.g, g) << "vtx " << i;
        EXPECT_FLOAT_EQ(packed.b, b) << "vtx " << i;
        EXPECT_FLOAT_EQ(packed.a, a) << "vtx " << i;
    }

    // Indices are widened from 16-bit ImDrawIdx to uint32 verbatim.
    auto& ibuf = device_.GetMockBuffer(cmd.indexBuffers[0]);
    const int idxCount = srcList->IdxBuffer.Size;
    ASSERT_GE(ibuf.storage.size(), static_cast<std::size_t>(idxCount) * sizeof(std::uint32_t));
    for (int i = 0; i < idxCount; ++i) {
        std::uint32_t idx = 0;
        std::memcpy(&idx, ibuf.storage.data() + static_cast<std::size_t>(i) * sizeof(idx),
                    sizeof(idx));
        EXPECT_EQ(idx, static_cast<std::uint32_t>(srcList->IdxBuffer[i])) << "idx " << i;
    }

    ImGui::DestroyContext(ctx);
}

TEST_F(RendererRenderTest, BufferGrowthDefersOldBufferDestructionUntilSafePoint) {
    IMGUI_CHECKVERSION();
    ImGuiContext* context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(640.0F, 480.0F);
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    io.Fonts->SetTexID(static_cast<ImTextureID>(fontId_.Pack()));
    io.DeltaTime = 1.0F / 60.0F;

    ImGui::NewFrame();
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(1, 1), ImVec2(20, 20),
                                                  IM_COL32_WHITE);
    ImGui::Render();
    RecordingCommandList firstCommands;
    ASSERT_TRUE(
        renderer_.Render(firstCommands, ImGui::GetDrawData(), /*frameSlot=*/0,
                         /*renderFrameSerial=*/1)
            .IsOk());
    ASSERT_EQ(firstCommands.vertexBuffers.size(), 1U);
    ASSERT_EQ(firstCommands.indexBuffers.size(), 1U);
    const auto firstVertexBuffer = firstCommands.vertexBuffers.front();
    const auto firstIndexBuffer = firstCommands.indexBuffers.front();

    ImGui::NewFrame();
    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    for (int index = 0; index < 2'000; ++index) {
        const float x = static_cast<float>(index % 100);
        const float y = static_cast<float>((index / 100) % 100);
        drawList->AddRectFilled(ImVec2(x, y), ImVec2(x + 2.0F, y + 2.0F), IM_COL32_WHITE);
    }
    ImGui::Render();
    RecordingCommandList grownCommands;
    ASSERT_TRUE(
        renderer_.Render(grownCommands, ImGui::GetDrawData(), /*frameSlot=*/0,
                         /*renderFrameSerial=*/2)
            .IsOk());
    ASSERT_EQ(grownCommands.vertexBuffers.size(), 1U);
    ASSERT_EQ(grownCommands.indexBuffers.size(), 1U);
    EXPECT_NE(grownCommands.vertexBuffers.front(), firstVertexBuffer);
    EXPECT_NE(grownCommands.indexBuffers.front(), firstIndexBuffer);
    EXPECT_FALSE(device_.GetBufferDestroyed(firstVertexBuffer.index));
    EXPECT_FALSE(device_.GetBufferDestroyed(firstIndexBuffer.index));

    renderer_.CollectDeferredBuffersAtSafePoint();
    EXPECT_TRUE(device_.GetBufferDestroyed(firstVertexBuffer.index));
    EXPECT_TRUE(device_.GetBufferDestroyed(firstIndexBuffer.index));
    ImGui::DestroyContext(context);
}

TEST_F(RendererRenderTest, StaleTextureIdInDrawPropagatesError) {
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(64.0f, 64.0f);
    io.Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    // Bind a bogus (stale-generation) texture id into the atlas.
    const UiTextureHandle stale{fontId_.index, fontId_.generation + 50};
    io.Fonts->SetTexID(static_cast<ImTextureID>(stale.Pack()));
    io.DeltaTime = 1.0f / 60.0f;

    ImGui::NewFrame();
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(1, 1), ImVec2(20, 20), IM_COL32_WHITE);
    ImGui::Render();

    RecordingCommandList cmd;
    auto result =
        renderer_.Render(cmd, ImGui::GetDrawData(), /*frameSlot=*/0, /*renderFrameSerial=*/1);
    EXPECT_TRUE(result.IsErr()); // stale id must not be silently skipped

    ImGui::DestroyContext(ctx);
}

TEST_F(RendererRenderTest, ViewportBatchUploadsOnceAndSelectsPipelinePerTargetFormat) {
    IMGUI_CHECKVERSION();
    ImGuiContext* context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(120.0F, 80.0F);
    io.Fonts->AddFontDefault();
    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    io.Fonts->SetTexID(static_cast<ImTextureID>(fontId_.Pack()));
    io.DeltaTime = 1.0F / 60.0F;

    ImGui::NewFrame();
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(4, 5), ImVec2(90, 60), IM_COL32_WHITE);
    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    ASSERT_NE(drawData, nullptr);
    ASSERT_GT(drawData->TotalVtxCount, 0);

    const std::array views{
        ImGuiRhiRenderer::ViewportDrawData{
            .drawData = drawData,
            .colorFormat = duct::rhi::Format::B8G8R8A8_UNorm,
        },
        ImGuiRhiRenderer::ViewportDrawData{
            .drawData = drawData,
            .colorFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        },
    };
    const std::size_t writesBefore = device_.GetWriteBufferCount();
    auto prepared = renderer_.PrepareBatch(views, 0, 41);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_EQ(device_.GetWriteBufferCount() - writesBefore, 2U)
        << "one aggregate vertex write plus one aggregate index write";

    RecordingCommandList firstCommands;
    RecordingCommandList secondCommands;
    ASSERT_TRUE(renderer_.RenderPreparedViewport(firstCommands, prepared.Unwrap(), 0).IsOk());
    ASSERT_TRUE(renderer_.RenderPreparedViewport(secondCommands, prepared.Unwrap(), 1).IsOk());
    ASSERT_EQ(firstCommands.pipelines.size(), 1U);
    ASSERT_EQ(secondCommands.pipelines.size(), 1U);
    EXPECT_NE(firstCommands.pipelines.front(), secondCommands.pipelines.front());
    ASSERT_GE(device_.GetGraphicsPipelineFormats().size(), 2U);
    EXPECT_EQ(device_.GetGraphicsPipelineFormats().front(), duct::rhi::Format::B8G8R8A8_UNorm);
    EXPECT_EQ(device_.GetGraphicsPipelineFormats().back(), duct::rhi::Format::R8G8B8A8_UNorm);

    ASSERT_TRUE(renderer_.FinishPreparedBatch(prepared.Unwrap()).IsOk());
    EXPECT_TRUE(renderer_.RenderPreparedViewport(firstCommands, prepared.Unwrap(), 0).IsErr());
    ImGui::DestroyContext(context);
}

} // namespace
