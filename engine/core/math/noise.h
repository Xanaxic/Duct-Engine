#pragma once

#include "../error/result.h"
#include "constants.h"
#include "math_utils.h"
#include "vec2.h"

#include <cmath>
#include <cstdint>

namespace duct::math {

namespace detail {

[[nodiscard]] inline int FastFloor(float value) {
    const int truncated = static_cast<int>(value);
    return value < static_cast<float>(truncated) ? truncated - 1 : truncated;
}

[[nodiscard]] inline uint32_t Hash32(uint32_t value) {
    value ^= value >> 16U;
    value *= 0x7FEB352DU;
    value ^= value >> 15U;
    value *= 0x846CA68BU;
    value ^= value >> 16U;
    return value;
}

[[nodiscard]] inline uint32_t HashCoords(int x, int y, uint32_t seed) {
    uint32_t value = seed;
    value ^= static_cast<uint32_t>(x) * 0x9E3779B9U;
    value = Hash32(value);
    value ^= static_cast<uint32_t>(y) * 0x85EBCA6BU;
    return Hash32(value);
}

[[nodiscard]] inline float2 CellFeatureOffset(int x, int y, uint32_t seed) {
    constexpr float kInvUint = 1.0F / 4294967296.0F;
    const uint32_t hx = HashCoords(x, y, seed);
    const uint32_t hy = HashCoords(x, y, seed ^ 0x68BC21EBU);
    return {static_cast<float>(hx) * kInvUint, static_cast<float>(hy) * kInvUint};
}

[[nodiscard]] inline float GradSimplex2D(int hash, float x, float y) {
    switch (hash & 7) {
    case 0:
        return x + y;
    case 1:
        return -x + y;
    case 2:
        return x - y;
    case 3:
        return -x - y;
    case 4:
        return x;
    case 5:
        return -x;
    case 6:
        return y;
    default:
        return -y;
    }
}

[[nodiscard]] inline float GradSimplex3D(int hash, float x, float y, float z) {
    switch (hash % 12) {
    case 0:
        return x + y;
    case 1:
        return -x + y;
    case 2:
        return x - y;
    case 3:
        return -x - y;
    case 4:
        return x + z;
    case 5:
        return -x + z;
    case 6:
        return x - z;
    case 7:
        return -x - z;
    case 8:
        return y + z;
    case 9:
        return -y + z;
    case 10:
        return y - z;
    default:
        return -y - z;
    }
}

// Permutation table for Perlin noise (Ken Perlin's reference table)
inline constexpr uint8_t kPerm[512] = {
    151,
    160,
    137,
    91,
    90,
    15,
    131,
    13,
    201,
    95,
    96,
    53,
    194,
    233,
    7,
    225,
    140,
    36,
    103,
    30,
    69,
    142,
    8,
    99,
    37,
    240,
    21,
    10,
    23,
    190,
    6,
    148,
    247,
    120,
    234,
    75,
    0,
    26,
    197,
    62,
    94,
    252,
    219,
    203,
    117,
    35,
    11,
    32,
    57,
    177,
    33,
    88,
    237,
    149,
    56,
    87,
    174,
    20,
    125,
    136,
    171,
    168,
    68,
    175,
    74,
    165,
    71,
    134,
    139,
    48,
    27,
    166,
    77,
    146,
    158,
    231,
    83,
    111,
    229,
    122,
    60,
    211,
    133,
    230,
    220,
    105,
    92,
    41,
    55,
    46,
    245,
    40,
    244,
    102,
    143,
    54,
    65,
    25,
    63,
    161,
    1,
    216,
    80,
    73,
    209,
    76,
    132,
    187,
    208,
    89,
    18,
    169,
    200,
    196,
    135,
    130,
    116,
    188,
    159,
    86,
    164,
    100,
    109,
    198,
    173,
    186,
    3,
    64,
    52,
    217,
    226,
    250,
    124,
    123,
    5,
    202,
    38,
    147,
    118,
    126,
    255,
    82,
    85,
    212,
    207,
    206,
    59,
    227,
    47,
    16,
    58,
    17,
    182,
    189,
    28,
    42,
    223,
    183,
    170,
    213,
    119,
    248,
    152,
    2,
    44,
    154,
    163,
    70,
    221,
    153,
    101,
    155,
    167,
    43,
    172,
    9,
    129,
    22,
    39,
    253,
    19,
    98,
    108,
    110,
    79,
    113,
    224,
    232,
    178,
    185,
    112,
    104,
    218,
    246,
    97,
    228,
    251,
    34,
    242,
    193,
    238,
    210,
    144,
    12,
    191,
    179,
    162,
    241,
    81,
    51,
    145,
    235,
    249,
    14,
    239,
    107,
    49,
    192,
    214,
    31,
    181,
    199,
    106,
    157,
    184,
    84,
    204,
    176,
    115,
    121,
    50,
    45,
    127,
    4,
    150,
    254,
    138,
    236,
    205,
    93,
    222,
    114,
    67,
    29,
    24,
    72,
    243,
    141,
    128,
    195,
    78,
    66,
    215,
    61,
    156,
    180,
    // Repeat
    151,
    160,
    137,
    91,
    90,
    15,
    131,
    13,
    201,
    95,
    96,
    53,
    194,
    233,
    7,
    225,
    140,
    36,
    103,
    30,
    69,
    142,
    8,
    99,
    37,
    240,
    21,
    10,
    23,
    190,
    6,
    148,
    247,
    120,
    234,
    75,
    0,
    26,
    197,
    62,
    94,
    252,
    219,
    203,
    117,
    35,
    11,
    32,
    57,
    177,
    33,
    88,
    237,
    149,
    56,
    87,
    174,
    20,
    125,
    136,
    171,
    168,
    68,
    175,
    74,
    165,
    71,
    134,
    139,
    48,
    27,
    166,
    77,
    146,
    158,
    231,
    83,
    111,
    229,
    122,
    60,
    211,
    133,
    230,
    220,
    105,
    92,
    41,
    55,
    46,
    245,
    40,
    244,
    102,
    143,
    54,
    65,
    25,
    63,
    161,
    1,
    216,
    80,
    73,
    209,
    76,
    132,
    187,
    208,
    89,
    18,
    169,
    200,
    196,
    135,
    130,
    116,
    188,
    159,
    86,
    164,
    100,
    109,
    198,
    173,
    186,
    3,
    64,
    52,
    217,
    226,
    250,
    124,
    123,
    5,
    202,
    38,
    147,
    118,
    126,
    255,
    82,
    85,
    212,
    207,
    206,
    59,
    227,
    47,
    16,
    58,
    17,
    182,
    189,
    28,
    42,
    223,
    183,
    170,
    213,
    119,
    248,
    152,
    2,
    44,
    154,
    163,
    70,
    221,
    153,
    101,
    155,
    167,
    43,
    172,
    9,
    129,
    22,
    39,
    253,
    19,
    98,
    108,
    110,
    79,
    113,
    224,
    232,
    178,
    185,
    112,
    104,
    218,
    246,
    97,
    228,
    251,
    34,
    242,
    193,
    238,
    210,
    144,
    12,
    191,
    179,
    162,
    241,
    81,
    51,
    145,
    235,
    249,
    14,
    239,
    107,
    49,
    192,
    214,
    31,
    181,
    199,
    106,
    157,
    184,
    84,
    204,
    176,
    115,
    121,
    50,
    45,
    127,
    4,
    150,
    254,
    138,
    236,
    205,
    93,
    222,
    114,
    67,
    29,
    24,
    72,
    243,
    141,
    128,
    195,
    78,
    66,
    215,
    61,
    156,
    180,
};

// Fade function: 6t^5 - 15t^4 + 10t^3
[[nodiscard]] inline float Fade(float t) {
    return t * t * t * (t * (t * 6.0F - 15.0F) + 10.0F);
}

// Gradient function for Perlin noise
[[nodiscard]] inline float Grad(int hash, float x, float y, float z) {
    int h = hash & 15;
    float u = h < 8 ? x : y;
    float v = h < 4 ? y : (h == 12 || h == 14 ? x : z);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

[[nodiscard]] inline float Grad2D(int hash, float x, float y) {
    int h = hash & 3;
    float u = h < 2 ? x : y;
    float v = h < 2 ? y : x;
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

} // namespace detail

[[nodiscard]] inline float SimplexNoise2D(float x, float y, uint32_t seed = 0) {
    constexpr float kF2 = 0.3660254037844386F;
    constexpr float kG2 = 0.21132486540518713F;

    const float skew = (x + y) * kF2;
    const int i = detail::FastFloor(x + skew);
    const int j = detail::FastFloor(y + skew);

    const float unskew = static_cast<float>(i + j) * kG2;
    const float cellX = static_cast<float>(i) - unskew;
    const float cellY = static_cast<float>(j) - unskew;
    const float x0 = x - cellX;
    const float y0 = y - cellY;

    const int i1 = x0 > y0 ? 1 : 0;
    const int j1 = x0 > y0 ? 0 : 1;

    const float x1 = x0 - static_cast<float>(i1) + kG2;
    const float y1 = y0 - static_cast<float>(j1) + kG2;
    const float x2 = x0 - 1.0F + 2.0F * kG2;
    const float y2 = y0 - 1.0F + 2.0F * kG2;

    const int ii = (i + static_cast<int>(seed)) & 255;
    const int jj = (j + static_cast<int>(seed)) & 255;

    float n0 = 0.0F;
    float t0 = 0.5F - x0 * x0 - y0 * y0;
    if (t0 > 0.0F) {
        t0 *= t0;
        n0 = t0 * t0 * detail::GradSimplex2D(detail::kPerm[(ii + detail::kPerm[jj]) & 255], x0, y0);
    }

    float n1 = 0.0F;
    float t1 = 0.5F - x1 * x1 - y1 * y1;
    if (t1 > 0.0F) {
        t1 *= t1;
        n1 = t1 * t1 *
             detail::GradSimplex2D(detail::kPerm[(ii + i1 + detail::kPerm[(jj + j1) & 255]) & 255],
                                   x1, y1);
    }

    float n2 = 0.0F;
    float t2 = 0.5F - x2 * x2 - y2 * y2;
    if (t2 > 0.0F) {
        t2 *= t2;
        n2 = t2 * t2 *
             detail::GradSimplex2D(detail::kPerm[(ii + 1 + detail::kPerm[(jj + 1) & 255]) & 255],
                                   x2, y2);
    }

    return Clamp(70.0F * (n0 + n1 + n2), -1.0F, 1.0F);
}

[[nodiscard]] inline float SimplexNoise3D(float x, float y, float z, uint32_t seed = 0) {
    constexpr float kF3 = 1.0F / 3.0F;
    constexpr float kG3 = 1.0F / 6.0F;

    const float skew = (x + y + z) * kF3;
    const int i = detail::FastFloor(x + skew);
    const int j = detail::FastFloor(y + skew);
    const int k = detail::FastFloor(z + skew);

    const float unskew = static_cast<float>(i + j + k) * kG3;
    const float x0 = x - (static_cast<float>(i) - unskew);
    const float y0 = y - (static_cast<float>(j) - unskew);
    const float z0 = z - (static_cast<float>(k) - unskew);

    int i1 = 0;
    int j1 = 0;
    int k1 = 0;
    int i2 = 0;
    int j2 = 0;
    int k2 = 0;

    if (x0 >= y0) {
        if (y0 >= z0) {
            i1 = 1;
            i2 = 1;
            j2 = 1;
        } else if (x0 >= z0) {
            i1 = 1;
            i2 = 1;
            k2 = 1;
        } else {
            k1 = 1;
            i2 = 1;
            k2 = 1;
        }
    } else {
        if (y0 < z0) {
            k1 = 1;
            j2 = 1;
            k2 = 1;
        } else if (x0 < z0) {
            j1 = 1;
            j2 = 1;
            k2 = 1;
        } else {
            j1 = 1;
            i2 = 1;
            j2 = 1;
        }
    }

    const float x1 = x0 - static_cast<float>(i1) + kG3;
    const float y1 = y0 - static_cast<float>(j1) + kG3;
    const float z1 = z0 - static_cast<float>(k1) + kG3;
    const float x2 = x0 - static_cast<float>(i2) + 2.0F * kG3;
    const float y2 = y0 - static_cast<float>(j2) + 2.0F * kG3;
    const float z2 = z0 - static_cast<float>(k2) + 2.0F * kG3;
    const float x3 = x0 - 1.0F + 3.0F * kG3;
    const float y3 = y0 - 1.0F + 3.0F * kG3;
    const float z3 = z0 - 1.0F + 3.0F * kG3;

    const int ii = (i + static_cast<int>(seed)) & 255;
    const int jj = (j + static_cast<int>(seed)) & 255;
    const int kk = (k + static_cast<int>(seed)) & 255;

    auto contribution = [&](float t, float sampleX, float sampleY, float sampleZ, int offsetI,
                            int offsetJ, int offsetK) {
        if (t <= 0.0F) {
            return 0.0F;
        }
        t *= t;
        const int hash =
            detail::kPerm[(ii + offsetI +
                           detail::kPerm[(jj + offsetJ + detail::kPerm[(kk + offsetK) & 255]) &
                                         255]) &
                          255];
        return t * t * detail::GradSimplex3D(hash, sampleX, sampleY, sampleZ);
    };

    const float n0 = contribution(0.6F - x0 * x0 - y0 * y0 - z0 * z0, x0, y0, z0, 0, 0, 0);
    const float n1 = contribution(0.6F - x1 * x1 - y1 * y1 - z1 * z1, x1, y1, z1, i1, j1, k1);
    const float n2 = contribution(0.6F - x2 * x2 - y2 * y2 - z2 * z2, x2, y2, z2, i2, j2, k2);
    const float n3 = contribution(0.6F - x3 * x3 - y3 * y3 - z3 * z3, x3, y3, z3, 1, 1, 1);

    return Clamp(32.0F * (n0 + n1 + n2 + n3), -1.0F, 1.0F);
}

[[nodiscard]] inline float2 WorleyNoise2DDistance(float x, float y, uint32_t seed = 0) {
    const int baseX = detail::FastFloor(x);
    const int baseY = detail::FastFloor(y);

    float nearest = 1.0e9F;
    float secondNearest = 1.0e9F;

    for (int offsetY = -1; offsetY <= 1; ++offsetY) {
        for (int offsetX = -1; offsetX <= 1; ++offsetX) {
            const int cellX = baseX + offsetX;
            const int cellY = baseY + offsetY;
            const float2 feature = float2{static_cast<float>(cellX), static_cast<float>(cellY)} +
                                   detail::CellFeatureOffset(cellX, cellY, seed);
            const float distance = Distance(feature, float2{x, y});

            if (distance < nearest) {
                secondNearest = nearest;
                nearest = distance;
            } else if (distance < secondNearest) {
                secondNearest = distance;
            }
        }
    }

    return {nearest, secondNearest};
}

[[nodiscard]] inline float WorleyNoise2D(float x, float y, uint32_t seed = 0) {
    const float nearest = WorleyNoise2DDistance(x, y, seed).x;
    return Clamp(1.0F - nearest, 0.0F, 1.0F);
}

// Perlin Noise 2D
[[nodiscard]] inline float PerlinNoise2D(float x, float y, uint32_t seed = 0) {
    int X = static_cast<int>(Floor(x)) & 255;
    int Y = static_cast<int>(Floor(y)) & 255;
    x -= Floor(x);
    y -= Floor(y);
    float u = detail::Fade(x);
    float v = detail::Fade(y);

    int a = detail::kPerm[(X + seed) & 255] + Y;
    int b = detail::kPerm[((X + 1) + seed) & 255] + Y;

    return Lerp(v,
                Lerp(u, detail::Grad2D(detail::kPerm[a & 255], x, y),
                     detail::Grad2D(detail::kPerm[b & 255], x - 1, y)),
                Lerp(u, detail::Grad2D(detail::kPerm[(a + 1) & 255], x, y - 1),
                     detail::Grad2D(detail::kPerm[(b + 1) & 255], x - 1, y - 1)));
}

// Perlin Noise 3D
[[nodiscard]] inline float PerlinNoise3D(float x, float y, float z, uint32_t seed = 0) {
    int X = static_cast<int>(Floor(x)) & 255;
    int Y = static_cast<int>(Floor(y)) & 255;
    int Z = static_cast<int>(Floor(z)) & 255;
    x -= Floor(x);
    y -= Floor(y);
    z -= Floor(z);
    float u = detail::Fade(x);
    float v = detail::Fade(y);
    float w = detail::Fade(z);

    int a = detail::kPerm[(X + seed) & 255] + Y;
    int aa = detail::kPerm[a & 255] + Z;
    int ab = detail::kPerm[(a + 1) & 255] + Z;
    int b = detail::kPerm[((X + 1) + seed) & 255] + Y;
    int ba = detail::kPerm[b & 255] + Z;
    int bb = detail::kPerm[(b + 1) & 255] + Z;

    return Lerp(w,
                Lerp(v,
                     Lerp(u, detail::Grad(detail::kPerm[aa & 255], x, y, z),
                          detail::Grad(detail::kPerm[ba & 255], x - 1, y, z)),
                     Lerp(u, detail::Grad(detail::kPerm[ab & 255], x, y - 1, z),
                          detail::Grad(detail::kPerm[bb & 255], x - 1, y - 1, z))),
                Lerp(v,
                     Lerp(u, detail::Grad(detail::kPerm[(aa + 1) & 255], x, y, z - 1),
                          detail::Grad(detail::kPerm[(ba + 1) & 255], x - 1, y, z - 1)),
                     Lerp(u, detail::Grad(detail::kPerm[(ab + 1) & 255], x, y - 1, z - 1),
                          detail::Grad(detail::kPerm[(bb + 1) & 255], x - 1, y - 1, z - 1))));
}

// Fractal Brownian Motion 2D
[[nodiscard]] inline Result<float> TryFBM2D(float x, float y, int octaves = 6,
                                            float lacunarity = 2.0F, float gain = 0.5F,
                                            uint32_t seed = 0) {
    if (octaves <= 0) {
        return Result<float>::Err(ErrorCode::InvalidData, "FBM2D octaves must be positive",
                                  duct::ErrorSubsystem::Core);
    }
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(lacunarity) ||
        !std::isfinite(gain)) {
        return Result<float>::Err(ErrorCode::InvalidData, "FBM2D inputs must be finite",
                                  duct::ErrorSubsystem::Core);
    }

    float value = 0.0F;
    float amplitude = 1.0F;
    float frequency = 1.0F;
    float maxValue = 0.0F;

    for (int i = 0; i < octaves; ++i) {
        value += amplitude * PerlinNoise2D(x * frequency, y * frequency, seed + i);
        maxValue += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }

    if (std::abs(maxValue) <= kEpsilon) {
        return Result<float>::Err(ErrorCode::InvalidData, "FBM2D amplitude sum must be non-zero",
                                  duct::ErrorSubsystem::Core);
    }
    return Result<float>::Ok(value / maxValue);
}

[[nodiscard]] inline float FBM2D(float x, float y, int octaves = 6, float lacunarity = 2.0F,
                                 float gain = 0.5F, uint32_t seed = 0) {
    return TryFBM2D(x, y, octaves, lacunarity, gain, seed).Unwrap();
}

// Fractal Brownian Motion 3D
[[nodiscard]] inline Result<float> TryFBM3D(float x, float y, float z, int octaves = 6,
                                            float lacunarity = 2.0F, float gain = 0.5F,
                                            uint32_t seed = 0) {
    if (octaves <= 0) {
        return Result<float>::Err(ErrorCode::InvalidData, "FBM3D octaves must be positive",
                                  duct::ErrorSubsystem::Core);
    }
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(lacunarity) ||
        !std::isfinite(gain)) {
        return Result<float>::Err(ErrorCode::InvalidData, "FBM3D inputs must be finite",
                                  duct::ErrorSubsystem::Core);
    }

