void main(float4 position : SV_Position, float planeDist : TEXCOORD3) {
    if (planeDist <= 0.0) discard;
}
