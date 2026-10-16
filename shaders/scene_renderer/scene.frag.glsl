#version 450

layout(set = 0, binding = 0) uniform SceneFrameUniforms {
    mat4 viewProjection;
    mat4 inverseViewProjection;
    vec4 cameraPosition;
    vec4 lightDirectionIntensity;
    vec4 lightColorAmbient;
    uvec4 environmentFlags;
} frame;

layout(set = 1, binding = 0) uniform MaterialUniforms {
    vec4 baseColorFactor;
    vec4 emissiveAndNormalScale;
    vec4 metallicRoughnessPadding;
    vec4 alphaParams;
    vec4 textureUvRows[10];
} material;

layout(set = 1, binding = 1) uniform sampler2D albedoTexture;
layout(set = 1, binding = 2) uniform sampler2D normalTexture;
layout(set = 1, binding = 3) uniform sampler2D metallicRoughnessTexture;
layout(set = 1, binding = 4) uniform sampler2D emissiveTexture;
layout(set = 1, binding = 5) uniform sampler2D occlusionTexture;

layout(set = 2, binding = 0) uniform EnvironmentUniforms {
    vec4 params;
} environmentData;

layout(set = 2, binding = 1) uniform samplerCube environmentCubemap;
layout(set = 2, binding = 2) uniform samplerCube irradianceCubemap;
layout(set = 2, binding = 3) uniform samplerCube prefilterCubemap;
layout(set = 2, binding = 4) uniform sampler2D brdfLutTexture;

layout(location = 0) in vec3 vWorldPosition;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 2) in vec2 vUV;
layout(location = 3) in vec3 vWorldTangent;
layout(location = 4) in vec3 vWorldBitangent;
layout(location = 5) in vec2 vUV1;
layout(location = 6) in vec4 vColor;

layout(location = 0) out vec4 outColor;

const float kPi = 3.14159265359;
const float kEpsilon = 0.0001;
const float kVectorEpsilon = 0.000001;
const float kMinRoughness = 0.045;
const float kAlphaModeMask = 1.0;

float DistributionGGX(vec3 normal, vec3 halfVector, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float nDotH = max(dot(normal, halfVector), 0.0);
    float nDotH2 = nDotH * nDotH;
    float denom = (nDotH2 * (a2 - 1.0) + 1.0);
    return a2 / max(kPi * denom * denom, kEpsilon);
}

float GeometrySchlickGGX(float nDotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return nDotV / max(nDotV * (1.0 - k) + k, kEpsilon);
}

float GeometrySmith(vec3 normal, vec3 viewDir, vec3 lightDir, float roughness) {
    float nDotV = max(dot(normal, viewDir), 0.0);
    float nDotL = max(dot(normal, lightDir), 0.0);
    float ggxV = GeometrySchlickGGX(nDotV, roughness);
    float ggxL = GeometrySchlickGGX(nDotL, roughness);
    return ggxV * ggxL;
}