    float value = 0.0F;
    float amplitude = 1.0F;
    float frequency = 1.0F;
    float maxValue = 0.0F;

    for (int i = 0; i < octaves; ++i) {
        value += amplitude * PerlinNoise3D(x * frequency, y * frequency, z * frequency, seed + i);
        maxValue += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }

    if (std::abs(maxValue) <= kEpsilon) {
        return Result<float>::Err(ErrorCode::InvalidData, "FBM3D amplitude sum must be non-zero",
                                  duct::ErrorSubsystem::Core);
    }
    return Result<float>::Ok(value / maxValue);
}

[[nodiscard]] inline float FBM3D(float x, float y, float z, int octaves = 6,
                                 float lacunarity = 2.0F, float gain = 0.5F, uint32_t seed = 0) {
    return TryFBM3D(x, y, z, octaves, lacunarity, gain, seed).Unwrap();
}

// Configuration for layered noise functions.
struct NoiseSettings {
    uint32_t seed = 0;
    float frequency = 1.0F;
    float amplitude = 1.0F;
    int octaves = 6;
    float lacunarity = 2.0F;
    float gain = 0.5F;
};

// Convenience FBM overload that reads parameters from NoiseSettings.
[[nodiscard]] inline Result<float> TryFBM2D(const NoiseSettings& settings, float x, float y) {
    if (!std::isfinite(settings.frequency) || settings.frequency <= 0.0F ||
        !std::isfinite(settings.amplitude)) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "NoiseSettings frequency/amplitude must be finite",
                                  duct::ErrorSubsystem::Core);
    }
    auto result = TryFBM2D(x * settings.frequency, y * settings.frequency, settings.octaves,
                           settings.lacunarity, settings.gain, settings.seed);
    if (result.IsErr()) {
        return result;
    }
    return Result<float>::Ok(result.Unwrap() * settings.amplitude);
}

