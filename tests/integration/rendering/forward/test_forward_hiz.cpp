#include "engine/camera/camera_system.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/lighting/forward_hiz_pass.h"
#include "forward_surface_fixture.h"
#include <bit>

namespace duct::tests::rendering::forward_fixture {
TEST_F(ForwardIndirectLighting, ConservativeHiZPreservesEveryDepthTexelIncludingOddEdges) {
    using namespace rhi;
    namespace fg = frame_graph;
    auto setup = Prepare(255);
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    auto& device = *setup_->context.device;
    auto& gpu = *setup_->context.gpuRuntime;
    render_pipeline_forward::ForwardHiZPass pass;
    render_pipeline_forward::ForwardPyramidSlot slot;
    auto sampler = device.CreateSampler({});
    ASSERT_TRUE(sampler.IsOk()) << FormatError(sampler.GetError());
    for (auto extent :
         {render::Extent2D{1437, 813}, render::Extent2D{1439, 811}, render::Extent2D{1920, 1080}}) {
        SCOPED_TRACE(::testing::Message() << extent.width << "x" << extent.height);
        const auto w = extent.width, h = extent.height;
        const auto pw = std::bit_ceil((w + 1) / 2), ph = std::bit_ceil((h + 1) / 2);
        const auto levels = static_cast<unsigned>(std::bit_width((std::max)(pw, ph)));
        const auto alignment =
            (std::max)(1U, static_cast<unsigned>(
                               device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment / 4));
        const auto pitch = (w + alignment - 1) / alignment * alignment;
        std::vector<float> src(pitch * h, 1);
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                const auto v = x * 2654435761U + y * 2246822519U;
                src[y * pitch + x] = static_cast<float>((v ^ (v >> 13)) & 65535U) / 65536;
            }
        src[(h - 1) * pitch + w - 1] = 0;
        constexpr auto srcUsage = TextureUsage::Sampled | TextureUsage::TransferDst;
        constexpr auto dstUsage = TextureUsage::TransferSrc | TextureUsage::TransferDst;
        auto upload = device.CreateBuffer({.size = src.size() * 4,
                                           .usage = BufferUsage::TransferSrc,
                                           .memoryUsage = MemoryUsage::CpuToGpu});
        auto input = device.CreateTexture(
            {.width = w, .height = h, .format = Format::R32_SFloat, .usage = srcUsage});
        auto output = device.CreateTexture({.width = pw,
                                            .height = ph,
                                            .mipLevels = levels,
                                            .format = Format::R32_SFloat,
                                            .usage = dstUsage});
        auto pixels = device.CreateBuffer({.size = std::uint64_t(pw) * ph * 4,
                                           .usage = BufferUsage::TransferDst,
                                           .memoryUsage = MemoryUsage::GpuToCpu});
        ASSERT_TRUE(upload.IsOk()) << FormatError(upload.GetError());
        ASSERT_TRUE(input.IsOk()) << FormatError(input.GetError());
        ASSERT_TRUE(output.IsOk()) << FormatError(output.GetError());
        ASSERT_TRUE(pixels.IsOk()) << FormatError(pixels.GetError());
        auto write = device.WriteBuffer(upload.Unwrap(), 0, std::as_bytes(std::span(src)));
        ASSERT_TRUE(write.IsOk()) << FormatError(write.GetError());
        auto copied = device.CopyBufferToTexture(
            upload.Unwrap(), input.Unwrap(), {.bufferRowLength = pitch, .width = w, .height = h});
        ASSERT_TRUE(copied.IsOk()) << FormatError(copied.GetError());
        auto rendered =
            Capture(render::IndirectLightingView::Normal, [&](fg::Graph& graph) -> Result<void> {
                auto& b = graph.GetBuilder();
                const auto z = b.ImportTexture(
                    "depth-fixture", input.Unwrap(),
                    {.width = w,
                     .height = h,
                     .usage = srcUsage,
                     .format = Format::R32_SFloat,
                     .initialState = ResourceState::ShaderRead,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                const auto dst = b.ImportTexture(
                    "depth-evidence", output.Unwrap(),
                    {.width = pw,
                     .height = ph,
                     .mipLevels = levels,
                     .usage = dstUsage,
                     .format = Format::R32_SFloat,
                     .initialState = device.GetBackend() == Backend::D3D12
                                         ? ResourceState::Common
                                         : ResourceState::Undefined,
                     .discardContentsBeforeFirstWrite = device.GetBackend() != Backend::D3D12,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY_ASSIGN(auto hz, pass.Append(b, gpu, *scene_->shaderLibrary, slot, z, w, h,
                                                     sampler.Unwrap(), "depth-test"));
                DUCT_TRY(b.BeginPass(
                    "Preserve depth pyramid", fg::PassType::Copy,
                    [=](auto& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto srcImage,
                                        ctx.ResolveTexture(hz, fg::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(auto dstImage,
                                        ctx.ResolveTexture(dst, fg::FrameAccessIntent::Write));
                        for (unsigned l = 0; l < levels; ++l)
                            DUCT_TRY(ctx.commandList.CopyTextureRegion(
                                {.kind = RenderingAttachmentTargetKind::Texture,
                                 .texture = srcImage},
                                dstImage,
                                {.sourceSubresource = {.mipLevel = l},
                                 .destinationSubresource = {.mipLevel = l},
                                 .width = (std::max)(1U, pw >> l),
                                 .height = (std::max)(1U, ph >> l)}));
                        return Result<void>::Ok();
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(b.Read(hz, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                fg::FrameQueueIntent::Graphics));
                return b.Write(dst, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                               fg::FrameQueueIntent::Graphics);
            });
        EXPECT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        if (rendered.IsOk())
            for (unsigned l = 0; l < levels; ++l) {
                const auto dw = (std::max)(1U, pw >> l), dh = (std::max)(1U, ph >> l),
                           row = (dw + alignment - 1) / alignment * alignment;
                std::vector<float> actual(row * dh);
                auto copy = device.CopyTextureToBuffer(output.Unwrap(), pixels.Unwrap(),
                                                       {.bufferRowLength = row,
                                                        .subresource = {.mipLevel = l},
                                                        .width = dw,
                                                        .height = dh});
                ASSERT_TRUE(copy.IsOk()) << FormatError(copy.GetError());
                auto read = device.ReadBuffer(pixels.Unwrap(), 0,
                                              std::as_writable_bytes(std::span(actual)));
                ASSERT_TRUE(read.IsOk()) << FormatError(read.GetError());
                // Scatter original pixels directly to their covering cells, independently at each
                // mip.
                std::vector<float> expected(dw * dh, 1);
                for (unsigned y = 0; y < h; ++y)
                    for (unsigned x = 0; x < w; ++x) {
                        auto& cell = expected[(y >> (l + 1)) * dw + (x >> (l + 1))];
                        cell = (std::min)(cell, src[y * pitch + x]);
                    }
                unsigned mismatches = 0;
                for (unsigned y = 0; y < dh; ++y)
                    for (unsigned x = 0; x < dw; ++x)
                        mismatches += actual[y * row + x] != expected[y * dw + x];
                EXPECT_EQ(mismatches, 0U) << "mip " << l;
            }
        device.DestroyTexture(output.Unwrap());
        device.DestroyTexture(input.Unwrap());
        device.DestroyBuffer(upload.Unwrap());
        device.DestroyBuffer(pixels.Unwrap());
    }
    auto retired = slot.Retire(gpu, device.LastSubmittedRetirementToken());
    EXPECT_TRUE(retired.IsOk()) << FormatError(retired.GetError());
    pass.Destroy(device);
    device.DestroySampler(sampler.Unwrap());
}
} // namespace duct::tests::rendering::forward_fixture
