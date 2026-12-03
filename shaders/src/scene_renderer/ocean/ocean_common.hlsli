// Forward uses D32 depth: two representable values below the clear depth.
static const float kOceanMeshDepth = 0.99999988;
static const float kOceanHorizonDepth = 0.99999994;

static const float kPi = 3.141592653589793;
static const float kTau = 6.283185307179586;
static const float kGravity = 9.81;
static const float4 kLengths = float4(2048, 512, 128, 64);
static const float4 kMinWavelength = float4(256, 64, 16, 0.5);
static const float4 kMaxWavelength = float4(2048, 256, 64, 16);
static const float4 kFadeStart = float4(8192, 1500, 500, 100);
static const float4 kFadeEnd = float4(16384, 3000, 1500, 500);
static const float4 kLambdaBase = float4(1.3, 2.8, 3.0, 1.8);
float CascadeFade(uint cascade, float distance, float scale) {
    return 1.0 - smoothstep(scale * kFadeStart[cascade], scale * kFadeEnd[cascade], distance);
}

float CascadeChoppiness(uint cascade, float choppiness) {
    return min(choppiness * kLambdaBase[cascade], 4.0);
}

static const float4 kFoamLengths = float4(4096, 1024, 256, 64);
struct OceanSimulation {
    uint size, logSize, axis;
    float time;
    float windSpeed, windDirection, fetch, scale;
    float swellIntensity, swellDirection, swellFetch, swellGamma;
    float choppiness, depth, repeatTime, spreadBlend;
    float shortWaveFade;
    int seed;
    float unused0, unused1;
};
float2 ComplexProduct(float2 a, float2 b) {
    return float2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}


float2 WaveVector(uint2 p, uint cascade, uint n) {
    return (float2(p) - 0.5 * n) * (kTau / kLengths[cascade]);
}

float Dispersion(float k, float depth) {
    return sqrt(kGravity * k * tanh(min(k * depth, 20.0)));
}
