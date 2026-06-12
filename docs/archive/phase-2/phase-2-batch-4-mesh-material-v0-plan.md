# Phase 2 Batch 4 — Mesh/Material Resource v0 + MeshRenderer Component 实施计划

> 文档性质：可分发给次级模型执行的任务计划。
> 创建日期：2026-05-03
> 当前基线：Phase 2 Batch 3 完成后（Resource v0 落地，`duct_resource` 构建/测试通过，RawData 资源类型已验证完整的 handle/registry/lifecycle 管线）。
> 核心目标：定义 MeshResource、MaterialResource 两个具体资源类型和 MeshRenderer ECS component，建立 Scene Renderer v0 的稳定输入契约。Resource 类型仅支持程序化构造，不做文件加载。MeshRenderer 落于 Scene L5，Scene 因此新增 `duct_resource` 依赖。
> 约束来源：`docs/engineering/agent-coding-guidelines.md`、`docs/engineering/project-coding-overrides.md`、`docs/architecture/00-overview.md`、`docs/architecture/02-systems/06-resource.md`、`docs/architecture/01-core/04-ecs.md`。
> 前置决策（与上级模型已确认，本计划不重新讨论）：
> - 顶点布局：单一 `StaticPbr`（48 bytes），`MeshVertexFormat` enum 只放一个值作为可扩展锚点，不做多格式 dispatch。
> - 加载策略：`LoadFromBytes()` 返回 `InvalidData`，v0 只支持程序化构造。RawData 已覆盖 registry 文件加载路径，Mesh/Material 不需要重复证明。
> - MeshRenderer 归属：Scene component（`engine/scene/components/mesh_renderer.h`），Scene 明确链接 `duct_resource`。

---

## 1. 范围说明

### 1.1 范围内

- `engine/resource/resource_types/mesh_resource.h/.cpp` — MeshResource 资源类型
- `engine/resource/resource_types/material_resource.h/.cpp` — MaterialResource 资源类型
- `engine/scene/components/mesh_renderer.h` — MeshRenderer ECS component
- `duct_scene` 新增 `duct_resource` CMake 依赖
- Scene include-boundary 规则更新（允许 Scene include `engine/resource/`）
- Scene 单元测试 include-boundary 同步更新
- `docs/architecture/05-infrastructure/module-registry.md` 同步 Scene 依赖变更
- 三个测试可执行文件：mesh resource、material resource、mesh renderer component

### 1.2 范围外

- 任何文件格式导入（glTF/FBX/OBJ 等）
- GPU upload、RHI buffer/texture 创建
- 材质 node graph / material editor
- 纹理引用（MaterialResource v0 无 texture handle）
- 多顶点格式 dispatch（仅 `StaticPbr`）
- `LoadFromBytes` 二进制加载（v0 返回 `ErrorCode::InvalidData` + 明确 message，留待 Asset Import/Cook v0）
- 骨骼/蒙皮数据、LOD / meshlet
- MeshRenderer / ResourceHandle 的场景序列化。当前 SceneSerializer v0 只保存 Transform/Hierarchy/Name/Tag 范围；ResourceHandle GUID 映射尚未实现，MeshRenderer 序列化留到 ResourceHandle serialization/GUID 批次

---

## 2. 设计契约

### 2.1 MeshResource

#### 头文件依赖

`mesh_resource.h` 必须自包含，显式 include：

```cpp
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"
#include "engine/core/math/vec2.h"    // float2
#include "engine/core/math/vec3.h"    // float3
#include "engine/core/math/vec4.h"    // float4
#include "engine/core/math/geometry.h"  // AABB
#include <cstddef>    // std::byte
#include <cstdint>    // uint32_t, uint8_t
#include <span>       // std::span
#include <vector>
```

#### API

