float3 WavePoint(float2 q, float width) {
    float3 s = float3(q.x, ocean.optics.x, q.y);
    [unroll] for (uint c = 0; c < 4; ++c) {
        float lod = max(0, log2(width * ocean.lighting.w / kLengths[c]));
        s += ocean.optics.y *
             displacement.SampleLevel(displacementSampler, float3(q / kLengths[c], c), lod).xyz;
    }
    return s;
}
