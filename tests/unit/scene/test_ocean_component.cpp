#include "engine/scene/components/ocean.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

namespace {

namespace scene = duct::scene;

TEST(OceanComponent, SceneInteractionControlsHaveIndependentDefaultsAndRanges) {
    using Ocean = scene::OceanComponent;
    struct Control {
        const char* name;
        float Ocean::* member;
        float defaultValue;
        float maximum;
    };
    constexpr std::array controls{
        Control{"Screen-Space Reflections", &Ocean::ssrStrength, 1.0F, 1.0F},
        Control{"Refraction Strength", &Ocean::refractionStrength, 1.0F, 1.0F},
        Control{"Caustics Strength", &Ocean::causticsStrength, 1.0F, 2.0F},
        Control{"Contact Foam Width", &Ocean::contactFoamWidth, 0.65F, 3.0F},
    };
    for (const auto& [name, member, defaultValue, maximum] : controls) {
        SCOPED_TRACE(name);
        Ocean ocean;
        EXPECT_FLOAT_EQ(ocean.*member, defaultValue);
        ocean.*member = 0.0F;
        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::None);
        ocean.*member = maximum;
        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::None);
        ocean.*member = -0.01F;
        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::ScalarRange);
        ocean.*member = std::nextafter(maximum, std::numeric_limits<float>::infinity());
        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::ScalarRange);
    }
}

TEST(OceanComponent, ReflectionDebugModesFollowFoamCoverage) {
    scene::OceanComponent ocean;
    for (const auto mode :
         {scene::OceanDebugView::FoamCoverage, scene::OceanDebugView::SsrHit,
          scene::OceanDebugView::SsrConfidence, scene::OceanDebugView::WaterlineCoverage,
          scene::OceanDebugView::MediumTopology}) {
        ocean.debugView = mode;
        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::None);
    }
    ocean.debugView = static_cast<scene::OceanDebugView>(
        static_cast<unsigned>(scene::OceanDebugView::MediumTopology) + 1);
    EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::DebugView);
}

TEST(OceanComponent, FoamDefaultsAndPresetEditsPreserveAuthoredOptics) {
    scene::OceanComponent ocean;
    EXPECT_FLOAT_EQ(ocean.foamFreshDecay, 1.5F);
    EXPECT_FLOAT_EQ(ocean.foamOldDecay, 0.16F);
    EXPECT_FLOAT_EQ(ocean.foamAgingTransfer, 0.55F);
    EXPECT_FLOAT_EQ(ocean.foamDiffusion, 0.10F);
    EXPECT_EQ(ocean.bubbleColor, (duct::math::float3{0.16F, 0.66F, 0.58F}));
    EXPECT_EQ(ocean.foamColor, (duct::math::float3{0.82F, 0.84F, 0.85F}));
    EXPECT_FLOAT_EQ(ocean.foamOldColorScale, 0.88F);
    EXPECT_FLOAT_EQ(ocean.langmuirStrength, 1.0F);
    EXPECT_FLOAT_EQ(ocean.spindriftStrength, 1.0F);
    ocean.foamOldDecay = 0.02F;
    ocean.foamFreshDecay = 0.5F;
    ocean.foamOldColorScale = 0.68F;
    ocean.langmuirStrength = 0.0F;
    ocean.spindriftStrength = 0.4F;
    scene::ApplyOceanPreset(ocean, scene::OceanPreset::Storm);
    EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::None);
    EXPECT_FLOAT_EQ(ocean.foamOldDecay, 0.02F);
    EXPECT_FLOAT_EQ(ocean.foamFreshDecay, 0.5F);
    EXPECT_FLOAT_EQ(ocean.foamOldColorScale, 0.68F);
    EXPECT_FLOAT_EQ(ocean.langmuirStrength, 0.0F);
    EXPECT_FLOAT_EQ(ocean.spindriftStrength, 0.4F);
    ocean.foamFreshDecay = std::nextafter(0.5F, 0.0F);
    EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::ScalarRange);
    ocean.foamFreshDecay = 0.5F;
    ocean.foamOldDecay = std::nextafter(0.02F, 0.0F);
    EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::ScalarRange);
}

