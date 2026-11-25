#ifndef DUCT_PHYSICAL_ATMOSPHERE_SHARED
#define DUCT_PHYSICAL_ATMOSPHERE_SHARED

// This header is compiled as FP32 by C++ (surface bake) and HLSL (Forward).
#ifdef __cplusplus
#include <algorithm>
#include <cmath>
#include <engine/core/math/vec3.h>
namespace duct::scene_renderer::atmosphere {
using AtmosVec = math::float3;
using std::abs;
using std::acos;
using std::asin;
using std::clamp;
using std::cos;
using std::exp;
using std::max;
using std::min;
using std::sin;
using std::sqrt;
#define ATM_FN inline
#else
#define AtmosVec float3
#define ATM_FN
#endif

static const float kGroundKm = 6360.0F;
static const float kTopKm = 6460.0F;
static const float kAtmosphereKm = kTopKm - kGroundKm;
static const float kReferenceHeightKm = 0.002F;
static const float kSunCalibration = 1.165576F;
static const float kAtmospherePi = 3.141592653589793F;

struct AtmosMedium {
    float haze;
    float ozone;
    AtmosVec groundAlbedo;
};

struct AtmosCoefficients {
    AtmosVec rayleigh;
    AtmosVec mie;
    AtmosVec extinction;
};

ATM_FN AtmosVec AtmosProduct(AtmosVec a, AtmosVec b) {
    return AtmosVec(a.x * b.x, a.y * b.y, a.z * b.z);
}

ATM_FN float AtmosDot(AtmosVec a, AtmosVec b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

ATM_FN AtmosVec AtmosExpNegative(AtmosVec sigma) {
    return AtmosVec(exp(-sigma.x), exp(-sigma.y), exp(-sigma.z));
}

ATM_FN AtmosCoefficients AtmosDensity(AtmosMedium m, float h) {
    h = max(h, 0.0F);
    const AtmosVec rayleigh = AtmosVec(0.005802F, 0.013558F, 0.033100F) * exp(-h / 8.0F);
    const float mieDensity = m.haze * exp(-h / 1.2F);
    const float ozoneDensity = m.ozone * max(0.0F, 1.0F - abs(h - 25.0F) / 15.0F);
    const AtmosVec ozone = AtmosVec(0.000650F, 0.001881F, 0.000085F) * ozoneDensity;
    const float mieS = 0.003996F * mieDensity, mieT = 0.004440F * mieDensity;
    AtmosCoefficients result;
    result.rayleigh = rayleigh;
    result.mie = AtmosVec(mieS, mieS, mieS);
    result.extinction = rayleigh + AtmosVec(mieT, mieT, mieT) + ozone;
    return result;
}

ATM_FN float AtmosHeightAt(float h, float mu, float d) {
    const float r = kGroundKm + h;
    const float delta = d * (2.0F * r * mu + d);
    return h + delta / (sqrt(max(r * r + delta, 0.0F)) + r);
}

ATM_FN float AtmosHorizon(float h) {
    return -sqrt(max(h * (2.0F * kGroundKm + h), 0.0F)) / (kGroundKm + h);
}

ATM_FN float AtmosTopDistance(float h, float mu) {
    const float rMu = (kGroundKm + h) * mu;
    const float delta = (kAtmosphereKm - h) * (kTopKm + kGroundKm + h);
    const float q = sqrt(max(0.0F, rMu * rMu + delta));
    return rMu > 0.0F ? delta / (q + rMu) : q - rMu;
}

struct AtmosPath {
    float start;
    float end;
    bool ground;
};

ATM_FN AtmosPath AtmosIntersect(float h, float mu) {
    AtmosPath path;
    path.start = 0.0F;
    path.end = 0.0F;
    path.ground = false;
    const float rMu = (kGroundKm + h) * mu;
    if (h > kAtmosphereKm) {
        const float delta = (h - kAtmosphereKm) * (kGroundKm + h + kTopKm);
        if (mu >= 0.0F || rMu * rMu <= delta)
            return path;
        const float q = sqrt(rMu * rMu - delta);
        path.start = delta / (q - rMu);
    }
    path.ground = mu < AtmosHorizon(h);
    if (path.ground) {
        const float delta = h * (2.0F * kGroundKm + h);
        path.end = delta / (sqrt(max(0.0F, rMu * rMu - delta)) - rMu);
    } else {
        path.end = AtmosTopDistance(h, mu);
    }
    return path;
}

ATM_FN AtmosVec AtmosOpticalDepth(AtmosMedium medium, float h, float mu) {
    const float length = AtmosTopDistance(h, mu);
    AtmosVec tau = AtmosVec(0.0F, 0.0F, 0.0F);
    float left = 0.0F;
    for (int i = 1; i <= 80; ++i) {
        const float s = float(i) / 80.0F;
        const float right = length * s * s;
        tau += AtmosDensity(medium, AtmosHeightAt(h, mu, (left + right) * 0.5F)).extinction *
               (right - left);
        left = right;
    }
    return tau;
}

ATM_FN float AtmosSegment(float extinction, float length) {
    const float x = extinction * length;
    return x < 0.001F ? length * (1.0F - 0.5F * x) : (1.0F - exp(-x)) / extinction;
}

ATM_FN AtmosVec AtmosSegmentWeight(AtmosVec transmittance, AtmosVec sigma, float length) {
    return AtmosProduct(transmittance,
                        AtmosVec(AtmosSegment(sigma.x, length), AtmosSegment(sigma.y, length),
                                 AtmosSegment(sigma.z, length)));
}

ATM_FN float AtmosRayleighPhase(float c) {
    return (3.0F / (16.0F * kAtmospherePi)) * (1.0F + c * c);
}

ATM_FN float AtmosMiePhase(float c) {
    const float g = 0.8F;
    const float d = 1.0F + g * g - 2.0F * g * c;
    return (3.0F * (1.0F - g * g) / (8.0F * kAtmospherePi * (2.0F + g * g))) * (1.0F + c * c) /
           (d * sqrt(d));
}

// Stored x coordinate is distance to atmosphere top, not zenith angle.
ATM_FN float AtmosTauX(float h, float mu) {
    const float rho = sqrt(h * (2.0F * kGroundKm + h));
    const float minD = kAtmosphereKm - h;
    const float maxD = rho + sqrt(kAtmosphereKm * (kTopKm + kGroundKm));
    return clamp((AtmosTopDistance(h, mu) - minD) / (maxD - minD), 0.0F, 1.0F);
}

ATM_FN float AtmosTauY(float h) {
    return sqrt(h * (2.0F * kGroundKm + h) / (kAtmosphereKm * (kTopKm + kGroundKm)));
}

ATM_FN float AtmosTauHeight(float y) {
    const float rho2 = y * y * (kAtmosphereKm * (kTopKm + kGroundKm));
    return rho2 / (sqrt(kGroundKm * kGroundKm + rho2) + kGroundKm);
}

ATM_FN float AtmosTauMu(float h, float x) {
    const float rho = sqrt(h * (2.0F * kGroundKm + h));
    const float minD = kAtmosphereKm - h;
    const float maxD = rho + sqrt(kAtmosphereKm * (kTopKm + kGroundKm));
    const float d = minD + (maxD - minD) * x;
    if (d <= 0.000001F)
        return 1.0F;
    return clamp(((kAtmosphereKm - h) * (kTopKm + kGroundKm + h) - d * d) /
                     (2.0F * (kGroundKm + h) * d),
                 -1.0F, 1.0F);
}

ATM_FN float AtmosDiskVisibility(float mu, float halfAngle) {
    if (halfAngle <= 0.0F)
        return mu >= 0.0F ? 1.0F : 0.0F;
    const float x = clamp(asin(clamp(mu, -1.0F, 1.0F)) / halfAngle, -1.0F, 1.0F);
    return (acos(-x) + x * sqrt(max(0.0F, 1.0F - x * x))) / kAtmospherePi;
}

// Same +X/-X/+Y/-Y/+Z/-Z convention as lighting_bake.comp.hlsl.
ATM_FN AtmosVec AtmosCubeDirection(int face, float u, float v) {
    AtmosVec d;
    switch (face) {
    case 0:
        d = AtmosVec(1.0F, -v, -u);
        break;
    case 1:
        d = AtmosVec(-1.0F, -v, u);
        break;
    case 2:
        d = AtmosVec(u, 1.0F, v);
        break;
    case 3:
        d = AtmosVec(u, -1.0F, -v);
        break;
    case 4:
        d = AtmosVec(u, -v, 1.0F);
        break;
    default:
        d = AtmosVec(-u, -v, -1.0F);
        break;
    }
    return d / sqrt(AtmosDot(d, d));
}

#ifdef __cplusplus
} // namespace duct::scene_renderer::atmosphere
#else
#undef AtmosVec
#endif
#undef ATM_FN
#endif
