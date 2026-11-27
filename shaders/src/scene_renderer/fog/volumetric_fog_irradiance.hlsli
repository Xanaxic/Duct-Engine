#define DUCT_FROXEL_IRRADIANCE
#include "../probes/irradiance_volume.hlsli"

// Unlike a surface receiver, air has no front hemisphere or geometric-normal bias.
bool FroxelProbeAmbient(float3 p, float3 ray, out float3 radiance) {
    radiance = 0.0;
    if (!IsInsideIrradianceVolume(p)) return false;
    int3 counts = int3(DUCT_GI_COUNTS.xyz);
    float3 spacing = (DUCT_GI_MAX.xyz - DUCT_GI_MIN.xyz) / float3(counts);
    float3 coordinate = clamp((p - DUCT_GI_MIN.xyz) / spacing - 0.5, 0.0, float3(counts - 1));
    int3 base = min(int3(floor(coordinate)), max(counts - 2, 0));
    float3 fraction = coordinate - float3(base);
    int columns = int(DUCT_GI_COUNTS.w);
    int rows = (counts.x * counts.y * counts.z + columns - 1) / columns;
    float2 energySize = float2(columns, rows) * 8.0;
    float2 geometrySize = float2(DUCT_GI_GEOMETRY.xy) * float2(16, 24);
    float2 forward = IrradianceOctEncode(ray) * 6.0;
    float2 backward = IrradianceOctEncode(-ray) * 6.0;
    float total = 0.0, visible = 0.0;
    bool valid = false;
    [loop] for (int corner = 0; corner < 8; ++corner) {
        int3 step = int3(corner & 1, (corner >> 1) & 1, corner >> 2);
        int3 cell = base + step;
        if (any(cell >= counts)) continue;
        int skyIndex = SkyProbeIndex(cell + 1);
        float4 data = SkyProbeData(skyIndex);
        if (data.w == 0.0) continue;
        valid = true;
        float3 trilinear = lerp(1.0 - fraction, fraction, float3(step));
        float weight = trilinear.x * trilinear.y * trilinear.z;
        if (weight == 0.0) continue;
        total += weight;
        float3 probe = DUCT_GI_MIN.xyz + (float3(cell) + 0.5) * spacing + data.xyz;
        float3 delta = p - probe;
        float distance = length(delta);
        float2 geometryUv = (GeometryTileOrigin(skyIndex) + 1.0 +
            14.0 * IrradianceOctEncode(distance > 0.0 ? delta / distance : ray)) / geometrySize;
        float2 moments = DUCT_GI_G(geometryUv);
        float gap = max(min(distance / DUCT_GI_MIN.w, 1.0) - moments.x, 0.0);
        float variance = max(moments.y - moments.x * moments.x, 0.0);
        if (gap > 0.0) {
            float probability = variance / (variance + gap * gap);
            weight *= probability * probability * probability;
        }
        if (weight == 0.0) continue;
        int index = cell.x + counts.x * (cell.y + counts.y * cell.z);
        float2 energyTile = float2(index % columns, index / columns) * 8.0 + 1.0;
        radiance += weight * (DUCT_GI_E((energyTile + forward) / energySize).rgb +
                              DUCT_GI_E((energyTile + backward) / energySize).rgb);
        visible += weight;
    }
    if (total > 0.0)
        radiance *= 0.15915494309 / max(visible, 0.2 * total);
    return valid;
}
