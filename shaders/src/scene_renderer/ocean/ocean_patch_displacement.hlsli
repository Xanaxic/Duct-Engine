float2 OceanPatchRest(OceanPatch patch, float2 gridPosition) {
    const float spacing = patch.patchSize / 16.0;
    float2 rest = float2(patch.originX, patch.originZ) + gridPosition * spacing;
    const float2 uv = gridPosition / 16.0;
    const float morph = max(max((patch.coarseEdges & 1u) ? smoothstep(0.5, 1.0, 1.0 - uv.x) : 0.0,
                                (patch.coarseEdges & 2u) ? smoothstep(0.5, 1.0, uv.x) : 0.0),
                            max((patch.coarseEdges & 4u) ? smoothstep(0.5, 1.0, 1.0 - uv.y) : 0.0,
                                (patch.coarseEdges & 8u) ? smoothstep(0.5, 1.0, uv.y) : 0.0));
    const float coarseSpacing = 2.0 * spacing;
    rest = lerp(rest, floor(rest / coarseSpacing + 0.5) * coarseSpacing, morph);
    return rest;
}
float3 OceanMeshWave(float2 rest) {
    const float distance = OceanDistance(rest);
    float3 wave = 0.0;
    [unroll] for (uint c = 0; c < 4; ++c) {
        const float fade = CascadeFade(c, distance, ocean.shading.z);
        if (fade <= 1e-3) continue;
        const float length = kLengths[c];
        const float texelPx = length / ocean.lighting.w * max(ocean.projection.x, 1.0)
                           / (2.0 * max(distance, 1e-4) * max(ocean.projection.y, 1e-4));
        const float lod = clamp(log2(1.0 / max(texelPx, 1e-6)), 0.0, 8.0);
        wave += fade * displacement.SampleLevel(displacementSampler, float3(rest / length, c), lod).xyz;
    }
    return ocean.optics.y * wave;
}
float3 OceanPatchWorld(float2 rest) {
    return float3(rest.x, ocean.optics.x, rest.y) + OceanMeshWave(rest);
}
