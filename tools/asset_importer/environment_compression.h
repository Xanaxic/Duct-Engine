#pragma once

#include <atomic>

#include "engine/core/error/result.h"
#include "engine/resource/resource_types/environment_resource.h"

namespace duct::jobs {
class JobSystem;
}

namespace duct::asset_importer {

// Immutable FP16 input stays alive until all BC6H block-row jobs have joined.
// Stripes preserve face/mip order and irradiance is unchanged.
[[nodiscard]] auto CompressEnvironment(const resource::EnvironmentResource& source,
                                       jobs::JobSystem& jobs, const std::atomic_bool& cancelled)
    -> Result<resource::EnvironmentResource>;

} // namespace duct::asset_importer
