# Math Library Enhancement Implementation Plan

> **For Claude:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task.

**Goal:** 将 Duct Engine 数学库从不完整的基础骨架升级为全面的游戏引擎级数学库，对标 `docs/architecture/01-core/02-core-foundation.md` 中定义的全部数学模块规格。

**Architecture:** 纯头文件值类型（header-only, value types），`constexpr` 优先，列主序矩阵，`duct::math` 命名空间。不引入外部依赖（无 GLM）。所有向量/矩阵类型按 int/float/double 三精度覆盖。Dual Quat 为骨骼动画做准备。SIMD 提供 SSE4.1 加速路径。RNG、噪声、曲线、颜色全部补齐。

**Tech Stack:** C++20, doctest, SSE4.1 intrinsics (x64), NEON detection (ARM64)

---

## 当前状态审计

### 已有（完整度 ~40%）

| 类型 | 已有操作 | 缺失 |
|------|---------|------|
| `float2/3/4` | +, -, *, /, Dot, Length, Normalize, Lerp, Reflect(float3) | `+=`, `-=`, `*=`, `/=`, 一元`-`, `==`, `!=`, `LengthSquared`, `Refract`, 分量 Min/Max/Clamp/Abs/Floor/Ceil/Round, Swizzle, int/double 变体 |
| `float3x3` | Identity, FromColumns, Transposed, Determinant, Inverse, mat*vec, mat*mat | `==`, `!=`, `operator-`, FromRows |
| `float4x4` | Identity, TRS, LookAt, Perspective, Ortho, Transposed, Determinant, Inverse, GetTranslation, GetScale, GetRotation, mat*mat, mat*vec4 | `==`, `!=`, `Decompose`（统一 TRS 分解返回）, FromColumns |
| `Quat` | Identity, FromAxisAngle, FromEuler, FromMat3, Normalized, Conjugate, Inverse, Slerp, RotateVector, 运算符 | 一元`-`, `==`, `!=`, `ToMat4`, `Angle`(提取角度), `AngleBetween` |
| `Color` | LinearToSRGB, SRGBToLinear, FromHex, ToSRGB, FromSRGB | RGB↔HSV, Luminance, `==`, `!=`, 运算符+/*, SRGB 快捷构造 |
| `geometry` | Ray, AABB, Sphere, Plane, Frustum + 4 个相交测试 | OBB, Capsule, Cylinder, Cone, Triangle + 6 个相交测试 |
| `math_utils` | Clamp, Lerp(scalar), SmoothStep, IsPowerOfTwo, NextPowerOfTwo | Remap, InverseLerp, Fract, Round/Floor/Ceil 向量重载 |
| `simd` | Backend 检测 (Scalar/SSE4_1/AVX2/NEON) | **无任何 SIMD 加速实现** — 所有运算走 Scalar |
| `constants` | kPi, kTwoPi, kHalfPi, kDeg2Rad, kRad2Deg, kEpsilon | kSqrt2, kSqrt3, kInfinity, kNaN |

### 完全缺失

- **int2/3/4** — 像素坐标、网格索引、体素
- **double2/3/4** — 大世界坐标
- **DualQuat** — 骨骼动画刚体变换
- **RNG** (PCG32, Xoshiro256+) + 分布函数
- **Noise** (Perlin, Simplex, Worley, FBM)
- **Curves/Splines** (Catmull-Rom, Cubic Bezier, Hermite)
- **OBB, Capsule, Cylinder, Cone, Triangle**

---

## 任务分解

### Task 1: 修复现有类型的基础遗漏（最高优先）

#### Task 1.1: 补齐比较运算符与一元负号

**Files:**
- Modify: `engine/core/math/vec2.h`
- Modify: `engine/core/math/vec3.h`
- Modify: `engine/core/math/vec4.h`
- Modify: `engine/core/math/mat3.h`
- Modify: `engine/core/math/mat4.h`
- Modify: `engine/core/math/quat.h`
- Modify: `engine/core/math/color.h`
- Modify: `tests/unit/test_vec2.cpp`, `test_vec3.cpp`, `test_vec4.cpp`, `test_mat3.cpp`, `test_mat4.cpp`, `test_quat.cpp`, `test_color.cpp`

**Step 1: Update vec2 test — add comparison and negation tests**

In `tests/unit/test_vec2.cpp`, add:
```cpp
// Unary negation
const float2 neg = -float2{1.0F, -2.0F};
assert(neg.x == -1.0F && neg.y == 2.0F);

// Equality
assert(float2{1.0F, 2.0F} == float2{1.0F, 2.0F});
assert(float2{1.0F, 2.0F} != float2{1.0F, 3.0F});
```

**Step 2: Run test to verify it fails**

```bash
cmake --build --preset debug-vcpkg --target duct_test_vec2
./build/debug/tests/unit/duct_test_vec2
```
Expected: COMPILE ERROR — no `operator-` for float2.

**Step 3: Implement in vec2.h**

```cpp
[[nodiscard]] constexpr float2 operator-(float2 value) {
    return {-value.x, -value.y};
}

[[nodiscard]] constexpr bool operator==(float2 lhs, float2 rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y;
}

[[nodiscard]] constexpr bool operator!=(float2 lhs, float2 rhs) {
    return !(lhs == rhs);
}
```

**Step 4: Run test to verify it passes**

```bash
cmake --build --preset debug-vcpkg --target duct_test_vec2 && ./build/debug/tests/unit/duct_test_vec2
```
Expected: PASS (return 0).

**Step 5: Repeat for vec3, vec4, mat3, mat4, quat, color**

Do the same TDD cycle for each type:
- `vec3`: unary `-`, `==`, `!=`
- `vec4`: unary `-`, `==`, `!=`
- `mat3`: `==`, `!=`, `operator-(matrix)` (negate all elements)
- `mat4`: `==`, `!=`
- `quat`: unary `-`, `==`, `!=`
- `color`: `==`, `!=`

**Step 6: Commit**

```bash
git add engine/core/math/ tests/unit/
git commit -m "feat(math): add comparison operators and unary negation to vec/mat/quat/color types"
```

---

#### Task 1.2: 补齐复合赋值运算符

对所有向量和矩阵类型添加 `+=`, `-=`, `*=`, `/=`。

**Files:**
- Modify: `engine/core/math/vec2.h`, `vec3.h`, `vec4.h`
- Modify: `tests/unit/test_vec2.cpp`, `test_vec3.cpp`, `test_vec4.cpp`

**Implementation pattern (per type):**

```cpp
constexpr float2& operator+=(float2& lhs, float2 rhs) {
    lhs.x += rhs.x;
    lhs.y += rhs.y;
    return lhs;
}
constexpr float2& operator-=(float2& lhs, float2 rhs) {
    lhs.x -= rhs.x;
    lhs.y -= rhs.y;
    return lhs;
}
constexpr float2& operator*=(float2& lhs, float scalar) {
    lhs.x *= scalar;
    lhs.y *= scalar;
    return lhs;
}
constexpr float2& operator/=(float2& lhs, float scalar) {
    lhs.x /= scalar;
    lhs.y /= scalar;
    return lhs;
}
```

**Test example:**
```cpp
float2 v{1.0F, 2.0F};
v += float2{3.0F, 4.0F};
assert(v == float2{4.0F, 6.0F});
```

**Commit:**
```bash
git commit -m "feat(math): add compound assignment operators to vector types"
```

---

#### Task 1.3: 补齐向量缺失的自由函数

**Files:**
- Modify: `engine/core/math/vec2.h`, `vec3.h`, `vec4.h`
- Modify: `tests/unit/test_vec2.cpp`, `test_vec3.cpp`, `test_vec4.cpp`

**New functions to add:**

| 函数 | 适用类型 | 说明 |
|------|---------|------|
| `LengthSquared(v)` | float2/3/4, Quat | `Dot(v,v)`, 无需 sqrt |
| `Distance(a,b)` | float2/3/4 | `Length(b-a)` |
| `DistanceSquared(a,b)` | float2/3/4 | 避免 sqrt |
| `Refract(I,N,eta)` | float3 | Snell 折射, 返回 bool+结果 |
| `Min(a,b)` | float2/3/4 | 分量最小值 |
| `Max(a,b)` | float2/3/4 | 分量最大值 |
| `Clamp(v,minV,maxV)` | float2/3/4 | 分量 Clamp |
| `Abs(v)` | float2/3/4 | 分量绝对值 |
| `Floor(v)` | float2/3/4 | 分量 floor |
| `Ceil(v)` | float2/3/4 | 分量 ceil |
| `Round(v)` | float2/3/4 | 分量 round |
| `AngleBetween(a,b)` | float3 only | `acos(Dot(norm(a),norm(b)))` |

**Test for LengthSquared:**
```cpp
assert(LengthSquared(float2{3.0F, 4.0F}) == 25.0F);
```

**Test for Refract (critical — validates Snell's law):**
```cpp
// Refract entering denser medium (air→glass, eta=0.667)
bool refracted = Refract(float3{0.707F,-0.707F,0.0F}, float3{0.0F,1.0F,0.0F}, 0.667F, result);
assert(refracted);
// Total internal reflection
bool tir = Refract(float3{0.0F,-1.0F,0.0F}, float3{0.0F,1.0F,0.0F}, 1.5F, result);
assert(!tir);
```

**Commit:**
```bash
git commit -m "feat(math): add LengthSquared, Distance, component-wise ops, Refract to vectors"
```

---

### Task 2: int & double 向量变体

#### Task 2.1: 实现 int2/int3/int4

**Files:**
- Create: `engine/core/math/int2.h`, `engine/core/math/int3.h`, `engine/core/math/int4.h`
- Modify: `engine/core/math/math.h` (add includes)
- Create: `tests/unit/test_int2.cpp`, `test_int3.cpp`, `test_int4.cpp`
- Modify: `tests/unit/CMakeLists.txt` (add test targets)

**Design principles:**
- 与 float 向量完全一致的操作集（除了除法用整数除法、不提供 Normalize/Length/Lerp 等浮点专属）
- 提供 `+`, `-`, `*`(标量), `/`(标量), `==`, `!=`, 分量 Min/Max/Clamp/Abs
- `int2` ↔ `float2` 显式转换函数 `ToFloat2`, `ToInt2`

**API sketch (`int2.h`):**
```cpp
namespace duct::math {

struct int2 {
    int x = 0;
    int y = 0;

    constexpr int2() = default;
    constexpr int2(int xValue, int yValue) : x(xValue), y(yValue) {}

    // Operators: +, -, *(scalar), /(scalar), unary -, +=, -=, *=, /=, ==, !=
};

[[nodiscard]] constexpr int Dot(int2 lhs, int2 rhs);
[[nodiscard]] constexpr int2 Min(int2 a, int2 b);
[[nodiscard]] constexpr int2 Max(int2 a, int2 b);
[[nodiscard]] constexpr int2 Clamp(int2 v, int2 minV, int2 maxV);
[[nodiscard]] constexpr int2 Abs(int2 v);

// Conversion
[[nodiscard]] constexpr float2 ToFloat2(int2 v);
[[nodiscard]] constexpr int2 ToInt2(float2 v);

} // namespace duct::math
```

**Test for int2:**
```cpp
int2 a{1, 2}, b{3, 4};
assert(a + b == int2{4, 6});
assert(b - a == int2{2, 2});
assert(a * 2 == int2{2, 4});
assert(Min(a, b) == int2{1, 2});
assert(Max(a, b) == int2{3, 4});
assert(ToFloat2(a).x == 1.0F);
```

Commit per type:
```bash
git add engine/core/math/int2.h tests/unit/test_int2.cpp
git commit -m "feat(math): add int2 type with integer vector operations"
```

Repeat for int3 and int4.

---

#### Task 2.2: 实现 double2/double3/double4

**Files:**
- Create: `engine/core/math/double2.h`, `engine/core/math/double3.h`, `engine/core/math/double4.h`
- Modify: `engine/core/math/math.h`
- Create: `tests/unit/test_double2.cpp`, `test_double3.cpp`, `test_double4.cpp`
- Modify: `tests/unit/CMakeLists.txt`

**Design:**
- 完整复制 float 向量的所有操作（Dot, Cross, Length, Normalize, Lerp, Reflect, Refract 等）
- 使用 double 精度常量、更大的 epsilon (`kEpsilonD = 1e-12`)
- `ToFloat` / `ToDouble` 显式转换
- 大世界坐标专用 — 不需要 SIMD 加速

Commit per type.

---

### Task 3: Swizzle 操作

**Files:**
- Modify: `engine/core/math/vec2.h`, `vec3.h`, `vec4.h`
- Modify: `tests/unit/test_vec2.cpp`, `test_vec3.cpp`, `test_vec4.cpp`

**Design:**
- 仅在 `float` 向量上提供 swizzle（int/double 不需要）
- 使用 `[[nodiscard]]` constexpr 成员函数，返回新向量
- 不提供 setter swizzle（如 `v.xy() = float2{...}`）— 太复杂且现代引擎趋向于不可变

**Swizzle map:**

| 源类型 | Swizzle 函数 | 返回类型 |
|--------|-------------|---------|
| float2 | `xx()`, `xy()`, `yx()`, `yy()` | float2 |
| float2 | `xxx()`, `xxy()`, `xyx()`, `xyy()`, `yxx()`, `yxy()`, `yyx()`, `yyy()` | float3 |
| float2 | `xxxx()`, `xxxy()`, `xxyx()`, ... (16 total) | float4 |
| float3 | `xx()`, `xy()`, `xz()`, `yx()`, `yy()`, `yz()`, `zx()`, `zy()`, `zz()` | float2 |
| float3 | `xxx()`, `xxy()`, ... (27 total) | float3 |
| float3 | `xxxx()`, ... (81 total) | float4 |
| float4 | `xx()` ... (16 total) | float2 |
| float4 | `xxx()` ... (64 total) | float3 |
| float4 | `xxxx()` ... (256 total) | float4 |

**Implementation strategy — use code generation macros to avoid 400+ manual functions:**

```cpp
// vec2 swizzle — write explicitly (only 4 + 4 + 8 + 16 functions)
// vec3 swizzle — write key patterns, use macro for the rest
// vec4 swizzle — macro-generate
```

For float2, write all swizzles manually (manageable). For float3/float4, use a generation script or carefully structured macros.

**Test example:**
```cpp
float2 v{1.0F, 2.0F};
assert(v.yx() == float2{2.0F, 1.0F});
assert(v.xxy() == float3{1.0F, 1.0F, 2.0F});

float3 v3{1.0F, 2.0F, 3.0F};
assert(v3.xz() == float2{1.0F, 3.0F});
assert(v3.zyx() == float3{3.0F, 2.0F, 1.0F});

float4 v4{1.0F, 2.0F, 3.0F, 4.0F};
assert(v4.wz() == float2{4.0F, 3.0F});
```

**Note:** 使用 Python 脚本 `tools/generate_swizzle.py` 生成重复的 swizzle 函数体，避免手写 400+ 个函数。脚本接受向量维度（2/3/4）和输出维度，输出对应的 C++ 成员函数定义。

---

### Task 4: 矩阵增强

#### Task 4.1: float3x3 完整化

**Files:**
- Modify: `engine/core/math/mat3.h`
- Modify: `tests/unit/test_mat3.cpp`

**Add:**
```cpp
[[nodiscard]] static constexpr float3x3 FromRows(float3 r0, float3 r1, float3 r2);
[[nodiscard]] constexpr float3x3 operator-() const;  // negate
[[nodiscard]] constexpr bool operator==(const float3x3&) const;
[[nodiscard]] constexpr bool operator!=(const float3x3&) const;
```

**Commit:**
```bash
git commit -m "feat(math): add FromRows, negation, comparison to float3x3"
```

#### Task 4.2: float4x4 完整化

**Files:**
- Modify: `engine/core/math/mat4.h`
- Modify: `tests/unit/test_mat4.cpp`

**Add:**
```cpp
[[nodiscard]] static constexpr float4x4 FromColumns(float4 c0, float4 c1, float4 c2, float4 c3);
[[nodiscard]] constexpr bool operator==(const float4x4&) const;
[[nodiscard]] constexpr bool operator!=(const float4x4&) const;
```

**Add Decompose (统一 TRS 分解):**
```cpp
struct TRSDecomposition {
    float3 translation;
    Quat rotation;
    float3 scale;
};

[[nodiscard]] inline TRSDecomposition Decompose() const;
```

**Test Decompose round-trip:**
```cpp
float3 t{10.0F, 20.0F, 30.0F};
Quat r = Quat::FromAxisAngle(float3{0.0F, 1.0F, 0.0F}, kHalfPi);
float3 s{2.0F, 1.0F, 0.5F};
float4x4 m = float4x4::TRS(t, r, s);

auto [dt, dr, ds] = m.Decompose();
assert(AlmostEqual(dt.x, 10.0F)); // ... etc
assert(AlmostEqual(Dot(dr, r), 1.0F, 1e-3F));
```

**Commit:**
```bash
git commit -m "feat(math): add FromColumns, comparison, Decompose to float4x4"
```

---

### Task 5: Dual Quaternion

**Files:**
- Create: `engine/core/math/dual_quat.h`
- Modify: `engine/core/math/math.h`
- Create: `tests/unit/test_dual_quat.cpp`
- Modify: `tests/unit/CMakeLists.txt`

**API sketch:**
```cpp
namespace duct::math {

struct DualQuat {
    Quat real;   // rotation
    Quat dual;   // translation encoded

    [[nodiscard]] static DualQuat Identity();
    [[nodiscard]] static DualQuat FromTRS(float3 translation, Quat rotation, float3 scale);
    [[nodiscard]] static DualQuat FromTRS(float3 translation, Quat rotation); // uniform scale=1
    [[nodiscard]] static DualQuat FromMatrix(const float4x4& m);

    [[nodiscard]] DualQuat Normalized() const;
    [[nodiscard]] DualQuat Conjugate() const;
    [[nodiscard]] float3 TransformPoint(float3 p) const;
    [[nodiscard]] float3 TransformVector(float3 v) const;

    // DLB (Dual Quaternion Linear Blending) — for skeletal animation
    [[nodiscard]] static DualQuat DLB(const DualQuat* dq, const float* weights, int count);

    [[nodiscard]] float4x4 ToMatrix() const;
};

// Operators: *, +, ==, !=

} // namespace duct::math
```

**Key test — DLB sanity:**
```cpp
// Blend identity and 90° rotation → should give ~45°
DualQuat a = DualQuat::Identity();
DualQuat b = DualQuat::FromTRS(float3{0,0,0}, Quat::FromAxisAngle({0,1,0}, kHalfPi));
float weights[] = {0.5F, 0.5F};
DualQuat blended = DualQuat::DLB(&a, weights, 2);
float3 p = blended.TransformPoint(float3{1,0,0});
// Should be approx (0.707, 0, 0.707) — 45° rotation
```

**Step-by-step TDD within this task:**
1. Write `test_dual_quat.cpp` with Identity, FromTRS, TransformPoint tests
2. Run → compile error (no dual_quat.h)
3. Create `engine/core/math/dual_quat.h` with struct definition + Identity
4. Run → link error for missing functions
5. Implement FromTRS, Normalized, TransformPoint, Conjugate
6. Run → tests pass
7. Implement DLB, FromMatrix, ToMatrix
8. Run → all tests pass
9. Commit

---

### Task 6: 几何基元 + 相交测试补齐

#### Task 6.1: 新增几何基元类型

**Files:**
- Create: `engine/core/math/geometry_primitives.h` (OBB, Capsule, Cylinder, Cone, Triangle)
- Modify: `engine/core/math/math.h`
- Create: `tests/unit/test_geometry_primitives.cpp`
- Modify: `tests/unit/CMakeLists.txt`

**API sketch:**
```cpp
// OBB — Oriented Bounding Box
struct OBB {
    float3 center;
    float3 extents;
    float3 axes[3]; // orthonormal basis

    [[nodiscard]] static OBB FromAABB(const AABB& aabb);
    [[nodiscard]] float3 ClosestPoint(float3 p) const;
};

// Capsule
struct Capsule {
    float3 base;
    float3 tip;
    float radius;

    [[nodiscard]] float3 ClosestPoint(float3 p) const;
    [[nodiscard]] float3 ClosestPointOnSegment(float3 p) const;
};

// Cylinder
struct Cylinder {
    float3 bottomCenter;
    float3 topCenter;
    float radius;

    [[nodiscard]] float3 ClosestPoint(float3 p) const;
};

// Cone
struct Cone {
    float3 apex;
    float3 direction;
    float angle;   // half-angle in radians
    float height;

    [[nodiscard]] float3 ClosestPoint(float3 p) const;
};

// Triangle
struct Triangle {
    float3 v0, v1, v2;

    [[nodiscard]] float3 Normal() const;
    [[nodiscard]] float Area() const;
    [[nodiscard]] float3 Barycentric(float3 p) const;
    [[nodiscard]] float3 ClosestPoint(float3 p) const;
};

// Frustum — add ExtractPlanes helper
[[nodiscard]] Frustum ExtractFrustumPlanes(const float4x4& viewProj);
```

**Test examples:**
```cpp
// Triangle basics
Triangle tri{{0,0,0}, {1,0,0}, {0,1,0}};
assert(AlmostEqual(tri.Area(), 0.5F));
float3 n = tri.Normal();
assert(AlmostEqual(n.z, 1.0F)); // right-hand rule, upward normal

// Capsule closest point
Capsule cap{{0,0,0}, {0,2,0}, 0.5F};
float3 cp = cap.ClosestPoint(float3{2, 1, 0});
assert(AlmostEqual(Length(cp - float3{0.5F, 1, 0}), 0, 1e-4F));

// ExtractFrustumPlanes
float4x4 vp = float4x4::LookAt({0,0,5}, {0,0,0}, {0,1,0}) *
              float4x4::Perspective(kHalfPi, 1.0F, 0.1F, 100.0F);
Frustum f = ExtractFrustumPlanes(vp);
// Near plane should be at z=4.9, far at z=-95
```

---

#### Task 6.2: 新增相交测试

**Files:**
- Create: `engine/core/math/intersection_tests.h`
- Modify: `engine/core/math/math.h`
- Modify: `tests/unit/test_geometry.cpp` (or add new tests)

**New intersection functions:**
```cpp
// Ray vs Triangle — Möller-Trumbore
[[nodiscard]] bool IntersectRayTriangle(
    const Ray& ray, const Triangle& tri, float& t, float& u, float& v);

// Ray vs Capsule
[[nodiscard]] bool IntersectRayCapsule(const Ray& ray, const Capsule& capsule, float& t);

// Ray vs Cylinder
[[nodiscard]] bool IntersectRayCylinder(const Ray& ray, const Cylinder& cyl, float& t);

// Ray vs Cone
[[nodiscard]] bool IntersectRayCone(const Ray& ray, const Cone& cone, float& t);

// Sphere vs AABB
[[nodiscard]] bool IntersectSphereAABB(const Sphere& sphere, const AABB& aabb);

// Sphere vs OBB
[[nodiscard]] bool IntersectSphereOBB(const Sphere& sphere, const OBB& obb);

// Swept AABB (CCD)
[[nodiscard]] bool IntersectSweptAABB(
    const AABB& a, const float3& velocityA,
    const AABB& b, const float3& velocityB,
    float& tFirst, float& tLast);
```

---

### Task 7: SIMD 加速实现

**Files:**
- Create: `engine/core/math/simd_math.h` — SIMD-accelerated math operations
- Modify: `engine/core/math/mat4.h` (or keep SIMD as opt-in via simd_math.h)
- Modify: `tests/unit/test_mat4.cpp` (add SIMD comparison tests)
- Create: `tests/unit/test_simd_math.cpp`
- Modify: `tests/unit/CMakeLists.txt`

**Design:**
- 保留现有 scalar 实现确保跨平台兼容
- 新增 `simd_math.h` 提供显式 SIMD 函数（通过 namespace `duct::math::simd` 或直接替换 `operator*`）
- 运行时 dispatch：`DetectBackend()` 选择函数指针表
- Phase 0 仅实现 **SSE4.1** (x64) — AVX2 和 NEON 留 Phase 1+

**SIMD operations to accelerate:**

| 操作 | SSE4.1 实现 | 性能提升 |
|------|-----------|---------|
| `mat4 * mat4` | 4x `_mm_load_ps` + `_mm_dp_ps` | ~3x |
| `mat4 * vec4` | `_mm_load_ps` + `_mm_dp_ps` | ~2x |
| `mat4 Transpose` | `_MM_TRANSPOSE4_PS` | ~2x |
| `Dot(float4, float4)` | `_mm_dp_ps` | ~2x |
| `Dot(float3, float3)` | `_mm_dp_ps` (pad to float4) | ~1.5x |
| `Normalize(float3)` | `_mm_dp_ps` + `_mm_sqrt_ss` + `_mm_div_ps` | ~1.5x |
| `Cross(float3, float3)` | `_mm_sub_ps` + `_mm_mul_ps` + shuffle | ~1.5x |

**Implementation approach — use a function pointer dispatch table:**

```cpp
namespace duct::math::simd {

// Function pointer types
using Mat4MulFunc = float4x4(*)(const float4x4&, const float4x4&);
using Mat4Vec4MulFunc = float4(*)(const float4x4&, float4);

// Dispatch table — initialized once at startup
extern Mat4MulFunc g_Mat4Multiply;
extern Mat4Vec4MulFunc g_Mat4Vec4Multiply;

// Accelerated entry points (use these instead of direct operator calls)
[[nodiscard]] inline float4x4 Multiply(const float4x4& lhs, const float4x4& rhs) {
    return g_Mat4Multiply(lhs, rhs);
}

void InitSIMD(); // Called once: DetectBackend(), set function pointers

} // namespace duct::math::simd
```

**SSE4.1 mat4 multiply implementation:**
```cpp
// In simd_math.cpp (or header with intrinsics)
#if defined(__SSE4_1__) || defined(_MSC_VER)
[[nodiscard]] inline float4x4 Mat4MulSSE41(const float4x4& lhs, const float4x4& rhs) {
    float4x4 result;
    __m128 row0 = _mm_load_ps(&rhs.m[0][0]); // but rhs is column-major...
    // ... proper SSE mat4 multiply implementation
    return result;
}
#endif
```

**Verification test:**
```cpp
// Test SIMD multiply matches scalar multiply
float4x4 a = /* random matrix */;
float4x4 b = /* random matrix */;
float4x4 scalarResult = a * b;   // original scalar
float4x4 simdResult = simd::Multiply(a, b);
for (int col = 0; col < 4; ++col)
    for (int row = 0; row < 4; ++row)
        assert(AlmostEqual(scalarResult.m[col][row], simdResult.m[col][row]));
