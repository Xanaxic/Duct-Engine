#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>
#include <span>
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
    frame_graph::ResourceHandle viewportColorResource = frame_graph::kInvalidResourceHandle;
    rhi::Format sceneColorFormat = rhi::Format::Undefined;
    rhi::Format sceneDepthFormat = rhi::Format::Undefined;
    rhi::Format viewportColorFormat = rhi::Format::Undefined;
    std::uint32_t viewportWidth = 0;
    std::uint32_t viewportHeight = 0;
    std::uint32_t frameSlot = 0;
    std::uint32_t framesInFlight = 0;
    math::float4x4 viewMatrix = math::float4x4::Identity();
    math::float4x4 projectionMatrix = math::float4x4::Identity();
    math::float4x4 viewProjectionMatrix = math::float4x4::Identity();
    math::float3 cameraPosition{};
};

enum class RenderOverlayMeshKind : std::uint8_t {
    StaticMesh,
    Other,
};

enum class RenderOverlaySurfaceCoverage : std::uint8_t {
    Opaque,
    AlphaTest,
    Transparent,
};

struct RenderOverlayMeshDraw {
    core::SceneEntityId sourceSceneEntity{};
    RenderOverlayMeshKind kind = RenderOverlayMeshKind::Other;
    RenderOverlaySurfaceCoverage coverage = RenderOverlaySurfaceCoverage::Opaque;
    rhi::BufferHandle vertexBuffer{};
    rhi::BufferHandle indexBuffer{};
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t vertexOffset = 0;
    math::float4x4 worldFromLocal = math::float4x4::Identity();
};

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
