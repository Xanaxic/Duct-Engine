# Phase 2 Batch 5 — Resource Identity + Texture Resource v0 实施计划

> 创建日期：2026-05-03
> 当前基线：Phase 2 Batch 4 完成后（MeshResource、MaterialResource、MeshRenderer 已落地）
> 核心目标：AssetId (128-bit)、ResourceRef<T>、AssetRegistry v0、TextureResource、Material texture slots、MeshRenderer 序列化 roundtrip
> Review 状态：已按“次级模型可执行规格”重审并收紧；实现时以本文约束为准。

## Review 结论

| 轮次 | 重点 | 结论 |
|------|------|------|
| Round 1 | 架构方向 | A+B 合并是合理批次：CPU 侧资源身份 + TextureResource，不碰 Vulkan，收益明确 |
| Round 2 | API/层级边界 | 原计划可行，但 `ResourceRef` 反射、Texture 像素布局、AssetRegistry v0 语义需要明确 |
| Round 3 | SceneSerializer 格式 | 原 v2 section 设计无法表达“实体没有 MeshRenderer”；必须按本文的 presence flag + fixed entityCount blob 执行 |
| Round 4 | 测试/文档 | 必须补 include-boundary、v1 兼容、失败清理、架构文档和测试计数更新 |

**最终判断：** 可以推进 Batch 5，但不要再扩大到 GPU upload 或 Scene Renderer。这个批次已经跨 Core、Serialization、Resource、Scene 四层，真正风险在序列化格式和反射桥，不在 TextureResource 本身。

---

## 1. 核心架构决策

### 1.1 依赖边界

```
Core (L1) ← AssetId (128-bit, 纯值类型)
                 ↑
    ┌────────────┼────────────┐
    │            │            │
Serialization  Resource    Scene (L5)
    (L3)         (L4)       ↑
    │            │          │
    │   PropertyType::AssetId    │   ResourceRef<T>      │   asset_reflection_bridge.h
    │   BinaryWriter/Reader      │   AssetRegistry v0    │   (DeducePropertyType 桥接)
    │   读/写 16 bytes           │   TextureResource     │
    │                            │   MaterialResource    │
    │                            │     texture slots     │
```

**关键约束：** Serialization (L3) 不可 include Resource (L4)，反之亦然。AssetId 置于 Core (L1) 使双方均可访问。`DeducePropertyType<ResourceRef<T>>()` 的特化置于 Scene (L5) 桥接头文件中，因为 Scene 同时依赖 Serialization 和 Resource。

### 1.2 ResourceHandle vs ResourceRef 边界

| 类型 | 所属 | 职责 | 序列化 |
|------|------|------|--------|
| `ResourceHandle<T>` | Resource L4 | 运行时 handle {index, generation} | 不可（缺 GUID） |
| `ResourceRef<T>` | Resource L4 | 持久身份 AssetId + 缓存 handle | 可（AssetId 16 bytes） |
| `AssetId` | Core L1 | 128-bit 资源身份 | 可（直接支持） |

**ResourceHandle 不变** — 保持 `{uint32_t index, uint32_t generation}`。

---

## 2. API 设计

### 2.1 AssetId（Core L1）

```cpp
// engine/core/identity/asset_id.h
namespace duct::core {

struct AssetId {
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;

    static constexpr auto Null() noexcept -> AssetId { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept { return hi == 0 && lo == 0; }
    bool operator==(const AssetId&) const = default;
};

struct AssetIdHash {
    std::size_t operator()(const AssetId& id) const noexcept {
        auto seed = std::hash<std::uint64_t>{}(id.hi);
        seed ^= std::hash<std::uint64_t>{}(id.lo) + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U);
        return seed;
    }
};

} // namespace duct::core
```

### 2.2 ResourceRef<T>（Resource L4）

