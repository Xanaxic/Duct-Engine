#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace duct::asset_manifest_io {
struct GltfSourceDescription {
    std::vector<std::string> externalInputUris;
    std::vector<std::string> materialNames;
};

/// Read source-package locators and material identity hints from glTF JSON or a GLB JSON chunk.
[[nodiscard]] auto ParseGltfSourceDescription(std::span<const std::byte> bytes)
    -> Result<GltfSourceDescription>;
} // namespace duct::asset_manifest_io
