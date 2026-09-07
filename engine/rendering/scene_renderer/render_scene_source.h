#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/scene_renderer/render_scene_frame.h"
#include "engine/scene/components/camera_view.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <variant>

namespace duct::ecs {
class System;
class World;
} // namespace duct::ecs

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::scene {
class ComputeWorldTransforms;
class SceneWorld;
} // namespace duct::scene

namespace duct::scene_renderer {

enum class RenderSceneCameraMode : std::uint8_t {
    EcsWorldCamera = 0,
    ExternalSceneCameraView,
};

struct RenderSceneSourceDesc {
    duct::ecs::World* world = nullptr;
    duct::scene::SceneWorld* sceneWorld = nullptr;
    duct::scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    duct::ecs::System* cameraSystem = nullptr;
    duct::jobs::JobSystem* jobSystem = nullptr;
    duct::io::VFS* vfs = nullptr;
    duct::resource::AssetRegistry* assetRegistry = nullptr;
    duct::resource::ResourceRegistry* resourceRegistry = nullptr;
    RenderSceneCameraMode cameraMode = RenderSceneCameraMode::EcsWorldCamera;
};

struct EcsCameraRequest {};

struct ExternalCameraRequest {
    duct::scene::SceneCameraView view{};
};

using RenderSceneCameraInput = std::variant<EcsCameraRequest, ExternalCameraRequest>;

struct RenderSceneEnvironmentFallback {
    duct::core::AssetId environmentAssetId{};
    bool drawSkybox = false;
};

struct RenderSceneCaptureRequest {
    render::RenderFrameSerial serial{};
    render::RenderOutputId outputId{};
    render::RenderFrameKind frameKind = render::RenderFrameKind::Scene;
    render::RenderExtent2D extent{};
    RenderSceneCameraInput camera{};
    std::optional<RenderSceneEnvironmentFallback> environmentFallback{};
};

class RenderSceneSource {
  public:
    static auto Create(const RenderSceneSourceDesc& desc)
        -> Result<std::unique_ptr<RenderSceneSource>>;

    ~RenderSceneSource();

    RenderSceneSource(const RenderSceneSource&) = delete;
    auto operator=(const RenderSceneSource&) -> RenderSceneSource& = delete;

    [[nodiscard]] auto CameraMode() const noexcept -> RenderSceneCameraMode;
    auto Capture(const RenderSceneCaptureRequest& request) -> Result<void>;
    auto ReadFrame(render::RenderFrameSerial serial) const
        -> Result<std::reference_wrapper<const RenderSceneFrame>>;
    void InvalidateFrame() noexcept;

  private:
    struct Impl;
    explicit RenderSceneSource(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::scene_renderer