```cpp
// engine/resource/resource_ref.h
namespace duct::resource {

template <typename T>
struct ResourceRef {
    duct::core::AssetId assetId{};
    // mutable: allows caching through const getters in systems
    mutable ResourceHandle<T> cachedHandle{};

    static constexpr auto Null() noexcept -> ResourceRef { return {}; }
    [[nodiscard]] constexpr bool IsNull() const noexcept { return assetId.IsNull(); }
    [[nodiscard]] constexpr bool operator==(const ResourceRef& rhs) const noexcept {
        return assetId == rhs.assetId;
    }

    [[nodiscard]] auto GetCachedHandle() const noexcept -> ResourceHandle<T> { return cachedHandle; }
    void CacheHandle(ResourceHandle<T> h) const noexcept { cachedHandle = h; }
    void InvalidateCache() const noexcept { cachedHandle = ResourceHandle<T>::Null(); }
};

} // namespace duct::resource
```

关键约束：
- `AssetId` 必须是第一个成员，且需要在 `resource_ref.h` 中提供布局 guard：
  ```cpp
  template <typename T>
  inline constexpr bool kResourceRefSerializableLayout =
      std::is_standard_layout_v<ResourceRef<T>> &&
      std::is_trivially_copyable_v<ResourceRef<T>> &&
      offsetof(ResourceRef<T>, assetId) == 0;
  ```
- `MeshRenderer` 反射注册处必须 `static_assert(kResourceRefSerializableLayout<MeshResource>)` 和 `static_assert(kResourceRefSerializableLayout<MaterialResource>)`。
- 反序列化必须先清空整个属性存储再写入 `assetId` 的 16 bytes，不能保留旧 `cachedHandle`。Scene load 仍建议读取到 default-initialized `MeshRenderer loaded{};`，并在测试中断言 loaded refs 的 cache 为 null。
- 不要用 `reinterpret_cast<AssetId*>` 直接访问属性指针；BinaryWriter/Reader 的 `AssetId` case 使用 `std::memcpy` 读写 16 bytes，规避别名和对齐问题。

### 2.3 AssetRegistry v0（Resource L4）

```cpp
// engine/resource/asset_registry.h
namespace duct::resource {

class AssetRegistry {
public:
    AssetRegistry() = default;

    auto RegisterAsset(duct::core::AssetId assetId, std::string vfsPath,
                       std::uint64_t typeHash) -> Result<void>;
    auto IsRegistered(duct::core::AssetId assetId) const noexcept -> bool;
    auto GetPath(duct::core::AssetId assetId) const -> Result<std::string_view>;
    auto Unregister(duct::core::AssetId assetId) -> Result<void>;
    auto GetEntryCount() const noexcept -> std::size_t;

private:
    struct Entry { std::string vfsPath; std::uint64_t typeHash = 0; };
    std::unordered_map<duct::core::AssetId, Entry, duct::core::AssetIdHash> entries_;
};

} // namespace duct::resource
```

v0 仅做 AssetId→path/typeHash 映射，不持有 `ResourceRegistry`，不做自动 Resolve/Load（那是异步加载批次职责）。

错误语义必须固定：
- `assetId.IsNull()` → `Err(ErrorCode::InvalidData)`
- `vfsPath.empty()` → `Err(ErrorCode::InvalidPath)`
- `typeHash == 0` → `Err(ErrorCode::InvalidData)`
- 重复注册同一个 AssetId → `Err(ErrorCode::AlreadyExists)`，即使 path/typeHash 相同也不 silently idempotent
- 查询/取消注册不存在的 AssetId → `Err(ErrorCode::AssetNotFound)`

### 2.4 TextureResource（Resource L4）

```cpp
// engine/resource/resource_types/texture_resource.h
namespace duct::resource {

enum class TextureFormat : std::uint8_t { Unknown = 0, R8G8B8A8_UNorm, R8G8B8A8_SRGB };

class TextureResource : public ResourceBase {
public:
    TextureResource();
    TextureResource(std::uint32_t width, std::uint32_t height,
                    TextureFormat format, std::vector<std::byte> pixels);

    [[nodiscard]] auto GetWidth() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetHeight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetFormat() const noexcept -> TextureFormat;
    [[nodiscard]] auto GetData() const noexcept -> std::span<const std::byte>;
    [[nodiscard]] auto GetByteSize() const noexcept -> std::size_t;
    [[nodiscard]] auto GetBytesPerPixel() const noexcept -> std::uint32_t;

private:
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    TextureFormat format_ = TextureFormat::Unknown;
    std::vector<std::byte> pixels_;
};

} // namespace duct::resource
DUCT_RESOURCE_TRAITS(duct::resource::TextureResource, "duct.resource.TextureResource")
```