```

---

### Task 8: 随机数生成 (RNG)

**Files:**
- Create: `engine/core/math/random.h`
- Create: `engine/core/math/random.cpp` (if needed — PCG can be header-only)
- Modify: `engine/core/math/math.h`
- Create: `tests/unit/test_random.cpp`
- Modify: `tests/unit/CMakeLists.txt`

**API sketch:**
```cpp
namespace duct::math {

// PCG32 — default engine RNG
class PCG32 {
public:
    using result_type = uint32_t;

    explicit PCG32(uint64_t seed = 0x853C49E6748FEA9BULL);

    uint32_t operator()();               // uniform [0, 2^32-1]
    float Float();                         // uniform [0, 1)
    float Float(float min, float max);     // uniform [min, max)

    void Seed(uint64_t seed);
    void Advance(uint64_t delta);

    static constexpr uint32_t min() { return 0; }
    static constexpr uint32_t max() { return 0xFFFFFFFF; }

private:
    uint64_t state_;
    uint64_t inc_;
};

// Distribution functions (work with any RNG, not just PCG32)
template<typename RNG>
float UniformFloat(RNG& rng, float min, float max);

template<typename RNG>
float3 UniformInSphere(RNG& rng);          // random direction (normalized)

template<typename RNG>
float3 UniformOnSphere(RNG& rng);          // random point ON unit sphere surface

template<typename RNG>
float3 UniformInHemisphere(RNG& rng, float3 normal);  // cosine-weighted hemisphere

template<typename RNG>
float2 UniformInDisk(RNG& rng);            // concentric disk sampling

// Xoshiro256+ — for procedural generation (long period)
class Xoshiro256Plus {
public:
    using result_type = uint64_t;

