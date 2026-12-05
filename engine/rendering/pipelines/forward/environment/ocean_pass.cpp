#include "ocean_pass.h"

#include "ocean_quadtree.h"
#include "ocean_ssr_pass.h"
#include "physical_sky_pass.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <numeric>
#include <string>

namespace duct::render_pipeline_forward {
namespace {

namespace fg = frame_graph;
using namespace rhi;
constexpr auto kUsage = TextureUsage::Storage | TextureUsage::Sampled;
constexpr auto kHdr = Format::R16G16B16A16_SFloat;
constexpr auto kCompute = fg::FrameAccessStage::ComputeShader;
constexpr auto kGraphics = fg::FrameQueueIntent::Graphics;
constexpr auto kSampleStages =
    ShaderStageMask::Compute | ShaderStageMask::Vertex | ShaderStageMask::Fragment;
constexpr auto kPatchUsage = BufferUsage::Storage | BufferUsage::TransferDst;
constexpr unsigned kIndexCount = 6 * kOceanPatchCells * kOceanPatchCells;

enum ProgramId {
    Init,
    Evolve,
    Pack,
    Horizontal,
    Vertical,
    Assemble,
    FoamInitialize,
    FoamSource,
    FoamStep,
    Mips,
    SlopeMips,
    FoamMips,
    CapillaryInit,
    CapillaryEvolve,
    CapillaryHorizontal,
    CapillaryVertical,
    CapillaryAssemble,
    CapillarySlopeMips,
    CapillaryMomentMips,
    MacroClear,
    MacroVerticesBuild,
    MacroScatter,
    MacroMips,
    MacroSunTrace,
    MacroSkyTrace,
    DepthCopy,
    ContactSeed,
    ContactJump,
    ContactDistance,
    ProgramCount
};
enum FieldId {
    Spectrum,
    Animated,
    FieldA,
    FieldB,
    Displacement,
    Slope,
    Derivatives,
    Birth,
    FoamA,
    FoamB,
    FoamVelocity,
    CapillarySpectrum,
    CapillaryA,
    CapillaryB,
    CapillarySlope,
    CapillaryMoments,
    MacroGrid,
    MacroVertices,
    MacroSun,
    MacroSky,
    FieldCount
};
constexpr std::array<float, 4> kFoamLengths{4096, 1024, 256, 64};
constexpr float kMixedLayerDepth = 7.0F;
constexpr float kLangmuirSpacing = 2.0F * kMixedLayerDepth;
// Contact fields share the two finest foam domains: level 0 is cascade 3, level 1 cascade 2.
constexpr unsigned kContactLevels = 2;
constexpr unsigned kContactSide = 512;
// Foam domains snap by 16 texels of at least 256 per side, so 16 m at 256 m.
static_assert(kFoamLengths[2] == scene_renderer::kOceanContactDomain &&
              16.0F * kFoamLengths[2] / 256.0F == scene_renderer::kOceanContactSnap);
// Cross-section heights in significant amplitudes; beyond them distance extrapolates linearly.
constexpr std::array<float, 4> kContactSectionSpan{-1.5F, -0.5F, 0.5F, 1.5F};
constexpr unsigned kContactFirstJump = 32;
// Return flow off a fully exposed wall, m/s. The source scales it by exposure and sea energy.
constexpr float kContactBackwash = 0.3F;

struct Simulation {
    unsigned size, logSize, axis;
    float time;
    float windSpeed, windDirection, fetch, scale;
    float swellIntensity, swellDirection, swellFetch, swellGamma;
    float choppiness, depth, repeatTime, spreadBlend;
    float shortWaveFade;
    std::int32_t seed;
    float capillaryWindSpeed = 0, unused = 0;
};
struct FoamSourceConstants {
    std::array<math::float4, 2> origins; // world XZ of the four foam domains, two per vector
    math::float4 camera, wave, birth, transport;
    math::float4 contact;         // impact width (m), significant amplitude (m), heading, backwash
    math::float4 contactSections; // cross-section heights relative to sea level (m)
};
struct FoamStepConstants {
    std::array<math::float4, 4> origins;
    math::float4 rates, step;
};
struct ContactSliceConstants {
    math::float4x4 clip;   // object position to the level's orthographic clip space
    math::float4 height;   // object position to world height
    math::float4 sections; // world heights of the cross-sections
};
static_assert(sizeof(Simulation) == 80);
static_assert(sizeof(FoamSourceConstants) == 128);
static_assert(sizeof(FoamStepConstants) == 96);
static_assert(sizeof(ContactSliceConstants) == 96);

auto SpectrumParameters(const scene::OceanComponent& ocean, unsigned n, double time) -> Simulation {
    constexpr float g = 9.81F;
    const float wind = 10.0F + 1.5F * ocean.seaState;
    const float fetchKm = std::min(300.0F + 60.0F * ocean.seaState, 450.0F);
    const float fetch = fetchKm * 1000;
    const float hs = std::min(0.0163F * wind * std::sqrt(fetchKm), 0.21F * wind * wind / g);
    const float peak = 22.0F * std::pow(wind * fetch / (g * g), -0.33F);
    const float alpha = 0.076F * std::pow(g * fetch / (wind * wind), -0.22F);
    const float m0 = alpha * g * g / (5.0F * std::pow(peak, 4.0F)) * 1.53F;
    const float scale = 0.22F * (hs / 3.08F) * std::sqrt(1.15F / std::max(m0, 1e-6F));
    const float swellPeak = std::sqrt(2.0F * math::kPi * g / ocean.swellWavelength);
    const float swellFetch = (g * g / 5.0F) * std::pow(22.0F / swellPeak, 1.0F / 0.33F);
    return {n,
            static_cast<unsigned>(std::countr_zero(n)),
            0,
            static_cast<float>(std::fmod(time, ocean.repeatTime)),
            wind,
            ocean.windDirectionDeg * math::kPi / 180.0F,
            fetch,
            scale,
            ocean.swellIntensity,
            ocean.swellDirectionOffsetDeg * math::kPi / 180.0F,
            swellFetch,
            ocean.swellGamma,
            ocean.choppiness,
            ocean.waterDepth,
            ocean.repeatTime,
            ocean.spreadBlend,
            ocean.shortWaveFade,
            ocean.seed};
}

// Unit wave-scale moments of the authored directional spectrum.
struct SpectrumMoments {
    math::float2 stokes;          // surface Stokes drift, m/s
    math::float2 energyDirection; // energy-weighted mean propagation, unnormalised
    float heightVariance = 0;     // m²
    float slopeVariance = 0;      // σ² of both slope components together
};

// Integrate the zeroth and first angular moments of the directional branch spectrum.
auto IntegrateSpectrum(const Simulation& sim) -> SpectrumMoments {
    constexpr double g = 9.81;
    constexpr double pi = 3.14159265358979323846;
    constexpr std::array lengths{2048., 256., 64., 16., 0.5};
    constexpr std::array offset{-0.1396, 0.0873, -0.2618, 0.3491};
    constexpr std::array scale{1.0, 0.9, 1.1, 1.4};
    constexpr unsigned bins = 256;
    double x = 0.0, z = 0.0, energyX = 0.0, energyZ = 0.0, variance = 0.0, slope = 0.0;
    for (const bool swell : {false, true}) {
        const double speed = swell ? 5.0 : sim.windSpeed;
        const double fetch = swell ? sim.swellFetch : sim.fetch;
        const double peak = 22.0 * std::pow(speed * fetch / (g * g), -0.33);
        const double alpha = 0.076 * std::pow(g * fetch / (speed * speed), -0.22);
        const double gamma = swell ? sim.swellGamma : 5.0;
        const double focus = swell ? 0.8 : 0.4;
        const double angularBlend = swell ? 0.4 : sim.spreadBlend;
        for (unsigned band = 0; band < scale.size(); ++band) {
            const double low = 2.0 * pi / lengths[band], high = 2.0 * pi / lengths[band + 1];
            const double start = std::log(0.9 * low), step = (std::log(high) - start) / bins;
            const double amplitude = sim.scale * scale[band] * (swell ? sim.swellIntensity : 1.0);
            double magnitude = 0.0, bandVariance = 0.0, bandMoment = 0.0;
            for (unsigned i = 0; i < bins; ++i) {
                const double k = std::exp(start + (i + 0.5) * step);
                const double kh = k * sim.depth;
                const double t = std::tanh(std::min(kh, 20.0));
                const double omega = std::sqrt(g * k * t);
                const double derivative = g * (t + kh * (1.0 - t * t)) / (2.0 * omega);
                const double ratio = omega / peak;
                const double rms = (ratio - 1.0) / (ratio <= 1.0 ? 0.07 : 0.09);
                const double beta = 1.0 / ratio;
                const double power = alpha * g * g / std::pow(omega, 5.0) *
                                     std::exp(-1.25 * std::pow(beta, 4.0)) *
                                     std::pow(gamma, std::exp(-0.5 * rms * rms));
                const double depthOmega = omega * std::sqrt(sim.depth / g);
                const double tma = depthOmega <= 1.0 ? 0.5 * depthOmega * depthOmega
                                   : depthOmega < 2.0
                                       ? 1.0 - 0.5 * (2.0 - depthOmega) * (2.0 - depthOmega)
                                       : 1.0;
                const double cutoff = k < low          ? (k - 0.9 * low) / (0.1 * low)
                                      : k > 0.9 * high ? (high - k) / (0.1 * high)
                                                       : 1.0;
                const double window = 0.5 - 0.5 * std::cos(pi * cutoff);
                const double e =
                    (ratio > 1.0 ? 9.77 * std::pow(ratio, -2.5) : 6.97 * std::pow(ratio, 5.0)) +
                    16.0 * std::tanh(std::min(ratio, 20.0)) * focus * focus;
                const double normalization =
                    e < 5.0 ? (((-0.000564 * e + 0.00776) * e - 0.044) * e + 0.192) * e + 0.163
                            : (((-4.80e-08 * e + 1.07e-05) * e - 9.53e-04) * e + 0.059) * e + 0.393;
                // The even cosine-squared term has zero first angular moment.
                const double moment = 2.0 * std::sqrt(pi) *
                                      std::exp(std::lgamma(e + 0.5) - std::lgamma(e + 1.0)) *
                                      normalization * (e / (e + 1.0)) * angularBlend;
                const double fade = k * sim.shortWaveFade;
                const double sinhKh = std::sinh(std::min(kh, 20.0));
                const double depthFactor = 1.0 + 0.5 / (sinhKh * sinhKh);
                // Both conjugates of a traveling branch contribute to its height variance.
                const double branch = 8.0 * amplitude * amplitude * power * tma * derivative / k;
                const double spread = window * std::exp(-fade * fade);
                magnitude +=
                    2.0 * omega * k * k * k * step * branch * moment * spread * depthFactor;
                // The spreading function integrates to one over direction.
                const double cell = k * k * step * branch * spread;
                bandVariance += cell;
                bandMoment += cell * moment;
                slope += k * k * cell;
            }
            const double heading =
                sim.windDirection + offset[band] + (swell ? sim.swellDirection : 0.0);
            // Positive inverse FFT with exp(+i wt) moves a crest toward -k.
            x -= magnitude * std::cos(heading);
            z -= magnitude * std::sin(heading);
            energyX -= bandMoment * std::cos(heading);
            energyZ -= bandMoment * std::sin(heading);
            variance += bandVariance;
        }
    }
    return {.stokes = {static_cast<float>(x), static_cast<float>(z)},
            .energyDirection = {static_cast<float>(energyX), static_cast<float>(energyZ)},
            .heightVariance = static_cast<float>(variance),
            .slopeVariance = static_cast<float>(slope)};
}

auto SurfaceWind(float seaState) -> float {
    return std::max(0.0F, 2.5F + 1.6F * seaState);
}

struct SpectrumKey {
    float seaState, direction, swellIntensity, swellDirection, swellWavelength, swellGamma,
        spreadBlend, shortWaveFade, depth;
    std::int32_t seed;
    bool operator==(const SpectrumKey&) const = default;
};

struct Program {
    BindGroupLayoutHandle group{};
    PipelineHandle layout{}, pipeline{};
    ShaderHandle shader{};
};

struct MacroConstants {
    math::float4 anchor, observer, settings;
};
static_assert(sizeof(MacroConstants) == 48);
struct MacroTraceConstants {
    MacroConstants surface;
    math::float4 sun;
};
static_assert(sizeof(MacroTraceConstants) == 64);

// Signed horizontal distance from water to opaque geometry, per foam level and cross-section.
struct ContactField {
    TextureHandle sections{}, distance{};
    std::array<TextureHandle, 2> seeds{};
    // The foam source reads the distance field only through `source`, on frames that wrote it.
    BindGroupHandle seed{}, resolve{}, source{};
    std::array<BindGroupHandle, 2> jump{};
    fg::ResourceHandle distanceResource = fg::kInvalidResourceHandle;
    bool recorded = false, initialized = false;
};

struct WorldOcean {
    std::array<TextureHandle, FieldCount> textures{};
    std::array<BindGroupHandle, ProgramCount> groups{};
    std::array<fg::ResourceHandle, FieldCount> resources{};
    SpectrumKey spectrum{}, acceptedSpectrum{}, derivedSpectrum{};
    std::array<std::vector<BindGroupHandle>, FieldCount> mipGroups;
    std::array<BindGroupHandle, 2> foamGroups{};
    std::array<math::float4, 4> foamOrigins{}, acceptedFoamOrigins{};
    unsigned foamIndex = 0, acceptedFoamIndex = 0;
    unsigned foamMask = 0, acceptedFoamMask = 0;
    unsigned size = 0;
    double time = 0.0, acceptedTime = 0.0;
    math::float3 capillaryTail{};
    float shortWaveSlope = 0.0F;
    SpectrumMoments moments{};
    MacroConstants macro{};
    ContactField contact{};
    bool initialized = false, recorded = false, derivedValid = false;
    bool macroInitialized = false, macroRecorded = false;
};

struct DrawSlot {
    OceanSSRSlot reflections;
    BufferHandle staging{}, storage{}, uniform{};
    BindGroupHandle group{}, depthCopy{};
    std::uint64_t capacity = 0;
    TextureHandle displacement{}, foam{}, skyView{}, macroSun{}, macroSky{};
};

struct DrawConstants {
    math::float4 optics, water, bubbles, whitecap, lighting, projection, absorption, shading,
        foamOptics;
    std::array<math::float4, 4> foamGrid;
    math::float4 skyIrradianceHeight, skySunAndMediumRange, background, capillary;
    MacroConstants macro;
    math::float4 foamTransport, interaction, ssr, ssrExtent, depthProjection;
    math::float4x4 view, inverseVp, vp;
};
static_assert(sizeof(DrawConstants) == 592);

struct FoamMipCopy {
    std::uint64_t offset;
    std::uint32_t pitch, width, height;
};

struct FoamTile {
    const char* name;
    const char* asset;
    TextureHandle texture{};
    BufferHandle staging{};
    std::vector<FoamMipCopy> copies{};
    fg::ResourceHandle resource = fg::kInvalidResourceHandle;
    std::uint64_t bytes = 0;
    bool recorded = false, initialized = false;
};

auto Token(Device& device) -> Result<GpuRetirementToken> {
    if (const auto token = device.LastSubmittedRetirementToken(); token.IsValid())
        return Result<GpuRetirementToken>::Ok(token);
    return device.IssueCompletedRetirementToken(GpuQueueClass::Graphics, "ocean");
}

auto Sample(BindGroupHandle group, unsigned binding, TextureHandle texture, SamplerHandle sampler)
    -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = binding,
            .type = BindingType::CombinedImageSampler,
            .image = {.texture = texture, .sampler = sampler}};
}