`LoadFromBytes()` 返回 `Err(InvalidData)` — 与 Mesh/MaterialResource 同模式。

Texture v0 用 byte storage，不用 `math::Color`。原因：当前 `math::Color` 是 float RGBA，如果格式命名为 `R8G8B8A8_*` 却存 float，会误导后续 GPU upload。实现要求：
- 默认构造允许 empty texture：`width=0, height=0, format=Unknown, data empty`
- 非默认构造要求 `width > 0 && height > 0 && format != Unknown`
- `expectedByteSize = width * height * BytesPerPixel(format)` 必须用 `std::uint64_t` 或 checked `std::size_t` 计算，防止乘法溢出
- `pixels.size() == expectedByteSize`；构造函数无法返回 `Result`，用项目现有 `DUCT_ASSERT` 守住程序化输入
- v0 只支持 RGBA8：`BytesPerPixel(R8G8B8A8_UNorm/SRGB) == 4`

### 2.5 MaterialResource texture slots

在 `MaterialResource` 新增 texture slot 值对象，保持资源构造后不可变：

```cpp
struct MaterialTextureSlots {
    ResourceRef<TextureResource> albedoMap{};
    ResourceRef<TextureResource> normalMap{};
    ResourceRef<TextureResource> metallicRoughnessMap{};
    ResourceRef<TextureResource> emissiveMap{};
};
```

构造函数新增 optional slots 参数，默认保持 null，避免只加 getter 却无法设置：

```cpp
MaterialResource(duct::math::float4 albedoFactor, float metallicFactor, float roughnessFactor,
                 float normalScale = 1.0f,
                 duct::math::float3 emissiveFactor = {0.0F, 0.0F, 0.0F},
                 MaterialTextureSlots textureSlots = {});
```

新增 getter：
```cpp
[[nodiscard]] auto GetAlbedoMap() const noexcept -> const ResourceRef<TextureResource>&;
// ... 其余同模式
```

include 策略：
- `material_resource.h` include `engine/resource/resource_ref.h`
- forward declare `TextureResource`，不要在 header include `texture_resource.h`
- `material_resource.cpp` 如需完整类型再 include texture header

### 2.6 MeshRenderer 迁移至 ResourceRef

```cpp
// engine/scene/components/mesh_renderer.h
struct MeshRenderer {
    resource::ResourceRef<resource::MeshResource> meshRef;
    resource::ResourceRef<resource::MaterialResource> materialRef;
    bool visible = true;
    DUCT_REFLECT()    // <-- 新增
};
```

注意：`ResourceHandle` 改为 `ResourceRef` —— 这是对 Batch 4 API 的 **breaking change**，但当前无下游依赖。

---

## 3. 序列化桥接方案

### 3.1 桥接头文件

`engine/scene/serialization/asset_reflection_bridge.h`（Scene L5）：

```cpp
#pragma once
#include "engine/resource/resource_ref.h"
#include "engine/serialization/reflection_registry.h"

#define DUCT_ASSET_REF_REFLECT(ConcreteResourceType)                              \
    template <>                                                                   \
    constexpr auto duct::serial::DeducePropertyType<                              \
        duct::resource::ResourceRef<ConcreteResourceType>>()                      \
        -> duct::core::PropertyType {                                             \
        return duct::core::PropertyType::AssetId;                                 \
    }
```

桥接规则必须明确：
- 这个 header 只能在 Scene 层使用，不能被 Serialization 或 Resource include。
- `DUCT_ASSET_REF_REFLECT(...)` 的显式特化必须出现在 global namespace scope，不能写进 `namespace duct::scene`。
- 在 `mesh_renderer.cpp` 中，先 include `asset_reflection_bridge.h`、`mesh_resource.h`、`material_resource.h`，再展开 `DUCT_ASSET_REF_REFLECT(duct::resource::MeshResource)` 和 `DUCT_ASSET_REF_REFLECT(duct::resource::MaterialResource)`，最后再写 `DUCT_REFLECT_BEGIN(duct::scene::MeshRenderer)`。
- `DUCT_PROPERTY(meshRef, "Mesh")` 展开时，`DeducePropertyType<ResourceRef<MeshResource>>()` 特化必须已经可见，否则会触发 primary template static_assert。

