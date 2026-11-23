Texture2D<float4> inputDepth : register(t0, space0);
Texture2D<float4> inputNormal : register(t1, space0);
RWStructuredBuffer<uint4> Pixels : register(u2, space0);
cbuffer Readback : register(b0, space1) { uint4 extent; };

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint2 p = id.xy;
    if (any(p >= extent.xy)) return;
    uint4 b = extent.z != 0u
        ? uint4(floor(inputNormal.Load(int3(p, 0)) * 255.0 + 0.5)) : 0u;
    uint packed = b.r | (b.g << 8u) | (b.b << 16u) | (b.a << 24u);
    float3 value = inputDepth.Load(int3(p, extent.w)).rgb;
    Pixels[p.y * extent.x + p.x] = uint4(asuint(value.r), packed, asuint(value.gb));
}
