#include "../common/lighting_bake_constants.inc"

// Integration and cube-edge conventions shared with the production environment filters.
struct Parameters {
    uint size;
    uint operation;
    uint outputOffset;
    uint count;
    uint filteredBase;
    uint jobs;
    uint sampleCount;
    uint faultOffset;
};
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<Parameters> parameters : register(b0, space1);
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<uint4> work : register(u0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> face0 : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState sampler0 : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> face1 : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState sampler1 : register(s2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> face2 : register(t3, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState sampler2 : register(s3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> face3 : register(t4, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState sampler3 : register(s4, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> face4 : register(t5, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::combinedImageSampler]]
#endif
SamplerState sampler4 : register(s5, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> face5 : register(t6, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::combinedImageSampler]]
#endif
SamplerState sampler5 : register(s6, space0);

static const float3 forward[6] = {float3(1, 0, 0),  float3(-1, 0, 0), float3(0, 1, 0),
                                  float3(0, -1, 0), float3(0, 0, 1),  float3(0, 0, -1)};
static const float3 right[6] = {float3(0, 0, -1), float3(0, 0, 1), float3(1, 0, 0),
                                float3(1, 0, 0),  float3(1, 0, 0), float3(-1, 0, 0)};
static const float3 up[6] = {float3(0, 1, 0), float3(0, 1, 0), float3(0, 0, -1),
                             float3(0, 0, 1), float3(0, 1, 0), float3(0, 1, 0)};

float4 LoadFace(uint face, int2 p) {
    p.y = int(parameters.size) - 1 - p.y;
    float4 value;
    switch (face) {
    case 0:
        value = face0.Load(int3(p, 0));
        break;
    case 1:
        value = face1.Load(int3(p, 0));
        break;
    case 2:
        value = face2.Load(int3(p, 0));
        break;
    case 3:
        value = face3.Load(int3(p, 0));
        break;
    case 4:
        value = face4.Load(int3(p, 0));
        break;
    default:
        value = face5.Load(int3(p, 0));
        break;
    }
    return value;
}
float4 LoadIndex(uint i) {
    uint plane = parameters.size * parameters.size;
    uint pixel = i % plane;
    return LoadFace(i / plane, int2(pixel % parameters.size, pixel / parameters.size));
}
float3 Project(float3 d, out uint face) {
    float3 a = abs(d);
    float major = a.x;
    if (a.x >= a.y && a.x >= a.z)
        face = d.x >= 0 ? 0 : 1;
    else if (a.y >= a.z) {
        face = d.y >= 0 ? 2 : 3;
        major = a.y;
    } else {
        face = d.z >= 0 ? 4 : 5;
        major = a.z;
    }
    return float3(dot(d, right[face]) / major, -dot(d, up[face]) / major, 0);
}
float4 Tap(uint face, int2 p) {
    int size = int(parameters.size);
    if (any(p < 0) || any(p >= size)) {
        float2 uv = 2 * (float2(p) + .5) / size - 1;
        float3 d = normalize(forward[face] + right[face] * uv.x - up[face] * uv.y);
        float2 projected = Project(d, face).xy;
        p = clamp(int2((projected + 1) * .5 * size), 0, size - 1);
    }
    return LoadFace(face, p);
}
float4 SampleCube(float3 d) {
    uint face;
    float2 pixel = (Project(d, face).xy + 1) * .5 * parameters.size - .5;
    int2 p = int2(floor(pixel));
    float2 t = pixel - floor(pixel);
    float4 a = Tap(face, p), b = Tap(face, p + int2(1, 0));
    float4 c = Tap(face, p + int2(0, 1)), e = Tap(face, p + 1);
    precise float4 top = a + (b - a) * t.x, bottom = c + (e - c) * t.x;
    return top + (bottom - top) * t.y;
}
// Correct the quotient using a split product; neither endpoint snapping nor FP64 is needed.
float DivideNormalized(float a, float b) {
    precise float q = a / b;
    precise float product = q * b;
    // Each high/low significand has at most 12 bits, so their products fit float32.
    float qh = asfloat(asuint(q) & 0xfffff000), bh = asfloat(asuint(b) & 0xfffff000);
    precise float ql = q - qh, bl = b - bh;
    precise float error = ((qh * bh - product) + qh * bl + ql * bh) + ql * bl;
    precise float remainder = (a - product) - error;
    precise float correction = remainder / b;
    precise float result = q + correction;
    return result;
}
float4 DivideNormalized4(float4 a, float b) {
    return float4(DivideNormalized(a.x, b), DivideNormalized(a.y, b), DivideNormalized(a.z, b),
                  DivideNormalized(a.w, b));
}

float4 Filter(float3 n, float roughness) {
    if (roughness == 0)
        return SampleCube(n);
    float alpha = roughness * roughness;
    float3 axis = abs(n.z) < .999 ? float3(0, 0, 1) : float3(1, 0, 0);
    float3 tangent = normalize(cross(axis, n)), bitangent = cross(n, tangent);
    precise float4 color = 0;
    precise float weight = 0;
    for (uint i = 0; i < parameters.sampleCount; ++i) {
        float u = float(i) / parameters.sampleCount;
        float v = float(reversebits(i)) * 2.3283064365386963e-10;
        float phi = 6.28318530717958647692 * u;
        float cosine = sqrt((1 - v) / (1 + (alpha * alpha - 1) * v));
        float sine = sqrt(max(0.0, 1 - cosine * cosine));
        precise float3 h = tangent * (cos(phi) * sine) + bitangent * (sin(phi) * sine) + n * cosine;
        float3 light = h * (2 * dot(n, h)) - n;
        float w = max(0.0, dot(n, light));
        if (w > 0) {
            color += SampleCube(light) * w;
            weight += w;
        }
    }
    return DivideNormalized4(color, weight);
}

groupshared uint faults[DUCT_BAKE_GROUP_SIZE];
// Match packing.h's truncation, including subnormals (f32tof16 uses a different rounding rule).
uint HalfBits(float value) {
    uint bits = asuint(value), sign = (bits >> 16) & 0x8000;
    int exponent = int((bits >> 23) & 255) - 127 + 15;
    uint mantissa = bits & 0x7fffff;
    if (exponent <= 0) {
        if (exponent < -10)
            return sign;
        mantissa = (mantissa | 0x800000) >> (1 - exponent);
        return sign | (mantissa >> 13);
    }
    if (exponent >= 31)
        return sign | 0x7c00 | (mantissa != 0 ? 0x0200 : 0);
    return sign | (uint(exponent) << 10) | ((mantissa >> 13) & 0x3ff);
}
[numthreads(DUCT_BAKE_GROUP_SIZE, 1, 1)] void main(uint3 group : SV_GroupID, uint lane : SV_GroupIndex) {
    uint job = (group.x + 65535 * group.y) * DUCT_BAKE_GROUP_SIZE + lane;
    if (parameters.operation == DUCT_BAKE_KERNEL_VALIDATE_RADIANCE) {
        uint fault = 0;
        for (uint i = lane; i < 6 * parameters.size * parameters.size; i += DUCT_BAKE_GROUP_SIZE)
            fault |= !all(isfinite(LoadIndex(i).xyz));
        faults[lane] = fault;
        GroupMemoryBarrierWithGroupSync();
        for (uint step = DUCT_BAKE_GROUP_SIZE / 2; step > 0; step >>= 1) {
            if (lane < step)
                faults[lane] |= faults[lane + step];
            GroupMemoryBarrierWithGroupSync();
        }
        if (lane == 0)
            work[parameters.faultOffset] = uint4(faults[0], 0, 0, 0);
        return;
    }
    if (job >= parameters.count)
        return;
    if (parameters.operation == DUCT_BAKE_KERNEL_PACK_REFLECTION) {
        uint4 desc = work[parameters.jobs + job];
        float4 a = asfloat(work[parameters.filteredBase + desc.x]);
        float4 b = desc.y == 0xffffffff ? 0 : asfloat(work[parameters.filteredBase + desc.y]);
        work[parameters.outputOffset + desc.z] =
            uint4(HalfBits(a.x) | (HalfBits(a.y) << 16), HalfBits(a.z) | (HalfBits(1) << 16),
                  HalfBits(b.x) | (HalfBits(b.y) << 16), HalfBits(b.z) | (HalfBits(1) << 16));
        return;
    }
    const float4 target = asfloat(work[parameters.jobs + job]);
    float4 filtered;
    if (target.w == 0) {
        uint facePixels = (4 * parameters.size * parameters.size - 1) / 3;
        filtered =
            LoadIndex(job / facePixels * parameters.size * parameters.size + job % facePixels);
        filtered.w = 1;
    } else {
        filtered = Filter(target.xyz, target.w);
    }
    if (!all(isfinite(filtered.xyz)) || any(abs(filtered.xyz) > 65504))
        InterlockedOr(work[parameters.faultOffset].x, 2);
    work[parameters.outputOffset + job] = asuint(filtered);
}
