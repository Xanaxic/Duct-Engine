# Duct Engine 数学库成熟化计划

> 文档性质：可执行实施计划，非架构文档。
> 目标：把 `engine/core/math` 从 Phase 0 可用数学库推进到可长期支撑渲染、场景、物理、动画、编辑器和工具链的成熟游戏引擎数学库。
> 当前日期：2026-04-26

---

## 1. 背景与边界

### 1.1 现有基础

当前 `engine/core/math` 已经具备较好的 Phase 0 基础：

- 基础标量工具：`constants.h`、`math_utils.h`
- 向量类型：`vec2/3/4`、`int2/3/4`、`double2/3/4`
- 矩阵与旋转：`mat3`、`mat4`、`quat`、`dual_quat`
- 颜色工具：`color.h`
- 几何与相交：`geometry.h`、`geometry_primitives.h`、`intersection_tests.h`
- 曲线、随机、噪声：`curves.h`、`random.h`、`noise.h`
- SIMD：`simd.h`、`simd_math.h/.cpp`
- 测试与基准：`tests/unit/math/*`、`tests/benchmark/math/*`

这份计划不要求推倒重写，而是按“稳定接口、补齐能力、验证数值、优化热路径”的顺序演进。

### 1.2 架构约束

实施时必须遵守：

- 数学库属于 L1 Core Foundation，不依赖 RHI、ECS、Scene、Physics、Editor 等上层模块。
- 保持值类型、无虚函数、低开销、头文件自包含。
- 保持 Vulkan/GLSL 友好的列主序矩阵语义。
- 可失败操作继续使用 `Result<T>`，不要用静默 fallback 掩盖错误。
- 新增公共 API 必须配套单元测试，热路径 API 必须配套 benchmark。

### 1.3 非目标

本计划不包含：

- 引入第三方完整数学库替代当前实现。
- 为物理系统复制 Jolt 内部数学类型。
- 在数学库里加入 ECS、渲染资源、编辑器 UI 或平台相关逻辑。
- 在 Phase 0/1 过早实现复杂空间数据库。BVH/Octree 可先提供基础构建块，场景系统再拥有实际索引。

---

## 2. 主要缺口

### P0 缺口：先稳住公共语义

1. 缺少明确的数学约定文档：坐标系、矩阵内存布局、行列访问语义、角度单位、投影深度范围、左乘/右乘约定需要固化。
2. 缺少统一浮点比较与数值分类工具：`NearlyEqual`、`IsFinite`、`IsNaN`、`IsNormalized`、向量/矩阵近似比较应成为公共测试和运行时代码共用能力。
3. 部分 API 对退化输入的行为需要显式分层：例如 `Normalize` 返回零向量，`TryNormalize` 返回 `Result<float3>`，高层根据语义选择。
4. 缺少 ABI/布局测试：`sizeof`、`alignof`、standard-layout、trivially-copyable、GPU push constant 友好性需要锁定。
5. 命名与别名体系还不够稳定：架构文档使用 `float3`、`float4x4`，后续组件可能会想用 `Vec3`、`Mat4`；需要决定是否提供别名，避免后期大面积改名。

### P1 缺口：补齐引擎常用数学构建块

1. 缺少明确 `Transform`/`AffineTransform` 类型：场景、动画、编辑器 Gizmo 会频繁处理 position/rotation/scale，需要比裸 `float4x4` 更安全的中间层。
2. 缺少矩形、视口与屏幕空间类型：`Rect`、`IntRect`、`Viewport`、`Size2D`、`Extent2D`，后续相机、UI、RHI 都会用到。
3. 缺少角度工具或强语义类型：至少需要 `Radians`/`Degrees` 转换 API，避免 FOV、欧拉角、曲线工具混用单位。
4. 缺少基础坐标编码工具：Morton encode/decode、grid/voxel helper、空间 hashing，是 Scene loose octree、terrain、PCG 的前置能力。
5. 缺少更完整的包围体工具：AABB 合并、扩张、中心/半径、表面积、变换后 AABB、从点集/三角形生成包围体。