```cpp
enum class MeshVertexFormat : std::uint8_t {
    StaticPbr,  // position + normal + texCoord0 + tangent
};

struct StaticMeshVertex {
    math::float3 position;   // 12 bytes
    math::float3 normal;     // 12 bytes
    math::float2 texCoord0;  //  8 bytes
    math::float4 tangent;    // 16 bytes (w = handedness sign, 1.0f or -1.0f)
};
// static_assert(sizeof(StaticMeshVertex) == 48) — 放在 .cpp 或头文件 struct 定义后

class MeshResource : public ResourceBase {
public:
    struct SubMesh {
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t materialSlot = 0;
    };

    /// Default: empty mesh, format = StaticPbr, no vertices/indices.
    MeshResource();

    /// Construct with auto-computed bounds from vertices.
    MeshResource(std::vector<StaticMeshVertex> vertices,
                 std::vector<std::uint32_t> indices,
                 std::vector<SubMesh> subMeshes = {});

    /// Construct with explicit bounds. Use this when an intentionally empty/default AABB
    /// must be preserved instead of auto-computed.
    MeshResource(std::vector<StaticMeshVertex> vertices,
                 std::vector<std::uint32_t> indices,
                 math::AABB boundingBox,
                 std::vector<SubMesh> subMeshes = {});

    [[nodiscard]] auto GetFormat() const noexcept -> MeshVertexFormat;
    [[nodiscard]] static constexpr auto GetVertexStride() noexcept -> std::uint32_t;
    [[nodiscard]] auto GetVertices() const noexcept -> std::span<const StaticMeshVertex>;
    [[nodiscard]] auto GetIndices() const noexcept -> std::span<const std::uint32_t>;
    [[nodiscard]] auto GetBoundingBox() const noexcept -> const math::AABB&;
    [[nodiscard]] auto GetVertexCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetIndexCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetSubMeshes() const noexcept -> std::span<const SubMesh>;
    [[nodiscard]] auto HasIndices() const noexcept -> bool;

private:
    MeshVertexFormat format_ = MeshVertexFormat::StaticPbr;
    std::vector<StaticMeshVertex> vertices_;
    std::vector<std::uint32_t> indices_;
    math::AABB boundingBox_;
    std::vector<SubMesh> subMeshes_;
};
```

#### 关键设计点

- **AABB 自动计算**：不使用 `{0,0,0}` 作为 sentinel。无 AABB 参数的构造函数从 vertices 遍历计算包围盒；带 `math::AABB` 参数的构造函数始终保留调用方传入值。这样避免“原点单点 mesh / 空 AABB”与“未提供 bounds”混淆。
- **Vertex stride**：`GetVertexStride()` 是 static constexpr，始终返回 `sizeof(StaticMeshVertex)`。Scene Renderer v0 可以直接用这个值创建 GPU vertex buffer，不需要 format dispatch。
- **Index type**：v0 固定 `uint32_t`。`HasIndices()` 表示是否包含索引缓冲（`indices_` 非空）。Render path：有索引用 indexed draw，无索引用 non-indexed draw（vertex count 即为 draw count）。
- **GetVertexCount / GetIndexCount**：返回 `uint32_t`。实现中需 `DUCT_ASSERT(size <= UINT32_MAX)` 防止 64-bit `size_t` 截断。v0 mesh 数据从程序化构造进入，量级可控。
- **`LoadFromBytes`**：返回 `Result<MeshResource>::Err(ErrorCode::InvalidData, "MeshResource binary loading is not supported in v0")`。注：`InvalidData` 在此上下文的语义是"所请求的操作对当前资源类型不可用"（类似功能未实现），不是常规的"数据损坏"。
- **Move 构造**：`MeshResource(MeshResource&&)` 应显式 `= default`。`ResourceBase` 的 move 构造已重置 state/refcount；MeshResource 只需移动 vector/AABB 成员。
- **SubMesh 校验**：构造函数中 `DUCT_ASSERT` 每个 SubMesh 的 range 在 `indices_.size()` 内。计算 `indexOffset + indexCount` 时先提升到 `std::uint64_t` 或 `std::size_t`，避免 `uint32_t` 溢出后误判。v0 是程序化构造路径，越界的 SubMesh 是调用方 bug，不是运行时错误。
- **SubMesh 范围**：v0 的 SubMesh 只描述 indexed draw range。若 `indices_` 为空，`subMeshes_` 也必须为空；非 indexed mesh v0 仅作为单段 draw 处理，避免在缺少 `vertexOffset/vertexCount` 字段时产生歧义。
- **数学依赖**：AABB auto-compute 使用当前 `vec3.h` 已提供的 `math::Min(float3, float3)` 和 `math::Max(float3, float3)`，注意函数名是 PascalCase，不是 `math::min` / `math::max`。

### 2.2 MaterialResource

#### 头文件依赖

`material_resource.h` 必须自包含，显式 include：

```cpp
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"
#include "engine/core/math/vec3.h"    // float3
#include "engine/core/math/vec4.h"    // float4
#include <cstddef>    // std::byte
```

#### API

