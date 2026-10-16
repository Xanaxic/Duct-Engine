#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::asset_manifest_io {
struct GltfSourceDescription {
    std::vector<std::string> externalInputUris;
    std::vector<std::string> materialNames;
    std::vector<std::string> materialWarnings;
};

struct GltfUriRewrite {
    std::string from;
    std::string to;
};

/// Longest node path (a root has depth 1). Rejects duplicate graph keys, invalid links and cycles.
[[nodiscard]] auto MeasureGltfNodeDepth(std::string_view json) -> Result<std::size_t>;

/// Read source-package locators and material identity hints from glTF JSON or a GLB JSON chunk.
[[nodiscard]] auto ParseGltfSourceDescription(std::span<const std::byte> bytes)
    -> Result<GltfSourceDescription>;

/// Rewrite `buffers`/`images` URI fields only. Does not search file text globally.
[[nodiscard]] auto RewriteGltfSourceUris(std::span<const std::byte> bytes,
                                         std::span<const GltfUriRewrite> rewrites)
    -> Result<std::vector<std::byte>>;
} // namespace duct::asset_manifest_io
