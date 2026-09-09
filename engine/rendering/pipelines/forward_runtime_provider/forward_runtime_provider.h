#pragma once

#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"

#include <memory>

namespace duct::render_pipeline_forward_runtime {

[[nodiscard]] auto CreateForwardRuntimeProvider()
    -> std::unique_ptr<render_runtime::PipelineProvider>;

} // namespace duct::render_pipeline_forward_runtime