    explicit Xoshiro256Plus(uint64_t seed = 0);
    uint64_t operator()();
    double Double();  // uniform [0, 1)

    void Jump();  // 2^128 steps — for parallel independent streams

private:
    uint64_t state_[4];
};

} // namespace duct::math
```

**Test coverage:**
```cpp
// PCG32 determinism
PCG32 rng1(42);
PCG32 rng2(42);
assert(rng1() == rng2());
assert(rng1.Float() == rng2.Float());

// Uniform distribution mean check (statistical)
PCG32 rng(12345);
float sum = 0;
for (int i = 0; i < 100000; ++i) sum += rng.Float();
float mean = sum / 100000.0f;
assert(mean > 0.49f && mean < 0.51f); // should be ~0.5

// Hemisphere all normals point "up"
float3 n{0,1,0};
int valid = 0;
for (int i = 0; i < 1000; ++i) {
    float3 dir = UniformInHemisphere(rng, n);
    if (Dot(dir, n) >= 0) valid++;
}
assert(valid == 1000);

// Xoshiro256+ jump produces independent streams
Xoshiro256Plus rng_jump(42);
auto v1 = rng_jump();
rng_jump.Jump();
auto v2 = rng_jump();
assert(v1 != v2);
```

---

### Task 9: 噪声函数

**Files:**
- Create: `engine/core/math/noise.h`
- Modify: `engine/core/math/math.h`
- Create: `tests/unit/test_noise.cpp`
- Modify: `tests/unit/CMakeLists.txt`

**API sketch:**
```cpp
namespace duct::math {

// Perlin noise
[[nodiscard]] float PerlinNoise2D(float x, float y, uint32_t seed = 0);
[[nodiscard]] float PerlinNoise3D(float x, float y, float z, uint32_t seed = 0);

// Simplex noise (less directional artifacts)
[[nodiscard]] float SimplexNoise2D(float x, float y, uint32_t seed = 0);
[[nodiscard]] float SimplexNoise3D(float x, float y, float z, uint32_t seed = 0);

// Worley (Cellular) noise
[[nodiscard]] float WorleyNoise2D(float x, float y, uint32_t seed = 0);
[[nodiscard]] float2 WorleyNoise2DDistance(float x, float y, uint32_t seed = 0);
// returns (F1, F2) — distance to nearest and second-nearest cell

// Fractal Brownian Motion
[[nodiscard]] float FBM2D(float x, float y, int octaves = 6,
    float lacunarity = 2.0F, float gain = 0.5F, uint32_t seed = 0);
[[nodiscard]] float FBM3D(float x, float y, float z, int octaves = 6,
    float lacunarity = 2.0F, float gain = 0.5F, uint32_t seed = 0);

} // namespace duct::math
```

**Test strategy:**
```cpp
// Range check
float v = PerlinNoise2D(0.5f, 0.5f);
assert(v >= -1.0f && v <= 1.0f);