### 3.2 PropertyType 扩展

在 `engine/core/reflection/type_registry.h` 的 `PropertyType` enum 添加 `AssetId`。

在 `engine/serialization/reflection_registry.h` 添加 `DeducePropertyType<duct::core::AssetId>()` 返回 `PropertyType::AssetId`。

### 3.3 BinaryWriter/Reader AssetId 支持

在 `binary_writer.cpp` 和 `binary_reader.cpp` 的 switch 添加 `case PropertyType::AssetId:`：
- 写入：先检查 `prop.size >= sizeof(duct::core::AssetId)`，再 `std::memcpy` 到局部 `AssetId id`，最后 `WriteU64(id.hi); WriteU64(id.lo);`
- 读取：先检查 `prop.size >= sizeof(duct::core::AssetId)`，读入局部 `AssetId id`，再 `std::memset(data, 0, prop.size)` 清空整个属性存储，最后 `std::memcpy(data, &id, sizeof(id))`
- 属性 size 不足统一返回 `Err(ErrorCode::InvalidData)`

### 3.4 序列化流程

```
MeshRenderer (含 ResourceRef<MeshResource>)
    │
    ▼
DUCT_REFLECT_BEGIN → DUCT_PROPERTY(meshRef, "Mesh")
    │
    ▼ DeducePropertyType<ResourceRef<MeshResource>>() → PropertyType::AssetId
    │ (via asset_reflection_bridge.h 提供的特化)
    ▼
BinaryWriter::WritePropertyValue(PropertyType::AssetId, ptr)
    │
    ▼ memcpy 读取 ptr 处的 16 bytes
    ▼
写入 [u64 hi][u64 lo]
```

---

## 4. 场景格式演进（v1 → v2）

### v2 格式

```
[Header: 16 bytes]
  magic "SCN0" | version=2 | entityCount(u32) | transformSectionSize(u32)

[Transform Section: transformSectionSize bytes]
  BinaryWriter blob (entityCount 个 Transform)

[MeshRenderer Section: meshRendererSectionSize(u32) + blob]
  BinaryWriter blob (entityCount 个 MeshRenderer, 与 Transform 顺序一致)
  注意：即使实体没有 MeshRenderer，也写一个 default MeshRenderer 占位

[Metadata Section: 同 v1]
  per-entity: flags | parentIndex? | name? | tag?
  新增 flag：kFlagHasMeshRenderer = 1 << 3
```

为什么 v2 要写 entityCount 个 MeshRenderer：
- 当前 header 只有 16 bytes，metadata section 没有独立 size。
- 如果 MeshRenderer section 放在 metadata 前，就不能靠 metadata flags 预先知道要读几个 MeshRenderer。
- 因此 v2 先固定读取 `entityCount` 个 MeshRenderer 临时对象，再读取 metadata flags；只有 `kFlagHasMeshRenderer` 为 true 的实体才真正 emplace MeshRenderer。
- 这样保持 v1 header 不扩容，且能准确表达 MeshRenderer 缺失。

Load 规则：
- `version==1`：按现有流程加载，Transform 后直接读取 metadata；不分配 MeshRenderer。
- `version==2`：Transform 后必须读取 `meshRendererSectionSize(u32)`，且校验 `offset + meshRendererSectionSize <= data.size()`。
- v2 mesh blob 必须能读出 exactly `entityCount` 个 MeshRenderer；少读/多读/尾部残留都返回 `Err(ErrorCode::FileCorrupted)` 或现有 SceneSerializer 使用的同类错误。
- metadata 读取完成后，按 flag 给实体添加 MeshRenderer；未设置 flag 的实体忽略对应 default placeholder。
- 任何发生在 world mutation 之后的失败，必须走现有 cleanup 路径：`world.Clear()` + `sceneWorld.RebuildIndices()`，不能留下半加载实体。