auto Storage(BindGroupHandle group, unsigned binding, TextureHandle texture, unsigned mip = 0,
             StorageTextureAccess access = StorageTextureAccess::Write) -> BindGroupWrite {
    return {.bindGroup = group,
            .binding = binding,
            .type = BindingType::StorageTexture,
            .storageTexture = {.texture = texture, .baseMipLevel = mip, .access = access}};
}

// C4 uses a four-metre period independently of the macro FFT size.
auto FieldSide(unsigned field, unsigned n) -> unsigned {
    switch (field) {
    case Birth:
    case FoamVelocity:
    case FoamA:
    case FoamB:
        // At 512 cells the finest 64 m foam domain still resolves 12.5 cm.
        // The wave FFT can refine independently without tightening the foam CFL.
        return std::min(n, 512U);
    case MacroGrid:
    case MacroSun:
        return 256;
    case MacroSky:
        return 128;
    case MacroVertices:
        return 513;
    default:
        return field >= CapillarySpectrum ? std::min(n, 512U) : n;
    }
}

// Elfouhaily et al. short-wave curvature B_h(k) and its upwind spreading delta(k). The capillary
// cascade draws these waves; CapillaryTail adds what lies beyond its Nyquist.
struct ShortWaves {
    double km, cm, alpha, cp, r;

    explicit ShortWaves(const Simulation& sim) {
        km = std::sqrt(1025.0 * 9.81 / 0.074);
        cm = std::sqrt(2.0 * 9.81 / km);
        const double wind = sim.capillaryWindSpeed;
        r = wind * std::sqrt(0.001 * (0.8 + 0.065 * wind)) / cm;
        alpha = std::max(0.0, 0.01 * (1.0 + (r <= 1.0 ? 1.0 : 3.0) * std::log(r)));
        cp = 9.81 / (22.0 * std::pow(wind * sim.fetch / (9.81 * 9.81), -0.33));
    }
    [[nodiscard]] auto Curvature(double k) const -> double {
        const double c = std::sqrt(9.81 / k * (1.0 + k * k / (km * km)));
        const double t = k / km - 1.0;
        return 0.5 * alpha * cm / c * std::exp(-0.25 * t * t);
    }
    [[nodiscard]] auto Spreading(double k) const -> double {
        const double c = std::sqrt(9.81 / k * (1.0 + k * k / (km * km)));
        return std::tanh(std::log(2.0) / 4.0 + 4.0 * std::pow(c / cp, 2.5) +
                         0.13 * r * std::pow(cm / c, 2.5));
    }
};

auto CapillaryTail(const Simulation& sim) -> math::float3 {
    if (sim.capillaryWindSpeed <= 0.0F)
        return {};
    const ShortWaves waves(sim);
    const double nyquist = math::kPi * sim.size / 4.0;
    const double lower = std::log(0.8 * nyquist), upper = std::log(16.0 * waves.km);
    const double interval = (upper - lower) / 512.0;
    double along = 0.0, across = 0.0;
    // Integrate k^2 P2 d^2k in log(k); angular second moments are analytic.
    for (unsigned i = 0; i < 512; ++i) {
        const double k = std::exp(lower + (i + 0.5) * interval);
        const double u = std::clamp((k / nyquist - 0.8) / 0.2, 0.0, 1.0);
        const double missing = u * u * (3.0 - 2.0 * u);
        const double power = waves.Curvature(k);
        const double delta = waves.Spreading(k);
        along += missing * power * (0.5 + delta * 0.25) * interval;
        across += missing * power * (0.5 - delta * 0.25) * interval;
    }
    const double x = std::cos(sim.windDirection), z = std::sin(sim.windDirection);
    return {float(along * x * x + across * z * z), float((along - across) * x * z),
            float(along * z * z + across * x * x)};
}

// Total slope variance of the short-wave branch, which the capillary cascade joins at 4π rad/m.
auto ShortWaveSlopeVariance(const Simulation& sim) -> float {
    if (sim.capillaryWindSpeed <= 0.0F)
        return 0.0F;
    const ShortWaves waves(sim);
    const double lower = std::log(4.0 * math::kPi), upper = std::log(16.0 * waves.km);
    const double interval = (upper - lower) / 512.0;
    double variance = 0.0;
    for (unsigned i = 0; i < 512; ++i)
        variance += waves.Curvature(std::exp(lower + (i + 0.5) * interval)) * interval;
    return static_cast<float>(variance);
}

auto Layers(unsigned field) -> unsigned {
    return field == MacroGrid                   ? 5
           : field >= CapillarySpectrum         ? 1
           : field == FieldA || field == FieldB ? 8
                                                : 4;
}

auto FieldFormat(unsigned field) -> Format {
    if (field == MacroGrid)
        return Format::R32_UInt;
    if (field == MacroVertices)
        return Format::R32G32B32A32_SFloat;
    if (field == MacroSun || field == MacroSky)
        return Format::R16_SFloat;
    if (field == Slope || field == CapillarySlope || field == FoamVelocity)
        return Format::R16G16_SFloat;
    return field <= FieldB || field == FoamA || field == FoamB ||
                   (field >= CapillarySpectrum && field <= CapillaryB)
               ? Format::R32G32B32A32_SFloat
               : kHdr;
}

auto MipProgram(unsigned field) -> ProgramId {
    switch (field) {
    case MacroGrid:
        return MacroMips;
    case CapillarySlope:
        return CapillarySlopeMips;
    case CapillaryMoments:
        return CapillaryMomentMips;
    case Slope:
        return SlopeMips;
    case FoamA:
    case FoamB:
        return FoamMips;
    default:
        return Mips;
    }
}

auto MipCount(unsigned field, unsigned n) -> unsigned {
    return field == Displacement || field == Slope || field == Derivatives || field == FoamA ||
                   field == FoamB || field == CapillarySlope || field == CapillaryMoments ||
                   field == MacroGrid
               ? std::bit_width(n)
               : 1;
}

auto Dispatch(CommandList& cmd, const Program& p, BindGroupHandle group,
              std::span<const std::byte> constants, unsigned x, unsigned y, unsigned z)
    -> Result<void> {
    DUCT_TRY(cmd.SetComputePipeline(p.pipeline));
    DUCT_TRY(cmd.SetComputeBindGroup(0, p.layout, group));
    if (!constants.empty())
        DUCT_TRY(cmd.PushConstants(p.layout, ShaderStageMask::Compute, 0, constants));
    return cmd.Dispatch(x, y, z);
}

auto MakeOceanSurface(Device& device, ShaderHandle vertex, ShaderHandle fragment,
                      PipelineHandle layout, Format color, Format depth) -> Result<PipelineHandle> {
    const VertexAttributeDesc position{.format = VertexFormat::Float32x2,
                                       .semanticName = "POSITION"};
    const VertexBufferLayoutDesc grid{.stride = sizeof(math::float2), .attributes = {&position, 1}};
    return device.CreateGraphicsPipeline({.vertexShader = vertex,
                                          .fragmentShader = fragment,
                                          .pipelineLayout = layout,
                                          .colorAttachmentFormat = color,
                                          .vertexBuffers = {&grid, 1},
                                          .depthStencil = {.depthTestEnable = true,
                                                           .depthWriteEnable = true,
                                                           .depthCompareOp = CompareOp::Less,
                                                           .depthAttachmentFormat = depth},
                                          .cullMode = CullMode::None,
                                          .debugName = "ocean_surface"});
}

} // namespace

struct OceanPass::State {
    gpu_runtime::Runtime* gpu{};
    const shader::Library* shaderLibrary{};
    BindGroupLayoutHandle frameLayout{};
    OceanSSRPass reflections;
    std::map<std::uint64_t, WorldOcean> worlds;
    std::map<std::string, std::vector<DrawSlot>, std::less<>> views;
    std::array<Program, ProgramCount> programs{};
    std::array<PipelineHandle, 2> surface{}, horizon{}, shadowed{}, slice{};
    PipelineHandle shadowedLayout{}, sliceLayout{};
    std::array<ShaderHandle, 2> shadowedFragments{};
    ShaderHandle sliceVertex{}, sliceFragment{};
    std::array<ShaderHandle, 2> fragment{}, horizonFragment{};
    ShaderHandle vertex{}, horizonVertex{};
    BindGroupLayoutHandle surfaceGroup{};
    PipelineHandle surfaceLayout{};
    SamplerHandle point{}, linear{}, capillarySampler{}, visibilitySampler{};
    BufferHandle vertices{}, indices{};
    FoamTile detail{"ocean_foam_detail", "/engine/textures/ocean/foam_detail.ducttex"};
    GpuRetirementToken lastUse{};
    bool recorded = false;
    bool unused = false;

    auto MakeShadowed(const shader::Library& shaders, BindGroupLayoutHandle frame,
                      BindGroupLayoutHandle environment, BindGroupLayoutHandle shadow, Format color,
                      Format depth) -> Result<void> {
        if (!shadow.IsValid() || (shadowed[0].IsValid() && shadowed[1].IsValid()))
            return Result<void>::Ok();
        auto& device = gpu->GetDevice();
        if (!shadowedLayout.IsValid()) {
            const std::array layouts{frame, surfaceGroup, environment, shadow};
            DUCT_TRY_ASSIGN(shadowedLayout,
                            device.CreatePipelineLayout({.bindGroupLayouts = layouts,
                                                         .debugName = "ocean_surface_shadowed"}));
        }
        for (unsigned i = 0; i < 2; ++i) {
            if (!shadowedFragments[i].IsValid()) {
                DUCT_TRY_ASSIGN(
                    const auto packageFragment,
                    shaders.FindVariantStage({.shader = {"scene_renderer.ocean_surface"},
                                              .variant = i ? "shadowed_froxel" : "shadowed",
                                              .entryPoint = {"main"}},
                                             shader::Stage::Fragment, device.GetBackend()));
                DUCT_TRY_ASSIGN(shadowedFragments[i],
                                LoadShaderModule(device, packageFragment, "ocean_shadowed_ps"));
            }
            if (!shadowed[i].IsValid()) {
                DUCT_TRY_ASSIGN(shadowed[i], MakeOceanSurface(device, vertex, shadowedFragments[i],
                                                              shadowedLayout, color, depth));
            }
        }
        return Result<void>::Ok();
    }

