#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::render {

struct RenderOverlayFrameContext {
    frame_graph::FrameGraph& frameGraph;
    frame_graph::ResourceHandle sceneColorResource = frame_graph::kInvalidResourceHandle;
    frame_graph::ResourceHandle sceneDepthResource = frame_graph::kInvalidResourceHandle;
    rhi::Format sceneColorFormat = rhi::Format::Undefined;
    rhi::Format sceneDepthFormat = rhi::Format::Undefined;
    std::uint32_t viewportWidth = 0;
    std::uint32_t viewportHeight = 0;
    math::float4x4 viewMatrix = math::float4x4::Identity();
    math::float4x4 projectionMatrix = math::float4x4::Identity();
    math::float4x4 viewProjectionMatrix = math::float4x4::Identity();
    math::float3 cameraPosition{};
};

class RenderOverlayPass {
  public:
    virtual ~RenderOverlayPass() = default;

    [[nodiscard]] virtual auto Build(RenderOverlayFrameContext& context) -> Result<void> = 0;
};

enum class RenderOverlayPhase : std::uint8_t {
    SceneColorBeforeTonemap,
};

struct RenderOverlayPassDesc {
    std::string id;
    RenderOverlayPhase phase = RenderOverlayPhase::SceneColorBeforeTonemap;
    bool readsSceneDepth = true;
    bool writesSceneColor = true;
    std::shared_ptr<RenderOverlayPass> pass{};
};

struct RenderOverlaySetDesc {
    std::vector<RenderOverlayPassDesc> passes;
};

} // namespace duct::render
