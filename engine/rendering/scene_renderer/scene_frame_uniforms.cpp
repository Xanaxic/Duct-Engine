#include "scene_frame_uniforms.h"

namespace duct::scene_renderer {

auto BuildSceneFrameUniforms(const RenderViewData& view, const RenderLightingData& lighting)
    -> SceneFrameUniforms {
    SceneFrameUniforms uniforms;
    uniforms.viewProjection = view.viewProjectionMatrix;
    uniforms.cameraPosition =
        duct::math::float4{view.cameraPosition.x, view.cameraPosition.y, view.cameraPosition.z,
                           1.0F};

    const float directionalIntensity = lighting.hasDirectionalLight ? lighting.intensity : 0.0F;
    uniforms.lightDirectionIntensity =
        duct::math::float4{lighting.directionTowardLight.x, lighting.directionTowardLight.y,
                           lighting.directionTowardLight.z, directionalIntensity};
    uniforms.lightColorAmbient =
        duct::math::float4{lighting.color.x, lighting.color.y, lighting.color.z,
                           lighting.ambientStrength};
    return uniforms;
}

} // namespace duct::scene_renderer