### P2 缺口：面向渲染和场景的大规模查询

1. 架构文档提到 BVH，但当前尚无 BVH 构建与遍历实现。
2. 视锥剔除仅有单对象函数，缺少批量 AABB/Sphere 剔除接口和 benchmark。
3. Meshlet、shadow cascade、screen-size LOD 所需的投影/屏幕空间工具不足。
4. 缺少 frustum corner extraction、AABB projected bounds、sphere screen radius 等渲染常用工具。
5. 缺少面向 GPU 的 packed 类型与转换策略，例如 normalized color packing、half conversion、snorm/unorm packing。

### P3 缺口：面向动画和编辑器的高级工具

1. Quaternion API 还需要补齐 `Nlerp`、`LookRotation`、`FromToRotation`、swing-twist 分解、欧拉角导出与旋转顺序说明。
2. Dual quaternion 需要补齐蒙皮/插值测试、与矩阵/TRS 的往返验证。
3. 曲线系统只有函数级 API，缺少曲线段、样条路径、弧长估计、按距离采样、切线/法线计算。
4. 编辑器需要 gizmo 相关数学：ray-plane、ray-axis、closest points between rays/segments、screen-to-world/world-to-screen 工具。
5. 大世界坐标只具备 double 向量基础，还缺少 world origin rebasing、float-relative transform 的明确工具层。

### P4 缺口：性能、正确性和维护性

1. SIMD 目前覆盖面有限，且主要是函数指针 dispatch；需要明确哪些热路径值得优化，避免无收益的 SIMD 化。
2. 缺少随机/噪声的统计和 determinism 测试，例如固定 seed golden values、跨平台一致性边界。
3. 缺少 fuzz/property-based 测试：矩阵逆、TRS 分解、相交测试、投影/反投影非常适合做性质测试。
4. 缺少 benchmark 基线阈值和回归记录，后续优化难以判断是否退步。
5. 缺少公共 API 稳定性清单，执行者容易在实现新功能时随手改旧语义。

---

## 3. 推进原则

1. 先固化语义，再扩 API。
2. 优先补上会被多模块复用的基础能力。
3. 每个新增类型必须说明内存布局、默认值、单位和退化输入行为。
4. 单对象 API 和批量 API 分开设计：前者可读，后者为热路径优化。
5. SIMD 只优化已被 benchmark 证明的热路径。
6. 数学库不做上层决策，只提供小而确定的构建块。

---

## 4. 任务路线图

### Milestone M0：数学语义与测试底座

目标：让后续所有功能建立在稳定、可验证的语义上。

#### Task M0.1：新增数学库约定文档

文件：

- 新增 `docs/engineering/math-conventions.md`
- 可选更新 `docs/architecture/01-core/02-core-foundation.md`

内容：

- 世界坐标：右手系、Y-up。
- View Space：相机看向 `-Z`。
- Clip Space：Vulkan `Z = [0, 1]`，NDC Y 向下。
- 矩阵：列主序存储，明确 `m[column][row]` 访问语义。
- 向量乘法：明确 `matrix * vector` 的约定。
- 角度：公共 API 默认弧度，只有显式 `Degrees` 命名才接收角度。
- 浮点容差：默认 epsilon 与相对误差策略。

验收：

- 文档中每条约定都能对应到现有 API 或待办任务。
- `mat4::Perspective`、`LookAt`、`ExtractFrustumPlanes` 的语义在文档中被明确说明。

#### Task M0.2：浮点比较与数值分类工具

建议文件：

- 新增 `engine/core/math/epsilon.h` 或扩展 `math_utils.h`
- 新增 `tests/unit/math/test_epsilon.cpp`

建议 API：

