#version 450
layout(set = 0, binding = 0) uniform SceneFrameUniforms {
    mat4 viewProjection;
    mat4 inverseViewProjection;
    vec4 cameraPosition;
    vec4 lightDirectionIntensity;
    vec4 lightColorAmbient;
    uvec4 environmentFlags;
} frame;
layout(set = 1, binding = 0) uniform samplerCube reflectionCubemap;
layout(push_constant) uniform ProbePreviewPush {
    vec4 centerRadius;
    vec4 bounds;
    vec4 options;
} pc;
layout(location = 0) in vec2 vNdc;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 nearH = frame.inverseViewProjection * vec4(vNdc, 0, 1);
    vec4 farH = frame.inverseViewProjection * vec4(vNdc, 1, 1);
    vec3 origin = nearH.xyz / nearH.w;
    vec3 direction = normalize(farH.xyz / farH.w - origin);
    vec3 delta = origin - pc.centerRadius.xyz;
    float b = dot(delta, direction);
    float d = b * b - dot(delta, delta) + pc.centerRadius.w * pc.centerRadius.w;
    if (d < 0) discard;
    float t = -b - sqrt(d);
    if (t < 0) t = -b + sqrt(d);
    if (t < 0) discard;
    vec3 hit = origin + t * direction;
    vec4 clip = frame.viewProjection * vec4(hit, 1);
    float depth = clip.z / clip.w;
    if (depth < 0 || depth > 1) discard;
    vec3 normal = normalize(hit - pc.centerRadius.xyz);
    vec3 radiance;
    if (pc.options.x > 0.5)
        radiance = max(textureLod(reflectionCubemap, reflect(direction, normal), 0).rgb, vec3(0));
    else {
        // Fixed camera-relative metal shading for the unbaked marker, independent of scene lights.
        vec4 rightH = frame.inverseViewProjection * vec4(1, 0, 0, 0);
        vec4 downH = frame.inverseViewProjection * vec4(0, 1, 0, 0);
        vec3 right = normalize(rightH.xyz * nearH.w - nearH.xyz * rightH.w);
        vec3 up = -normalize(downH.xyz * nearH.w - nearH.xyz * downH.w);
        vec3 n = vec3(dot(normal, right), dot(normal, up), dot(normal, cross(right, up)));
        float key = 0.72 * exp2(28.5 * (dot(n, vec3(0.036, 0.455, 0.890)) - 1.0));
        float top = 0.10 * exp2(18.3 * (dot(n, vec3(0.130, 0.889, 0.439)) - 1.0));
        float bounce = 0.15 * exp2(3.54 * (dot(n, vec3(0.144, -0.982, 0.123)) - 1.0));
        float edge = 1.0 - max(dot(normal, -direction), 0.0);
        radiance = vec3(0.00005 + key + top + bounce + 0.26 * edge * edge);
    }
    outColor = vec4(radiance, 1);
    gl_FragDepth = depth;
}
