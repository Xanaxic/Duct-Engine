struct MotionVertex {
    precise float4 position : SV_Position;
    float4 currClip : TEXCOORD0;
    float4 prevClip : TEXCOORD1;
#ifdef DUCT_ALPHA_TEST
    float2 uv0 : TEXCOORD2;
    float2 uv1 : TEXCOORD3;
    float alpha : TEXCOORD4;
#endif
};
