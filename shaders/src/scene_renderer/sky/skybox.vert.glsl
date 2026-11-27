#version 450

layout(set = 0, binding = 0) uniform SceneFrameUniforms {
    mat4 viewProjection;
    mat4 inverseViewProjection;
    vec4 cameraPosition;
    vec4 lightDirectionIntensity;
    vec4 lightColorAmbient;
    uvec4 environmentFlags;
} frame;

layout(location = 0) out vec3 vDirection;

vec2 FullscreenPosition(uint vertexIndex) {
    if (vertexIndex == 0u) {
        return vec2(-1.0, -1.0);
    }
    if (vertexIndex == 1u) {
        return vec2(3.0, -1.0);
    }
    return vec2(-1.0, 3.0);
}

void main() {
    vec2 ndc = FullscreenPosition(gl_VertexIndex);
    vec4 worldFar = frame.inverseViewProjection * vec4(ndc, 1.0, 1.0);
    worldFar.xyz /= max(worldFar.w, 0.000001);
    vDirection = worldFar.xyz - frame.cameraPosition.xyz;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
