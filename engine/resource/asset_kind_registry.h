#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace duct::resource {

struct AssetKindId {
    std::string value;
    bool operator==(const AssetKindId&) const = default;
};

namespace asset_kind_ids {
inline const AssetKindId kMesh{"mesh"};
inline const AssetKindId kMaterial{"material"};
inline const AssetKindId kBaseColorTexture{"albedo_texture"};
inline const AssetKindId kNormalTexture{"normal_texture"};
inline const AssetKindId kMetallicRoughnessTexture{"metallic_roughness_texture"};
inline const AssetKindId kEmissiveTexture{"emissive_texture"};
inline const AssetKindId kBuiltinTexture{"builtin_texture"};
inline const AssetKindId kEnvironmentMap{"environment_map"};
inline const AssetKindId kOcclusionTexture{"occlusion_texture"};
} // namespace asset_kind_ids

struct AssetKindDescriptor {
    AssetKindId id;
    std::string displayName;
    std::string fileExtension;
    std::string typeName;
    std::uint64_t typeHash = 0;
    // Existing importer slot identities only: empty string means the source root;
    // nullopt means this kind has no imported-slot publication contract.
    std::optional<std::string> importedSlotPrefix;
};

// Compose on one owner thread, then freeze before sharing with readers.
class AssetKindRegistry {
  public:
    [[nodiscard]] auto Register(AssetKindDescriptor descriptor) -> Result<void>;
    void Freeze() noexcept { frozen_ = true; }
    [[nodiscard]] auto IsFrozen() const noexcept -> bool { return frozen_; }
    [[nodiscard]] auto Size() const noexcept -> std::size_t { return descriptors_.size(); }
    [[nodiscard]] auto Find(const AssetKindId& id) const
        -> Result<std::reference_wrapper<const AssetKindDescriptor>>;
    [[nodiscard]] auto Parse(std::string_view id) const -> Result<AssetKindId>;
    [[nodiscard]] auto ResolveTypeHash(const AssetKindId& id, std::string_view typeName) const
        -> Result<std::uint64_t>;

  private:
    std::unordered_map<std::string, AssetKindDescriptor> descriptors_;
    bool frozen_ = false;
};

[[nodiscard]] auto RegisterResourceAssetKinds(AssetKindRegistry& registry) -> Result<void>;
// Resource-owned default composition; fully registered and frozen before its first read.
[[nodiscard]] auto DefaultAssetKinds() -> const AssetKindRegistry&;

} // namespace duct::resource
