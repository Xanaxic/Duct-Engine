#include "ocean_receiver_geometry.hlsli"

// Differential of Snell refraction for a change of incident direction or normal.
float3 SnellDerivative(float3 I, float3 n, float eta, float ci, float ct, float3 di, float3 dn) {
    float dc = -dot(dn, I) - dot(n, di);
    return eta * di + (eta * ci - ct) * dn + (eta - eta * eta * ci / ct) * dc * n;
}

float3 PlaneDerivative(float3 d, float3 t, float denom, float3 nr) {
    return d - t * (dot(nr, d) / denom);
}

struct CausticWave {
    float3 p, u, v, n, nu, nv;
};

CausticWave SampleCausticWave(float2 q) {
    // Use a world scale so rotating the camera cannot move the caustic pattern.
    const float footprint = 0.42;
    float h = max(footprint, kLengths.w / ocean.lighting.w);
    CausticWave w;
    w.p = WavePoint(q, footprint);
    WaveTangents(q, footprint, w.u, w.v);
    w.n = normalize(cross(w.v, w.u));
    w.nu = (WaveNormal(q + float2(h, 0), footprint) - WaveNormal(q - float2(h, 0), footprint)) /
           (2 * h);
    w.nv = (WaveNormal(q + float2(0, h), footprint) - WaveNormal(q - float2(0, h), footprint)) /
           (2 * h);
    return w;
}

// Approximate the inverse with one local optical Jacobian at the mean-plane
// back-projection. RGB share the filtered wave and its differential, not IOR.
float MacroCaustic(CausticWave w, float3 p, float3 nr, float3 L, float eta, float sigma,
                   float pixel, float flat) {
    float3 I = -L;
    float ci = dot(w.n, L);
    float ct = sqrt(1 - eta * eta * (1 - ci * ci));
    float3 t = eta * I + (eta * ci - ct) * w.n;
    float denom = dot(nr, t);
    if (ci <= 0 || t.y >= 0 || denom >= -1e-4)
        return flat;
    float tau = dot(nr, p - w.p) / denom;
    if (tau <= 0 || tau >= 32)
        return flat;
    float3 a =
        PlaneDerivative(w.u + tau * SnellDerivative(I, w.n, eta, ci, ct, 0, w.nu), t, denom, nr);
    float3 b =
        PlaneDerivative(w.v + tau * SnellDerivative(I, w.n, eta, ci, ct, 0, w.nv), t, denom, nr);
    // Gram eigenvalues are the squared singular values of the Jacobian
    // projected into the tilted receiver plane, independent of its basis.
    float trace = dot(a, a) + dot(b, b);
    float det = dot(nr, cross(a, b));
    float s1sq = 0.5 * (trace + sqrt(max(0, trace * trace - 4 * det * det)));
    float s2sq = det * det / max(s1sq, 1e-10);
    float3 e1 = normalize(cross(abs(L.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0), I));
    float3 e2 = cross(I, e1);
    float3 diskA = PlaneDerivative(tau * SnellDerivative(I, w.n, eta, ci, ct, e1, 0), t, denom, nr);
    float3 diskB = PlaneDerivative(tau * SnellDerivative(I, w.n, eta, ci, ct, e2, 0), t, denom, nr);
    float solar =
        0.125 * ocean.interaction.z * ocean.interaction.z * (dot(diskA, diskA) + dot(diskB, diskB));
    float floorSq = 0.16 + (solar + pixel * pixel / 12) / (0.42 * 0.42);
    float gain = rsqrt((s1sq + floorSq) * (s2sq + floorSq));
    float flux = ci * length(cross(w.v, w.u)) * (1 - FresnelWater(ci)) * exp(-sigma * tau);
    float stable = smoothstep(0.012, 0.16, -denom) * (1 - smoothstep(18, 32, tau));
    return lerp(flat, flux * gain, stable);
}

float3 CurvedVoronoiLayer(float2 pR, float2 pG, float2 pB, float scale, float2 drift,
                          float time, float seed, float pixel) {
    float2 baseG = pG * scale + drift;
    float2 warp = float2(
        0.42 * sin(baseG.y * 1.45 + time * 0.65 + seed) +
            0.22 * cos(baseG.x * 1.85 - baseG.y * 1.25 - time * 0.45),
        0.42 * cos(baseG.x * 1.35 - time * 0.55 - seed) +
            0.22 * sin(baseG.x * 1.20 + baseG.y * 1.75 + time * 0.40));
    float2 centre = baseG + warp;
    float2 dr = (pR - pG) * scale;
    float2 db = (pB - pG) * scale;

    float2 cell = floor(centre);
    float2 fracPos = frac(centre);
    float3 f1 = 16.0, f2 = 16.0;

    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            float2 offset = float2(x, y);
            float2 h = FoamHash(cell + offset + seed).xy;
            float2 site = offset + 0.5 + 0.42 * float2(
                sin(time * 0.85 + 6.2831853 * h.x),
                cos(time * 0.85 + 6.2831853 * h.y));
            float2 v = site - fracPos;
            float3 d = float3(
                sqrt(dot(v - dr, v - dr) + 1e-6),
                sqrt(dot(v, v) + 1e-6),
                sqrt(dot(v - db, v - db) + 1e-6));
            f2 = min(f2, max(f1, d));
            f1 = min(f1, d);
        }
    }

    float pxCells = pixel * scale;
    float sharpness = lerp(9.5, 3.0, smoothstep(0.02, 0.28, pxCells));
    float3 edge = exp(-sharpness * max(f2 - f1, 0.0));
    float3 f1s = saturate(f1 * 1.22);
    float3 web = edge * (0.45 + 1.15 * pow(f1s, 1.8)) + 0.55 * pow(f1s, 5.0);
    return web * (1.0 - smoothstep(0.18, 0.58, pxCells));
}

