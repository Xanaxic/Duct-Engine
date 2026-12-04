struct SliceVaryings {
    float4 position : SV_Position;
    float4 above : SECTIONS;
};

// A surface above a section height adds its facing to that section's winding count: closed
// solids sum to one inside and zero outside.
float4 main(SliceVaryings input, bool isFrontFace : SV_IsFrontFace) : SV_Target0 {
    return (isFrontFace ? 1.0 : -1.0) * float4(input.above > 0.0);
}
