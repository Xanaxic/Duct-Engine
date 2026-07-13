#pragma once

#include "../error/result.h"
#include "constants.h"
#include "math_utils.h"
#include "vec3.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace duct::math {

// Catmull-Rom spline interpolation.
// t in [0,1] interpolates between p1 and p2.
// alpha: 0 = uniform (default), 0.5 = centripetal, 1 = chordal.
[[nodiscard]] inline float CatmullRom(float p0, float p1, float p2, float p3, float t,
                                      float alpha = 0.0F) {
    if (alpha <= 0.0F) {
        // Uniform parameterization (original fast path)
        float t2 = t * t;
        float t3 = t2 * t;
        return 0.5F *
               ((2.0F * p1) + (-p0 + p2) * t + (2.0F * p0 - 5.0F * p1 + 4.0F * p2 - p3) * t2 +
                (-p0 + 3.0F * p1 - 3.0F * p2 + p3) * t3);
    }

    float d01 = Pow(std::abs(p1 - p0), alpha);
    float d12 = Pow(std::abs(p2 - p1), alpha);
    float d23 = Pow(std::abs(p3 - p2), alpha);

    if (d01 < kEpsilon)
        d01 = kEpsilon;
    if (d12 < kEpsilon)
        d12 = kEpsilon;
    if (d23 < kEpsilon)
        d23 = kEpsilon;

    float denom01 = d01 + d12;
    float denom12 = d12 + d23;
    if (denom01 < kEpsilon)
        denom01 = kEpsilon;
    if (denom12 < kEpsilon)
        denom12 = kEpsilon;

    float m1 = ((p2 - p1) * d01 + (p1 - p0) * d12) / denom01;
    float m2 = ((p3 - p2) * d12 + (p2 - p1) * d23) / denom12;

    // Hermite basis with tangent weights (m1, m2 are chord-scaled)
    float t2 = t * t;
    float t3 = t2 * t;
    return (2.0F * t3 - 3.0F * t2 + 1.0F) * p1 + (t3 - 2.0F * t2 + t) * m1 +
           (-2.0F * t3 + 3.0F * t2) * p2 + (t3 - t2) * m2;
}

[[nodiscard]] inline float3 CatmullRom(float3 p0, float3 p1, float3 p2, float3 p3, float t,
                                       float alpha = 0.0F) {
    if (alpha <= 0.0F) {
        return {
            CatmullRom(p0.x, p1.x, p2.x, p3.x, t, 0.0F),
            CatmullRom(p0.y, p1.y, p2.y, p3.y, t, 0.0F),
            CatmullRom(p0.z, p1.z, p2.z, p3.z, t, 0.0F),
        };
    }

    float d01 = Pow(Distance(p0, p1), alpha);
    float d12 = Pow(Distance(p1, p2), alpha);
    float d23 = Pow(Distance(p2, p3), alpha);

    if (d01 < kEpsilon)
        d01 = kEpsilon;
    if (d12 < kEpsilon)
        d12 = kEpsilon;
    if (d23 < kEpsilon)
        d23 = kEpsilon;

    float denom01 = d01 + d12;
    float denom12 = d12 + d23;
    if (denom01 < kEpsilon)
        denom01 = kEpsilon;
    if (denom12 < kEpsilon)
        denom12 = kEpsilon;

    float3 m1 = ((p2 - p1) * d01 + (p1 - p0) * d12) / denom01;
    float3 m2 = ((p3 - p2) * d12 + (p2 - p1) * d23) / denom12;

    float t2 = t * t;
    float t3 = t2 * t;
    return (2.0F * t3 - 3.0F * t2 + 1.0F) * p1 + (t3 - 2.0F * t2 + t) * m1 +
           (-2.0F * t3 + 3.0F * t2) * p2 + (t3 - t2) * m2;
}

// Cubic Bezier: p0=start, p1=control1, p2=control2, p3=end, t in [0,1]
[[nodiscard]] constexpr float CubicBezier(float p0, float p1, float p2, float p3, float t) {
    float u = 1.0F - t;
    float u2 = u * u;
    float u3 = u2 * u;
    float t2 = t * t;
    float t3 = t2 * t;
    return u3 * p0 + 3.0F * u2 * t * p1 + 3.0F * u * t2 * p2 + t3 * p3;
}

[[nodiscard]] constexpr float3 CubicBezier(float3 p0, float3 p1, float3 p2, float3 p3, float t) {
    return {
        CubicBezier(p0.x, p1.x, p2.x, p3.x, t),
        CubicBezier(p0.y, p1.y, p2.y, p3.y, t),
        CubicBezier(p0.z, p1.z, p2.z, p3.z, t),
    };
}

