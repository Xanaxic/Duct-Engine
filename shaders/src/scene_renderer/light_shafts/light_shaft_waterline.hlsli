#ifdef __spirv__
[[vk::binding(5,0),vk::combinedImageSampler]]
#endif
Texture2D<float> nearCoverage : register(t5);
#ifdef __spirv__
[[vk::binding(5,0),vk::combinedImageSampler]]
#endif
SamplerState coverageSampler : register(s5);