- `NearlyEqual(float a, float b, float absEpsilon, float relEpsilon)`
- `NearlyEqual(float2/3/4, ...)`
- `NearlyEqual(float3x3/float4x4, ...)`
- `IsFinite(float/float2/float3/float4/Quat/matrix)`
- `IsNormalized(float3/Quat, epsilon)`
- `SafeAcos(float)`、`SafeSqrt(float)`、`Saturate(float)`

验收：

- 所有现有数学测试逐步改用统一近似比较。
- NaN/Inf 输入测试覆盖清楚。
- 不改变现有业务 API 行为，只补公共工具。

#### Task M0.3：布局与 ABI 锁定测试

建议文件：

- 新增 `tests/unit/math/test_math_layout.cpp`

覆盖：

- `sizeof` / `alignof`：`float2/3/4`、`float3x3`、`float4x4`、`Quat`、`Color`、`AABB`、`Sphere`。
- `std::is_standard_layout_v`
- `std::is_trivially_copyable_v`
- GPU 友好类型的 `static_assert`。

验收：

- 每个对外基础类型都有布局测试。
- 文档说明哪些类型允许直接上传 GPU，哪些类型只适合 CPU。

#### Task M0.4：退化输入策略整理

建议工作：

- 梳理 `Normalize`、`Inverse`、`Decompose`、`LookAt`、`Perspective`、`FromAxisAngle`、相交测试等函数。
- 对会失败或语义不唯一的函数提供 `Try*` 版本。
- 保留便利版本时，必须说明其失败策略：assert、返回 identity、返回 zero、或 `Unwrap()`。

验收：

- 每个 `Try*` API 都返回 `Result<T>`。
- 测试覆盖零长度向量、奇异矩阵、非法 near/far、退化三角形等输入。

---

### Milestone M1：基础类型补齐

目标：补上多系统会共同依赖的通用类型，减少上层重复造小工具。

#### Task M1.1：角度工具

建议文件：

- 新增 `engine/core/math/angle.h`
- 新增 `tests/unit/math/test_angle.cpp`

建议 API：

- `DegreesToRadians(float)`
- `RadiansToDegrees(float)`
- `SinCos(float radians)`
- 可选轻量类型：`struct Radians`、`struct Degrees`

验收：

- `Perspective`、`FromEuler` 等文档明确接收 radians。
- 测试覆盖常用角度和边界值。

#### Task M1.2：Transform 与 Affine 工具

建议文件：

- 新增 `engine/core/math/transform.h`
- 新增 `tests/unit/math/test_transform.cpp`

建议 API：

- `struct Transform { float3 position; Quat rotation; float3 scale; }`
- `Transform::Identity()`
- `ToMat4(Transform)`
- `TryFromMat4(float4x4)`
- `Combine(parent, child)`
- `Inverse(Transform)` 或 `TryInverse(Transform)`
- `TransformPoint`、`TransformVector`、`TransformDirection`

验收：

- `Transform -> Mat4 -> Transform` 往返测试通过。
- 非均匀缩放、负缩放、反射、shear 的行为被明确测试或明确拒绝。
- Scene Transform 组件未来可直接复用此类型或其语义。

#### Task M1.3：Rect、Viewport、Extent 类型

建议文件：

- 新增 `engine/core/math/rect.h`
- 新增 `tests/unit/math/test_rect.cpp`

建议类型：

- `float2`/`int2` 已存在，可在此基础上定义：
- `Rect`：浮点屏幕/UV 区域。
- `IntRect`：像素裁剪区域。
- `Extent2D`：宽高。
- `Viewport`：x/y/width/height/minDepth/maxDepth。

验收：

- 支持 contains、overlap、intersection、union、inflate、area。
- 坐标半开区间还是闭区间必须写入注释和测试。

#### Task M1.4：AABB 与包围体工具增强

建议文件：

- 扩展 `geometry.h`
- 新增或扩展 `tests/unit/math/test_geometry.cpp`

建议 API：

