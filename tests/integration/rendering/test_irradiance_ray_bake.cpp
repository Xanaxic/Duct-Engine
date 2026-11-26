#include "editor-app/app/product/editor_irradiance_bake_processor.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/sampling.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "shaders/common/irradiance_bake_parameters.inc"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace duct;
using namespace duct::rhi;
using tests::rendering::kResourceBackend;
using Word = render_runtime::BakeUint4;

auto WordAt(float x, float y, float z, std::uint32_t tag) -> Word {
    return {std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y),
            std::bit_cast<std::uint32_t>(z), tag};
}

class IrradianceRayBake : public tests::rendering::RhiResourceContract {
  protected:
    struct Output {
        std::vector<std::byte> energy, geometry, probeData;
        std::vector<std::vector<std::string>> frames;
    };

    auto
    BakeOpenSheet(bool abortFirstFrame,
                  resource::IrradianceGrid grid = {.bounds = {{-.5F, -.5F, -.5F}, {.5F, .5F, .5F}},
                                                   .counts = {1, 1, 1}},
                  bool preview = true) -> Result<Output> {
        // Exact open half-space fixture. On the -X side the sheet covers ~half of
        // the sphere with back-facing hits, independent of material sidedness.
        constexpr float x = .001F;
        constexpr float e = 1000.0F;
        constexpr auto participant = render_runtime::kRayBakeProbe;
        constexpr auto opaque = render_runtime::kRayBakeNoAux;
        std::vector<Word> input = {
            {4, 1, 6, 2},
            {14, 1, 16, 0},
            {16, 0, 16, 6 * DUCT_RAY_BAKE_SKY_SIZE * DUCT_RAY_BAKE_SKY_SIZE},
            {},
            WordAt(x, -e, -e, 0),
            WordAt(x, e, e, 0x80000002u),
            WordAt(x, -e, -e, 0),
            WordAt(x, e, -e, 0),
            WordAt(x, e, e, participant),
            WordAt(1, 0, 0, opaque),
            WordAt(x, -e, -e, 0),
            WordAt(x, e, e, 1),
            WordAt(x, -e, e, participant),
            WordAt(1, 0, 0, opaque),
        };
        // Black material and the standard scene-linear black cubemap.
        input.resize(16 + 3 * DUCT_RAY_BAKE_SKY_SIZE * DUCT_RAY_BAKE_SKY_SIZE);
        return Bake(input, grid, preview, abortFirstFrame);
    }

    auto BakeOppositeSheets(float frontLayerOffset) -> Result<Output> {
        constexpr float edge = 1000;
        constexpr auto participant = render_runtime::kRayBakeProbe;
        constexpr auto opaque = render_runtime::kRayBakeNoAux;
        constexpr std::uint32_t material = 6 + 4 * 8;
        constexpr std::uint32_t sky = material + 2;
        std::vector<Word> input = {
            {4, 1, 6, 8},
            {material, 1, sky, 0},
            {sky, 0, sky, 6 * DUCT_RAY_BAKE_SKY_SIZE * DUCT_RAY_BAKE_SKY_SIZE},
            {},
            WordAt(-1 - frontLayerOffset, -edge, -edge, 0),
            WordAt(1 + frontLayerOffset, edge, edge, 0x80000008u),
        };
        const auto sheet = [&](float x, float normal) {
            const auto a = WordAt(x, -edge, -edge, 0);
            const auto b = WordAt(x, edge, -edge, 0);
            const auto c = WordAt(x, edge, edge, participant);
            const auto d = WordAt(x, -edge, edge, participant);
            const auto triangle = [&](Word second, Word third) {
                second[3] = static_cast<std::uint32_t>((input.size() - 6) / 4);
                third[3] = participant;
                input.insert(input.end(), {a, second, third, WordAt(normal, 0, 0, opaque)});
            };
            if (normal > 0) {
                triangle(b, c);
                triangle(c, d);
            } else {
                triangle(c, b);
                triangle(d, c);
            }
        };
        // If traversal takes its first equal-distance candidate, these outward triangles turn
        // almost every hit into backface evidence, even though the set contains opposing sheets.
        sheet(-1, -1);
        sheet(1, 1);
        sheet(-1 - frontLayerOffset, 1);
        sheet(1 + frontLayerOffset, -1);
        input.resize(sky + 3 * DUCT_RAY_BAKE_SKY_SIZE * DUCT_RAY_BAKE_SKY_SIZE);
        return Bake(input, {.bounds = {{-.5F, -.5F, -.5F}, {.5F, .5F, .5F}}, .counts = {1, 1, 1}},
                    true, false);
    }

