#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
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
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::render {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // overlay frame context carries aligned matrices
#endif

struct RenderOverlayFrameContext {
    frame_graph::FrameGraph& frameGraph;
    RenderGraphBindingIdentity expectedIdentity{};
    std::optional<RenderColorGraphBinding> sceneColor{};
    std::optional<RenderDepthGraphBinding> sceneDepth{};
    std::optional<RenderColorGraphBinding> displayColor{};
    std::optional<ObjectMaskBindings> objectMask{};
    std::uint32_t frameSlot = 0;
    std::uint32_t framesInFlight = 0;
    math::float4x4 viewMatrix = math::float4x4::Identity();
    math::float4x4 projectionMatrix = math::float4x4::Identity();
    math::float4x4 viewProjectionMatrix = math::float4x4::Identity();
    math::float3 cameraPosition{};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

enum class RenderOverlayPhase : std::uint8_t {
    SceneColorBeforeTonemap,
    ViewportColorAfterTonemap,
};

class RenderOverlayPass {
  public:
    virtual ~RenderOverlayPass() = default;

    [[nodiscard]] virtual auto Build(RenderOverlayFrameContext& context, RenderOverlayPhase phase)
        -> Result<void> = 0;
};

struct RenderOverlayPassDesc {
    std::string id;
    std::vector<RenderOverlayPhase> phases{RenderOverlayPhase::SceneColorBeforeTonemap};
    bool readsSceneDepth = true;
    bool writesSceneColor = true;
    bool readsViewportColor = false;
    bool writesViewportColor = false;
    std::shared_ptr<RenderOverlayPass> pass{};
};

struct RenderOverlaySetDesc {
    std::vector<RenderOverlayPassDesc> passes;
};

} // namespace duct::render
