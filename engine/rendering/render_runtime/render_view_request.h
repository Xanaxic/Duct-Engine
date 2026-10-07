#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/scene/components/camera_view.h"

#include <optional>
#include <variant>
#include <vector>

namespace duct::render_runtime {

struct ViewEcsCamera {};

struct ViewExternalCamera {
    scene::CameraView view{};
};

using ViewCamera = std::variant<ViewEcsCamera, ViewExternalCamera>;

struct EnvironmentOverride {
    core::AssetId environmentAssetId{};
    bool drawSkybox = false;
};

struct ViewRequest {
    render::OutputId outputId{};
    render::FrameKind frameKind = render::FrameKind::Scene;
    ViewCamera camera{};
    render::Extent2D extent{};
    rhi::ClearColor clearColor{};
    std::optional<EnvironmentOverride> environmentFallback{};
    render::ObjectMaskRequest objectMask{};
    std::vector<core::SceneEntityId> hiddenSceneEntityIds{};
};

} // namespace duct::render_runtime
