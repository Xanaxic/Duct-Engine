#include "render_metrics.h"

namespace duct::scene_renderer {

void RenderMetrics::Reset() noexcept {
    *this = {};
}

} // namespace duct::scene_renderer