// Cubic Bezier derivative (velocity along curve)
[[nodiscard]] constexpr float CubicBezierDerivative(float p0, float p1, float p2, float p3,
                                                    float t) {
    float u = 1.0F - t;
    return 3.0F * u * u * (p1 - p0) + 6.0F * u * t * (p2 - p1) + 3.0F * t * t * (p3 - p2);
}

// Hermite spline: p0=start, m0=tangent at start, p1=end, m1=tangent at end, t in [0,1]
[[nodiscard]] constexpr float Hermite(float p0, float m0, float p1, float m1, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return (2.0F * t3 - 3.0F * t2 + 1.0F) * p0 + (t3 - 2.0F * t2 + t) * m0 +
           (-2.0F * t3 + 3.0F * t2) * p1 + (t3 - t2) * m1;
}

[[nodiscard]] constexpr float3 Hermite(float3 p0, float3 m0, float3 p1, float3 m1, float t) {
    return {
        Hermite(p0.x, m0.x, p1.x, m1.x, t),
        Hermite(p0.y, m0.y, p1.y, m1.y, t),
        Hermite(p0.z, m0.z, p1.z, m1.z, t),
    };
}

// --- Spline Types ---

// Result of evaluating a spline at parameter t.
struct CurveSample {
    float3 position{};
    float3 tangent{};
};

// A single cubic Bezier segment: start, two control points, end.
struct CubicBezierSegment {
    float3 p0{};
    float3 p1{};
    float3 p2{};
    float3 p3{};

    [[nodiscard]] float3 Evaluate(float t) const { return CubicBezier(p0, p1, p2, p3, t); }

    [[nodiscard]] float3 Derivative(float t) const {
        return {
            CubicBezierDerivative(p0.x, p1.x, p2.x, p3.x, t),
            CubicBezierDerivative(p0.y, p1.y, p2.y, p3.y, t),
            CubicBezierDerivative(p0.z, p1.z, p2.z, p3.z, t),
        };
    }

    [[nodiscard]] CurveSample Sample(float t) const {
        return {Evaluate(t), Normalize(Derivative(t))};
    }

    // Approximate arc length using `samples` uniform subdivisions.
    [[nodiscard]] Result<float> TryApproximateLength(int samples = 32) const {
        if (samples <= 0) {
            return Result<float>::Err(ErrorCode::InvalidData,
                                      "Bezier arc length samples must be positive",
                                      duct::ErrorSubsystem::Core);
        }

        float length = 0.0F;
        float3 prev = p0;
        float invStep = 1.0F / static_cast<float>(samples);
        for (int i = 1; i <= samples; ++i) {
            float3 current = Evaluate(static_cast<float>(i) * invStep);
            length += Distance(prev, current);
            prev = current;
        }
        return Result<float>::Ok(length);
    }

    [[nodiscard]] float ApproximateLength(int samples = 32) const {
        return TryApproximateLength(samples).Unwrap();
    }
};

// A single Hermite spline segment: start/end points and tangents.
struct HermiteSegment {
    float3 p0{};
    float3 m0{};
    float3 p1{};
    float3 m1{};

    [[nodiscard]] float3 Evaluate(float t) const { return Hermite(p0, m0, p1, m1, t); }

    [[nodiscard]] float3 Derivative(float t) const {
        float t2 = t * t;
        return (6.0F * t2 - 6.0F * t) * p0 + (3.0F * t2 - 4.0F * t + 1.0F) * m0 +
               (-6.0F * t2 + 6.0F * t) * p1 + (3.0F * t2 - 2.0F * t) * m1;
    }

    [[nodiscard]] CurveSample Sample(float t) const {
        return {Evaluate(t), Normalize(Derivative(t))};
    }

    [[nodiscard]] Result<float> TryApproximateLength(int samples = 32) const {
        if (samples <= 0) {
            return Result<float>::Err(ErrorCode::InvalidData,
                                      "Hermite arc length samples must be positive",
                                      duct::ErrorSubsystem::Core);
        }

        float length = 0.0F;
        float3 prev = p0;
        float invStep = 1.0F / static_cast<float>(samples);
        for (int i = 1; i <= samples; ++i) {
            float3 current = Evaluate(static_cast<float>(i) * invStep);
            length += Distance(prev, current);
            prev = current;
        }
        return Result<float>::Ok(length);
    }

    [[nodiscard]] float ApproximateLength(int samples = 32) const {
        return TryApproximateLength(samples).Unwrap();
    }
};