- `AABB::Empty()`、`AABB::FromCenterExtents()`
- `Center(AABB)`、`Extents(AABB)`、`SurfaceArea(AABB)`、`Volume(AABB)`
- `Union(AABB, AABB)`、`Expand(AABB, float3)`、`Contains`
- `TransformAABB(float4x4, AABB)`
- `SphereFromAABB`、`AABBFromPoints`

验收：

- Transform AABB 对旋转、非均匀缩放、平移都有测试。
- Scene octree、frustum culling 可直接复用这些 API。

#### Task M1.5：Morton 与网格工具

建议文件：

- 新增 `engine/core/math/spatial_code.h`
- 新增 `tests/unit/math/test_spatial_code.cpp`

建议 API：

- `Morton2DEncode/Decode`
- `Morton3DEncode/Decode`
- `GridCoordFromWorld`
- `WorldFromGridCoord`
- `HashGridCoord`

验收：

- Morton encode/decode 往返测试。
- 负坐标策略明确：禁止、偏移编码，或 signed zigzag。

---

### Milestone M2：渲染与场景数学

目标：支撑 Phase 1/2 的相机、剔除、LOD、GPU-driven rendering。

#### Task M2.1：投影、反投影与屏幕空间工具

建议文件：

- 新增 `engine/core/math/projection.h`
- 新增 `tests/unit/math/test_projection.cpp`

建议 API：

- `ProjectWorldToClip`
- `ProjectWorldToNDC`
- `ProjectWorldToScreen`
- `UnprojectScreenToWorldRay`
- `ComputeScreenRadius(Sphere, CameraLikeData)`
- `ComputeProjectedAABB`
- `ExtractFrustumCorners`

验收：

- 与 Vulkan 深度范围 `[0, 1]` 一致。
- 覆盖不同 viewport、near/far、FOV、aspect。
- 可用于 LOD screen-size 计算和 editor picking。

#### Task M2.2：Frustum 工具增强

建议文件：

- 扩展 `geometry.h` / `intersection_tests.h`
- 新增 `tests/unit/math/test_frustum.cpp`

建议 API：

- `NormalizePlane`
- `ClassifyAABBFrustum`：Outside / Intersect / Inside
- `ClassifySphereFrustum`
- `BuildFrustumFromViewProjection`
- `BuildFrustumFromCamera`

验收：

- 不只返回 bool，支持完全包含和部分相交。
- 为 Scene 的 loose octree 剪枝提供直接 API。

#### Task M2.3：批量剔除 API

建议文件：

- 新增 `engine/core/math/culling.h`
- 新增 `tests/unit/math/test_culling.cpp`
- 扩展 `tests/benchmark/math/bench_simd.cpp`

建议 API：

- `CullAABBs(std::span<const AABB>, const Frustum&, std::span<uint8_t> outMask)`
- `CullSpheres(std::span<const Sphere>, const Frustum&, std::span<uint8_t> outMask)`
- 可选 SoA 输入版本：`CullAABBsSoA`

验收：

- Scalar 与 SIMD 路径结果一致。
- benchmark 至少覆盖 1k、10k、100k 个包围体。
- 输出格式适合后续生成可见列表。

#### Task M2.4：基础 BVH 构建块

建议文件：

- 新增 `engine/core/math/bvh.h`
- 新增 `engine/core/math/bvh.cpp`（如实现较大）
- 新增 `tests/unit/math/test_bvh.cpp`
- 新增 `tests/benchmark/math/bench_bvh.cpp`

第一阶段只做 CPU 基础 BVH：

- `BVHPrimitive { AABB bounds; uint32_t id; }`
- `BVHNode { AABB bounds; uint32_t leftOrFirst; uint32_t count; }`
- median split builder
- iterative ray/AABB traversal
- frustum query

第二阶段再考虑：

- SAH builder
- 4-way/8-way wide BVH
- SIMD traversal
- refit for dynamic objects

验收：

- 构建结果 bounds 正确覆盖所有 primitive。
- Ray traversal 与 brute force 结果一致。
- Frustum query 与 brute force 结果一致。
- 不把 Entity、Mesh、Resource 等上层类型放进 math BVH。

