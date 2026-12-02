#pragma once

#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/material_texture_source.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/gpu_test_helpers.h"

#include <gtest/gtest.h>

namespace duct::tests::rendering {

// Owns the scene and Forward services for GPU scenarios. The GPU window context must outlive
// this fixture. Runtime shutdown precedes lifecycle, jobs, shader and scene destruction even
// when a test assertion returns early.
class ForwardGpuScene {
  public:
    ForwardGpuScene() = default;
    ~ForwardGpuScene() {
        const auto stopped = Shutdown();
        EXPECT_TRUE(stopped.IsOk());
    }

    ForwardGpuScene(const ForwardGpuScene&) = delete;
    auto operator=(const ForwardGpuScene&) -> ForwardGpuScene& = delete;

    [[nodiscard]] auto Start(GpuWindowTestContext& gpu, const std::filesystem::path& shaderRoot,
                             const render_runtime::CreateOptions& options,
                             render::OwnerThreadToken owner,
                             camera::CameraSystem* cameraSystem = nullptr,
                             config::TemporalAntiAliasingConfig temporalAntiAliasing = {},
                             std::unique_ptr<resource::MaterialTextureReader> textureReader = {})
        -> Result<void> {
        DUCT_TRY(jobs_.Initialize(jobs::JobSystemDesc{}));
        textureReader_ = std::move(textureReader);
        DUCT_TRY_ASSIGN(auto shaders, shader::Library::LoadFromPackageRoot(shaderRoot));
        shaderLibrary.emplace(std::move(shaders));
        DUCT_TRY(
            pipelines_.Register(render_pipeline_forward_runtime::CreateForwardRuntimeProvider()));
        DUCT_TRY_ASSIGN(auto frames,
                        render::FrameLifecycle::Create({
                            .framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1},
                            .backPressurePolicy = render::FrameBackPressurePolicy::RejectWhenUnsafe,
                            .ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread,
                            .ownerToken = owner,
                        }));
        lifecycle = std::make_unique<render::FrameLifecycle>(std::move(frames));
        DUCT_TRY_ASSIGN(runtime,
                        render_runtime::Instance::Create({
                            .context =
                                {
                                    .rhiDevice = gpu.device.get(),
                                    .primaryPresentationTarget = gpu.primaryPresentationTarget,
                                    .gpuRuntime = gpu.gpuRuntime.get(),
                                    .vfs = &vfs,
                                    .assetRegistry = &assets,
                                    .resourceRegistry = &resources,
                                    .world = &world,
                                    .sceneWorld = &scene,
                                    .computeWorldTransforms = &transforms_,
                                    .cameraSystem = cameraSystem,
                                    .jobSystem = &jobs_,
                                    .materialTextureReader = textureReader_.get(),
                                },
                            .shaderLibrary = *shaderLibrary,
                            .options = options,
                            .pipelineId = render_pipeline_forward::kRenderPipelineId,
                            .pipelineRegistry = &pipelines_,
                            .temporalAntiAliasing = temporalAntiAliasing,
                        }));
        return runtime->BindFrameLifecycle(*lifecycle);
    }

    [[nodiscard]] auto Shutdown() -> Result<void> {
        if (runtime) {
            runtime->Shutdown();
            runtime.reset();
        }
        textureReader_.reset();
        return jobs_.Shutdown();
    }

    [[nodiscard]] auto Jobs() noexcept -> jobs::JobSystem& { return jobs_; }

    io::VFS vfs;
    resource::AssetRegistry assets;
    resource::Registry resources{vfs};
    ecs::World world;
    scene::World scene{world};

  private:
    scene::ComputeWorldTransforms transforms_{world};
    jobs::JobSystem jobs_;
    std::unique_ptr<resource::MaterialTextureReader> textureReader_;
    render_runtime::PipelineRegistry pipelines_;

  public:
    std::optional<shader::Library> shaderLibrary;
    std::unique_ptr<render::FrameLifecycle> lifecycle;
    std::unique_ptr<render_runtime::Instance> runtime;
};

} // namespace duct::tests::rendering
