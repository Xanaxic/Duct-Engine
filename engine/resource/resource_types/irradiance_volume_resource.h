#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/geometry.h"
#include "engine/resource/asset_kind_registry.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::resource {
namespace asset_kind_ids {
inline const AssetKindId kIrradianceVolume{"irradiance_volume"};
}

inline constexpr float kIrradianceSpacingMin = 0.25F;
inline constexpr float kIrradianceSpacingMax = 8.0F;
inline constexpr float kIrradianceSpacingDefault = 2.0F;
inline constexpr std::uint32_t kIrradianceProbeLimit = 32768;
inline constexpr std::uint32_t kIrradianceVolumeFormatVersion = 3;
inline constexpr std::uint32_t kIrradianceTileSize = 8;
inline constexpr std::uint32_t kIrradianceDistanceTileSize = 16;
inline constexpr std::uint32_t kIrradianceSkyTileSize = 8;
inline constexpr std::uint32_t kIrradianceGeometryTileWidth = 16;
inline constexpr std::uint32_t kIrradianceGeometryTileHeight = 24;
inline constexpr std::uint32_t kIrradianceSkyRoughnessLevels = 4;

struct IrradianceGrid {
    math::AABB bounds{};
    std::array<std::uint32_t, 3> counts{1, 1, 1};
    [[nodiscard]] auto ProbeCount() const noexcept -> std::uint64_t;
    [[nodiscard]] auto Spacing() const noexcept -> math::float3;
    [[nodiscard]] auto MaxDistance() const noexcept -> float;
    [[nodiscard]] auto SurfaceBias() const noexcept -> float;
    [[nodiscard]] auto Index(std::uint32_t x, std::uint32_t y, std::uint32_t z) const noexcept
        -> std::uint32_t;
    [[nodiscard]] auto Position(std::uint32_t index) const noexcept -> math::float3;
    // Sky visibility has one cell of samples beyond every side of the authored volume.
    // Interior samples share the irradiance probes' positions, relocation and validity.
    [[nodiscard]] auto SkyProbeCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto SkyIndex(std::uint32_t irradianceIndex) const noexcept -> std::uint32_t;
    [[nodiscard]] auto IrradianceIndex(std::uint32_t skyIndex) const noexcept
        -> std::optional<std::uint32_t>;
    [[nodiscard]] auto SkyPosition(std::uint32_t index) const noexcept -> math::float3;
};

// Computes counts even above the bake limit, so Inspector can display the rejected count.
// Each axis must be representable within the maximum supported probe count.
[[nodiscard]] auto MakeIrradianceGrid(const math::AABB& bounds, float spacing)
    -> Result<IrradianceGrid>;
// Explicit axis spacing supports local anisotropic sampling; total probe limits still apply.
[[nodiscard]] auto MakeIrradianceGrid(const math::AABB& bounds, math::float3 spacing)
    -> Result<IrradianceGrid>;
[[nodiscard]] auto ValidateIrradianceGrid(const IrradianceGrid& grid) -> Result<void>;

struct IrradianceAtlasLayout {
    std::uint32_t columns = 0, rows = 0;
    [[nodiscard]] auto SlotCount() const noexcept -> std::uint32_t { return columns * rows; }
};
[[nodiscard]] auto MakeIrradianceAtlasLayout(std::uint32_t probeCount) noexcept
    -> IrradianceAtlasLayout;
[[nodiscard]] auto MakeIrradianceGeometryLayout(const IrradianceGrid& grid) noexcept
    -> IrradianceAtlasLayout;
// Interior coordinates are [1, innerSize]. The one-texel octahedral border folds at seams.
[[nodiscard]] auto IrradianceBorderSource(std::uint32_t x, std::uint32_t y,
                                          std::uint32_t innerSize) noexcept
    -> std::array<std::uint32_t, 2>;

struct IrradianceVolumeResourceDesc {
    core::SceneEntityId volumeId{};
    IrradianceGrid grid{};
    float maxDistance = 0;
    // Row-major near-square atlas, no mips: RGBA16F E (alpha=1).
    std::vector<std::byte> irradiance;
    // RG16F sky-grid atlas. Each 16x24 tile has 16x16 distance moments above two
    // side-by-side 8x8 sky-visibility tiles (roughness 0, 1/3 and 2/3, 1).
    std::vector<std::byte> geometry;
    // One RGBA16F texel per sky-grid atlas slot: relocation in meters (xyz), validity (w).
    std::vector<std::byte> probeData;
    core::AssetId sourceScene{};
    std::string sourceSceneRevision;
    std::vector<core::AssetId> sourceAssets;
};
// One immutable content version. Copies of Data share pixels and their canonical DIRV identity.
struct IrradianceVolumeContent {
    explicit IrradianceVolumeContent(IrradianceVolumeResourceDesc desc);
    const IrradianceVolumeResourceDesc description;
    const std::string contentIdentity;
};
using IrradianceVolumeData = std::shared_ptr<const IrradianceVolumeContent>;

class IrradianceVolumeResource : public Resource {
  public:
    explicit IrradianceVolumeResource(IrradianceVolumeResourceDesc desc);
    explicit IrradianceVolumeResource(IrradianceVolumeData data);
    IrradianceVolumeResource(IrradianceVolumeResource&&) noexcept = default;
    auto operator=(IrradianceVolumeResource&&) -> IrradianceVolumeResource& = delete;
    [[nodiscard]] auto GetDesc() const noexcept -> const IrradianceVolumeResourceDesc& {
        return data_->description;
    }
    [[nodiscard]] auto GetData() const noexcept -> const IrradianceVolumeData& { return data_; }

  private:
    IrradianceVolumeData data_;
};

[[nodiscard]] auto RegisterIrradianceVolumeAssetKind(AssetKindRegistry& registry) -> Result<void>;
[[nodiscard]] auto ValidateIrradianceVolume(const IrradianceVolumeResourceDesc& desc)
    -> Result<void>;
[[nodiscard]] auto WriteIrradianceVolumeToBytes(const IrradianceVolumeResource& volume)
    -> Result<std::vector<std::byte>>;
} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::IrradianceVolumeResource,
                     "duct.resource.IrradianceVolumeResource")
