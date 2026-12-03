// C0+C1 reconstruction shared by the conservative raster and leaf tracing.
static const uint kMacroTiles = 256;
static const float kMacroCell = 4.0;
static const uint kMacroRestTiles = 512;
static const float kMacroRestCell = 4.0;
struct MacroSurface {
    float4 anchor;   // world XZ origin, elevation, wave scale
    float4 wave;     // observer XYZ, altitude blend
    float4 settings; // distance fade scale
};

float3 MacroVertex(uint2 corner, MacroSurface surface, Texture2DArray<float4> field,
                   SamplerState samplerState) {
    const float2 rest = surface.anchor.xy + float2(corner) * kMacroRestCell - 512.0;
    const float distance = length(float3(rest - surface.wave.xz,
                                       surface.wave.w * (surface.wave.y - surface.anchor.z)));
    float3 result = float3(rest.x, surface.anchor.z, rest.y);
    [unroll] for (uint i = 0; i < 2; ++i) {
        const float fade = CascadeFade(i, distance, surface.settings.x);
        if (fade > 1e-3)
            result += (surface.anchor.w * fade) *
                      field.SampleLevel(samplerState, float3(rest / kLengths[i], i), 0).xyz;
    }
    return result;
}

uint OrderedHeight(float height) {
    const uint bits = asuint(height);
    return (bits & 0x80000000u) ? ~bits : bits ^ 0x80000000u;
}

float DecodeHeight(uint value) {
    return asfloat((value & 0x80000000u) ? value ^ 0x80000000u : ~value);
}
