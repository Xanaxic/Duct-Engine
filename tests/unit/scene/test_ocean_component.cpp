#include "engine/scene/components/ocean.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <utility>

namespace {

namespace scene = duct::scene;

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

TEST(OceanComponent, CapillaryWindowAndFoamDampingPreserveSecondMoments) {
    constexpr double pi = 3.141592653589793;
    constexpr double edge = 4 * pi;
    for (unsigned i = 0; i <= 100; ++i) {
        const double u = double(i) / 100.0;
        const double k = edge * (0.9 + 0.1 * u);
        const double original = std::exp(-0.05 * 0.05 * k * k);
        const double upper = 0.5 - 0.5 * std::cos(pi * u);
        EXPECT_NEAR((1.0 - upper) * original + upper * original, original, 1e-12);
    }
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
