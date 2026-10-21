#pragma once

#include "engine/core/math/vec4.h"
#include "engine/resource/resource_types/environment_resource.h"

#include <atomic>
#include <vector>

namespace duct::jobs {
class JobSystem;
}
namespace duct::render_assets {

struct EquirectangularRadiance {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<math::float4> pixels;
};
struct EnvironmentConvolutionParameters {
    std::uint32_t envSize = 1024;
    std::uint32_t irradianceSize = 32;
    std::uint32_t irradianceSamples = 128;
    std::uint32_t prefilterSize = 256;
    std::uint32_t prefilterSamples = 64;
};
// Linear HDR input; output is face-major FP16. All shared jobs join before return.
[[nodiscard]] auto ConvolveEnvironment(const EquirectangularRadiance& source,
                                       const EnvironmentConvolutionParameters& parameters,
                                       jobs::JobSystem& jobs, const std::atomic_bool& cancelled)
    -> Result<resource::EnvironmentResourceDesc>;

} // namespace duct::render_assets