    auto Bake(std::span<const Word> input, resource::IrradianceGrid grid, bool preview,
              bool abortFirstFrame) -> Result<Output> {
        DUCT_TRY_ASSIGN(auto gpu, gpu_runtime::Runtime::Create({.device = device_.get()}));
        DUCT_TRY_ASSIGN(auto ray, render_runtime::RayBakeGpuScene::Create(gpu, input));
        DUCT_TRY_ASSIGN(auto library,
                        shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT));
        DUCT_TRY_ASSIGN(const auto program,
                        library.FindVariantStage({.shader = {"render_runtime.irradiance_bake"},
                                                  .variant = "default",
                                                  .entryPoint = {"main"}},
                                                 shader::Stage::Compute, kResourceBackend));
        DUCT_TRY_ASSIGN(auto bake,
                        editor::IrradianceBakeProcessor::Create(
                            *ray, program, {}, {tests::MakeUniformIrradianceVolume({33, 19}, grid)},
                            [](math::float3) { return false; }, preview));
        Output out;
        for (unsigned frameIndex = 0; frameIndex < 96 && !bake->IsComplete(); ++frameIndex) {
            auto* cmd = BeginCommands();
            if (!cmd)
                return Result<Output>::Err(ErrorCode::BackendFailure, "GPU fixture did not begin",
                                           ErrorSubsystem::Rendering);
            DUCT_TRY_ASSIGN(const auto frame, device_->GetFrameResourceContext());
            frame_graph::Graph graph;
            DUCT_TRY(bake->Append(graph, frame));
            auto& passes = out.frames.emplace_back();
            for (const auto& pass : graph.GetBuilder().GetDeclarations())
                passes.push_back(pass.name);
            if (abortFirstFrame && frameIndex == 0) {
                DUCT_TRY(cmd->End());
                DUCT_TRY(device_->AbortPresentationBatch(std::move(*batch_)));
                batch_.reset();
                DUCT_TRY(bake->FinishFrame(std::nullopt));
                EXPECT_EQ(bake->Completed(), 0U);
                continue;
            }
            DUCT_TRY(graph.Compile());
            DUCT_TRY(graph.Execute(*device_, *cmd, {}));
            if (!SubmitAndWait(*cmd))
                return Result<Output>::Err(ErrorCode::BackendFailure, "GPU fixture did not retire",
                                           ErrorSubsystem::Rendering);
            DUCT_TRY_ASSIGN(const auto token, device_->IssueCompletedRetirementToken(
                                                  GpuQueueClass::Graphics, "irradiance fixture"));
            DUCT_TRY(bake->FinishFrame(token));
            DUCT_TRY(bake->Poll());
        }
        if (!bake->IsComplete())
            return Result<Output>::Err(ErrorCode::InvalidState, "Probe fixture did not complete",
                                       ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(const auto volumes, bake->TakeData());
        const auto& data = volumes.front()->description;
        out.energy = data.irradiance;
        out.geometry = data.geometry;
        out.probeData = data.probeData;
        DUCT_TRY(bake->Shutdown());
        DUCT_TRY(ray->Shutdown());
        gpu.CollectRetired();
        EXPECT_FALSE(gpu.CaptureLeakReport().HasLeaks());
        return Result<Output>::Ok(std::move(out));
    }
};