### 向后兼容

加载 v1 文件（version==1）时：跳过 MeshRenderer 读取，所有 entity 不分配 MeshRenderer。

---

## 5. 任务拆分

### Task 1: AssetId（Core L1）
- 创建 `engine/core/identity/asset_id.h`
- 修改 `engine/core/CMakeLists.txt`
- `identity/asset_id.h` 需要 include `<cstdint>` / `<cstddef>` / `<functional>`，hash 使用 combine，不用简单 `hi ^ lo`

### Task 2: PropertyType + DeducePropertyType
- 修改 `engine/core/reflection/type_registry.h`：PropertyType 枚举新增 `AssetId`
- 修改 `engine/serialization/reflection_registry.h`：添加 `DeducePropertyType<AssetId>()` 特化，include `identity/asset_id.h`

### Task 3: BinaryWriter/Reader AssetId 支持
- 修改 `engine/serialization/binary_writer.cpp`：WritePropertyValue 新增 AssetId case
- 修改 `engine/serialization/binary_reader.cpp`：ReadPropertyValue 新增 AssetId case
- 两者均新增 `#include "engine/core/identity/asset_id.h"`
- 使用 `std::memcpy` / `std::memset`，不使用 `reinterpret_cast<AssetId*>`
- 新增 `<cstring>` include
- 增加 `prop.size` guard

### Task 4: ResourceRef<T>（Resource L4）
- 创建 `engine/resource/resource_ref.h`
- 修改 `engine/resource/CMakeLists.txt`
- 提供 `kResourceRefSerializableLayout<T>` guard，检查 standard-layout、trivially-copyable、`assetId` offset 0
- `resource_ref.h` 需要 include `<cstddef>` / `<type_traits>`，以及 `engine/core/identity/asset_id.h` 和 `engine/resource/resource_handle.h`
- `operator==` 只比较 `assetId`，不能比较 `cachedHandle`；测试需覆盖 cache 改变后 equality 仍保持 true

### Task 5: AssetRegistry v0（Resource L4）
- 创建 `engine/resource/asset_registry.h`
- 创建 `engine/resource/asset_registry.cpp`
- 修改 `engine/resource/CMakeLists.txt`
- 不持有 `ResourceRegistry&`
- 固定 null id、empty path、zero typeHash、duplicate、missing 的错误码语义

### Task 6: TextureResource（Resource L4）
- 创建 `engine/resource/resource_types/texture_resource.h`
- 创建 `engine/resource/resource_types/texture_resource.cpp`
- 修改 `engine/resource/CMakeLists.txt`
- LoadFromBytes 返回 `Err(InvalidData)`
- 像素存储使用 `std::vector<std::byte>`，不是 `math::Color`
- 添加 byte-size / bytes-per-pixel getter，校验尺寸乘法溢出

### Task 7: MaterialResource texture slots
- 修改 `engine/resource/resource_types/material_resource.h`：新增 `MaterialTextureSlots` + 4 个 ResourceRef<TextureResource>
- 修改 `engine/resource/resource_types/material_resource.cpp`：新增 getter 实现
- 当前构造函数新增尾参 `MaterialTextureSlots textureSlots = {}`，不要引入不存在的 `MaterialFactors` 类型
- header 只 forward declare `TextureResource`，避免不必要 include

### Task 8: MeshRenderer 迁移 + 序列化桥接
- 创建 `engine/scene/serialization/asset_reflection_bridge.h`
- 修改 `engine/scene/components/mesh_renderer.h`：ResourceHandle→ResourceRef，添加 DUCT_REFLECT()
- 创建 `engine/scene/components/mesh_renderer.cpp`：DUCT_REFLECT_BEGIN/END
- 修改 `engine/scene/CMakeLists.txt`：添加新文件
- `mesh_renderer.cpp` 中桥接特化必须早于 `DUCT_REFLECT_BEGIN`
- `DUCT_REFLECT_BEGIN` 内注册 `meshRef`、`materialRef`、`visible` 三个属性
- 增加 ResourceRef layout static_assert

