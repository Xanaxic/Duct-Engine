struct LightShaftParameters {
    uint4 extents;          // Full width/height, half width/height.
    float4 sunUvScale;      // Unclamped sun UV, redistribution scale, unused.
    float4 sunDirection;    // Unit view-space direction toward the sun.
    float4 sunRadiance;     // Effective solar irradiance / pi.
    float4 inverseXY;       // Logical inverse projection x/y scales and offsets.
    float4 inverseDepth;    // Logical inverse projection z and w scales/offsets.
};

#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<LightShaftParameters> parameters;
#else
ConstantBuffer<LightShaftParameters> parameters : register(b0, space1);
#endif

float2 ShaftUv(uint2 pixel) {
    return (float2(pixel) + 0.5) / float2(parameters.extents.xy);
}

float ShaftEdge(uint2 pixel) {
    float2 center = float2(pixel) + 0.5;
    float2 edge = min(center, float2(parameters.extents.xy) - center);
    return smoothstep(0.0, 8.0, min(edge.x, edge.y));
}

float3 ShaftDonor(float3 hdr, uint2 pixel, float edge) {
    float2 xy = (2.0 * ShaftUv(pixel) - 1.0) * parameters.inverseXY.xy +
                parameters.inverseXY.zw;
    float3 ray = normalize(float3(xy, -1.0));
    float facing = smoothstep(0.35, 0.85, dot(ray, parameters.sunDirection.xyz));
    return edge * min(max(hdr, 0.0), parameters.sunRadiance.xyz) * facing;
}

float ShaftReceiver(float depth, float edge) {
    const float2 zw = depth * parameters.inverseDepth.xz + parameters.inverseDepth.yw;
    return edge * smoothstep(0.5, 4.0, -zw.x / zw.y);
}
