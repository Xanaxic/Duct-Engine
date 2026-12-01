#include "engine/core/identity/guid.h"

#include "engine/core/error/error_code.h"

#include <array>
#include <random>

namespace duct::core {

namespace {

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

auto WriteHex64(char* out, std::uint64_t value, int nibbleCount) noexcept -> char* {
    constexpr char kHexChars[] = "0123456789abcdef";
    for (int i = nibbleCount - 1; i >= 0; --i) {
        *out++ = kHexChars[(value >> (i * 4)) & 0xFU];
    }
    return out;
}

} // namespace

auto GenerateGuidV4() -> Guid {
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    Guid id{rng(), rng()};

    // RFC 4122 UUID v4: version nibble = 4, variant high bits = 10.
    id.hi = (id.hi & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
    id.lo = (id.lo & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
    return id;
}

auto ParseGuid(std::string_view text) -> Result<Guid> {
    if (text.size() != kGuidTextSize) {
        return Result<Guid>::Err(ErrorCode::InvalidData, "Guid must use canonical UUID format",
                                 duct::ErrorSubsystem::Core);
    }

    constexpr std::array<std::size_t, 4> kDashPositions{8, 13, 18, 23};
    for (std::size_t dashPos : kDashPositions) {
        if (text[dashPos] != '-') {
            return Result<Guid>::Err(ErrorCode::InvalidData,
                                     "Guid must use canonical UUID dash positions",
                                     duct::ErrorSubsystem::Core);
        }
    }

    Guid id{};
    int digitIndex = 0;
    for (char c : text) {
        if (c == '-') {
            continue;
        }

        const int digit = HexDigitValue(c);
        if (digit < 0) {
            return Result<Guid>::Err(ErrorCode::InvalidData, "Guid contains non-hex character",
                                     duct::ErrorSubsystem::Core);
        }

        if (digitIndex < 16) {
            id.hi = (id.hi << 4U) | static_cast<std::uint64_t>(digit);
        } else {
            id.lo = (id.lo << 4U) | static_cast<std::uint64_t>(digit);
        }
        ++digitIndex;
    }

    if (digitIndex != 32) {
        return Result<Guid>::Err(ErrorCode::InvalidData, "Guid must contain 32 hex digits",
                                 duct::ErrorSubsystem::Core);
    }
    return Result<Guid>::Ok(id);
}

void WriteGuid(Guid id, std::span<char, kGuidTextSize> text) noexcept {
    auto* out = WriteHex64(text.data(), id.hi >> 32U, 8);
    *out++ = '-';
    out = WriteHex64(out, id.hi >> 16U, 4);
    *out++ = '-';
    out = WriteHex64(out, id.hi, 4);
    *out++ = '-';
    out = WriteHex64(out, id.lo >> 48U, 4);
    *out++ = '-';
    WriteHex64(out, id.lo, 12);
}

auto FormatGuid(Guid id) -> std::string {
    std::string result(kGuidTextSize, '\0');
    WriteGuid(id, std::span<char, kGuidTextSize>(result.data(), result.size()));
    return result;
}

} // namespace duct::core