#### Task M2.5：GPU 打包与半精度工具

建议文件：

- 新增 `engine/core/math/packing.h`
- 新增 `tests/unit/math/test_packing.cpp`

建议 API：

- `PackUnorm4x8` / `UnpackUnorm4x8`
- `PackSnorm4x8` / `UnpackSnorm4x8`
- `FloatToHalfBits` / `HalfBitsToFloat`
- `PackNormalOctahedral` / `UnpackNormalOctahedral`
- `PackTangentFrame`（可选）

验收：

- roundtrip 误差有明确阈值。
- 与 shader 侧预期布局一致，后续 shader 添加时补 golden tests。

---

### Milestone M3：动画、曲线与编辑器工具

目标：支撑骨骼动画、相机路径、编辑器拾取、Gizmo 操作。

#### Task M3.1：Quaternion API 增强

建议文件：

- 扩展 `quat.h`
- 扩展 `tests/unit/math/test_quat.cpp`

建议 API：

- `Nlerp`
- `LookRotation(forward, up)`
- `FromToRotation(from, to)`
- `ToEuler`，同时说明旋转顺序
- `SwingTwistDecompose`
- `AngleAxis`
- `AngularDistance`

验收：

- 覆盖平行、反平行、零向量输入。
- 与 `ToMat3` 往返误差稳定。
- 旋转顺序文档化。

#### Task M3.2：DualQuat 验证与动画接口补齐

建议文件：

- 扩展 `dual_quat.h`
- 扩展 `tests/unit/math/test_dual_quat.cpp`

建议 API：

- `FromRotationTranslation`
- `GetTranslation`
- `TransformPoint`
- `Normalize`
- `BlendNormalized(std::span<const DualQuat>, std::span<const float>)`

验收：

- 与 `float4x4::TRS` 在刚体变换下结果一致。
- 插值后 normalization 行为明确。
- 不支持 scale 的限制写清楚。

#### Task M3.3：曲线对象化

建议文件：

- 扩展 `curves.h` 或拆分 `spline.h`
- 新增 `tests/unit/math/test_spline.cpp`

建议类型：

- `CubicBezierSegment`
- `HermiteSegment`
- `CatmullRomSpline`
- `CurveSample { position, tangent }`

建议 API：

- `Evaluate(t)`
- `Derivative(t)`
- `ApproximateLength(samples)`
- `SampleByDistance(distance)`
- `BuildArcLengthTable`

验收：

- 相机轨道和 Sequencer 可直接复用。
- 弧长采样误差有测试阈值。

#### Task M3.4：编辑器拾取与 Gizmo 数学

建议文件：

- 新增 `engine/core/math/picking.h`
- 新增 `tests/unit/math/test_picking.cpp`

建议 API：

- `ClosestPointRayRay`
- `ClosestPointSegmentSegment`
- `IntersectRayPlane`
- `IntersectRayDisk`
- `IntersectRayTorusApprox`（可选）
- `DistancePointRay`
- `BuildPickingRay`

验收：

- 可支撑 translate/rotate/scale gizmo 的基础命中测试。
- 不依赖 Editor 模块。

#### Task M3.5：Large World Coordinates 基础工具

建议文件：

- 新增 `engine/core/math/large_world.h`
- 新增 `tests/unit/math/test_large_world.cpp`

建议 API：

- `WorldOrigin { double3 origin; }`
- `ToRelativeFloat(double3 world, WorldOrigin origin)`
- `ToWorldDouble(float3 relative, WorldOrigin origin)`
- `RebaseOrigin`

验收：

- 大坐标下相对 float 精度测试通过。
- 不引入场景流式加载策略，只提供坐标变换工具。

---

### Milestone M4：随机、噪声、颜色与材质数学

目标：让程序化、采样、颜色管线更可靠。

#### Task M4.1：随机数 determinism 与分布测试

建议文件：