TEST_F(IrradianceRayBake, OppositeCoplanarSheetsDoNotCountAsBackfacesForPlacement) {
    const auto result = BakeOppositeSheets(0);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& probes = result.Unwrap().probeData;
    constexpr std::size_t core = 13 * 8;
    ASSERT_GE(probes.size(), core + 8);
    for (std::size_t i = 0; i < 7; ++i)
        EXPECT_EQ(probes[core + i], std::byte{0});
    EXPECT_EQ(probes[core + 7], std::byte{0x3c});
}

TEST_F(IrradianceRayBake, DistinctFrontLayerDoesNotCancelNearestBackfaceEvidence) {
    const auto result = BakeOppositeSheets(std::nextafter(1.0F, 2.0F) - 1.0F);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& probes = result.Unwrap().probeData;
    constexpr std::size_t validHighByte = 13 * 8 + 7;
    ASSERT_GT(probes.size(), validHighByte);
    EXPECT_EQ(probes[validHighByte], std::byte{0});
}

TEST_F(IrradianceRayBake, OpenBackFacingSheetExtendsThePrefixWithoutRelocatingAir) {
    const auto result = BakeOpenSheet(false);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& frames = result.Unwrap().frames;
    const auto& probes = result.Unwrap().probeData;
    const auto name = [](std::uint32_t op, std::uint32_t first) {
        return "Probe bake/" + std::to_string(op) + "/" + std::to_string(first);
    };
    for (const auto sampleFirst : {64u, 256u})
        EXPECT_TRUE(std::ranges::any_of(frames, [&](const auto& frame) {
            return std::ranges::find(frame, name(DUCT_PROBE_RELOCATE_TRACE, sampleFirst)) !=
                   frame.end();
        }));
    for (const auto& frame : frames)
        for (const auto& pass : frame)
            EXPECT_FALSE(
                pass.starts_with("Probe bake/" + std::to_string(DUCT_PROBE_REVALIDATE) + "/"));
    constexpr std::size_t core = 13 * 8;
    ASSERT_GE(probes.size(), core + 8);
    for (std::size_t i = 0; i < 7; ++i)
        EXPECT_EQ(probes[core + i], std::byte{0});
    EXPECT_EQ(probes[core + 7], std::byte{0x3c});
}

TEST_F(IrradianceRayBake, BoundaryOnlyBatchPacksInGeometryFrameWithoutEnergyDispatches) {
    // X is fastest, so the first 32 slots are entirely within the 49-point exterior Z slice.
    const auto result = BakeOpenSheet(
        false, {.bounds = {{-2.5F, -2.5F, -.5F}, {2.5F, 2.5F, .5F}}, .counts = {5, 5, 1}});
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    bool packedFirstBatch = false;
    const auto name = [](std::uint32_t op) { return "Probe bake/" + std::to_string(op); };
    for (const auto& frame : result.Unwrap().frames) {
        for (const auto& pass : frame) {
            EXPECT_FALSE(pass.starts_with(name(DUCT_PROBE_ENERGY_TRACE) + "/"));
            EXPECT_FALSE(pass.starts_with(name(DUCT_PROBE_ENERGY_REDUCE) + "/"));
            EXPECT_NE(pass, name(DUCT_PROBE_ENERGY_STATUS));
        }
        if (std::ranges::find(frame, name(DUCT_PROBE_PACK)) != frame.end()) {
            EXPECT_NE(std::ranges::find(frame, name(DUCT_PROBE_GEOMETRY_REDUCE)), frame.end());
            EXPECT_NE(std::ranges::find(frame, "Probe readback"), frame.end());
            packedFirstBatch = true;
            break;
        }
    }
    EXPECT_TRUE(packedFirstBatch);
}

