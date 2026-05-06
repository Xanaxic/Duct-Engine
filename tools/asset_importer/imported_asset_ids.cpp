#include "tools/asset_importer/imported_asset_ids.h"

#include <cstdint>
#include <string_view>

namespace duct::asset_importer {

namespace {

// FNV-1a 64-bit constants
static constexpr std::uint64_t kFNV64OffsetBasis = 14695981039346656037ULL;
static constexpr std::uint64_t kFNV64Prime = 1099511628211ULL;

[[nodiscard]] auto FNV1a64String(std::string_view sv, std::uint64_t hash) noexcept -> std::uint64_t {
    for (char c : sv) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(c));
        hash *= kFNV64Prime;
    }
    return hash;
}

[[nodiscard]] auto FNV1a64Path(std::string_view sv, std::uint64_t hash) noexcept -> std::uint64_t {
    for (char c : sv) {
        const char normalized = c == '\\' ? '/' : c;
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(normalized));
        hash *= kFNV64Prime;
    }
    return hash;
}

[[nodiscard]] auto FNV1a64U32(std::uint32_t value, std::uint64_t hash) noexcept -> std::uint64_t {
    for (int i = 0; i < 4; ++i) {
        hash ^= static_cast<std::uint64_t>((value >> (i * 8)) & 0xFF);
        hash *= kFNV64Prime;
    }
    return hash;
}

} // namespace

auto MakeImportedAssetId(std::string_view meshOutputPath, std::string_view kind,
                         std::uint32_t slot) noexcept -> duct::core::AssetId {
    std::uint64_t hash = kFNV64OffsetBasis;
    hash = FNV1a64Path(meshOutputPath, hash);
    hash = FNV1a64String(kind, hash);
    hash = FNV1a64U32(slot, hash);

    std::uint64_t hi = hash;
    std::uint64_t lo = hash ^ kFNV64Prime;

    // Guarantee non-null
    if (hi == 0 && lo == 0) {
        lo = 1;
    }

    return duct::core::AssetId{hi, lo};
}

} // namespace duct::asset_importer
