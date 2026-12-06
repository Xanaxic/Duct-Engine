#ifdef __spirv__
[[vk::binding(0,0),vk::image_format("rgba32f")]]
#endif
RWTexture2DArray<float4> spectrum : register(u0);
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID) { spectrum[id]=0; }
