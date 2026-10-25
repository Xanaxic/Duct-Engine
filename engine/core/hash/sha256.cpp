#include "engine/core/hash/sha256.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>

namespace duct::core {

namespace {

constexpr std::array<std::uint32_t, 64> kRoundConstants{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
    0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
    0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
    0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
    0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
    0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
    0xc67178f2U};

[[nodiscard]] auto LoadBe32(const std::byte* data) noexcept -> std::uint32_t {
    return (static_cast<std::uint32_t>(static_cast<unsigned char>(data[0])) << 24U) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(data[1])) << 16U) |
           (static_cast<std::uint32_t>(static_cast<unsigned char>(data[2])) << 8U) |
           static_cast<std::uint32_t>(static_cast<unsigned char>(data[3]));
}

void StoreBe32(std::byte* out, std::uint32_t value) noexcept {
    out[0] = static_cast<std::byte>((value >> 24U) & 0xFFU);
    out[1] = static_cast<std::byte>((value >> 16U) & 0xFFU);
    out[2] = static_cast<std::byte>((value >> 8U) & 0xFFU);
    out[3] = static_cast<std::byte>(value & 0xFFU);
}

void StoreBe64(std::byte* out, std::uint64_t value) noexcept {
    for (int i = 7; i >= 0; --i) {
        out[7 - i] = static_cast<std::byte>((value >> (i * 8)) & 0xFFU);
    }
}

[[nodiscard]] auto HexDigitValue(char c) noexcept -> int {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

void Transform(std::array<std::uint32_t, 8>& state, const std::byte* block) {
    std::array<std::uint32_t, 64> schedule{};
    for (std::size_t i = 0; i < 16; ++i) {
        schedule[i] = LoadBe32(block + i * 4);
    }
    for (std::size_t i = 16; i < 64; ++i) {
        const std::uint32_t s0 = std::rotr(schedule[i - 15], 7) ^ std::rotr(schedule[i - 15], 18) ^
                                 (schedule[i - 15] >> 3U);
        const std::uint32_t s1 = std::rotr(schedule[i - 2], 17) ^ std::rotr(schedule[i - 2], 19) ^
                                 (schedule[i - 2] >> 10U);
        schedule[i] = schedule[i - 16] + s0 + schedule[i - 7] + s1;
    }

    std::uint32_t a = state[0];
    std::uint32_t b = state[1];
    std::uint32_t c = state[2];
    std::uint32_t d = state[3];
    std::uint32_t e = state[4];
    std::uint32_t f = state[5];
    std::uint32_t g = state[6];
    std::uint32_t h = state[7];

    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t s1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
        const std::uint32_t ch = (e & f) ^ (~e & g);
        const std::uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + schedule[i];
        const std::uint32_t s0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

} // namespace

void Sha256Hasher::Update(std::span<const std::byte> bytes) {
    byteCount_ += bytes.size();
    if (tailSize_ != 0) {
        const auto count = std::min(bytes.size(), tail_.size() - tailSize_);
        if (count != 0)
            std::memcpy(tail_.data() + tailSize_, bytes.data(), count);
        tailSize_ += count;
        bytes = bytes.subspan(count);
        if (tailSize_ == tail_.size()) {
            Transform(state_, tail_.data());
            tailSize_ = 0;
        }
    }
    while (bytes.size() >= tail_.size()) {
        Transform(state_, bytes.data());
        bytes = bytes.subspan(tail_.size());
    }
    if (!bytes.empty()) {
        std::memcpy(tail_.data(), bytes.data(), bytes.size());
        tailSize_ = bytes.size();
    }
}

auto Sha256Hasher::Digest() const -> Sha256Digest {
    auto state = state_;
    std::array<std::byte, 128> tail{};
    std::memcpy(tail.data(), tail_.data(), tailSize_);
    tail[tailSize_] = static_cast<std::byte>(0x80U);
    const std::size_t lengthFieldOffset = tailSize_ < 56 ? 56 : 120;
    StoreBe64(tail.data() + lengthFieldOffset, byteCount_ * 8ULL);
    Transform(state, tail.data());
    if (lengthFieldOffset == 120)
        Transform(state, tail.data() + 64);
    Sha256Digest digest;
    for (std::size_t i = 0; i < state.size(); ++i)
        StoreBe32(digest.bytes.data() + i * 4, state[i]);
    return digest;
}

auto Sha256(std::span<const std::byte> bytes) -> Sha256Digest {
    Sha256Hasher hasher;
    hasher.Update(bytes);
    return hasher.Digest();
}

auto FormatSha256Hex(const Sha256Digest& digest) -> std::string {
    constexpr char kHexChars[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (std::byte byte : digest.bytes) {
        const auto value = static_cast<unsigned char>(byte);
        result.push_back(kHexChars[value >> 4U]);
        result.push_back(kHexChars[value & 0x0FU]);
    }
    return result;
}

auto ParseSha256Hex(std::string_view text) -> Result<Sha256Digest> {
    if (text.size() != 64) {
        return Result<Sha256Digest>::Err(ErrorCode::InvalidData,
                                         "SHA-256 digest must be 64 hex characters",
                                         duct::ErrorSubsystem::Core);
    }

    Sha256Digest digest;
    for (std::size_t i = 0; i < digest.bytes.size(); ++i) {
        const int hi = HexDigitValue(text[i * 2]);
        const int lo = HexDigitValue(text[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return Result<Sha256Digest>::Err(ErrorCode::InvalidData,
                                             "SHA-256 digest contains non-hex character",
                                             duct::ErrorSubsystem::Core);
        }
        digest.bytes[i] = static_cast<std::byte>((hi << 4) | lo);
    }
    return Result<Sha256Digest>::Ok(digest);
}

} // namespace duct::core