// Determinism
float a = PerlinNoise2D(1.0f, 2.0f, 42);
float b = PerlinNoise2D(1.0f, 2.0f, 42);
assert(a == b);

// Integer lattice → noise == 0
float zero = PerlinNoise2D(0.0f, 0.0f);
assert(AlmostEqual(zero, 0.0f));

// FBM: more octaves → more detail (different values)
float fbm2 = FBM2D(0.5f, 0.5f, 2);
float fbm6 = FBM2D(0.5f, 0.5f, 6);
assert(fbm2 != fbm6);  // different if octaves contribute

// FBM range
assert(fbm6 >= -1.0f && fbm6 <= 1.0f);
```

**Implementation notes:**
- Perlin: 使用预计算排列表 (permutation table from Ken Perlin's reference)
- Simplex: 使用 OpenSimplex 简化变体（无需专利授权）
- Worley: 泊松盘特征点 + 距离计算
- FBM: 叠加循环 + 振幅衰减
- 所有噪声函数为 `inline`（header-only, 无状态）

---

### Task 10: 曲线与样条

**Files:**
- Create: `engine/core/math/curves.h`
- Modify: `engine/core/math/math.h`
- Create: `tests/unit/test_curves.cpp`
- Modify: `tests/unit/CMakeLists.txt`

**API sketch:**
```cpp
namespace duct::math {

// Catmull-Rom spline
// t: parameter [0,1] between p1 and p2
// alpha: tension (0.5 = centripetal, 0 = uniform, 1 = chordal)
[[nodiscard]] float CatmullRom(float p0, float p1, float p2, float p3, float t, float alpha = 0.5F);
[[nodiscard]] float3 CatmullRom(float3 p0, float3 p1, float3 p2, float3 p3, float t, float alpha = 0.5F);

// Cubic Bezier
[[nodiscard]] float CubicBezier(float p0, float p1, float p2, float p3, float t);
[[nodiscard]] float3 CubicBezier(float3 p0, float3 p1, float3 p2, float3 p3, float t);
[[nodiscard]] float CubicBezierDerivative(float p0, float p1, float p2, float p3, float t);

// Hermite spline
[[nodiscard]] float Hermite(float p0, float m0, float p1, float m1, float t);
[[nodiscard]] float3 Hermite(float3 p0, float3 m0, float3 p1, float3 m1, float t);

} // namespace duct::math
```

**Test examples:**
```cpp
// Catmull-Rom: at t=0 result is p1, at t=1 result is p2
assert(AlmostEqual(CatmullRom(0, 1, 2, 3, 0.0f), 1.0f));
assert(AlmostEqual(CatmullRom(0, 1, 2, 3, 1.0f), 2.0f));