- 扩展 `tests/unit/math/test_random.cpp`
- 新增 `tests/unit/math/test_random_golden.cpp`

内容：

- 固定 seed golden sequence。
- PCG32 / Xoshiro jump 行为测试。
- 分布函数范围测试。
- 半球采样方向一致性测试。

验收：

- Windows/Linux 下 golden sequence 一致。
- 任何 RNG 算法修改都能被测试捕获。

#### Task M4.2：噪声参数对象与分形工具

建议文件：

- 扩展 `noise.h`
- 扩展 `tests/unit/math/test_noise.cpp`

建议类型：

- `NoiseSettings { seed, frequency, amplitude, octaves, lacunarity, gain }`

建议 API：

- `FBM2D/3D(settings)`
- `RidgedNoise`
- `DomainWarp`
- `NoiseGradient2D`（可选）

验收：

- 固定参数 golden value 测试。
- 输出范围明确，不同噪声函数是否归一化写清楚。

#### Task M4.3：颜色空间与材质辅助数学

建议文件：

- 扩展 `color.h` 或新增 `color_space.h`
- 新增 `tests/unit/math/test_color_space.cpp`

建议 API：

- `LinearRGB` / `SRGB` 语义说明或轻量 wrapper。
- `RGBToHSV` / `HSVToRGB` 的独立函数版本。
- `RGBToXYZ` / `XYZToRGB`
- `CCTToRGB`（可选）
- `Luminance709` / `Luminance2020`
- `ExposureToMultiplier`

验收：

- HDR 输入不被错误 clamp，只有明确转 sRGB 输出时 clamp。
- 与后处理 tonemapping 预期一致。

---

### Milestone M5：性能工程与维护机制

目标：让数学库之后可持续扩展，不靠人工直觉判断性能和正确性。

#### Task M5.1：Benchmark 基线与回归记录

建议文件：

- 扩展 `tests/benchmark/math/*`
- 新增 `docs/benchmark/math-baseline.md`

覆盖：

- vec dot/cross/normalize
- mat4 multiply
- mat4 inverse/decompose
- transform arrays
- frustum culling batch
- BVH build/query
- noise sampling

验收：

- 每个 benchmark 记录数据规模、CPU、编译器、构建配置。
- 后续优化 PR 必须说明相对基线变化。

#### Task M5.2：Property-based / fuzz 测试

建议文件：

- 新增 `tests/unit/math/test_math_properties.cpp`

覆盖性质：

- `M * Inverse(M) ~= I`
- `Normalize(v)` 长度为 1 或退化策略明确
- `Quat -> Mat3 -> Quat` 保持旋转等价
- `TransformPoint(Inverse(T), TransformPoint(T, p)) ~= p`
- BVH 查询结果等价于 brute force

验收：

- 固定 seed，可复现失败。
- 失败输出包含 seed 和输入参数。

#### Task M5.3：SIMD 策略收敛

建议工作：

- 列出真正需要 SIMD 的热路径。
- 优先级建议：
  1. 批量 AABB frustum culling
  2. 批量 mat4 * point/vector
  3. skinning 前置 CPU fallback
  4. noise 批采样（可选）
- 为每个 SIMD API 保留 scalar reference。

验收：

- SIMD 与 scalar bitwise 或 epsilon 结果对齐。
- 没有 benchmark 证明收益的函数不做 SIMD 化。

#### Task M5.4：Public API 稳定性清单

建议文件：

- 新增 `docs/engineering/math-api-stability.md`

内容：

- Stable API：上层可依赖，改动需迁移说明。
- Experimental API：允许迭代。
- Internal detail：不得跨模块依赖。

验收：

- `detail::` 命名空间内函数不得被上层模块直接使用。
- 新增公共 API 时必须更新稳定性清单。

---

## 5. 推荐执行顺序

短期优先级：

