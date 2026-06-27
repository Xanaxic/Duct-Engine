#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/scene/components/camera_view.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace duct::camera {
class CameraSystem;
} // namespace duct::camera

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::frame_graph {
class FrameGraph;
} // namespace duct::frame_graph

namespace duct::gpu {
class GPUResourceBridge;
} // namespace duct::gpu

namespace duct::io {
class VFS;
} // namespace duct::io

namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::scene {
class ComputeWorldTransforms;
class SceneWorld;
} // namespace duct::scene

namespace duct::render_runtime {

struct SceneRuntimeContext {
    platform::Window* window = nullptr;
    rhi::RHIDevice* rhiDevice = nullptr;
    gpu::GPUResourceBridge* gpuBridge = nullptr;
    io::VFS* vfs = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    ecs::World* world = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    camera::CameraSystem* cameraSystem = nullptr;
    jobs::JobSystem* jobSystem = nullptr;
};

struct SceneFrameGraphContext {
    SceneRuntimeContext runtime;
    frame_graph::FrameGraph& frameGraph;
    std::optional<rhi::FrameResourceContext> frameResource;
};

/// Where MigrationScenePreview's tonemap pass writes its LDR output.
enum class SceneViewportOutput : std::uint8_t {
    Swapchain =
        0, ///< Tonemap straight to the swapchain (Present). Default; used by runtime "scene" mode.
    ViewportTexture, ///< Tonemap into an owned LDR ViewportColor texture (ShaderRead) for editor
                     ///< compositing.
};

enum class ScenePreviewCameraSource : std::uint8_t {
    EcsWorldCamera = 0,
    ExternalSceneCameraView,
};

struct ScenePreviewCreateOptions {
    SceneViewportOutput output = SceneViewportOutput::Swapchain;
    bool bootstrapSampleScene = true;
    ScenePreviewCameraSource cameraSource = ScenePreviewCameraSource::EcsWorldCamera;
};

// RF-02 migration-only rendering-layer scene preview owner.
//
// Application/editor code may adapt into this class, but shader/pipeline/sky/tonemap/GPU cache
// ownership lives here until RF-05 replaces the migration implementation with final pipeline
// runtime ownership.
class MigrationScenePreview final {
  public:
    static auto Create(SceneRuntimeContext& context, const std::string& shaderDir,
                       ScenePreviewCreateOptions options = {})
        -> Result<std::unique_ptr<MigrationScenePreview>>;

    ~MigrationScenePreview();

    MigrationScenePreview(const MigrationScenePreview&) = delete;
    auto operator=(const MigrationScenePreview&) -> MigrationScenePreview& = delete;
    MigrationScenePreview(MigrationScenePreview&&) noexcept = default;
    auto operator=(MigrationScenePreview&&) noexcept -> MigrationScenePreview& = default;

    [[nodiscard]] auto Name() const noexcept -> std::string_view;
    auto Tick(SceneRuntimeContext& runtime) -> Result<void>;
    auto BuildFrameGraph(SceneFrameGraphContext& context) -> Result<void>;
    void OnFramebufferResized(SceneRuntimeContext& runtime, std::uint32_t width,
                              std::uint32_t height);
    void Shutdown(SceneRuntimeContext& runtime);

    /// The LDR ViewportColor texture the tonemap pass writes when created in
    /// ViewportTexture mode. Returns an invalid handle in Swapchain mode.
    [[nodiscard]] auto GetViewportColor() const noexcept -> rhi::TextureHandle;
    [[nodiscard]] auto GetViewportColorWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetViewportColorFormat() const noexcept -> rhi::Format;
    [[nodiscard]] auto GetViewportColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle;

    /// Override the offscreen render resolution (SceneColor / SceneDepth /
    /// ViewportColor) so it follows an editor viewport panel instead of the
    /// swapchain extent. Zero width or height is rejected. The swapchain pass is
    /// unaffected — only the offscreen targets the editor samples into a panel.
    /// Used by the editor render path in ViewportTexture mode; runtime "scene"
    /// mode never sets this, so its behaviour is unchanged.
    auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height) -> Result<void>;

    /// Submit the editor-owned camera snapshot for the next Tick() in
    /// ExternalSceneCameraView mode. It is a per-frame input: Tick() consumes
    /// and clears it so stale editor camera state cannot become a hidden
    /// persistent fallback.
    auto SetExternalCameraView(const scene::SceneCameraView& view) -> Result<void>;

    /// Clear a previously set viewport render-size override, reverting the
    /// offscreen targets to follow the swapchain extent.
    void ClearViewportRenderSize() noexcept;

    MigrationScenePreview() noexcept;

  private:
    struct Impl;
    friend auto RegisterPreviewScene(Impl& impl) -> Result<void>;
    void DestroyImpl() noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::render_runtime