[[nodiscard]] inline float FBM2D(const NoiseSettings& settings, float x, float y) {
    return TryFBM2D(settings, x, y).Unwrap();
}

[[nodiscard]] inline Result<float> TryFBM3D(const NoiseSettings& settings, float x, float y,
                                            float z) {
    if (!std::isfinite(settings.frequency) || settings.frequency <= 0.0F ||
        !std::isfinite(settings.amplitude)) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "NoiseSettings frequency/amplitude must be finite",
                                  duct::ErrorSubsystem::Core);
    }
    auto result = TryFBM3D(x * settings.frequency, y * settings.frequency, z * settings.frequency,
                           settings.octaves, settings.lacunarity, settings.gain, settings.seed);
    if (result.IsErr()) {
        return result;
    }
    return Result<float>::Ok(result.Unwrap() * settings.amplitude);
}

[[nodiscard]] inline float FBM3D(const NoiseSettings& settings, float x, float y, float z) {
    return TryFBM3D(settings, x, y, z).Unwrap();
}

// Ridged multifractal noise — replaces standard FBM with absolute-value layering
// to produce sharp ridges (useful for mountain ridges, cliffs, lightning).
[[nodiscard]] inline Result<float> TryRidgedNoise2D(float x, float y, int octaves = 6,
                                                    float lacunarity = 2.0F, float gain = 0.5F,
                                                    float offset = 1.0F, uint32_t seed = 0) {
    if (octaves <= 0) {
        return Result<float>::Err(ErrorCode::InvalidData, "RidgedNoise2D octaves must be positive",
                                  duct::ErrorSubsystem::Core);
    }
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(lacunarity) ||
        !std::isfinite(gain) || !std::isfinite(offset)) {
        return Result<float>::Err(ErrorCode::InvalidData, "RidgedNoise2D inputs must be finite",
                                  duct::ErrorSubsystem::Core);
    }

    float value = 0.0F;
    float amplitude = 1.0F;
    float frequency = 1.0F;
    float weight = 1.0F;
    float amplitudeSum = 0.0F;

    for (int i = 0; i < octaves; ++i) {
        float sample = PerlinNoise2D(x * frequency, y * frequency, seed + i);
        sample = std::abs(sample);
        sample = offset - sample;
        sample *= sample;
        value += sample * amplitude * weight;
        weight = Clamp(sample * gain, 0.0F, 1.0F);
        amplitudeSum += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }

    if (std::abs(amplitudeSum) <= kEpsilon) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "RidgedNoise2D amplitude sum must be non-zero",
                                  duct::ErrorSubsystem::Core);
    }
    return Result<float>::Ok(value / amplitudeSum);
}

