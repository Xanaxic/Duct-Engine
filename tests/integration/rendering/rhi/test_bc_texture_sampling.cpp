#include "engine/core/math/packing.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "tests/shared/rendering/bc_texture_fixture.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {
using namespace duct::rhi;
using duct::tests::rendering::BcTextureFixture;
using duct::tests::rendering::EncodeBcTextureFixture;

class BcTextureSampling : public duct::tests::rendering::RhiResourceContract,
                          public testing::WithParamInterface<Format> {
  protected:
    void Prepare(Format format, bool cube) {
        cube_ = cube;
        const auto support = device_->QueryTextureFormatSupport(format);
        ASSERT_TRUE(support.sampled) << FormatName(format);
        ASSERT_TRUE(support.linearFilter) << FormatName(format);
        if (cube)
            ASSERT_TRUE(support.cube) << FormatName(format);
        auto texture = device_->CreateTexture(
            {.width = 8,
             .height = 8,
             .mipLevels = 4,
             .arrayLayers = cube ? 6U : 1U,
             .format = format,
             .dimension = cube ? TextureDimension::TextureCube : TextureDimension::Texture2D,
             .usage = TextureUsage::Sampled | TextureUsage::TransferDst | TextureUsage::TransferSrc,
             .debugName = "small BC sampling fixture"});
        ASSERT_TRUE(texture.IsOk()) << texture.GetError().Message();
        source_ = texture.Unwrap();
        textures_.push_back(source_);
        auto created = duct::gpu_runtime::Runtime::Create({.device = device_.get()});
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto runtime = std::move(created).Unwrap();
        auto batchResult = runtime.BeginUploadBatch("cube BC faces and tails");
        ASSERT_TRUE(batchResult.IsOk());
        auto batch = std::move(batchResult).Unwrap();
        for (std::uint32_t face = 0; face < (cube ? 6U : 1U); ++face) {
            for (std::uint32_t mip = 0; mip < 4; ++mip) {
                const auto size = 8U >> mip;
                auto encoded = EncodeBcTextureFixture(format, size, face + mip);
                ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
                fixtures_.push_back(std::move(encoded).Unwrap());
                const auto& fixture = fixtures_.back();
                EXPECT_EQ(fixture.encoded, fixture.repeated) << "face=" << face << " mip=" << mip;
                duct::gpu_runtime::TextureUploadRequest upload{.dst = source_,
                                                               .mipLevel = mip,
                                                               .arrayLayer = face,
                                                               .width = size,
                                                               .height = size,
                                                               .format = format,
                                                               .data = fixture.encoded};
                if (cube) {
                    auto queued = runtime.QueueUpload(batch, upload);
                    ASSERT_TRUE(queued.IsOk()) << queued.GetError().Message();
                } else {
                    auto uploaded = runtime.UploadTexture2D(upload);
                    ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
                    ASSERT_TRUE(runtime.ConsumeUpload(uploaded.Unwrap()).IsOk());
                }
            }
        }
        if (cube) {
            auto submitted = runtime.SubmitUploadBatch(batch);
            ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
            ASSERT_TRUE(runtime.ConsumeUploadBatch(batch).IsOk());
        } else
            ASSERT_TRUE(runtime.AbortUploadBatch(batch).IsOk());
        ASSERT_NO_FATAL_FAILURE(ReadEncodedSubresources(format, cube));
        if (!cube)
            ASSERT_NO_FATAL_FAILURE(CopyThroughFrameCommands(format));
        RecordProperty("cpu_encoding_repeat_bytes_identical", "true");
        const auto directory = std::filesystem::path(DUCT_RHI_SHADER_DIR);
        for (auto stage : {ShaderStage::Vertex, ShaderStage::Fragment}) {
            std::string name = stage == ShaderStage::Vertex ? "bc_sample.vert"
                               : cube                       ? "bc_sample_cube.frag"
                                                            : "bc_sample.frag";
            const bool dx = device_->GetBackend() == Backend::D3D12;
            const auto path = directory / (name + (dx ? ".dxil" : ".spv"));
            std::ifstream input(path, std::ios::binary | std::ios::ate);
            ASSERT_TRUE(input.good()) << path;
            const auto size = static_cast<std::size_t>(input.tellg());
            std::vector<std::byte> bytes(size);
            input.seekg(0);
            input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
            auto module = device_->CreateShaderModule(
                {.format = dx ? ShaderBytecodeFormat::Dxil : ShaderBytecodeFormat::Spirv,
                 .stage = stage,
                 .bytecode = bytes,
                 .entryPoint = "main"});
            ASSERT_TRUE(module.IsOk()) << module.GetError().Message();
            shaders_.push_back(module.Unwrap());
        }
        const BindGroupLayoutEntry binding{.binding = 0,
                                           .type = BindingType::CombinedImageSampler,
                                           .stages = ShaderStageMask::Fragment};
        auto groupLayout = device_->CreateBindGroupLayout({.bindings = std::span{&binding, 1}});
        ASSERT_TRUE(groupLayout.IsOk());
        bindGroupLayouts_.push_back(groupLayout.Unwrap());
        const PushConstantRange push{.stages = ShaderStageMask::Fragment, .size = 16};
        auto layout = device_->CreatePipelineLayout(
            {.bindGroupLayouts = std::span{&bindGroupLayouts_.back(), 1},
             .pushConstantRanges = std::span{&push, 1}});
        ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
        layouts_.push_back(layout.Unwrap());
        auto pipeline =
            device_->CreateGraphicsPipeline({.vertexShader = shaders_[0],
                                             .fragmentShader = shaders_[1],
                                             .pipelineLayout = layout.Unwrap(),
                                             .colorAttachmentFormat = Format::R16G16B16A16_SFloat});
        ASSERT_TRUE(pipeline.IsOk()) << pipeline.GetError().Message();
        pipelines_.push_back(pipeline.Unwrap());
        auto sampler = device_->CreateSampler({.minFilter = FilterMode::Nearest,
                                               .magFilter = FilterMode::Nearest,
                                               .mipFilter = FilterMode::Nearest,
                                               .maxLod = 3});
        ASSERT_TRUE(sampler.IsOk());
        samplers_.push_back(sampler.Unwrap());
        auto group = device_->AllocateBindGroup(groupLayout.Unwrap());
        ASSERT_TRUE(group.IsOk());
        bindGroups_.push_back(group.Unwrap());
        const BindGroupWrite write{.bindGroup = group.Unwrap(),
                                   .binding = 0,
                                   .type = BindingType::CombinedImageSampler,
                                   .image = {.texture = source_, .sampler = sampler.Unwrap()}};
        ASSERT_TRUE(device_->UpdateBindGroup(std::span{&write, 1}).IsOk());
    }

    void SubmitCommandsAndWait(CommandList& commands) {
        auto targetInfo = device_->GetPresentationTargetInfo(target_);
        ASSERT_TRUE(targetInfo.IsOk());
        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_};
        rendering.colorAttachment.format = targetInfo.Unwrap().colorFormat;
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = targetInfo.Unwrap().width;
        rendering.renderHeight = targetInfo.Unwrap().height;
        ASSERT_TRUE(commands.BeginRendering(rendering).IsOk());
        ASSERT_TRUE(commands.EndRendering().IsOk());
        ASSERT_TRUE(commands.End().IsOk());
        auto submitted = device_->SubmitAndPresent(std::move(*batch_), commands);
        batch_.reset();
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        device_->WaitIdle();
    }

    void ReadEncodedSubresources(Format format, bool cube) {
        const auto block = FormatBlockLayout(format);
        for (std::uint32_t face = 0; face < (cube ? 6U : 1U); ++face) {
            for (std::uint32_t mip = 0; mip < 4; ++mip) {
                const auto size = 8U >> mip;
                const auto rowBytes = block.RowBytes(size);
                const auto pitch = std::max(
                    rowBytes, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
                const auto buffer = Buffer({.size = pitch * block.Rows(size),
                                            .usage = BufferUsage::TransferDst,
                                            .memoryUsage = MemoryUsage::GpuToCpu});
                auto read = device_->CopyTextureToBuffer(
                    source_, buffer,
                    {.bufferRowLength = pitch == rowBytes ? 0U
                                                          : static_cast<std::uint32_t>(
                                                                pitch / block.bytesPerBlock) *
                                                                block.blockWidth,
                     .subresource = {.mipLevel = mip, .arrayLayer = face},
                     .width = size,
                     .height = size});
                ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
                std::vector<std::byte> padded(pitch * block.Rows(size));
                ASSERT_TRUE(device_->ReadBuffer(buffer, 0, padded).IsOk());
                const auto& expected = fixtures_[face * 4 + mip].encoded;
                for (std::size_t row = 0; row < block.Rows(size); ++row) {
                    EXPECT_TRUE(std::equal(expected.begin() + row * rowBytes,
                                           expected.begin() + (row + 1) * rowBytes,
                                           padded.begin() + row * pitch))
                        << FormatName(format) << " face=" << face << " mip=" << mip
                        << " blockRow=" << row;
                }
            }
        }
    }

    void CopyThroughFrameCommands(Format format) {
        auto copied =
            device_->CreateTexture({.width = 8,
                                    .height = 8,
                                    .mipLevels = 4,
                                    .format = format,
                                    .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                             TextureUsage::TransferSrc});
        ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
        textures_.push_back(copied.Unwrap());
        const auto block = FormatBlockLayout(format);
        const auto pitch = static_cast<std::uint32_t>(std::max<std::uint64_t>(
            block.bytesPerBlock,
            device_->GetFeatureProfile().limits.textureUploadRowPitchAlignment));
        const auto staging = Buffer({.size = pitch,
                                     .usage = BufferUsage::TransferSrc,
                                     .memoryUsage = MemoryUsage::CpuToGpu});
        std::vector<std::byte> bytes(pitch);
        std::copy(fixtures_[3].encoded.begin(), fixtures_[3].encoded.end(), bytes.begin());
        ASSERT_TRUE(device_->WriteBuffer(staging, 0, bytes).IsOk());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        const RenderingAttachmentTarget original{.kind = RenderingAttachmentTargetKind::Texture,
                                                 .texture = source_};
        const RenderingAttachmentTarget destination{.kind = RenderingAttachmentTargetKind::Texture,
                                                    .texture = copied.Unwrap()};
        const std::array barriers{
            ResourceBarrierDesc{.texture = original,
                                .before = ResourceState::ShaderRead,
                                .after = ResourceState::CopySrc},
            ResourceBarrierDesc{.texture = destination,
                                .before = device_->GetBackend() == Backend::D3D12
                                              ? ResourceState::Common
                                              : ResourceState::Undefined,
                                .after = ResourceState::CopyDst}};
        auto transitioned = commands->TransitionResources(barriers);
        ASSERT_TRUE(transitioned.IsOk()) << transitioned.GetError().Message();
        // Rejected partial blocks must not reach either native backend.
        auto unaligned = commands->CopyTextureRegion(original, copied.Unwrap(),
                                                     {.sourceOffsetX = 1, .width = 4, .height = 4});
        EXPECT_TRUE(unaligned.IsErr());
        for (std::uint32_t mip = 0; mip < 4; ++mip) {
            auto result = commands->CopyTextureRegion(original, copied.Unwrap(),
                                                      {.sourceSubresource = {.mipLevel = mip},
                                                       .destinationSubresource = {.mipLevel = mip},
                                                       .width = 8U >> mip,
                                                       .height = 8U >> mip});
            ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
        }
        // Exercise frame-command buffer upload at the one-block 1x1 tail too.
        // The upload overwrites the tail written above; command-list callers own this dependency.
        const ResourceBarrierDesc overwrite{.texture = destination,
                                            .before = ResourceState::CopyDst,
                                            .after = ResourceState::CopyDst};
        ASSERT_TRUE(commands->TransitionResources(std::span{&overwrite, 1}).IsOk());
        auto uploaded = commands->CopyBufferToTexture(
            staging, 0, pitch, copied.Unwrap(),
            {.destinationSubresource = {.mipLevel = 3}, .width = 1, .height = 1});
        ASSERT_TRUE(uploaded.IsOk()) << uploaded.GetError().Message();
        const ResourceBarrierDesc shaderRead{.texture = destination,
                                             .before = ResourceState::CopyDst,
                                             .after = ResourceState::ShaderRead};
        ASSERT_TRUE(commands->TransitionResources(std::span{&shaderRead, 1}).IsOk());
        ASSERT_NO_FATAL_FAILURE(SubmitCommandsAndWait(*commands));
        source_ = copied.Unwrap();
    }

    void SampleAndCompare(std::uint32_t face, std::uint32_t mip) {
        const auto size = 8U >> mip;
        auto output = device_->CreateTexture(
            {.width = size,
             .height = size,
             .format = Format::R16G16B16A16_SFloat,
             .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
             .optimizedClearValue = TextureOptimizedClearValue{}});
        ASSERT_TRUE(output.IsOk());
        textures_.push_back(output.Unwrap());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                            .texture = output.Unwrap()};
        rendering.colorAttachment.format = Format::R16G16B16A16_SFloat;
        rendering.colorAttachment.finalState = ResourceState::CopySrc;
        rendering.renderWidth = rendering.renderHeight = size;
        ASSERT_TRUE(commands->BeginRendering(rendering).IsOk());
        ASSERT_TRUE(commands->SetPipeline(pipelines_.back()).IsOk());
        ASSERT_TRUE(commands->SetViewport({.width = float(size), .height = float(size)}).IsOk());
        ASSERT_TRUE(commands->SetScissor({.width = size, .height = size}).IsOk());
        ASSERT_TRUE(commands->SetBindGroup(0, layouts_.back(), bindGroups_.back()).IsOk());
        const std::array<float, 4> params{float(mip), float(face), 0, 0};
        ASSERT_TRUE(commands
                        ->PushConstants(layouts_.back(), ShaderStageMask::Fragment, 0,
                                        std::as_bytes(std::span{params}))
                        .IsOk());
        ASSERT_TRUE(commands->Draw(3).IsOk());
        ASSERT_TRUE(commands->EndRendering().IsOk());
        ASSERT_NO_FATAL_FAILURE(SubmitCommandsAndWait(*commands));
        const auto pitch = std::max<std::uint64_t>(
            size * 8, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
        const auto buffer = Buffer({.size = pitch * size,
                                    .usage = BufferUsage::TransferDst,
                                    .memoryUsage = MemoryUsage::GpuToCpu});
        auto copied =
            device_->CopyTextureToBuffer(output.Unwrap(), buffer,
                                         {.bufferRowLength = static_cast<std::uint32_t>(pitch / 8),
                                          .width = size,
                                          .height = size});
        ASSERT_TRUE(copied.IsOk()) << copied.GetError().Message();
        std::vector<std::byte> bytes(pitch * size);
        ASSERT_TRUE(device_->ReadBuffer(buffer, 0, bytes).IsOk());
        const auto& fixture = fixtures_[face * 4 + mip];
        for (std::uint32_t y = 0; y < size; ++y)
            for (std::uint32_t x = 0; x < size; ++x) {
                const auto& expected =
                    fixture.decoded[cube_ ? (size / 2) * size + size / 2 : y * size + x];
                for (std::size_t channel = 0; channel < 4; ++channel) {
                    std::uint16_t bits;
                    std::memcpy(&bits, bytes.data() + y * pitch + x * 8 + channel * 2, 2);
                    const auto actual = duct::math::HalfBitsToFloat(bits);
                    // D3D functional spec 19.5.2 permits BC1/3 endpoint interpolation error:
                    // 1/255 + .03 * endpoint span. sRGB decoding has slope at most 2.4.
                    // BC6H/7 block decoding is exact; allow FP16 output rounding, plus
                    // sRGB conversion precision for BC7_SRGB.
                    const auto format = GetParam();
                    const bool color565 =
                        format == Format::BC1_UNorm || format == Format::BC3_UNorm;
                    const bool srgb565 = format == Format::BC1_SRGB || format == Format::BC3_SRGB;
                    const float tolerance =
                        srgb565                       ? 0.085F
                        : color565                    ? 0.035F
                        : format == Format::BC5_UNorm ? 0.031F
                        : format == Format::BC7_SRGB && channel < 3
                            ? 0.003F
                            : 0.001F * std::max(1.0F, std::abs(expected[channel]));
                    EXPECT_NEAR(actual, expected[channel], tolerance)
                        << "format=" << FormatName(GetParam()) << " face=" << face << " mip=" << mip
                        << " pixel=" << x << "," << y << " channel=" << channel;
                }
            }
    }

  private:
    TextureHandle source_{};
    bool cube_ = false;
    std::vector<BcTextureFixture> fixtures_;
};

TEST_P(BcTextureSampling, EveryMipSamplesLikeCpuDecodedBlocks) {
    ASSERT_NO_FATAL_FAILURE(Prepare(GetParam(), false));
    for (std::uint32_t mip = 0; mip < 4; ++mip)
        ASSERT_NO_FATAL_FAILURE(SampleAndCompare(0, mip));
}

TEST_P(BcTextureSampling, CubeBatchPreservesSixFacesAndTailMips) {
    ASSERT_NO_FATAL_FAILURE(Prepare(GetParam(), true));
    for (std::uint32_t face = 0; face < 6; ++face)
        for (std::uint32_t mip = 0; mip < 4; ++mip)
            ASSERT_NO_FATAL_FAILURE(SampleAndCompare(face, mip));
}

INSTANTIATE_TEST_SUITE_P(Formats, BcTextureSampling,
                         testing::Values(Format::BC1_UNorm, Format::BC1_SRGB, Format::BC3_UNorm,
                                         Format::BC3_SRGB, Format::BC5_UNorm, Format::BC7_UNorm,
                                         Format::BC7_SRGB, Format::BC6H_UFloat),
                         [](const auto& info) { return FormatName(info.param); });
} // namespace
