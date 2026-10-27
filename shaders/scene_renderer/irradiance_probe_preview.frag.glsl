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
layout(location = 0) in vec2 vNdc;
layout(location = 1) flat in vec4 vCenterRadius;
layout(location = 2) flat in uint vIndex;
layout(location = 3) flat in float vValid;
layout(location = 0) out vec4 outColor;
void main() {
    irradianceRegion = int(irradianceSet.countPreview.y);
    vec4 nearH = frame.inverseViewProjection * vec4(vNdc, 0, 1);
    vec4 farH = frame.inverseViewProjection * vec4(vNdc, 1, 1);
    vec3 origin = nearH.xyz / nearH.w;
    vec3 direction = normalize(farH.xyz / farH.w - origin);
    vec3 delta = origin - vCenterRadius.xyz;
    float b = dot(delta, direction);
    float d = b * b - dot(delta, delta) + vCenterRadius.w * vCenterRadius.w;
    if (d < 0) discard;
    float t = -b - sqrt(d);
    if (t < 0) t = -b + sqrt(d);
    if (t < 0) discard;
    vec3 hit = origin + t * direction;
    vec4 clip = frame.viewProjection * vec4(hit, 1);
    float depth = clip.z / clip.w;
    if (depth < 0 || depth > 1) discard;
    vec3 normal = normalize(hit - vCenterRadius.xyz);
    uint columns = irradianceVolume.countsColumns.w;
    uint count = irradianceVolume.countsColumns.x * irradianceVolume.countsColumns.y * irradianceVolume.countsColumns.z;
    uint rows = (count + columns - 1) / columns;
    vec2 tile = vec2(vIndex % columns, vIndex / columns);
    vec2 uv = (tile * 8.0 + 1.0 + IrradianceOctEncode(normal) * 6.0) / (vec2(columns, rows) * 8.0);
    vec3 radiance = vValid == 0 ? vec3(1, 0, 0) : DUCT_GI_E(uv).rgb / 3.14159265359;
    outColor = vec4(radiance, 1);
    gl_FragDepth = depth;
}