// Cubic Bezier: at t=0 result is p0, at t=1 result is p3
assert(AlmostEqual(CubicBezier(0, 1, 2, 3, 0.0f), 0.0f));
assert(AlmostEqual(CubicBezier(0, 1, 2, 3, 1.0f), 3.0f));

// Hermite interpolation
// p0=0, m0=1 (slope up), p1=1, m1=0 (flat at end)
float v = Hermite(0.0f, 1.0f, 1.0f, 0.0f, 0.5f);
assert(v > 0.0f && v < 1.0f);
```

---

### Task 11: 颜色工具增强

**Files:**
- Modify: `engine/core/math/color.h`
- Modify: `tests/unit/test_color.cpp`

**Add:**
```cpp
// RGB ↔ HSV
[[nodiscard]] Color FromHSV(float h, float s, float v, float a = 1.0F);
[[nodiscard]] void ToHSV(float& h, float& s, float& v) const;

// Luminance (perceptual, ITU-R BT.709 weights)
[[nodiscard]] float Luminance() const;

// Operators
[[nodiscard]] constexpr Color operator+(Color lhs, Color rhs) const;
[[nodiscard]] constexpr Color operator*(Color lhs, float scalar) const;
[[nodiscard]] constexpr Color operator*(float scalar, Color rhs) const;

