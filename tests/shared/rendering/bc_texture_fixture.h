#pragma once
#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_types.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace duct::tests::rendering {
struct BcTextureFixture {
    std::vector<std::byte> encoded;
    std::vector<std::byte> repeated;
    std::vector<std::array<float, 4>> decoded;
};
[[nodiscard]] auto EncodeBcTextureFixture(rhi::Format format, std::uint32_t size,
                                          std::uint32_t seed) -> Result<BcTextureFixture>;
} // namespace duct::tests::rendering