### Task 9: SceneSerializer MeshRenderer 支持
- 修改 `engine/scene/scene_serializer.cpp`：
  - 版本号 1→2
  - Save：写入 fixed-count MeshRenderer section，并在 metadata flags 设置 `kFlagHasMeshRenderer`
  - Load：v2 读取 entityCount 个 MeshRenderer placeholder，再按 metadata flags 添加组件；v1 跳过
  - 注册 Transform + MeshRenderer reflection，保持 idempotent
  - 保留现有 trailing garbage 检查和 failure cleanup
- `scene_serializer.h` 无需 API 变更

### Task 10: 测试
共 5 个新测试文件 + 4 个修改：

| 测试 | 文件 | 覆盖 |
|------|------|------|
| AssetId | `tests/unit/core/test_asset_id.cpp` | null、equality、hash、sizeof==16 |
| ResourceRef | `tests/unit/resource/test_resource_ref.cpp` | null、cache、invalidate、equality |
| AssetRegistry | `tests/unit/resource/test_asset_registry.cpp` | register、duplicate、invalid input、missing、unregister、IsRegistered |
| TextureResource | `tests/unit/resource/test_texture_resource.cpp` | 构造、byte size、getters、LoadFromBytes→InvalidData |
| MeshRenderer ser | `tests/unit/scene/test_mesh_renderer_serialization.cpp` | Binary roundtrip、cache 不被序列化、scene save/load roundtrip |
| MaterialResource (改) | `tests/unit/resource/test_material_resource.cpp` | 默认 slots null、构造传入 slots 后 getter 返回对应 AssetId |
| MeshRenderer comp (改) | `tests/unit/scene/test_mesh_renderer_component.cpp` | Handle→Ref 适配 |
| Scene serializer (改) | `tests/unit/scene/test_scene_serializer.cpp` | 有/无 MeshRenderer 混合实体、v1 兼容、v2 corrupted section cleanup |
| Reflection macros (改) | `tests/unit/serialization/test_reflection_macros.cpp` | DeducePropertyType<AssetId> |

测试边界：
- `tests/unit/resource/**` 不可 include `engine/serialization/` 或 `engine/scene/`。
- `ResourceRef<T>` 桥接特化不要放进 serialization 单测；桥接属于 Scene 层，放在 scene 单测验证。
- `AssetId` 自身和 `PropertyType::AssetId` 可在 core/serialization 单测验证。

### Task 11: 最终验证
```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

### Task 12: 文档同步
- 更新 `docs/architecture/02-systems/06-resource.md`：记录 AssetId、ResourceRef、AssetRegistry v0、TextureResource v0，以及 ResourceRef vs ResourceHandle 边界
- 更新 `docs/architecture/02-systems/05-scene-world.md`：MeshRenderer 字段从 handle 迁移到 ref，SceneSerializer v2 支持 MeshRenderer
- 更新 `docs/architecture/05-infrastructure/module-registry.md`：Resource/Scene 当前模块状态与新增测试
- 更新 `docs/architecture/00-overview.md` 和根 `AGENTS.md` 的当前状态/CTest 数量（仅在新增测试后更新）
- 如果 `docs/architecture/AGENTS.md` 有模块索引，也同步 Resource/Scene 状态

---

## 6. 依赖图

```
Task 1 (AssetId) ──────────────────────────┐
    │                                        │
    ├── Task 2 (PropertyType) ───────────────┤
    │       │                                │
    │       └── Task 3 (BinaryWriter/Reader) │
    │                                        │
    ├── Task 4 (ResourceRef) ────────────────┤
    │       │                                │
    │       ├── Task 5 (AssetRegistry)       │
    │       ├── Task 6 (TextureResource)     │
    │       │       │                        │
    │       │       └── Task 7 (Material     │
    │       │               texture slots)   │
    │       │                                │
    │       └── Task 8 (MeshRenderer mig +   │
    │               bridge header) ──┐       │
    │                                │       │
    └── Task 3 ──────────────────────┤       │
                                     │       │
                            Task 9 (SceneSerializer)
                                     │
                            Task 10 (Tests)
                                     │
                            Task 11 (Final verify)
                                     │
                            Task 12 (Docs sync)
