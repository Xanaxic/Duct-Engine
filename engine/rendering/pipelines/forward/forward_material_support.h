#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_types/material_resource.h"

namespace duct::render_pipeline_forward {

[[nodiscard]] auto ValidateForwardStandardPBRMaterial(const resource::MaterialResource& material)
    -> Result<void>;

} // namespace duct::render_pipeline_forward
