#pragma once

#include "engine/core/identity/asset_id.h"

namespace duct::render_pipeline_forward {

struct EnvironmentOverride {
    core::AssetId environmentAssetId{};
    bool drawSkybox = false;
};

} // namespace duct::render_pipeline_forward
