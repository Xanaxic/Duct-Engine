#pragma once

#include <cstddef>

namespace duct::render_pipeline_forward {

struct ForwardPipelineFrameDiagnostics {
    std::size_t allowedNoEnvironmentUseCount = 0;
};

} // namespace duct::render_pipeline_forward
