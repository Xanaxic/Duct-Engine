#pragma once

#include "engine/resource/resource_types/texture_resource.h"

namespace duct::asset_importer {

struct NormalMapWarnings {
    std::size_t negativeZ = 0;
    std::size_t outsideUnitDisk = 0;
};

[[nodiscard]] auto NormalizeNormalMap(std::span<std::byte> rgba) -> NormalMapWarnings;
[[nodiscard]] auto BuildTextureMipChain(std::uint32_t width, std::uint32_t height,
                                        resource::TextureFormat format, std::vector<std::byte> rgba,
                                        bool normalMap) -> resource::TextureResource;

// Input is a single RGBA8 level decoded by the importer. The result includes the input level.
[[nodiscard]] auto BuildTextureMipChain(resource::TextureResource source, bool normalMap)
    -> resource::TextureResource;

} // namespace duct::asset_importer
