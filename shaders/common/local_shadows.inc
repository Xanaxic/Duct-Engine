// Forward Shadow set: 4 header words, 64 * 8 light words, 128 * 24 face words.
// Columns are explicit: never reinterpret a HLSL matrix constructor as column-major.
struct LocalShadowFace {
    float4 c0, c1, c2, c3;
    float3 right, down, forward;
    float4 tile;
    float4 projection;
};

float4 LocalShadowVector(uint word) {
    return asfloat(uint4(DUCT_LOCAL_WORD(word), DUCT_LOCAL_WORD(word + 1u),
                         DUCT_LOCAL_WORD(word + 2u), DUCT_LOCAL_WORD(word + 3u)));
}

LocalShadowFace ReadLocalShadowFace(uint slot) {
    uint word = 516u + slot * 24u;
    LocalShadowFace face;
    face.c0 = LocalShadowVector(word);
    face.c1 = LocalShadowVector(word + 4u);
    face.c2 = LocalShadowVector(word + 8u);
    face.c3 = LocalShadowVector(word + 12u);
    face.tile = float4(DUCT_LOCAL_WORD(word + 16u), DUCT_LOCAL_WORD(word + 17u),
                       DUCT_LOCAL_WORD(word + 18u), DUCT_LOCAL_WORD(word + 19u));
    face.projection = LocalShadowVector(word + 20u);
    face.right = float3(face.c0.x, face.c1.x, face.c2.x) * face.projection.z;
    face.down = float3(face.c0.y, face.c1.y, face.c2.y) * face.projection.w;
    face.forward = float3(face.c0.w, face.c1.w, face.c2.w);
    return face;
}

float4 ProjectLocalShadow(LocalShadowFace face, float3 p) {
    return face.c0 * p.x + face.c1 * p.y + face.c2 * p.z + face.c3;
}

uint CanonicalLocalShadowFace(float3 v) {
    float3 a = abs(v);
    if (a.x >= a.y && a.x >= a.z) return v.x >= 0.0 ? 0u : 1u;
    if (a.y >= a.z) return v.y >= 0.0 ? 2u : 3u;
    return v.z >= 0.0 ? 4u : 5u;
}

uint LocalShadowSlot(uint canonical, uint first, uint mask) {
    return first + uint(DUCT_LOCAL_POPCOUNT(mask & ((1u << canonical) - 1u)));
}

uint LocalShadowReceiverFace(uint kind, float3 p, float3 origin, LocalShadowFace hemisphere) {
    if (kind == 0u) return 0u;
    if (kind == 1u) return CanonicalLocalShadowFace(p - origin);
    float4 clip = ProjectLocalShadow(hemisphere, p);
    float3 local = float3(-clip.x * hemisphere.projection.z,
                          -clip.y * hemisphere.projection.w, clip.w);
    return local.z > 0.0 ? CanonicalLocalShadowFace(local) : 5u;
}

float LocalShadowDepth(float z, float2 clip) {
    return (clip.y / (clip.y - clip.x)) * (1.0 - clip.x / z);
}

float LocalShadowLinearDepth(float d, float2 clip) {
    return (clip.x * clip.y) / (clip.y - d * (clip.y - clip.x));
}

float3 LocalShadowRay(LocalShadowFace face, float2 ndc) {
    return face.forward + face.right * (ndc.x * face.projection.z) +
           face.down * (ndc.y * face.projection.w);
}

struct LocalShadowTap {
    bool valid;
    float stored, reference;
    float3 ray;
    float2 clip;
};

