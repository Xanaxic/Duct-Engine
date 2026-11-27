#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 0, binding = 0) uniform SceneFrameUniforms {
    mat4 viewProjection;
    mat4 inverseViewProjection;
    vec4 cameraPosition;
    vec4 lightDirectionIntensity;
    vec4 lightColorAmbient;
    uvec4 environmentFlags;
} frame;
#include "irradiance_volume.glsli"
layout(location = 0) out vec2 vNdc;
layout(location = 1) flat out vec4 vCenterRadius;
layout(location = 2) flat out uint vIndex;
layout(location = 3) flat out float vValid;
const vec2 corners[6] = vec2[](vec2(0,0), vec2(1,0), vec2(1,1),
                              vec2(1,1), vec2(0,1), vec2(0,0));
void main() {
    irradianceRegion = int(irradianceSet.countPreview.y);
    uint index = gl_InstanceIndex;
    uvec3 counts = irradianceVolume.countsColumns.xyz;
    vec3 spacing = (irradianceVolume.boxMaxBias.xyz - irradianceVolume.boxMinDmax.xyz) / vec3(counts);
    uvec3 cell = uvec3(index % counts.x, (index / counts.x) % counts.y, index / (counts.x * counts.y));
    vec4 data = SkyProbeData(SkyProbeIndex(ivec3(cell) + ivec3(1)));
    vec3 center = irradianceVolume.boxMinDmax.xyz + (vec3(cell) + 0.5) * spacing + data.xyz;
    float radius = clamp(0.05 * min(spacing.x, min(spacing.y, spacing.z)), 0.05, 0.2);
    vec2 lo = vec2(1), hi = vec2(-1);
    bool crossesEye = false;
    bool inFront = false;
    // A projected cube conservatively bounds the sphere, including off-center/rotated views.
    for (int i = 0; i < 8; ++i) {
        vec3 side = vec3((i & 1) != 0 ? 1 : -1, (i & 2) != 0 ? 1 : -1, (i & 4) != 0 ? 1 : -1);
        vec4 clip = frame.viewProjection * vec4(center + side * radius, 1);
        crossesEye = crossesEye || clip.w <= 0;
        if (clip.w > 0) { inFront = true; lo = min(lo, clip.xy / clip.w); hi = max(hi, clip.xy / clip.w); }
    }
    if (crossesEye) { lo = vec2(-1); hi = vec2(1); }
    vNdc = inFront ? mix(max(lo, vec2(-1)), min(hi, vec2(1)), corners[gl_VertexIndex]) : vec2(2);
    vCenterRadius = vec4(center, radius);
    vIndex = index;
    vValid = data.w;
    gl_Position = vec4(vNdc, 0, 1);
}
