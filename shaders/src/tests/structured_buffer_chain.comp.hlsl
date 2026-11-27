#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<uint4> records : register(u0, space0);

[numthreads(1, 1, 1)]
void main() {
    records[1] = records[0].zyxw + uint4(8, 4, 2, 0);
}