LocalShadowTap ReadLocalShadowTap(LocalShadowFace center, float3 p, float3 normal, float3 origin,
                                 float2 pixel, float2 offset, float t, float bias,
                                 uint kind, uint first, uint mask, uint canonical,
                                 LocalShadowFace hemisphere, float atlasSize, bool centerOnly) {
    LocalShadowTap tap;
    tap.valid = false;
    tap.stored = tap.reference = 1.0;
    tap.ray = center.forward;
    tap.clip = center.projection.xy;

    LocalShadowFace face = center;
    float2 tapPixel = pixel + offset;
    if (!centerOnly) {
        float3 candidate = LocalShadowRay(center, tapPixel * (2.0 / center.tile.z) - 1.0);
        uint target = canonical;
        if (kind == 1u) target = CanonicalLocalShadowFace(candidate);
        if (kind == 2u) {
            float3 local = float3(-dot(hemisphere.right, candidate), -dot(hemisphere.down, candidate),
                                   dot(hemisphere.forward, candidate));
            if (local.z <= 0.0) return tap;
            target = CanonicalLocalShadowFace(local);
        }
        if (target != canonical)
            face = ReadLocalShadowFace(LocalShadowSlot(target, first, mask));
        float axial = dot(face.forward, candidate);
        float2 rayNdc = float2(dot(face.right, candidate), dot(face.down, candidate)) /
                        (axial * face.projection.zw);
        tapPixel = (rayNdc * 0.5 + 0.5) * face.tile.z;
    }
    // Point-sampled depth represents the ray through the texel center, including at a clamp.
    float2 texel = clamp(floor(tapPixel) + 0.5,
                         float2(0.5, 0.5), face.tile.zz - 0.5);
    float3 ray = LocalShadowRay(face, texel * (2.0 / face.tile.z) - 1.0);
    float centerZ = dot(face.forward, p - origin);
    // Past a seam, measure the center point and intersection along the target face's axis.
    float denom = dot(normal, normalize(ray));
    float plane = dot(normal, p - origin);
    float receiverZ = centerZ;
    if (abs(denom) >= 0.05) {
        float crossing = plane / dot(normal, ray);
        if (crossing > 0.0) {
            float limit = 4.0 * t * length(offset);
            receiverZ += clamp(crossing - centerZ, -limit, limit);
        }
    }
    tap.valid = true;
    tap.stored = DUCT_LOCAL_DEPTH((face.tile.xy + texel) / atlasSize);
    tap.clip = face.projection.xy;
    tap.reference = LocalShadowDepth(max(tap.clip.x, receiverZ - bias), tap.clip);
    tap.ray = ray;
    return tap;
}

float2 LocalShadowDisk(uint i, float count, float angle) {
    float phi = float(i) * 2.39996323 + angle;
    return sqrt((float(i) + 0.5) / count) * float2(cos(phi), sin(phi));
}

#include "shadow_rotation.inc"

float LocalShadowRotation(float2 pixel, float3 p, float3 origin, float t,
                          LocalShadowFace lightSpace, uint kind) {
    if (DUCT_LOCAL_FLAGS.z == 0u)
        return ViewportShadowRotation(pixel, DUCT_LOCAL_FLAGS.w);
    float3 v = p - origin;
    if (kind != 1u)
        v = float3(dot(lightSpace.right, v), dot(lightSpace.down, v), dot(lightSpace.forward, v));
    uint3 q = DUCT_LOCAL_UINT(int3(floor(v / max(t, 0.001))));
    // Cluster indices can change between capture faces. Hash physical light parameters instead.
    uint3 light = DUCT_LOCAL_FLOAT_BITS(origin);
    uint key = light.x ^ ShadowNoiseBits(light.y) ^ ShadowNoiseBits(light.z ^ kind);
    uint bits = ShadowNoiseBits(q.x * 747796405u ^ q.y * 2891336453u ^
                                     q.z * 277803737u ^ key);
    return 6.28318530718 * (float(bits >> 8u) / 16777216.0);
}

float2 LocalShadowDerivative(LocalShadowFace face, float2 ndc, float z, float3 axis) {
    float dz = dot(face.forward, axis);
    float2 xy = float2(dot(face.right, axis), dot(face.down, axis));
    return (xy / face.projection.zw - ndc * dz) * (0.5 * face.tile.z / z);
}

