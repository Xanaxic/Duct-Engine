#pragma once

#include "engine/core/error/result_macros.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/projection.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"

#include <span>
#include <string>
#include <string_view>

namespace duct::tests::rendering {

struct IrradianceEvidenceView {
    std::string_view name;
    math::float3 eye;
    math::float3 target;
};

template <class Camera, class Draw>
[[nodiscard]] auto CaptureIrradianceEvidence(scene::World& world, Camera camera,
                                             std::span<const IrradianceEvidenceView> views,
                                             bool compareFroxel, Draw&& draw) -> Result<void> {
    DUCT_TRY_ASSIGN(auto evidence, GpuFailureEvidence::Create("irradiance-scenes"));
    if (!evidence.IsEnabled())
        return Result<void>::Ok();
    DUCT_TRY(evidence.MarkCaptureStarted());
    DUCT_TRY_ASSIGN(camera.projectionMatrix,
                    math::float4x4::TryPerspective(math::kPi / 3, 1.F, .05F, 120.F));
    for (const auto& view : views) {
        camera.cameraPosition = view.eye;
        DUCT_TRY_ASSIGN(camera.viewMatrix,
                        math::float4x4::TryLookAt(view.eye, view.target, {0, 1, 0}));
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        for (int froxel = 0; froxel <= int(compareFroxel); ++froxel) {
            world.GetWorld().ForEachEntityWith<scene::EnvironmentComponent>(
                [froxel, compareFroxel](auto, auto& sky) {
                    sky.exposureMode = scene::ExposureMode::Manual;
                    sky.manualEV = compareFroxel ? -5.F : -3.F;
                    sky.compensationEV = 0;
                    if (compareFroxel)
                        sky.fogEnabled = sky.fogVolumetric = froxel != 0;
                });
            DUCT_TRY_ASSIGN(const auto image, draw(camera));
            const auto name = std::string(view.name) +
                              (compareFroxel ? (froxel ? "-froxel" : "-clear") : "") + ".ppm";
            DUCT_TRY(evidence.WriteRgba8Ppm(name, image.width, image.height, image.pixels));
        }
    }
    DUCT_TRY(evidence.MarkEvidenceReady());
    return evidence.MarkCompleted();
}

} // namespace duct::tests::rendering