```cpp
class MaterialResource : public ResourceBase {
public:
    /// Default: white albedo(1,1,1,1), metallic 0, roughness 0.5, normalScale 1, emissive (0,0,0).
    MaterialResource();

    MaterialResource(math::float4 albedoFactor, float metallicFactor,
                     float roughnessFactor, float normalScale = 1.0f,
                     math::float3 emissiveFactor = {0, 0, 0});

    [[nodiscard]] auto GetAlbedoFactor() const noexcept -> const math::float4&;
    [[nodiscard]] auto GetMetallicFactor() const noexcept -> float;
    [[nodiscard]] auto GetRoughnessFactor() const noexcept -> float;
    [[nodiscard]] auto GetNormalScale() const noexcept -> float;
    [[nodiscard]] auto GetEmissiveFactor() const noexcept -> const math::float3&;

private:
    math::float4 albedoFactor_ = {1.0f, 1.0f, 1.0f, 1.0f};
    float metallicFactor_ = 0.0f;
    float roughnessFactor_ = 0.5f;
    float normalScale_ = 1.0f;
    math::float3 emissiveFactor_ = {0.0f, 0.0f, 0.0f};
};
```

#### 关键设计点

- **无 `explicit`**：多参数构造函数不会产生单参数隐式转换风险，保持直接构造即可。
- **默认值含义**：white albedo + metallic 0（非金属）+ roughness 0.5（中等粗糙）+ normalScale 1（法线贴图无缩放）+ emissive (0,0,0)（无自发光）。这是 PBR 的中性默认材质，渲染器中可作为缺省材质直接使用。
- **无纹理引用**：v0 没有 `ResourceHandle<TextureResource>` 或纹理路径。当 GPU Bridge 接入纹理后，材质会新增 texture slots（albedoMap, normalMap, metallicRoughnessMap, emissiveMap），但这是 Phase 3+ 变更，不破坏 v0 的二进制布局或 API 签名。
- **参数校验**：v0 不校验 PBR 物理合理性（metallic/roughness 范围、albedo 亮度等）。值按传入存储。校验属于 Import/Cook 或编辑器职责，未来在资产管线中添加。
- **`LoadFromBytes`**：同 MeshResource，返回 `InvalidData`。

### 2.3 MeshRenderer Component

#### 头文件依赖

`mesh_renderer.h` 必须自包含，显式 include：

```cpp
#include "engine/resource/resource_handle.h"  // ResourceHandle<T>
// MeshResource 和 MaterialResource 只需要前向声明；component 只存 handle，
// 不 include 资源头文件。
```

`mesh_renderer.h` 还必须在 `duct::scene` namespace 前声明资源类型：

```cpp
namespace duct::resource {
class MeshResource;
class MaterialResource;
}
```

#### API

```cpp
// engine/scene/components/mesh_renderer.h
namespace duct::scene {

struct MeshRenderer {
    resource::ResourceHandle<resource::MeshResource> meshHandle;
    resource::ResourceHandle<resource::MaterialResource> materialHandle;
    bool visible = true;
};

} // namespace duct::scene
```

#### 关键设计点

- **纯数据**：ECS component 不含逻辑。`visible` 由 Scene Renderer 读取决定是否提交 draw，component 本身不实现 culling。
- **Handle 为 null 是合法状态**：默认构造的 MeshRenderer 两个 handle 均为 null，表示实体尚未分配 mesh/material。Scene Renderer 遇到 null handle 时跳过该实体，不报错。
- **Include 策略**：只 include `resource_handle.h`，并前向声明 `MeshResource` / `MaterialResource`。`ResourceHandle<T>` 是 phantom-typed 模板，前向声明即可满足存储需求；引入完整资源头文件会使 Scene 的编译依赖中携带 `math::float3`、`<vector>` 等实现细节。
- **不做反射/序列化**：本批次不为 MeshRenderer 添加 `DUCT_REFLECT()`，也不修改 `SceneSerializer`。原因是 `ResourceHandle<T>` 目前没有 GUID/AssetId 序列化契约，提前序列化会制造临时格式债。

---

## 3. 给次级模型的统一执行协议

### 3.1 必读文件

所有任务必读：

