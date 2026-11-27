#include "engine/core/math/packing.h"
#include "engine/rendering/render_runtime/lightmap_bake_gpu_processor.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "shaders/src/common/lightmap_bake_constants.inc"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"

#include <array>
#include <bit>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <numeric>
#include <optional>
#include <vector>

namespace {
using namespace duct;
using namespace duct::rhi;
using tests::rendering::kResourceBackend;

using Word = std::array<std::uint32_t, 4>;

class LightmapDenoise : public tests::rendering::RhiResourceContract {
  protected:
    struct Blocker {
        float depth;
        bool receiverTwin;
    };

    void Bake(float sky, std::uint32_t fixedPairs, std::vector<std::byte>& pixels,
              bool banded = false, std::optional<Blocker> blocker = std::nullopt,
              bool pointLight = false) {
        const auto word = [](float value) { return std::bit_cast<std::uint32_t>(value); };
        constexpr std::uint32_t blockerId = 10;
        constexpr std::uint32_t skyTexels = 6 * 32 * 32;
        const std::uint32_t lightStart = blocker ? 12 : 4;
        const std::uint32_t skyStart = lightStart + (pointLight ? 4 : 0);
        std::vector<Word> packed(skyStart + skyTexels / 2);
        packed[2] = {0, 0, skyStart, skyTexels};
        if (blocker) {
            const auto z = word(blocker->depth);
            packed[0] = {4, 1, 6, 1};
            packed[1] = {10, 1, 0, 0};
            packed[4] = {word(-100), word(-100), z, 0};
            packed[5] = {word(100), word(100), z, 0x80000001u};
            packed[6] = {word(-100), word(-100), z, 0};
            packed[7] = {0, word(100), z, blockerId};
            packed[8] = {word(100), word(-100), z, DUCT_RAY_BAKE_LIGHTMAP};
            packed[9] = {0, 0, word(-1), DUCT_RAY_BAKE_NO_AUX};
            if (pointLight) {
                // The blocker covers x <= 0 at z=.5, so every center strictly
                // to its right sees the emitter on the x=0 axis.
                packed[6][0] = 0;
                packed[7] = {word(-100), 0, z, blockerId};
                packed[8] = {0, word(100), z, DUCT_RAY_BAKE_LIGHTMAP};
            }
        }
        if (pointLight) {
            packed[2][0] = lightStart;
            packed[2][1] = 1;
            packed[lightStart] = {0, 0, word(1.F), word(2.F)};
            packed[lightStart + 2] = {word(1.F), word(1.F), word(1.F), word(1.F)};
            packed[lightStart + 3][1] = 1U << 31;
        }
        const auto h = static_cast<std::uint32_t>(math::FloatToHalfBits(sky));
        std::fill(packed.begin() + skyStart, packed.end(),
                  Word{h | (h << 16), h, h | (h << 16), h});

        gpu_runtime::CreateDesc runtimeDesc{.device = device_.get()};
        if (banded) {
            const auto& l = device_->GetFeatureProfile().limits;
            const auto align = std::lcm(
                16ULL, std::max(l.bufferCopyOffsetAlignment, l.textureUploadOffsetAlignment));
            const auto row = std::lcm(
                align, std::max(l.bufferCopyRowPitchAlignment, l.textureUploadRowPitchAlignment));
            const auto pitch = (8ULL * kWidth + row - 1) / row * row;
            runtimeDesc.readbackQueueCapacityBytes = 2ULL * pitch * 3;
        }
        auto runtime = gpu_runtime::Runtime::Create(runtimeDesc);
        ASSERT_TRUE(runtime.IsOk()) << FormatError(runtime.GetError());
        auto gpu = std::move(runtime).Unwrap();
        auto uploaded = render_runtime::RayBakeGpuScene::Create(gpu, packed);
        ASSERT_TRUE(uploaded.IsOk()) << FormatError(uploaded.GetError());
        auto rays = std::move(uploaded).Unwrap();
        const auto compare = tests::rendering::detail::ReadEnvironmentVariable(
            "DUCT_LIGHTMAP_TRACE_DIAGNOSTIC_SHADERS");
        ASSERT_TRUE(compare.IsOk()) << FormatError(compare.GetError());
        const auto library = shader::Library::LoadFromPackageRoot(
            compare.Unwrap().value_or(DUCT_SHADER_PACKAGE_ROOT));
        ASSERT_TRUE(library.IsOk()) << FormatError(library.GetError());
        const auto package = library.Unwrap().FindVariantStage(
            {.shader = {"render_runtime.lightmap_bake"}, .entryPoint = {"main"}},
            shader::Stage::Compute, kResourceBackend);
        ASSERT_TRUE(package.IsOk()) << FormatError(package.GetError());
        auto created = render_runtime::LightmapBakeGpuProcessor::Create(*rays, package.Unwrap(),
                                                                        kWidth, fixedPairs);
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        auto processor = std::move(created).Unwrap();

        constexpr auto one = std::bit_cast<std::uint32_t>(1.F);
        std::array<std::array<Word, 4>, kWidth * kHeight> items{};
        for (std::uint32_t y = 0; y < kHeight; ++y) {
            for (std::uint32_t x = 0; x < kWidth; ++x) {
                const auto positionX =
                    pointLight ? (static_cast<float>(x) - 5.5F) * .02F : x * .02F;
                items[y * kWidth + x] = {
                    Word{word(positionX), std::bit_cast<std::uint32_t>(y * .02F), 0, UINT32_MAX},
                    Word{0, 0, one, 0}, Word{0, 0, one, 5},
                    Word{word(.02F), blocker && blocker->receiverTwin ? blockerId + 2 : 1, 0, 0}};
            }
        }
        const auto began = processor->BeginBlock({.seedLo = 17,
                                                  .seedHi = 38,
                                                  .receiverW = kWidth,
                                                  .receiverH = kHeight,
                                                  .width = kWidth,
                                                  .height = kHeight,
                                                  .coreW = kWidth,
                                                  .coreH = kHeight},
                                                 std::as_bytes(std::span{items}));
        ASSERT_TRUE(began.IsOk()) << FormatError(began.GetError());
        for (unsigned i = 0; i < 32 && !processor->IsComplete(); ++i) {
            auto* cmd = BeginCommands();
            ASSERT_NE(cmd, nullptr);
            const auto frame = device_->GetFrameResourceContext();
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
            frame_graph::Graph graph;
            const auto append = processor->Append(graph, frame.Unwrap());
            ASSERT_TRUE(append.IsOk()) << FormatError(append.GetError());
            const auto compile = graph.Compile();
            ASSERT_TRUE(compile.IsOk()) << FormatError(compile.GetError());
            const auto execute = graph.Execute(*device_, *cmd, {});
            ASSERT_TRUE(execute.IsOk()) << FormatError(execute.GetError());
            ASSERT_TRUE(SubmitAndWait(*cmd));
            const auto finished = processor->FinishFrame(
                GpuRetirementToken{.queue = GpuQueueClass::Graphics,
                                   .progress = device_->GetLastSubmittedGpuProgress(),
                                   .frameSerial = frame.Unwrap().frameSerial});
            ASSERT_TRUE(finished.IsOk()) << FormatError(finished.GetError());
            const auto poll = processor->Poll();
            ASSERT_TRUE(poll.IsOk()) << FormatError(poll.GetError());
        }
        ASSERT_TRUE(processor->IsComplete());
        const auto output = processor->CorePixels();
        ASSERT_EQ(output.size(), 16ULL * items.size());
        pixels.assign(output.begin(), output.end());
        ASSERT_TRUE(processor->Shutdown().IsOk());
        ASSERT_TRUE(rays->Shutdown().IsOk());
        gpu.CollectRetired();
    }

