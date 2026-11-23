float SliceDepth(uint slice) {
    float t = float(slice) / 24.0;
    if (clusterView.depth.z != 0.0) {
        return clusterView.depth.x * exp(t * clusterView.depth.w);
    }
    return lerp(clusterView.depth.x, clusterView.depth.y, t);
}

float3 AtDepth(float2 ndc, float depth) {
    float4 nearPoint = mul(clusterView.inverseProjection, float4(ndc, 0.0, 1.0));
    if (clusterView.depth.z != 0.0) {
        return nearPoint.xyz * (-depth / nearPoint.z);
    }
    return float3(nearPoint.xy / nearPoint.w, -depth);
}

float4 InwardPlane(float3 a, float3 b, float3 c, float3 center) {
    float3 normal = normalize(cross(b - a, c - a));
    if (dot(normal, center - a) < 0.0) {
        normal = -normal;
    }
    return float4(normal, -dot(normal, a));
}

void MakeCellPlanes(uint3 cell) {
    const float2 scale = 2.0 / float2(clusterView.extent.xy);
    const float2 lo = float2(32u * cell.xy) * scale - 1.0;
    const float2 hi = float2(min(32u * (cell.xy + 1u), clusterView.extent.xy)) * scale - 1.0;
    const float nearDepth = SliceDepth(cell.z);
    const float farDepth = SliceDepth(cell.z + 1);
    const float3 a = AtDepth(lo, nearDepth);
    const float3 b = AtDepth(float2(hi.x, lo.y), nearDepth);
    const float3 c = AtDepth(hi, nearDepth);
    const float3 d = AtDepth(float2(lo.x, hi.y), nearDepth);
    const float3 e = AtDepth(lo, farDepth);
    const float3 f = AtDepth(float2(hi.x, lo.y), farDepth);
    const float3 g = AtDepth(hi, farDepth);
    const float3 h = AtDepth(float2(lo.x, hi.y), farDepth);
    const float3 center = (a + b + c + d + e + f + g + h) * 0.125;
    planes[0] = InwardPlane(a, b, d, center);
    planes[1] = InwardPlane(e, f, h, center);
    planes[2] = InwardPlane(a, d, e, center);
    planes[3] = InwardPlane(b, c, f, center);
    planes[4] = InwardPlane(a, b, e, center);
    planes[5] = InwardPlane(d, c, h, center);
}

bool IntersectsCell(uint light) {
    const uint address = light * 16u;
    const float3 position = asfloat(uint3(lightTable[address], lightTable[address + 1u],
                                         lightTable[address + 2u]));
    const float radius = asfloat(lightTable[address + 3u]);
    const float3 center = mul(clusterView.view, float4(position, 1.0)).xyz;
    const float tolerance = 1e-5 * max(1.0, max(radius, length(center)));
    for (uint i = 0; i < 6; ++i) {
        const float4 plane = planes[i];
        if (dot(plane.xyz, center) + plane.w < -radius - tolerance) {
            return false;
        }
    }
    const float cosOuter = asfloat(lightTable[address + 7u]);
    const uint kind = lightTable[address + 13u] & 0x7fffffffu;
    if (kind != 1u || cosOuter <= 0.017452407) {
        return true;
    }
    const float3 axis = mul(clusterView.view, float4(
        asfloat(uint3(lightTable[address + 4u], lightTable[address + 5u],
                      lightTable[address + 6u])), 0.0)).xyz;
    const float baseRadius = radius * sqrt(max(1.0 - cosOuter * cosOuter, 0.0)) / cosOuter;
    for (uint i = 0; i < 6; ++i) {
        const float4 plane = planes[i];
        const float nd = dot(plane.xyz, axis);
        const float base = radius * nd + baseRadius * sqrt(max(1.0 - nd * nd, 0.0));
        if (dot(plane.xyz, center) + plane.w + max(0.0, base) < -tolerance) {
            return false;
        }
    }
    return true;
}

void BuildLightMask(uint3 group, uint lane) {
    const uint3 cell = group + dispatchOrigin.firstCell.xyz;
    if (lane == 0u) {
        MakeCellPlanes(cell);
    }
    DUCT_CLUSTER_BARRIER();
    const uint cellIndex = (cell.z * clusterView.grid.y + cell.y) * clusterView.grid.x + cell.x;
    const uint maskStart = 16u * clusterView.grid.w + cellIndex * clusterView.grid.z;
    for (uint word = lane; word < clusterView.grid.z; word += 32u) {
        uint mask = 0u;
        const uint first = word * 32u;
        const uint count = min(32u, clusterView.grid.w - first);
        for (uint bit = 0u; bit < count; ++bit) {
            if (IntersectsCell(first + bit)) {
                mask |= 1u << bit;
            }
        }
        lightTable[maskStart + word] = mask;
    }
}
