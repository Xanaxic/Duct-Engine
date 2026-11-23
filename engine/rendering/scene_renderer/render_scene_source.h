#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/render_core/render_output_surface.h"
#include "engine/rendering/render_core/render_runtime_contract.h"
#include "engine/rendering/scene_renderer/render_scene_frame.h"
#include "engine/scene/components/camera_view.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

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
class Registry;
} // namespace duct::resource

namespace duct::scene {
class ComputeWorldTransforms;
class World;
} // namespace duct::scene

namespace duct::scene_renderer {

struct RenderSceneWorldDesc {
    duct::ecs::World* world = nullptr;
    duct::scene::World* sceneWorld = nullptr;
    duct::scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    duct::ecs::System* cameraSystem = nullptr;
};

struct RenderSceneSourceDesc {
    RenderSceneWorldDesc mainWorld{};
    duct::jobs::JobSystem* jobSystem = nullptr;
    duct::io::VFS* vfs = nullptr;
    duct::resource::AssetRegistry* assetRegistry = nullptr;
    duct::resource::Registry* resourceRegistry = nullptr;
};

struct EcsCameraRequest {};

struct ExternalCameraRequest {
    duct::scene::CameraView view{};
};

using RenderSceneCameraInput = std::variant<EcsCameraRequest, ExternalCameraRequest>;

struct RenderSceneEnvironmentFallback {
    duct::core::AssetId environmentAssetId{};
    bool drawSkybox = false;
};

struct RenderSceneCaptureRequest {
    render::FrameSerial serial{};
    render::WorldId worldId{};
    render::OutputId outputId{};
    render::FrameKind frameKind = render::FrameKind::Scene;
    render::Extent2D extent{};
    RenderSceneCameraInput camera{};
    render::ExposureHistoryContext exposureContext{};
    std::optional<RenderSceneEnvironmentFallback> environmentFallback{};
    std::span<const core::SceneEntityId> hiddenSceneEntityIds{};
    bool captureReflectionRadiance = false;
    bool captureIrradiance = false;
    std::span<const core::SceneEntityId> reflectionProbePreviews{};
    std::shared_ptr<const std::vector<RenderReflectionProbe>> reflectionPreview;
    std::shared_ptr<const RenderIrradianceVolume> irradiancePreview;
};

class RenderSceneSource {
  public:
    static auto Create(const RenderSceneSourceDesc& desc)
        -> Result<std::unique_ptr<RenderSceneSource>>;

    ~RenderSceneSource();

    RenderSceneSource(const RenderSceneSource&) = delete;
    auto operator=(const RenderSceneSource&) -> RenderSceneSource& = delete;

    [[nodiscard]] auto MainWorldId() const noexcept -> render::WorldId;
    [[nodiscard]] auto HasWorld(render::WorldId id) const noexcept -> bool;
    [[nodiscard]] auto AttachWorld(const RenderSceneWorldDesc& desc) -> Result<render::WorldId>;
    [[nodiscard]] auto DetachWorld(render::WorldId id) -> Result<void>;
    auto Capture(const std::vector<RenderSceneCaptureRequest>& requests) -> Result<void>;
    auto ReadFrame(render::FrameSerial serial, const render::OutputId& outputId) const
        -> Result<std::reference_wrapper<const RenderSceneFrame>>;
    void InvalidateFrame() noexcept;

  private:
    struct Impl;
    explicit RenderSceneSource(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::scene_renderer