// Convenience — named static constructors
[[nodiscard]] static constexpr Color Red()   { return {1,0,0,1}; }
[[nodiscard]] static constexpr Color Green() { return {0,1,0,1}; }
[[nodiscard]] static constexpr Color Blue()  { return {0,0,1,1}; }
[[nodiscard]] static constexpr Color Black() { return {0,0,0,1}; }
[[nodiscard]] static constexpr Color White() { return {1,1,1,1}; }
[[nodiscard]] static constexpr Color Transparent() { return {0,0,0,0}; }

// HDR tone mapping curves
[[nodiscard]] static float ToneMapReinhard(float hdrValue);
[[nodiscard]] static float ToneMapACES(float hdrValue);
[[nodiscard]] static Color ToneMapReinhard(Color hdrColor);
[[nodiscard]] static Color ToneMapACES(Color hdrColor);
```

**Test examples:**
```cpp
// HSV round-trip
Color original{0.5f, 0.2f, 0.8f, 1.0f};
float h, s, v;
original.ToHSV(h, s, v);
Color reconstructed = Color::FromHSV(h, s, v);
// Reconstruction is approximate due to HSV model
assert(AlmostEqual(reconstructed.r, original.r, 0.01f));
assert(AlmostEqual(reconstructed.g, original.g, 0.01f));
assert(AlmostEqual(reconstructed.b, original.b, 0.01f));

