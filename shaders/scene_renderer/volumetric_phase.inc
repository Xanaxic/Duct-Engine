// Included by the injector and by the numerical reference test.
float HenyeyGreenstein(float g, float c) {
    const float q = FOG_MAX(1.0F + g * g - 2.0F * g * FOG_CLAMP(c, -1.0F, 1.0F), 1e-5F);
    return (1.0F - g * g) / (12.56637061436F * q * FOG_SQRT(q));
}

float VolumetricPhase(float g, float c) {
    const float broad = HenyeyGreenstein(0.25F * g, c);
    return broad + 0.7F * (HenyeyGreenstein(g, c) - broad);
}
