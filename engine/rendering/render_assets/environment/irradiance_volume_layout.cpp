#include "irradiance_volume_layout.h"

#include <algorithm>
#include <string>

namespace duct::render_assets {
auto ValidateIrradianceSetLayout(const IrradianceSetLayout& layout, std::uint32_t maxDimension)
    -> Result<void> {
    constexpr std::array names{"energy", "geometry", "metadata"};
    for (std::size_t i = 0; i < layout.dimensions.size(); ++i) {
        const auto [width, height] = layout.dimensions[i];
        if (width > maxDimension || height > maxDimension)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Irradiance " + std::string(names[i]) + " atlas " +
                                         std::to_string(width) + "x" + std::to_string(height) +
                                         " exceeds limit " + std::to_string(maxDimension),
                                     ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}
auto IrradianceRegionPrecedes(const resource::IrradianceGrid& a, core::SceneEntityId aId,
                              const resource::IrradianceGrid& b, core::SceneEntityId bId) noexcept
    -> bool {
    const auto x = a.Spacing(), y = b.Spacing();
    const double va = double(x.x) * x.y * x.z, vb = double(y.x) * y.y * y.z;
    if (va != vb)
        return va < vb;
    return std::pair{aId.hi, aId.lo} < std::pair{bId.hi, bId.lo};
}
auto IrradianceAtlasRegion::Dimensions() const noexcept
    -> std::array<std::array<std::uint32_t, 2>, 3> {
    const auto energy =
        resource::MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(grid.ProbeCount()));
    const auto geometry = resource::MakeIrradianceGeometryLayout(grid);
    return {{{energy.columns * 8, energy.rows * 8},
             {geometry.columns * 16, geometry.rows * 24},
             {geometry.columns, geometry.rows}}};
}
auto MakeIrradianceSetLayout(std::span<const resource::IrradianceVolumeResourceDesc> descriptions)
    -> IrradianceSetLayout {
    IrradianceSetLayout result;
    for (const auto& desc : descriptions) {
        IrradianceAtlasRegion region{desc.volumeId, desc.grid, desc.maxDistance};
        const auto dimensions = region.Dimensions();
        for (std::uint32_t i = 0; i < 3; ++i) {
            region.rowOffsets[i] = result.dimensions[i][1];
            result.dimensions[i][0] = std::max(result.dimensions[i][0], dimensions[i][0]);
            result.dimensions[i][1] += dimensions[i][1];
        }
        result.regions.push_back(region);
    }
    return result;
}
} // namespace duct::render_assets
