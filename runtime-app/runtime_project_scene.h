#pragma once

#include "engine/core/error/result.h"

namespace duct::app {
struct EngineContext;
}

namespace duct::config {
struct EngineConfig;
}

namespace duct::runtime {

// Scene resources are held by the runtime world. The world must outlive rendering and release its
// mounted lightmap and scene resources on the Registry owner thread before Registry teardown.
[[nodiscard]] auto PrepareProjectScene(app::EngineContext& engine,
                                       const config::EngineConfig& config) -> Result<void>;

} // namespace duct::runtime
