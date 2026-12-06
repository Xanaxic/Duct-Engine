float FresnelWater(float cosine) {
    return kF0 + (1.0 - kF0) * pow(1.0 - clamp(cosine, 0.0, 1.0), 5.0);
}
float HenyeyGreenstein(float cosine, float g) {
    float denominator = 1.0 + g * g - 2.0 * g * clamp(cosine, -1.0, 1.0);
    return (1.0 - g * g) / (4.0 * kPi * denominator * sqrt(denominator));
}
