#include "simd_math.h"

namespace duct {
namespace math::simd {

// Dispatch table — initialized by InitSIMD(), default to scalar
Mat4MulFunc g_Mat4Multiply = scalar::Mat4Mul;
Mat4Vec4MulFunc g_Mat4Vec4Multiply = scalar::Mat4Vec4Mul;
Vec4DotFunc g_Vec4Dot = scalar::Vec4Dot;
Vec3DotFunc g_Vec3Dot = scalar::Vec3Dot;
Vec3CrossFunc g_Vec3Cross = scalar::Vec3Cross;
Backend g_SelectedBackend = Backend::Scalar;

} // namespace math::simd
} // namespace duct
