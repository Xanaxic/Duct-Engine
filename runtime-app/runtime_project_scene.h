#pragma once

#include "engine/core/error/result.h"

namespace duct::app {
struct EngineContext;
}

namespace duct::config {
struct EngineConfig;
}

namespace duct::runtime {

[[nodiscard]] auto PrepareProjectScene(app::EngineContext& engine,
                                       const config::EngineConfig& config) -> Result<void>;

} // namespace duct::runtime
