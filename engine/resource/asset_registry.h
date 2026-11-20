#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace duct::resource {

class AssetRegistry {
  public:
    AssetRegistry() = default;

    auto RegisterAsset(duct::core::AssetId assetId, std::string vfsPath, std::uint64_t typeHash,
                       duct::core::ArtifactId artifactId = {}) -> duct::Result<void>;
    [[nodiscard]] auto IsRegistered(duct::core::AssetId assetId) const noexcept -> bool;
    [[nodiscard]] auto GetPath(duct::core::AssetId assetId) const -> duct::Result<std::string_view>;
    [[nodiscard]] auto GetAssetIdForPath(std::string_view vfsPath) const
        -> duct::Result<duct::core::AssetId>;
    [[nodiscard]] auto GetRegisteredTypeHash(duct::core::AssetId assetId) const
        -> duct::Result<std::uint64_t>;
    [[nodiscard]] auto GetRegisteredArtifact(duct::core::AssetId assetId) const
        -> duct::Result<duct::core::ArtifactId>;
    auto Unregister(duct::core::AssetId assetId) -> duct::Result<void>;
    [[nodiscard]] auto GetEntryCount() const noexcept -> std::size_t;

  private:
    struct TransparentStringHash {
        using is_transparent = void;

        [[nodiscard]] auto operator()(std::string_view value) const noexcept -> std::size_t {
            return std::hash<std::string_view>{}(value);
        }

        [[nodiscard]] auto operator()(const std::string& value) const noexcept -> std::size_t {
            return (*this)(std::string_view{value});
        }
    };

    struct TransparentStringEqual {
        using is_transparent = void;

        [[nodiscard]] auto operator()(std::string_view lhs, std::string_view rhs) const noexcept
            -> bool {
            return lhs == rhs;
        }

        [[nodiscard]] auto operator()(const std::string& lhs, const std::string& rhs) const noexcept
            -> bool {
            return lhs == rhs;
        }

        [[nodiscard]] auto operator()(const std::string& lhs, std::string_view rhs) const noexcept
            -> bool {
            return std::string_view{lhs} == rhs;
        }

        [[nodiscard]] auto operator()(std::string_view lhs, const std::string& rhs) const noexcept
            -> bool {
            return lhs == std::string_view{rhs};
        }
    };

    struct Entry {
        std::string vfsPath;
        std::uint64_t typeHash = 0;
        duct::core::ArtifactId artifactId;
    };
    std::unordered_map<duct::core::AssetId, Entry, duct::core::AssetIdHash> entries_;
    std::unordered_map<std::string, duct::core::AssetId, TransparentStringHash,
                       TransparentStringEqual>
        pathIndex_;
};

} // namespace duct::resource
