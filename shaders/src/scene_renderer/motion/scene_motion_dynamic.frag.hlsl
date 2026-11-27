#include "scene_motion_dynamic.hlsli"
#include "scene_motion.hlsli"

#ifdef DUCT_ALPHA_TEST
#include "../shared/scene_material_coverage.hlsli"
#endif

float2 main(MotionVertex input) : SV_Target0 {
#ifdef DUCT_ALPHA_TEST
    const float alpha = MaterialBaseAlpha(
        albedoTexture.Sample(albedoSampler, MaterialUv(input.uv0, input.uv1, 0)).a, input.alpha);
    if (MaterialAlphaRejected(alpha))
        discard;
#endif
    const float2 currUv = input.currClip.xy / input.currClip.w * 0.5 + 0.5;
    return SceneVelocity(currUv, input.prevClip);
}