float CausticWaveShimmerSingle(float2 worldXZ, float time) {
    float2 b = worldXZ + float2(
        0.25 * sin(worldXZ.y * 0.85 + time * 0.35),
        0.25 * cos(worldXZ.x * 0.80 - time * 0.30));
    const float2x2 kRot28 = float2x2(0.8829, -0.4695, 0.4695, 0.8829);
    float2 p = mul(kRot28, b) * 2.05;
    float2 i = p;
    float c = 1.0;
    float t = time * 0.55;
    [unroll] for (int n = 0; n < 4; ++n) {
        float tn = t * (1.0 - (3.5 / float(n + 1)));
        i = p + float2(cos(tn - i.x) + sin(tn + i.y), sin(tn - i.y) + cos(tn + i.x));
        float s = sin(i.x + tn);
        float co = cos(i.y + tn);
        c += 0.8 * abs(s * co) * rsqrt(s * s + co * co + 1e-6);
    }
    c = 1.17 - pow(max(c * 0.25, 1e-6), 1.4);
    return pow(clamp(abs(c), 0.0, 1.4), 8.0);
}

// The receiver's sun visibility is the opaque pass's own, so the sun added here matches the sun
// removed from its radiance.
float3 ReceiverSunlight(ReceiverHit receiver, float3 nr, float3 L, float3 sigma, float visibility) {
    float3 up = float3(0, 1, 0);
    float nominalDepth = max(0, ocean.optics.x - receiver.p.y);
    float3 green = refract(-L, up, 1 / kWaterIor.g);
    float2 anchor = receiver.p.xz - green.xz * (nominalDepth / max(-green.y, 0.15));
    CausticWave wave = SampleCausticWave(anchor);
    float depth = max(0, wave.p.y - receiver.p.y);
    float2 coord[3];
    float3 flat, focused;
    [unroll] for (uint c = 0; c < 3; ++c) {
        float eta = 1 / kWaterIor[c];
        float3 t = refract(-L, up, eta);
        float path = depth / max(-t.y, 0.15);
        flat[c] = max(dot(nr, -t), 0) * L.y / max(-t.y, 0.15) * (1 - FresnelWater(L.y)) *
                  exp(-sigma[c] * path);
        focused[c] = MacroCaustic(wave, receiver.p, nr, L, eta, sigma[c], receiver.pixel, flat[c]);
        coord[c] = receiver.p.xz - t.xz * path;
    }

    float3 network = 0.0;
    if (receiver.pixel < 1.05) {
        float t = ocean.projection.z;
        float2 dispR = coord[1] + (coord[0] - coord[1]) * 3.5;
        float2 dispB = coord[1] + (coord[2] - coord[1]) * 3.5;
        const float2x2 kRot37 = float2x2(0.7986, -0.6018, 0.6018, 0.7986);
        float3 v1 = CurvedVoronoiLayer(dispR, coord[1], dispB, 1.15, t * float2(0.14, -0.09), t, 11.0, receiver.pixel);
        float3 v2 = CurvedVoronoiLayer(mul(kRot37, dispR), mul(kRot37, coord[1]), mul(kRot37, dispB),
                                       1.55, t * float2(-0.10, 0.12), t * 1.12, 43.0, receiver.pixel);
        float3 vor = 0.55 * v1 + 0.40 * v2 + 0.65 * (v1 * v2);
        float shimmerKeep = 1.0 - smoothstep(0.15, 0.52, receiver.pixel);
        float3 mdl = float3(
            CausticWaveShimmerSingle(dispR, t),
            CausticWaveShimmerSingle(coord[1], t),
            CausticWaveShimmerSingle(dispB, t)) * shimmerKeep;
        network = 0.78 * vor + 0.32 * mdl;
    }
    float sun = MacroVisibility(wave.p, anchor).x * visibility;
    float3 base = lerp(flat, focused, 0.65);
    float3 detail = network * (0.48 * flat + 0.52 * base);
    return sun * (0.72 * base + 1.55 * detail);
}
