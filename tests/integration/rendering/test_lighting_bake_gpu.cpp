#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_runtime/irradiance_bake_gpu_volume.h"
#include "engine/rendering/render_runtime/lighting_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
#include "engine/rendering/render_runtime/reflection_cube_encoder.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include "tools/texture_codec/texture_codec.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <vector>

namespace {
using namespace duct;
using namespace duct::rhi;
using math::float3;
using math::float4;
using render_runtime::LightingBakeGpuOperation;
using tests::rendering::kResourceBackend;
using tests::rendering::RhiResourceContract;

// Captured RGBA16F input is independent of the processing implementation.
auto Input(std::uint32_t size, int pattern) -> render_assets::CubeRadiance {
    render_assets::CubeRadiance cube{.size = size};
    for (std::uint32_t face = 0; face < 6; ++face) {
        auto& pixels = cube.faces[face];
        for (std::uint32_t y = 0; y < size; ++y)
            for (std::uint32_t x = 0; x < size; ++x) {
                float distance = 65504;
                float3 rgb{2, 2, 2};
                if (pattern == 1) {
                    distance = ((x + y + face) % 7 == 0) ? 65504.0F
                                                         : ((x + face) % 3 == 0 ? -.125F : 100.0F);
                    rgb = {float(face + 1), float(x + 1) / size, float(y + 1) / size};
                } else if (pattern == 2 || pattern == 3) {
                    distance = face == 0 || (face == 1 && y < size / 2) ? -2.0F : 2.0F;
                    if (pattern == 3 && face == 1 && y == size / 2 && x == size / 2)
                        distance = -2;
                    rgb = {};
                } else if (pattern == 4) {
                    distance = 100;
                    rgb = {10, 10, 10};
                } else if (pattern == 6 || pattern == 7) {
                    distance = pattern == 7 && face == 0 ? 12.0F : 4.0F;
                    rgb = {};
                } else if (pattern >= 10) {
                    const auto group = (pattern - 10) / 3, delta = (pattern - 10) % 3;
                    const auto full = group == 0 ? 2U : 5U, half = group == 0 ? 4U : 1U;
                    bool back = face == full ||
                                (face == half && (group == 0 ? x >= size / 2 : y >= size / 2));
                    if (delta == 1 && face == 3 && x == size / 2 && y == size / 2)
                        back = true;
                    if (delta == 2 && face == full && x == size / 2 && y == size / 2)
                        back = false;
                    distance = back ? -2.0F : 2.0F;
                    rgb = {};
                } else if (pattern == 5) {
                    rgb = {};
                }
                if (pattern == 8 || pattern == 9) {
                    const auto direction = render_assets::CubeDirection(
                        face, 2 * (x + .5F) / size - 1, 2 * (y + .5F) / size - 1);
                    rgb = pattern == 8 ? float3{2 + direction.y, 2 + direction.y, 2 + direction.y}
                                       : float3{};
                    distance = pattern == 9 && direction.y <= 0 ? 100.0F : 65504.0F;
                }
                auto q = [](float v) { return math::HalfBitsToFloat(math::FloatToHalfBits(v)); };
                pixels.push_back({q(rgb.x), q(rgb.y), q(rgb.z), q(distance)});
            }
    }
    return cube;
}

class LightingBakeGpu : public RhiResourceContract {
  protected:
    void TearDown() override {
        if (processor_) {
            EXPECT_TRUE(processor_->Shutdown().IsOk());
            processor_.reset();
        }
        if (reflection_) {
            EXPECT_TRUE(reflection_->Shutdown().IsOk());
            reflection_.reset();
        }
        if (gpu_) {
            auto token = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                                "lighting numeric fixture close");
            EXPECT_TRUE(token.IsOk());
            if (token.IsOk())
                for (auto image : atlases_)
                    if (image.IsValid())
                        EXPECT_TRUE(gpu_->RetireTexture(image, token.Unwrap()).IsOk());
            gpu_->CollectRetired();
            EXPECT_FALSE(gpu_->CaptureLeakReport().HasLeaks());
            gpu_.reset();
        }
        RhiResourceContract::TearDown();
    }
    static auto Align(std::uint64_t value, std::uint64_t alignment) -> std::uint64_t {
        return (value + alignment - 1) / alignment * alignment;
    }
    auto Run(const render_assets::CubeRadiance& cube,
             LightingBakeGpuOperation operation = LightingBakeGpuOperation::Irradiance,
             std::uint32_t samples = 256, bool abort = false, bool includeGeometry = true)
        -> Result<std::vector<render_runtime::LightingBakeGpuStatistics>> {
        size_ = cube.size;
        DUCT_TRY_ASSIGN(auto runtime, gpu_runtime::Runtime::Create({.device = device_.get()}));
        gpu_.emplace(std::move(runtime));
        DUCT_TRY_ASSIGN(auto library,
                        shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT));
        DUCT_TRY_ASSIGN(auto package,
                        library.FindVariantStage(
                            {.shader = {"render_runtime.lighting_bake"}, .entryPoint = {"main"}},
                            shader::Stage::Compute, kResourceBackend));
        DUCT_TRY_ASSIGN(processor_, render_runtime::LightingBakeGpuProcessor::Create(
                                        *gpu_, package, size_, 1, operation));
        for (std::uint32_t face = 0; face < 6; ++face) {
            DUCT_TRY_ASSIGN(
                auto texture,
                device_->CreateTexture({.width = size_,
                                        .height = size_,
                                        .format = Format::R16G16B16A16_SFloat,
                                        .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                                                 TextureUsage::TransferSrc}));
            textures_.push_back(texture);
            const auto pitch =
                Align(size_ * 8, device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
            std::vector<std::byte> bytes(pitch * size_);
            for (std::uint32_t y = 0; y < size_; ++y)
                for (std::uint32_t x = 0; x < size_; ++x) {
                    // AppendFace consumes ordinary RH camera rows, not cube-space rows.
                    const auto p = cube.faces[face][(size_ - 1 - y) * size_ + x];
                    const std::array half{math::FloatToHalfBits(p.x), math::FloatToHalfBits(p.y),
                                          math::FloatToHalfBits(p.z), math::FloatToHalfBits(p.w)};
                    std::memcpy(bytes.data() + y * pitch + x * 8, half.data(), 8);
                }
            const auto upload = Buffer({.size = bytes.size(),
                                        .usage = BufferUsage::TransferSrc,
                                        .memoryUsage = MemoryUsage::CpuToGpu});
            DUCT_TRY(device_->WriteBuffer(upload, 0, bytes));
            DUCT_TRY(device_->CopyBufferToTexture(
                upload, texture,
                {.bufferRowLength = static_cast<std::uint32_t>(pitch / 8),
                 .width = size_,
                 .height = size_}));
        }
        render_runtime::LightingBakeGpuRequest request{.operation = operation,
                                                       .probe = 19,
                                                       .maxDistance = 8,
                                                       .offset = {.125F, -.25F, .375F},
                                                       .samples = samples,
                                                       .includeGeometry = includeGeometry};
        if (operation == LightingBakeGpuOperation::Reflection) {
            resource::ReflectionProbeResourceDesc metadata;
            metadata.probeId = {0x9181, 1};
            metadata.boxMin = {-1, -1, -1};
            metadata.boxMax = {1, 1, 1};
            metadata.blendDistance = .25F;
            DUCT_TRY_ASSIGN(reflection_, render_runtime::ReflectionBakeGpuImages::Create(
                                             *gpu_, std::span{&metadata, 1}, size_, 1));
            request.reflection = reflection_->Targets(0, 0);
        } else if (operation != LightingBakeGpuOperation::Relocation) {
            for (std::uint32_t i = 0; i < 3; ++i) {
                const auto width = i == 2 ? 1U : (i == 0 ? 8U : 16U),
                           height = i == 2 ? 1U : (i == 0 ? 8U : 24U);
                const auto format = i == 1 ? Format::R16G16_SFloat : Format::R16G16B16A16_SFloat;
                DUCT_TRY_ASSIGN(atlases_[i],
                                gpu_->CreateTexture({.width = width,
                                                     .height = height,
                                                     .format = format,
                                                     .usage = TextureUsage::Sampled |
                                                              TextureUsage::TransferDst |
                                                              TextureUsage::TransferSrc}));
                std::vector<std::byte> zero(width * height * (i == 1 ? 4 : 8));
                DUCT_TRY_ASSIGN(auto upload, gpu_->UploadTexture2D({.dst = atlases_[i],
                                                                    .width = width,
                                                                    .height = height,
                                                                    .format = format,
                                                                    .data = zero}));
                DUCT_TRY(gpu_->ConsumeUpload(upload));
                request.irradiance[i] = {atlases_[i], width, height};
            }
        }
        DUCT_TRY_ASSIGN(auto rollback,
                        device_->IssueCompletedRetirementToken(
                            GpuQueueClass::Graphics, "lighting numeric fixture rollback"));
        auto* commands = BeginCommands();
        if (!commands)
            return Result<std::vector<render_runtime::LightingBakeGpuStatistics>>::Err(
                ErrorCode::BackendFailure, "Test could not begin commands",
                ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(auto frame, device_->GetFrameResourceContext());
        frame_graph::Graph graph;
        auto recorded = [&]() -> Result<void> {
            for (std::uint32_t face = 0; face < 6; ++face) {
                const auto image = graph.GetBuilder().ImportTexture(
                    "captured_radiance", textures_[face],
                    {.width = size_,
                     .height = size_,
                     .usage = TextureUsage::Sampled | TextureUsage::TransferDst |
                              TextureUsage::TransferSrc,
                     .format = Format::R16G16B16A16_SFloat,
                     .initialState = ResourceState::ShaderRead,
                     .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
                     .outputKind = frame_graph::FrameOutputKind::Offscreen,
                     .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
                DUCT_TRY(processor_->AppendFace(graph, frame, 0, face, image));
            }
            DUCT_TRY(processor_->AppendProcess(graph, frame, rollback, request));
            DUCT_TRY(processor_->AppendReadback(graph));
            EXPECT_TRUE(processor_->Poll().Unwrap().empty());
            EXPECT_FALSE(processor_->ReadyForBatch());
            if (abort)
                return Result<void>::Ok();
            DUCT_TRY(graph.Compile());
            return graph.Execute(*device_, *commands, {});
        }();
        if (abort || recorded.IsErr()) {
            DUCT_TRY(commands->End());
            DUCT_TRY(device_->AbortPresentationBatch(std::move(*batch_)));
            batch_.reset();
            DUCT_TRY(processor_->FinishFrame(std::nullopt));
            processor_->Cancel();
            DUCT_TRY(std::move(recorded));
            return processor_->Poll();
        }
        if (!SubmitAndWait(*commands))
            return Result<std::vector<render_runtime::LightingBakeGpuStatistics>>::Err(
                ErrorCode::BackendFailure, "Test submission failed", ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(auto submitted,
                        device_->IssueCompletedRetirementToken(
                            GpuQueueClass::Graphics, "lighting numeric fixture submitted"));
        DUCT_TRY(processor_->FinishFrame(submitted));
        if (reflection_)
            reflection_->MarkUsed(frame, submitted);
        return processor_->Poll();
    }
    auto ReadHalf(TextureHandle texture, std::uint32_t width, std::uint32_t height,
                  std::uint32_t channels) -> std::vector<std::uint16_t> {
        const auto pitch = Align(width * channels * 2,
                                 device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
        const auto buffer = Buffer({.size = pitch * height,
                                    .usage = BufferUsage::TransferDst,
                                    .memoryUsage = MemoryUsage::GpuToCpu});
        auto copy = device_->CopyTextureToBuffer(
            texture, buffer,
            {.bufferRowLength = static_cast<std::uint32_t>(pitch / (channels * 2)),
             .width = width,
             .height = height});
        EXPECT_TRUE(copy.IsOk()) << FormatError(copy.GetError());
        if (copy.IsErr())
            return {};
        std::vector<std::byte> bytes(pitch * height);
        EXPECT_TRUE(device_->ReadBuffer(buffer, 0, bytes).IsOk());
        std::vector<std::uint16_t> result(width * height * channels);
        for (std::uint32_t y = 0; y < height; ++y)
            std::memcpy(result.data() + y * width * channels, bytes.data() + y * pitch,
                        width * channels * 2);
        return result;
    }
    void ExpectBorder(const std::vector<std::uint16_t>& pixels, std::uint32_t width,
                      std::uint32_t inner, std::uint32_t channels, std::uint32_t originX = 0,
                      std::uint32_t originY = 0) {
        for (std::uint32_t y = 0; y < inner + 2; ++y)
            for (std::uint32_t x = 0; x < inner + 2; ++x) {
                const auto from = resource::IrradianceBorderSource(x, y, inner);
                for (std::uint32_t c = 0; c < channels; ++c)
                    EXPECT_EQ(
                        pixels[((originY + y) * width + originX + x) * channels + c],
                        pixels[((originY + from[1]) * width + originX + from[0]) * channels + c]);
            }
    }
    auto SubmitAndWait(CommandList& commands) -> bool {
        auto info = device_->GetPresentationTargetInfo(target_);
        EXPECT_TRUE(info.IsOk());
        if (info.IsErr())
            return false;
        RenderingInfo rendering;
        rendering.colorAttachment.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_};
        rendering.colorAttachment.format = info.Unwrap().colorFormat;
        rendering.colorAttachment.finalState = ResourceState::Present;
        rendering.renderWidth = info.Unwrap().width;
        rendering.renderHeight = info.Unwrap().height;
        EXPECT_TRUE(commands.BeginRendering(rendering).IsOk());
        EXPECT_TRUE(commands.EndRendering().IsOk());
        auto frame = device_->GetFrameResourceContext();
        EXPECT_TRUE(frame.IsOk());
        EXPECT_TRUE(commands.End().IsOk());
        auto submit = device_->SubmitAndPresent(std::move(*batch_), commands);
        batch_.reset();
        EXPECT_TRUE(submit.IsOk()) << FormatError(submit.GetError());
        if (submit.IsErr())
            return false;
        EXPECT_TRUE(device_->WaitForFrameCompletion(frame.Unwrap()).IsOk());
        return !HasFailure();
    }

    std::uint32_t size_ = 0;
    std::optional<gpu_runtime::Runtime> gpu_;
    std::unique_ptr<render_runtime::LightingBakeGpuProcessor> processor_;
    std::unique_ptr<render_runtime::ReflectionBakeGpuImages> reflection_;
    std::array<TextureHandle, 3> atlases_{};
};

class LightingBakeInputs : public LightingBakeGpu,
                           public ::testing::WithParamInterface<std::pair<std::uint32_t, int>> {};
TEST_P(LightingBakeInputs, IrradianceDistanceSkyAndRelocationObeyIndependentInvariants) {
    const auto [size, pattern] = GetParam();
    const auto cube = Input(size, pattern);
    const auto completed = Run(cube);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    ASSERT_EQ(completed.Unwrap().size(), 1U);
    const auto& visibility = completed.Unwrap()[0].visibility;
    EXPECT_EQ(completed.Unwrap()[0].probe, 19U);
    const auto energy = ReadHalf(atlases_[0], 8, 8, 4);
    const auto geometry = ReadHalf(atlases_[1], 16, 24, 2);
    const auto metadata = ReadHalf(atlases_[2], 1, 1, 4);
    ASSERT_EQ(energy.size(), 256U);
    ASSERT_EQ(geometry.size(), 768U);
    ASSERT_EQ(metadata.size(), 4U);
    EXPECT_EQ(metadata[0], math::FloatToHalfBits(.125F));
    EXPECT_EQ(metadata[1], math::FloatToHalfBits(-.25F));
    EXPECT_EQ(metadata[2], math::FloatToHalfBits(.375F));
    EXPECT_EQ(metadata[3],
              math::FloatToHalfBits(visibility.backfaceFraction <= .25F ? 1.0F : 0.0F));
    for (std::size_t texel = 0; texel < 64; ++texel) {
        EXPECT_FLOAT_EQ(math::HalfBitsToFloat(energy[texel * 4 + 3]), 1);
        for (std::size_t c = 0; c < 3; ++c) {
            const auto value = math::HalfBitsToFloat(energy[texel * 4 + c]);
            EXPECT_TRUE(std::isfinite(value));
            EXPECT_GE(value, 0);
            EXPECT_LE(value, 10 * math::kPi + .05F);
            if (pattern == 0)
                EXPECT_NEAR(value, 2 * math::kPi, .01F);
            if (pattern == 4)
                EXPECT_NEAR(value, 10 * math::kPi, .05F);
            if (pattern != 0 && pattern != 1 && pattern != 4 && pattern != 8)
                EXPECT_FLOAT_EQ(value, 0);
        }
    }
    if (pattern == 8)
        for (std::uint32_t y = 1; y <= 6; ++y)
            for (std::uint32_t x = 1; x <= 6; ++x) {
                const auto n = math::UnpackNormalOctahedral({(x - .5F) / 6, (y - .5F) / 6});
                // Integral of (2 + direction.y) max(0,N.direction) over the sphere.
                const auto expected = 2 * math::kPi + 2 * math::kPi / 3 * n.y;
                EXPECT_NEAR(math::HalfBitsToFloat(energy[(y * 8 + x) * 4]), expected, .02F);
            }
    bool mixedDistance = false;
    for (std::size_t texel = 0; texel < 256; ++texel) {
        const auto first = math::HalfBitsToFloat(geometry[texel * 2]);
        const auto second = math::HalfBitsToFloat(geometry[texel * 2 + 1]);
        EXPECT_TRUE(std::isfinite(first));
        EXPECT_TRUE(std::isfinite(second));
        EXPECT_GE(first, 0);
        EXPECT_LE(first, 1);
        EXPECT_GE(second + .001F, first * first);
        EXPECT_LE(second, 1);
        if (pattern == 0 || pattern == 4 || pattern == 5 || pattern == 8 || pattern == 9) {
            EXPECT_FLOAT_EQ(first, 1);
            EXPECT_FLOAT_EQ(second, 1);
        }
        if (pattern == 2 || pattern == 3 || pattern >= 10) {
            EXPECT_FLOAT_EQ(first, .25F);
            EXPECT_FLOAT_EQ(second, .0625F);
        }
        if (pattern == 6) {
            EXPECT_FLOAT_EQ(first, .5F);
            EXPECT_FLOAT_EQ(second, .25F);
        }
        if (pattern == 7) {
            EXPECT_GE(first, .5F);
            if (first > .55F && first < .95F) {
                mixedDistance = true;
                EXPECT_GT(second, first * first + .01F);
            }
        }
    }
    if (pattern == 7)
        EXPECT_TRUE(mixedDistance); // E[d^2] must not collapse to E[d]^2.
    for (std::uint32_t y = 1; y <= 6; ++y)
        for (std::uint32_t x = 1; x <= 6; ++x)
            for (std::uint32_t level = 0; level < 4; ++level) {
                const auto value = math::HalfBitsToFloat(
                    geometry[((16 + y) * 16 + (level / 2) * 8 + x) * 2 + level % 2]);
                EXPECT_GE(value, 0);
                EXPECT_LE(value, 1);
                if (pattern == 0 || pattern == 5 || pattern == 8)
                    EXPECT_FLOAT_EQ(value, 1);
                if (pattern != 0 && pattern != 1 && pattern != 5 && pattern != 8 && pattern != 9)
                    EXPECT_FLOAT_EQ(value, 0);
                if (pattern == 9) {
                    const auto n = math::UnpackNormalOctahedral({(x - .5F) / 6, (y - .5F) / 6});
                    if (level == 0 && std::abs(n.y) > .1F)
                        EXPECT_FLOAT_EQ(value, n.y > 0 ? 1.0F : 0.0F);
                    if (level == 3)
                        EXPECT_NEAR(value, (1 + n.y) * .5F, .04F);
                }
            }
    if (pattern == 2 || (pattern >= 10 && (pattern - 10) % 3 == 0)) {
        EXPECT_FLOAT_EQ(visibility.backfaceFraction, .25F);
        EXPECT_EQ(metadata[3], math::FloatToHalfBits(1));
    }
    if (pattern == 3 || (pattern >= 10 && (pattern - 10) % 3 == 1)) {
        EXPECT_GT(visibility.backfaceFraction, .25F);
        EXPECT_EQ(metadata[3], 0);
    }
    if (pattern >= 10 && (pattern - 10) % 3 == 2)
        EXPECT_LT(visibility.backfaceFraction, .25F);
    if (pattern == 1) {
        EXPECT_FLOAT_EQ(visibility.nearestFront, 100);
        EXPECT_FLOAT_EQ(visibility.nearestBack, .125F);
        // The first equal nearest back hit is face +X, row 0, column 3; index 0 is sky.
        const auto expected =
            render_assets::CubeDirection(0, 2 * (3 + .5F) / size - 1, 2 * .5F / size - 1);
        EXPECT_NEAR(visibility.backDirection.x, expected.x, 1e-6F);
        EXPECT_NEAR(visibility.backDirection.y, expected.y, 1e-6F);
        EXPECT_NEAR(visibility.backDirection.z, expected.z, 1e-6F);
    }
    ExpectBorder(energy, 8, 6, 4);
    ExpectBorder(geometry, 16, 14, 2);
    ExpectBorder(geometry, 16, 6, 2, 0, 16);
    ExpectBorder(geometry, 16, 6, 2, 8, 16);
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeInputs,
                         ::testing::Values(std::pair{16U, 1}, std::pair{32U, 1}, std::pair{64U, 1},
                                           std::pair{32U, 0}, std::pair{64U, 0}, std::pair{32U, 4},
                                           std::pair{32U, 5}, std::pair{16U, 2}, std::pair{32U, 3},
                                           std::pair{64U, 2}, std::pair{32U, 6}, std::pair{32U, 7},
                                           std::pair{64U, 10}, std::pair{64U, 11},
                                           std::pair{64U, 12}, std::pair{64U, 13},
                                           std::pair{64U, 14}, std::pair{64U, 15},
                                           std::pair{32U, 8}, std::pair{64U, 9}));

TEST_F(LightingBakeGpu, ExactQuarterRemainsValid) {
    auto completed = Run(Input(32, 2), LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    ASSERT_EQ(completed.Unwrap().size(), 1U);
    EXPECT_FLOAT_EQ(completed.Unwrap()[0].visibility.backfaceFraction, .25F);
    EXPECT_LE(completed.Unwrap()[0].visibility.backfaceFraction, .25F);
}
TEST_F(LightingBakeGpu, ClosedSolidCubeInteriorIsEntirelyBackfacingAndInvalid) {
    auto cube = Input(32, 5);
    for (auto& face : cube.faces)
        for (auto& pixel : face)
            pixel.w = -1;
    const auto completed = Run(cube);
    ASSERT_TRUE(completed.IsOk());
    ASSERT_EQ(completed.Unwrap().size(), 1U);
    EXPECT_FLOAT_EQ(completed.Unwrap()[0].visibility.backfaceFraction, 1);
    const auto metadata = ReadHalf(atlases_[2], 1, 1, 4);
    ASSERT_EQ(metadata.size(), 4U);
    EXPECT_EQ(metadata[3], 0);
}
TEST_F(LightingBakeGpu, LaterRoundsDoNotComputeGeometry) {
    const auto completed =
        Run(Input(32, 0), LightingBakeGpuOperation::Irradiance, 256, false, false);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto geometry = ReadHalf(atlases_[1], 16, 24, 2);
    ASSERT_EQ(geometry.size(), 768U);
    for (auto bits : geometry)
        EXPECT_EQ(bits, 0);
    const auto energy = ReadHalf(atlases_[0], 8, 8, 4);
    ASSERT_EQ(energy.size(), 256U);
    EXPECT_NEAR(math::HalfBitsToFloat(energy[0]), 2 * math::kPi, .01F);
}
class LightingBakeFailures : public LightingBakeGpu, public ::testing::WithParamInterface<int> {};
TEST_P(LightingBakeFailures, InvalidDataIsReportedWithoutAValidResult) {
    const auto kind = GetParam();
    auto cube = Input(kind == 3 ? 1U : 32U, 0);
    if (kind == 0)
        cube.faces[0][0].x = std::numeric_limits<float>::quiet_NaN();
    if (kind == 1)
        cube.faces[0][0].w = std::numeric_limits<float>::infinity();
    if (kind == 2)
        for (auto& face : cube.faces)
            for (auto& p : face)
                p.x = 50000;
    const auto completed = Run(cube);
    ASSERT_TRUE(completed.IsErr());
    EXPECT_EQ(completed.GetError().Code(), ErrorCode::InvalidData);
    const auto expectedBit = kind < 2 ? 1U : kind == 2 ? 2U : 4U;
    const auto& message = completed.GetError().Message();
    const auto marker = message.find("flags=");
    ASSERT_NE(marker, std::string::npos) << FormatError(completed.GetError());
    std::uint32_t flags = 0;
    const auto parsed =
        std::from_chars(message.data() + marker + 6, message.data() + message.size(), flags);
    ASSERT_EQ(parsed.ec, std::errc{});
    EXPECT_NE(flags & expectedBit, 0U);
    processor_->Cancel();
    ASSERT_TRUE(processor_->Poll().IsOk());
    EXPECT_TRUE(processor_->IsComplete());
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeFailures, ::testing::Values(0, 1, 2, 3));

class LightingBakeReflections
    : public LightingBakeGpu,
      public ::testing::WithParamInterface<std::pair<std::uint32_t, std::uint32_t>> {};
TEST_P(LightingBakeReflections, CompleteFaceMipChainsPreserveConstantRadiance) {
    const auto [size, samples] = GetParam();
    const auto completed = Run(Input(size, 0), LightingBakeGpuOperation::Reflection, samples);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto images = reflection_->Targets(0, 0);
    ASSERT_EQ(images.size(), 6ULL * std::bit_width(size));
    for (std::size_t image = 0; image < images.size(); ++image) {
        const auto extent = size >> (image % std::bit_width(size));
        const auto actual = ReadHalf(images[image], extent, extent, 4);
        ASSERT_EQ(actual.size(), extent * extent * 4ULL);
        for (std::size_t texel = 0; texel < actual.size(); texel += 4) {
            for (std::size_t c = 0; c < 3; ++c)
                EXPECT_NEAR(math::HalfBitsToFloat(actual[texel + c]), 2, .01F);
            EXPECT_FLOAT_EQ(math::HalfBitsToFloat(actual[texel + 3]), 1);
        }
    }
}
INSTANTIATE_TEST_SUITE_P(SameInput, LightingBakeReflections,
                         ::testing::Values(std::pair{32U, 256U}, std::pair{128U, 16U},
                                           std::pair{128U, 64U}, std::pair{128U, 256U},
                                           std::pair{1U, 256U}));
TEST_F(LightingBakeGpu, ReflectionMipZeroPreservesAllFacePixelsAndRows) {
    const auto cube = Input(32, 1);
    const auto completed = Run(cube, LightingBakeGpuOperation::Reflection);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto images = reflection_->Targets(0, 0);
    for (std::size_t face = 0; face < 6; ++face) {
        const auto actual = ReadHalf(images[face * 6], 32, 32, 4);
        ASSERT_EQ(actual.size(), 32U * 32 * 4);
        for (std::size_t pixel = 0; pixel < cube.faces[face].size(); ++pixel) {
            const auto p = cube.faces[face][pixel];
            const std::array expected{p.x, p.y, p.z, 1.0F};
            for (std::size_t c = 0; c < 4; ++c)
                EXPECT_EQ(actual[pixel * 4 + c], math::FloatToHalfBits(expected[c]));
        }
    }
}
TEST_F(LightingBakeGpu, ReflectionRoughnessOneMatchesCosineIntegralOfDirectionalRadiance) {
    const auto completed = Run(Input(16, 8), LightingBakeGpuOperation::Reflection, 1024);
    ASSERT_TRUE(completed.IsOk()) << FormatError(completed.GetError());
    const auto images = reflection_->Targets(0, 0);
    ASSERT_EQ(images.size(), 30U);
    // L(d)=2+d.y; the roughness-one normalized cosine integral is 2+(2/3)N.y.
    // Use the environment filter's existing 1024-sample / .025 precision contract.
    const std::array expected{2.0F, 2.0F, 2 + 2.0F / 3, 2 - 2.0F / 3, 2.0F, 2.0F};
    for (std::size_t face = 0; face < 6; ++face) {
        const auto pixel = ReadHalf(images[face * 5 + 4], 1, 1, 4);
        ASSERT_EQ(pixel.size(), 4U);
        for (std::size_t channel = 0; channel < 3; ++channel)
            EXPECT_NEAR(math::HalfBitsToFloat(pixel[channel]), expected[face], .025F);
    }
}

TEST_F(LightingBakeGpu, AbortedProductFrameReturnsNoStatisticsAndRetires) {
    const auto completed = Run(Input(32, 0), LightingBakeGpuOperation::Irradiance, 256, true);
    ASSERT_TRUE(completed.IsOk());
    EXPECT_TRUE(completed.Unwrap().empty());
    EXPECT_TRUE(processor_->IsComplete());
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk());
    auto package = library.Unwrap().FindVariantStage(
        {.shader = {"render_runtime.lighting_bake"}, .entryPoint = {"main"}},
        shader::Stage::Compute, kResourceBackend);
    ASSERT_TRUE(package.IsOk());
    auto shared = render_runtime::LightingBakeGpuProcessor::Create(
        *gpu_, package.Unwrap(), 32, 1, LightingBakeGpuOperation::Irradiance, processor_.get());
    ASSERT_TRUE(shared.IsOk());
    auto* unrelated = BeginCommands();
    ASSERT_NE(unrelated, nullptr);
    ASSERT_TRUE(processor_->Shutdown().IsOk());
    processor_.reset();
    ASSERT_TRUE(unrelated->End().IsOk());
    ASSERT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
    batch_.reset();
    ASSERT_TRUE(shared.Unwrap()->Shutdown().IsOk());
}

TEST_F(LightingBakeGpu, FinalReflectionEncodingStreamsCompleteResultsWithinAContendedBudget) {
    constexpr std::uint64_t budget = 64;
    auto created = gpu_runtime::Runtime::Create({.device = device_.get(),
                                                 .debugName = "reflection_encoding_budget",
                                                 .readbackQueueCapacityBytes = budget});
    ASSERT_TRUE(created.IsOk());
    auto gpu = std::move(created).Unwrap();
    std::array<resource::ReflectionProbeResourceDesc, 2> metadata;
    for (std::size_t probe = 0; probe < metadata.size(); ++probe) {
        auto& value = metadata[probe];
        value.probeId = {0x7193, probe + 1};
        value.boxMin = {-1, -1, -1};
        value.boxMax = {1, 1, 1};
        value.blendDistance = .25F;
        value.sourceScene = {0x7194, 1};
        value.sourceSceneRevision = "known-constant-blocks";
    }
    auto allocated = render_runtime::ReflectionBakeGpuImages::Create(gpu, metadata, 8, 1);
    ASSERT_TRUE(allocated.IsOk());
    auto images = std::move(allocated).Unwrap();
    const auto sources = images->Sources(0);
    const auto color = [](std::size_t probe, std::size_t face, std::size_t mip, std::uint32_t x,
                          std::uint32_t y) -> std::array<float, 4> {
        // BC6H UF16's zero/max endpoint codes decode exactly to 0/65504. Binary block
        // signatures test addressing without inventing a tolerance for lossy RGB compression.
        // https://learn.microsoft.com/en-us/windows/win32/direct3d11/bc6h-format
        const auto signature = 1 + probe * 64 + face * 8 + mip * 4 + x / 4 + 2 * (y / 4);
        const auto pixel = (y % 4) * 4 + x % 4;
        const bool bit = pixel == 0   ? ((probe + face + mip) & 1) != 0
                         : pixel == 1 ? ((probe + face + mip) & 1) == 0
                                      : ((signature >> ((pixel - 2) % 8)) & 1) != 0;
        const auto value = bit ? 65504.0F : 0.0F;
        return {value, value, value, 1};
    };
    for (std::size_t probe = 0; probe < sources.size(); ++probe)
        for (std::size_t index = 0; index < sources[probe].images.size(); ++index) {
            const auto mip = index % sources[probe].metadata->mipLevels;
            const auto face = index / sources[probe].metadata->mipLevels;
            const auto extent = sources[probe].metadata->size >> mip;
            std::vector<std::byte> pixels(static_cast<std::size_t>(extent) * extent * 8);
            for (std::uint32_t y = 0; y < extent; ++y)
                for (std::uint32_t x = 0; x < extent; ++x) {
                    const auto rgba = color(probe, face, mip, x, y);
                    for (std::size_t channel = 0; channel < 4; ++channel) {
                        const auto half = math::FloatToHalfBits(rgba[channel]);
                        std::memcpy(pixels.data() + (y * extent + x) * 8 + channel * 2, &half, 2);
                    }
                }
            auto uploaded = gpu.UploadTexture2D({.dst = sources[probe].images[index],
                                                 .width = extent,
                                                 .height = extent,
                                                 .format = Format::R16G16B16A16_SFloat,
                                                 .data = pixels});
            ASSERT_TRUE(uploaded.IsOk());
            ASSERT_TRUE(gpu.ConsumeUpload(uploaded.Unwrap()).IsOk());
        }
    auto library = shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk());
    auto package = library.Unwrap().FindVariantStage(
        {.shader = {"render_runtime.reflection_cube_encode"}, .entryPoint = {"main"}},
        shader::Stage::Compute, kResourceBackend);
    ASSERT_TRUE(package.IsOk());
    auto encoding = render_runtime::ReflectionCubeEncoder::Create(gpu, package.Unwrap());
    ASSERT_TRUE(encoding.IsOk());
    auto encoder = std::move(encoding).Unwrap();
    std::vector<resource::ReflectionProbeData> results;
    for (const bool cancelAfterTwo : {true, false}) {
        ASSERT_TRUE(encoder->StartGpu(sources).IsOk());
        auto occupied = gpu.EnqueueReadback(budget, "full readback occupancy");
        ASSERT_TRUE(occupied.IsOk());
        auto proof = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                            "encoder_budget_blocked");
        ASSERT_TRUE(proof.IsOk());
        frame_graph::Graph deferred;
        const auto deferredStatus = encoder->AppendCommands(deferred, {}, proof.Unwrap());
        EXPECT_TRUE(deferredStatus.IsOk());
        EXPECT_TRUE(deferred.GetBuilder().GetResourceDeclarations().empty());
        ASSERT_TRUE(gpu.AbortReadback(occupied.Unwrap()).IsOk());
        if (deferredStatus.IsErr()) {
            EXPECT_TRUE(encoder->FinishFrame(std::nullopt).IsOk());
            EXPECT_TRUE(encoder->Shutdown().IsOk());
            EXPECT_TRUE(images->Shutdown().IsOk());
            gpu.CollectRetired();
            FAIL() << FormatError(deferredStatus.GetError());
        }
        auto competing = gpu.EnqueueReadback(32, "other readback occupancy");
        ASSERT_TRUE(competing.IsOk());
        auto competingTicket = competing.Unwrap();
        int submissions = 0;
        for (; submissions < 64 && !encoder->IsRetired(); ++submissions) {
            EXPECT_TRUE(encoder->TakeResults().empty()); // No partial probe set escapes.
            auto rollback = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                                   "encoder_budget_rollback");
            ASSERT_TRUE(rollback.IsOk());
            auto* commands = BeginCommands();
            ASSERT_NE(commands, nullptr);
            auto frame = device_->GetFrameResourceContext();
            ASSERT_TRUE(frame.IsOk());
            frame_graph::Graph graph;
            auto recorded = encoder->AppendCommands(graph, frame.Unwrap(), rollback.Unwrap());
            for (const auto& resource : graph.GetBuilder().GetResourceDeclarations())
                if (resource.buffer.IsValid())
                    EXPECT_LE(resource.bufferDesc.sizeBytes, budget);
            if (recorded.IsOk())
                recorded = graph.Compile();
            if (recorded.IsOk())
                recorded = graph.Execute(*device_, *commands, {});
            if (recorded.IsErr()) {
                EXPECT_TRUE(commands->End().IsOk());
                EXPECT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
                batch_.reset();
                EXPECT_TRUE(encoder->FinishFrame(std::nullopt).IsOk());
                if (competingTicket.IsValid())
                    EXPECT_TRUE(gpu.AbortReadback(competingTicket).IsOk());
                EXPECT_TRUE(encoder->Shutdown().IsOk());
                EXPECT_TRUE(images->Shutdown().IsOk());
                gpu.CollectRetired();
                FAIL() << FormatError(recorded.GetError());
            }
            ASSERT_TRUE(SubmitAndWait(*commands));
            auto submitted = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                                    "encoder_budget_submitted");
            ASSERT_TRUE(submitted.IsOk());
            ASSERT_TRUE(encoder->FinishFrame(submitted.Unwrap()).IsOk());
            images->MarkUsed(frame.Unwrap(), submitted.Unwrap());
            EXPECT_LE(gpu.CaptureLedgerSnapshot().readbackQueueInFlightBytes, budget);
            ASSERT_TRUE(encoder->Poll().IsOk());
            if (submissions == 1) {
                ASSERT_TRUE(gpu.AbortReadback(competingTicket).IsOk());
                competingTicket = {};
                if (cancelAfterTwo) {
                    encoder->Cancel();
                    ASSERT_TRUE(encoder->Poll().IsOk());
                    EXPECT_TRUE(encoder->IsRetired());
                    EXPECT_TRUE(encoder->TakeResults().empty());
                    break;
                }
            }
        }
        ASSERT_FALSE(competingTicket.IsValid());
        ASSERT_TRUE(encoder->IsRetired());
        if (!cancelAfterTwo) {
            EXPECT_GT(submissions, 2);
            results = encoder->TakeResults();
        }
        gpu.CollectRetired();
        EXPECT_EQ(gpu.CaptureLedgerSnapshot().readbackQueueInFlightBytes, 0U);
    }
    ASSERT_EQ(results.size(), sources.size());
    for (std::size_t probe = 0; probe < results.size(); ++probe) {
        const auto& desc = *results[probe];
        EXPECT_EQ(desc.probeId, metadata[probe].probeId);
        EXPECT_EQ(desc.sourceSceneRevision, metadata[probe].sourceSceneRevision);
        ASSERT_TRUE(resource::ValidateReflectionProbe(desc).IsOk());
        EXPECT_EQ(desc.format, resource::TextureFormat::BC6H_UFloat);
        std::size_t offset = 0;
        for (std::size_t face = 0; face < 6; ++face)
            for (std::size_t mip = 0; mip < desc.mipLevels; ++mip) {
                const auto extent = desc.size >> mip;
                const auto blocks = (extent + 3) / 4;
                const auto size = static_cast<std::size_t>(blocks) * blocks * 16;
                auto decoded = texture_codec::DecodeImage(
                    {extent, extent, desc.format, std::span(desc.pixels).subspan(offset, size)});
                ASSERT_TRUE(decoded.IsOk());
                ASSERT_EQ(decoded.Unwrap().size(), static_cast<std::size_t>(extent) * extent);
                for (std::uint32_t y = 0; y < extent; ++y)
                    for (std::uint32_t x = 0; x < extent; ++x)
                        for (std::size_t channel = 0; channel < 3; ++channel)
                            EXPECT_FLOAT_EQ(decoded.Unwrap()[y * extent + x][channel],
                                            color(probe, face, mip, x, y)[channel]);
                offset += size;
            }
        EXPECT_EQ(offset, desc.pixels.size());
    }
    ASSERT_TRUE(encoder->Shutdown().IsOk());
    ASSERT_TRUE(images->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_FALSE(gpu.CaptureLeakReport().HasLeaks());
}

TEST_F(LightingBakeGpu, RoundCloneAndCompleteTierExportStreamWithinTheReadbackBudget) {
    constexpr std::uint64_t budget = 4096;
    auto created = gpu_runtime::Runtime::Create({.device = device_.get(),
                                                 .debugName = "lighting_export_test",
                                                 .stagingRingCapacityBytes = budget,
                                                 .readbackQueueCapacityBytes = budget});
    ASSERT_TRUE(created.IsOk());
    auto gpu = std::move(created).Unwrap();
    auto grid = resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2);
    ASSERT_TRUE(grid.IsOk());
    const auto seed = tests::MakeUniformIrradianceVolume({0x7192, 1}, grid.Unwrap(), {2, 4, 8});
    auto initialized = render_runtime::IrradianceBakeGpuVolume::Create(gpu, seed);
    ASSERT_TRUE(initialized.IsOk());
    auto original = std::move(initialized).Unwrap();
    auto copied = render_runtime::IrradianceBakeGpuVolume::Clone(original);
    ASSERT_TRUE(copied.IsOk());
    auto clone = std::move(copied).Unwrap();
    clone->RequestExport();
    resource::IrradianceVolumeData exported;
    int submissions = 0;
    for (; submissions < 64 && !exported; ++submissions) {
        ASSERT_TRUE(clone->Poll().IsOk());
        exported = clone->TakeExport();
        if (exported)
            break;
        auto rollback = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                               "lighting_export_rollback");
        ASSERT_TRUE(rollback.IsOk());
        auto* commands = BeginCommands();
        ASSERT_NE(commands, nullptr);
        auto frame = device_->GetFrameResourceContext();
        ASSERT_TRUE(frame.IsOk());
        frame_graph::Graph graph;
        auto appended = clone->AppendPrepare(graph);
        if (appended.IsOk())
            appended = clone->AppendExport(graph, frame.Unwrap(), rollback.Unwrap());
        auto compiled =
            appended.IsOk() ? graph.Compile() : Result<void>::Err(Error{appended.GetError()});
        // Restore frame ownership before reporting a graph failure, so the test's diagnostic is
        // not hidden by shutdown attempting to retire resources during an active frame.
        if (compiled.IsErr()) {
            EXPECT_TRUE(clone->FinishFrame(frame.Unwrap(), std::nullopt).IsOk());
            EXPECT_TRUE(commands->End().IsOk());
            EXPECT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
            batch_.reset();
            FAIL() << FormatError(compiled.GetError());
        }
        auto executed = graph.Execute(*device_, *commands, {});
        if (executed.IsErr()) {
            EXPECT_TRUE(clone->FinishFrame(frame.Unwrap(), std::nullopt).IsOk());
            EXPECT_TRUE(commands->End().IsOk());
            EXPECT_TRUE(device_->AbortPresentationBatch(std::move(*batch_)).IsOk());
            batch_.reset();
            FAIL() << FormatError(executed.GetError());
        }
        ASSERT_TRUE(SubmitAndWait(*commands));
        auto token = device_->IssueCompletedRetirementToken(GpuQueueClass::Graphics,
                                                            "lighting_export_submitted");
        ASSERT_TRUE(token.IsOk());
        ASSERT_TRUE(clone->FinishFrame(frame.Unwrap(), token.Unwrap()).IsOk());
        EXPECT_LE(gpu.CaptureLedgerSnapshot().readbackQueueInFlightBytes, budget);
    }
    ASSERT_TRUE(exported);
    EXPECT_GT(submissions, 1);
    EXPECT_EQ(exported->description.irradiance, seed.irradiance);
    EXPECT_EQ(exported->description.geometry, seed.geometry);
    EXPECT_EQ(exported->description.probeData, seed.probeData);
    EXPECT_EQ(exported->description.volumeId, seed.volumeId);
    ASSERT_TRUE(clone->Shutdown().IsOk());
    clone.reset();
    ASSERT_TRUE(original->Shutdown().IsOk());
    original.reset();
    gpu.CollectRetired();
    EXPECT_EQ(gpu.CaptureLedgerSnapshot().readbackTicketCount, 0U);
}

} // namespace
