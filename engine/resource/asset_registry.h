#pragma once

#include "engine/core/asset_id.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace duct::resource {

class AssetRegistry {
  public:
    AssetRegistry() = default;

    auto RegisterAsset(duct::core::AssetId assetId, std::string vfsPath, std::uint64_t typeHash)
        -> duct::Result<void>;
    [[nodiscard]] auto IsRegistered(duct::core::AssetId assetId) const noexcept -> bool;
    auto GetPath(duct::core::AssetId assetId) const -> duct::Result<std::string_view>;
    [[nodiscard]] auto GetRegisteredTypeHash(duct::core::AssetId assetId) const
        -> duct::Result<std::uint64_t>;
    auto Unregister(duct::core::AssetId assetId) -> duct::Result<void>;
    [[nodiscard]] auto GetEntryCount() const noexcept -> std::size_t;

  private:
    struct Entry {
        std::string vfsPath;
        std::uint64_t typeHash = 0;
    };
    std::unordered_map<duct::core::AssetId, Entry, duct::core::AssetIdHash> entries_;
};

} // namespace duct::resource
