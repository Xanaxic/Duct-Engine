#pragma once

#include "engine/camera/camera_system.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace duct::tests::rendering::runtime_fixture {

inline constexpr duct::render::OwnerThreadToken kTestRenderOwner{1};

[[nodiscard]] auto MakeOutputSet() -> duct::render::OutputSetDesc;

struct RuntimePipelineRegistration {
    duct::render_runtime::PipelineRegistry registry;
};

[[nodiscard]] auto CreateForwardPipelineRegistration() -> duct::Result<RuntimePipelineRegistration>;

void SelectForwardPipeline(duct::render_runtime::CreateDesc& desc,
                           const RuntimePipelineRegistration& registration);

void MountEnvironmentTestResources(duct::io::VFS& vfs,
                                   duct::resource::AssetRegistry& assetRegistry);

void MountPreviewSampleAssets(duct::io::VFS& vfs, duct::resource::AssetRegistry& assetRegistry);

[[nodiscard]] auto MakeActiveCameraView() -> duct::scene::CameraView;

[[nodiscard]] auto MakeEcsViewRequest(std::uint32_t width = 1280, std::uint32_t height = 720)
    -> duct::render_runtime::ViewRequest;

[[nodiscard]] auto MakeExternalViewRequest(duct::scene::CameraView view = MakeActiveCameraView(),
                                           std::uint32_t width = 1280, std::uint32_t height = 720)
    -> duct::render_runtime::ViewRequest;

[[nodiscard]] auto MakePreviewEnvironmentFallback() -> duct::render_runtime::EnvironmentOverride;

[[nodiscard]] auto MakePreviewClearColor() -> duct::rhi::ClearColor;

[[nodiscard]] auto FindPassIndexByName(const duct::frame_graph::CompilePlan& plan,
                                       std::string_view name) -> std::uint32_t;

[[nodiscard]] auto CountPassesByName(const duct::frame_graph::CompilePlan& plan,
                                     std::string_view name) -> std::size_t;

[[nodiscard]] auto MakeViewOutputs(const std::vector<duct::render_runtime::ViewRequest>& views)
    -> duct::render::OutputSetDesc;
[[nodiscard]] auto MakeOppositeViews() -> std::vector<duct::render_runtime::ViewRequest>;

struct SceneRuntimeHarness {
    duct::tests::rendering::MockDevice device;
    duct::io::VFS vfs;
    duct::resource::Registry resources;
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::World sceneWorld;
    duct::scene::ComputeWorldTransforms transforms;
    duct::camera::CameraSystem cameraSystem;
    duct::jobs::JobSystem jobs;
    std::optional<duct::gpu_runtime::Runtime> gpuRuntime;
    std::optional<duct::shader::Library> library;
    RuntimePipelineRegistration pipelines;
    std::unique_ptr<duct::render_runtime::Instance> runtime;
    std::optional<duct::render::FrameLifecycle> lifecycle;

    SceneRuntimeHarness()
        : resources(vfs), sceneWorld(world), transforms(world), cameraSystem(world) {
        // The mounted engine environment contains BC6H env/prefilter segments.
        device.SetTextureCompressionSupport(true);
    }

    [[nodiscard]] auto CreateRuntime(bool mountEnvironment,
                                     duct::render::IFrameRetirementWaiter* waiter = nullptr,
                                     duct::render_runtime::ViewportOutput output =
                                         duct::render_runtime::ViewportOutput::Swapchain) -> bool;

    [[nodiscard]] auto CreateRuntimeFromRegistry(duct::render_runtime::PipelineRegistry& registry,
                                                 duct::render::PipelineId pipelineId,
                                                 bool mountEnvironment,
                                                 duct::render::CapabilityReport capabilities = {})
        -> bool;

    [[nodiscard]] auto BeginSceneFrame(duct::render::OutputSetDesc outputSet = MakeOutputSet())
        -> duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>;

    [[nodiscard]] auto SubmitRecordedFrame(duct::render::FrameToken& token,
                                           duct::rhi::FrameResourceContext frame)
        -> duct::Result<duct::rhi::GpuProgressValue>;

    void Shutdown();
};

} // namespace duct::tests::rendering::runtime_fixture
