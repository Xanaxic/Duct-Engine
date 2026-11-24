// Offline fit for the Duct direct-light BRDF. See Heitz et al., SIGGRAPH 2016:
// https://doi.org/10.1145/2897824.2925895
// Build: cl /std:c++20 /O2 /EHsc /I. tools/generate_ltc_lut.cpp
// Run: generate_ltc_lut path/to/ltc_lut.inc
#include "engine/core/math/packing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <span>
#include <vector>

namespace {
constexpr double kPi = std::numbers::pi;
constexpr double kMinRoughness = .045;
constexpr int kSize = 64;
constexpr int kHorizon = 47;

struct Direction {
    double x, y, z;
};

auto Dot(Direction a, Direction b) -> double {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

auto SampleAzimuth(double z, double azimuth) -> Direction {
    const double r = std::sqrt(std::max(0.0, 1.0 - z * z));
    return {r * std::cos(azimuth), r * std::sin(azimuth), z};
}

auto RadicalInverse(std::uint32_t n) -> double {
    double result = 0, weight = .5;
    for (; n; n >>= 1, weight *= .5)
        result += (n & 1) * weight;
    return result;
}

auto Distribution(double nh, double alphaSquared) -> double {
    const double nh2 = nh * nh;
    const double denominator = (1.0 - nh2) + alphaSquared * nh2;
    return alphaSquared / (kPi * denominator * denominator);
}

struct Sample {
    Direction light;
    double kernel;
    double fresnel;
    double weight;
    double reflectionWeight;
};

auto SampleHemisphere(double roughness, Direction view, std::uint32_t count)
    -> std::vector<Sample> {
    const double alphaSquared = std::pow(roughness, 4);
    const double k = (roughness + 1) * (roughness + 1) / 8;
    const double nv = std::max(std::abs(view.z), 1e-4);
    const auto g = [k](double cosine) { return cosine / (cosine * (1 - k) + k); };
    const double gv = g(nv);
    std::vector<Sample> samples;
    samples.reserve(2 * count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const double u = (i + .5) / count;
        const double phi = 2 * kPi * RadicalInverse(i);
        const Direction h = SampleAzimuth(std::sqrt((1 - u) / (1 - u + alphaSquared * u)), phi);
        const double vh = Dot(view, h);
        const Direction ggx{2 * vh * h.x - view.x, 2 * vh * h.y - view.y, 2 * vh * h.z - view.z};
        const std::array directions{ggx, SampleAzimuth(u, phi + 1.0)};
        for (const auto l : directions) {
            if (l.z <= 0)
                continue;
            const Direction sum{view.x + l.x, l.y, view.z + l.z};
            const double sumLength = std::sqrt(Dot(sum, sum));
            if (sumLength <= .001)
                continue;
            const double nh = std::clamp(sum.z / sumLength, -1.0, 1.0);
            const double vDotH = std::clamp(Dot(view, sum) / sumLength, 0.0, 1.0);
            // The positive-hemisphere half-vector proposal maps the same reflection for H and -H.
            const double pdf =
                Distribution(std::abs(nh), alphaSquared) * std::abs(nh) / (2 * sumLength);
            const double kernel = Distribution(std::max(nh, 0.0), alphaSquared) * gv * g(l.z) *
                                  l.z / std::max(4 * nv * l.z, 1e-4);
            samples.push_back({l, kernel, std::pow(1 - vDotH, 5), 1.0 / (count * (pdf + .5 / kPi)),
                               std::clamp((l.z * view.z - l.x * view.x - .89) / .11, 0.0, 1.0)});
        }
    }
    return samples;
}

using Shape = std::array<double, 4>;

auto ShapeError(std::span<const Sample> samples, double mass, Shape shape) -> double {
    const auto [p, q, u, v] = shape;
    if (std::abs(p) > 16 || std::abs(q) > 16 || std::abs(u) > 64 || std::abs(v) > 64)
        return 1e30;
    const double a = std::exp2(p), d = std::exp2(q);
    const double z = .5 * (1 + 1 / std::sqrt(1 + v * v));
    const double normalization = a * d / (kPi * z);
    double error = 0, targetReflection = 0, densityReflection = 0;
    for (const auto& sample : samples) {
        const auto [x, y, lz] = sample.light;
        const double bx = a * (x + u * lz);
        const double bz = v * bx + d * lz;
        const double lengthSq = bx * bx + y * y + bz * bz;
        const double target = sample.kernel / mass;
        const double density = normalization * std::max(bz, 0.0) / (lengthSq * lengthSq);
        const double residual = std::sqrt(density) - std::sqrt(target);
        error += sample.weight * residual * residual;
        targetReflection += sample.weight * sample.reflectionWeight * target;
        densityReflection += sample.weight * sample.reflectionWeight * density;
    }
    const double miss = densityReflection - targetReflection;
    return error + 2.0 * miss * miss / std::max(targetReflection, .01);
}

// Deterministic downhill simplex, warm-started from the adjacent view row.
auto Fit(std::span<const Sample> samples, double mass, Shape start, bool pole) -> Shape {
    struct Candidate {
        Shape shape;
        double error;
    };
    const auto evaluate = [&](Shape shape) {
        return Candidate{shape, ShapeError(samples, mass, shape)};
    };
    std::array<Candidate, 5> simplex{};
    const std::array axes{1, 0, 2, 3};
    const int count = pole ? 2 : 5;
    simplex[0] = evaluate(start);
    for (int i = 1; i < count; ++i) {
        auto point = start;
        const auto axis = axes[i - 1];
        point[axis] += .22 * std::max(1.0, std::abs(point[axis]));
        simplex[i] = evaluate(point);
    }
    const auto sort = [&] {
        std::sort(simplex.begin(), simplex.begin() + count,
                  [](const Candidate& a, const Candidate& b) { return a.error < b.error; });
    };
    for (int iteration = 0; iteration < (pole ? 32 : 96); ++iteration) {
        sort();
        auto& worst = simplex[count - 1];
        if (worst.error - simplex[0].error < 1e-9)
            break;
        Shape center{};
        for (int i = 0; i < count - 1; ++i)
            for (int j = 0; j < 4; ++j)
                center[j] += simplex[i].shape[j] / (count - 1);
        const auto extrapolate = [&](double scale) {
            Shape point{};
            for (int j = 0; j < 4; ++j)
                point[j] = center[j] + scale * (center[j] - worst.shape[j]);
            return evaluate(point);
        };
        const auto reflected = extrapolate(1.0);
        if (reflected.error < simplex[0].error) {
            const auto expanded = extrapolate(2.0);
            worst = expanded.error < reflected.error ? expanded : reflected;
        } else if (reflected.error < simplex[count - 2].error) {
            worst = reflected;
        } else {
            const auto contracted = extrapolate(reflected.error < worst.error ? .5 : -.5);
            if (contracted.error < std::min(worst.error, reflected.error)) {
                worst = contracted;
            } else {
                for (int i = 1; i < count; ++i) {
                    auto point = simplex[i].shape;
                    for (int j = 0; j < 4; ++j)
                        point[j] = (point[j] + simplex[0].shape[j]) * .5;
                    simplex[i] = evaluate(point);
                }
            }
        }
    }
    sort();
    return simplex[0].shape;
}

void WriteTable(std::ostream& out, const char* name, std::span<const Shape> rows) {
    out << "constexpr std::uint16_t " << name << "[] = {\n" << std::hex << std::setfill('0');
    int index = 0;
    for (const auto& row : rows) {
        for (double v : row) {
            out << (index % 8 == 0 ? "    " : " ") << "0x" << std::setw(4)
                << duct::math::FloatToHalfBits(static_cast<float>(v)) << ',';
            if (++index % 8 == 0)
                out << '\n';
        }
    }
    out << "};\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fputs("usage: generate_ltc_lut <output.inc>\n", stderr);
        return 1;
    }
    std::vector<Shape> matrices(kSize * kSize), energies(kSize * kSize);
    for (int y = 0; y < kSize; ++y) {
        const bool pole = y == 0 || y == kSize - 1;
        const double theta =
            .5 * kPi *
            (y <= kHorizon ? double(y) / kHorizon : 1 + double(y - kHorizon) / (63 - kHorizon));
        const Direction view{pole ? 0.0 : std::sin(theta), 0, y == kHorizon ? 0 : std::cos(theta)};
        for (int x = 0; x < kSize; ++x) {
            const double roughness = kMinRoughness * std::pow(1 / kMinRoughness, x / 63.0);
            const auto fitSamples = SampleHemisphere(roughness, view, 512);
            const auto massSamples = SampleHemisphere(roughness, view, 8192);
            double fitMass = 0, t1 = 0, t2 = 0;
            for (const auto& sample : fitSamples)
                fitMass += sample.kernel * sample.weight;
            for (const auto& sample : massSamples) {
                t1 += sample.kernel * sample.weight;
                t2 += sample.kernel * sample.weight * sample.fresnel;
            }
            const auto i = y * kSize + x;
            energies[i] = {t1, std::min(t2, t1), 0, 0};
            const double nz = std::max(view.z, .05);
            Shape start{0, std::log2(2 * roughness * roughness), 0, 0};
            if (view.z < 0)
                start[1] = -.5;
            else if (!pole) {
                start[0] = 2 * std::log2(nz);
                start[2] = view.x / nz;
            }
            if (!pole && y > 0) {
                const auto previous = matrices[i - kSize];
                if (ShapeError(fitSamples, fitMass, previous) <
                    ShapeError(fitSamples, fitMass, start))
                    start = previous;
            }
            matrices[i] = Fit(fitSamples, fitMass, start, pole);
        }
    }
    std::ofstream out(argv[1], std::ios::binary);
    out << "// Generated by tools/generate_ltc_lut.cpp.\n";
    WriteTable(out, "kEnvironmentLtcMatrix", matrices);
    WriteTable(out, "kEnvironmentLtcEnergy", energies);
    out.close();
    return out ? 0 : 1;
}
