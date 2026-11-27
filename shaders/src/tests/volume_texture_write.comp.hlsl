#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("rgba16f")]]
#endif
RWTexture3D<float4> volumeMip : register(u0, space0);

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    volumeMip[id] = float4(16 + 8 * id.z, id.x, id.y, 1);
}
