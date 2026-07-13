#pragma once

#include "../error/result.h"
#include "int3.h"
#include "math_utils.h"
#include "vec3.h"

#include <cmath>
#include <cstdint>
#include <limits>

namespace duct::math {

inline constexpr uint32_t kMorton2DMaxCoordinate = 0xFFFFU;
inline constexpr uint64_t kMorton3DMaxCoordinate = 0x1FFFFFULL;

namespace detail {

[[nodiscard]] constexpr uint32_t Morton2DSpread(uint32_t value) {
    value &= kMorton2DMaxCoordinate;
    value = (value | (value << 8U)) & 0x00FF00FFU;
    value = (value | (value << 4U)) & 0x0F0F0F0FU;
    value = (value | (value << 2U)) & 0x33333333U;
    value = (value | (value << 1U)) & 0x55555555U;
    return value;
}

[[nodiscard]] constexpr uint32_t Morton2DCompact(uint32_t value) {
    value &= 0x55555555U;
    value = (value ^ (value >> 1U)) & 0x33333333U;
    value = (value ^ (value >> 2U)) & 0x0F0F0F0FU;
    value = (value ^ (value >> 4U)) & 0x00FF00FFU;
    value = (value ^ (value >> 8U)) & 0x0000FFFFU;
    return value;
}

[[nodiscard]] constexpr uint64_t Morton3DSpread(uint64_t value) {
    value &= kMorton3DMaxCoordinate;
    value = (value | (value << 32U)) & 0x1F00000000FFFFULL;
    value = (value | (value << 16U)) & 0x1F0000FF0000FFULL;
    value = (value | (value << 8U)) & 0x100F00F00F00F00FULL;
    value = (value | (value << 4U)) & 0x10C30C30C30C30C3ULL;
    value = (value | (value << 2U)) & 0x1249249249249249ULL;
    return value;
}

[[nodiscard]] constexpr uint64_t Morton3DCompact(uint64_t value) {
    value &= 0x1249249249249249ULL;
    value = (value ^ (value >> 2U)) & 0x10C30C30C30C30C3ULL;
    value = (value ^ (value >> 4U)) & 0x100F00F00F00F00FULL;
    value = (value ^ (value >> 8U)) & 0x1F0000FF0000FFULL;
    value = (value ^ (value >> 16U)) & 0x1F00000000FFFFULL;
    value = (value ^ (value >> 32U)) & kMorton3DMaxCoordinate;
    return value;
}

} // namespace detail

// Encode 2D unsigned integer coordinates into a 32-bit Morton code.
// Each axis supports 16 bits: [0, 65535].
[[nodiscard]] inline Result<uint32_t> TryMorton2DEncode(uint32_t x, uint32_t y) {
    if (x > kMorton2DMaxCoordinate || y > kMorton2DMaxCoordinate) {
        return Result<uint32_t>::Err(ErrorCode::InvalidData,
                                     "Morton2D coordinates must fit in 16 bits per axis",
                                     duct::ErrorSubsystem::Core);
    }
    return Result<uint32_t>::Ok(detail::Morton2DSpread(x) | (detail::Morton2DSpread(y) << 1U));
}

[[nodiscard]] inline uint32_t Morton2DEncode(uint32_t x, uint32_t y) {
    return TryMorton2DEncode(x, y).Unwrap();
}

// Decode a 32-bit Morton code into 2D coordinates.
inline void Morton2DDecode(uint32_t code, uint32_t& x, uint32_t& y) {
    x = detail::Morton2DCompact(code);
    y = detail::Morton2DCompact(code >> 1U);
}

// Encode 3D unsigned integer coordinates into a 64-bit Morton code.
// Each axis supports 21 bits: [0, 2097151].
[[nodiscard]] inline Result<uint64_t> TryMorton3DEncode(uint64_t x, uint64_t y, uint64_t z) {
    if (x > kMorton3DMaxCoordinate || y > kMorton3DMaxCoordinate || z > kMorton3DMaxCoordinate) {
        return Result<uint64_t>::Err(ErrorCode::InvalidData,
                                     "Morton3D coordinates must fit in 21 bits per axis",
                                     duct::ErrorSubsystem::Core);
    }
    return Result<uint64_t>::Ok(detail::Morton3DSpread(x) | (detail::Morton3DSpread(y) << 1U) |
                                (detail::Morton3DSpread(z) << 2U));
}

[[nodiscard]] inline uint64_t Morton3DEncode(uint64_t x, uint64_t y, uint64_t z) {
    return TryMorton3DEncode(x, y, z).Unwrap();
}

// Decode a 64-bit Morton code into 3D coordinates.
inline void Morton3DDecode(uint64_t code, uint64_t& x, uint64_t& y, uint64_t& z) {
    x = detail::Morton3DCompact(code);
    y = detail::Morton3DCompact(code >> 1U);
    z = detail::Morton3DCompact(code >> 2U);
}

// Convert a world-space position to an integer grid coordinate.
// Negative coordinates are represented directly as signed grid cells.
[[nodiscard]] inline Result<int3> TryGridCoordFromWorld(float3 worldPos, float cellSize) {
    if (!std::isfinite(cellSize) || cellSize <= 0.0F || !std::isfinite(worldPos.x) ||
        !std::isfinite(worldPos.y) || !std::isfinite(worldPos.z)) {
        return Result<int3>::Err(ErrorCode::InvalidData,
                                 "GridCoordFromWorld requires finite coordinates and cellSize > 0",
                                 duct::ErrorSubsystem::Core);
    }

    const double gridX = Floor(static_cast<double>(worldPos.x) / cellSize);
    const double gridY = Floor(static_cast<double>(worldPos.y) / cellSize);
    const double gridZ = Floor(static_cast<double>(worldPos.z) / cellSize);
    constexpr double kMinInt = static_cast<double>(std::numeric_limits<int>::min());
    constexpr double kMaxInt = static_cast<double>(std::numeric_limits<int>::max());

    if (gridX < kMinInt || gridX > kMaxInt || gridY < kMinInt || gridY > kMaxInt ||
        gridZ < kMinInt || gridZ > kMaxInt) {
        return Result<int3>::Err(ErrorCode::InvalidData,
                                 "GridCoordFromWorld result is outside int3 range",
                                 duct::ErrorSubsystem::Core);
    }

    return Result<int3>::Ok(
        int3{static_cast<int>(gridX), static_cast<int>(gridY), static_cast<int>(gridZ)});
}

[[nodiscard]] inline int3 GridCoordFromWorld(float3 worldPos, float cellSize) {
    return TryGridCoordFromWorld(worldPos, cellSize).Unwrap();
}

// Convert a grid coordinate back to world space (cell center).
[[nodiscard]] inline float3 WorldFromGridCoord(int3 grid, float cellSize) {
    return float3{
        (static_cast<float>(grid.x) + 0.5F) * cellSize,
        (static_cast<float>(grid.y) + 0.5F) * cellSize,
        (static_cast<float>(grid.z) + 0.5F) * cellSize,
    };
}

// Hash a 3D grid coordinate to a uint32_t spatial hash.
[[nodiscard]] constexpr uint32_t HashGridCoord(int3 grid) {
    uint32_t x = static_cast<uint32_t>(grid.x) * 73856093U;
    uint32_t y = static_cast<uint32_t>(grid.y) * 19349663U;
    uint32_t z = static_cast<uint32_t>(grid.z) * 83492791U;
    return x ^ y ^ z;
}

} // namespace duct::math