TEST(OceanFoamTransport, SpectrumBranchAndWindSeaStokesFollowTheCrest) {
    constexpr double k = 1.0;
    const double omega = std::sqrt(9.81 * k);
    constexpr double dt = 0.15;
    const double crest = -omega * dt / k;
    EXPECT_NEAR(std::cos(k * crest + omega * dt), 1.0, 1e-12);
    EXPECT_LT(std::cos(k * -crest + omega * dt), 0.8);
    constexpr double branchVariance = 0.015;
    const double stokes = 2.0 * omega * -k * branchVariance;
    EXPECT_LT(stokes, 0.0);
    EXPECT_GT(stokes * crest, 0.0);
}

TEST(OceanFoamTransport, CommonFacesConserveMassAndAgeOnPeriodicConvergence) {
    constexpr int n = 24;
    constexpr double spacing = 14.0 / n;
    const double diffusion = scene::OceanComponent{}.foamDiffusion;
    constexpr double dt = 0.25;
    ASSERT_LE(dt * ((0.25 + 0.26) / spacing + 4.0 * diffusion / (spacing * spacing)), 0.9);
    using Field = std::array<double, n * n>;
    Field mass{}, moment{};
    mass.fill(1.0);
    moment.fill(7.0);
    const auto check = [&](const Field& field) {
        return std::accumulate(field.begin(), field.end(), 0.0) * spacing * spacing;
    };
    const double initialMass = check(mass), initialMoment = check(moment);
    const auto move = [&](Field& field) {
        auto next = field;
        const auto face = [&](int a, int b, double v) {
            const double donor = v > 0 ? field[a] : field[b];
            const double transfer =
                (v * donor + diffusion * (field[a] - field[b]) / spacing) * dt / spacing;
            next[a] -= transfer;
            next[b] += transfer;
        };
        for (int y = 0; y < n; ++y) {
            const double theta = (y + 1.0) * (2 * std::numbers::pi / n);
            const double crosswind = -0.26 * std::sin(theta);
            for (int x = 0; x < n; ++x) {
                const int centre = y * n + x;
                face(centre, y * n + (x + 1) % n, 0.25);
                face(centre, ((y + 1) % n) * n + x, crosswind);
            }
        }
        field = next;
    };
    for (int iteration = 0; iteration < 400; ++iteration) {
        move(mass);
        move(moment);
        EXPECT_GE(*std::min_element(mass.begin(), mass.end()), 0.0);
    }
    EXPECT_GT(*std::max_element(mass.begin(), mass.end()), 2.0); // A real convergence line.
    EXPECT_NEAR(check(mass), initialMass, 1e-10);
    EXPECT_NEAR(check(moment), initialMoment, 1e-9);
    for (int i = 0; i < n * n; ++i)
        EXPECT_NEAR(moment[i], 7.0 * mass[i], 1e-12) << i;
}

TEST(OceanFoamTransport, QuadraticRuptureConvergesAndDoesNotResetAge) {
    constexpr double convergence = 2.0 * std::numbers::pi * 0.26 / 14.0, source = 0.28, beta = 0.15;
    const double decay = scene::OceanComponent{}.foamOldDecay;
    constexpr double dt = 0.001;
    const double net = convergence - decay;
    const double steady = (net + std::sqrt(net * net + 4.0 * beta * source)) / (2.0 * beta);
    double r = 0.0;
    for (int i = 0; i < 60000; ++i) {
        r = r * std::exp(net * dt) + source * std::expm1(net * dt) / net;
        r /= 1.0 + beta * r * dt;
    }
    EXPECT_NEAR(r, steady, 0.0006);
    for (double rupture : {0.0, beta}) {
        double load = 2.0, moment = 10.0;
        constexpr double step = 0.1;
        for (int i = 0; i < 10; ++i) {
            const double agedLoad = load * std::exp(-decay * step);
            const double survival = 1.0 / (1.0 + rupture * agedLoad * step);
            moment = (moment * std::exp(-decay * step) + step * agedLoad) * survival;
            load = agedLoad * survival;
        }
        EXPECT_NEAR(moment / load, 6.0, 1e-12);
    }
}

