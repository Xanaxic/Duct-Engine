#pragma once

#include "engine/core/math/mat4.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace duct::render {

// Owner-thread exchange between a cube capture and its Forward frame. The capture owns the GPU
// handles and commits progress only after submission; Forward owns the plan and records a batch.
struct ReflectionShadowCapture {
    struct Batch {
        std::uint32_t faces = 0;
        std::uint32_t totalFaces = 0;
    };
    std::array<math::float4x4, 6> viewProjections;
    math::float4x4 projection;
    math::float3 position;
    Extent2D extent;
    std::string inputRevision;
    std::size_t probeIndex = 0;
    rhi::TextureHandle atlas;
    rhi::TimestampQueryPoolHandle timer;
    std::optional<Batch> recording;
    std::uint32_t submittedFaces = 0;
    std::uint32_t batchLimit = 4;
    bool strictBudget = false;
    bool atlasInitialized = false;
    bool prepared = false;
};

} // namespace duct::render
