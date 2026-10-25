#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "engine/core/error/result.h"

namespace duct::core {

struct Sha256Digest {
    std::array<std::byte, 32> bytes{};

    bool operator==(const Sha256Digest&) const = default;
};

// Incremental hashing keeps file-backed transactions independent of file size in RAM.
class Sha256Hasher {
  public:
    void Update(std::span<const std::byte> bytes);
    [[nodiscard]] auto Digest() const -> Sha256Digest;

  private:
    std::array<std::uint32_t, 8> state_{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                                        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
    std::array<std::byte, 64> tail_{};
    std::size_t tailSize_ = 0;
    std::uint64_t byteCount_ = 0;
};

[[nodiscard]] auto Sha256(std::span<const std::byte> bytes) -> Sha256Digest;
[[nodiscard]] auto FormatSha256Hex(const Sha256Digest& digest) -> std::string;
[[nodiscard]] auto ParseSha256Hex(std::string_view text) -> Result<Sha256Digest>;

} // namespace duct::core