1. M0.1 数学约定文档
2. M0.2 浮点比较与数值分类工具
3. M0.3 布局与 ABI 测试
4. M1.2 Transform 与 Affine 工具
5. M1.4 AABB 与包围体工具增强
6. M2.1 投影、反投影与屏幕空间工具
7. M2.2 Frustum 工具增强

中期优先级：

1. M2.3 批量剔除 API
2. M2.4 基础 BVH 构建块
3. M3.1 Quaternion API 增强
4. M3.4 编辑器拾取与 Gizmo 数学
5. M5.1 Benchmark 基线

长期优先级：

1. M3.2 DualQuat 动画接口补齐
2. M3.3 曲线对象化
3. M3.5 Large World Coordinates
4. M4 随机、噪声、颜色增强
5. M5.2/M5.3/M5.4 性能与维护机制

---

## 6. 文件清单建议

### 新增头文件候选

```text
engine/core/math/angle.h
engine/core/math/epsilon.h
engine/core/math/transform.h
engine/core/math/rect.h
engine/core/math/spatial_code.h
engine/core/math/projection.h
engine/core/math/culling.h
engine/core/math/bvh.h
engine/core/math/packing.h
engine/core/math/picking.h
engine/core/math/large_world.h
```

### 新增源文件候选

```text
engine/core/math/bvh.cpp
```

只有实现明显变大或需要隐藏内部细节时才新增 `.cpp`。简单、纯函数、模板、`constexpr` 工具优先保持头文件实现。

### 新增测试候选

```text
tests/unit/math/test_angle.cpp
tests/unit/math/test_epsilon.cpp
tests/unit/math/test_math_layout.cpp
tests/unit/math/test_transform.cpp
tests/unit/math/test_rect.cpp
tests/unit/math/test_spatial_code.cpp
tests/unit/math/test_projection.cpp
tests/unit/math/test_frustum.cpp
tests/unit/math/test_culling.cpp
tests/unit/math/test_bvh.cpp
tests/unit/math/test_packing.cpp
tests/unit/math/test_picking.cpp
tests/unit/math/test_large_world.cpp
tests/unit/math/test_math_properties.cpp
```

### 新增文档候选

```text
docs/engineering/math-conventions.md
docs/engineering/math-api-stability.md
docs/benchmark/math-baseline.md
```

---

## 7. 每项任务的 Definition of Done

任意数学库任务完成前必须满足：

1. 对应架构/约定文档已阅读，新增公共语义已记录。
2. Public 头文件自包含。
3. 新增 API 命名符合 PascalCase 函数、snake_case 文件规则。
4. 退化输入行为明确，不隐藏失败原因。
5. 单元测试覆盖正常输入、边界输入、退化输入。
6. 热路径新增或修改时补 benchmark。
7. `cmake --preset debug-vcpkg` 配置通过。
8. `cmake --build --preset debug-vcpkg` 构建通过。
9. `ctest --preset debug --output-on-failure` 测试通过。

---

## 8. 风险与控制

| 风险 | 影响 | 控制方式 |
|------|------|----------|
| 过早大规模重构现有 API | 上层代码和测试大量震荡 | 先补工具和别名，旧 API 分阶段迁移 |
| SIMD 优化收益不明确 | 代码复杂度上升 | 先 benchmark，后 SIMD |
| 数学约定不统一 | 渲染、相机、编辑器出现隐性 bug | 先完成 `math-conventions.md` |
| 退化输入 silent fallback | bug 难定位 | 可失败路径提供 `Try*` API |
| BVH 过度设计 | L1 math 承担 Scene 职责 | math 只放 primitive bounds 与 query，不持有 Entity |
| 颜色空间误用 | 后处理和材质表现错误 | 线性/sRGB/HDR 行为写入 API 注释和测试 |
| 大世界坐标过早侵入所有类型 | API 复杂化 | double 工具独立，不替换 float 主路径 |

---

## 9. 首轮建议拆分

如果只先做一轮，建议拆成 5 个小 PR：

### PR 1：约定与测试底座

