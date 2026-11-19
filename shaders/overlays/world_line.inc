// Twelve edges, each expanded to a screen-space quad. Clip endpoints before division so
// crossing the near plane cannot stretch an edge across the viewport. Logical NDC is Y-down.
float3 BoxCorner(uint edge) {
    uint index = edge % 4;
    float u = float(index & 1);
    float v = float(index >> 1);
    return edge < 4 ? float3(0, u, v) : edge < 8 ? float3(u, 0, v) : float3(u, v, 0);
}

float3 BoxEdgeAxis(uint edge) {
    return edge < 4 ? float3(1, 0, 0) : edge < 8 ? float3(0, 1, 0) : float3(0, 0, 1);
}

bool ClipWorldLine(inout float4 a, inout float4 b, float da, float db) {
    if (da < 0 && db < 0)
        return false;
    if (da < 0)
        a = DuctLerp(a, b, da / (da - db));
    else if (db < 0)
        b = DuctLerp(a, b, da / (da - db));
    return true;
}

float4 WorldLinePosition(float4 a, float4 b, uint vertex, float2 viewport, float width) {
    if (!ClipWorldLine(a, b, a.z, b.z) || !ClipWorldLine(a, b, a.w - a.z, b.w - b.z) ||
        a.w <= 0 || b.w <= 0)
        return float4(0, 0, -1, 1);
    float2 delta = (b.xy / b.w - a.xy / a.w) * viewport;
    float lengthSquared = dot(delta, delta);
    if (lengthSquared < 0.0001)
        return float4(0, 0, -1, 1);
    float2 normal = float2(-delta.y, delta.x) / sqrt(lengthSquared);
    float side = vertex == 2 || vertex == 4 || vertex == 5 ? 1.0 : -1.0;
    float4 position = vertex == 1 || vertex == 2 || vertex == 4 ? b : a;
    position.xy += normal * (width / viewport) * side * position.w;
    return position;
}