[[nodiscard]] inline float RidgedNoise2D(float x, float y, int octaves = 6, float lacunarity = 2.0F,
                                         float gain = 0.5F, float offset = 1.0F,
                                         uint32_t seed = 0) {
    return TryRidgedNoise2D(x, y, octaves, lacunarity, gain, offset, seed).Unwrap();
}

[[nodiscard]] inline Result<float> TryRidgedNoise3D(float x, float y, float z, int octaves = 6,
                                                    float lacunarity = 2.0F, float gain = 0.5F,
                                                    float offset = 1.0F, uint32_t seed = 0) {
    if (octaves <= 0) {
        return Result<float>::Err(ErrorCode::InvalidData, "RidgedNoise3D octaves must be positive",
                                  duct::ErrorSubsystem::Core);
    }
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(lacunarity) ||
        !std::isfinite(gain) || !std::isfinite(offset)) {
        return Result<float>::Err(ErrorCode::InvalidData, "RidgedNoise3D inputs must be finite",
                                  duct::ErrorSubsystem::Core);
    }

    float value = 0.0F;
    float amplitude = 1.0F;
    float frequency = 1.0F;
    float weight = 1.0F;
    float amplitudeSum = 0.0F;

    for (int i = 0; i < octaves; ++i) {
        float sample = PerlinNoise3D(x * frequency, y * frequency, z * frequency, seed + i);
        sample = std::abs(sample);
        sample = offset - sample;
        sample *= sample;
        value += sample * amplitude * weight;
        weight = Clamp(sample * gain, 0.0F, 1.0F);
        amplitudeSum += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }

    if (std::abs(amplitudeSum) <= kEpsilon) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "RidgedNoise3D amplitude sum must be non-zero",
                                  duct::ErrorSubsystem::Core);
    }
    return Result<float>::Ok(value / amplitudeSum);
}

