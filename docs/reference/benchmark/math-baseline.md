# Math Library Benchmark Baselines

> 记录关键数学运算的性能基线。后续优化以本文件为参考基准。
> 基准测试位于 `tests/benchmark/math/`。

## 环境

| 项目 | 值 |
|------|-----|
| CPU | AMD Ryzen 7 7700 8-Core Processor |
| 编译器 | MSVC 19.43 / Visual Studio 2022 toolset 14.43.34808 |
| 当前新增/刷新数据 | 2026-05-11, NMake Makefiles, `debug-vcpkg-nmake` |
| 历史数据 | 未标注 2026-05-11 的旧行保留 2026-04-26 baseline |

## 向量运算 (scalar path)

| 操作 | 时间 (ns/op) | 备注 |
|------|-------------|------|
| `Dot(float3, float3)` | 45.03 | `duct_bench_vec3` |
| `Cross(float3, float3)` | 51.47 | `duct_bench_vec3` |
| `Normalize(float3)` | 51.75 | `duct_bench_vec3` |
| `Length(float3)` | TBD | |
| `Lerp(float3, float3, t)` | 45.72 | `duct_bench_vec3` |

## 矩阵运算 (scalar path)

| 操作 | 时间 (ns/op) | 备注 |
|------|-------------|------|
| `mat4 * mat4` | 62.64 | `duct_bench_mat4` |
| `mat4 * vec4` | 19.28 | `duct_bench_mat4` |
| `mat4 Determinant` | 131.08 | `duct_bench_mat4` |
| `mat4 Inverse` | 467.00 | `duct_bench_mat4` |
| `mat4 Decompose` | TBD | |
| `mat4 Transpose` | TBD | |

## SIMD 加速路径

| 操作 | Scalar (ns) | SSE4.1 (ns) | 加速比 |
|------|------------|-------------|--------|
| `simd::Multiply(mat4, mat4)` | 62.68 | 78.32 | 0.80x |
| `simd::Multiply(mat4, vec4)` | 19.20 | 43.68 | 0.44x |
| `simd::Dot4` | TBD | TBD | |
| `simd::Cross3` | TBD | TBD | |
| `simd::TransformPoints` (4096 points) | 145387.70 | 154107.00 | 0.94x |

## 批量运算

| 操作 | 数据规模 | 时间 | 备注 |
|------|---------|------|------|
| `CullAABBs` | 10K | 525773.00 ns/op | `duct_bench_culling`, 25×20×20 3D grid |
| `CullSpheres` | 10K | 418201.00 ns/op | `duct_bench_culling`, 25×20×20 3D grid |
| `BVH Build` | 1K prims | 2313315.00 ns/op | `duct_bench_bvh`, 10×10×10 3D grid |
| `BVH Ray Query` | 1K nodes | 1864.00 ns/op | `duct_bench_bvh`, hit-path ray |
| `BVH Frustum Query` | 1K nodes | 265607.20 ns/op | `duct_bench_bvh` |

## Fast Math 近似路径

> `duct::math::fast` 是显式近似 API；默认 `duct::math` 仍保持标准精度语义。当前 Debug 基线只用于回归追踪，不代表 Release 热路径收益。

| 操作 | Fast (ns/op) | Precise (ns/op) | Fast/Precise | 备注 |
|------|--------------|-----------------|--------------|------|
| `FastSin` | 44.50 | `Sin`: 17.22 | 0.39x | 2026-05-11, Debug/NMake |
| `FastCos` | 39.48 | `Cos`: 17.20 | 0.44x | 2026-05-11, Debug/NMake |
| `FastTan` | 59.32 | `Tan`: 14.56 | 0.25x | 2026-05-11, Debug/NMake |
| `FastAtan` | 20.10 | `Atan`: 35.44 | 1.76x | 2026-05-11, Debug/NMake |
| `FastAtan2` | 21.54 | `Atan2`: 39.37 | 1.83x | 2026-05-11, Debug/NMake |
| `FastAsin` | 39.21 | `Asin`: 37.22 | 0.95x | 2026-05-11, Debug/NMake |
| `FastAcos` | 40.38 | `Acos`: 32.51 | 0.81x | 2026-05-11, Debug/NMake |
| `FastInvSqrt` | 19.10 | `InvSqrt`: 19.92 | 1.04x | 2026-05-11, Debug/NMake |
| `FastSqrt` | 21.52 | `Sqrt`: 16.14 | 0.75x | 2026-05-11, Debug/NMake |
| `FastNormalize(float3)` | 41.91 | `Normalize(float3)`: 38.22 | 0.91x | 2026-05-11, Debug/NMake |

## 噪声采样

| 操作 | 时间 (ns/sample) | 备注 |
|------|-----------------|------|
| `PerlinNoise2D` | 41.32 | `duct_bench_noise` |
| `SimplexNoise2D` | 70.22 | `duct_bench_noise` |
| `WorleyNoise2D` | 512.54 | `duct_bench_noise` |
| `FBM2D` (6 octaves) | 572.40 | `duct_bench_noise` |
| `RidgedNoise2D` (6 octaves) | 583.20 | `duct_bench_noise` |
| `RidgedNoise3D` (6 octaves) | 886.70 | `duct_bench_noise` |
| `DomainWarp2D` | 373.90 | `duct_bench_noise` |
| `DomainWarp3D` | 621.20 | `duct_bench_noise` |

## 更新记录

| 日期 | 变更 |
|------|------|
| 2026-04-26 | 填入现有 vec3/mat4/SIMD benchmark 数据，并记录当时批量剔除、BVH、噪声 benchmark 缺口 |
| 2026-04-26 | 新增并记录批量剔除、BVH、噪声 benchmark 基线；CTest 覆盖 6 个 benchmark 目标 |
| 2026-05-11 | 新增 SIMD batch transform 与 fast math 标量近似路径基线；Debug 下只有部分 atan/rsqrt 路径有优势，后续 Release 优化需以此回归 |
