#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_graph_semantics.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace duct::frame_graph {
class Graph;
} // namespace duct::frame_graph

namespace duct::render {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // overlay frame context carries aligned matrices
#endif

struct OverlayFrameContext {
    frame_graph::Graph& frameGraph;
    GraphBindingIdentity expectedIdentity{};
    std::optional<ColorGraphBinding> sceneColor{};
    std::optional<DepthGraphBinding> sceneDepth{};
    std::optional<ColorGraphBinding> displayColor{};
    std::optional<ObjectMaskBindings> objectMask{};
    std::uint32_t frameSlot = 0;
    std::uint32_t framesInFlight = 0;
    std::uint32_t viewIndex = 0;
    std::uint32_t viewCount = 1;
    math::float4x4 viewMatrix = math::float4x4::Identity();
    math::float4x4 projectionMatrix = math::float4x4::Identity();
    math::float4x4 viewProjectionMatrix = math::float4x4::Identity();
    math::float3 cameraPosition{};
    math::float2
        sceneDepthJitterUv{}; // Raster offset in logical Y-down UV; overlays use the stable grid.
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

enum class OverlayPhase : std::uint8_t {
    SceneColorBeforeTonemap,
    ViewportColorAfterTonemap,
};

class OverlayPass {
  public:
    virtual ~OverlayPass() = default;

    [[nodiscard]] virtual auto Build(OverlayFrameContext& context, OverlayPhase phase)
        -> Result<void> = 0;
};

struct OverlayPassDesc {
    std::string id;
    std::vector<OverlayPhase> phases{OverlayPhase::SceneColorBeforeTonemap};
    bool readsSceneDepth = true;
    bool writesSceneColor = true;
    bool readsViewportColor = false;
    bool writesViewportColor = false;
    std::shared_ptr<OverlayPass> pass{};
};

struct OverlaySetDesc {
    std::vector<OverlayPassDesc> passes;
};

} // namespace duct::render
