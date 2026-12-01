#pragma once

// Internal header shared between application.cpp and game_loop.cpp.
// NOT part of the public API.

#include "engine/application/application.h"
#include "engine/application/gpu_frame_timer.h"

#include "engine/application/application_worlds.h"
#include "engine/application/engine_context.h"
#include "engine/application/memory_sampling.h"
#include "engine/application/pipeline_cache_file.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/material_texture_source.h"
#include "engine/resource/resource_registry.h"

#include <chrono>
#include <memory>
#include <optional>
#include <string>

namespace duct::app {

struct ApplicationRuntimeState {
    ~ApplicationRuntimeState() {
        if (worlds.playSession)
            (void)worlds.playSession->runtime.sceneWorld.SetLightmaps(nullptr);
        (void)worlds.mainWorld.sceneWorld.SetLightmaps(nullptr);
    }

    jobs::JobSystem jobSystem; // Destroyed last, after services that may submit jobs.
    std::unique_ptr<resource::MaterialTextureReader> materialTextureReader;

    io::VFS vfs;
    resource::AssetRegistry assetRegistry;
    std::unique_ptr<resource::Registry> resourceRegistry;

    ApplicationWorlds worlds;

    std::unique_ptr<gpu_runtime::Runtime> gpuRuntime;
};

struct Application::Impl final : IApplicationControl {
    Impl(config::EngineConfig config, platform::Platform platform, platform::Window window,
         std::optional<config::Project> project, std::unique_ptr<rhi::Device> rhiDevice,
         rhi::PresentationTargetHandle primaryPresentationTarget,
         std::unique_ptr<ApplicationRuntimeState> runtimeState,
         std::optional<RenderPathRuntimeContract> renderPathRuntime,
         std::shared_ptr<StartupTransaction> startupTransaction,
         std::optional<StartupGateWriter> startupHandoffWriter,
         ApplicationInitialFramePolicy initialFramePolicy);

    [[nodiscard]] auto BuildEngineContext() -> EngineContext;
    void RequestQuit() override;
    [[nodiscard]] auto RequestPlaySession(PlaySessionAction action) -> Result<void> override;
    [[nodiscard]] auto TakePlaySessionError() -> std::optional<Error> override;
    void ReleaseGameInput() noexcept override;
    [[nodiscard]] auto GetFrameTiming() const noexcept -> std::optional<FrameTiming> override;
    [[nodiscard]] auto GetGpuFrameTiming() const noexcept -> const GpuFrameTiming& override;
    [[nodiscard]] auto GetCpuScopeTiming() const noexcept
        -> std::optional<CpuScopeFrameTiming> override;
    void SetCpuScopeRecordingEnabled(bool enabled) noexcept override;

    config::EngineConfig config_;
    std::optional<config::Project> project_;
    platform::Platform platform_;
    platform::Window window_;
    platform::Input input_;
    platform::Timer timer_;
    std::unique_ptr<rhi::Device> rhiDevice_;
    std::optional<PipelineCacheFile> pipelineCacheFile_;
    bool publishPipelineCache_ = false;
    rhi::PresentationTargetHandle primaryPresentationTarget_{};
    // Outlives runtimeState_'s workers, including implicit Impl teardown.
    std::unique_ptr<profiler::Recorder> cpuScopeRecorder_;
    std::unique_ptr<ApplicationRuntimeState> runtimeState_;
    std::optional<RenderPathRuntimeContract> renderPathRuntime_;
    std::unique_ptr<GpuFrameTimer> gpuFrameTimer_;
    std::optional<FrameTiming> currentFrameTiming_;
    std::optional<FrameTiming> latestFrameTiming_;
    std::optional<CpuScopeFrameTiming> latestCpuScopeTiming_;
    // The sole cross-frame startup capability. It never enters EngineContext or render paths.
    std::shared_ptr<StartupTransaction> startupTransaction_;
    std::optional<StartupGateWriter> startupHandoffWriter_;
    std::optional<StartupHandoffStateMachine> startupHandoff_;

    // Opt-in bounded sampling. Declared after the observed owners so the sampler's final flush
    // cannot outlive the frame driver that submits only value copies.
    memory_sampling::Sampler memorySampler_;
    std::chrono::steady_clock::time_point nextGpuMemorySampleTime_{};

    RenderPathShutdownDisposition renderPathShutdownDisposition_ =
        RenderPathShutdownDisposition::NormalExit;
    bool shouldQuit_ = false;
};

} // namespace duct::app
