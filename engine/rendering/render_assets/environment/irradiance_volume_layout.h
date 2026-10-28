#pragma once

#include "engine/resource/resource_types/irradiance_volume_resource.h"

#include <array>
#include <span>
#include <vector>

namespace duct::render_assets {
[[nodiscard]] auto IrradianceRegionPrecedes(const resource::IrradianceGrid& a,
                                            core::SceneEntityId aId,
                                            const resource::IrradianceGrid& b,
                                            core::SceneEntityId bId) noexcept -> bool;
struct IrradianceAtlasRegion {
    core::SceneEntityId volumeId{};
    resource::IrradianceGrid grid{};
    float maxDistance = 0;
    std::array<std::uint32_t, 3> rowOffsets{};
    [[nodiscard]] auto Dimensions() const noexcept -> std::array<std::array<std::uint32_t, 2>, 3>;
};
// Three row-packed atlases, independently padded by the existing per-volume tile layouts.
// Both immutable residency and complete GPU transport rounds use these exact addresses.
struct IrradianceSetLayout {
    std::vector<IrradianceAtlasRegion> regions;
    std::array<std::array<std::uint32_t, 2>, 3> dimensions{};
};
[[nodiscard]] auto ValidateIrradianceSetLayout(const IrradianceSetLayout& layout,
                                               std::uint32_t maxDimension) -> Result<void>;
[[nodiscard]] auto
MakeIrradianceSetLayout(std::span<const resource::IrradianceVolumeResourceDesc> descriptions)
    -> IrradianceSetLayout;
} // namespace duct::render_assets
