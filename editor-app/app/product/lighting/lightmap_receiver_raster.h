#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/double3.h"
#include "engine/core/math/vec2.h"
#include "engine/rendering/render_runtime/ray_bake_scene_layout.h"

#include <array>
#include <atomic>
#include <string>
#include <vector>

namespace duct::editor {

struct alignas(16) TexelWorkItem {
    render_runtime::BakeUint4 position;  // Scene-relative P, primitive ID.
    render_runtime::BakeUint4 geometric; // Ng, receiver ordinal.
    render_runtime::BakeUint4 shading;   // Nref, chart.
    render_runtime::BakeUint4 sample;    // Footprint (m), coverage/twin, barycentric w1/w2.
};
static_assert(sizeof(TexelWorkItem) == 64 && alignof(TexelWorkItem) == 16);

struct ReceiverRasterVertex {
    math::double3 position, normal;
    math::float2 uv;
};

struct ReceiverRasterTriangle {
    std::array<ReceiverRasterVertex, 3> vertices;
    math::double3 ng;
    double worldArea, uvArea;
    std::uint32_t receiver, primitive, chart = 0;
    std::uint32_t coverage = 1;
};

struct LightmapRasterRect {
    std::uint32_t x, y, width, height;
};

struct LightmapRasterBlock {
    std::vector<TexelWorkItem> texels;
    std::uint64_t covered = 0;
    bool guardOverlap = false;
};

class LightmapReceiverRaster {
  public:
    [[nodiscard]] static auto Build(std::vector<ReceiverRasterTriangle> triangles,
                                    std::uint32_t edge, std::string diagnostic,
                                    const std::atomic_bool& cancelled)
        -> Result<LightmapReceiverRaster>;
    [[nodiscard]] auto Rasterize(LightmapRasterRect rect, const std::atomic_bool& cancelled) const
        -> Result<LightmapRasterBlock>;

  private:
    struct Node {
        std::uint32_t x0, y0, x1, y1;
        std::uint32_t first, count, right;
    };
    std::vector<ReceiverRasterTriangle> triangles_;
    std::vector<std::uint32_t> order_;
    std::vector<Node> nodes_;
    std::string diagnostic_;
    std::uint32_t edge_ = 0;
};

} // namespace duct::editor