- `.github/copilot-instructions.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/architecture/00-overview.md`
- `docs/architecture/01-core/02-core-foundation.md`（AABB、float3/float4 math 部分）
- `docs/architecture/02-systems/06-resource.md`（ResourceHandle、ResourceBase 模式）
- `docs/architecture/05-infrastructure/error-policy.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- 本文档

按任务区域额外阅读：

| 任务区域 | 额外阅读 |
|----------|----------|
| Task 1: MeshResource | `engine/resource/resource_base.h`、`engine/resource/resource_traits.h`、`engine/resource/resource_types/raw_data.h`（参考已有资源类型实现模式） |
| Task 2: MaterialResource | 同上 |
| Task 3: MeshRenderer + Scene 依赖 | `engine/scene/CMakeLists.txt`、`engine/scene/components/transform.h`（参考已有 component 模式）、`engine/resource/resource_handle.h`、`tools/check_include_boundaries.py` |
| Task 4: 测试 | `tests/unit/resource/CMakeLists.txt`（参考现有 test CMake 模式）、`tests/unit/resource/test_raw_data_resource.cpp`（参考已有资源类型测试） |
| Task 5: 文档同步 | `docs/architecture/05-infrastructure/module-registry.md`、`tools/check_include_boundaries.py` |

### 3.2 每个任务的固定输出

次级模型完成每个任务后必须报告：

- 修改文件列表（按目录分组）
- 新增/修改的 public API（类型定义、函数签名、枚举值）
- 是否改变 CMake target / link 关系
- 是否新增第三方依赖（本批次不应有）
- 新增/修改的测试名称和 CTest 标签
- 实际执行的验证命令和完整输出
- 未完成项、阻塞项、后续风险

### 3.3 禁止事项

- 不要让 Resource 依赖 `duct_ecs`、`duct_scene`、`duct_platform`、`duct_rhi`、`duct_gpu_bridge`、`duct_serialization`
- 不要修改与任务无关的文件
- 不要在 `mesh_resource.h` 中 include 材质相关头文件，反之亦然
- 不要给 `MaterialResource` 添加纹理引用（`ResourceHandle<TextureResource>` 或路径）
- 不要给 `MeshResource` 添加多顶点格式 dispatch、GPU buffer 创建
- 不要用 `bool` / `nullptr` / 静默 fallback 表达错误
- 不要使用 C++ 异常、RTTI（`typeid`、`dynamic_cast`）
- 不要做大面积格式化或重排无关代码
- 不要通过注释掉测试、禁用警告来"修复"构建问题
- `duct_resource` 和 `duct_scene` 的 CMake 依赖方向不得反转（Scene → Resource，不可 Resource → Scene）

### 3.4 必须停止并升级的情况

次级模型遇到以下情况不得继续：

- 需要在 `engine/rendering/`、`engine/platform/`、`engine/ecs/`、`engine/application/` 中修改代码
- 需要引入第三方库（如 tinygltf、cgltf、assimp）
- MeshResource 需要定义第二种顶点格式并做 dispatch
- MaterialResource 需要定义纹理引用
- 需要修改 `engine/core/` 现有代码
- 需要修改 `SceneSerializer`、`reflection_registry` 或新增 `ResourceHandle` 序列化
- 测试失败且无法在 30 分钟内定位原因

---

## 4. 代码风格硬约束

### 4.1 资源类型构造模式

同 RawData 模式：资源构造必须使用 `ResourceTypeHash("stable_name")`，宏 `DUCT_RESOURCE_TRAITS` 放在类定义之后（宏已内含 `;`）。构造函数可以在 `.cpp` 中定义；重点是不要在 trait 特化声明前调用 `ResourceTraits<T>::GetTypeHash()`。

```cpp
// ✅ 正确：直接使用 stable name hash
class MeshResource : public ResourceBase {
public:
    MeshResource() : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")) {}
    // ...
};
DUCT_RESOURCE_TRAITS(duct::resource::MeshResource, "duct.resource.MeshResource")

// ❌ 错误：构造使用 ResourceTraits<T>::GetTypeHash() 但 trait 尚未特化
class MeshResource : public ResourceBase {
public:
    MeshResource() : ResourceBase(ResourceTraits<MeshResource>::GetTypeHash()) {} // 编译失败
};
```

### 4.2 Component 纯数据

```cpp
// ✅ 正确：纯数据，无逻辑
struct MeshRenderer {
    resource::ResourceHandle<resource::MeshResource> meshHandle;
    resource::ResourceHandle<resource::MaterialResource> materialHandle;
    bool visible = true;
};