struct LocalShadowEllipse { float2 x, y; };

LocalShadowEllipse ClampLocalShadowEllipse(float2 a, float2 b, float minRadius) {
    // Principal axes of J*J^T. Clamp singular values, not the source column lengths.
    float xx = a.x * a.x + b.x * b.x;
    float yy = a.y * a.y + b.y * b.y;
    float xy = a.x * a.y + b.x * b.y;
    float difference = xx - yy;
    float majorSq = 0.5 * (xx + yy + length(float2(difference, 2.0 * xy)));
    float major = sqrt(max(majorSq, 0.0));
    float minor = major > 0.0 ? abs(a.x * b.y - a.y * b.x) / major : 0.0;
    float2 u = xx >= yy ? float2(majorSq - yy, xy) : float2(xy, majorSq - xx);
    u = dot(u, u) > 0.0 ? normalize(u) : float2(1.0, 0.0);
    LocalShadowEllipse ellipse;
    ellipse.x = u * clamp(major, minRadius, 8.0);
    ellipse.y = float2(-u.y, u.x) * clamp(minor, minRadius, 8.0);
    return ellipse;
}

bool PointKernelStaysOnFace(LocalShadowFace face, float2 pixel, LocalShadowEllipse kernel) {
    // The atlas tile includes a gutter; the actual cube face ends where |ndc*tangent| = 1.
    // A conservative box enclosing the ellipse is sufficient to prove all taps stay inside.
    float halfTile = 0.5 * face.tile.z;
    float2 bound = (abs(pixel - halfTile) + abs(kernel.x) + abs(kernel.y)) * face.projection.zw;
    return max(bound.x, bound.y) < halfTile;
}