    auto Retire(WorldOcean& world, GpuRetirementToken token) -> Result<void> {
        const auto retireGroups = [&](auto& groups) -> Result<void> {
            for (auto& group : groups) {
                if (group.IsValid())
                    DUCT_TRY(gpu->RetireBindGroup(group, token));
                group.Reset();
            }
            return Result<void>::Ok();
        };
        DUCT_TRY(retireGroups(world.groups));
        DUCT_TRY(retireGroups(world.foamGroups));
        for (auto& groups : world.mipGroups)
            DUCT_TRY(retireGroups(groups));
        auto& contact = world.contact;
        for (auto* group : {&contact.seed, &contact.resolve, &contact.source, &contact.jump[0],
                            &contact.jump[1]}) {
            if (group->IsValid())
                DUCT_TRY(gpu->RetireBindGroup(*group, token));
            group->Reset();
        }
        for (auto& texture : world.textures) {
            if (texture.IsValid())
                DUCT_TRY(gpu->RetireTexture(texture, token));
            texture.Reset();
        }
        for (auto* texture :
             {&contact.sections, &contact.distance, &contact.seeds[0], &contact.seeds[1]}) {
            if (texture->IsValid())
                DUCT_TRY(gpu->RetireTexture(*texture, token));
            texture->Reset();
        }
        world = {};
        return Result<void>::Ok();
    }

    auto Retire(DrawSlot& slot, GpuRetirementToken token) -> Result<void> {
        DUCT_TRY(slot.reflections.Retire(*gpu, token));
        for (auto* group : {&slot.group, &slot.depthCopy}) {
            if (group->IsValid())
                DUCT_TRY(gpu->RetireBindGroup(*group, token));
            group->Reset();
        }
        for (auto* buffer : {&slot.staging, &slot.storage, &slot.uniform}) {
            if (buffer->IsValid())
                DUCT_TRY(gpu->RetireBuffer(*buffer, token));
            buffer->Reset();
        }
        slot = {};
        return Result<void>::Ok();
    }

    auto MakeFields(WorldOcean& world, unsigned n) -> Result<void> {
        for (unsigned i = 0; i < FieldCount; ++i) {
            DUCT_TRY_ASSIGN(
                world.textures[i],
                gpu->CreateTexture({.width = FieldSide(i, n),
                                    .height = FieldSide(i, n),
                                    .mipLevels = MipCount(i, FieldSide(i, n)),
                                    .arrayLayers = Layers(i),
                                    .format = FieldFormat(i),
                                    .usage = kUsage,
                                    .debugName = i < CapillarySpectrum ? "ocean_fft_image"
                                                                       : "ocean_capillary_image"}));
        }
        const auto allocate = [&](ProgramId program) {
            return gpu->AllocateBindGroup({.layout = programs[program].group,
                                           .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                           .debugName = "ocean_compute_bindings"});
        };
        for (const auto i : {Init, Evolve, Pack, Horizontal, Vertical, Assemble, FoamInitialize,
                             FoamSource, CapillaryInit, CapillaryEvolve, CapillaryHorizontal,
                             CapillaryVertical, CapillaryAssemble, MacroClear, MacroVerticesBuild,
                             MacroScatter, MacroSunTrace, MacroSkyTrace}) {
            DUCT_TRY_ASSIGN(world.groups[i], allocate(i));
        }
        DUCT_TRY(MakeContact(world.contact));
        const auto& g = world.groups;
        const auto& t = world.textures;
        // The base foam source group never samples slot 5, but the dispatch still needs a
        // resident array there; the contact group binds the distance field instead.
        const std::array writes{
            Storage(g[Init], 0, t[Spectrum]),
            Sample(g[Evolve], 0, t[Spectrum], point),
            Storage(g[Evolve], 1, t[Animated]),
            Sample(g[Pack], 0, t[Animated], point),
            Storage(g[Pack], 1, t[FieldA]),
            Sample(g[Horizontal], 0, t[FieldA], point),
            Storage(g[Horizontal], 1, t[FieldB]),
            Sample(g[Vertical], 0, t[FieldB], point),
            Storage(g[Vertical], 1, t[FieldA]),
            Sample(g[Assemble], 0, t[FieldA], point),
            Storage(g[Assemble], 1, t[Displacement]),
            Storage(g[Assemble], 2, t[Slope]),
            Storage(g[Assemble], 3, t[Derivatives]),
            Sample(g[FoamInitialize], 0, t[Birth], point),
            Storage(g[FoamInitialize], 2, t[FoamB]),
            Sample(g[FoamSource], 0, t[Displacement], linear),
            Sample(g[FoamSource], 1, t[Derivatives], linear),
            Storage(g[FoamSource], 2, t[Birth]),
            Storage(g[FoamSource], 4, t[FoamVelocity]),
            Sample(g[FoamSource], 3, t[Slope], linear),
            Sample(g[FoamSource], 5, t[Derivatives], visibilitySampler),
            Storage(g[CapillaryInit], 0, t[CapillarySpectrum]),
            Sample(g[CapillaryEvolve], 0, t[CapillarySpectrum], point),
            Storage(g[CapillaryEvolve], 1, t[CapillaryA]),
            Sample(g[CapillaryHorizontal], 0, t[CapillaryA], point),
            Storage(g[CapillaryHorizontal], 1, t[CapillaryB]),
            Sample(g[CapillaryVertical], 0, t[CapillaryB], point),
            Storage(g[CapillaryVertical], 1, t[CapillaryA]),
            Sample(g[CapillaryAssemble], 0, t[CapillaryA], point),
            Storage(g[CapillaryAssemble], 1, t[CapillarySlope]),
            Storage(g[CapillaryAssemble], 2, t[CapillaryMoments]),
            Storage(g[MacroClear], 0, t[MacroGrid]),
            Sample(g[MacroVerticesBuild], 0, t[Displacement], linear),
            Storage(g[MacroVerticesBuild], 1, t[MacroVertices]),
            Sample(g[MacroScatter], 0, t[MacroVertices], point),
            Storage(g[MacroScatter], 1, t[MacroGrid], 0, StorageTextureAccess::ReadWrite),
            Sample(g[MacroSunTrace], 0, t[MacroGrid], point),
            Sample(g[MacroSunTrace], 1, t[MacroVertices], point),
            Storage(g[MacroSunTrace], 2, t[MacroSun]),
            Sample(g[MacroSkyTrace], 0, t[MacroGrid], point),
            Sample(g[MacroSkyTrace], 1, t[MacroVertices], point),
            Storage(g[MacroSkyTrace], 2, t[MacroSky])};
        DUCT_TRY(gpu->UpdateBindGroup(writes));
        const auto source = world.contact.source;
        const std::array contactSource{
            Sample(source, 0, t[Displacement], linear),
            Sample(source, 1, t[Derivatives], linear),
            Storage(source, 2, t[Birth]),
            Sample(source, 3, t[Slope], linear),
            Storage(source, 4, t[FoamVelocity]),
            Sample(source, 5, world.contact.distance, visibilitySampler)};
        DUCT_TRY(gpu->UpdateBindGroup(contactSource));
        for (unsigned i = 0; i < 2; ++i) {
            DUCT_TRY_ASSIGN(world.foamGroups[i], allocate(FoamStep));
            const auto group = world.foamGroups[i];
            const std::array step{
                Sample(group, 0, t[Birth], point), Sample(group, 1, t[FoamA + i], point),
                Sample(group, 3, t[FoamVelocity], point), Storage(group, 2, t[FoamA + (i ^ 1)])};
            DUCT_TRY(gpu->UpdateBindGroup(step));
        }
        for (const auto field : {Displacement, Slope, Derivatives, FoamA, FoamB, CapillarySlope,
                                 CapillaryMoments, MacroGrid}) {
            const auto program = MipProgram(field);
            auto& groups = world.mipGroups[field];
            groups.resize(MipCount(field, FieldSide(field, n)) - 1);
            for (unsigned level = 0; level < groups.size(); ++level) {
                DUCT_TRY_ASSIGN(groups[level], allocate(program));
                const std::array mip{
                    Storage(groups[level], 0, t[field], level, StorageTextureAccess::ReadWrite),
                    Storage(groups[level], 1, t[field], level + 1)};
                DUCT_TRY(gpu->UpdateBindGroup(mip));
            }
        }
        world.size = n;
        return Result<void>::Ok();
    }

    auto MakeContact(ContactField& contact) -> Result<void> {
        const auto texture = [&](unsigned width, unsigned layers, Format format,
                                 TextureUsage usage) {
            return gpu->CreateTexture({.width = width,
                                       .height = kContactSide,
                                       .arrayLayers = layers,
                                       .format = format,
                                       .usage = usage,
                                       .debugName = "ocean_contact_image"});
        };
        // Both levels' cross-sections share one attachment, side by side.
        DUCT_TRY_ASSIGN(contact.sections,
                        texture(kContactLevels * kContactSide, 1, kHdr,
                                TextureUsage::ColorAttachment | TextureUsage::Sampled));
        for (auto& seeds : contact.seeds) {
            DUCT_TRY_ASSIGN(
                seeds, texture(kContactSide, kContactLevels, Format::R32G32B32A32_SFloat, kUsage));
        }
        DUCT_TRY_ASSIGN(contact.distance, texture(kContactSide, kContactLevels, kHdr, kUsage));
        const auto allocate = [&](ProgramId program) {
            return gpu->AllocateBindGroup({.layout = programs[program].group,
                                           .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                           .debugName = "ocean_contact_bindings"});
        };
        DUCT_TRY_ASSIGN(contact.seed, allocate(ContactSeed));
        for (auto& jump : contact.jump) {
            DUCT_TRY_ASSIGN(jump, allocate(ContactJump));
        }
        DUCT_TRY_ASSIGN(contact.resolve, allocate(ContactDistance));
        DUCT_TRY_ASSIGN(contact.source, allocate(FoamSource));
        // Jumps alternate from seeds[0]; an even count leaves the nearest seeds there.
        static_assert(std::bit_width(kContactFirstJump) % 2 == 0);
        const auto& seeds = contact.seeds;
        const std::array writes{Sample(contact.seed, 0, contact.sections, point),
                                Storage(contact.seed, 2, seeds[0]),
                                Sample(contact.jump[0], 0, seeds[0], point),
                                Storage(contact.jump[0], 2, seeds[1]),
                                Sample(contact.jump[1], 0, seeds[1], point),
                                Storage(contact.jump[1], 2, seeds[0]),
                                Sample(contact.resolve, 0, seeds[0], point),
                                Storage(contact.resolve, 2, contact.distance)};
        return gpu->UpdateBindGroup(writes);
    }

