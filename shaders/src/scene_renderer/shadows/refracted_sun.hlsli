// Directional sunlight below the still water. Light reaching a submerged receiver crossed the
// surface toward the sun along its refracted direction: above-water casters shade the entry
// through the cascades, submerged casters shade the path through the refracted shadow atlas.
// Both see an extended source, the refracted sun disk widened by the wave slopes, so penumbrae
// grow with the distance to the caster and with sea roughness.

static const float kRefractedSunEta = 1.0 / 1.333;

// Source radius per metre of underwater path.
float UnderwaterSourceRadius(float3 L, float3 mean) {
    // Tilting the surface normal turns the refracted ray by |eta cos(i) - cos(t)| per radian.
    // A uniform disk of radius R deviates R/2 per axis; the slopes deviate √(2σ²)/2.
    const float waves = abs(kRefractedSunEta * L.y + mean.y) * underwaterSun.z;
    const float sun = kRefractedSunEta * pcssParams.x;
    return sqrt(waves * waves + sun * sun);
}

float3 CascadeCoordinate(int cascade, float3 world) {
    const float4 clip = DUCT_CSM_PROJECT(cascade, float4(world, 1.0));
    float3 coord = clip.xyz / clip.w;
    coord.xy = coord.xy * 0.5 + 0.5;
    return coord;
}

// Mean cascade sunlight over a disk of the water surface. A wide disk moves to a coarser
// cascade, so the same taps cover it.
float SurfaceSunVisibility(float3 entry, float radius, float3 L, float2 pixel) {
    if (DUCT_CSM_FLAGS.x == 0u)
        return 1.0;
    const float depth = dot(entry - DUCT_CSM_CAMERA.xyz, DUCT_CSM_VIEW.xyz);
    if (depth < DUCT_CSM_VIEW.w || depth > DUCT_CSM_SPLIT.w)
        return 1.0;
    int cascade = depth <= DUCT_CSM_SPLIT.x ? 0 : depth <= DUCT_CSM_SPLIT.y ? 1 :
                  depth <= DUCT_CSM_SPLIT.z ? 2 : 3;
    float3 coord = CascadeCoordinate(cascade, entry);
    [loop] while (cascade < 3 && radius > 8 * DUCT_CSM_TEXEL_WORLD[cascade]) {
        const float3 coarser = CascadeCoordinate(cascade + 1, entry);
        if (DUCT_CSM_OUTSIDE(coarser))
            break;
        ++cascade;
        coord = coarser;
    }
    if (DUCT_CSM_OUTSIDE(coord))
        return 1.0;
    const float tw = DUCT_CSM_TEXEL_WORLD[cascade];
    const float dr = DUCT_CSM_DEPTH_RANGE[cascade];
    // Extrapolate the water plane across the disk: dZ/dU = dot(N,U) / dot(N,L) with N up.
    const float2 slope = float2(normalize(DUCT_CSM_ROW(cascade, 0)).y,
                                normalize(DUCT_CSM_ROW(cascade, 1)).y) / max(L.y, 0.1);
    const float2 dzPerTexel = slope * (tw / dr);
    const float bias = DUCT_CSM_OFFSETS.x * tw / dr;
    const float2 centre = coord.xy * DUCT_CSM_PARAMS.z;
    const float taps = max(radius / tw, 0.75);
    const float rotation = CsmRotation(pixel, entry, tw);
    float visible = 0.0;
    [unroll] for (uint i = 0; i < 16; ++i) {
        const float r = sqrt((float(i) + 0.5) / 16.0) * taps;
        const float theta = float(i) * 2.39996323 + rotation;
        visible += CsmBilinearCompare(cascade, centre + r * float2(cos(theta), sin(theta)), centre,
                                      coord.z, dzPerTexel, bias);
    }
    return visible / 16.0;
}

struct RefractedFootprint {
    float4 depth, weight, plane;
};

// Bilinear 2x2 footprint inside one atlas level, ordered as CsmGatherFootprint orders it.
RefractedFootprint RefractedGather(float2 tap, float2 receiver, float depth, float2 dzPerTexel,
                                   float2 levelMin, float side, float2 atlas) {
    tap = clamp(tap, levelMin + 0.5, levelMin + side - 0.5);
    const float2 fraction = frac(tap - 0.5);
    const float2 base = tap - fraction;
    const float z00 = depth + dot(dzPerTexel, base - receiver);
    RefractedFootprint f;
    f.depth = uRefractedShadow.GatherRed(uRefractedShadowSampler, (base + 0.5) / atlas);
    f.plane = z00 + float4(dzPerTexel.y, dzPerTexel.x + dzPerTexel.y, dzPerTexel.x, 0.0);
    f.weight = float4((1.0 - fraction.x) * fraction.y, fraction.x * fraction.y,
                      fraction.x * (1.0 - fraction.y), (1.0 - fraction.x) * (1.0 - fraction.y));
    return f;
}