[[nodiscard]] inline float RidgedNoise3D(float x, float y, float z, int octaves = 6,
                                         float lacunarity = 2.0F, float gain = 0.5F,
                                         float offset = 1.0F, uint32_t seed = 0) {
    return TryRidgedNoise3D(x, y, z, octaves, lacunarity, gain, offset, seed).Unwrap();
}

// Domain warping: feed noise output back into noise input to create flowing,
// distorted patterns (marble, water currents, alien terrain).
[[nodiscard]] inline Result<float> TryDomainWarp2D(float x, float y, float warpStrength = 1.0F,
                                                   uint32_t seed = 0) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(warpStrength)) {
        return Result<float>::Err(ErrorCode::InvalidData, "DomainWarp2D inputs must be finite",
                                  duct::ErrorSubsystem::Core);
    }

    float warpX = SimplexNoise2D(x, y, seed) * warpStrength;
    float warpY = SimplexNoise2D(x + 5.2F, y + 1.3F, seed ^ 0xDEADBEEF) * warpStrength;
    return Result<float>::Ok(SimplexNoise2D(x + warpX, y + warpY, seed ^ 0x12345678));
}

[[nodiscard]] inline float DomainWarp2D(float x, float y, float warpStrength = 1.0F,
                                        uint32_t seed = 0) {
    return TryDomainWarp2D(x, y, warpStrength, seed).Unwrap();
}

[[nodiscard]] inline Result<float> TryDomainWarp3D(float x, float y, float z,
                                                   float warpStrength = 1.0F, uint32_t seed = 0) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        !std::isfinite(warpStrength)) {
        return Result<float>::Err(ErrorCode::InvalidData, "DomainWarp3D inputs must be finite",
                                  duct::ErrorSubsystem::Core);
    }

    float warpX = SimplexNoise3D(x, y, z, seed) * warpStrength;
    float warpY = SimplexNoise3D(x + 5.2F, y + 1.3F, z + 7.7F, seed ^ 0xDEADBEEF) * warpStrength;
    float warpZ = SimplexNoise3D(x + 9.4F, y + 8.1F, z + 2.6F, seed ^ 0xF00DBABE) * warpStrength;
    return Result<float>::Ok(SimplexNoise3D(x + warpX, y + warpY, z + warpZ, seed ^ 0x12345678));
}

[[nodiscard]] inline float DomainWarp3D(float x, float y, float z, float warpStrength = 1.0F,
                                        uint32_t seed = 0) {
    return TryDomainWarp3D(x, y, z, warpStrength, seed).Unwrap();
}

} // namespace duct::math
