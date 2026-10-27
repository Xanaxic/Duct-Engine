#include "../common/lighting_bake_constants.inc"

// Integration and cube-edge conventions shared with the production environment filters.
struct Parameters {
    uint size;
    uint operation;
    uint outputOffset;
    uint count;
    uint directions;
    uint jobs;
    uint coefficients;
    uint sampleCount;
    float maxDistance;
    uint flipRows;
    uint statisticsOffset;
    uint validationComponents;
    float3 probeOffset;
    uint probeFlags;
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
    if (parameters.flipRows != 0)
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
float4 Tap(uint face, int2 p, bool sky) {
    int size = int(parameters.size);
    if (any(p < 0) || any(p >= size)) {
        float2 uv = 2 * (float2(p) + .5) / size - 1;
        float3 d = normalize(forward[face] + right[face] * uv.x - up[face] * uv.y);
        float2 projected = Project(d, face).xy;
        p = clamp(int2((projected + 1) * .5 * size), 0, size - 1);
    }
    float4 value = LoadFace(face, p);
    return sky ? float4((value.w == 65504.0).xxx, 1) : value;
}
float4 SampleCube(float3 d, bool sky) {
    uint face;
    float2 pixel = (Project(d, face).xy + 1) * .5 * parameters.size - .5;
    int2 p = int2(floor(pixel));
    float2 t = pixel - floor(pixel);
    float4 a = Tap(face, p, sky), b = Tap(face, p + int2(1, 0), sky);
    float4 c = Tap(face, p + int2(0, 1), sky), e = Tap(face, p + 1, sky);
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

float4 Filter(float3 n, float roughness, bool sky) {
    if (roughness == 0)
        return SampleCube(n, sky);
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
            color += SampleCube(light, sky) * w;
            weight += w;
        }
    }
    return DivideNormalized4(color, weight);
}

