#include "../../common/duct_d3d12_clip_space.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
cbuffer SceneFrameUniforms : register(b0, space0) {
    float4x4 viewProjection;
    float4x4 inverseViewProjection;
    float4 cameraPosition;
    float4 lightDirectionIntensity;
    float4 lightColorAmbient;
    uint4 environmentFlags;
};

#ifdef __spirv__
struct ModelDraw {
    #ifdef DUCT_LIGHTMAP
    float4 affineX;
    float4 affineY;
    float4 affineZ;
    uint4 lightmapPageGrid;
    #else
    float4x4 model;
    #endif
};
[[vk::push_constant]] ConstantBuffer<ModelDraw> ModelPushConstant;
#else
#ifdef DUCT_CSM
cbuffer ModelPushConstant : register(b0, space4) {
#else
cbuffer ModelPushConstant : register(b0, space3) {
#endif
#ifdef DUCT_LIGHTMAP
    float4 affineX;
    float4 affineY;
    float4 affineZ;
    uint4 lightmapPageGrid;
#else
    float4x4 model;
#endif
};
#endif

struct VertexInput {
#ifdef __spirv__
    [[vk::location(0)]]
#endif
    float3 position : POSITION0;
#ifdef __spirv__
    [[vk::location(1)]]
#endif
    float3 normal : NORMAL0;
#ifdef __spirv__
    [[vk::location(2)]]
#endif
    float2 texCoord0 : TEXCOORD0;
#ifdef __spirv__
    [[vk::location(3)]]
#endif
    float4 tangent : TANGENT0;
#ifdef __spirv__
    [[vk::location(4)]]
#endif
    float2 texCoord1 : TEXCOORD1;
#ifdef __spirv__
    [[vk::location(5)]]
#endif
    float4 color : COLOR0;
#ifdef DUCT_LIGHTMAP
#ifdef __spirv__
    [[vk::location(6)]]
#endif
    float4 lightmapRect : TEXCOORD2;
#endif
#ifdef DUCT_MATERIAL_SELECTOR
#ifdef __spirv__
    [[vk::location(7)]]
#endif
    uint materialSelector : TEXCOORD3;
#endif
};

#define DUCT_SCENE_VERTEX_STAGE
#include "../shared/scene_vertex_output.hlsli"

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

#ifdef __spirv__
// Fix the summation order for the separate depth-normal and color pipelines.
float OrderedDot(float4 row, float4 v) {
    precise float4 t = row * v;
    precise float sum = ((t.x + t.y) + t.z) + t.w;
    return sum;
}
float4 OrderedTransform(float4x4 m, float4 v) {
    return float4(OrderedDot(m[0], v), OrderedDot(m[1], v),
                  OrderedDot(m[2], v), OrderedDot(m[3], v));
}
#endif

VertexOutput main(VertexInput input) {
#ifdef __spirv__
#ifdef DUCT_LIGHTMAP
    const float4 affineX = ModelPushConstant.affineX;
    const float4 affineY = ModelPushConstant.affineY;
    const float4 affineZ = ModelPushConstant.affineZ;
    const uint4 lightmapPageGrid = ModelPushConstant.lightmapPageGrid;
#else
    const float4x4 model = ModelPushConstant.model;
#endif
#endif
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

#ifdef __spirv__
    const float4 worldPosition = float4(OrderedDot(affineX, localPosition),
                                        OrderedDot(affineY, localPosition),
                                        OrderedDot(affineZ, localPosition), 1.0);
#else
    const float4 worldPosition = float4(dot(affineX, localPosition), dot(affineY, localPosition),
                                       dot(affineZ, localPosition), 1.0);
#endif
#else
#ifdef __spirv__
    const float4 worldPosition = OrderedTransform(model, float4(input.position, 1.0));
#else
    const float4 worldPosition = mul(model, float4(input.position, 1.0));
#endif
#endif

    VertexOutput output;
#ifdef __spirv__
    const float4 logicalClip = OrderedTransform(viewProjection, worldPosition);
#else
    const float4 logicalClip = mul(viewProjection, worldPosition);
#endif
#ifdef __spirv__
    output.position = logicalClip;
#else
    output.position = DuctLogicalClipToD3D12NativeClip(logicalClip);
#endif
#ifdef DUCT_MATERIAL_SELECTOR
    output.materialSelector = input.materialSelector;
#endif
    output.worldPosition = worldPosition.xyz;
    output.worldNormal = worldNormal;
    output.uv = input.texCoord0;
    output.worldTangent = worldTangent;
    output.worldBitangent = worldBitangent;
    output.uv1 = input.texCoord1;
    output.color = input.color;
#ifdef DUCT_LIGHTMAP
    output.lightmapUv = input.texCoord1 * input.lightmapRect.xy + input.lightmapRect.zw;
    output.lightmapPageGrid = lightmapPageGrid;
#endif
    return output;
}
