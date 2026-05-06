#include "imported_asset_ids.h"

#include <filesystem>
#include <string>

namespace duct::asset_importer {
namespace {

constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

void HashBytes(std::uint64_t& hash, std::string_view text) noexcept {
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= kFnvPrime;
    }
}

[[nodiscard]] auto HashText(std::string_view text, std::uint64_t seed) noexcept -> std::uint64_t {
    std::uint64_t hash = seed;
    HashBytes(hash, text);
    return hash;
}

} // namespace

auto MakeImportedAssetId(std::string_view meshOutputPath, std::string_view kind,
                         std::uint32_t slot) noexcept -> duct::core::AssetId {
    const auto normalizedPath = std::filesystem::path(std::string(meshOutputPath))
                                    .lexically_normal()
                                    .generic_string();
    const auto slotText = std::to_string(slot);

    std::uint64_t hi = HashText("duct.imported.asset.hi", kFnvOffset);
    HashBytes(hi, normalizedPath);
    HashBytes(hi, "|");
    HashBytes(hi, kind);
    HashBytes(hi, "|");
    HashBytes(hi, slotText);

    std::uint64_t lo = HashText("duct.imported.asset.lo", kFnvOffset);
    HashBytes(lo, kind);
    HashBytes(lo, "|");
    HashBytes(lo, slotText);
    HashBytes(lo, "|");
    HashBytes(lo, normalizedPath);

    if (hi == 0U && lo == 0U) {
        lo = 1U;
    }
    return {hi, lo};
}

} // namespace duct::asset_importer
