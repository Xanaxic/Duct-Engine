# Math Library API Stability

> 公共 API 稳定性分类。上层模块只应依赖 Stable API。
> 更新规则：新增公共 API 时更新本清单。

## Stable API

上层模块可安全依赖，语义变更需要迁移说明。

| 类型/函数 | 文件 | 备注 |
|----------|------|------|
| `float2/3/4`, `int2/3/4`, `double2/3/4` | `vec*.h`, `int*.h`, `double*.h` | 向量基础类型 |
| `float3x3`, `float4x4` | `mat3.h`, `mat4.h` | 矩阵类型 |
| `Quat`, `DualQuat` | `quat.h`, `dual_quat.h` | 旋转/刚体变换 |
| `Ray`, `AABB`, `Sphere`, `Plane`, `Frustum` | `geometry.h` | 几何基元 |
| `OBB`, `Capsule`, `Cylinder`, `Cone`, `Triangle` | `geometry_primitives.h` | 扩展几何基元 |
| `Color` | `color.h` | 颜色工具 |
| `Transform` | `transform.h` | TRS 变换 |
| Scalar elementary: `Sqrt`, `Pow`, `Exp`, `Log`, `Sin`, etc. | `elementary.h` | 默认 mirror `<cmath>` domain 行为 |
| Component-wise elementary overloads | `vec*.h`, `double*.h` | float/double 向量逐分量 overload，不包含整数向量 |
| `NearlyEqual`, `IsFinite`, `IsNaN`, `IsInf`, `IsNormalized` | `epsilon.h` | 数值比较/分类 |
| `SafeAcos`, `SafeSqrt`, `SafeRcp`, `SafeDiv`, `NormalizeOr`, `TryNormalize` | `epsilon.h` | 显式安全语义，不替代默认 strict API |
| `Center`, `Extents`, `Union`, `Contains`, `TransformAABB` | `geometry.h` | AABB 工具 |
| `ClassifyAABBFrustum`, `ClassifySphereFrustum` | `geometry.h` | 视锥分类 |
| `TryCullAABBs`, `TryCullSpheres` | `culling.h` | 批量剔除 |
| `BuildBVH`, `IntersectRayBVH`, `QueryFrustumBVH` | `bvh.h` | BVH |
| `TryProjectWorldToNDC/Screen`, `TryUnprojectScreenToWorldRay` | `projection.h` | 投影/反投影 |
| `TryBuildPickingRay`, `IntersectRayPlane` | `picking.h` | 拾取/编辑器 |
| `Clamp`, `Lerp`, `SmoothStep`, `Remap`, `Fract` | `math_utils.h` | 标量工具 |
| `CatmullRom`, `CubicBezier`, `Hermite` | `curves.h` | 曲线函数 |
| `PerlinNoise2D/3D`, `SimplexNoise2D/3D`, `TryFBM2D/3D`, `TryRidgedNoise2D/3D`, `TryDomainWarp2D/3D` | `noise.h` | 噪声 |
| `RGBToXYZ`, `XYZToRGB`, `Luminance709`, `Luminance2020`, `ExposureToMultiplier` | `color.h` | 颜色空间与曝光辅助 |
| `PCG32`, `Xoshiro256Plus`, `Uniform*` | `random.h` | 随机数/分布 |
| `TryRadicalInverse`, `TryHalton2D`, `TryHammersley2D`, `Sample*` | `sampling.h` | 低差异序列与确定性几何采样 |
| `PackUnorm4x8`, `FloatToHalfBits`, `PackNormalOctahedral` | `packing.h` | GPU 打包 |
| `Rect`, `IntRect`, `Viewport` | `rect.h` | 屏幕/UI 区域 |
| `TryMorton2D/3DEncode`, `Morton2D/3DDecode` | `spatial_code.h` | 空间编码，坐标位宽已锁定 |
| `WorldOrigin`, `TryToRelativeFloat`, `TryToWorldDouble`, `TryRebaseOrigin` | `large_world.h` | 大世界坐标，offset 过大需 rebase |
| `DegreesToRadians`, `RadiansToDegrees` | `angle.h` | 角度转换 |
| `simd::Multiply`, `simd::Dot*`, `simd::TryTransform*`, `simd::TryNormalize3Batch` | `simd_math.h` | 显式 SIMD/scalar dispatch 热路径 |
| Constants: `kPi`, `kPiD`, `kEpsilon`, `kEpsilonD`, etc. | `constants.h` | float/double 数学常量 |

## Experimental API

允许迭代，语义可能调整。使用前确认版本。

| 类型/函数 | 文件 | 备注 |
|----------|------|------|
| `Nlerp`, `TrySwingTwistDecompose` | `quat.h` | 新增，等待反馈 |
| `CatmullRomSpline`, `CubicBezierSegment`, `HermiteSegment` | `curves.h` | 曲线对象化，API 可能调整 |
| `TryBuildArcLengthTable`, `TrySampleByDistanceTable` | `curves.h` | 曲线查表采样，等待 Sequencer/Camera 侧使用反馈 |
| `TryBlendNormalized` (span) | `dual_quat.h` | 动画接口，等待实际使用验证 |
| `fast::*` | `fast_math.h` | 显式近似数学，误差阈值由测试锁定 |

## Internal Detail

`detail::` 命名空间内的所有内容 — 不得被上层模块直接使用。

| 内容 | 文件 | 备注 |
|------|------|------|
| `detail::BuildBVHRecursive` | `bvh.h` | BVH 内部构建 |
| `detail::ClosestPointOnSegment` | `geometry_primitives.h` | 内部辅助 |
| `detail::*` (noise perm table, etc.) | `noise.h` | 噪声内部实现 |
| `detail::SplitMix64`, `detail::RotateLeft64` | `random.h` | RNG 内部 |
| SIMD dispatch globals (`g_*`) | `simd_math.h/.cpp` | SIMD 内部 |

## 变更记录

| 日期 | 变更 |
|------|------|
| 2026-04-26 | 初始创建 — 标记 M0-M4 新增 API 的稳定性级别 |
| 2026-04-26 | 标记 Ridged/DomainWarp、Luminance709/2020 与曲线弧长表 API |
| 2026-09-12 | 删除数学便利包装（`LookAt`/`Inverse`/`FBM2D` 等 `TryX().Unwrap()`）；退化输入只走 `Try*` |