float SampleLocalShadow(uint clusterIndex, float3 p, float3 normal, float3 origin,
                        float3 lightDirection, float2 pixel, float3 rectX, float3 rectY) {
    if (DUCT_LOCAL_FLAGS.y == 0u) return 1.0;
    uint count = DUCT_LOCAL_WORD(0u);
    if (count == 0u) return 1.0;
    // Six decisions find the greatest key <= clusterIndex, followed by equality.
    uint index = 0u;
    for (uint stride = 32u; stride != 0u; stride >>= 1u) {
        uint candidate = index + stride;
        if (candidate < count) {
            if (DUCT_LOCAL_WORD(4u + 8u * candidate) <= clusterIndex)
                index = candidate;
        }
    }
    uint word = 4u + 8u * index;
    if (DUCT_LOCAL_WORD(word) != clusterIndex) return 1.0;
    uint first = DUCT_LOCAL_WORD(word + 1u);
    uint mask = DUCT_LOCAL_WORD(word + 2u);
    uint kind = DUCT_LOCAL_WORD(word + 3u);
    float4 settings = LocalShadowVector(word + 4u);
    float atlasSize = float(DUCT_LOCAL_WORD(2u));

    LocalShadowFace basis = ReadLocalShadowFace(first + (kind == 2u ? 4u : 0u));
    uint canonical = LocalShadowReceiverFace(kind, p, origin, basis);
    if ((mask & (1u << canonical)) == 0u) return 1.0;
    LocalShadowFace center = basis;
    if (canonical != (kind == 2u ? 4u : 0u))
        center = ReadLocalShadowFace(LocalShadowSlot(canonical, first, mask));
    float4 clip = ProjectLocalShadow(center, p);
    if (clip.w <= center.projection.x) return 1.0;
    float t = (2.0 * clip.w / center.tile.z) * max(center.projection.z, center.projection.w);
    float c = clamp(dot(normal, lightDirection), 0.0, 1.0);
    float slope = min(sqrt(max(1.0 - c * c, 0.0)) / max(c, 0.1), 4.0);
    float bias = min(settings.x * t * (0.25 + slope), 0.25);
    float rotation = LocalShadowRotation(pixel, p, origin, t, basis, kind);
    p += normal * min(settings.y * t * (1.0 - c), 0.25);
    uint adjusted = LocalShadowReceiverFace(kind, p, origin, basis);
    if ((mask & (1u << adjusted)) == 0u) return 1.0;
    if (adjusted != canonical)
        center = ReadLocalShadowFace(LocalShadowSlot(adjusted, first, mask));
    clip = ProjectLocalShadow(center, p);
    if (clip.w <= center.projection.x) return 1.0;
    float2 ndc = clip.xy / clip.w;
    float2 target = (ndc * 0.5 + 0.5) * center.tile.z;

    bool isRect = kind == 2u && settings.w > 0.0;
    bool usePcss = isRect || settings.z > 0.0;
    LocalShadowEllipse kernel;
    if (!usePcss) {
        kernel.x = float2(1.75, 0.0);
        kernel.y = float2(0.0, 1.75);
    } else {
        float3 axisX = rectX * settings.z;
        float3 axisY = rectY * settings.w;
        if (!isRect) {
            float3 d = normalize(p - origin);
            float3 a = abs(d);
            float3 axis = a.x <= min(a.y, a.z) ? float3(1, 0, 0)
                        : a.y <= a.z ? float3(0, 1, 0) : float3(0, 0, 1);
            float3 u = normalize(cross(d, axis));
            axisX = u * settings.z;
            axisY = cross(d, u) * settings.z;
        }
        float2 x = LocalShadowDerivative(center, ndc, clip.w, axisX);
        float2 y = LocalShadowDerivative(center, ndc, clip.w, axisY);
        float searchScale = max(clip.w / center.projection.x - 1.0, 0.0);
        LocalShadowEllipse search = ClampLocalShadowEllipse(x * searchScale, y * searchScale, 0.0);
        float blockerDepth = 0.0;
        uint blockers = 0u;
        bool centerOnly = kind == 1u && PointKernelStaysOnFace(center, target, search);
        for (uint i = 0u; i < 16u; ++i) {
            float2 disk = LocalShadowDisk(i, 16.0, rotation);
            LocalShadowTap tap = ReadLocalShadowTap(
                center, p, normal, origin, target, search.x * disk.x + search.y * disk.y,
                t, bias, kind, first, mask, adjusted, basis, atlasSize, centerOnly);
            if (tap.valid && tap.stored < tap.reference) {
                // The world sample is origin + ray * zTap. Reproject its distance on the
                // center axis before averaging blockers from different cube faces.
                blockerDepth += LocalShadowLinearDepth(tap.stored, tap.clip) *
                                dot(center.forward, tap.ray);
                ++blockers;
            }
        }
        if (blockers == 0u) return 1.0;
        float scale = max(clip.w / (blockerDepth / float(blockers)) - 1.0, 0.0);
        kernel = ClampLocalShadowEllipse(x * scale, y * scale, 0.75);
    }
    uint taps = usePcss ? 24u : 16u;
    float visible = 0.0;
    uint valid = 0u;
    bool centerOnly = usePcss && kind == 1u && PointKernelStaysOnFace(center, target, kernel);
    for (uint i = 0u; i < taps; ++i) {
        float2 disk = LocalShadowDisk(i, float(taps), rotation);
        LocalShadowTap tap = ReadLocalShadowTap(
            center, p, normal, origin, target, kernel.x * disk.x + kernel.y * disk.y,
            t, bias, kind, first, mask, adjusted, basis, atlasSize, centerOnly);
        if (tap.valid) {
            visible += tap.reference <= tap.stored ? 1.0 : 0.0;
            ++valid;
        }
    }
    if (valid > 0u) return visible / float(valid);
    LocalShadowTap tap = ReadLocalShadowTap(
        center, p, normal, origin, target, float2(0.0, 0.0), t, bias,
        kind, first, mask, adjusted, basis, atlasSize, false);
    return tap.reference <= tap.stored ? 1.0 : 0.0;
}
