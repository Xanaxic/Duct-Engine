#pragma once

#include "constants.h"
#include "math_utils.h"

#include <cmath>
#include <cstdint>

namespace duct {
namespace math {

namespace detail {

// Permutation table for Perlin noise (Ken Perlin's reference table)
inline constexpr uint8_t kPerm[512] = {
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,
    8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,94,252,219,203,117,
    35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,74,165,71,
    134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,
    55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,76,132,187,208,89,
    18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,52,217,226,
    250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,
    189,28,42,223,183,170,213,119,248,152,2,44,154,163,70,221,153,101,155,167,43,
    172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,218,246,97,
    228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,
    107,49,192,214,31,181,199,106,157,184,84,204,176,115,121,50,45,127,4,150,254,
    138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180,
    // Repeat
    151,160,137,91,90,15,131,13,201,95,96,53,194,233,7,225,140,36,103,30,69,142,
    8,99,37,240,21,10,23,190,6,148,247,120,234,75,0,26,197,62,94,252,219,203,117,
    35,11,32,57,177,33,88,237,149,56,87,174,20,125,136,171,168,68,175,74,165,71,
    134,139,48,27,166,77,146,158,231,83,111,229,122,60,211,133,230,220,105,92,41,
    55,46,245,40,244,102,143,54,65,25,63,161,1,216,80,73,209,76,132,187,208,89,
    18,169,200,196,135,130,116,188,159,86,164,100,109,198,173,186,3,64,52,217,226,
    250,124,123,5,202,38,147,118,126,255,82,85,212,207,206,59,227,47,16,58,17,182,
    189,28,42,223,183,170,213,119,248,152,2,44,154,163,70,221,153,101,155,167,43,
    172,9,129,22,39,253,19,98,108,110,79,113,224,232,178,185,112,104,218,246,97,
    228,251,34,242,193,238,210,144,12,191,179,162,241,81,51,145,235,249,14,239,
    107,49,192,214,31,181,199,106,157,184,84,204,176,115,121,50,45,127,4,150,254,
    138,236,205,93,222,114,67,29,24,72,243,141,128,195,78,66,215,61,156,180,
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

// Perlin Noise 2D
[[nodiscard]] inline float PerlinNoise2D(float x, float y, uint32_t seed = 0) {
    int X = static_cast<int>(std::floor(x)) & 255;
    int Y = static_cast<int>(std::floor(y)) & 255;
    x -= std::floor(x);
    y -= std::floor(y);
    float u = detail::Fade(x);
    float v = detail::Fade(y);

    int a = detail::kPerm[(X + seed) & 255] + Y;
    int b = detail::kPerm[((X + 1) + seed) & 255] + Y;

    return Lerp(v,
        Lerp(u,
            detail::Grad2D(detail::kPerm[a & 255], x, y),
            detail::Grad2D(detail::kPerm[b & 255], x - 1, y)),
        Lerp(u,
            detail::Grad2D(detail::kPerm[(a + 1) & 255], x, y - 1),
            detail::Grad2D(detail::kPerm[(b + 1) & 255], x - 1, y - 1)));
}

// Perlin Noise 3D
[[nodiscard]] inline float PerlinNoise3D(float x, float y, float z, uint32_t seed = 0) {
    int X = static_cast<int>(std::floor(x)) & 255;
    int Y = static_cast<int>(std::floor(y)) & 255;
    int Z = static_cast<int>(std::floor(z)) & 255;
    x -= std::floor(x);
    y -= std::floor(y);
    z -= std::floor(z);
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
            Lerp(u,
                detail::Grad(detail::kPerm[aa & 255], x, y, z),
                detail::Grad(detail::kPerm[ba & 255], x - 1, y, z)),
            Lerp(u,
                detail::Grad(detail::kPerm[ab & 255], x, y - 1, z),
                detail::Grad(detail::kPerm[bb & 255], x - 1, y - 1, z))),
        Lerp(v,
            Lerp(u,
                detail::Grad(detail::kPerm[(aa + 1) & 255], x, y, z - 1),
                detail::Grad(detail::kPerm[(ba + 1) & 255], x - 1, y, z - 1)),
            Lerp(u,
                detail::Grad(detail::kPerm[(ab + 1) & 255], x, y - 1, z - 1),
                detail::Grad(detail::kPerm[(bb + 1) & 255], x - 1, y - 1, z - 1))));
}

// Fractal Brownian Motion 2D
[[nodiscard]] inline float FBM2D(float x, float y, int octaves = 6,
    float lacunarity = 2.0F, float gain = 0.5F, uint32_t seed = 0) {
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

    return value / maxValue;
}

// Fractal Brownian Motion 3D
[[nodiscard]] inline float FBM3D(float x, float y, float z, int octaves = 6,
    float lacunarity = 2.0F, float gain = 0.5F, uint32_t seed = 0) {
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

    return value / maxValue;
}

} // namespace math
} // namespace duct
