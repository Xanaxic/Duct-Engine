#pragma once

#include "engine/core/config/engine_config.h"
#include "engine/core/error/result.h"
#include "engine/platform/platform.h"
#include "engine/rendering/rhi/rhi_config.h"

namespace duct::app::detail {

/// Application-owned translation from persisted Core vocabulary to the two downstream contracts
/// that must agree for one product window/device creation path.
struct RenderingBackendSelection final {
    platform::WindowSurfaceIntent windowSurfaceIntent;
    rhi::Backend rhiBackend;
};

[[nodiscard]] auto ResolveRenderingBackendSelection(config::RenderingBackend backend)
    -> Result<RenderingBackendSelection>;

} // namespace duct::app::detail