    auto MakeFoamTile(resource::Registry& resources, FoamTile& tile) -> Result<void> {
        DUCT_TRY_ASSIGN(const auto handle, resources.Load<resource::TextureResource>(tile.asset));
        const std::string uploadName = std::string(tile.name) + "_upload";
        auto setup = [&]() -> Result<void> {
            DUCT_TRY_ASSIGN(const auto loaded, resources.Get(handle));
            const auto& source = loaded.get();
            const std::string asset = std::string("Ocean foam tile '") + tile.asset + "': ";
            if (source.GetFormat() != resource::TextureFormat::R8G8B8A8_UNorm ||
                source.GetWidth() == 0 || source.GetHeight() == 0 || source.GetMipLevels() == 0) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    asset + "expected non-empty R8G8B8A8_UNorm, got DTEX format id " +
                        std::to_string(resource::TextureFormatStorageId(source.GetFormat())) +
                        " (" + std::to_string(source.GetWidth()) + "x" +
                        std::to_string(source.GetHeight()) + ", " +
                        std::to_string(source.GetMipLevels()) + " mips)",
                    ErrorSubsystem::Rendering);
            }
            const auto& limits = gpu->GetDevice().GetFeatureProfile().limits;
            const auto align = [](std::uint64_t v, std::uint64_t a) {
                return ((v + a - 1) / a) * a;
            };
            const auto rowAlignment =
                std::lcm<std::uint64_t>(4, limits.bufferCopyRowPitchAlignment);
            const auto offsetAlignment =
                std::lcm<std::uint64_t>(4, limits.bufferCopyOffsetAlignment);
            std::vector<std::byte> pixels;
            auto remaining = source.GetData();
            for (unsigned mip = 0; mip < source.GetMipLevels(); ++mip) {
                const unsigned width = std::max(1U, source.GetWidth() >> mip);
                const unsigned height = std::max(1U, source.GetHeight() >> mip);
                const std::uint64_t rowBytes = std::uint64_t{width} * 4;
                if (remaining.size() / height < rowBytes) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             asset + "not enough RGBA8 data for mip " +
                                                 std::to_string(mip),
                                             ErrorSubsystem::Rendering);
                }
                const auto offset = align(pixels.size(), offsetAlignment);
                const auto pitch = align(rowBytes, rowAlignment);
                if (pitch > (std::numeric_limits<std::uint32_t>::max)() ||
                    offset > pixels.max_size() || height > (pixels.max_size() - offset) / pitch) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             asset +
                                                 "upload layout exceeds supported size for mip " +
                                                 std::to_string(mip),
                                             ErrorSubsystem::Rendering);
                }
                tile.copies.push_back({offset, static_cast<std::uint32_t>(pitch), width, height});
                pixels.resize(offset + pitch * height);
                for (unsigned row = 0; row < height; ++row)
                    std::memcpy(pixels.data() + offset + row * pitch,
                                remaining.data() + row * rowBytes, rowBytes);
                remaining = remaining.subspan(static_cast<std::size_t>(rowBytes) * height);
            }
            DUCT_TRY_ASSIGN(tile.texture, gpu->CreateTexture({.width = source.GetWidth(),
                                                              .height = source.GetHeight(),
                                                              .mipLevels = source.GetMipLevels(),
                                                              .format = Format::R8G8B8A8_UNorm,
                                                              .usage = TextureUsage::Sampled |
                                                                       TextureUsage::TransferDst,
                                                              .debugName = tile.name}));
            tile.bytes = pixels.size();
            DUCT_TRY_ASSIGN(tile.staging, gpu->CreateBuffer({.size = tile.bytes,
                                                             .usage = BufferUsage::TransferSrc,
                                                             .memoryUsage = MemoryUsage::CpuToGpu,
                                                             .debugName = uploadName.c_str()}));
            return gpu->GetDevice().WriteBuffer(tile.staging, 0, pixels);
        }();
        auto unloaded = resources.Unload(handle);
        if (setup.IsErr()) {
            auto error = std::move(setup).TakeError();
            if (unloaded.IsErr())
                error = std::move(error).WithRelated(std::move(unloaded).TakeError());
            return Result<void>::Err(std::move(error));
        }
        return unloaded;
    }

    auto RecordFoamTile(fg::Builder& graph, FoamTile& tile) -> Result<void> {
        if (tile.recorded)
            return Result<void>::Ok();
        tile.resource = graph.ImportTexture(
            tile.name, tile.texture,
            {.width = tile.copies.front().width,
             .height = tile.copies.front().height,
             .mipLevels = static_cast<unsigned>(tile.copies.size()),
             .usage = TextureUsage::Sampled | TextureUsage::TransferDst,
             .format = Format::R8G8B8A8_UNorm,
             .initialState = tile.initialized ? ResourceState::ShaderRead : FreshState(),
             .discardContentsBeforeFirstWrite =
                 !tile.initialized && FreshState() == ResourceState::Undefined,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame,
             .finalShaderReadStages = ShaderStageMask::Fragment});
        if (!tile.initialized) {
            const std::string uploadName = std::string(tile.name) + "_upload";
            const auto staging = graph.ImportBuffer(
                uploadName.c_str(), tile.staging,
                {.sizeBytes = tile.bytes,
                 .usage = BufferUsage::TransferSrc,
                 .memoryUsage = MemoryUsage::CpuToGpu,
                 .initialState = ResourceState::CopySrc,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
            DUCT_TRY(graph.BeginPass(uploadName, fg::PassType::Copy,
                                     [&tile](auto& context) -> Result<void> {
                                         for (unsigned mip = 0; mip < tile.copies.size(); ++mip) {
                                             const auto copy = tile.copies[mip];
                                             DUCT_TRY(context.commandList.CopyBufferToTexture(
                                                 tile.staging, copy.offset, copy.pitch,
                                                 tile.texture,
                                                 {.destinationSubresource = {.mipLevel = mip},
                                                  .width = copy.width,
                                                  .height = copy.height}));
                                         }
                                         return Result<void>::Ok();
                                     },
                                     {.preferredQueue = GpuQueueClass::Graphics}));
            DUCT_TRY(graph.Read(staging, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                                kGraphics));
            DUCT_TRY(graph.Write(tile.resource, ResourceState::CopyDst,
                                 fg::FrameAccessStage::Transfer, kGraphics));
        }
        tile.recorded = true;
        return Result<void>::Ok();
    }

    auto FreshState() const -> ResourceState {
        return gpu->GetDevice().GetBackend() == Backend::D3D12 ? ResourceState::Common
                                                               : ResourceState::Undefined;
    }

    auto Import(fg::Builder& graph, const char* name, TextureHandle texture, unsigned width,
                unsigned height, unsigned mips, unsigned layers, Format format, TextureUsage usage,
                bool initialized) -> fg::ResourceHandle {
        // Discarding first writes must be copy or storage writes; a fresh attachment starts in
        // Common, like the other persistent attachments.
        const auto fresh =
            HasAnyFlag(usage, TextureUsage::Storage) ? FreshState() : ResourceState::Common;
        return graph.ImportTexture(
            name, texture,
            {.width = width,
             .height = height,
             .mipLevels = mips,
             .arrayLayers = layers,
             .usage = usage,
             .format = format,
             .initialState = initialized ? ResourceState::ShaderRead : fresh,
             .discardContentsBeforeFirstWrite = !initialized && fresh == ResourceState::Undefined,
             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
             .outputKind = fg::FrameOutputKind::Offscreen,
             .outputPolicy = fg::FrameOutputPolicy::SameFrame,
             .initialShaderReadStages = kSampleStages,
             .finalShaderReadStages = kSampleStages});
    }

    auto Downsample(fg::Builder& graph, const WorldOcean& world, FieldId field, std::string name)
        -> Result<void> {
        const auto program = programs[MipProgram(field)];
        DUCT_TRY(graph.BeginPass(
            std::move(name), fg::PassType::Compute,
            [program, &world, field](auto& ctx) -> Result<void> {
                auto& cmd = ctx.commandList;
                const auto& levels = world.mipGroups[field];
                const ResourceBarrierDesc hazard{
                    .texture = {.kind = RenderingAttachmentTargetKind::Texture,
                                .texture = world.textures[field]},
                    .before = ResourceState::ShaderWrite,
                    .after = ResourceState::ShaderWrite};
                for (unsigned i = 0; i < levels.size(); ++i) {
                    const auto groups = std::max(1U, FieldSide(field, world.size) >> (i + 4));
                    if (i != 0)
                        DUCT_TRY(cmd.TransitionResources({&hazard, 1}));
                    DUCT_TRY(Dispatch(cmd, program, levels[i], {}, groups, groups,
                                      field == MacroGrid ? 1U : Layers(field)));
                }
                return Result<void>::Ok();
            },
            {.preferredQueue = GpuQueueClass::Graphics}));
        return graph.ReadWriteStorage(world.resources[field]);
    }

    // Rasterize the opaque cross-sections at four water heights over both fine foam domains,
    // then jump-flood each one into a signed horizontal distance in metres.
    auto AppendContact(fg::Builder& graph, WorldOcean& world, const OceanContactGeometry& geometry,
                       float seaLevel, math::float4 offsets, const std::string& suffix)
        -> Result<void> {
        auto& contact = world.contact;
        const auto sections =
            Import(graph, "ocean_contact_sections", contact.sections, kContactLevels * kContactSide,
                   kContactSide, 1, 1, kHdr, TextureUsage::ColorAttachment | TextureUsage::Sampled,
                   contact.initialized);
        std::array<fg::ResourceHandle, 2> seeds{};
        for (unsigned i = 0; i < seeds.size(); ++i)
            seeds[i] =
                Import(graph, "ocean_contact_seeds", contact.seeds[i], kContactSide, kContactSide,
                       1, kContactLevels, Format::R32G32B32A32_SFloat, kUsage, contact.initialized);
        contact.distanceResource =
            Import(graph, "ocean_contact_distance", contact.distance, kContactSide, kContactSide, 1,
                   kContactLevels, kHdr, kUsage, contact.initialized);

        // Winding counts above each section height need every surface up to the mesh tops.
        constexpr float ceiling = 2000.0F;
        const float top = seaLevel + ceiling, bottom = seaLevel + offsets.x;
        std::array<math::float4x4, kContactLevels> projections{};
        for (unsigned level = 0; level < kContactLevels; ++level) {
            const auto domain = world.foamOrigins[3 - level];
            const float scale = 2.0F / domain.z;
            // Logical raster: world +X right, +Z down, looking along -Y.
            auto& p = projections[level];
            p.m[0][0] = scale;
            p.m[2][1] = scale;
            p.m[1][2] = -1.0F / (top - bottom);
            p.m[3][0] = -1.0F - domain.x * scale;
            p.m[3][1] = -1.0F - domain.y * scale;
            p.m[3][2] = top / (top - bottom);
            p.m[3][3] = 1.0F;
        }
        const math::float4 heights{seaLevel + offsets.x, seaLevel + offsets.y, seaLevel + offsets.z,
                                   seaLevel + offsets.w};
        DUCT_TRY(graph.BeginPass(
            "ocean_contact_sections" + suffix, fg::PassType::Graphics,
            [this, sections, draws = geometry.draws, projections,
             heights](auto& ctx) -> Result<void> {
                auto& commands = ctx.commandList;
                DUCT_TRY_ASSIGN(const auto image,
                                ctx.ResolveTexture(sections, fg::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(const auto finalState, ctx.ResolveAttachmentFinalState(sections));
                RenderingInfo info;
                info.colorAttachment.target.kind = RenderingAttachmentTargetKind::Texture;
                info.colorAttachment.target.texture = image;
                info.colorAttachment.format = kHdr;
                info.colorAttachment.clearColor = {0, 0, 0, 0};
                info.colorAttachment.loadOp = LoadOp::Clear;
                info.colorAttachment.storeOp = StoreOp::Store;
                info.colorAttachment.finalState = finalState;
                info.renderWidth = kContactLevels * kContactSide;
                info.renderHeight = kContactSide;
                info.transitionPolicy = RenderingTransitionPolicy::External;
                DUCT_TRY(commands.BeginRendering(info));
                auto drawn = [&]() -> Result<void> {
                    PipelineHandle active{};
                    for (unsigned level = 0; level < kContactLevels; ++level) {
                        const unsigned x = level * kContactSide;
                        DUCT_TRY(commands.SetViewport(
                            {static_cast<float>(x), 0, kContactSide, kContactSide, 0, 1}));
                        DUCT_TRY(commands.SetScissor(
                            {static_cast<std::int32_t>(x), 0, kContactSide, kContactSide}));
                        for (const auto& draw : draws) {
                            const auto pipeline = slice[draw.reflected];
                            if (pipeline != active) {
                                DUCT_TRY(commands.SetPipeline(pipeline));
                                active = pipeline;
                            }
                            const auto& m = draw.model;
                            const ContactSliceConstants push{
                                projections[level] * m,
                                {m.m[0][1], m.m[1][1], m.m[2][1], m.m[3][1]},
                                heights};
                            DUCT_TRY(commands.PushConstants(sliceLayout, ShaderStageMask::Vertex, 0,
                                                            std::as_bytes(std::span{&push, 1})));
                            DUCT_TRY(commands.SetVertexBuffer(draw.vertexBuffer));
                            DUCT_TRY(commands.SetIndexBuffer(draw.indexBuffer));
                            DUCT_TRY(commands.DrawIndexed(draw.indexCount, 1, draw.firstIndex,
                                                          draw.vertexOffset));
                        }
                    }
                    return Result<void>::Ok();
                }();
                auto ended = commands.EndRendering();
                if (drawn.IsErr()) {
                    auto error = std::move(drawn).TakeError();
                    if (ended.IsErr())
                        error = std::move(error).WithRelated(std::move(ended).TakeError());
                    return Result<void>::Err(std::move(error));
                }
                return ended;
            },
            {.displayName = "Ocean contact cross-sections"}));
        DUCT_TRY(graph.SetColorAttachment(sections, LoadOp::Clear, StoreOp::Store));
        DUCT_TRY(geometry.declareReads(graph));

        const auto flood = [&](ProgramId index, BindGroupHandle group, std::string name,
                               std::uint32_t step) {
            const auto display = name;
            return graph.BeginPass(
                std::move(name) + suffix, fg::PassType::Compute,
                [program = programs[index], group, step](auto& ctx) {
                    const auto constants =
                        step ? std::as_bytes(std::span{&step, 1}) : std::span<const std::byte>{};
                    return Dispatch(ctx.commandList, program, group, constants, kContactSide / 8,
                                    kContactSide / 8, kContactLevels);
                },
                {.displayName = display, .preferredQueue = GpuQueueClass::Graphics});
        };
        const auto read = [&](fg::ResourceHandle image) {
            return graph.Read(image, ResourceState::ShaderRead, kCompute, kGraphics);
        };
        const auto write = [&](fg::ResourceHandle image) {
            return graph.Write(image, ResourceState::ShaderWrite, kCompute, kGraphics);
        };
        DUCT_TRY(flood(ContactSeed, contact.seed, "ocean_contact_seed", 0));
        DUCT_TRY(read(sections));
        DUCT_TRY(write(seeds[0]));
        unsigned input = 0;
        for (std::uint32_t step = kContactFirstJump; step != 0; step /= 2) {
            DUCT_TRY(flood(ContactJump, contact.jump[input],
                           "ocean_contact_jfa_" + std::to_string(step), step));
            DUCT_TRY(read(seeds[input]));
            input ^= 1;
            DUCT_TRY(write(seeds[input]));
        }
        DUCT_TRY(flood(ContactDistance, contact.resolve, "ocean_contact_distance", 0));
        DUCT_TRY(read(seeds[input]));
        DUCT_TRY(write(contact.distanceResource));
        contact.recorded = true;
        return Result<void>::Ok();
    }

    auto Simulate(fg::Builder& graph, WorldOcean& world, render::WorldId id,
                  const scene::OceanComponent& ocean, math::float3 camera, float seaLevel, float dt,
                  math::float4 sun, const OceanContactGeometry& contactGeometry) -> Result<void> {
        if (world.recorded)
            return Result<void>::Ok();
        const unsigned n = world.size;
        const float size = static_cast<float>(n);
        const float elapsed = std::max(dt, 0.0F) * ocean.timeScale;
        world.spectrum = {ocean.seaState,        ocean.windDirectionDeg,
                          ocean.swellIntensity,  ocean.swellDirectionOffsetDeg,
                          ocean.swellWavelength, ocean.swellGamma,
                          ocean.spreadBlend,     ocean.shortWaveFade,
                          ocean.waterDepth,      ocean.seed};
        world.time = world.acceptedTime + elapsed;
        const auto simulation = SpectrumParameters(ocean, n, world.time);
        const bool gpuSpectrumChanged =
            !world.initialized || world.spectrum != world.acceptedSpectrum;
        const float surfaceWind = SurfaceWind(ocean.seaState);
        const unsigned micro = FieldSide(CapillarySpectrum, n);
        auto capillary = SpectrumParameters(ocean, micro, world.time);
        capillary.time = static_cast<float>(std::fmod(world.time, 200.0));
        // The macro spectrum's wind is tuned jointly with its significant-height scale.
        capillary.capillaryWindSpeed = surfaceWind;
        // These CPU integrals depend on the spectrum, not on time or the submission outcome.
        const bool cpuSpectrumChanged =
            !world.derivedValid || world.spectrum != world.derivedSpectrum;
        if (cpuSpectrumChanged) {
            world.moments = IntegrateSpectrum(simulation);
            world.capillaryTail = CapillaryTail(capillary);
            world.shortWaveSlope = ShortWaveSlopeVariance(capillary);
            world.derivedSpectrum = world.spectrum;
            world.derivedValid = true;
        }
        // Authored heading points into the O1 spectral lobe; physical downwind is -k.
        const float downstream = simulation.windDirection + math::kPi;
        const math::float2 wind{std::cos(downstream), std::sin(downstream)};
        const auto stokes = world.moments.stokes * (ocean.waveScale * ocean.waveScale);
        const auto drift = stokes + wind * (0.015F * surfaceWind);
        const float waterFriction =
            surfaceWind * std::sqrt(0.001F * (0.8F + 0.065F * surfaceWind) * (1.225F / 1025.0F));
        // Wind-dependent observational fit; the closure still vanishes with Stokes drift.
        const float lightWindGain = std::clamp((surfaceWind - 3.3F) / 2.4F, 0.0F, 1.0F);
        const float strongWindGain = std::clamp((surfaceWind - 5.7F) / 8.0F, 0.0F, 1.0F);
        const float langmuirGain = 5.4F + 4.75F * lightWindGain - 2.15F * strongWindGain;
        const float convergence = langmuirGain * ocean.langmuirStrength *
                                  std::cbrt(waterFriction * waterFriction * math::Length(stokes));
        const float contactWidth = ocean.foamEnabled ? ocean.contactFoamWidth : 0.0F;
        const bool contact = contactWidth > 0.0F && !contactGeometry.draws.empty();
        const unsigned foamSide = FieldSide(Birth, n);
        const float foamSize = static_cast<float>(foamSide);
        const float minTexel = kFoamLengths.back() / foamSize;
        // max(smoothstep(.15,.30,sigma) / sigma) < 3.5. The four averaged
        // faces contribute at most (sqrt(2) + 4)/2 times that velocity bound.
        const float maxVelocity =
            3.51F * (math::Length(drift) + convergence + (contact ? kContactBackwash : 0.0F));
        const float rate =
            3.0F * maxVelocity / minTexel + 4.0F * ocean.foamDiffusion / (minTexel * minTexel);
        constexpr unsigned maxFoamSteps = 8;
        const float foamTime = std::min({elapsed, 0.1F, 0.9F * maxFoamSteps / rate});
        const unsigned steps =
            std::clamp(static_cast<unsigned>(std::ceil(foamTime * rate / 0.9F)), 1U, maxFoamSteps);
        const float stepTime = foamTime / steps;
        const bool macroEnabled = ocean.waveOcclusionStrength > 0.0F;
        auto& r = world.resources;
        for (unsigned i = 0; i < FieldCount; ++i) {
            if (!world.initialized && steps == 1 && i == FoamA)
                continue;
            const bool macroField = i >= MacroGrid;
            if (macroField && !macroEnabled) {
                r[i] = fg::kInvalidResourceHandle;
                continue;
            }
            const bool initialized = macroField ? world.macroInitialized
                                     : i != FoamA && i != FoamB
                                         ? world.initialized
                                         : (world.acceptedFoamMask & (1U << (i - FoamA))) != 0;
            const unsigned side = FieldSide(i, n);
            r[i] = Import(graph, "ocean_fft_image", world.textures[i], side, side,
                          MipCount(i, side), Layers(i), FieldFormat(i), kUsage, initialized);
        }
        const std::string suffix = "/" + std::to_string(id.value);
        const auto pass = [&](ProgramId index, BindGroupHandle group, std::string name,
                              auto constants, unsigned x, unsigned y, unsigned z) -> Result<void> {
            const auto display = name;
            return graph.BeginPass(
                std::move(name) + suffix, fg::PassType::Compute,
                [program = programs[index], index, group, constants, x, y, z](auto& ctx) {
                    if (index == MacroClear)
                        return Dispatch(ctx.commandList, program, group, {}, x, y, z);
                    return Dispatch(ctx.commandList, program, group,
                                    std::as_bytes(std::span{&constants, 1}), x, y, z);
                },
                {.displayName = display, .preferredQueue = GpuQueueClass::Graphics});
        };
        const auto grid = [&](ProgramId index, std::string name) {
            return pass(index, world.groups[index], std::move(name), simulation, n / 8, n / 8, 4);
        };
        const auto read = [&](FieldId image) {
            return graph.Read(r[image], ResourceState::ShaderRead, kCompute, kGraphics);
        };
        const auto write = [&](FieldId image) {
            return graph.Write(r[image], ResourceState::ShaderWrite, kCompute, kGraphics);
        };
        if (gpuSpectrumChanged) {
            DUCT_TRY(grid(Init, "ocean_spectrum_init"));
            DUCT_TRY(write(Spectrum));
        }
        DUCT_TRY(grid(Evolve, "ocean_spectrum_evolve"));
        DUCT_TRY(read(Spectrum));
        DUCT_TRY(write(Animated));
        DUCT_TRY(grid(Pack, "ocean_pack_displacement"));
        DUCT_TRY(read(Animated));
        DUCT_TRY(write(FieldA));
        DUCT_TRY(pass(Horizontal, world.groups[Horizontal], "ocean_fft_h", simulation, 1, n, 8));
        DUCT_TRY(read(FieldA));
        DUCT_TRY(write(FieldB));
        auto vertical = simulation;
        vertical.axis = 1;
        DUCT_TRY(pass(Vertical, world.groups[Vertical], "ocean_fft_v", vertical, 1, n, 8));
        DUCT_TRY(read(FieldB));
        DUCT_TRY(write(FieldA));
        DUCT_TRY(grid(Assemble, "ocean_assemble"));
        DUCT_TRY(read(FieldA));
        DUCT_TRY(write(Displacement));
        DUCT_TRY(write(Slope));
        DUCT_TRY(write(Derivatives));
        DUCT_TRY(Downsample(graph, world, Displacement, "ocean_displacement_mips" + suffix));
        DUCT_TRY(Downsample(graph, world, Slope, "ocean_slope_mips" + suffix));
        DUCT_TRY(Downsample(graph, world, Derivatives, "ocean_derivative_mips" + suffix));

        if (gpuSpectrumChanged) {
            DUCT_TRY(pass(CapillaryInit, world.groups[CapillaryInit], "ocean_capillary_init",
                          capillary, micro / 8, micro / 8, 1));
            DUCT_TRY(write(CapillarySpectrum));
        }
        DUCT_TRY(pass(CapillaryEvolve, world.groups[CapillaryEvolve], "ocean_capillary_evolve",
                      capillary, micro / 8, micro / 8, 1));
        DUCT_TRY(read(CapillarySpectrum));
        DUCT_TRY(write(CapillaryA));
        DUCT_TRY(pass(CapillaryHorizontal, world.groups[CapillaryHorizontal],
                      "ocean_capillary_fft_h", capillary, 1, micro, 1));
        DUCT_TRY(read(CapillaryA));
        DUCT_TRY(write(CapillaryB));
        capillary.axis = 1;
        DUCT_TRY(pass(CapillaryVertical, world.groups[CapillaryVertical], "ocean_capillary_fft_v",
                      capillary, 1, micro, 1));
        DUCT_TRY(read(CapillaryB));
        DUCT_TRY(write(CapillaryA));
        DUCT_TRY(pass(CapillaryAssemble, world.groups[CapillaryAssemble],
                      "ocean_capillary_assemble", capillary, micro / 8, micro / 8, 1));
        DUCT_TRY(read(CapillaryA));
        DUCT_TRY(write(CapillarySlope));
        DUCT_TRY(write(CapillaryMoments));
        DUCT_TRY(Downsample(graph, world, CapillarySlope, "ocean_capillary_slope_mips" + suffix));
        DUCT_TRY(
            Downsample(graph, world, CapillaryMoments, "ocean_capillary_moment_mips" + suffix));

        world.macro = {{std::floor(camera.x / 4.0F) * 4.0F - 512.0F,
                        std::floor(camera.z / 4.0F) * 4.0F - 512.0F, seaLevel, ocean.waveScale},
                       {camera.x, camera.y, camera.z, ocean.lodAltitudeBlend},
                       {ocean.fadeDistanceScale, macroEnabled ? ocean.waveOcclusionStrength : 0.0F,
                        ocean.quality == scene::OceanQuality::Ultra ? 16.0F : 8.0F, 0.0F}};
        if (macroEnabled) {
            DUCT_TRY(pass(MacroClear, world.groups[MacroClear], "ocean_macro_clear", world.macro,
                          32, 32, 1));
            DUCT_TRY(write(MacroGrid));
            constexpr unsigned verticesGroups = (513 + 7) / 8;
            DUCT_TRY(pass(MacroVerticesBuild, world.groups[MacroVerticesBuild],
                          "ocean_macro_vertices", world.macro, verticesGroups, verticesGroups, 1));
            DUCT_TRY(read(Displacement));
            DUCT_TRY(write(MacroVertices));
            DUCT_TRY(pass(MacroScatter, world.groups[MacroScatter], "ocean_macro_scatter",
                          world.macro, 64, 64, 1));
            DUCT_TRY(read(MacroVertices));
            DUCT_TRY(graph.ReadWriteStorage(r[MacroGrid]));
            DUCT_TRY(Downsample(graph, world, MacroGrid, "ocean_macro_max_mips" + suffix));

            const MacroTraceConstants trace{world.macro, sun};
            DUCT_TRY(pass(MacroSunTrace, world.groups[MacroSunTrace], "ocean_macro_sun", trace, 32,
                          32, 1));
            DUCT_TRY(read(MacroGrid));
            DUCT_TRY(read(MacroVertices));
            DUCT_TRY(write(MacroSun));
            DUCT_TRY(pass(MacroSkyTrace, world.groups[MacroSkyTrace], "ocean_macro_sky", trace, 16,
                          32, 1));
            DUCT_TRY(read(MacroGrid));
            DUCT_TRY(read(MacroVertices));
            DUCT_TRY(write(MacroSky));
            world.macroRecorded = true;
        }

        world.foamIndex = world.acceptedFoamIndex;
        world.foamMask = world.acceptedFoamMask;
        for (unsigned i = 0; i < world.foamOrigins.size(); ++i) {
            const float length = kFoamLengths[i];
            const float snap = 16.0F * length / foamSize;
            world.foamOrigins[i] = {std::floor(camera.x / snap) * snap - length * 0.5F,
                                    std::floor(camera.z / snap) * snap - length * 0.5F, length, 0};
        }
        // Cross-sections span the significant crest and trough heights at this wave scale.
        const float amplitude = std::clamp(
            2.0F * std::sqrt(world.moments.heightVariance) * ocean.waveScale, 0.05F, 10.0F);
        const math::float4 sectionOffsets{
            amplitude * kContactSectionSpan[0], amplitude * kContactSectionSpan[1],
            amplitude * kContactSectionSpan[2], amplitude * kContactSectionSpan[3]};
        if (contact)
            DUCT_TRY(
                AppendContact(graph, world, contactGeometry, seaLevel, sectionOffsets, suffix));
        const auto energy = world.moments.energyDirection;
        const float heading =
            math::Length(energy) > 0.0F ? std::atan2(energy.y, energy.x) : downstream;
        // Keep breaking crests dense; the residual sheet has its own area response.
        const float birthRate = ocean.foamEnabled ? 7.5F : 0.0F;
        const auto& o = world.foamOrigins;
        const FoamSourceConstants source{
            {{{o[0].x, o[0].y, o[1].x, o[1].y}, {o[2].x, o[2].y, o[3].x, o[3].y}}},
            {camera.x, (camera.y - seaLevel) * ocean.lodAltitudeBlend, camera.z,
             ocean.fadeDistanceScale},
            {size, ocean.waveScale, ocean.choppiness, ocean.foamCurvFull},
            {ocean.foamJacobianThreshold, convergence, birthRate, kLangmuirSpacing},
            {drift.x, drift.y, downstream, static_cast<float>(world.time)},
            {contact ? contactWidth : 0.0F, amplitude, heading, kContactBackwash},
            sectionOffsets};
        DUCT_TRY(pass(FoamSource, contact ? world.contact.source : world.groups[FoamSource],
                      "ocean_foam_source", source, foamSide / 8, foamSide / 8, 4));
        DUCT_TRY(read(Displacement));
        DUCT_TRY(read(Derivatives));
        DUCT_TRY(read(Slope));
        if (contact)
            DUCT_TRY(graph.Read(world.contact.distanceResource, ResourceState::ShaderRead, kCompute,
                                kGraphics));
        DUCT_TRY(write(Birth));
        DUCT_TRY(write(FoamVelocity));
        // Set the reaction strength from the maximum birth/transfer rate and
        // convergence scale at a finite residual load, not a post-update cap.
        // Include the crosswind derivatives of both band-limited phase offsets.
        constexpr float phaseDerivativeBound = 1.17F;
        const float convergenceRate =
            convergence * phaseDerivativeBound * (2.0F * math::kPi / kLangmuirSpacing);
        constexpr float targetLoad = 6.0F;
        const float sourceBound = 2.0F * birthRate * ocean.foamAgingTransfer / ocean.foamFreshDecay;
        const float rupture =
            (sourceBound + convergenceRate * targetLoad) / (targetLoad * targetLoad);
        FoamStepConstants step{
            .rates = {foamSize, stepTime, ocean.foamFreshDecay, ocean.foamOldDecay},
            .step = {ocean.foamDiffusion, ocean.foamAgingTransfer, rupture, 0}};
        for (unsigned i = 0; i < steps; ++i) {
            for (unsigned band = 0; band < step.origins.size(); ++band) {
                const auto current = world.foamOrigins[band];
                const auto previous = i == 0 ? world.acceptedFoamOrigins[band] : current;
                step.origins[band] = {current.x, current.y, previous.x, previous.y};
            }
            const bool first = world.foamMask == 0;
            const auto program = first ? FoamInitialize : FoamStep;
            const auto group =
                first ? world.groups[FoamInitialize] : world.foamGroups[world.foamIndex];
            DUCT_TRY(pass(program, group, "ocean_foam_step_" + std::to_string(i), step,
                          foamSide / 8, foamSide / 8, 4));
            DUCT_TRY(read(Birth));
            if (!first) {
                DUCT_TRY(read(static_cast<FieldId>(FoamA + world.foamIndex)));
                DUCT_TRY(read(FoamVelocity));
            }
            world.foamIndex ^= 1;
            world.foamMask |= 1U << world.foamIndex;
            DUCT_TRY(write(static_cast<FieldId>(FoamA + world.foamIndex)));
        }
        DUCT_TRY(Downsample(graph, world, static_cast<FieldId>(FoamA + world.foamIndex),
                            "ocean_foam_mips" + suffix));
        world.recorded = true;
        recorded = true;
        return Result<void>::Ok();
    }
};

OceanPass::OceanPass() = default;
OceanPass::~OceanPass() = default;

bool OceanPass::IsPrepared() const noexcept {
    return state_ != nullptr;
}

auto OceanPass::Ensure(gpu_runtime::Runtime& gpu, const shader::Library& shaders,
                       resource::Registry& resources, BindGroupLayoutHandle frame,
                       BindGroupLayoutHandle environment, BindGroupLayoutHandle shadow,
                       Format color, Format depth) -> Result<void> {
    if (state_)
        return state_->MakeShadowed(shaders, frame, environment, shadow, color, depth);
    state_ = std::make_unique<State>();
    auto& s = *state_;
    s.gpu = &gpu;
    s.shaderLibrary = &shaders;
    s.frameLayout = frame;
    auto& device = gpu.GetDevice();
    const auto create = [&]() -> Result<void> {
        DUCT_TRY(s.MakeFoamTile(resources, s.detail));
        constexpr std::array names{"scene_renderer.ocean_spectrum_init",
                                   "scene_renderer.ocean_spectrum_evolve",
                                   "scene_renderer.ocean_pack_displacement",
                                   "scene_renderer.ocean_fft_pass",
                                   "scene_renderer.ocean_fft_pass",
                                   "scene_renderer.ocean_assemble",
                                   "scene_renderer.ocean_foam_initialize",
                                   "scene_renderer.ocean_foam_source",
                                   "scene_renderer.ocean_foam",
                                   "scene_renderer.ocean_mips",
                                   "scene_renderer.ocean_mips_slope",
                                   "scene_renderer.ocean_mips_foam",
                                   "scene_renderer.ocean_capillary_init",
                                   "scene_renderer.ocean_capillary_evolve",
                                   "scene_renderer.ocean_capillary_fft",
                                   "scene_renderer.ocean_capillary_fft",
                                   "scene_renderer.ocean_capillary_assemble",
                                   "scene_renderer.ocean_capillary_mips_slope",
                                   "scene_renderer.ocean_capillary_mips_moments",
                                   "scene_renderer.ocean_macro_clear",
                                   "scene_renderer.ocean_macro_vertices",
                                   "scene_renderer.ocean_macro_scatter",
                                   "scene_renderer.ocean_macro_mips",
                                   "scene_renderer.ocean_macro_sun",
                                   "scene_renderer.ocean_macro_sky",
                                   "scene_renderer.ocean_depth_copy",
                                   "scene_renderer.ocean_contact_seed",
                                   "scene_renderer.ocean_contact_jfa",
                                   "scene_renderer.ocean_contact_distance"};
        const auto package = [&](const char* name, shader::Stage stage,
                                 const char* variant = "default") {
            return shaders.FindVariantStage(
                {.shader = {name}, .variant = variant, .entryPoint = {"main"}}, stage,
                device.GetBackend());
        };
        for (unsigned i = 0; i < ProgramCount; ++i) {
            DUCT_TRY_ASSIGN(const auto p, package(names[i], shader::Stage::Compute));
            auto& program = s.programs[i];
            const auto layout = shader::BuildPipelineLayoutDescriptor(p.reflection);
            DUCT_TRY_ASSIGN(const auto group, FindLayoutGroup(layout, "PostprocessInput"));
            DUCT_TRY_ASSIGN(program.group, CreateBindGroupLayout(device, *group, names[i]));
            const unsigned size =
                i == ContactJump                               ? sizeof(std::uint32_t)
                : i == MacroScatter || i == MacroVerticesBuild ? sizeof(MacroConstants)
                : i == MacroSunTrace || i == MacroSkyTrace     ? sizeof(MacroTraceConstants)
                : i <= Assemble || (i >= CapillaryInit && i <= CapillaryAssemble)
                    ? sizeof(Simulation)
                : i == FoamSource                        ? sizeof(FoamSourceConstants)
                : (i == FoamStep || i == FoamInitialize) ? sizeof(FoamStepConstants)
                                                         : 0;
            const PushConstantRange push{.stages = ShaderStageMask::Compute, .size = size};
            DUCT_TRY_ASSIGN(program.layout, device.CreatePipelineLayout(
                                                {.bindGroupLayouts = {&program.group, 1},
                                                 .pushConstantRanges = {&push, size ? 1U : 0U},
                                                 .debugName = names[i]}));
            DUCT_TRY_ASSIGN(program.shader, LoadShaderModule(device, p, names[i]));
            DUCT_TRY_ASSIGN(program.pipeline,
                            device.CreateComputePipeline({.computeShader = program.shader,
                                                          .pipelineLayout = program.layout,
                                                          .debugName = names[i]}));
        }
        DUCT_TRY_ASSIGN(const auto vs,
                        package("scene_renderer.ocean_surface", shader::Stage::Vertex));
        DUCT_TRY_ASSIGN(const auto ps,
                        package("scene_renderer.ocean_surface", shader::Stage::Fragment));
        auto reflection = vs.reflection;
        MergeShaderReflection(reflection, ps.reflection);
        const auto combined = shader::BuildPipelineLayoutDescriptor(reflection);
        DUCT_TRY_ASSIGN(const auto group, FindLayoutGroup(combined, "Ocean"));
        DUCT_TRY_ASSIGN(s.surfaceGroup, CreateBindGroupLayout(device, *group, "ocean_surface"));
        const std::array layouts{frame, s.surfaceGroup, environment};
        DUCT_TRY_ASSIGN(s.surfaceLayout,
                        device.CreatePipelineLayout(
                            {.bindGroupLayouts = layouts, .debugName = "ocean_surface"}));
        DUCT_TRY_ASSIGN(s.vertex, LoadShaderModule(device, vs, "ocean_surface_vs"));
        DUCT_TRY_ASSIGN(const auto horizonVertex,
                        package("scene_renderer.ocean_horizon", shader::Stage::Vertex));
        DUCT_TRY_ASSIGN(s.horizonVertex,
                        LoadShaderModule(device, horizonVertex, "ocean_horizon_vs"));
        for (unsigned i = 0; i < 2; ++i) {
            DUCT_TRY_ASSIGN(const auto fragment,
                            package("scene_renderer.ocean_surface", shader::Stage::Fragment,
                                    i ? "froxel" : "default"));
            DUCT_TRY_ASSIGN(s.fragment[i], LoadShaderModule(device, fragment, "ocean_surface_ps"));
            DUCT_TRY_ASSIGN(s.surface[i], MakeOceanSurface(device, s.vertex, s.fragment[i],
                                                           s.surfaceLayout, color, depth));
            DUCT_TRY_ASSIGN(const auto farFragment,
                            package("scene_renderer.ocean_horizon", shader::Stage::Fragment,
                                    i ? "froxel" : "default"));
            DUCT_TRY_ASSIGN(s.horizonFragment[i],
                            LoadShaderModule(device, farFragment, "ocean_horizon_ps"));
            DUCT_TRY_ASSIGN(s.horizon[i], device.CreateGraphicsPipeline(
                                              {.vertexShader = s.horizonVertex,
                                               .fragmentShader = s.horizonFragment[i],
                                               .pipelineLayout = s.surfaceLayout,
                                               .colorAttachmentFormat = color,
                                               .depthStencil = {.depthTestEnable = true,
                                                                .depthWriteEnable = false,
                                                                .depthCompareOp = CompareOp::Less,
                                                                .depthAttachmentFormat = depth},
                                               .cullMode = CullMode::None,
                                               .debugName = "ocean_horizon"}));
        }
        DUCT_TRY_ASSIGN(const auto sliceVs,
                        package("scene_renderer.ocean_contact_slice", shader::Stage::Vertex));
        DUCT_TRY_ASSIGN(const auto slicePs,
                        package("scene_renderer.ocean_contact_slice", shader::Stage::Fragment));
        DUCT_TRY_ASSIGN(s.sliceVertex, LoadShaderModule(device, sliceVs, "ocean_contact_slice_vs"));
        DUCT_TRY_ASSIGN(s.sliceFragment,
                        LoadShaderModule(device, slicePs, "ocean_contact_slice_ps"));
        const PushConstantRange slicePush{.stages = ShaderStageMask::Vertex,
                                          .size = sizeof(ContactSliceConstants)};
        DUCT_TRY_ASSIGN(s.sliceLayout,
                        device.CreatePipelineLayout({.pushConstantRanges = {&slicePush, 1},
                                                     .debugName = "ocean_contact_slice"}));
        const VertexAttributeDesc slicePosition{.format = VertexFormat::Float32x3,
                                                .semanticName = "POSITION"};
        const VertexBufferLayoutDesc meshLayout{.stride = sizeof(resource::StaticMeshVertex),
                                                .attributes = {&slicePosition, 1}};
        // Signed winding counts accumulate in every channel, one per section height.
        constexpr ColorBlendState sum{.blendEnable = true,
                                      .dstColorBlendFactor = BlendFactor::One,
                                      .dstAlphaBlendFactor = BlendFactor::One};
        for (unsigned mirrored = 0; mirrored < s.slice.size(); ++mirrored) {
            DUCT_TRY_ASSIGN(
                s.slice[mirrored],
                device.CreateGraphicsPipeline(
                    {.vertexShader = s.sliceVertex,
                     .fragmentShader = s.sliceFragment,
                     .pipelineLayout = s.sliceLayout,
                     .colorAttachmentFormat = kHdr,
                     .vertexBuffers = {&meshLayout, 1},
                     .colorBlend = sum,
                     .cullMode = CullMode::None,
                     .frontFace = mirrored ? FrontFace::Clockwise : FrontFace::CounterClockwise,
                     .debugName = "ocean_contact_slice"}));
        }
        DUCT_TRY(s.MakeShadowed(shaders, frame, environment, shadow, color, depth));
        DUCT_TRY_ASSIGN(s.point, gpu.AcquireSampler({.minFilter = FilterMode::Nearest,
                                                     .magFilter = FilterMode::Nearest,
                                                     .mipFilter = FilterMode::Nearest,
                                                     .maxLod = 0,
                                                     .debugName = "ocean_fft_point"}));
        DUCT_TRY_ASSIGN(
            s.linear,
            gpu.AcquireSampler({.minFilter = FilterMode::Linear,
                                .magFilter = FilterMode::Linear,
                                .mipFilter = FilterMode::Linear,
                                .addressU = AddressMode::Repeat,
                                .addressV = AddressMode::Repeat,
                                .maxLod = 10,
                                .maxAnisotropy = std::min(
                                    8.0F, device.GetFeatureProfile().limits.maxSamplerAnisotropy),
                                .debugName = "ocean_surface_wrap"}));
        DUCT_TRY_ASSIGN(s.capillarySampler,
                        gpu.AcquireSampler({.minFilter = FilterMode::Linear,
                                            .magFilter = FilterMode::Linear,
                                            .mipFilter = FilterMode::Linear,
                                            .maxLod = 9,
                                            .debugName = "ocean_capillary_trilinear"}));
        DUCT_TRY_ASSIGN(s.visibilitySampler,
                        gpu.AcquireSampler({.minFilter = FilterMode::Linear,
                                            .magFilter = FilterMode::Linear,
                                            .addressU = AddressMode::ClampToEdge,
                                            .addressV = AddressMode::ClampToEdge,
                                            .debugName = "ocean_macro_bilinear"}));
        constexpr unsigned kLine = kOceanPatchCells + 1;
        std::array<math::float2, kLine * kLine> vertices{};
        for (unsigned z = 0; z < kLine; ++z)
            for (unsigned x = 0; x < kLine; ++x)
                vertices[z * kLine + x] = {static_cast<float>(x), static_cast<float>(z)};
        DUCT_TRY_ASSIGN(s.vertices, gpu.CreateBuffer({.size = sizeof(vertices),
                                                      .usage = BufferUsage::Vertex,
                                                      .memoryUsage = MemoryUsage::CpuToGpu,
                                                      .debugName = "ocean_grid_vertices"}));
        DUCT_TRY(device.WriteBuffer(s.vertices, 0, std::as_bytes(std::span{vertices})));
        std::array<std::uint32_t, kIndexCount> indices{};
        unsigned at = 0;
        for (unsigned z = 0; z < kOceanPatchCells; ++z) {
            for (unsigned x = 0; x < kOceanPatchCells; ++x) {
                const unsigned a = z * (kOceanPatchCells + 1) + x;
                const unsigned b = a + kOceanPatchCells + 1;
                for (const auto index : {a, b, a + 1, a + 1, b, b + 1})
                    indices[at++] = index;
            }
        }
        DUCT_TRY_ASSIGN(s.indices, gpu.CreateBuffer({.size = sizeof(indices),
                                                     .usage = BufferUsage::Index,
                                                     .memoryUsage = MemoryUsage::CpuToGpu,
                                                     .debugName = "ocean_static_grid"}));
        DUCT_TRY(device.WriteBuffer(s.indices, 0, std::as_bytes(std::span{indices})));
        return Result<void>::Ok();
    };
    auto result = create();
    s.unused = result.IsErr();
    return result;
}

auto OceanPass::Append(fg::Builder& graph, render::WorldId id, std::string_view output,
                       FrameResourceContext frame, const scene_renderer::RenderOceanData& ocean,
                       const scene_renderer::RenderViewData& camera, unsigned height,
                       float maxIblMip, float deltaSeconds, const PhysicalSkyReads& sky,
                       bool drawSkybox, ClearColor clearColor, math::float4 sun,
                       const OceanContactGeometry& contact, const OceanReceiverInputs& inputs)
    -> Result<OceanDrawBatch> {
    auto& s = *state_;
    const bool perspective = camera.projectionMatrix.m[3][3] == 0.0F;
    auto frustum = math::BuildFrustumFromViewProjection(camera.viewProjectionMatrix);
    if (perspective)
        frustum.planes[5] = {{0.0F, 0.0F, 0.0F}, 1.0F};
    auto patches = BuildOceanPatches(
        camera.cameraPosition, frustum, 8192.0F, ocean.seaLevel, 16 * ocean.settings.waveScale,
        ocean.settings.lodDistanceFactor, ocean.settings.lodAltitudeBlend);
    const auto wanted = scene::OceanResolution(ocean.settings.quality);
    auto& world = s.worlds[id.value];
    if (world.size != wanted) {
        DUCT_TRY_ASSIGN(const auto token, Token(s.gpu->GetDevice()));
        const double time = world.acceptedTime;
        DUCT_TRY(s.Retire(world, token));
        auto created = s.MakeFields(world, wanted);
        if (created.IsErr()) {
            auto error = std::move(created).TakeError();
            auto cleaned = s.Retire(world, token);
            if (cleaned.IsErr())
                error = std::move(error).WithRelated(std::move(cleaned).TakeError());
            return Result<OceanDrawBatch>::Err(std::move(error));
        }
        world.acceptedTime = time;
    }
    DUCT_TRY(s.Simulate(graph, world, id, ocean.settings, camera.cameraPosition, ocean.seaLevel,
                        deltaSeconds, sun, contact));
    if (patches.empty() && !perspective)
        return Result<OceanDrawBatch>::Ok({});
    DUCT_TRY(s.RecordFoamTile(graph, s.detail));
    auto& slots = s.views[std::string(output)];
    if (slots.size() < frame.framesInFlight * 2)
        slots.resize(frame.framesInFlight * 2);
    auto& slot = slots[2 * frame.frameSlot + world.foamIndex];
    const auto bytes = std::as_bytes(std::span(patches));
    const auto capacity =
        std::bit_ceil(std::max(std::size_t{1}, patches.size())) * sizeof(OceanPatchInstance);
    const auto d = world.textures[Displacement], f = world.textures[FoamA + world.foamIndex];
    // The surface pass reads these maps after this frame's compute writes and transitions.
    const bool sampleMacro = world.macroRecorded;
    const auto macroSun = sampleMacro ? world.textures[MacroSun] : s.detail.texture;
    const auto macroSky = sampleMacro ? world.textures[MacroSky] : s.detail.texture;
    if (slot.capacity < capacity || slot.displacement != d || slot.foam != f ||
        slot.skyView != sky.viewTexture || slot.macroSun != macroSun || slot.macroSky != macroSky) {
        DUCT_TRY_ASSIGN(const auto token, Token(s.gpu->GetDevice()));
        DUCT_TRY(s.Retire(slot, token));
        DUCT_TRY_ASSIGN(slot.staging, s.gpu->CreateBuffer({.size = capacity,
                                                           .usage = BufferUsage::TransferSrc,
                                                           .memoryUsage = MemoryUsage::CpuToGpu,
                                                           .debugName = "ocean_patch_staging"}));
        DUCT_TRY_ASSIGN(slot.storage, s.gpu->CreateBuffer({.size = capacity,
                                                           .usage = kPatchUsage,
                                                           .debugName = "ocean_patch_instances"}));
        const auto uniformRange =
            AlignUniformBindingRange(s.gpu->GetDevice(), sizeof(DrawConstants));
        DUCT_TRY_ASSIGN(slot.uniform, s.gpu->CreateBuffer({.size = uniformRange,
                                                           .usage = BufferUsage::Uniform,
                                                           .memoryUsage = MemoryUsage::CpuToGpu,
                                                           .debugName = "ocean_surface_uniforms"}));
        DUCT_TRY_ASSIGN(slot.group, s.gpu->AllocateBindGroup(
                                        {.layout = s.surfaceGroup,
                                         .kind = gpu_runtime::DescriptorKind::StorageBuffer,
                                         .debugName = "ocean_draw_bindings"}));
        const std::array writes{
            BindGroupWrite{.bindGroup = slot.group,
                           .binding = 0,
                           .type = BindingType::ReadOnlyStorageBuffer,
                           .buffer = {.buffer = slot.storage,
                                      .range = capacity,
                                      .stride = sizeof(OceanPatchInstance)}},
            Sample(slot.group, 1, d, s.linear),
            Sample(slot.group, 2, world.textures[Slope], s.linear),
            Sample(slot.group, 3, f, s.linear), Sample(slot.group, 4, s.detail.texture, s.linear),
            BindGroupWrite{.bindGroup = slot.group,
                           .binding = 5,
                           .type = BindingType::UniformBuffer,
                           .buffer = {.buffer = slot.uniform, .range = uniformRange}},
            // HDRI does not read the LUT. Keep the shared layout fully bound
            // with an already-resident 2D image; no placeholder allocation.
            Sample(slot.group, 6, sky.viewTexture.IsValid() ? sky.viewTexture : s.detail.texture,
                   sky.viewTexture.IsValid() ? sky.viewSampler : s.linear),
            Sample(slot.group, 7, world.textures[Derivatives], s.linear),
            Sample(slot.group, 8, world.textures[CapillarySlope], s.capillarySampler),
            Sample(slot.group, 9, world.textures[CapillaryMoments], s.capillarySampler),
            Sample(slot.group, 10, macroSun, s.visibilitySampler),
            Sample(slot.group, 11, macroSky, s.visibilitySampler),
            Sample(slot.group, 12, s.detail.texture, s.point),
            Sample(slot.group, 13, s.detail.texture, s.point),
            Sample(slot.group, 14, s.detail.texture, s.point),
            Sample(slot.group, 15, inputs.neutral, s.point)};
        DUCT_TRY(s.gpu->UpdateBindGroup(writes));
        slot.capacity = capacity;
        slot.displacement = d;
        slot.foam = f;
        slot.skyView = sky.viewTexture;
        slot.macroSun = macroSun;
        slot.macroSky = macroSky;
    }
    const auto& o = ocean.settings;
    const float fov = std::abs(camera.projectionMatrix.m[1][1]);
    const float downstream = o.windDirectionDeg * math::kPi / 180.0F + math::kPi;
    const math::float2 wind{std::cos(downstream), std::sin(downstream)};
    const float surfaceWind = SurfaceWind(o.seaState);
    const float relativeWind = math::Length(wind * (0.985F * surfaceWind) -
                                            world.moments.stokes * (o.waveScale * o.waveScale));
    // Drawn slopes scale with waveScale; capillaries additionally with their strength.
    const float capillarySlope = o.capillaryStrength * o.waveScale;
    const float slopeVariance = o.waveScale * o.waveScale * world.moments.slopeVariance +
                                capillarySlope * capillarySlope * world.shortWaveSlope;
    const DrawConstants constants{
        {ocean.seaLevel, o.waveScale, o.roughness, o.normalStrength},
        {o.waterScatterColor.x, o.waterScatterColor.y, o.waterScatterColor.z,
         o.viewScatterStrength},
        {o.bubbleColor.x, o.bubbleColor.y, o.bubbleColor.z, o.choppiness},
        {o.foamColor.x, o.foamColor.y, o.foamColor.z, 1.0F},
        {o.environmentStrength, o.lightScatterStrength, perspective ? 1.0F : 0.0F,
         static_cast<float>(wanted)},
        {static_cast<float>(height), 1.0F / fov, static_cast<float>(world.time), maxIblMip},
        {o.absorption.x, o.absorption.y, o.absorption.z, o.scatteringReach},
        {o.sunGlintSharpness, o.transmissionStrength, o.fadeDistanceScale, o.lodAltitudeBlend},
        {o.foamStrength, o.foamOldColorScale, o.foamNormalStrength,
         static_cast<float>(o.debugView)},
        world.foamOrigins,
        {sky.viewIrradiance.x, sky.viewIrradiance.y, sky.viewIrradiance.z, sky.viewHeightKm},
        {sky.sunDirection.x, sky.sunDirection.y, sky.sunDirection.z,
         kOceanHorizonMediumRangeMetres},
        {clearColor.r, clearColor.g, clearColor.b, drawSkybox ? 1.0F : 0.0F},
        {world.capillaryTail.x, world.capillaryTail.y, world.capillaryTail.z, o.capillaryStrength},
        world.macro,
        {downstream, relativeWind, surfaceWind, o.spindriftStrength},
        {o.refractionStrength, o.causticsStrength, inputs.sunRadius,
         inputs.normal != fg::kInvalidResourceHandle ? 1.0F : 0.0F},
        {o.ssrStrength, o.quality == scene::OceanQuality::Ultra ? 48.0F : 32.0F,
         std::max(0.25F, 4.0F * std::sqrt(world.moments.heightVariance) * o.waveScale), 350.0F},
        {float(inputs.width), float(inputs.height), float(inputs.width), float(inputs.height)},
        {camera.projectionMatrix.m[2][2], camera.projectionMatrix.m[3][2],
         camera.projectionMatrix.m[2][3], camera.projectionMatrix.m[3][3]},
        camera.viewMatrix,
        inputs.inverseViewProjection,
        inputs.viewProjection};
    DUCT_TRY(
        s.gpu->GetDevice().WriteBuffer(slot.uniform, 0, std::as_bytes(std::span{&constants, 1})));
    OceanDrawBatch batch{
        .displacement = world.resources[Displacement],
        .slope = world.resources[Slope],
        .derivatives = world.resources[Derivatives],
        .foam = world.resources[FoamA + world.foamIndex],
        .detail = s.detail.resource,
        .capillarySlope = world.resources[CapillarySlope],
        .capillaryMoments = world.resources[CapillaryMoments],
        .macroSun = sampleMacro ? world.resources[MacroSun] : fg::kInvalidResourceHandle,
        .macroSky = sampleMacro ? world.resources[MacroSky] : fg::kInvalidResourceHandle,
        .group = slot.group,
        .count = static_cast<unsigned>(patches.size()),
        .horizon = perspective,
        .waveSlope = std::sqrt(2.0F * slopeVariance)};
    if (patches.empty())
        return Result<OceanDrawBatch>::Ok(batch);
    DUCT_TRY(s.gpu->GetDevice().WriteBuffer(slot.staging, 0, bytes));
    const auto staging =
        graph.ImportBuffer("ocean_patch_staging", slot.staging,
                           {.sizeBytes = slot.capacity,
                            .usage = BufferUsage::TransferSrc,
                            .memoryUsage = MemoryUsage::CpuToGpu,
                            .initialState = ResourceState::CopySrc,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    const auto storage =
        graph.ImportBuffer("ocean_patch_instances", slot.storage,
                           {.sizeBytes = slot.capacity,
                            .usage = kPatchUsage,
                            .initialState = ResourceState::Common,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                            .finalState = ResourceState::Common});
    DUCT_TRY(graph.BeginPass(
        "ocean_patches/" + std::string(output), fg::PassType::Copy,
        [src = slot.staging, dst = slot.storage, count = bytes.size()](auto& context) {
            return context.commandList.CopyBufferRegion(src, 0, dst, 0, count);
        },
        {.displayName = "Ocean patch upload", .preferredQueue = GpuQueueClass::Graphics}));
    DUCT_TRY(
        graph.Read(staging, ResourceState::CopySrc, fg::FrameAccessStage::Transfer, kGraphics));
    DUCT_TRY(
        graph.Write(storage, ResourceState::CopyDst, fg::FrameAccessStage::Transfer, kGraphics));
    batch.patches = storage;
    auto& r = batch.receivers;
    const unsigned w = inputs.width, h = inputs.height;
    r.color = inputs.color;
    r.sourceDepth = inputs.depth;
    r.normal = inputs.normal;
    r.surface = slot.group;
    r.neutral = inputs.neutral;
    if (inputs.color == inputs.output) {
        DUCT_TRY_ASSIGN(r.color, graph.CreateTexture(
                                     {.width = w,
                                      .height = h,
                                      .usage = TextureUsage::TransferDst | TextureUsage::Sampled,
                                      .format = inputs.format,
                                      .debugName = "ocean_opaque_color_copy"}));
        DUCT_TRY(graph.BeginPass(
            "ocean_opaque_color/" + std::string(output), fg::PassType::Copy,
            [src = inputs.color, dst = r.color, w, h](auto& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(auto source, ctx.ResolveTexture(src, fg::FrameAccessIntent::Read));
                DUCT_TRY_ASSIGN(auto target, ctx.ResolveTexture(dst, fg::FrameAccessIntent::Write));
                return ctx.commandList.CopyTextureRegion(
                    {.kind = RenderingAttachmentTargetKind::Texture, .texture = source}, target,
                    {.width = w, .height = h});
            },
            {.displayName = "Ocean opaque radiance", .preferredQueue = GpuQueueClass::Graphics}));
        DUCT_TRY(graph.Read(inputs.color, ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                            kGraphics));
        DUCT_TRY(graph.Write(r.color, ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                             kGraphics));
    }
    DUCT_TRY_ASSIGN(r.depth, graph.CreateTexture({.width = w,
                                                  .height = h,
                                                  .usage = kUsage,
                                                  .format = Format::R32_SFloat,
                                                  .debugName = "ocean_opaque_depth"}));
    if (!slot.depthCopy.IsValid()) {
        DUCT_TRY_ASSIGN(slot.depthCopy, s.gpu->AllocateBindGroup(
                                            {.layout = s.programs[DepthCopy].group,
                                             .kind = gpu_runtime::DescriptorKind::StorageTexture,
                                             .debugName = "ocean_opaque_depth"}));
    }
    DUCT_TRY(graph.BeginPass(
        "ocean_opaque_depth/" + std::string(output), fg::PassType::Compute,
        [pipeline = s.programs[DepthCopy], bindings = slot.depthCopy, w, h](auto& ctx) {
            return Dispatch(ctx.commandList, pipeline, bindings, {}, (w + 7) / 8, (h + 7) / 8, 1);
        },
        {.displayName = "ocean_opaque_depth", .preferredQueue = GpuQueueClass::Graphics}));
    r.copy = slot.depthCopy;
    DUCT_TRY(graph.Read(inputs.depth, ResourceState::ShaderRead, kCompute, kGraphics));
    DUCT_TRY(graph.Write(r.depth, ResourceState::ShaderWrite, kCompute, kGraphics, true));
    if (o.ssrStrength > 0) {
        const OceanSSRDraw draw{s.frameLayout,
                                inputs.frameBindings,
                                s.vertex,
                                s.vertices,
                                s.indices,
                                slot.storage,
                                slot.uniform,
                                slot.capacity,
                                AlignUniformBindingRange(s.gpu->GetDevice(), sizeof(DrawConstants)),
                                sizeof(OceanPatchInstance),
                                kIndexCount,
                                s.point,
                                s.linear,
                                s.detail.texture};
        DUCT_TRY(s.reflections.Append(graph, *s.gpu, *s.shaderLibrary, slot.reflections, batch,
                                      draw, w, h, output));
    }
    return Result<OceanDrawBatch>::Ok(batch);
}

auto OceanPass::BindReceivers(const OceanReceiverFrame& r, const fg::Physicalization& physical,
                              TextureHandle normal) -> Result<void> {
    auto& s = *state_;
    auto resolve = [&](fg::ResourceHandle id) -> Result<TextureHandle> {
        auto it = physical.textureHandles.find(id);
        if (it == physical.textureHandles.end() || !it->second.IsValid())
            return Result<TextureHandle>::Err(ErrorCode::InvalidState,
                                              "Ocean receiver texture was not physicalized",
                                              ErrorSubsystem::Rendering);
        return Result<TextureHandle>::Ok(it->second);
    };
    DUCT_TRY_ASSIGN(auto src, resolve(r.sourceDepth));
    DUCT_TRY_ASSIGN(auto depth, resolve(r.depth));
    DUCT_TRY_ASSIGN(auto hdr, resolve(r.color));
    const auto n = r.normal != fg::kInvalidResourceHandle ? normal : s.detail.texture;
    auto hdrReflection = r.neutral;
    if (r.ssrResolved != fg::kInvalidResourceHandle) {
        DUCT_TRY_ASSIGN(hdrReflection, resolve(r.ssrResolved));
    }
    const std::array reads{Sample(r.surface, 15, hdrReflection, s.point),
                           Sample(r.surface, 12, hdr, s.visibilitySampler),
                           Sample(r.surface, 13, depth, s.point),
                           Sample(r.surface, 14, n, s.point),
                           Sample(r.copy, 0, src, s.point),
                           Storage(r.copy, 1, depth)};
    return s.gpu->UpdateBindGroup(reads);
}

auto OceanPass::Record(CommandList& command, const OceanDrawBatch& batch, bool froxel,
                       BindGroupHandle frame, BindGroupHandle environment, BindGroupHandle shadow)
    -> Result<void> {
    const auto& s = *state_;
    const auto bind = [&](PipelineHandle pipeline, PipelineHandle layout) -> Result<void> {
        DUCT_TRY(command.SetPipeline(pipeline));
        DUCT_TRY(command.SetBindGroup(0, layout, frame));
        DUCT_TRY(command.SetBindGroup(1, layout, batch.group));
        return command.SetBindGroup(2, layout, environment);
    };
    if (batch.count != 0) {
        if (shadow.IsValid()) {
            DUCT_TRY(bind(s.shadowed[froxel], s.shadowedLayout));
            DUCT_TRY(command.SetBindGroup(3, s.shadowedLayout, shadow));
        } else {
            DUCT_TRY(bind(s.surface[froxel], s.surfaceLayout));
        }
        DUCT_TRY(command.SetVertexBuffer(s.vertices));
        DUCT_TRY(command.SetIndexBuffer(s.indices));
        DUCT_TRY(command.DrawIndexed(kIndexCount, batch.count, 0, 0, 0));
    }
    if (batch.horizon) {
        DUCT_TRY(bind(s.horizon[froxel], s.surfaceLayout));
        DUCT_TRY(command.Draw(3));
    }
    return Result<void>::Ok();
}

auto OceanPass::Collect(std::span<const render::WorldId> worlds,
                        std::span<const std::string_view> outputs) -> Result<void> {
    if (!state_)
        return Result<void>::Ok();
    auto& s = *state_;
    auto& device = s.gpu->GetDevice();
    DUCT_TRY_ASSIGN(const auto token, Token(device));
    for (auto it = s.views.begin(); it != s.views.end();) {
        if (std::ranges::find(outputs, it->first) != outputs.end()) {
            ++it;
            continue;
        }
        for (auto& slot : it->second)
            DUCT_TRY(s.Retire(slot, token));
        it = s.views.erase(it);
    }
    for (auto it = s.worlds.begin(); it != s.worlds.end();) {
        if (std::ranges::find(worlds, render::WorldId{it->first}) != worlds.end()) {
            ++it;
            continue;
        }
        DUCT_TRY(s.Retire(it->second, token));
        it = s.worlds.erase(it);
    }
    s.unused = worlds.empty();
    return Result<void>::Ok();
}

auto OceanPass::ReleaseUnusedPrograms() -> Result<void> {
    if (!state_ || !state_->unused)
        return Result<void>::Ok();
    auto& device = state_->gpu->GetDevice();
    if (state_->lastUse.IsValid() &&
        !Completed(device.GetCompletedFrontier(), state_->lastUse.frontier))
        return Result<void>::Ok();
    return Destroy({});
}

void OceanPass::EndFrame(bool submitted) noexcept {
    if (!state_)
        return;
    auto& s = *state_;
    for (auto& [id, world] : s.worlds) {
        if (world.recorded && submitted) {
            world.acceptedTime = world.time;
            world.acceptedSpectrum = world.spectrum;
            world.acceptedFoamIndex = world.foamIndex;
            world.acceptedFoamMask = world.foamMask;
            world.acceptedFoamOrigins = world.foamOrigins;
            world.initialized = true;
            world.contact.initialized |= world.contact.recorded;
            world.macroInitialized |= world.macroRecorded;
        }
        world.recorded = false;
        world.contact.recorded = false;
        world.macroRecorded = false;
    }
    if (s.recorded && submitted)
        s.lastUse = s.gpu->GetDevice().LastSubmittedRetirementToken();
    s.recorded = false;
    s.detail.initialized |= s.detail.recorded && submitted;
    s.detail.recorded = false;
}

auto OceanPass::Destroy(GpuRetirementToken token) -> Result<void> {
    if (!state_)
        return Result<void>::Ok();
    auto& s = *state_;
    auto& device = s.gpu->GetDevice();
    if (!token.IsValid()) {
        DUCT_TRY_ASSIGN(token, Token(device));
    }
    for (auto& [id, slots] : s.views)
        for (auto& slot : slots)
            DUCT_TRY(s.Retire(slot, token));
    DUCT_TRY(s.reflections.Destroy(*s.gpu, token));
    for (auto& [id, world] : s.worlds)
        DUCT_TRY(s.Retire(world, token));
    if (s.detail.texture.IsValid())
        DUCT_TRY(s.gpu->RetireTexture(s.detail.texture, token));
    if (s.detail.staging.IsValid())
        DUCT_TRY(s.gpu->RetireBuffer(s.detail.staging, token));
    s.detail.texture.Reset();
    s.detail.staging.Reset();
    for (auto* buffer : {&s.vertices, &s.indices}) {
        if (buffer->IsValid())
            DUCT_TRY(s.gpu->RetireBuffer(*buffer, token));
        buffer->Reset();
    }
    for (auto sampler : {s.point, s.linear, s.capillarySampler, s.visibilitySampler})
        if (sampler.IsValid())
            DUCT_TRY(s.gpu->ReleaseSampler(sampler, token));
    for (const auto& pipelines : {s.surface, s.horizon, s.shadowed, s.slice})
        for (auto pipeline : pipelines)
            if (pipeline.IsValid())
                device.DestroyGraphicsPipeline(pipeline);
    if (s.shadowedLayout.IsValid())
        device.DestroyPipelineLayout(s.shadowedLayout);
    if (s.sliceLayout.IsValid())
        device.DestroyPipelineLayout(s.sliceLayout);
    for (const auto shader :
         {s.sliceVertex, s.sliceFragment, s.shadowedFragments[0], s.shadowedFragments[1]})
        if (shader.IsValid())
            device.DestroyShaderModule(shader);
    if (s.surfaceLayout.IsValid())
        device.DestroyPipelineLayout(s.surfaceLayout);
    if (s.surfaceGroup.IsValid())
        device.DestroyBindGroupLayout(s.surfaceGroup);
    for (const auto& shaders : {s.fragment, s.horizonFragment})
        for (auto shader : shaders)
            if (shader.IsValid())
                device.DestroyShaderModule(shader);
    if (s.horizonVertex.IsValid())
        device.DestroyShaderModule(s.horizonVertex);
    if (s.vertex.IsValid())
        device.DestroyShaderModule(s.vertex);
    for (auto& p : s.programs) {
        if (p.pipeline.IsValid())
            device.DestroyComputePipeline(p.pipeline);
        if (p.layout.IsValid())
            device.DestroyPipelineLayout(p.layout);
        if (p.group.IsValid())
            device.DestroyBindGroupLayout(p.group);
        if (p.shader.IsValid())
            device.DestroyShaderModule(p.shader);
    }
    state_.reset();
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
