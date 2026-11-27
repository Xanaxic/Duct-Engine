# Duct Engine Math Conventions

> 数学库的坐标系、存储布局、单位和容差约定。所有数学 API 以此文档为权威参考。

## 1. 坐标系约定

### 1.1 世界空间 (World Space)

- **手系**：右手系 (Right-Handed)
- **Up 轴**：Y-up（+Y 向上）
- **前向**：+Z 为相机默认前向（与 Vulkan NDC 深度方向一致）

```
       +Y (Up)
        |
        |
        +-----> +X (Right)
       /
      /
    +Z (Forward, into screen)
```

### 1.2 视图空间 (View Space)

- 相机看向 **-Z** 方向（与 Vulkan/GLSL 一致）
- `float4x4::TryLookAt(eye, center, up)` 构造的 view 矩阵将世界空间 +Z 前向映射为 view 空间 -Z

### 1.3 裁剪空间 (Clip Space)

- **深度范围**：齐次裁剪空间为 `0 ≤ z ≤ w`；透视除法后的 NDC Z 为 `[0, 1]`，非 OpenGL 的 `[-1, 1]`
- **NDC Y 方向**：向下（Y-down），与 Vulkan NDC 一致
- `float4x4::TryPerspective(fovY, aspect, near, far)` 生成匹配此约定的投影矩阵

### 1.4 屏幕空间 (Screen Space)

- 原点：左上角
- X 向右，Y 向下
- 坐标范围取决于 viewport（通常像素坐标）

### 1.5 世界投影到视口：不要重复翻转 Y

场景、标记、盒线和拾取使用同一套 Duct logical clip/NDC 约定。共用世界坐标和相机还不够，
必须核对最后的屏幕映射；相机矩阵相同而屏幕 Y 符号不同，仍会产生上下镜像。

- 世界点到屏幕优先复用 [`TryProjectWorldToScreen`](../../engine/core/math/projection.h)；
  拾取反投影复用同文件的 `TryUnprojectScreenToWorldRay`。不要照搬 Y-up NDC 的屏幕公式。
- 点和线的可见性由调用方处理；跨近平面的线先在齐次空间裁剪，再除以 w。
  裁剪后的端点仍是 Duct logical clip，不能因为绕过世界点 helper 就另用一套 Y 约定。
- 对有效端点，`ndc = clip.xy / clip.w`，映射到目标视口为：

  ```text
  screen.x = imageRect.min.x + (ndc.x + 1) * 0.5 * imageRect.width
  screen.y = imageRect.min.y + (ndc.y + 1) * 0.5 * imageRect.height
  ```

  **这里不能写 `(1 - ndc.y)`**：投影矩阵已处理 Y 方向。矩形、宽高和输出坐标须使用同一单位；
  framebuffer 像素与 UI logical px 的换算只在两者边界做，不能把 DPI 再乘进已换算的结果。
