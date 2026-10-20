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

// One complete GGX stage, always recomputed from the same unfiltered HDR input. N-dependent
// Hammersley samples are not accumulated across stages. Run on the shared jobs budget.
[[nodiscard]] auto
PrefilterReflectionCube(const CubeRadiance& source, resource::ReflectionProbeResourceDesc metadata,
                        std::uint32_t sampleCount, const std::atomic_bool& cancelled)
    -> Result<resource::ReflectionProbeResourceDesc>;

} // namespace duct::render_assets
