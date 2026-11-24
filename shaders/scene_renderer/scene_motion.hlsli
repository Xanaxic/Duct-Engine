float2 SceneVelocity(float2 currUv, float4 prevClip) {
    if (!all(isfinite(prevClip)))
        return 0.0;
    if (prevClip.w <= 1e-6)
        return float2(2.0, 2.0);
    const float2 velocity = currUv - (prevClip.xy / prevClip.w * 0.5 + 0.5);
    if (!all(isfinite(velocity)))
        return 0.0;
    // A finite float can still overflow the R16G16 target.
    return all(abs(velocity) <= 65504.0) ? velocity : float2(2.0, 2.0);
}