- D3D12 native clip 的 Y 转换只由既有 HLSL vertex-stage adapter 负责，见
  [RHI 坐标系合同](../architecture/01-core/03a-rendering-rhi.md#9-坐标系定义-coordinate-systems)。
  CPU overlay 不按后端再翻转；不要通过改相机、UI 坐标或单个 pass 补偿错误。
- 修改这条路径时，回归须包含偏离画面中心、上下不对称的位置，以及相机 yaw/pitch 变化。
  `ndc.y = 0` 在正反两种公式下结果相同，不能单独证明 Y 方向正确。端点期望值使用已知坐标
  或既有场景投影合同，不调用被测的局部映射生成；沿实际绘制入口检查它与场景投影对齐。
  现有回归在 [`test_editor_viewport_picker.cpp`](../../tests/unit/editor_app/viewport/test_editor_viewport_picker.cpp)
  和 [`test_editor_product_viewport_menus.cpp`](../../tests/unit/editor_app/product/test_editor_product_viewport_menus.cpp)，
  优先扩展这些用例，不另建平行验证设施。

## 2. 矩阵约定

### 2.1 存储布局

- **列主序 (Column-Major)**：`float4x4::m[4][4]` 的第一维是列索引，第二维是行索引
- 访问语义：`m[column][row]`（注意与 GLSL `mat4` 一致）
- 内存布局：`[col0.x, col0.y, col0.z, col0.w, col1.x, ... col3.w]`
- 可直接 `memcpy` 到 GPU push constants 或 uniform buffers，无需转置

### 2.2 乘法语义

- **矩阵乘向量**：`result = matrix * vector` （列向量约定）
- **矩阵乘矩阵**：`result = lhs * rhs`，表示先应用 rhs 变换，再应用 lhs 变换
- **组合变换**：`worldViewProj = proj * view * world`（world 最靠近向量）

### 2.3 矩阵类型

| 类型 | 维度 | 对齐 | 用途 |
|------|------|------|------|
| `float3x3` | 3×3 | C++ `alignof=4`, `sizeof=36` | 旋转、法线变换 |
| `float4x4` | 4×4 | C++ `alignof=16`, `sizeof=64` | Model/View/Proj 完整变换 |

## 3. 向量约定

### 3.1 类型体系

| 类型 | 用途 |
|------|------|
| `float2/3/4` | 标准浮点向量，`float4` 对齐 16B |
| `int2/3/4` | 像素坐标、网格索引、体素 |
| `double2/3/4` | 大世界坐标、高精度计算 |

### 3.2 运算风格

- **自由函数优先**：`Dot(a, b)`、`Length(v)`、`Normalize(v)`，非 `v.length()`
- **无副作用**：所有数学运算返回新值，不修改输入
- **constexpr 优先**：所有不需要 `<cmath>` 的运算标记 `constexpr`

## 4. 旋转约定

### 4.1 四元数 (Quaternion)

- **乘法**：Hamilton 乘积（`i*j=k`, `j*k=i`, `k*i=j`）
- **旋转应用**：`p' = q * p * q^-1`（主动旋转，右手定则）
- **单位四元数**：`w=1, x=y=z=0`
- **存储顺序**：`{x, y, z, w}`

### 4.2 双四元数 (Dual Quaternion)

- **编码**：`DQ = q_real + ε * q_dual`，其中 `ε² = 0`
- **实部**：旋转四元数
- **虚部**：`q_dual = 0.5 * t * q_real`（t 为平移编码为纯四元数）
- **变换**：`p' = r * p * r* + 2 * d * r*`
- **限制**：仅能表示刚体变换（旋转+平移），不支持非均匀缩放

### 4.3 欧拉角

- **输入**：`Quat::FromEuler(pitch, yaw, roll)` — 弧度
- **旋转顺序**：Yaw (Y) → Pitch (X) → Roll (Z)，内旋 (intrinsic)

## 5. 角度单位

- **公共 API 默认弧度 (Radians)**
- **常量**：`kPi`, `kHalfPi`, `kTwoPi`, `kDeg2Rad`, `kRad2Deg`
- **FOV**：`TryPerspective(fovY, ...)` 接收弧度，`fovY` 为垂直全角
- **例外**：仅显式命名含 `Degrees` 的函数可接收角度值

## 6. 浮点容差

### 6.1 默认 Epsilon

| 精度 | 常量 | 值 | 适用场景 |
|------|------|-----|------|
| float | `kEpsilon` | `1.0e-6F` | 通用比较、归一化保护 |
| double | `kEpsilonD` | `1.0e-12` | 大世界坐标、高精度计算 |

### 6.2 比较策略

- **绝对误差**：`|a - b| < kEpsilon` — 用于接近零的值
- **相对误差**：`|a - b| / max(|a|, |b|) < relEpsilon` — 用于大数量级
- **组合比较**：`abs(a - b) <= max(absEpsilon, relEpsilon * max(|a|, |b|))`

### 6.3 退化输入策略

| 操作 | 退化输入 | 行为 |
|------|---------|------|
| `Normalize(v)` 零向量 | 返回零向量 |
| `TryNormalize(v)` 零向量或非有限向量 | 返回 `Result::Err(ErrorCode::InvalidData)` |
| `NormalizeOr(v, fallback)` 零向量或非有限向量 | 返回调用方显式传入的 `fallback` |
| `Normalized(q)` 零四元数 | 返回 Identity |
| `TryInverse(m)` 奇异矩阵 | `Result::Err` |
| `TryLookAt(eye, eye, up)` | `Result::Err` |
| `TryPerspective(near >= far)` | `Result::Err`；不做 near/far 静默交换 |
| `Slerp(a, b, 0)` | `Dot(a,b) < 0` 时自动处理对极点翻转 |
| `TryProject` / `TryUnproject` 非法 viewport 或 `w=0` | `Result::Err` |
| `DualQuat` 输入非单位 scale / shear | `TryFromTRS` / `TryFromMatrix` 返回 `Result::Err` |
| `DualQuat` blend 空输入、权重长度不匹配或权重全零 | `TryDLB` / `TryBlendNormalized` 返回 `Result::Err` |
| `Curve` 弧长采样样本数 `<= 0` | `TryApproximateLength` / `TrySampleByDistance` 返回 `Result::Err` |
| `Curve` 弧长表非法 spline、表大小 `<= 0`、非有限 distance、非单调/零长度表 | `TryBuildArcLengthTable` / `TrySampleByDistanceTable` 返回 `Result::Err` |
| `FBM` octaves `<= 0` 或 `NoiseSettings` 非法 frequency/amplitude | `TryFBM2D` / `TryFBM3D` 返回 `Result::Err` |
| `RidgedNoise` octaves `<= 0` 或非有限参数 | `TryRidgedNoise2D` / `TryRidgedNoise3D` 返回 `Result::Err` |
| `DomainWarp` 非有限坐标或 warp strength | `TryDomainWarp2D` / `TryDomainWarp3D` 返回 `Result::Err` |
| `Morton` 坐标超出编码位宽 | `TryMorton2DEncode` / `TryMorton3DEncode` 返回 `Result::Err` |
| `GridCoordFromWorld` 非法 cell size 或非有限坐标 | `TryGridCoordFromWorld` 返回 `Result::Err` |
| `Large World` 非有限坐标或相对 offset 过大 | `TryToRelativeFloat` / `TryToWorldDouble` / `TryRebaseOrigin` 返回 `Result::Err` |

### 6.4 安全数学工具

- `SafeAcos(x)`：clamp `x` 到 `[-1, 1]` 再调用 `std::acos`
- `SafeSqrt(x)`：有限负数 clamp 到 0；非有限输入按 `Sqrt` 语义传播
- `SafeRcp(x, fallback)` / `SafeDiv(a, b, fallback)`：当除数非有限或接近 0 时返回显式 fallback
- `NormalizeOr(v, fallback)` / `TryNormalize(v)`：调用方显式选择 fallback 或错误返回
- `Saturate(x)`：clamp 到 `[0, 1]`
- `NearlyEqual(a, b)`：组合绝对+相对误差比较

### 6.5 Fast Math

- `duct::math::fast::*` 只用于调用方明确接受近似误差的热路径。
- 默认 `duct::math::Sin/Cos/Sqrt/...` 不自动替换为 fast 版本。
- fast API 的误差边界必须由单元测试锁定；新增 fast 标量函数需要同步 benchmark，逐分量 overload 由标量函数与单元测试覆盖。

## 7. API 命名与稳定性

### 7.1 命名空间

```cpp
namespace duct::math {
    // 公共类型和函数
    namespace detail {
        // 内部实现 — 不得被上层模块直接使用
    }
    namespace simd {
        // SIMD 加速函数 — 内部使用，上层通过通用接口间接调用
    }
}
```

### 7.2 命名规则

- 类型：多数公共类型使用 `PascalCase`（如 `DualQuat`, `TRSDecomposition`）；向量/矩阵基础类型沿用 shader/GLM 风格的小写维度名（如 `float2`, `float3`, `float4`, `int3`, `float4x4`）
- 函数：`PascalCase`（如 `Normalize`, `TryInverse`, `NearlyEqual`）
- 常量：`kPascalCase`（如 `kPi`, `kEpsilon`）
- 文件：`snake_case.h/.cpp`

### 7.3 文档化约定

- 每个新增公共类型必须说明：内存布局、默认值、对齐、GPU 兼容性
- 每个新增公共函数必须说明：退化输入行为、单位、精度保证

## 8. GPU 数据兼容性

| 类型 | C++ `alignof` | C++ `sizeof` | GPU 备注 |
|------|---------------|--------------|----------|
| `float2` | 4 | 8 | `std140`/`std430` 中按 shader 布局规则处理对齐 |
| `float3` | 4 | 12 | 作为 UBO/SSBO 成员时通常需要显式 padding 到 16B 边界 |
| `float4` | 16 | 16 | 可作为 16B 对齐 GPU 向量载体 |
| `float3x3` | 4 | 36 | CPU 紧凑存储；上传到 shader `mat3` 时需按目标布局补齐列 stride |
| `float4x4` | 16 | 64 | 列主序，可直接用于 4×4 矩阵上传 |
| `Quat` | 4 | 16 | CPU 紧凑 `{x,y,z,w}`；作为 GPU `vec4` 成员时由外层结构保证对齐 |
| `Color` | 4 | 16 | CPU 紧凑 RGBA；作为 GPU `vec4` 成员时由外层结构保证对齐 |

布局测试位于 `tests/unit/math/test_math_layout.cpp`，该测试是 C++ ABI 的锁定依据；shader buffer 布局需要在对应 RHI/资源层结构中显式声明 padding。

## 9. 变更记录

| 日期 | 变更 |
|------|------|
| 2026-04-26 | 初始创建 — 固化坐标系、矩阵、角度、容差、命名等核心约定 |
| 2026-04-26 | 补充曲线弧长表、RidgedNoise 与 DomainWarp 的显式失败策略 |
| 2026-10-20 | 补齐世界到视口的 Y-down 映射、后端转换边界及非中心/转动相机回归要求 |
