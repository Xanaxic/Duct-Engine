struct MotionVertex {
    precise float4 position : SV_Position;
#if defined(__spirv__) && defined(DUCT_ALPHA_TEST)
    [[vk::location(0)]]
#endif
    float4 currClip : TEXCOORD0;
#if defined(__spirv__) && defined(DUCT_ALPHA_TEST)
    [[vk::location(1)]]
#endif
    float4 prevClip : TEXCOORD1;
#ifdef DUCT_ALPHA_TEST
#ifdef __spirv__
    [[vk::location(2)]]
#endif
    float2 uv0 : TEXCOORD2;
#ifdef __spirv__
    [[vk::location(3)]]
#endif
    float2 uv1 : TEXCOORD3;
#ifdef __spirv__
    [[vk::location(4)]]
#endif
    float alpha : TEXCOORD4;
#ifdef __spirv__
    [[vk::location(9)]]
#endif
    nointerpolation uint materialSelector : TEXCOORD8;
#endif
};
