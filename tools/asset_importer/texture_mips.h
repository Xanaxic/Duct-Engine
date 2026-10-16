#pragma once

#include "engine/resource/resource_types/texture_resource.h"

namespace duct::asset_importer {

// Input is a single RGBA8 level decoded by the importer. The result includes the input level.
[[nodiscard]] auto BuildTextureMipChain(resource::TextureResource source, bool normalMap)
    -> resource::TextureResource;

} // namespace duct::asset_importer