TEST(OceanFoamTransport, IntegerRebasePreservesOverlappingCellMassAndAge) {
    constexpr int n = 32, shift = 16;
    using State = std::array<double, 4>;
    std::array<State, n> grid{}, rebased{};
    for (int i = 0; i < n; ++i)
        grid[i] = {0.0, 1.0 + i * 0.1, i * 0.7, i * 0.13};
    for (int i = 0; i < n; ++i)
        rebased[i] = i + shift < n ? grid[i + shift] : State{0.0, 1.0, 0.0, 0.0};
    for (int i = 0; i + shift < n; ++i) {
        const auto& a = grid[i + shift];
        const auto& b = rebased[i];
        EXPECT_DOUBLE_EQ(a[1] * a[3], b[1] * b[3]);
        EXPECT_DOUBLE_EQ(a[1] * a[2], b[1] * b[2]);
    }
}

TEST(OceanComponent, PresetsOnlyChangeSeaState) {

    scene::OceanComponent ocean;

    EXPECT_FLOAT_EQ(ocean.seaState, 2.0F);

    EXPECT_FLOAT_EQ(ocean.swellWavelength, 300.0F);

    EXPECT_FLOAT_EQ(ocean.waterDepth, 200.0F);

    EXPECT_EQ(scene::OceanResolution(ocean.quality), 512U);

    ocean.waveScale = 1.4F;

    ocean.foamEnabled = false;

    for (const auto [preset, state] : {std::pair{scene::OceanPreset::Calm, 0.5F},

                                       std::pair{scene::OceanPreset::Storm, 7.0F},

                                       std::pair{scene::OceanPreset::Breeze, 2.0F}}) {

        scene::ApplyOceanPreset(ocean, preset);

        EXPECT_EQ(ocean.preset, preset);

        EXPECT_FLOAT_EQ(ocean.seaState, state);

        EXPECT_FLOAT_EQ(ocean.waveScale, 1.4F);

        EXPECT_FALSE(ocean.foamEnabled);
    }
}

TEST(OceanComponent, SwellWavelengthDomainAndInvalidValuesAreRejected) {

    scene::OceanComponent ocean;

    for (float wavelength : {150.0F, 1500.0F}) {

        ocean.swellWavelength = wavelength;

        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::None);
    }

    for (float wavelength : {149.0F, 1501.0F, std::numeric_limits<float>::quiet_NaN()}) {

        ocean.swellWavelength = wavelength;

        EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::ScalarRange);
    }
}

TEST(OceanComponent, OpticalControlsHaveIndependentNeutralSettings) {
    scene::OceanComponent ocean;
    EXPECT_FLOAT_EQ(ocean.capillaryStrength, 0.40F);
    EXPECT_FLOAT_EQ(ocean.waveOcclusionStrength, 1.0F);
    ocean.capillaryStrength = 0.0F;
    ocean.waveOcclusionStrength = 0.0F;
    scene::ApplyOceanPreset(ocean, scene::OceanPreset::Storm);
    EXPECT_FLOAT_EQ(ocean.capillaryStrength, 0.0F);
    EXPECT_FLOAT_EQ(ocean.waveOcclusionStrength, 0.0F);
    EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::None);
    ocean.waveOcclusionStrength = 1.01F;
    EXPECT_EQ(scene::ValidateOceanFields(ocean), scene::OceanFieldIssue::ScalarRange);
}

TEST(OceanComponent, FoamDampingPreservesSecondMomentsAndPositiveSemidefiniteness) {
    constexpr std::array mean{0.24, -0.11};
    constexpr std::array Q{0.21, -0.067, 0.19};
    for (const double foam : {1.0, 0.37}) {
        for (unsigned i = 0; i <= 100; ++i) {
            const double keep = double(i) / 100.0;
            const double resolvedX = foam * keep * mean[0], resolvedZ = foam * keep * mean[1];
            const double xx = Q[0] - keep * keep * mean[0] * mean[0];
            const double xz = Q[1] - keep * keep * mean[0] * mean[1];
            const double zz = Q[2] - keep * keep * mean[1] * mean[1];
            EXPECT_NEAR(resolvedX * resolvedX + foam * foam * xx, foam * foam * Q[0], 1e-12);
            EXPECT_NEAR(resolvedX * resolvedZ + foam * foam * xz, foam * foam * Q[1], 1e-12);
            EXPECT_NEAR(resolvedZ * resolvedZ + foam * foam * zz, foam * foam * Q[2], 1e-12);
            EXPECT_GE(xx * zz - xz * xz, 0.0);
            // This non-axis-aligned change of basis preserves PSD; the
            // doubled Beckmann covariance is used in both NDF and masking.
            const double a = 2 * (xx + xz + 0.25 * zz);
            const double b = 2 * (0.6 * xx + 1.5 * xz + 0.6 * zz);
            const double c = 2 * (0.36 * xx + 1.44 * xz + 1.44 * zz);
            EXPECT_GE(a * c - b * b, 0.0);
        }
    }
}

