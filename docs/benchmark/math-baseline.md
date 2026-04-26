# Math Library Benchmark Baselines

> 记录关键数学运算的性能基线。后续优化以本文件为参考基准。
> 基准测试位于 `tests/benchmark/math/`。

## 环境

| 项目 | 值 |
|------|-----|
| CPU | AMD Ryzen 7 7700 8-Core Processor |
| 编译器 | MSVC via MSBuild 17.13.9 |
| 构建配置 | Debug (`debug-vcpkg`) |
| 日期 | 2026-04-26 |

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
| `simd::Multiply(mat4, mat4)` | 63.94 | 79.75 | 0.80x |
| `simd::Multiply(mat4, vec4)` | 19.25 | 40.72 | 0.47x |
| `simd::Dot4` | TBD | TBD | |
| `simd::Cross3` | TBD | TBD | |

## 批量运算

| 操作 | 数据规模 | 时间 | 备注 |
|------|---------|------|------|
| `CullAABBs` | 1K | 未覆盖 | 尚无专用 benchmark |
| `CullAABBs` | 10K | 未覆盖 | 尚无专用 benchmark |
| `CullAABBs` | 100K | 未覆盖 | 尚无专用 benchmark |
| `BVH Build` | 1K prims | 未覆盖 | 尚无专用 benchmark |
| `BVH Ray Query` | 1K nodes | 未覆盖 | 尚无专用 benchmark |
| `BVH Frustum Query` | 1K nodes | 未覆盖 | 尚无专用 benchmark |

## 噪声采样

| 操作 | 时间 (ns/sample) | 备注 |
|------|-----------------|------|
| `PerlinNoise2D` | TBD | |
| `SimplexNoise2D` | TBD | |
| `FBM2D` (6 octaves) | TBD | |
| `WorleyNoise2D` | TBD | |

## 更新记录

| 日期 | 变更 |
|------|------|
| 2026-04-26 | 填入现有 vec3/mat4/SIMD benchmark 数据；批量剔除、BVH、噪声 benchmark 标记为未覆盖 |