// ❌ 错误：component 中有渲染逻辑
struct MeshRenderer {
    void Draw(RHICommandBuffer& cmd) { ... } // 禁止
};
```

---

## 5. 当前 API 事实

模型执行时必须以下述事实为准：

- `duct::resource::ResourceBase` 位于 `engine/resource/resource_base.h`。构造接受 `std::uint64_t typeHash`。move 构造保留 typeHash，重置 state/refcount。
- `duct::resource::ResourceTraits<T>` 位于 `engine/resource/resource_traits.h`。通过 `DUCT_RESOURCE_TRAITS(Type, Name)` 宏在全局命名空间特化。宏已包含结尾 `;`。
- `duct::resource::ResourceTypeHash(std::string_view) -> std::uint64_t` 位于 `engine/resource/resource_traits.h`。`inline constexpr`，委托给 `duct::core::StableTypeHash`（L1）。
- `duct::resource::ResourceHandle<T>` 位于 `engine/resource/resource_handle.h`。phantom-typed 模板，存储 `{uint32_t index, uint32_t generation}`。仅 `resource_handle.h` 已足够存储 handle，不需要 `T` 的完整定义。
- `math::float2/3/4` 位于 `engine/core/math/vec2.h` / `vec3.h` / `vec4.h`。
- `math::AABB` 位于 `engine/core/math/geometry.h`。
- `math::Min` / `math::Max` 对 `float3` 的逐分量重载位于 `engine/core/math/vec3.h`。
- `duct::Result<T>` / `Result<void>` 位于 `engine/core/error/result.h`。`Err()` 接收 `std::string`（owning），不是 `std::string_view`。
- `DUCT_ASSERT(cond, msg)` 位于 `engine/core/error/assert.h`。仅 Debug/Development 生效。
- 现有 `engine/resource/CMakeLists.txt` 和 `engine/scene/CMakeLists.txt` 的模式——每个 `.h` 和 `.cpp` 都在 `add_library` 和 `source_group` 中显式列出。
- 测试 CMake 模式：`add_executable` → `target_link_libraries` → `duct_set_target_warnings` → `add_test` + `set_tests_properties(... LABELS unit)`。
- `engine/resource/resource_types/` 目录已存在（含 `raw_data.h/.cpp`）。

---

## 6. 依赖变更

```
Scene (L5) 新增依赖: duct_resource (L4)
  之前: duct_ecs, duct_serialization
  之后: duct_ecs, duct_serialization, duct_resource