// A multi-segment Catmull-Rom spline defined by control points.
struct CatmullRomSpline {
    std::vector<float3> controlPoints;
    float alpha = 0.5F;

    [[nodiscard]] int SegmentCount() const {
        return std::max(0, static_cast<int>(controlPoints.size()) - 3);
    }

    // Evaluate at uniform parameter t in [0, 1] across the entire spline.
    [[nodiscard]] float3 Evaluate(float t) const {
        if (SegmentCount() <= 0)
            return controlPoints.empty() ? float3{} : controlPoints[0];
        float segmentT = t * static_cast<float>(SegmentCount());
        int segment = static_cast<int>(segmentT);
        if (segment >= SegmentCount())
            segment = SegmentCount() - 1;
        float localT = segmentT - static_cast<float>(segment);
        return CatmullRom(controlPoints[segment], controlPoints[segment + 1],
                          controlPoints[segment + 2], controlPoints[segment + 3], localT, alpha);
    }

    // Sample by distance along the spline (approximate). Negative distances clamp to the start.
    [[nodiscard]] Result<CurveSample> TrySampleByDistance(float distance,
                                                          int totalSamples = 128) const {
        if (SegmentCount() <= 0) {
            return Result<CurveSample>::Err(ErrorCode::InvalidData,
                                            "CatmullRomSpline requires at least four points",
                                            duct::ErrorSubsystem::Core);
        }
        if (totalSamples <= 0) {
            return Result<CurveSample>::Err(ErrorCode::InvalidData,
                                            "CatmullRomSpline samples must be positive",
                                            duct::ErrorSubsystem::Core);
        }

        if (distance <= 0.0F) {
            float dt = 1.0F / static_cast<float>(totalSamples);
            return Result<CurveSample>::Ok(
                CurveSample{controlPoints[1], Normalize(Evaluate(dt) - controlPoints[1])});
        }

        float remaining = distance;
        float3 prev = controlPoints[1];
        float dt = 1.0F / static_cast<float>(totalSamples);
        for (int i = 1; i <= totalSamples; ++i) {
            float t = static_cast<float>(i) * dt;
            float3 current = Evaluate(t);
            float seg = Distance(prev, current);
            if (remaining <= seg) {
                float localT = seg > kEpsilon ? (seg - remaining) / seg : 0.0F;
                float3 pos = prev + (current - prev) * (1.0F - localT);
                return Result<CurveSample>::Ok(CurveSample{pos, Normalize(current - prev)});
            }
            remaining -= seg;
            prev = current;
        }
        return Result<CurveSample>::Ok(
            CurveSample{controlPoints[controlPoints.size() - 2],
                        Normalize(Evaluate(1.0F) - Evaluate(1.0F - dt))});
    }

    [[nodiscard]] CurveSample SampleByDistance(float distance, int totalSamples = 128) const {
        return TrySampleByDistance(distance, totalSamples).Unwrap();
    }

    [[nodiscard]] Result<float> TryApproximateLength(int samplesPerSegment = 32) const {
        if (samplesPerSegment <= 0) {
            return Result<float>::Err(ErrorCode::InvalidData,
                                      "CatmullRomSpline samples must be positive",
                                      duct::ErrorSubsystem::Core);
        }

        float total = 0.0F;
        for (int seg = 0; seg < SegmentCount(); ++seg) {
            float dt = 1.0F / static_cast<float>(samplesPerSegment);
            float3 prev = controlPoints[seg + 1];
            for (int i = 1; i <= samplesPerSegment; ++i) {
                float t = static_cast<float>(i) * dt;
                float3 current =
                    CatmullRom(controlPoints[seg], controlPoints[seg + 1], controlPoints[seg + 2],
                               controlPoints[seg + 3], t, alpha);
                total += Distance(prev, current);
                prev = current;
            }
        }
        return Result<float>::Ok(total);
    }

    [[nodiscard]] float ApproximateLength(int samplesPerSegment = 32) const {
        return TryApproximateLength(samplesPerSegment).Unwrap();
    }