- `docs/engineering/math-conventions.md`
- `epsilon.h`
- `test_epsilon.cpp`
- `test_math_layout.cpp`

### PR 2：Transform 与包围体

- `transform.h`
- AABB helper 扩展
- `test_transform.cpp`
- 扩展 `test_geometry.cpp`

### PR 3：投影、Frustum、屏幕空间

- `projection.h`
- Frustum classify API
- `test_projection.cpp`
- `test_frustum.cpp`

### PR 4：批量剔除与 benchmark

- `culling.h`
- `test_culling.cpp`
- 扩展 `bench_simd.cpp`

### PR 5：BVH 第一版

- `bvh.h`
- `bvh.cpp`
- `test_bvh.cpp`
- `bench_bvh.cpp`

这 5 个 PR 完成后，数学库会从“基础可用”进入“能支撑 Scene/Renderer Phase 2”的状态。

---

## 10. 当前实施状态（2026-04-26）

本轮实现已覆盖首轮建议 PR 的主体能力，并额外补齐 M1.5、M3.2、M3.3、M3.5、M4/M5 的基础版本。验证基线为：VS Code CMake Tools build result code 0，CTest 48/48 通过。

已完成：

- M0.1：`docs/engineering/math-conventions.md`
- M0.2：`epsilon.h` 与统一近似比较/安全数学/数值分类
- M0.3：基础类型 ABI/布局测试
- M1.1：角度转换与 `SinCos`
- M1.2：`Transform`、矩阵往返、显式失败路径
- M1.3：`Rect` / `IntRect` / `Extent2D` / `Viewport`
- M1.4：AABB helper、包围体辅助函数
- M2.1：投影、反投影、屏幕空间与 frustum corners
- M2.2：Frustum classify 与 Vulkan `[0,1]` depth 的 VP 提取
- M2.3：Scalar 批量 AABB/Sphere 剔除 API 与 10K 3D grid benchmark
- M2.4：基础 median-split BVH、ray query、frustum query 与 1K 3D grid benchmark
- M2.5：UNORM packing、half bits 转换、octahedral normal packing
- M3.1：Quaternion `Nlerp` / `LookRotation` / `FromToRotation` / Euler / swing-twist / angle helpers
- M3.2：DualQuat 刚体矩阵/TRS 显式失败路径、`TryDLB` / `TryBlendNormalized`
- M3.3：`CubicBezierSegment` / `HermiteSegment` / `CatmullRomSpline` 基础对象化、弧长近似、弧长表构建与按距离查表采样
- M3.4：picking/gizmo 基础射线工具
- M3.5：`WorldOrigin`、relative float / world double 转换与显式 rebase 失败路径
- M4.1：PCG32 / Xoshiro 固定 seed golden sequence 与分布范围测试
- M4.2：`NoiseSettings`、settings-based FBM、`RidgedNoise2D/3D`、`DomainWarp2D/3D` 与非法参数显式失败路径
- M4.3：RGB ↔ XYZ、`ExposureToMultiplier`、`Luminance709`、`Luminance2020`
- M5.1：`docs/benchmark/math-baseline.md` 记录 vec3/mat4/SIMD、批量剔除、BVH、噪声 benchmark 基线
- M5.2：`test_math_properties.cpp` 覆盖矩阵逆、归一化、Quat/Mat3 往返等基础性质，并支持固定 seed / `DUCT_MATH_PROPERTY_SEED` 复现失败
- M5.4：`docs/engineering/math-api-stability.md` 公共 API 稳定性清单

延期项结论：

- 本计划内的延期项已完成；`BuildArcLengthTable` / 按距离查表采样、`RidgedNoise`、`DomainWarp`、`Luminance709/2020`、批量剔除/BVH/噪声 benchmark、可复现 seed property 测试均已落地。
- `CCTToRGB` 与 `NoiseGradient2D` 在任务描述中标为可选，保留为未来颜色科学/程序化材质扩展，不阻塞本数学库成熟化计划完成状态。

