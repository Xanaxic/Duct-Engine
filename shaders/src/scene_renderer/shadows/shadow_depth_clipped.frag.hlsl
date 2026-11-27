struct PixelInput {
#ifndef __spirv__
    float4 position : SV_Position;
#endif
#ifdef __spirv__
    [[vk::location(3)]]
#endif
    float planeDist : TEXCOORD3;
};

void main(PixelInput input) {
    if (input.planeDist <= 0.0) discard;
}
