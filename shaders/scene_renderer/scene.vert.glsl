#version 450

layout(set = 0, binding = 0) uniform SceneFrameUniforms {
    mat4 viewProjection;
    mat4 inverseViewProjection;
    vec4 cameraPosition;
    vec4 lightDirectionIntensity;
    vec4 lightColorAmbient;
    uvec4 environmentFlags;
} frame;

layout(push_constant) uniform ModelPushConstant {
    mat4 model;
} pc;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord0;
layout(location = 3) in vec4 inTangent;
layout(location = 4) in vec2 inTexCoord1;
layout(location = 5) in vec4 inColor;

layout(location = 0) out vec3 vWorldPosition;
layout(location = 1) out vec3 vWorldNormal;
layout(location = 2) out vec2 vUV;
layout(location = 3) out vec3 vWorldTangent;
layout(location = 4) out vec3 vWorldBitangent;
layout(location = 5) out vec2 vUV1;
layout(location = 6) out vec4 vColor;

const float kTangentEpsilon = 0.000001;

vec3 BuildStableTangent(vec3 normal, vec3 tangent) {
    vec3 projected = tangent - normal * dot(normal, tangent);
    float projectedLengthSq = dot(projected, projected);
    if (projectedLengthSq > kTangentEpsilon) {
        return projected * inversesqrt(projectedLengthSq);
    }

    vec3 fallbackAxis = abs(normal.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 1.0, 0.0);
    return normalize(cross(fallbackAxis, normal));
}

void main() {
    mat3 normalMatrix = transpose(inverse(mat3(pc.model)));
    mat3 modelMatrix = mat3(pc.model);

    vec3 worldNormal = normalize(normalMatrix * inNormal);
    vec3 worldTangent = BuildStableTangent(worldNormal, modelMatrix * inTangent.xyz);
    vec3 worldBitangent = normalize(cross(worldNormal, worldTangent) * inTangent.w);

    vec4 worldPosition = pc.model * vec4(inPosition, 1.0);

    vWorldPosition = worldPosition.xyz;
    vWorldNormal = worldNormal;
    vUV = inTexCoord0;
    vWorldTangent = worldTangent;
    vWorldBitangent = worldBitangent;
    vUV1 = inTexCoord1;
    vColor = inColor;

    gl_Position = frame.viewProjection * worldPosition;
}
