#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("r32ui")]]
#endif
RWTexture2DArray<uint> macroGrid : register(u0, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    // Layer 0 is ordered height; 1/2 and 3/4 bound candidate rest cells.
    macroGrid[uint3(id.xy, 0)] = 0u;
    macroGrid[uint3(id.xy, 1)] = 0xffffffffu;
    macroGrid[uint3(id.xy, 2)] = 0xffffffffu;
    macroGrid[uint3(id.xy, 3)] = 0u;
    macroGrid[uint3(id.xy, 4)] = 0u;
}