```

需要同步：
- `engine/scene/CMakeLists.txt` — 添加 `duct_resource`
- `tools/check_include_boundaries.py` — 确认 Scene 规则允许 `engine/resource/`，并新增 `tests/unit/scene/**` 边界规则
- `docs/architecture/05-infrastructure/module-registry.md` — Scene 行更新

---

## 7. 任务拆分

### 任务 1：MeshResource

**文件**：
- 创建 `engine/resource/resource_types/mesh_resource.h`
- 创建 `engine/resource/resource_types/mesh_resource.cpp`
- 修改 `engine/resource/CMakeLists.txt`（添加 `.h` 和 `.cpp`）

**实施**：
1. `mesh_resource.h`：定义 `MeshVertexFormat` enum、`StaticMeshVertex` struct（含 `static_assert(sizeof == 48)` 在 struct 定义后）、`MeshResource` 类 + `SubMesh` 嵌套 struct。构造函数初始化 `ResourceBase` 时直接使用 `ResourceTypeHash("duct.resource.MeshResource")`，不要调用 `ResourceTraits<MeshResource>`。显式 `= default` move 构造。类定义后在全局命名空间调用 `DUCT_RESOURCE_TRAITS`，由宏声明 `LoadFromBytes`。
2. `mesh_resource.cpp`：实现“自动计算 AABB”构造、“显式 AABB”构造、getter、`LoadFromBytes` 返回 `InvalidData`、`DUCT_RESOURCE_TRAITS` 特化的 `LoadFromBytes` 定义。需要 include `engine/core/error/assert.h`；如使用 `std::numeric_limits<std::uint32_t>::max()` 做 count 截断断言，也 include `<limits>`。
3. CMakeLists.txt：添加 `resource_types/mesh_resource.h` 和 `resource_types/mesh_resource.cpp` 到 source list 和 `source_group`。

**AABB auto-compute 实现**：
```cpp
auto ComputeAABB(std::span<const StaticMeshVertex> vertices) -> math::AABB {
    if (vertices.empty()) {
        return {};
    }

    math::AABB bounds{vertices[0].position, vertices[0].position};
    for (std::size_t i = 1; i < vertices.size(); ++i) {
        bounds.min = math::Min(bounds.min, vertices[i].position);
        bounds.max = math::Max(bounds.max, vertices[i].position);
    }
    return bounds;
}
```

注意：`math::Min` / `math::Max` 对 `float3` 是逐分量操作，来自 `vec3.h`。

**构造调用约束**：
- 自动 bounds：`MeshResource(vertices, indices)` 或 `MeshResource(vertices, indices, subMeshes)`
- 显式 bounds：`MeshResource(vertices, indices, bounds)` 或 `MeshResource(vertices, indices, bounds, subMeshes)`
- 不要写 `MeshResource(vertices, indices, {})`。空 braced-init 可能在 `std::vector<SubMesh>` 和 `math::AABB` overload 之间产生歧义，测试和示例必须使用具名变量或显式类型。

**验证**：
```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_resource
```

---

### 任务 2：MaterialResource

**文件**：
- 创建 `engine/resource/resource_types/material_resource.h`
- 创建 `engine/resource/resource_types/material_resource.cpp`
- 修改 `engine/resource/CMakeLists.txt`（添加 `.h` 和 `.cpp`）

**实施**：
1. `material_resource.h`：MaterialResource 类，无 `explicit` 多参数构造，构造函数初始化 `ResourceBase` 时直接使用 `ResourceTypeHash("duct.resource.MaterialResource")`，getter。类定义后在全局命名空间调用 `DUCT_RESOURCE_TRAITS`。
2. `material_resource.cpp`：实现构造、getter、`LoadFromBytes` 返回 `InvalidData`、`DUCT_RESOURCE_TRAITS` 特化的 `LoadFromBytes` 定义。
3. CMakeLists.txt：同上模式。

**验证**：同上

---

### 任务 3：MeshRenderer Component + Scene 依赖更新

**文件**：
- 创建 `engine/scene/components/mesh_renderer.h`
- 修改 `engine/scene/CMakeLists.txt`
- 修改 `tools/check_include_boundaries.py`

**实施**：
1. `mesh_renderer.h`：纯数据 struct，namespace `duct::scene`，两个 `ResourceHandle` + `visible`。只 include `engine/resource/resource_handle.h`。
2. Scene CMakeLists.txt：
   - `target_link_libraries(duct_scene PUBLIC duct_ecs duct_serialization duct_resource)`
   - source list / `source_group` 添加 `components/mesh_renderer.h`
3. Include boundary（`tools/check_include_boundaries.py`）：
   - Scene 规则：确认 forbidden patterns 中没有 `r'"engine/resource/'`。若存在则移除；当前 Batch 3 后的规则通常已经不禁止 Scene include Resource。
   - Scene 单元测试规则：当前 `RULES` 中没有 `tests/unit/scene/**` 的独立规则。**新增一条** Scene 单元测试规则，forbidden patterns 与 Scene 源码规则一致（不含 `engine/resource/` 限制）。格式参照已有的 `tests/unit/resource/**` 规则。

**验证**：
```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_scene
```

---

### 任务 4：测试

**文件**：
- 创建 `tests/unit/resource/test_mesh_resource.cpp`
- 创建 `tests/unit/resource/test_material_resource.cpp`
- 修改 `tests/unit/resource/CMakeLists.txt`（添加两个 test executable）
- 创建 `tests/unit/scene/test_mesh_renderer_component.cpp`
- 修改 `tests/unit/scene/CMakeLists.txt`（添加 test executable）

#### 4.1 MeshResource 测试 (`duct_test_mesh_resource`)

- **Default 构造**：空 vertices、空 indices、format == StaticPbr、HasIndices() == false、GetVertexCount() == 0、GetIndexCount() == 0、GetVertexStride() == 48
- **构造含顶点无索引**：vertices = [{pos(0,0,0), norm(0,1,0), uv(0,0), tan(1,0,0,1)}, {pos(1,0,0), ...}]。验证 GetVertexCount() == 2、HasIndices() == false、GetIndices() 为空 span
- **构造含顶点和索引**：同上 + indices = {0,1,2}。验证 HasIndices() == true、GetIndexCount() == 3
- **AABB 自动计算**：两个顶点 pos(-1,0,0) 和 pos(1,2,3)。使用无 AABB 参数构造函数 → boundingBox.min == (-1,0,0)，max == (1,2,3)
- **AABB 显式提供**：使用显式 AABB 构造函数，传入 AABB(min=(-2,-2,-2), max=(2,2,2))，验证 GetBoundingBox() 返回传入值而非自动计算
- **SubMesh**：构造含 2 个 SubMesh，验证 GetSubMeshes() span size == 2，offset/count 匹配。另加一条 debug/development 断言测试不强制要求；但实现必须 assert `indices_` 为空时 `subMeshes_` 为空
- **Move 构造**：创建含 2 个顶点的 MeshResource，move 到新对象。新对象 GetVertexCount() == 2、顶点数据内容匹配原始值（position/normal/uv/tangent）、HasIndices() 按原始值、state == NotLoaded、refCount == 0
- **ResourceTraits**：`GetTypeHash()` 非零、与 `ResourceTypeHash("duct.resource.MeshResource")` 一致、`GetTypeName() == "duct.resource.MeshResource"`
- **LoadFromBytes 返回错误**：调用 `ResourceTraits<MeshResource>::LoadFromBytes(...)` → `IsErr()` 且 `GetError() == InvalidData`

#### 4.2 MaterialResource 测试 (`duct_test_material_resource`)

- **Default 构造**：albedo(1,1,1,1)、metallic 0、roughness 0.5、normalScale 1、emissive(0,0,0)
- **参数构造**：传入自定义值 albedo(0.5,0.5,0.5,1)、metallic 0.8、roughness 0.3、normalScale 2、emissive(1,0,0)。所有 getter 返回匹配
- **Move 构造**：创建参数化 MaterialResource，move 到新对象。数据保留（getter 返回一致），state == NotLoaded, refcount == 0
- **ResourceTraits**：typeHash/typeName 正确
- **LoadFromBytes 返回错误**：同 MeshResource

#### 4.3 MeshRenderer 测试 (`duct_test_mesh_renderer_component`)

注意：此测试链接 `duct_scene`（Scene 已链接 `duct_resource`，通过传递依赖获得 Resource headers）。

- **Default 构造**：meshHandle.IsNull()、materialHandle.IsNull()、visible == true
- **赋值 handle**：构造两个有效 ResourceHandle，赋值后 getter 返回一致
- **Handle 类型安全**（编译期）：无法将 `ResourceHandle<MeshResource>` 赋给 `ResourceHandle<MaterialResource>` 或反之。此测试只需一个带 `static_assert` 或仅编译不运行的模板函数
- **Visible flag**：默认 true，修改为 false 后 getter 返回 false
- **不含反射**：测试不调用 `DUCT_REFLECT` / `SceneSerializer`；本批次只验证 component 数据形态和 handle 类型安全

---

### 任务 5：文档同步

**文件**：
- 修改 `docs/architecture/05-infrastructure/module-registry.md`

**实施**：
1. Resource 模块清单表的 Resource 行说明中补充：v0 后续新增 `MeshResource`、`MaterialResource` 作为 `duct_resource` 内部资源类型（非独立 target、不要新增模块行）
2. Scene 行更新：直接依赖从 `duct_ecs, duct_serialization` 更新为 `duct_ecs, duct_serialization, duct_resource`
3. Scene 传递依赖表更新
4. 初始化顺序表如列出 Scene/Resource 关系，也同步确认 Resource 早于 Scene
5. 变更记录添加本批次条目

---

### 任务 6：最终验证

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

---

---

## 8. 测试 CMake 模式

同 Resource v0 测试模式：

```cmake
# tests/unit/resource/CMakeLists.txt 新增：
add_executable(duct_test_mesh_resource
    test_mesh_resource.cpp
)
target_link_libraries(duct_test_mesh_resource PRIVATE duct_resource)
duct_set_target_warnings(duct_test_mesh_resource)
add_test(NAME duct_test_mesh_resource COMMAND duct_test_mesh_resource)
set_tests_properties(duct_test_mesh_resource PROPERTIES LABELS unit)

add_executable(duct_test_material_resource
    test_material_resource.cpp
)
target_link_libraries(duct_test_material_resource PRIVATE duct_resource)
duct_set_target_warnings(duct_test_material_resource)
add_test(NAME duct_test_material_resource COMMAND duct_test_material_resource)
set_tests_properties(duct_test_material_resource PROPERTIES LABELS unit)
```

```cmake
# tests/unit/scene/CMakeLists.txt 新增：
add_executable(duct_test_mesh_renderer_component
    test_mesh_renderer_component.cpp
)
target_link_libraries(duct_test_mesh_renderer_component PRIVATE duct_scene)
duct_set_target_warnings(duct_test_mesh_renderer_component)
add_test(NAME duct_test_mesh_renderer_component COMMAND duct_test_mesh_renderer_component)
set_tests_properties(duct_test_mesh_renderer_component PROPERTIES LABELS unit)
```

MeshRenderer 测试链接 `duct_scene` 即可——`duct_scene` PUBLIC 链接 `duct_resource`，Resource headers 通过传递依赖可见。

---

## 9. 里程碑检查清单

- [ ] `duct_resource` target 构建通过（含 MeshResource + MaterialResource 新文件）
- [ ] `duct_scene` target 构建通过（含 MeshRenderer component + `duct_resource` 新依赖）
- [ ] `StaticMeshVertex` sizeof == 48
- [ ] MeshResource 构造、getter、AABB auto-compute、SubMesh 存取正确
- [ ] MeshResource move 构造保留数据、重置 metadata
- [ ] MaterialResource 默认值 + 参数构造正确
- [ ] MaterialResource move 构造保留数据、重置 metadata
- [ ] MeshRenderer default 构造（handle 为 null、visible == true）
- [ ] MeshRenderer handle 赋值和 phantom-type 类型安全
- [ ] MeshRenderer 未接入 SceneSerializer / reflection（本批次明确不做）
- [ ] `ResourceTraits<MeshResource>` typeHash/typeName 正确
- [ ] `ResourceTraits<MaterialResource>` typeHash/typeName 正确
- [ ] `LoadFromBytes` 两者均返回 `InvalidData`
- [ ] 现有 core/serialization/ECS/scene/resource 测试仍通过
- [ ] 完整 CTest 基线通过
- [ ] Include-boundary checker 通过
- [ ] `duct_scene` 新增 `duct_resource` 依赖在 module-registry.md 已同步
- [x] `duct_resource` target 构建通过（含 MeshResource + MaterialResource 新文件）
- [x] `duct_scene` target 构建通过（含 MeshRenderer component + `duct_resource` 新依赖）
- [x] `StaticMeshVertex` sizeof == 48
- [x] MeshResource 构造、getter、AABB auto-compute、SubMesh 存取正确
- [x] MeshResource move 构造保留数据、重置 metadata
- [x] MaterialResource 默认值 + 参数构造正确
- [x] MaterialResource move 构造保留数据、重置 metadata
- [x] MeshRenderer default 构造（handle 为 null、visible == true）
- [x] MeshRenderer handle 赋值和 phantom-type 类型安全
- [x] MeshRenderer 未接入 SceneSerializer / reflection（本批次明确不做）
- [x] `ResourceTraits<MeshResource>` typeHash/typeName 正确
- [x] `ResourceTraits<MaterialResource>` typeHash/typeName 正确
- [x] `LoadFromBytes` 两者均返回 `InvalidData`
- [x] 现有 core/serialization/ECS/scene/resource 测试仍通过
- [x] 完整 CTest 基线通过
- [x] Include-boundary checker 通过
- [x] `duct_scene` 新增 `duct_resource` 依赖在 module-registry.md 已同步

---

## 10. 建议 Commit 切片

1. `feat(resource): add MeshResource type`
2. `feat(resource): add MaterialResource type`
3. `feat(scene): add MeshRenderer component, link duct_resource`
4. `test(resource): cover MeshResource and MaterialResource`
5. `test(scene): cover MeshRenderer component`
6. `docs(module): sync Scene resource dependency`

---

## 11. 变更记录

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-05-03 | 初始计划 | Mesh/Material Resource v0 + MeshRenderer component 实施计划 |
| 2026-05-03 | Round 1 review | (1) 补全头文件依赖清单 (2) 修正 AABB auto-compute 逻辑（全负顶点 bug） (3) 移除 MaterialResource `explicit` (4) 添加 GetVertexStride/HasIndices (5) 添加 SubMesh 校验说明 (6) 明确 LoadFromBytes 使用 InvalidData 的语义 |
| 2026-05-03 | Round 2 review | (1) 修正 AABB auto-compute 实现（seed from first vertex） (2) 添加 MaterialResource move 测试 (3) 添加 PBR 参数校验范围外说明 (4) 添加 Scene 单元测试 include-boundary 新规则 (5) math Min/Max 依赖路径提示 |
| 2026-05-03 | Round 3 review | (1) 补全 §3 次级模型执行协议（必读文件、禁止事项、升级条件） (2) 补全 §4 代码风格硬约束 (3) 补全 §5 当前 API 事实 (4) 补全 §8 测试 CMake 模式 (5) 补全 §9 里程碑检查清单 (6) 补全 §10 建议 Commit 切片 |
| 2026-05-03 | Round 4 review | (1) 移除 AABB default sentinel，改为自动/显式 bounds 两个构造路径 (2) 修正 AABB include 为 `geometry.h` (3) 修正 `math::Min/Max` API 名称 (4) 明确 MeshRenderer 需要前向声明资源类型 (5) 修正 module-registry 同步方式，不新增资源类型为独立模块 |
| 2026-05-03 | Round 5 review | (1) 明确 MeshRenderer 不做反射/SceneSerializer 序列化 (2) 补充 SubMesh 仅用于 indexed draw，非 indexed mesh 不带 subMeshes (3) 补充构造 overload 的 `{}` 歧义规避 (4) 补充 mesh_resource.cpp 需要 assert/limits include (5) 移除允许修改 engine/core 的模糊例外 |
| 2026-05-03 | Round 6 review | 澄清资源构造不要求 inline；关键约束是构造时直接使用 `ResourceTypeHash(...)`，并在类定义后用 `DUCT_RESOURCE_TRAITS` 声明 trait API |