vec3 FresnelSchlick(float cosTheta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 FresnelSchlickRoughness(float cosTheta, vec3 f0, float roughness) {
    return f0 + (max(vec3(1.0 - roughness), f0) - f0) *
                    pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec2 TransformUv(int slot) {
    vec3 uv = vec3(material.textureUvRows[slot * 2].w > 0.5 ? vUV1 : vUV, 1.0);
    return vec2(dot(material.textureUvRows[slot * 2].xyz, uv),
                dot(material.textureUvRows[slot * 2 + 1].xyz, uv));
}

void main() {
    vec4 albedoSample = texture(albedoTexture, TransformUv(0));
    vec3 albedo = albedoSample.rgb * material.baseColorFactor.rgb * vColor.rgb;
    float alpha = albedoSample.a * material.baseColorFactor.a * vColor.a;
    if (abs(material.alphaParams.y - kAlphaModeMask) < 0.5 &&
        alpha < material.alphaParams.x) {
        discard;
    }

    vec3 normalSample = texture(normalTexture, TransformUv(1)).xyz * 2.0 - 1.0;
    normalSample.xy *= material.emissiveAndNormalScale.w;
    normalSample = normalize(normalSample);

    mat3 tbn = mat3(normalize(vWorldTangent), normalize(vWorldBitangent), normalize(vWorldNormal));
    vec3 normal = normalize(tbn * normalSample);
    if (!gl_FrontFacing) {
        normal = -normal;
    }

    vec4 mr = texture(metallicRoughnessTexture, TransformUv(2));
    float metallic = clamp(mr.b * material.metallicRoughnessPadding.x, 0.0, 1.0);
    float roughness = clamp(mr.g * material.metallicRoughnessPadding.y, kMinRoughness, 1.0);

    vec3 emissiveSample = texture(emissiveTexture, TransformUv(3)).rgb;
    vec3 emissive = emissiveSample * material.emissiveAndNormalScale.rgb;

    vec3 viewVector = frame.cameraPosition.xyz - vWorldPosition;
    vec3 lightVector = frame.lightDirectionIntensity.xyz;
    float viewLengthSq = dot(viewVector, viewVector);
    float lightLengthSq = dot(lightVector, lightVector);
    vec3 viewDir = viewVector * inversesqrt(max(viewLengthSq, kVectorEpsilon));
    vec3 lightDir = lightVector * inversesqrt(max(lightLengthSq, kVectorEpsilon));
    vec3 lightColor = max(frame.lightColorAmbient.rgb, vec3(0.0));
    float lightIntensity = max(frame.lightDirectionIntensity.w, 0.0);
    float ambientStrength = max(frame.lightColorAmbient.w, 0.0);

    float nDotL = max(dot(normal, lightDir), 0.0);
    float nDotV = max(dot(normal, viewDir), 0.0);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    vec3 direct = vec3(0.0);

    if (viewLengthSq > kVectorEpsilon && lightLengthSq > kVectorEpsilon &&
        lightIntensity > 0.0 && nDotL > 0.0 && nDotV > 0.0) {
        vec3 halfVectorRaw = viewDir + lightDir;
        float halfLengthSq = dot(halfVectorRaw, halfVectorRaw);
        if (halfLengthSq > kVectorEpsilon) {
            vec3 halfVector = halfVectorRaw * inversesqrt(halfLengthSq);
            float hDotV = max(dot(halfVector, viewDir), 0.0);

            float d = DistributionGGX(normal, halfVector, roughness);
            float g = GeometrySmith(normal, viewDir, lightDir, roughness);
            vec3 f = FresnelSchlick(hDotV, f0);

            vec3 numerator = d * g * f;
            float denominator = max(4.0 * nDotV * nDotL, kEpsilon);
            vec3 specular = numerator / denominator;

            vec3 kS = f;
            vec3 kD = (vec3(1.0) - kS) * (1.0 - metallic);
            direct = (kD * albedo / kPi + specular) * lightColor * lightIntensity * nDotL;
        }
    }
    vec3 ambient = albedo * ambientStrength;
    if (frame.environmentFlags.x != 0u && nDotV > 0.0) {
        vec3 f = FresnelSchlickRoughness(nDotV, f0, roughness);
        vec3 kS = f;
        vec3 kD = (vec3(1.0) - kS) * (1.0 - metallic);

        vec3 irradiance = texture(irradianceCubemap, normal).rgb;
        vec3 diffuse = irradiance * albedo / kPi;

        vec3 reflection = reflect(-viewDir, normal);
        float lod = clamp(roughness * environmentData.params.x, 0.0, environmentData.params.x);
        vec3 prefiltered = textureLod(prefilterCubemap, reflection, lod).rgb;
        vec2 brdf = texture(brdfLutTexture, vec2(nDotV, roughness)).rg;
        vec3 specular = prefiltered * (f * brdf.x + brdf.y);

        ambient = kD * diffuse + specular;
    }

    float occlusion = mix(1.0, texture(occlusionTexture, TransformUv(4)).r, material.metallicRoughnessPadding.z);
    vec3 color = ambient * occlusion + direct + emissive;
    outColor = vec4(max(color, vec3(0.0)), alpha);
}