TEST_F(IrradianceRayBake, AbortedPlacementFrameReplaysTheSamePrefixAndFinalBytes) {
    const auto baseline = BakeOpenSheet(false);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    const auto aborted = BakeOpenSheet(true);
    ASSERT_TRUE(aborted.IsOk()) << FormatError(aborted.GetError());
    const auto& want = baseline.Unwrap();
    const auto& got = aborted.Unwrap();
    ASSERT_GE(got.frames.size(), 2U);
    EXPECT_EQ(got.frames[0], got.frames[1]);
    EXPECT_EQ(got.energy, want.energy);
    EXPECT_EQ(got.geometry, want.geometry);
    EXPECT_EQ(got.probeData, want.probeData);
}

TEST_F(IrradianceRayBake, OpenSheetMatchesIndependentGgxAndPreservesMixedDistanceMoments) {
    const resource::IrradianceGrid grid{.bounds = {{-.5F, -.5F, -.5F}, {.5F, .5F, .5F}},
                                        .counts = {1, 1, 1}};
    const auto result = BakeOpenSheet(false, grid, false);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& geometry = result.Unwrap().geometry;
    const auto atlas = resource::MakeIrradianceGeometryLayout(grid);
    const auto index = grid.SkyIndex(0);
    const auto read = [&](std::uint32_t x, std::uint32_t y, std::uint32_t channel) {
        const auto width = atlas.columns * 16;
        const auto texel =
            ((index / atlas.columns * 24 + y) * width + index % atlas.columns * 16 + x);
        std::uint16_t bits{};
        std::memcpy(&bits, geometry.data() + 4 * texel + 2 * channel, sizeof(bits));
        return math::HalfBitsToFloat(bits);
    };

    // The core is behind the sheet. Most +X hits are much closer than Dmax; -X rays miss.
    // At the angular boundary the splat mixes the two populations.
    double largestVariance = 0;
    for (std::uint32_t y = 1; y <= 14; ++y)
        for (std::uint32_t x = 1; x <= 14; ++x) {
            const double mean = read(x, y, 0);
            largestVariance = std::max(largestVariance, read(x, y, 1) - mean * mean);
        }
    EXPECT_GT(largestVariance, .05);

    // The reference samples GGX half-vectors directly with a separate deterministic
    // sequence. The producer instead samples octahedral ray directions and uses a Jacobian.
    const auto reference = [](math::float3 n, float roughness) {
        if (roughness == 0)
            return n.x < 0 ? 1.0 : 0.0;
        constexpr std::uint32_t samples = 1u << 17;
        const float alphaSquared = roughness * roughness * roughness * roughness;
        const auto tangent = math::Normalize(math::Cross(math::float3{0, 1, 0}, n));
        const auto bitangent = math::Cross(n, tangent);
        double visible = 0, total = 0;
        for (std::uint32_t i = 0; i < samples; ++i) {
            const auto phi = 2.F * math::kPi * (i + .5F) / samples;
            const auto v = math::RadicalInverseBase2(i);
            const auto cosH = std::sqrt((1 - v) / (1 + (alphaSquared - 1) * v));
            const auto sinH = std::sqrt(std::max(0.F, 1 - cosH * cosH));
            const auto h =
                tangent * (sinH * std::cos(phi)) + bitangent * (sinH * std::sin(phi)) + n * cosH;
            const auto ray = h * (2 * math::Dot(n, h)) - n;
            const auto cosine = std::max(0.F, math::Dot(n, ray));
            total += cosine;
            visible += ray.x < 0 ? cosine : 0;
        }
        return visible / total;
    };
    constexpr std::uint32_t row = 2;
    for (const auto column : {1u, 4u}) {
        const math::float3 n =
            math::Normalize(math::float3{(column + .5F) / 3 - 1, (row + .5F) / 3 - 1, 1.F / 3});
        for (std::uint32_t level = 0; level < 4; ++level) {
            SCOPED_TRACE(column * 4 + level);
            const auto observed = read(1 + column + 8 * (level / 2), 17 + row, level % 2);
            EXPECT_NEAR(observed, reference(n, static_cast<float>(level) / 3.F), .02);
        }
    }
}
} // namespace
