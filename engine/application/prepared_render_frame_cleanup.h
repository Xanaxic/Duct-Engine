#pragma once

#include "engine/core/error/error.h"
#include "engine/core/error/result.h"
#include "engine/rendering/render_core/render_ids.h"

#include <string_view>
#include <vector>

namespace duct::render {
class RenderFrameLifecycle;
}

namespace duct::app::detail {

// Completes ownership cleanup for a prepared frame after no GPU submission occurred. Failures must
// be supplied in execution order so the first remains the root and later failures stay related.
[[nodiscard]] auto CompletePreparedRenderFrameAbort(render::RenderFrameLifecycle& lifecycle,
                                                    render::RenderFrameSerial serial,
                                                    std::vector<Error> subordinateFailures,
                                                    std::string_view ownerName) -> Result<void>;

} // namespace duct::app::detail
