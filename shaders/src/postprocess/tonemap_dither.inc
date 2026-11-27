// Both shader languages return linear light. The output sRGB attachment encodes it once.
float TonemapIgn(DUCT_DITHER_FLOAT2 pixel) {
    return DUCT_DITHER_FRACT(52.9829189 *
                            DUCT_DITHER_FRACT(dot(pixel, DUCT_DITHER_FLOAT2(0.06711056, 0.00583715))));
}

float TonemapDitherChannel(float value, float noise) {
    if (value == 0.0 || value == 1.0)
        return value;
    float srgb = value <= 0.0031308 ? 12.92 * value
                                    : 1.055 * pow(value, 1.0 / 2.4) - 0.055;
    srgb = clamp(srgb + noise, 0.0, 1.0);
    return srgb <= 0.04045 ? srgb / 12.92 : pow((srgb + 0.055) / 1.055, 2.4);
}

DUCT_DITHER_FLOAT3 TonemapDither(DUCT_DITHER_FLOAT3 value, DUCT_DITHER_FLOAT2 position) {
    const DUCT_DITHER_FLOAT2 pixel = floor(position);
    // The transposed, offset second IGN decorrelates the two uniforms of the TPDF.
    const float noise = (TonemapIgn(pixel) -
                         TonemapIgn(pixel.yx + DUCT_DITHER_FLOAT2(19.0, 47.0))) / 255.0;
    return DUCT_DITHER_FLOAT3(TonemapDitherChannel(value.r, noise),
                             TonemapDitherChannel(value.g, noise),
                             TonemapDitherChannel(value.b, noise));
}
