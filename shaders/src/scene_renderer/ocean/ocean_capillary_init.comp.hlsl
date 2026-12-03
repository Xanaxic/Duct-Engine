#include "ocean_common.hlsli"
#ifdef __spirv__
[[vk::push_constant]]
#endif
ConstantBuffer<OceanSimulation> simulation : register(b0, space1);
#include "ocean_spectrum_functions.hlsli"
#include "ocean_capillary_spectrum.hlsli"

#ifdef __spirv__
[[vk::binding(0, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2D<float4> spectrum : register(u0, space0);

float DirectionalWindPower(float k, float theta, bool swell) {
    const float overWaterWind = swell ? 5.0 : simulation.windSpeed;
    const float fetch = swell ? simulation.swellFetch : simulation.fetch;
    const float peak = jonswapPeakOmega(fetch, overWaterWind);
    const float omega = dispersion(k);
    const float sigma = omega <= peak ? 0.07 : 0.09;
    const float frequency = (omega - peak) / (sigma * peak);
    const float j = jonswapAlpha(fetch, overWaterWind) * kGravity * kGravity / pow(omega, 5.0)
                  * exp(-1.25 * pow(peak / omega, 4.0))
                  * pow(swell ? simulation.swellGamma : 5.0, exp(-0.5 * frequency * frequency));
    const float scale = 1.4 * simulation.scale * (swell ? simulation.swellIntensity : 1.0);
    const float wind = simulation.windDirection + 0.3491 + (swell ? simulation.swellDirection : 0.0);
    return (4.0 * scale * scale) * j * tmaCorrection(omega) * dispersionDerivative(k) / k
           * directionSpectrum(theta, omega, peak, swell ? 0.8 : 0.4, wind,
                               swell ? 0.4 : simulation.spreadBlend) * shortWavesFade(k);
}

float ElfouhailyPower(float k, float2 dir) {
    // C4 init receives surface wind in the first reserved word of the macro ABI.
    const float wind = simulation.unused0;
    if (wind <= 0.0) return 0.0;
    const float cm = sqrt(2.0 * kGravity / kCapillaryWaveNumber);
    const float c = CapillaryDispersion(k) / k;
    const float cp = kGravity / jonswapPeakOmega(simulation.fetch, wind);
    const float r = wind * sqrt(0.001 * (0.8 + 0.065 * wind)) / cm;
    const float alpha = max(0.0, 0.01 * (1.0 + (r <= 1.0 ? 1.0 : 3.0) * log(r)));
    const float ratio = k / kCapillaryWaveNumber - 1.0;
    const float bh = 0.5 * alpha * cm / c * exp(-0.25 * ratio * ratio);
    const float delta = tanh(log(2.0) / 4.0 + 4.0 * pow(c / cp, 2.5)
                          + 0.13 * r * pow(cm / c, 2.5));
    const float mu = dot(dir, float2(cos(simulation.windDirection), sin(simulation.windDirection)));
    return bh * (1.0 + delta * (2.0 * mu * mu - 1.0)) / (kTau * k * k * k * k);
}

float2 InitialCapillary(uint2 p) {
    const float2 wave = CapillaryWaveVector(p, simulation.size);
    const float k = length(wave);
    const float edge = kCapillaryTransition;
    const float nyquist = kPi * simulation.size / kCapillaryLength;
    if (k <= 0.9 * edge || k >= nyquist)
        return 0.0;
    const float join = smoothstep(edge, 2.0 * edge, k);
    float psd = ElfouhailyPower(k, wave / k);
    if (join < 1.0) {
        const float theta = atan2(wave.y, wave.x);
        const float wind = DirectionalWindPower(k, theta, false) + DirectionalWindPower(k, theta + kPi, false);
        const float swell = DirectionalWindPower(k, theta, true) + DirectionalWindPower(k, theta + kPi, true);
        const float first = 0.5 - 0.5 * cos(kPi * saturate((k - 0.9 * edge) / (0.1 * edge)));
        psd = first * lerp(wind + swell, psd, join);
    }
    const float window = 1.0 - smoothstep(0.8 * nyquist, nyquist, k);
    const uint seed = p.x * 2654435761u + p.y * 40503u + asuint(simulation.seed) * 0x7f4a7c15u + 0xd79e17b5u;
    const float n = float(simulation.size);
    return float2(gaussian(seed), gaussian(seed + 0x9e3779b9u)) * (0.5 * n * n * (kTau / kCapillaryLength))
           * sqrt(psd * window);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    const uint2 opposite = (simulation.size - id.xy) & (simulation.size - 1);
    spectrum[id.xy] = float4(InitialCapillary(id.xy), InitialCapillary(opposite) * float2(1, -1));
}
