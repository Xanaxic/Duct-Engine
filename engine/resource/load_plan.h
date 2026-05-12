#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/error/result.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_load_request.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace duct::resource {

struct LoadNode {
    ResourceLoadRequest request;
    ManifestAssetKind kind = ManifestAssetKind::Unknown;
    std::uint32_t slot = 0;
    std::string vfsPath;
    std::vector<std::size_t> dependsOn;
    std::vector<std::size_t> dependedBy;
};

struct LoadBatch {
    std::vector<std::size_t> nodeIndices;
};

struct LoadPlan {
    duct::core::AssetId rootMeshAssetId{};
    std::vector<LoadNode> nodes;
    std::vector<LoadBatch> batches;
};

[[nodiscard]] auto BuildLoadPlan(const ManifestMountResult& mountResult) -> Result<LoadPlan>;

} // namespace duct::resource