// Black/White HSV
Color black{0,0,0,1};
black.ToHSV(h, s, v);
assert(s == 0.0f); // saturation is 0
assert(v == 0.0f); // value is 0

// Luminance: green > red > blue (perceptual)
float lumRed   = Color::Red().Luminance();
float lumGreen = Color::Green().Luminance();
float lumBlue  = Color::Blue().Luminance();
assert(lumGreen > lumRed);
assert(lumRed > lumBlue);

// Tone map range
float mapped = Color::ToneMapACES(10.0f); // HDR sun
assert(mapped > 0.0f && mapped <= 1.0f);
```

---

### Task 12: math_utils 增强

**Files:**
- Modify: `engine/core/math/math_utils.h`
- Modify: `tests/unit/test_math_utils.cpp`

**Add:**
```cpp
// Remap value from [inMin, inMax] to [outMin, outMax]
template<typename T>
[[nodiscard]] constexpr T Remap(T value, T inMin, T inMax, T outMin, T outMax);

// InverseLerp — find t such that Lerp(a, b, t) = value
[[nodiscard]] constexpr float InverseLerp(float a, float b, float value);

// Fract — fractional part (value - floor(value))
[[nodiscard]] constexpr float Fract(float value);

// Wrap — wrap value into [0, max] (like modulo but for floats)
[[nodiscard]] constexpr float Wrap(float value, float max);

