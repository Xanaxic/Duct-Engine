#pragma once

#include "engine/core/math/packing.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

namespace duct::tests {

[[nodiscard]] inline auto MakeUniformIrradianceVolume(core::SceneEntityId id,
                                                      resource::IrradianceGrid grid,
                                                      math::float3 energy = {})
    -> resource::IrradianceVolumeResourceDesc {
    resource::IrradianceVolumeResourceDesc data;
    data.volumeId = id;
    data.grid = grid;
    data.maxDistance = grid.MaxDistance();
    const auto layout =
        resource::MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(grid.ProbeCount()));
    const auto append = [](auto& bytes, float value) {
        const auto bits = math::FloatToHalfBits(value);
        bytes.push_back(static_cast<std::byte>(bits & 255));
        bytes.push_back(static_cast<std::byte>(bits >> 8));
    };
    for (std::size_t i = 0; i < std::size_t(layout.SlotCount()) * 64; ++i)
        for (float value : {energy.x, energy.y, energy.z, 1.0F})
            append(data.irradiance, value);
    const auto geometry = resource::MakeIrradianceGeometryLayout(grid);
    for (std::size_t i = 0;
         i < std::size_t(geometry.SlotCount()) * resource::kIrradianceGeometryTileWidth *
                 resource::kIrradianceGeometryTileHeight * 2;
         ++i)
        append(data.geometry, 1);
    for (std::size_t i = 0; i < geometry.SlotCount(); ++i) {
        for (int axis = 0; axis < 3; ++axis)
            append(data.probeData, 0);
        append(data.probeData, i < grid.SkyProbeCount() ? 1.0F : 0.0F);
    }
    return data;
}

} // namespace duct::tests
