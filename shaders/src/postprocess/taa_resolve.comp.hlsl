struct TaaParameters {
    uint4 extentFlags;
};
#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
ConstantBuffer<TaaParameters> taa : register(b0, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> sceneColor : register(t1, space0);
#ifdef __spirv__
[[vk::binding(1, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneColorSampler : register(s1, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
Texture2D<float> sceneDepth : register(t2, space0);
#ifdef __spirv__
[[vk::binding(2, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneDepthSampler : register(s2, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
Texture2D<float2> sceneMotion : register(t3, space0);
#ifdef __spirv__
[[vk::binding(3, 0), vk::combinedImageSampler]]
#endif
SamplerState sceneMotionSampler : register(s3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
Texture2D<float4> prevTaaHistory : register(t4, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::combinedImageSampler]]
#endif
SamplerState linearClamp : register(s4, space0);
#ifdef __spirv__
[[vk::binding(5, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> resolvedSceneColor : register(u5, space0);
#ifdef __spirv__
[[vk::binding(6, 0), vk::image_format("rgba16f")]]
#endif
RWTexture2D<float4> currTaaHistory : register(u6, space0);

float4 SanitizeHdr(float4 c) {
    // Test the exponent bits so finite-math optimizations cannot erase this check.
    const bool4 finite = (asuint(c) & 0x7f800000u) != 0x7f800000u;
    return clamp(select(finite, c, 0.0), 0.0, 65000.0);
}

#ifdef DUCT_TAA_BOUNDARY
#ifdef __spirv__
[[vk::binding(7,0),vk::combinedImageSampler]]
#endif
Texture2D<float> currentBoundary:register(t7);
#ifdef __spirv__
[[vk::binding(7,0),vk::combinedImageSampler]]
#endif
SamplerState currentBoundarySampler:register(s7);
#ifdef __spirv__
[[vk::binding(8,0),vk::combinedImageSampler]]
#endif
Texture2D<float> previousBoundary:register(t8);
#ifdef __spirv__
[[vk::binding(8,0),vk::combinedImageSampler]]
#endif
SamplerState previousBoundarySampler:register(s8);
#endif
float Luminance(float3 rgb) {
    return dot(rgb, float3(0.2126, 0.7152, 0.0722));
}

float3 ToYCoCg(float3 rgb) {
    // A neutral neighborhood has a zero-width chroma box. Compute differences first
    // so roundoff cannot turn a neutral sample into a ray that hits that box at t = 0.
    precise float co = 0.5 * (rgb.r - rgb.b);
    precise float cg = 0.25 * ((rgb.g - rgb.r) + (rgb.g - rgb.b));
    return float3(dot(rgb, float3(0.25, 0.5, 0.25)), co, cg);
}

float3 ToRgb(float3 c) {
    const float rPlusB = c.x - c.z;
    return float3(rPlusB + c.y, c.x + c.z, rPlusB - c.y);
}

float3 Compress(float3 rgb) {
    return ToYCoCg(rgb) / (1.0 + Luminance(rgb));
}

float3 ClipToAabb(float3 history, float3 mean, float3 low, float3 high) {
    const float3 ray = history - mean;
    const float3 distance = select(ray >= 0.0, high - mean, mean - low);
    const float3 ratio = select(abs(ray) > 0.0, max(distance, 0.0) / max(abs(ray), 1e-20), 1.0);
    return mean + ray * min(1.0, min(ratio.x, min(ratio.y, ratio.z)));
}

float4 SampleHistory(float2 uv, float2 extent) {
    const float2 texel = uv * extent;
    const float2 center = floor(texel - 0.5) + 0.5;
    const float2 f = texel - center;
    const float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    const float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    const float2 w3 = f * f * (-0.5 + 0.5 * f);
    const float2 w12 = w1 + w2;
    const float2 mid = (center + w2 / w12) / extent;
    const float2 low = (center - 1.0) / extent;
    const float2 high = (center + 2.0) / extent;
    const float4 axial = float4(w12.x * w0.y, w0.x * w12.y,
                                w3.x * w12.y, w12.x * w3.y);
    const float middle = w12.x * w12.y;
    // Separable Catmull-Rom with its four diagonal taps omitted and the weights renormalized.
    const float4 c = prevTaaHistory.SampleLevel(linearClamp, float2(mid.x, low.y), 0) * axial.x
                   + prevTaaHistory.SampleLevel(linearClamp, float2(low.x, mid.y), 0) * axial.y
                   + prevTaaHistory.SampleLevel(linearClamp, mid, 0) * middle
                   + prevTaaHistory.SampleLevel(linearClamp, float2(high.x, mid.y), 0) * axial.z
                   + prevTaaHistory.SampleLevel(linearClamp, float2(mid.x, high.y), 0) * axial.w;
    return SanitizeHdr(c / (middle + dot(axial, 1.0)));
}

float4 Resolve(int2 p, float4 current) {
    const int2 last = int2(taa.extentFlags.xy) - 1;
    float closest = sceneDepth.Load(int3(p, 0));
    int2 velocityPixel = p;
    float3 low = Compress(current.rgb), high = low;
    float3 sum = 0.0, sumSquares = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const int2 q = clamp(p + int2(x, y), 0, last);
            const float depth = sceneDepth.Load(int3(q, 0));
            if (depth < closest) {
                closest = depth;
                velocityPixel = q;
            }
            const float3 c = Compress(SanitizeHdr(sceneColor.Load(int3(q, 0))).rgb);
            low = min(low, c);
            high = max(high, c);
            sum += c;
            sumSquares += c * c;
        }
    }
    const float2 extent = float2(taa.extentFlags.xy);
    const float2 velocity = sceneMotion.Load(int3(velocityPixel, 0));
    const float2 prevUv = (float2(p) + 0.5) / extent - velocity;
    if (any((asuint(prevUv) & 0x7f800000u) == 0x7f800000u) ||
        any(prevUv < 0.0) || any(prevUv >= 1.0))
        return current;
#ifdef DUCT_TAA_BOUNDARY
    int2 prevPixel=int2(prevUv*extent);
    uint old=taa.extentFlags.w&2 ? uint(round(255*previousBoundary.Load(int3(prevPixel,0)))) : 0;
    uint now=taa.extentFlags.w&1 ? uint(round(255*currentBoundary.Load(int3(p,0)))) : 0;
    // Upper bits identify the optical branch, low nibble is wet coverage.
    if((old>>4)!=(now>>4) || abs(int(old&15)-int(now&15))>3) {
        bool edge=((old&15)>0 && (old&15)<15)||((now&15)>0 && (now&15)<15);
        [unroll] for(uint k=0;k<4;++k) {
            int2 off=k<2?int2(k?1:-1,0):int2(0,k==2?1:-1);
            if(taa.extentFlags.w&1) edge|=now!=uint(round(255*currentBoundary.Load(int3(clamp(p+off,0,last),0))));
            if(taa.extentFlags.w&2) edge|=old!=uint(round(255*previousBoundary.Load(int3(clamp(prevPixel+off,0,last),0))));
        }
        if(edge) return current;
    }
#endif
    const float motionPx = length(velocity * extent);
    const float gamma = lerp(1.25, 0.75, saturate(motionPx / 8.0));
    const float3 mu = sum / 9.0;
    const float3 sigma = sqrt(max(sumSquares / 9.0 - mu * mu, 0.0));
    const float3 history = Compress(SampleHistory(prevUv, extent).rgb);
    const float3 clipped = ClipToAabb(history, mu, max(low, mu - gamma * sigma),
                                                   min(high, mu + gamma * sigma));
    const float alpha = lerp(0.06, 0.25, saturate(motionPx / 12.0));
    const float3 blended = ToRgb(lerp(clipped, Compress(current.rgb), alpha));
    return SanitizeHdr(float4(blended / max(1.0 - Luminance(blended), 1e-4), current.a));
}

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
    if (any(pixel >= taa.extentFlags.xy))
        return;
    const float4 current = SanitizeHdr(sceneColor.Load(int3(pixel, 0)));
    const float4 color = taa.extentFlags.z != 0u ? Resolve(int2(pixel), current) : current;
    resolvedSceneColor[pixel] = color;
    currTaaHistory[pixel] = color;
}
