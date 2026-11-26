#pragma once

#include "engine/core/error/result.h"

#include <functional>

namespace duct::editor {
class LightingBake;
}
namespace duct::frame_graph {
class Graph;
}
namespace duct::scene {
struct CameraView;
}
namespace duct::tests::rendering {
class ForwardGpuScene;
struct GpuWindowTestContext;

// Drive the same product frame and retirement path as the Forward integration fixture.
[[nodiscard]] auto
DrawIrradianceProductFrame(GpuWindowTestContext& context, ForwardGpuScene& scene,
                           const duct::scene::CameraView& camera, editor::LightingBake& bake,
                           const std::function<Result<void>(frame_graph::Graph&)>& inspect = {})
    -> Result<void>;
} // namespace duct::tests::rendering
