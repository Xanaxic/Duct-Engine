#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"

#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

auto BuildFrameUniforms(const scene_renderer::RenderViewData& view,
                        const scene_renderer::RenderLightingData& lighting,
                        bool hasEnvironmentLighting,
                        render::IndirectLightingView indirectLightingView)
    -> Result<FrameUniforms> {
    auto inverseResult = view.viewProjectionMatrix.TryInverse();
    if (inverseResult.IsErr()) {
        return duct::PropagateError(std::move(inverseResult).TakeError(),
                                    "BuildForwardFrameUniforms");
    }

    FrameUniforms uniforms;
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
    uniforms.environmentFlags[1] = static_cast<std::uint32_t>(indirectLightingView);
    return Result<FrameUniforms>::Ok(uniforms);
}

} // namespace duct::render_pipeline_forward
