#pragma once

#include "cube_radiance.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"

#include <atomic>

namespace duct::render_assets {

// Validate the source and allocate all six faces and mips before submitting face jobs.
[[nodiscard]] auto PrepareReflectionCube(const CubeRadiance& source,
                                         resource::ReflectionProbeResourceDesc metadata)
    -> Result<resource::ReflectionProbeResourceDesc>;

// Fill exactly one face of a prepared cube. Distinct faces may run concurrently; the owner
// waits for every face before exposing the cube. No partial result is publishable.
[[nodiscard]] auto PrefilterReflectionFace(const CubeRadiance& source, std::uint32_t face,
                                           resource::ReflectionProbeResourceDesc& output,
                                           std::uint32_t sampleCount,
                                           const std::atomic_bool& cancelled) -> Result<void>;

} // namespace duct::render_assets