float4 RefractedOccluded(RefractedFootprint f, float bias) {
    return 1.0 - step(min(f.plane - bias, 1.0), f.depth);
}

// Fraction of the source that submerged casters leave visible along the path. Penumbrae widen
// with the caster's distance.
float RefractedSunVisibility(float3 p, float3 nr, float source, float2 pixel) {
    if (underwaterSun.w == 0.0)
        return 1.0;
    uint width, height;
    uRefractedShadow.GetDimensions(width, height);
    const float side = float(height);
    const float2 atlas = float2(width, height);
    const float path = underwaterSun.y;
    const float maxTaps = 24.0;
    float3 coord[2];
    float texel[2], reach[2];
    bool inside[2];
    [unroll] for (uint i = 0; i < 2; ++i) {
        texel[i] = 2.0 / (refractedShadowMatrix[i][0][0] * side);
        const float4 clip = mul(refractedShadowMatrix[i], float4(p, 1.0));
        coord[i] = float3(clip.xy * 0.5 + 0.5, clip.z);
        reach[i] = clamp(clip.z * path * source / texel[i], 1.0, maxTaps);
        const float margin = (reach[i] + 2.0) / side;
        inside[i] = all(coord[i].xy > margin) && all(coord[i].xy < 1.0 - margin);
    }
    // The coarse level serves receivers beyond the fine one and penumbrae wider than its taps.
    const uint level = inside[0] && !(reach[0] >= maxTaps && inside[1]) ? 0 : 1;
    if (!inside[level] || coord[level].z <= 0.0 || coord[level].z >= 1.0)
        return 1.0;
    const float zp = coord[level].z;
    const float tw = texel[level];
    // Depth gradient of the receiver plane per atlas texel, from two of its tangents.
    const float3x3 rows = float3x3(refractedShadowMatrix[level][0].xyz * (0.5 * side),
                                   refractedShadowMatrix[level][1].xyz * (0.5 * side),
                                   refractedShadowMatrix[level][2].xyz);
    const float3 t1 = normalize(cross(nr, abs(nr.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0)));
    const float3 a = mul(rows, t1), b = mul(rows, cross(nr, t1));
    const float det = a.x * b.y - a.y * b.x;
    float2 dzPerTexel =
        abs(det) > 1e-6 ? float2(a.z * b.y - b.z * a.y, a.x * b.z - b.x * a.z) / det : 0.0;
    const float limit = 4.0 * tw / path;
    if (length(dzPerTexel) > limit)
        dzPerTexel *= limit / length(dzPerTexel);
    const float bias = 1.5 * tw / path;
    const float2 levelMin = float2(level * side, 0.0);
    const float2 centre = levelMin + coord[level].xy * side;
    const float rotation = CsmRotation(pixel, p, tw);

    float blocker = 0.0, blockers = 0.0;
    [unroll] for (uint j = 0; j < 16; ++j) {
        const float r = (float(j) + 0.5) / 16.0 * reach[level];
        const float theta = float(j) * 2.39996323 + rotation;
        const RefractedFootprint f = RefractedGather(centre + r * float2(cos(theta), sin(theta)),
                                                     centre, zp, dzPerTexel, levelMin, side, atlas);
        const float4 w = f.weight * RefractedOccluded(f, bias);
        blocker += dot(w, f.depth);
        blockers += dot(w, 1.0);
    }
    if (blockers == 0.0)
        return 1.0;
    const float gap = max(zp - blocker / blockers, 0.0) * path;
    const float radius = clamp(gap * source / tw, 0.75, maxTaps);
    float visible = 0.0;
    [unroll] for (uint k = 0; k < 16; ++k) {
        const float r = sqrt((float(k) + 0.5) / 16.0) * radius;
        const float theta = float(k) * 2.39996323 + rotation + 1.57079633;
        const RefractedFootprint f = RefractedGather(centre + r * float2(cos(theta), sin(theta)),
                                                     centre, zp, dzPerTexel, levelMin, side, atlas);
        visible += 1.0 - dot(f.weight, RefractedOccluded(f, bias));
    }
    // Fade into the unmapped distance across the coarse level's outer margin.
    const float2 edge = min(coord[1].xy, 1.0 - coord[1].xy);
    return lerp(1.0, visible / 16.0, smoothstep(0.0, 0.05, min(edge.x, edge.y)));
}

// Sun visibility at a receiver below the still water, along the mean refracted ray.
float UnderwaterSunVisibility(float3 p, float3 nr, float3 L, float2 pixel) {
    const float3 mean = refract(-L, float3(0, 1, 0), kRefractedSunEta);
    const float path = max(underwaterSun.x - p.y, 0.0) / -mean.y;
    const float source = UnderwaterSourceRadius(L, mean);
    return SurfaceSunVisibility(p - mean * path, path * source, L, pixel) *
           RefractedSunVisibility(p, nr, source, pixel);
}
