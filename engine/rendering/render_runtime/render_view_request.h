#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/scene/components/camera_view.h"

#include <optional>
#include <variant>

namespace duct::render_runtime {

struct RenderViewEcsCamera {};

struct RenderViewExternalCamera {
    scene::SceneCameraView view{};
};

using RenderViewCamera = std::variant<RenderViewEcsCamera, RenderViewExternalCamera>;

struct RenderRuntimeEnvironmentOverride {
    core::AssetId environmentAssetId{};
    bool drawSkybox = false;
};

struct RenderViewRequest {
    render::RenderOutputId outputId{};
    render::RenderFrameKind frameKind = render::RenderFrameKind::Scene;
    RenderViewCamera camera{};
    render::RenderExtent2D extent{};
    rhi::ClearColor clearColor{};
    std::optional<RenderRuntimeEnvironmentOverride> environmentFallback{};
    render::ObjectMaskRequest objectMask{};
};

} // namespace duct::render_runtime
