#include "scene_frame_uniforms.h"

#include <string>
#include <utility>

namespace duct::scene_renderer {

auto BuildSceneFrameUniforms(const RenderViewData& view, const RenderLightingData& lighting,
                             bool hasEnvironmentLighting) -> Result<SceneFrameUniforms> {
    auto inverseResult = view.viewProjectionMatrix.TryInverse();
    if (inverseResult.IsErr()) {
        return Result<SceneFrameUniforms>::Err(inverseResult.GetError(),
                                               "BuildSceneFrameUniforms: " +
                                                   std::string(inverseResult.GetMessage()));
    }

    SceneFrameUniforms uniforms;
    uniforms.viewProjection = view.viewProjectionMatrix;
    uniforms.inverseViewProjection = std::move(inverseResult).Unwrap();
    uniforms.cameraPosition = duct::math::float4{view.cameraPosition.x, view.cameraPosition.y,
                                                 view.cameraPosition.z, 1.0F};

    const float directionalIntensity = lighting.hasDirectionalLight ? lighting.intensity : 0.0F;
    uniforms.lightDirectionIntensity =
        duct::math::float4{lighting.directionTowardLight.x, lighting.directionTowardLight.y,
                           lighting.directionTowardLight.z, directionalIntensity};
    uniforms.lightColorAmbient = duct::math::float4{lighting.color.x, lighting.color.y,
                                                    lighting.color.z, lighting.ambientStrength};
    uniforms.environmentFlags[0] = hasEnvironmentLighting ? 1U : 0U;
    return Result<SceneFrameUniforms>::Ok(uniforms);
}

} // namespace duct::scene_renderer