groupshared float2 errors[DUCT_BAKE_GROUP_SIZE];
groupshared uint faults[DUCT_BAKE_GROUP_SIZE];
groupshared float4 sums[DUCT_BAKE_GROUP_SIZE];
groupshared float2 nearest[DUCT_BAKE_GROUP_SIZE];
groupshared uint2 nearestIndex[DUCT_BAKE_GROUP_SIZE];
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
    uint job = group.x + 65535 * group.y;
    if (parameters.operation == DUCT_BAKE_KERNEL_SKY || parameters.operation == DUCT_BAKE_KERNEL_REFLECTION || parameters.operation == DUCT_BAKE_KERNEL_PACK_IRRADIANCE ||
        parameters.operation == DUCT_BAKE_KERNEL_PACK_REFLECTION)
        job = job * DUCT_BAKE_GROUP_SIZE + lane;
    if (job >= parameters.count)
        return;
    if (parameters.operation == DUCT_BAKE_KERNEL_PACK_PROBE) {
        if (lane == 0) {
            bool valid = work[parameters.statisticsOffset].z == 0 &&
                         (parameters.probeFlags & DUCT_BAKE_PROBE_INSIDE_SOLID) == 0;
            work[parameters.outputOffset] = uint4(
                HalfBits(parameters.probeOffset.x) | (HalfBits(parameters.probeOffset.y) << 16),
                HalfBits(parameters.probeOffset.z) | (HalfBits(valid ? 1 : 0) << 16), 0, 0);
        }
        return;
    }
    if (parameters.operation == DUCT_BAKE_KERNEL_PACK_REFLECTION) {
        uint4 desc = work[parameters.jobs + job];
        float4 a = asfloat(work[parameters.directions + DUCT_BAKE_RESULT_WORDS + desc.x]);
        float4 b = desc.y == 0xffffffff ? 0 : asfloat(work[parameters.directions + DUCT_BAKE_RESULT_WORDS + desc.y]);
        work[parameters.outputOffset + desc.z] =
            uint4(HalfBits(a.x) | (HalfBits(a.y) << 16), HalfBits(a.z) | (HalfBits(1) << 16),
                  HalfBits(b.x) | (HalfBits(b.y) << 16), HalfBits(b.z) | (HalfBits(1) << 16));
        return;
    }
    if (parameters.operation == DUCT_BAKE_KERNEL_PACK_IRRADIANCE) {
        uint4 refs = work[parameters.jobs + job], packed;
        for (uint c = 0; c < 4; ++c) {
            uint a = refs[c] & 0xffff, b = refs[c] >> 16;
            float4 va = asfloat(work[parameters.directions + (a >> 2)]);
            float4 vb = asfloat(work[parameters.directions + (b >> 2)]);
            packed[c] = HalfBits(va[a & 3]) | (HalfBits(vb[b & 3]) << 16);
        }
        work[parameters.outputOffset + job] = packed;
        return;
    }
    if (parameters.operation == DUCT_BAKE_KERNEL_SKY || parameters.operation == DUCT_BAKE_KERNEL_REFLECTION) {
        float4 target = asfloat(work[parameters.jobs + job]);
        float4 filtered;
        if (parameters.operation == DUCT_BAKE_KERNEL_REFLECTION && target.w == 0) {
            uint facePixels = (4 * parameters.size * parameters.size - 1) / 3;
            filtered =
                LoadIndex(job / facePixels * parameters.size * parameters.size + job % facePixels);
            filtered.w = 1;
        } else
            filtered = Filter(target.xyz, target.w, parameters.operation == DUCT_BAKE_KERNEL_SKY);
        if (!all(isfinite(filtered.xyz)) || any(abs(filtered.xyz) > 65504))
            InterlockedOr(work[parameters.statisticsOffset].z, 2);
        work[parameters.outputOffset + job] = asuint(filtered);
        return;
    }
    precise float4 sum = 0;
    precise float2 error = 0;
    uint fault = 0;
    float2 closest = 3.402823466e+38;
    uint2 closestIndex = 0xffffffff;
    // Statistics only sum xy. Reuse their free zw lanes for the farthest front hit,
    // keeping the shared-memory footprint unchanged for all other kernel operations.
    if (parameters.operation == DUCT_BAKE_KERNEL_STATISTICS && (parameters.probeFlags & DUCT_BAKE_PROBE_COLLECT_FARTHEST) != 0)
        sum.w = asfloat(0xffffffff);
    uint begin = 0, end = 6 * parameters.size * parameters.size;
    if (parameters.operation == DUCT_BAKE_KERNEL_DISTANCE) {
        uint4 range = work[parameters.jobs + job];
        begin = range.x;
        end = range.y;
    }
    float3 normal = parameters.operation == DUCT_BAKE_KERNEL_IRRADIANCE ? asfloat(work[parameters.jobs + job]).xyz : 0;
    for (uint i = begin + lane; i < end; i += DUCT_BAKE_GROUP_SIZE) {
        uint index = i;
        float w;
        if (parameters.operation == DUCT_BAKE_KERNEL_DISTANCE) {
            uint4 entry = work[parameters.coefficients + i];
            index = entry.x;
            w = asfloat(entry.y);
        } else
            w = asfloat(work[parameters.directions + i]).w;
        float4 value = LoadIndex(index);
        if (parameters.operation == DUCT_BAKE_KERNEL_STATISTICS || parameters.operation == DUCT_BAKE_KERNEL_VALIDATE_RADIANCE) {
            bool finiteInput = parameters.validationComponents == 1   ? isfinite(value.w)
                               : parameters.validationComponents == 2 ? all(isfinite(value.xyz))
                                                                      : all(isfinite(value));
            if (!finiteInput)
                fault |= 1;
        }
        if (parameters.operation == DUCT_BAKE_KERNEL_VALIDATE_RADIANCE)
            continue;
        if (parameters.operation == DUCT_BAKE_KERNEL_IRRADIANCE) {
            float3 dir = asfloat(work[parameters.directions + i]).xyz;
            sum.xyz += value.xyz * (w * max(0.0, dot(normal, dir)));
        } else if (parameters.operation == DUCT_BAKE_KERNEL_DISTANCE) {
            float d = min(abs(value.w) / parameters.maxDistance, 1.0);
            sum += float4(w * d, w * d * d, w, 0);
        } else {
            precise float2 corrected = float2(w, value.w < 0 ? w : 0) - error;
            precise float2 next = sum.xy + corrected;
            error = (next - sum.xy) - corrected;
            sum.xy = next;
            uint side = value.w < 0 ? 1 : 0;
            float d = abs(value.w);
            if (d < closest[side] || (d == closest[side] && index < closestIndex[side])) {
                closest[side] = d;
                closestIndex[side] = index;
            }
            if ((parameters.probeFlags & DUCT_BAKE_PROBE_COLLECT_FARTHEST) != 0 && side == 0 &&
                (d > sum.z || (d == sum.z && index < asuint(sum.w)))) {
                sum.z = d;
                sum.w = asfloat(index);
            }
        }
    }
    errors[lane] = error;
    faults[lane] = fault;
    sums[lane] = sum;
    if (parameters.operation == DUCT_BAKE_KERNEL_STATISTICS) {
        nearest[lane] = closest;
        nearestIndex[lane] = closestIndex;
    }
    GroupMemoryBarrierWithGroupSync();
    for (uint step = DUCT_BAKE_GROUP_SIZE / 2; step > 0; step >>= 1) {
        if (lane < step) {
            faults[lane] |= faults[lane + step];
            if (parameters.operation == DUCT_BAKE_KERNEL_STATISTICS) {
                precise float2 left = sums[lane].xy;
                precise float2 e = errors[lane];
                precise float2 y = sums[lane + step].xy - e;
                precise float2 next = left + y;
                e = (next - left) - y;
                left = next;
                y = -errors[lane + step] - e;
                next = left + y;
                e = (next - left) - y;
                sums[lane].xy = next;
                errors[lane] = e;
                if ((parameters.probeFlags & DUCT_BAKE_PROBE_COLLECT_FARTHEST) != 0) {
                    const float distance = sums[lane + step].z;
                    const uint index = asuint(sums[lane + step].w);
                    if (distance > sums[lane].z ||
                        (distance == sums[lane].z && index < asuint(sums[lane].w)))
                        sums[lane].zw = float2(distance, asfloat(index));
                }
            } else
                sums[lane] += sums[lane + step];
            if (parameters.operation == DUCT_BAKE_KERNEL_STATISTICS) {
                [unroll] for (uint side = 0; side < 2; ++side) {
                    float d = nearest[lane + step][side];
                    uint index = nearestIndex[lane + step][side];
                    if (d < nearest[lane][side] ||
                        (d == nearest[lane][side] && index < nearestIndex[lane][side])) {
                        nearest[lane][side] = d;
                        nearestIndex[lane][side] = index;
                    }
                }
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane == 0) {
        float4 result = sums[0];
        if (parameters.operation == DUCT_BAKE_KERNEL_STATISTICS)
            result.xy -= errors[0];
        if (parameters.operation == DUCT_BAKE_KERNEL_IRRADIANCE) {
            if (!all(isfinite(result.xyz)) || any(abs(result.xyz) > 65504))
                InterlockedOr(work[parameters.statisticsOffset].z, 2);
            result.w = 1;
        }
        if (parameters.operation == DUCT_BAKE_KERNEL_DISTANCE) {
            if (result.z == 0)
                InterlockedOr(work[parameters.statisticsOffset].z, 4);
            result = float4(DivideNormalized(result.x, result.z),
                            DivideNormalized(result.y, result.z), 0, result.z);
        }
        if (parameters.operation == DUCT_BAKE_KERNEL_STATISTICS || parameters.operation == DUCT_BAKE_KERNEL_VALIDATE_RADIANCE) {
            result = parameters.operation == DUCT_BAKE_KERNEL_VALIDATE_RADIANCE
                         ? 0
                         : float4(DivideNormalized(result.y, result.x), nearest[0], sums[0].z);
            work[parameters.outputOffset + job + 1] =
                parameters.operation == DUCT_BAKE_KERNEL_VALIDATE_RADIANCE
                    ? uint4(0xffffffff, 0xffffffff, faults[0], 0xffffffff)
                    : uint4(nearestIndex[0], faults[0],
                            (parameters.probeFlags & DUCT_BAKE_PROBE_COLLECT_FARTHEST) != 0 ? asuint(sums[0].w) : 0xffffffff);
        }
        work[parameters.outputOffset + job] = asuint(result);
    }
}
