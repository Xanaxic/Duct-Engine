// Shared by Forward GLSL/HLSL and the CPU numerical contract test.
#ifdef __cplusplus
#include <algorithm>
#include <cmath>
namespace duct::render_pipeline_forward {
using std::abs;
using std::exp;
using std::log;
using std::max;
using std::min;
#define FOG_INLINE inline
#else
#define FOG_INLINE
#endif

FOG_INLINE float HeightFogOpticalDepth(float density, float height, float falloff, float start,
                                       float originY, float directionY, float distance) {
    const float offset = min(start, distance);
    const float length = distance - offset;
    if (density <= 0.0F || length <= 0.0F)
        return 0.0F;
    const float y0 = originY + offset * directionY;
    const float yLow = min(y0, originY + distance * directionY);
    const float x = abs(falloff * directionY * length);
    const float phi =
        x < 1.0e-3F ? 1.0F - x * (0.5F - x * (1.0F / 6.0F - x / 24.0F)) : (1.0F - exp(-x)) / x;
    const float heightExponent = falloff == 0.0F ? 0.0F : falloff * (yLow - height);
    const float logTau =
        log(max(density * length, 1.0e-30F)) - heightExponent + log(max(phi, 1.0e-30F));
    return logTau >= 4.382026635F ? 80.0F : exp(logTau); // log(80)
}

FOG_INLINE float HeightFogOpacity(float opticalDepth, float maximumOpacity) {
    return min(maximumOpacity, 1.0F - exp(-opticalDepth));
}

#undef FOG_INLINE
#ifdef __cplusplus
} // namespace duct::render_pipeline_forward
#endif
