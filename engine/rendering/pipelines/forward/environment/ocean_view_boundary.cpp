#include "ocean_view_boundary.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace duct::render_pipeline_forward {
auto SpectrumParameters(const scene::OceanComponent& ocean, unsigned n, double time)
    -> OceanSimulation {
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

// Integrate the zeroth and first angular moments of the directional branch spectrum.
auto IntegrateSpectrum(const OceanSimulation& sim) -> SpectrumMoments {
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

namespace {
constexpr double kPi = 3.14159265358979323846;
auto Hash(unsigned x) -> unsigned {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    return x ^ (x >> 16);
}
auto Gaussian(unsigned seed) -> double {
    const float u = std::max(1e-7F, static_cast<float>(Hash(seed)) / 4294967296.F);
    const float v = static_cast<float>(Hash(seed * 0x9e3779b1U + 0x12345U)) / 4294967296.F;
    return std::sqrt(-2 * std::log(u)) * std::cos(2 * math::kPi * v);
}
auto NormFactor(double s) -> double {
    return s < 5 ? (((-.000564 * s + .00776) * s - .044) * s + .192) * s + .163
                 : (((-4.80e-8 * s + 1.07e-5) * s - 9.53e-4) * s + .059) * s + .393;
}
} // namespace

auto BoundOceanDisplacement(const OceanSimulation& sim, float waveScale)
    -> OceanDisplacementBounds {
    constexpr double g = 9.81;
    constexpr std::array lengths{2048., 512., 128., 64.}, shortest{256., 64., 16., .5},
        longest{2048., 256., 64., 16.}, offsets{-.1396, .0873, -.2618, .3491},
        weights{1., .9, 1.1, 1.4}, chop{1.3, 2.8, 3., 1.8};
    double height = 0, horizontal = 0;
    for (unsigned c = 0; c < 4; ++c) {
        const double dk = 2 * kPi / lengths[c], kmin = 2 * kPi / longest[c],
                     kmax = 2 * kPi / shortest[c];
        const int half = static_cast<int>(sim.size / 2);
        const int radius = std::min(half, static_cast<int>(std::ceil(lengths[c] / shortest[c])));
        double sum = 0;
        for (int y = -radius; y <= std::min(radius, half - 1); ++y)
            for (int x = -radius; x <= std::min(radius, half - 1); ++x) {
                const double k = std::hypot(x, y) * dk;
                if (k < .9 * kmin * (1 - 1e-6) || k > kmax * (1 + 1e-6) || !k)
                    continue;
                const double th = std::tanh(std::min(k * sim.depth, 20.)),
                             omega = std::sqrt(g * k * th);
                const double deriv = g * (th + k * sim.depth * (1 - th * th)) / (2 * omega);
                const double wh = omega * std::sqrt(sim.depth / g);
                const double tma = wh <= 1  ? .5 * wh * wh
                                   : wh < 2 ? 1 - .5 * (2 - wh) * (2 - wh)
                                            : 1;
                const double ramp = std::clamp(
                    std::min((k - .9 * kmin) / (.1 * kmin), (kmax - k) / (.1 * kmax)), 0., 1.);
                const double band = .5 - .5 * std::cos(kPi * ramp);
                const double base = tma * std::exp(-std::pow(k * sim.shortWaveFade, 2)) *
                                    (band + 1e-6) * deriv / std::max(k, .0001) * dk * dk;
                for (bool swell : {false, true}) {
                    const double wind = swell ? 5 : sim.windSpeed,
                                 fetch = swell ? sim.swellFetch : sim.fetch;
                    const double peak = 22 * std::pow(wind * fetch / (g * g), -.33);
                    const double r = std::exp(
                        -.5 * std::pow((omega - peak) / ((omega <= peak ? .07 : .09) * peak), 2));
                    const double j = .076 * std::pow(g * fetch / (wind * wind), -.22) * g * g *
                                     std::pow(omega, -5) *
                                     std::exp(-1.25 * std::pow(peak / omega, 4)) *
                                     std::pow(swell ? sim.swellGamma : 5., r);
                    const double ratio = omega / peak;
                    // At the discontinuity include both one-sided spreading kernels.
                    const double s0 = 16 * std::tanh(std::min(20., ratio)) * (swell ? .64 : .16);
                    const double delta = std::atan2(y, x) - offsets[c] - sim.windDirection -
                                         (swell ? sim.swellDirection : 0);
                    const double blend = swell ? .4 : sim.spreadBlend;
                    auto direction = [&](double power) {
                        const double s = power + s0;
                        return std::lerp(
                            2 / kPi * std::pow(std::cos(delta), 2),
                            NormFactor(s) *
                                std::pow(std::max(std::abs(std::cos(.5 * delta)), 1e-6), 2 * s),
                            blend);
                    };
                    double d = direction(omega > peak ? 9.77 * std::pow(ratio, -2.5)
                                                      : 6.97 * std::pow(ratio, 5));
                    if (std::abs(ratio - 1) < 1e-5)
                        d = std::max(d, std::max(direction(9.77), direction(6.97)));
                    const unsigned seed =
                        unsigned(x + half) * 2654435761U + unsigned(y + half) * 40503U +
                        c * 0x9e3779b9U +
                        std::bit_cast<unsigned>(float(sim.seed) + (swell ? 99991.F : 0.F)) *
                            0x7f4a7c15U;
                    // N² in initialSpectrum cancels the two inverse FFT normalizations. Bound wind
                    // and swell separately, and count the conjugate partner by index permutation.
                    sum += 2 * sim.scale * weights[c] * (swell ? sim.swellIntensity : 1.) *
                           std::sqrt(2 * j * (d + 1e-6) * base) *
                           (std::hypot(Gaussian(seed), Gaussian(seed + 0x9e3779b9U)) + 1e-5);
                }
            }
        height += sum;
        horizontal += std::min(4., sim.choppiness * chop[c]) * sum;
    }
    // Convex bilinear/mip/triangle filters and cascade fades cannot increase the envelope.
    // Include FP16 storage at assembly and successive mips plus packed FP32 butterfly error.
    auto outward = [&](double v) {
        return std::nextafter(static_cast<float>((1.015 * v + .00001) * waveScale),
                              std::numeric_limits<float>::infinity());
    };
    return {outward(height), outward(horizontal)};
}

auto ClassifyView(const math::float4x4& inverseVp, math::float3 eye, math::float2 jitterEnvelope,
                  float seaLevel, OceanDisplacementBounds bounds) -> OceanNearPlane {
    float lo = eye.y, hi = eye.y;
    OceanNearPlane plane{OceanViewSubmersion::Mixed, {eye.x, eye.z}, {eye.x, eye.z}};
    for (float y : {-1.F, 1.F})
        for (float x : {-1.F, 1.F}) {
            const auto h = inverseVp * math::float4{x * (1 + jitterEnvelope.x),
                                                    y * (1 + jitterEnvelope.y), 0, 1};
            const auto p = h * (1.F / h.w);
            lo = std::min(lo, p.y);
            hi = std::max(hi, p.y);
            plane.minXZ = {std::min(plane.minXZ.x, p.x), std::min(plane.minXZ.y, p.z)};
            plane.maxXZ = {std::max(plane.maxXZ.x, p.x), std::max(plane.maxXZ.y, p.z)};
        }
    const float margin = 32 * std::numeric_limits<float>::epsilon() *
                         std::max({1.F, std::abs(lo), std::abs(hi), std::abs(seaLevel)});
    if (lo > seaLevel + bounds.certifiedHeightBound + margin)
        plane.medium = OceanViewSubmersion::Dry;
    if (hi < seaLevel - bounds.certifiedHeightBound - margin)
        plane.medium = OceanViewSubmersion::Wet;
    return plane;
}
auto PrepareOceanView(const scene_renderer::RenderOceanData& ocean,
                      const scene_renderer::RenderViewData& camera, const math::float4x4& inverseVp,
                      math::float2 jitterEnvelope, OceanDisplacementBounds bounds)
    -> PreparedOceanView {
    PreparedOceanView view{};
    view.bounds = bounds;
    view.nearPlane =
        ClassifyView(inverseVp, camera.cameraPosition, jitterEnvelope, ocean.seaLevel, bounds);
    const bool dry = view.nearPlane.medium == OceanViewSubmersion::Dry;
    auto frustum = math::BuildFrustumFromViewProjection(camera.viewProjectionMatrix);
    if (camera.projectionMatrix.m[3][3] == 0.F)
        frustum.planes[5] = {{0, 0, 0}, 1};
    const float extent = dry ? 16 * ocean.settings.waveScale
                             : std::max({16 * ocean.settings.waveScale, bounds.certifiedHeightBound,
                                         bounds.certifiedHorizontalBound});
    view.patches =
        BuildOceanPatches(camera.cameraPosition, frustum, 8192.F, ocean.seaLevel, extent,
                          ocean.settings.lodDistanceFactor, ocean.settings.lodAltitudeBlend);
    if (view.nearPlane.medium == OceanViewSubmersion::Mixed) {
        const auto end =
            std::stable_partition(view.patches.begin(), view.patches.end(), [&](const auto& patch) {
                const float r = bounds.certifiedHorizontalBound;
                return patch.originXZ.x <= view.nearPlane.maxXZ.x + r &&
                       patch.originXZ.x + patch.patchSize >= view.nearPlane.minXZ.x - r &&
                       patch.originXZ.y <= view.nearPlane.maxXZ.y + r &&
                       patch.originXZ.y + patch.patchSize >= view.nearPlane.minXZ.y - r;
            });
        view.nearPatchCount = static_cast<unsigned>(end - view.patches.begin());
    }
    return view;
}
} // namespace duct::render_pipeline_forward