    // Build a precomputed arc-length table for fast distance-to-parameter lookup.
    // Returns `tableSize + 1` entries: uniform parameter sample -> cumulative length.
    [[nodiscard]] Result<std::vector<float>> TryBuildArcLengthTable(int tableSize = 256) const {
        if (SegmentCount() <= 0) {
            return Result<std::vector<float>>::Err(ErrorCode::InvalidData,
                                                   "CatmullRomSpline requires at least four points",
                                                   duct::ErrorSubsystem::Core);
        }
        if (tableSize <= 0) {
            return Result<std::vector<float>>::Err(ErrorCode::InvalidData,
                                                   "CatmullRomSpline table size must be positive",
                                                   duct::ErrorSubsystem::Core);
        }

        std::vector<float> table;
        table.reserve(tableSize + 1);
        table.push_back(0.0F);
        float3 prev = controlPoints[1];
        float total = 0.0F;
        float dt = 1.0F / static_cast<float>(tableSize);
        for (int i = 1; i <= tableSize; ++i) {
            float3 current = Evaluate(static_cast<float>(i) * dt);
            total += Distance(prev, current);
            table.push_back(total);
            prev = current;
        }
        return Result<std::vector<float>>::Ok(std::move(table));
    }

    [[nodiscard]] std::vector<float> BuildArcLengthTable(int tableSize = 256) const {
        return TryBuildArcLengthTable(tableSize).Unwrap();
    }

    // Sample the spline by distance using a precomputed arc-length table.
    [[nodiscard]] Result<CurveSample>
    TrySampleByDistanceTable(float distance, const std::vector<float>& arcLengthTable) const {
        if (SegmentCount() <= 0) {
            return Result<CurveSample>::Err(ErrorCode::InvalidData,
                                            "CatmullRomSpline requires at least four points",
                                            duct::ErrorSubsystem::Core);
        }
        if (!std::isfinite(distance)) {
            return Result<CurveSample>::Err(ErrorCode::InvalidData,
                                            "CatmullRomSpline distance must be finite",
                                            duct::ErrorSubsystem::Core);
        }
        if (arcLengthTable.size() < 2) {
            return Result<CurveSample>::Err(ErrorCode::InvalidData,
                                            "CatmullRomSpline arc-length table is too small",
                                            duct::ErrorSubsystem::Core);
        }

        float previousLength = arcLengthTable.front();
        if (!std::isfinite(previousLength) || previousLength < 0.0F || previousLength > kEpsilon) {
            return Result<CurveSample>::Err(ErrorCode::InvalidData,
                                            "CatmullRomSpline arc-length table is invalid",
                                            duct::ErrorSubsystem::Core);
        }
        for (size_t index = 1; index < arcLengthTable.size(); ++index) {
            const float currentLength = arcLengthTable[index];
            if (!std::isfinite(currentLength) || currentLength < previousLength) {
                return Result<CurveSample>::Err(
                    ErrorCode::InvalidData, "CatmullRomSpline arc-length table must be monotonic",
                    duct::ErrorSubsystem::Core);
            }
            previousLength = currentLength;
        }

        float totalLength = arcLengthTable.back();
        if (totalLength <= kEpsilon) {
            return Result<CurveSample>::Err(ErrorCode::InvalidData,
                                            "CatmullRomSpline arc-length table length is zero",
                                            duct::ErrorSubsystem::Core);
        }

        const float tableStep = 1.0F / static_cast<float>(arcLengthTable.size() - 1);
        if (distance <= 0.0F) {
            return Result<CurveSample>::Ok(
                CurveSample{controlPoints[1], Normalize(Evaluate(tableStep) - controlPoints[1])});
        }
        if (distance >= totalLength) {
            float3 end = controlPoints[controlPoints.size() - 2];
            return Result<CurveSample>::Ok(
                CurveSample{end, Normalize(end - Evaluate(1.0F - tableStep))});
        }
        // Binary search for the segment containing `distance`
        auto it = std::lower_bound(arcLengthTable.begin(), arcLengthTable.end(), distance);
        size_t idx = static_cast<size_t>(it - arcLengthTable.begin());
        if (idx >= arcLengthTable.size())
            idx = arcLengthTable.size() - 1;
        if (idx == 0)
            idx = 1;
        float lenBefore = arcLengthTable[idx - 1];
        float lenAfter = arcLengthTable[idx];
        float segLen = lenAfter - lenBefore;
        float localT = segLen > kEpsilon ? (distance - lenBefore) / segLen : 0.0F;
        float tableSize = static_cast<float>(arcLengthTable.size() - 1);
        float globalT = (static_cast<float>(idx - 1) + localT) / tableSize;
        return Result<CurveSample>::Ok(
            CurveSample{Evaluate(globalT), Normalize(Evaluate(std::min(globalT + 0.001F, 1.0F)) -
                                                     Evaluate(std::max(globalT - 0.001F, 0.0F)))});
    }

    [[nodiscard]] CurveSample
    SampleByDistanceTable(float distance, const std::vector<float>& arcLengthTable) const {
        return TrySampleByDistanceTable(distance, arcLengthTable).Unwrap();
    }
};

} // namespace duct::math
