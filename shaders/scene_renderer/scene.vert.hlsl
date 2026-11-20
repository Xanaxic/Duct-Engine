#include "../common/duct_d3d12_clip_space.hlsli"

cbuffer SceneFrameUniforms : register(b0, space0) {
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
};

#ifdef DUCT_CSM
cbuffer ModelPushConstant : register(b0, space4) {
#else
cbuffer ModelPushConstant : register(b0, space3) {
#endif
#ifdef DUCT_LIGHTMAP
    float4 affineX;
    float4 affineY;
    float4 affineZ;
    float4 lightmapUvScaleBias;
#else
    float4x4 model;
#endif
};

struct VertexInput {
    float3 position : POSITION0;
    float3 normal : NORMAL0;
    float2 texCoord0 : TEXCOORD0;
    float4 tangent : TANGENT0;
    float2 texCoord1 : TEXCOORD1;
    float4 color : COLOR0;
};

struct VertexOutput {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
    float3 worldNormal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float3 worldTangent : TEXCOORD3;
    float3 worldBitangent : TEXCOORD4;
    float2 uv1 : TEXCOORD5;
    float4 color : COLOR0;
#ifdef DUCT_LIGHTMAP
    float2 lightmapUv : TEXCOORD6;
    nointerpolation float lightmapValid : TEXCOORD7;
#endif
};

static const float kTangentEpsilon = 0.000001;
static const float kMatrixEpsilon = 0.00000001;

float3x3 InverseTranspose3x3(float3x3 m) {
    const float a00 = m[0][0];
    const float a01 = m[0][1];
    const float a02 = m[0][2];
    const float a10 = m[1][0];
    const float a11 = m[1][1];
    const float a12 = m[1][2];
    const float a20 = m[2][0];
    const float a21 = m[2][1];
    const float a22 = m[2][2];

    const float c00 = a11 * a22 - a12 * a21;
    const float c01 = a12 * a20 - a10 * a22;
    const float c02 = a10 * a21 - a11 * a20;
    const float c10 = a02 * a21 - a01 * a22;
    const float c11 = a00 * a22 - a02 * a20;
    const float c12 = a01 * a20 - a00 * a21;
    const float c20 = a01 * a12 - a02 * a11;
    const float c21 = a02 * a10 - a00 * a12;
    const float c22 = a00 * a11 - a01 * a10;
    const float det = a00 * c00 + a01 * c01 + a02 * c02;
    const float invDet = abs(det) > kMatrixEpsilon ? rcp(det) : 1.0;

    return float3x3(c00, c01, c02, c10, c11, c12, c20, c21, c22) * invDet;
}

float3 BuildStableTangent(float3 normal, float3 tangent) {
    const float3 projected = tangent - normal * dot(normal, tangent);
    const float projectedLengthSq = dot(projected, projected);
    if (projectedLengthSq > kTangentEpsilon) {
        return projected * rsqrt(projectedLengthSq);
    }

    const float3 fallbackAxis =
        abs(normal.z) < 0.999 ? float3(0.0, 0.0, 1.0) : float3(0.0, 1.0, 0.0);
    return normalize(cross(fallbackAxis, normal));
}

VertexOutput main(VertexInput input) {
#ifdef DUCT_LIGHTMAP
    const float3x3 modelMatrix = float3x3(affineX.xyz, affineY.xyz, affineZ.xyz);
#else
    const float3x3 modelMatrix = (float3x3)model;
#endif
    const float3x3 normalMatrix = InverseTranspose3x3(modelMatrix);

    const float3 worldNormal = normalize(mul(normalMatrix, input.normal));
    const float3 worldTangent = BuildStableTangent(worldNormal, mul(modelMatrix, input.tangent.xyz));
    const float3 worldBitangent = normalize(cross(worldNormal, worldTangent) * input.tangent.w);
#ifdef DUCT_LIGHTMAP
    const float4 localPosition = float4(input.position, 1.0);
    const float4 worldPosition = float4(dot(affineX, localPosition), dot(affineY, localPosition),
                                       dot(affineZ, localPosition), 1.0);
#else
    const float4 worldPosition = mul(model, float4(input.position, 1.0));
#endif

    VertexOutput output;
    output.position = DuctLogicalClipToD3D12NativeClip(mul(viewProjection, worldPosition));
    output.worldPosition = worldPosition.xyz;
    output.worldNormal = worldNormal;
    output.uv = input.texCoord0;
    output.worldTangent = worldTangent;
    output.worldBitangent = worldBitangent;
    output.uv1 = input.texCoord1;
    output.color = input.color;
#ifdef DUCT_LIGHTMAP
    output.lightmapUv = input.texCoord1 * lightmapUvScaleBias.xy + lightmapUvScaleBias.zw;
    output.lightmapValid = lightmapUvScaleBias.x > 0.0 ? 1.0 : 0.0;
#endif
    return output;
}
