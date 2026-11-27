
#pragma once

#include "engine/application/gpu_frame_timer.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace duct::tests::rendering {

// Use the project light, exposure and baked resources for all paired captures.
// Benchmark only the fixed atrium camera, with contact shadows disabled in both timing arms.
template <class Camera, class Acquire, class Draw>
[[nodiscard]] auto MeasureSponzaCsm(scene::World& world, render_runtime::Instance& runtime,
                                    Camera camera, Acquire&& acquire, Draw&& draw,
                                    rhi::Device& device) -> Result<void> {
    DUCT_TRY_ASSIGN(auto evidence, GpuFailureEvidence::Create("sponza-csm"));
    if (!evidence.IsEnabled())
        return Result<void>::Err(ErrorCode::InvalidData, "Specify a CSM evidence output directory",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY(evidence.MarkCaptureStarted());
    DUCT_TRY_ASSIGN(const auto root, detail::CurrentGpuGateEvidenceRoot());
    auto& ecs = world.GetWorld();
    scene::DirectionalLight* sun = nullptr;
    ecs.ForEachEntityWith<scene::DirectionalLight>([&](auto, auto& light) { sun = &light; });
    if (!sun || !sun->castsShadow)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CSM fixture requires a shadow-casting sun",
                                 ErrorSubsystem::Rendering);
    acquire();
    struct View {
        std::string_view name;
        math::float3 eye, target;
    };
    constexpr std::array views{
        View{"atrium-up", {4.3F, 1.20F, .2F}, {-2.F, 3.1F, 1.8F}},
        View{"upper-arcade", {6.3F, -.1F, 1.4F}, {-5.F, .4F, 3.3F}},
        View{"courtyard-floor", {4.3F, -3.45F, .2F}, {-5.F, -4.5F, 1.8F}},
    };
    DUCT_TRY_ASSIGN(camera.projectionMatrix,
                    math::float4x4::TryPerspective(1.F, 16.F / 9.F, .1F, 120.F));
    const auto setView = [&camera](const View& view) -> Result<void> {
        camera.cameraPosition = view.eye;
        DUCT_TRY_ASSIGN(camera.viewMatrix,
                        math::float4x4::TryLookAt(view.eye, view.target, {0, 1, 0}));
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        return Result<void>::Ok();
    };
    const auto fog = [&ecs](bool enabled) {
        ecs.ForEachEntityWith<scene::EnvironmentComponent>(
            [enabled](auto, auto& env) { env.fogEnabled = env.fogVolumetric = enabled; });
    };
    runtime.SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    fog(false);
    for (const auto& view : views) {
        DUCT_TRY(setView(view));
        for (int i = 0; i < 24; ++i) {
            DUCT_TRY_ASSIGN(const auto image, draw(camera, nullptr));
            if (i == 23)
                DUCT_TRY(detail::WriteEvidenceBytes(*root, std::string(view.name) + ".rgba16f",
                                                    image.pixels));
        }
    }
    DUCT_TRY(setView(views.front()));
    fog(true);
    for (int i = 0; i < 24; ++i) {
        DUCT_TRY_ASSIGN(const auto image, draw(camera, nullptr));
        if (i == 23)
            DUCT_TRY(detail::WriteEvidenceBytes(*root, "atrium-up-froxel.rgba16f", image.pixels));
    }

    fog(false);
    sun->contactShadowLength = 0.F;
    DUCT_TRY_ASSIGN(auto timer, app::GpuFrameTimer::Create(device, 4));
    if (!timer)
        return Result<void>::Err(ErrorCode::InvalidState, "CSM timing requires GPU timestamps",
                                 ErrorSubsystem::Rendering);
    constexpr int warmup = 16, samples = 64;
    for (const bool shadows : {false, true}) {
        sun->castsShadow = shadows;
        std::vector<double> color, depth;
        for (int i = 0; i < warmup + samples; ++i) {
            DUCT_TRY_ASSIGN([[maybe_unused]] const auto drawResult, draw(camera, timer.get()));
            if (i < warmup)
                continue;
            const auto& timing = timer->Latest();
            unsigned depthPasses = 0;
            double depthNs = 0;
            for (const auto& pass : timing.passes) {
                if (pass.name.starts_with("shadow_depth_")) {
                    ++depthPasses;
                    depthNs += pass.gpuNs;
                } else if (pass.name == "scene_color/sponza.csm") {
                    color.push_back(pass.gpuNs / 1e6);
                }
            }
            if (timing.status != app::GpuTimingStatus::Ready || depthPasses != (shadows ? 4u : 0u))
                return Result<void>::Err(ErrorCode::InvalidState, "Unexpected CSM pass timing",
                                         ErrorSubsystem::Rendering);
            depth.push_back(depthNs / 1e6);
        }
        if (color.size() != samples)
            return Result<void>::Err(ErrorCode::InvalidState, "Missing Forward scene_color timing",
                                     ErrorSubsystem::Rendering);
        std::ranges::sort(color);
        std::ranges::sort(depth);
        std::printf("[CSM 1080p] enabled=%d warmup=%d samples=%d depth_p50=%.5f depth_p95=%.5f "
                    "color_p50=%.5f color_p95=%.5f ms\n",
                    shadows, warmup, samples, (depth[31] + depth[32]) * .5, depth[60],
                    (color[31] + color[32]) * .5, color[60]);
    }
    DUCT_TRY(evidence.MarkEvidenceReady());
    return evidence.MarkCompleted();
}
} // namespace duct::tests::rendering