// MoveTowards — move current toward target by maxDelta
[[nodiscard]] constexpr float MoveTowards(float current, float target, float maxDelta);

// PingPong — oscillate value between 0 and length
[[nodiscard]] constexpr float PingPong(float t, float length);
```

**Test examples:**
```cpp
assert(Remap(0.5f, 0, 1, 0, 100) == 50.0f);
assert(InverseLerp(10, 20, 15) == 0.5f);
assert(Fract(3.14f) == Approx(0.14f));
assert(Wrap(5.5f, 2.0f) == Approx(1.5f));
assert(AlmostEqual(MoveTowards(0, 10, 3), 3.0f));
assert(AlmostEqual(MoveTowards(0, 10, 20), 10.0f)); // capped
assert(AlmostEqual(PingPong(0.0f, 5.0f), 0.0f));
assert(AlmostEqual(PingPong(5.0f, 5.0f), 5.0f));
assert(AlmostEqual(PingPong(7.5f, 5.0f), 2.5f)); // bounce back
```

---

### Task 13: 数学常量扩展

**Files:**
- Modify: `engine/core/math/constants.h`

**Add:**
```cpp
constexpr float kSqrt2 = 1.41421356237309504880F;
constexpr float kSqrt3 = 1.73205080756887729353F;
constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

// Large-world epsilon (for double precision)
constexpr double kEpsilonD = 1.0e-12;
```

---

## 依赖关系图

```
Task 1 (comparison/unary ops) ────┬──→ Task 2 (int/double vectors)
                                  │
                                  ├──→ Task 3 (swizzle, needs vec float ops)
                                  │
                                  ├──→ Task 4 (matrix enhancements)
                                  │
                                  ├──→ Task 5 (DualQuat, needs quat+mat4)
                                  │
                                  ├──→ Task 6 (geometry primitives + intersections)
                                  │
                                  ├──→ Task 7 (SIMD, needs mat4 ops finalized)
                                  │
                                  ├──→ Task 11 (color, needs math_utils)
                                  │
                                  └──→ Task 13 (constants)

Task 8 (RNG)     ──── independent (standalone, no deps beyond basic types)
Task 9 (Noise)   ──── needs Task 8 (RNG) + Task 1
Task 10 (Curves) ──── independent (scalar math only)
Task 12 (utils)  ──── independent
```

**建议执行顺序**: Task 1 → Task 13 → Task 12 → Task 2 → Task 4 → Task 3 → Task 5 → Task 11 → Task 6 → Task 7 → Task 8 → Task 9 → Task 10

---

## 验证命令（每次 Task 完成后）

```bash
# Build everything
cmake --build --preset debug-vcpkg

# Run all tests
ctest --preset debug --output-on-failure

# Run specific test suite
./build/debug/tests/unit/duct_test_vec2
./build/debug/tests/unit/duct_test_dual_quat
# ... etc
```

---

## 风险评估

| 风险 | 缓解 |
|------|------|
| Swizzle 代码膨胀 (400+ 函数) | 使用 Python 代码生成脚本 `tools/generate_swizzle.py`，不手写 |
| SIMD 跨平台兼容 | SSE4.1 仅 x64 启用，Runtime dispatch fallback 到 Scalar |
| 浮点精度测试不稳定 | 使用 `AlmostEqual` with relative epsilon；噪声/随机测试用统计断言而非精确值 |
| Dual Quat 数学正确性 | 参考 Jolt Physics 的 DualQuat 实现作为基准 |
| 噪声算法专利问题 | Simplex 使用 OpenSimplex 变体；Perlin 参考实现已过专利期 |

---

## 变更追踪

| 日期 | 变更 |
|------|------|
| 2026-04-26 | 初始创建 — 全面审计现有 math 库并制定增强计划 |