```

**可并行执行：** Tasks 1→(2,4) 分叉后，Task 3 等待 Task 2；Task 5 和 Task 6 均等待 Task 4，二者可并行；Task 7 等待 Task 6；Task 8 等待 (3,4)；Task 9 等待 8；Task 12 等待测试数量和模块状态稳定后再做。

**推荐执行顺序：** 1 → 2 → 3, 4（并行）→ 5, 6（并行）→ 7 → 8 → 9 → 10 → 11 → 12

---

## 7. 模块依赖变更

```
Core (L1) 新增：identity/asset_id.h（无新依赖）
Serialization (L3)：新增 identity/asset_id.h include（Core→Core，合法）
Resource (L4) 新增依赖：identity/asset_id.h（Core→Core，合法）
Scene (L5)：已依赖 Resource + Serialization，桥接头文件合法
```

无跨层反向依赖。

---

## 8. 非目标与停止条件

本批次明确不做：
- 不做 GPU/RHI/Vulkan upload，不创建 Vulkan Buffer/Image。
- 不做异步加载、AssetBundle、cook pipeline、热重载或编辑器 UI。
- 不做 ResourceRef 自动 Resolve；AssetRegistry v0 只登记身份和路径。
- 不重构 SceneSerializer 总体格式；v2 只在当前 header 约束下追加 MeshRenderer section。

停止条件：
- 如果 `ResourceRef<T>` 无法在不修改 Serialization↔Resource 层级边界的前提下反射，停止并重新设计桥接，不允许让 Serialization include Resource。
- 如果 SceneSerializer v2 需要扩 header 或改 metadata section size，停止并另起“Scene format v3”计划，不在本批次临时扩大。
- 如果 TextureResource byte storage 需要引入 RHI/GPU 类型，停止；本批次只保留 CPU-side bytes + format enum。

---

## 9. 里程碑检查清单

- [ ] `duct_core` 构建通过（含 AssetId）
- [ ] `duct_serialization` 构建通过（PropertyType::AssetId + BinaryWriter/Reader）
- [ ] `duct_resource` 构建通过（ResourceRef、AssetRegistry、TextureResource、MaterialResource slots）
- [ ] `duct_scene` 构建通过（MeshRenderer ResourceRef + bridge header + SceneSerializer v2）
- [ ] AssetId sizeof == 16，{0,0} 为 null
- [ ] ResourceRef<T> IsNull() / CacheHandle / InvalidateCache 正确
- [ ] ResourceHandle<T> 保持 {index, generation} 不变
- [ ] AssetRegistry v0 注册/查询/取消注册正确
- [ ] TextureResource 程序化构造 + getters 正确
- [ ] TextureResource 使用 byte storage，RGBA8 byte size 校验正确
- [ ] TextureResource LoadFromBytes 返回 InvalidData
- [ ] MaterialResource 4 个 texture slots 通过 ResourceRef 引用，构造时可传入 non-null slots
- [ ] MeshRenderer Binary roundtrip 正确（含 non-null ResourceRef，cache 不序列化）
- [ ] Scene v2 save/load MeshRenderer roundtrip，混合有/无 MeshRenderer 的实体不丢失 presence
- [ ] Scene v1 文件加载兼容（无 MeshRenderer section）
- [ ] v2 corrupted MeshRenderer section 加载失败后 world 为空且 scene indices 已重建
- [ ] 全部现有测试仍通过
- [ ] Include-boundary checker 通过
- [ ] 无 GPU/RHI/Vulkan 新增依赖
- [ ] `docs/architecture/05-infrastructure/module-registry.md` 同步更新
- [ ] `docs/architecture/02-systems/06-resource.md` 同步更新
- [ ] `docs/architecture/02-systems/05-scene-world.md` 同步更新
- [ ] `docs/architecture/00-overview.md` / 根 `AGENTS.md` 测试数量同步更新

---

## 10. 变更记录

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-05-03 | 初始计划 | Resource Identity + Texture Resource v0 |
| 2026-05-03 | 多轮 review 修订 | 收紧 ResourceRef 序列化布局、AssetRegistry 错误语义、Texture byte storage、SceneSerializer v2 presence 规则、测试与文档同步 |
