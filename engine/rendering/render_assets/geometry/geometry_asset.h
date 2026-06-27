#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_types/mesh_resource.h"

namespace duct::render_assets::geometry {

struct GeometryBackendSupport {
    bool staticPbr = true;
    bool skinning = false;
    bool morphTargets = false;
    bool meshlets = false;
};

[[nodiscard]] auto ForwardTraditionalGeometrySupport() noexcept -> GeometryBackendSupport;

[[nodiscard]] auto ValidateGeometryBackendCompatibility(
    const resource::MeshResource& mesh,
    const GeometryBackendSupport& support = ForwardTraditionalGeometrySupport()) -> Result<void>;

} // namespace duct::render_assets::geometry