TEST(OceanComponent, CapillarySingleModeUsesPositiveInverseAndTheLoopFrequency) {
    using C = std::complex<double>;
    constexpr double pi = std::numbers::pi;
    constexpr double period = 200.0;
    constexpr double tile = 4.0;
    constexpr unsigned N = 512;
    constexpr unsigned m = 105;
    constexpr double k = 2.0 * pi * m / tile;
    const double km = std::sqrt(1025.0 * 9.81 / 0.074);
    const double physical = std::sqrt(9.81 * k * (1.0 + (k / km) * (k / km)));
    const double phase = std::round(physical * period / (2.0 * pi)) * (2.0 * pi / period);
    const auto sample = [&](double x, double t) {
        const C h0 = C{0.03 * N * N / 2.0, 0.0};
        const C forward = h0 * std::polar(1.0, (k * x + phase * t));
        return (C{0, k} * forward - C{0, k} * std::conj(forward)).real() / (N * N);
    };
    for (const double x : {0.0, 0.07, 1.2}) {
        EXPECT_NEAR(sample(x, 0.21), -0.03 * k * std::sin(k * x + phase * 0.21), 1e-10);
        EXPECT_NEAR(sample(x, 0.21), sample(x, 200.21), 1e-9);
        // With a +i inverse the phase advects toward negative X.
        EXPECT_NEAR(sample(x, 0.21), sample(x - phase * 0.02 / k, 0.23), 1e-10);
    }
}

TEST(OceanComponent, WorldSpaceMacroHeightAndDistantWallVisibility) {
    const auto disk = [](double beta, double horizon) {
        const double z = std::clamp((beta - horizon) / 0.004625, -1.0, 1.0);
        return (std::acos(-z) + z * std::sqrt(1.0 - z * z)) / std::numbers::pi;
    };
    const double horizon = std::atan2(4.0, 20.0);
    EXPECT_NEAR(disk(horizon, horizon), 0.5, 1e-12);
    EXPECT_EQ(disk(horizon - 0.01, horizon), 0.0);
    EXPECT_EQ(disk(horizon + 0.01, horizon), 1.0);

    // A displaced, piecewise affine triangle must not use its rest-cell
    // index for height culling. The XZ AABB includes every interior sample.
    for (const double chop : {1.0, 2.0}) {
        const std::array x{2.0 + 11.0 * chop, 4.0 + 13.0 * chop, 3.0 + 9.0 * chop};
        const std::array h{1.0, 4.0, -2.0};
        const int minCell = int(std::floor(*std::min_element(x.begin(), x.end()) / 4.0));
        const int maxCell = int(std::floor(*std::max_element(x.begin(), x.end()) / 4.0));
        const double maxHeight = *std::max_element(h.begin(), h.end());
        for (unsigned i = 0; i <= 16; ++i) {
            for (unsigned j = 0; j <= 16 - i; ++j) {
                const double u = i / 16.0, v = j / 16.0, w = 1.0 - u - v;
                const int cell = int(std::floor((u * x[0] + v * x[1] + w * x[2]) / 4.0));
                EXPECT_GE(cell, minCell);
                EXPECT_LE(cell, maxCell);
                EXPECT_LE(u * h[0] + v * h[1] + w * h[2], maxHeight);
            }
        }
    }
    // Same perfectly flat receiver; a distant wall spanning half the
    // azimuths drops visibility even though local derivatives are identical.
    for (const unsigned n : {8, 16}) {
        double sky = 0.0;
        for (unsigned i = 0; i < n; ++i) {
            const double theta = 2.0 * std::numbers::pi * (i + 0.5) / n;
            const double h = std::cos(theta) > 0.0 ? std::atan(0.5 * std::cos(theta)) : 0.0;
            sky += std::cos(h) * std::cos(h) / n;
        }
        EXPECT_LT(sky, 0.95);
        EXPECT_GT(sky, 0.92);
    }
}

} // namespace