    static constexpr std::uint32_t kWidth = 13, kHeight = 7;

    static auto Channel(const std::vector<std::byte>& bytes, std::size_t plane, std::size_t texel,
                        std::size_t channel) -> std::uint16_t {
        std::uint16_t half;
        std::memcpy(&half, bytes.data() + ((plane * kWidth * kHeight + texel) * 4 + channel) * 2,
                    sizeof(half));
        return half;
    }
};

TEST_F(LightmapDenoise, IndependentPilotAndFivePassesConserveUniformSky) {
    constexpr float sky = .125F;
    std::vector<std::byte> preview, final;
    ASSERT_NO_FATAL_FAILURE(Bake(sky, DUCT_LM_PREVIEW_PAIRS, preview));
    ASSERT_NO_FATAL_FAILURE(Bake(sky, 0, final));
    const auto expected = math::FloatToHalfBits(sky * std::numbers::pi_v<float>);
    for (const auto* bytes : {&preview, &final}) {
        for (std::size_t i = 0; i < kWidth * kHeight; ++i) {
            EXPECT_EQ(Channel(*bytes, 0, i, 3), math::FloatToHalfBits(1.F));
            for (std::size_t c = 0; c < 3; ++c) {
                EXPECT_NEAR(Channel(*bytes, 0, i, c), expected, 1);
                EXPECT_EQ(Channel(*bytes, 1, i, c), 0u);
            }
        }
    }
}

TEST_F(LightmapDenoise, BandedReadbackKeepsBlackCoverageAndDirection) {
    std::vector<std::byte> pixels;
    ASSERT_NO_FATAL_FAILURE(Bake(0.F, DUCT_LM_PREVIEW_PAIRS, pixels, true));
    for (std::size_t i = 0; i < kWidth * kHeight; ++i) {
        EXPECT_EQ(Channel(pixels, 0, i, 3), math::FloatToHalfBits(1.F));
        for (std::size_t c = 0; c < 3; ++c) {
            EXPECT_EQ(Channel(pixels, 0, i, c), 0u);
            EXPECT_EQ(Channel(pixels, 1, i, c), 0u);
        }
    }
}

TEST_F(LightmapDenoise, ReceiverCounterfaceIsSelfButMicrometreWallStillOccludes) {
    constexpr float sky = .125F;
    std::vector<std::byte> twin, exactContact, thinWall;
    ASSERT_NO_FATAL_FAILURE(Bake(sky, 64, twin, false, Blocker{0.F, true}));
    ASSERT_NO_FATAL_FAILURE(Bake(sky, 64, exactContact, false, Blocker{0.F, false}));
    ASSERT_NO_FATAL_FAILURE(Bake(sky, 64, thinWall, false, Blocker{.000001F, false}));
    const auto expected = math::FloatToHalfBits(sky * std::numbers::pi_v<float>);
    for (std::size_t i = 0; i < kWidth * kHeight; ++i) {
        EXPECT_NEAR(Channel(twin, 0, i, 0), expected, 1);
        EXPECT_EQ(Channel(exactContact, 0, i, 0), 0u);
        EXPECT_EQ(Channel(thinWall, 0, i, 0), 0u);
    }
}

TEST_F(LightmapDenoise, ConvergedPointLightKeepsThePeakAndOneTexelShadowEdge) {
    std::vector<std::byte> unobstructed, shadow;
    ASSERT_NO_FATAL_FAILURE(Bake(0.F, 64, unobstructed, false, std::nullopt, true));
    ASSERT_NO_FATAL_FAILURE(Bake(0.F, 64, shadow, false, Blocker{.5F, false}, true));

    std::array<float, kWidth> visibility{};
    for (std::uint32_t x = 0; x < kWidth; ++x) {
        const auto i = (kHeight / 2) * kWidth + x;
        const auto full = math::HalfBitsToFloat(Channel(unobstructed, 0, i, 0));
        ASSERT_GT(full, .8F);
        visibility[x] = math::HalfBitsToFloat(Channel(shadow, 0, i, 0)) / full;
    }
    const auto crossing = [&](float v) {
        for (std::uint32_t x = 1; x < kWidth; ++x)
            if (visibility[x - 1] < v && visibility[x] >= v)
                return x - 1 + (v - visibility[x - 1]) / (visibility[x] - visibility[x - 1]);
        return static_cast<float>(kWidth);
    };
    const auto low = crossing(.1F), high = crossing(.9F);
    std::printf("[Lightmap shadow] 10-90 width=%.6f texels; edge=(%.6f,%.6f)\n", high - low,
                visibility[5], visibility[6]);
    EXPECT_LT(high, kWidth);
    EXPECT_NEAR(high - low, .8F, .05F);
    EXPECT_NEAR(visibility[6], 1.F, .001F);
}
} // namespace
