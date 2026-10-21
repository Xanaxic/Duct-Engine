#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_types/environment_resource.h"

namespace duct::jobs {
class JobSystem;
}

namespace duct::asset_importer {

// Immutable FP16 input stays alive until all face/mip jobs have joined. Irradiance is unchanged.
[[nodiscard]] auto CompressEnvironment(const resource::EnvironmentResource& source,
                                       jobs::JobSystem& jobs)
    -> Result<resource::EnvironmentResource>;

} // namespace duct::asset_importer
