# Batch D — N2 网络复制试点（可执行 spec）

> **面向 agent 执行者：** 使用 `superpowers:executing-plans` 或等价逐步执行流程。
> 步骤使用复选框（`- [ ]`）语法跟踪。每个 Task 完成后先跑本 Task 的定向测试，
> 不要把错误留到最后集中处理。
>
> 本文件是从
> [`batch-d-networking-replication-pilot-spec.md`](batch-d-networking-replication-pilot-spec.md)
> 展开的 **独立可执行版本**。本文件已按
> [`batch-d0-simulation-domain-spec.md`](batch-d0-simulation-domain-spec.md) 修订；D0 是执行前置。

**目标：** 建立一个长期可保留的 `duct_replication` 试点模块，证明：

`Replicated` 反射元数据 → schema 派生 → host 捕获 `Transform` 快照 → packet codec 小端编码 →
`LoopbackTransport` 传输 → client 解码并 apply → `scene::MarkTransformDirty` → `ComputeWorldTransforms`
刷新 `LocalToWorld`。

**验收：** 端到端集成测试中，host 的 `VelocityIntegrator` 推进一个拥有同一 `SceneEntityId` 的实体后，
client 经 announce + snapshot 收到更新，运行 `ComputeWorldTransforms` 后 `LocalToWorld` 平移列等于 host 的
权威 `Transform.position`。

**非目标：** 不做 socket/session、delta、spawn/despawn、prediction/interpolation、interest management、
client→host、真实 app/game-loop 接线。D 必须使用 D0 落地的 `ecs::SimulationDomain`，但只在自包含
host/client 测试装置里注册 replication system 壳，不接入 live application runtime。

---

## 开工前必读

执行前按顺序读：

1. `AGENTS.md`
2. `docs/architecture/CODEBASE_REALITY.md`
3. `docs/architecture/05-infrastructure/26-networking.md`
4. `docs/architecture/01-core/04-ecs.md`
5. `docs/architecture/02-systems/05-scene-world.md`
6. `docs/plans/batch-d0-simulation-domain-spec.md`
7. `docs/engineering/agent-coding-guidelines.md`
8. `docs/engineering/project-coding-overrides.md`
9. `docs/README.md`

当前仓库没有 `.github/copilot-instructions.md`；不要因此阻塞，以 `AGENTS.md` 为 AI 入口真身。

---

## 当前 repo 事实

这些事实已按 2026-06-16 仓库状态核实；实现前仍应用 `rg`/源码再确认一次。

| 事实 | 当前文件 / API |
|---|---|
| `duct_networking` 只依赖 `duct_core`，不能反向依赖 scene/ecs | `engine/networking/CMakeLists.txt` |
| packet codec 已有显式小端 API | `engine/networking/packet_writer.h` / `packet_reader.h` |
| loopback 是 single-endpoint echo，`Poll()` 空队列返回 `Ok(nullopt)` | `engine/networking/loopback_transport.h/.cpp` |
| `NetworkEntityId` 是 `StrongId<..., std::uint32_t>`，0 invalid | `engine/networking/network_ids.h` |
| `SceneEntityId` 是 `TypedGuid`，字段为 `hi`/`lo` | `engine/core/identity/typed_guid.h` |
| `PropertyHints::Replicated` 已存在，但无便捷宏，Transform 未标注 | `engine/core/reflection/type_registry.h`、`engine/scene/components/transform.cpp` |
| `ComponentInspectorRegistry` / `ComponentEditorRegistry` 已落地，未注册 typeHash 返回 `Err(ComponentTypeNotFound)` | `engine/ecs/component_*_registry.*` |
| `SceneWorld::FindBySceneId` 与 `CreateEntityWithId` 已落地 | `engine/scene/scene_world.h/.cpp` |
| dirty 协议单一事实源是 `scene::MarkTransformDirty(World&, EntityHandle)` | `engine/scene/transform_dirty.h/.cpp` |
| `VelocityIntegrator` 已能在 simulation 域推进 Transform 并标 dirty | `engine/scene/systems/velocity_integrator.*` |
| `SimulationDomain` 是 D 的前置地基 | 先执行 `batch-d0-simulation-domain-spec.md`；D 不再裸调自由函数替代 fixed-step domain |

---

## 架构决策

### 新模块边界

新增 `engine/replication/`，CMake target 为 `duct_replication`，命名空间为 `duct::replication`。

`duct_replication` 依赖：

- `duct_core`
- `duct_ecs`
- `duct_scene`
- `duct_networking`

禁止：

- 禁止把复制逻辑塞进 `duct_networking`。
- 禁止让 `duct_networking` 依赖 `duct_scene` / `duct_ecs`。
- 禁止把本试点硬接进 `ApplicationRuntimeState` 或 game loop。
- 禁止在 e2e 测试里手填 client `ReplicationIdMap`。
- 禁止在 e2e 测试里裸调 capture/apply 自由函数替代 `SimulationDomain::Step()`。

### archmap 定位

新增架构文档：`docs/architecture/05-infrastructure/27-replication.md`。

front-matter 定稿：

```yaml
---
id: replication
layer: 12
title: Replication
status: v0
path: engine/replication/
group: infrastructure
cmake_targets: [duct_replication]
depends_on: [core, ecs, scene, networking]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: n/a
  components-pure-data: n/a
---
```

说明：

- `duct_replication` 是 L12 infrastructure sibling，消费 `duct_networking` 的公开 wire/transport API。
- `NetworkEntityId` 是 session-scoped runtime wire id，不是 stable/persistent id。
- stable identity 由 `SceneEntityId` 承担，announce 只做 `NetworkEntityId ↔ SceneEntityId ↔ EntityHandle`
  的运行时重对账。

---

## Wire 契约

所有 multi-byte 字段走 `PacketWriter` / `PacketReader` 的显式 LE API。

### 共享 header

文件：`engine/replication/replication_wire.h/.cpp`

```cpp
namespace duct::replication {

enum class PacketKind : std::uint8_t {
    Announce = 1,
    Snapshot = 2,
};

inline constexpr std::uint16_t kReplicationWireVersion = 1;

[[nodiscard]] auto WriteHeader(networking::PacketWriter& writer, PacketKind kind)
    -> Result<void>;

[[nodiscard]] auto ReadHeader(networking::PacketReader& reader) -> Result<PacketKind>;

[[nodiscard]] auto WriteNetworkEntityId(networking::PacketWriter& writer,
                                        networking::NetworkEntityId id) -> Result<void>;
[[nodiscard]] auto ReadNetworkEntityId(networking::PacketReader& reader)
    -> Result<networking::NetworkEntityId>;

[[nodiscard]] auto WriteSceneEntityId(networking::PacketWriter& writer,
                                      core::SceneEntityId id) -> Result<void>;
[[nodiscard]] auto ReadSceneEntityId(networking::PacketReader& reader)
    -> Result<core::SceneEntityId>;

} // namespace duct::replication
```

Header layout:

1. `u8 packetKind`
2. `u16 replicationWireVersion`

ID layout:

- `NetworkEntityId` → `u32 id.Value()`
- `SceneEntityId` → `u64 hi` then `u64 lo`

硬规则：

- `ReadHeader` 必须拒绝 unknown `PacketKind`。
- `ReadHeader` 必须拒绝 version mismatch。
- 禁止 `WriteBytes(reinterpret_cast<...>)` 写 id 或组件。
- 复杂函数旁边写短注释说明 wire layout 和拒绝原因，不能 silent fallback。

### announce packet

文件：`announce.h/.cpp`

Layout:

1. `Header(Announce)`
2. `u32 entryCount`
3. repeated entry:
   - `NetworkEntityId`
   - `SceneEntityId`

行为：

- `EncodeAnnounce(entries) -> Result<std::vector<std::byte>>`
- `DecodeAnnounce(bytes) -> Result<std::vector<AnnounceEntry>>`
- `ApplyAnnounce(bytes, SceneWorld&, ReplicationIdMap&) -> Result<void>`

`ApplyAnnounce` 用 `SceneWorld::FindBySceneId(sceneId)` 查本地实体；找不到返回
`Err(ErrorCode::EntityNotFound)`。decode 完成必须检查 `AtEnd()`；有 trailing bytes 返回 `Err`。

### snapshot packet

Layout:

1. `Header(Snapshot)`
2. `u64 tick`
3. `u32 entityCount`
4. repeated entity:
   - `NetworkEntityId`
   - `u32 componentCount`
   - repeated component block:
     - `u64 typeHash`
     - `u64 schemaHash`
     - `u32 payloadByteCount`
     - `payloadByteCount` bytes of value stream

组件 payload 只包含按 schema 顺序编码的 value bytes；不包含属性名、offset、size。

---

## 文件结构

| 文件 | 创建/修改 | 职责 |
|---|---|---|
| `engine/replication/replication.h` | 创建 | 模块 umbrella 头，只 include 稳定 public headers。 |
| `engine/replication/replication.cpp` | 创建 | target anchor TU。可只包含 `replication.h` 与命名空间注释。 |
| `engine/replication/CMakeLists.txt` | 创建 | 定义 `duct_replication`，链接 core/ecs/scene/networking。 |
| `engine/CMakeLists.txt` | 修改 | `add_subdirectory(replication)`，位置放在 `networking` 之后。 |
| `engine/serialization/reflection_macros.h` | 修改 | 新增 `DUCT_PROPERTY_REPLICATED(FieldName, DisplayName)`。 |
| `engine/scene/components/transform.cpp` | 修改 | position + rotation 用 `DUCT_PROPERTY_REPLICATED`，scale 保持 `DUCT_PROPERTY`。 |
| `engine/replication/replication_component_set.h/.cpp` | 创建 | replication 领域门面，绑定 accessor 注册点与 schema 类型集。 |
| `engine/replication/replication_schema.h/.cpp` | 创建 | 从 `TypeRegistry + ReplicationComponentSet` 派生 schema、schemaHash、审计。 |
| `engine/replication/replication_value_codec.h/.cpp` | 创建 | `Float3` / `Quat` value codec；unsupported type 明确 Err。 |
| `engine/replication/replication_wire.h/.cpp` | 创建 | shared header + id LE helpers。 |
| `engine/replication/replication_id_map.h/.cpp` | 创建 | `NetworkEntityId ↔ EntityHandle` 双向 map + 分配器。 |
| `engine/replication/announce.h/.cpp` | 创建 | announce encode/decode/apply。 |
| `engine/replication/snapshot.h/.cpp` | 创建 | snapshot encode/decode envelope。 |
| `engine/replication/capture.h/.cpp` | 创建 | host 从 world + schema + id map 捕获快照。 |
| `engine/replication/apply.h/.cpp` | 创建 | client decode/apply，写 Transform 后标 dirty。 |
| `engine/replication/replication_system.h/.cpp` | 创建 | `ecs::System` 壳：capture/send 与 poll/apply；capture tick 来自 `SimulationStep`。 |
| `tests/unit/replication/CMakeLists.txt` | 创建 | replication unit test targets。 |
| `tests/unit/CMakeLists.txt` | 修改 | `add_subdirectory(replication)`。 |
| `tests/integration/replication/CMakeLists.txt` | 创建 | e2e integration test target。 |
| `tests/integration/CMakeLists.txt` | 修改 | `add_subdirectory(replication)`。 |
| `tests/unit/scene/test_scene_components.cpp` | 修改 | Transform Replicated hint 测试。 |
| `docs/architecture/05-infrastructure/27-replication.md` | 创建 | 新模块架构文档，带 archmap front-matter。 |
| `docs/architecture/CODEBASE_REALITY.md` | 修改 | networking/replication 当前事实同步。 |
| `docs/architecture/IMPLEMENTATION_STATUS.md` | 修改 | Networking Foundation 行同步 N2 pilot 状态。 |
| `docs/architecture/05-infrastructure/26-networking.md` | 修改 | 顶部状态表更新 replication pilot；不改 networking front-matter。 |

### 测试 target 命名

`tests/unit/replication/CMakeLists.txt` 中统一使用以下 target 名称：

| 测试文件 | CMake target |
|---|---|
| `test_replication_component_set.cpp` | `duct_test_replication_component_set` |
| `test_replication_schema.cpp` | `duct_test_replication_schema` |
| `test_replication_value_codec.cpp` | `duct_test_replication_value_codec` |
| `test_replication_wire.cpp` | `duct_test_replication_wire` |
| `test_replication_id_map.cpp` | `duct_test_replication_id_map` |
| `test_announce.cpp` | `duct_test_replication_announce` |
| `test_snapshot.cpp` | `duct_test_replication_snapshot` |
| `test_capture_apply.cpp` | `duct_test_replication_capture_apply` |
| `test_replication_system.cpp` | `duct_test_replication_system` |

`tests/integration/replication/CMakeLists.txt` 中使用：

| 测试文件 | CMake target |
|---|---|
| `test_replication_loopback_e2e.cpp` | `duct_test_replication_loopback_e2e` |

---

## 公共数据结构定稿

### ReplicationComponentSet

文件：`replication_component_set.h/.cpp`

```cpp
namespace duct::replication {

class ReplicationComponentSet {
public:
    template <typename T>
    [[nodiscard]] auto RegisterReplicatedComponent() -> Result<void>;

    [[nodiscard]] auto Contains(std::uint64_t typeHash) const noexcept -> bool;
    [[nodiscard]] auto RegisteredTypeHashes() const noexcept -> std::span<const std::uint64_t>;

    [[nodiscard]] auto GetReadOnlyInstance(const ecs::World& world, ecs::EntityHandle entity,
                                           std::uint64_t typeHash) const
        -> Result<ecs::ComponentInstanceView>;

    [[nodiscard]] auto GetMutableInstance(ecs::World& world, ecs::EntityHandle entity,
                                          std::uint64_t typeHash) const
        -> Result<ecs::MutableComponentInstanceView>;

private:
    ecs::ComponentInspectorRegistry inspectors_;
    ecs::ComponentEditorRegistry editors_;
    std::vector<std::uint64_t> registeredTypeHashes_;
};

} // namespace duct::replication
```

实现要求：

- `RegisterReplicatedComponent<T>()` 使用 `T::StaticTypeHash()`。
- 同一调用内注册 read accessor、write accessor、schema 类型集。
- 调用前检查 typeHash 非 0 且未重复；重复返回 `AlreadyExists`。
- `GetReadOnlyInstance` / `GetMutableInstance` 必须先检查 `Contains(typeHash)`，未注册返回
  `Err(ComponentTypeNotFound)`；不要直接裸露底层 editor/inspector registry 的部分状态。
- public header 写清楚 borrowed pointer 生命周期：只在当前 world mutation 之前有效，不可缓存。

### ReplicationSchema

文件：`replication_schema.h/.cpp`

```cpp
namespace duct::replication {

struct ReplicatedPropertySchema {
    const core::PropertyInfo* property = nullptr;
    std::string name;
    core::PropertyType type = core::PropertyType::Unknown;
    std::uint64_t enumHash = 0;
    std::uint32_t version = 1;
    std::size_t offset = 0;
    std::size_t storageSize = 0;
    std::uint32_t wireSize = 0;
};

struct ReplicatedComponentSchema {
    std::uint64_t typeHash = 0;
    std::string typeName;
    std::uint64_t schemaHash = 0;
    std::vector<ReplicatedPropertySchema> properties;
};

class ReplicationSchema {
public:
    [[nodiscard]] auto FindComponent(std::uint64_t typeHash) const
        -> const ReplicatedComponentSchema*;
    [[nodiscard]] auto Components() const noexcept
        -> std::span<const ReplicatedComponentSchema>;

private:
    std::vector<ReplicatedComponentSchema> components_;
};

[[nodiscard]] auto BuildReplicationSchema(const core::TypeRegistry& typeRegistry,
                                          const ReplicationComponentSet& componentSet)
    -> Result<ReplicationSchema>;

[[nodiscard]] auto ComputeSchemaHash(const ReplicatedComponentSchema& component)
    -> Result<std::uint64_t>;

} // namespace duct::replication
```

实现要求：

- `property` 是 borrowed pointer，schema 生命周期不得超过 `TypeRegistry`。
- schema 来源只来自 `ReplicationComponentSet::RegisteredTypeHashes()`。
- `ReplicationComponentSet` 为空时返回 `Err(InvalidData)`；复制 schema 至少要包含一个显式注册的组件。
- 对每个注册类型：
  - `TypeRegistry::GetComponentType(typeHash)` 失败则返回 Err。
  - 筛 `PropertyHints::Replicated`。
  - 若注册类型没有任何 replicated 属性，返回 `Err(InvalidData)`，不要生成空 schema。
  - 对每个属性调用 value codec 的 `GetWireSize`，unsupported type 立即 Err。
- 构建末尾扫描 `TypeRegistry::ForEachComponent`：
  - 任一组件含 `Replicated` 属性但未在 `componentSet` 注册，返回 `Err(ComponentTypeNotFound)`。
  - 该扫描只用于报错，不自动纳入 schema。

### schemaHash canonical string

`schemaHash` 算法固定：

- 使用 `duct::core::StableTypeHash(std::string_view)`。
- 输入为 canonical ASCII string。
- 禁用 `std::hash`、地址、原始 LE 字节、offset、storage size。

格式定稿：

```text
type=<typeHashHex>|count=<propertyCount>|<name>:<propertyTypeInt>:<wireSize>:<enumHashHex>:<version>;
```

示例：

```text
type=0x...|count=2|position:14:12:0x0:1;rotation:19:16:0x0:1;
```

注意：示例里的 typeHash 由实际 `Transform::StaticTypeHash()` 决定，测试应通过 helper 计算 golden，
再把期望值固化到断言中。golden 变更必须是有意协议变更。

---

## 错误处理

全程 `Result<T>` / `Result<void>`。禁止 silent fallback。

必须显式返回 Err 的路径：

- schema 构建时有 `Replicated` 属性但组件未注册。
- 注册组件无 replicated 属性。
- unsupported `PropertyType`。
- 未注册 `typeHash`。
- unknown `PacketKind`。
- wire version mismatch。
- wire 上的 `NetworkEntityId{0}`。
- 空 `ReplicationComponentSet` 生成 schema。
- `schemaHash` mismatch。
- payload length mismatch。
- truncated packet。
- trailing bytes。
- announce 中 `SceneEntityId` 找不到本地 entity。
- snapshot 中 `NetworkEntityId` 未经 announce 映射。
- `PropertyInfo::CopyValue` / `SetRawValue` 失败。
- `scene::MarkTransformDirty` 失败。
- `LoopbackTransport::Send` / `Poll` 返回 Err。

中途 apply 失败时立即停止并返回 Err；不要继续 apply 后续属性、组件或实体。

---

## 注释要求

用户明确要求“写注释”。本批新增代码必须遵守：

- 每个 public header 的 class/struct/function 写清职责、生命周期或 wire 契约。
- `ReplicationComponentSet` 注释必须说明它不是薄 wrapper，而是绑定 accessor + schema 注册点的领域不变量。
- `ReplicationSchema` 注释必须说明 `PropertyInfo*` 是 borrowed pointer，不能超过 `TypeRegistry` 生命周期。
- `replication_wire` 注释必须写明 exact field order 和 “never raw memcpy IDs”。
- value codec 内对 `Float3` / `Quat` reinterpret 前写短注释：输入来自 `CopyValue` 的本地 storage buffer，wire 仍按显式字段写出。
- `ApplySnapshot` 调 `MarkTransformDirty` 前写注释：这是 client 侧 dirty 协议闭环，不是可选优化。
- 不要写空洞注释，例如“set value”或“loop over list”。

---

## Task 1: 建立 `duct_replication` 模块骨架

**文件：**

- 创建 `engine/replication/replication.h`
- 创建 `engine/replication/replication.cpp`
- 创建 `engine/replication/CMakeLists.txt`
- 修改 `engine/CMakeLists.txt`
- 创建 `docs/architecture/05-infrastructure/27-replication.md`

- [ ] Step 1: 创建最小 target 文件

`replication.h`：

```cpp
#pragma once

/// Duct replication pilot module.
///
/// Owns reflection-driven host-to-client snapshot replication built on top of
/// duct_networking wire primitives. This module is intentionally above
/// networking/scene/ecs and must not be pulled down into duct_networking.
namespace duct::replication {} // namespace duct::replication
```

`replication.cpp`：

```cpp
#include "engine/replication/replication.h"
```

- [ ] Step 2: 创建 `engine/replication/CMakeLists.txt`

要求：

- `add_library(duct_replication STATIC ...)`
- `target_include_directories(... PUBLIC ${PROJECT_SOURCE_DIR})`
- `target_link_libraries(... PUBLIC duct_core duct_ecs duct_scene duct_networking)`
- `target_compile_features(... PUBLIC cxx_std_20)`
- 平台宏与 warnings/PCH 模式照 `engine/networking/CMakeLists.txt`。

- [ ] Step 3: 修改 `engine/CMakeLists.txt`

在 `add_subdirectory(networking)` 之后添加：

```cmake
add_subdirectory(replication)
```

说明：当前 `scene` 已在 `networking` 之前，`replication` 放在二者之后能满足 CMake target 已定义顺序。

- [ ] Step 4: 新建架构文档

创建 `docs/architecture/05-infrastructure/27-replication.md`，使用上文 front-matter。正文最少包含：

- 职责
- 依赖
- 模块划分
- 接口
- 设计决策
- 范围外

正文要明确：

- N2 是 pilot，不是完整 replication。
- `NetworkEntityId` runtime-only，`SceneEntityId` stable identity。
- 不接入 live app/game-loop；本 batch 只在自包含测试装置里用 `SimulationDomain` 注册 system 壳。

- [ ] Step 5: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_replication
```

---

## Task 2: `Replicated` 宏与 Transform 标注

**文件：**

- 修改 `engine/serialization/reflection_macros.h`
- 修改 `engine/scene/components/transform.cpp`
- 修改 `tests/unit/scene/test_scene_components.cpp`

- [ ] Step 1: 新增宏

在 `DUCT_PROPERTY_TRANSIENT` 附近添加：

```cpp
#define DUCT_PROPERTY_REPLICATED(FieldName, DisplayName)                                          \
    DUCT_PROPERTY_WITH_HINTS(FieldName, DisplayName, duct::core::PropertyHints::Replicated)
```

- [ ] Step 2: 标注 Transform

`engine/scene/components/transform.cpp` 改为：

```cpp
DUCT_REFLECT_BEGIN_STABLE(duct::scene::Transform, "duct::scene::Transform")
    DUCT_PROPERTY_REPLICATED(position, "Position")
    DUCT_PROPERTY_REPLICATED(rotation, "Rotation")
    DUCT_PROPERTY(scale, "Scale")
DUCT_REFLECT_END()
```

- [ ] Step 3: 补 scene 单测

在 `tests/unit/scene/test_scene_components.cpp` 的 `TransformReflection` 中断言：

- `position.HasHint(PropertyHints::Replicated)` true
- `rotation.HasHint(PropertyHints::Replicated)` true
- `scale.HasHint(PropertyHints::Replicated)` false

- [ ] Step 4: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_scene_components
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_scene_components
```

---

## Task 3: `ReplicationComponentSet` 与 schema 构建

**文件：**

- 创建 `engine/replication/replication_component_set.h/.cpp`
- 创建 `engine/replication/replication_schema.h/.cpp`
- 修改 `engine/replication/CMakeLists.txt`
- 创建 `tests/unit/replication/CMakeLists.txt`
- 修改 `tests/unit/CMakeLists.txt`
- 创建 `tests/unit/replication/test_replication_component_set.cpp`
- 创建 `tests/unit/replication/test_replication_schema.cpp`

- [ ] Step 1: 创建测试目录与 CMake

`tests/unit/CMakeLists.txt` 添加：

```cmake
add_subdirectory(replication)
```

`tests/unit/replication/CMakeLists.txt` 先添加两个 target：

```cmake
duct_add_gtest(duct_test_replication_component_set
    SOURCES test_replication_component_set.cpp
    LIBS duct_core duct_ecs duct_scene duct_networking duct_replication
    LABELS "unit;replication"
)

duct_add_gtest(duct_test_replication_schema
    SOURCES test_replication_schema.cpp
    LIBS duct_core duct_ecs duct_scene duct_networking duct_replication
    LABELS "unit;replication"
)
```

- [ ] Step 2: `ReplicationComponentSet` 测试

覆盖：

- 注册 `Transform` 后 `Contains(Transform::StaticTypeHash())` true。
- 重复注册返回 `AlreadyExists`。
- 对未注册 typeHash 调 `GetReadOnlyInstance` / `GetMutableInstance` 返回 `ComponentTypeNotFound`。
- 注册后能从 world 取 const/mutable instance。
- mutable instance 写回后 world 中 Transform 真实变化。

- [ ] Step 3: `ReplicationSchema` 测试

覆盖：

- Build schema 后只含 Transform。
- Transform schema 只含 position + rotation，不含 scale。
- 顺序按 `ComponentTypeDesc::properties` 注册后稳定顺序。
- `wireSize`: position = 12, rotation = 16。
- schemaHash 非 0。
- schemaHash golden 固化。
- 有 `Replicated` 属性但未 `RegisterReplicatedComponent<T>()` → Err。
- 注册了无 replicated 属性的组件 → Err。
- 两个 Float3 字段选错但 PropertyType 序列相同 → schemaHash mismatch。

最后一条可在测试中定义一个 local reflected component：

```cpp
struct TwoFloat3Fields {
    duct::math::float3 position;
    duct::math::float3 scale;
    DUCT_REFLECT()
};
```

用两个不同 schema 输入比较 hash，证明字段名参与 hash。

- [ ] Step 4: 实现组件集与 schema

实现必须满足“公共数据结构定稿”。不要裸接 `ComponentEditorRegistry` 到 capture/apply public API。

- [ ] Step 5: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_component_set
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_schema
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_replication_(component_set|schema)"
```

---

## Task 4: value codec 与 shared wire helpers

**文件：**

- 创建 `engine/replication/replication_value_codec.h/.cpp`
- 创建 `engine/replication/replication_wire.h/.cpp`
- 修改 `engine/replication/CMakeLists.txt`
- 创建 `tests/unit/replication/test_replication_value_codec.cpp`
- 创建 `tests/unit/replication/test_replication_wire.cpp`
- 修改 `tests/unit/replication/CMakeLists.txt`

- [ ] Step 1: value codec API

```cpp
[[nodiscard]] auto GetReplicationWireSize(core::PropertyType type,
                                          std::uint64_t enumHash = 0)
    -> Result<std::uint32_t>;

[[nodiscard]] auto EncodePropertyValue(networking::PacketWriter& writer,
                                       const ReplicatedPropertySchema& property,
                                       const void* storageValue) -> Result<void>;

[[nodiscard]] auto DecodePropertyValue(networking::PacketReader& reader,
                                       const ReplicatedPropertySchema& property,
                                       void* outStorageValue) -> Result<void>;
```

支持：

- `PropertyType::Float3`
- `PropertyType::Quat`

其他类型返回 `Err(InvalidData)`。不要默认 `WriteBytes`。

- [ ] Step 2: value codec 测试

覆盖：

- Float3 往返。
- Quat 往返。
- Float3 golden bytes。
- Quat golden bytes。
- unsupported `Float32` / `String` 返回 Err。
- property storage size 不匹配返回 Err。

- [ ] Step 3: wire helper 测试

覆盖：

- `WriteHeader` + `ReadHeader` roundtrip。
- unknown packet kind 返回 Err。
- version mismatch 返回 Err。
- `NetworkEntityId{0x11223344}` golden bytes 为 `44 33 22 11`。
- `SceneEntityId{0x0102030405060708, 0x1112131415161718}` golden bytes 固定 hi first, then lo。
- id roundtrip 强类型恢复。

- [ ] Step 4: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_value_codec
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_wire
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_replication_(value_codec|wire)"
```

---

## Task 5: `ReplicationIdMap` 与 announce

**文件：**

- 创建 `engine/replication/replication_id_map.h/.cpp`
- 创建 `engine/replication/announce.h/.cpp`
- 修改 `engine/replication/CMakeLists.txt`
- 创建 `tests/unit/replication/test_replication_id_map.cpp`
- 创建 `tests/unit/replication/test_announce.cpp`
- 修改 `tests/unit/replication/CMakeLists.txt`

- [ ] Step 1: `ReplicationIdMap` API

```cpp
class ReplicationIdMap {
public:
    [[nodiscard]] auto Allocate(ecs::EntityHandle entity)
        -> Result<networking::NetworkEntityId>;
    [[nodiscard]] auto Insert(networking::NetworkEntityId networkId,
                              ecs::EntityHandle entity) -> Result<void>;
    [[nodiscard]] auto Resolve(networking::NetworkEntityId networkId) const
        -> Result<ecs::EntityHandle>;
    [[nodiscard]] auto Resolve(ecs::EntityHandle entity) const
        -> Result<networking::NetworkEntityId>;
    [[nodiscard]] auto Contains(networking::NetworkEntityId networkId) const noexcept -> bool;
    void Clear() noexcept;
};
```

要求：

- allocator 从 1 开始，0 永远 invalid。
- duplicate network id 或 duplicate entity 返回 `AlreadyExists`。
- resolve missing 返回 `EntityNotFound`。
- 不存 `SceneEntityId`。

- [ ] Step 2: id map 测试

覆盖：

- 分配从 1 开始。
- 双向 resolve。
- duplicate network id / entity 返回 Err。
- missing resolve 返回 `EntityNotFound`。
- `Clear()` 清空双向映射但 allocator 是否重置必须明确：本试点可重置为 1，测试锁定。

- [ ] Step 3: announce API

```cpp
struct AnnounceEntry {
    networking::NetworkEntityId networkId;
    core::SceneEntityId sceneId;
};

[[nodiscard]] auto EncodeAnnounce(std::span<const AnnounceEntry> entries)
    -> Result<std::vector<std::byte>>;
[[nodiscard]] auto DecodeAnnounce(std::span<const std::byte> bytes)
    -> Result<std::vector<AnnounceEntry>>;
[[nodiscard]] auto ApplyAnnounce(std::span<const std::byte> bytes,
                                 scene::SceneWorld& clientSceneWorld,
                                 ReplicationIdMap& idMap) -> Result<void>;
```

- [ ] Step 4: announce 测试

覆盖：

- encode/decode roundtrip。
- golden bytes 包含 header + entry count + id fields。
- wrong packet kind 返回 Err。
- wrong version 返回 Err。
- trailing bytes 返回 Err。
- unknown `SceneEntityId` 返回 `EntityNotFound`。
- `ApplyAnnounce` 成功后 id map 可 resolve 到 client local handle。

- [ ] Step 5: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_id_map
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_announce
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_replication_(id_map|announce)"
```

---

## Task 6: snapshot envelope

**文件：**

- 创建 `engine/replication/snapshot.h/.cpp`
- 修改 `engine/replication/CMakeLists.txt`
- 创建 `tests/unit/replication/test_snapshot.cpp`
- 修改 `tests/unit/replication/CMakeLists.txt`

- [ ] Step 1: snapshot API

```cpp
struct SnapshotComponentPayload {
    std::uint64_t typeHash = 0;
    std::uint64_t schemaHash = 0;
    std::vector<std::byte> payload;
};

struct SnapshotEntityPayload {
    networking::NetworkEntityId networkId;
    std::vector<SnapshotComponentPayload> components;
};

struct SnapshotPayload {
    networking::NetworkTick tick;
    std::vector<SnapshotEntityPayload> entities;
};

[[nodiscard]] auto EncodeSnapshot(const SnapshotPayload& snapshot)
    -> Result<std::vector<std::byte>>;
[[nodiscard]] auto DecodeSnapshot(std::span<const std::byte> bytes)
    -> Result<SnapshotPayload>;
```

说明：`snapshot` 只负责 envelope 与 payloadByteCount 边界；schemaHash 是否匹配由 `ApplySnapshot`
使用本地 schema 校验。`DecodeSnapshot` 仍必须校验 packet kind/version/trailing bytes。

- [ ] Step 2: snapshot 测试

覆盖：

- roundtrip tick/entity/component/payload。
- wrong packet kind 返回 Err。
- wrong version 返回 Err。
- payloadByteCount 截断返回 Err。
- trailing bytes 返回 Err。
- empty snapshot 合法。

- [ ] Step 3: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_snapshot
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_replication_snapshot
```

---

## Task 7: capture/apply 闭环

**文件：**

- 创建 `engine/replication/capture.h/.cpp`
- 创建 `engine/replication/apply.h/.cpp`
- 修改 `engine/replication/CMakeLists.txt`
- 创建 `tests/unit/replication/test_capture_apply.cpp`
- 修改 `tests/unit/replication/CMakeLists.txt`

- [ ] Step 1: capture/apply API

```cpp
[[nodiscard]] auto CaptureSnapshot(const ecs::World& world,
                                   const ReplicationSchema& schema,
                                   const ReplicationComponentSet& componentSet,
                                   const ReplicationIdMap& idMap,
                                   networking::NetworkTick tick) -> Result<SnapshotPayload>;

[[nodiscard]] auto ApplySnapshot(std::span<const std::byte> bytes,
                                 ecs::World& clientWorld,
                                 const ReplicationSchema& schema,
                                 const ReplicationComponentSet& componentSet,
                                 const ReplicationIdMap& idMap) -> Result<void>;
```

Capture 规则：

- 迭代 `idMap` 中已知实体。若 API 需要，给 `ReplicationIdMap` 增加 `Entries()` 只读 span/vector view。
- 对每个 schema component，经 `componentSet.GetReadOnlyInstance` 取组件。
- valid entity without component 是正常情况：不为该实体写该 component block。
- unregistered typeHash 是 contract bug：Err。
- `PropertyInfo::CopyValue` 失败立即 Err。
- value codec 失败立即 Err。

Apply 规则：

- 先 `DecodeSnapshot(bytes)`。
- 对每个 entity，用 `idMap.Resolve(networkId)`；缺失返回 `EntityNotFound`。
- 对每个 component：
  - schema 缺失返回 `ComponentTypeNotFound`。
  - `schemaHash` mismatch 返回 `InvalidData`。
  - payload 解码必须刚好消耗 payload；payload 内 trailing 返回 Err。
  - 通过 `componentSet.GetMutableInstance` 取 mutable component。
  - valid entity without component 返回 `ComponentRequired`，不能 skip。client 已知 replicated entity 应具备要 apply 的组件。
  - 每个属性经 `PropertyInfo::SetRawValue` 写回。
  - 若 component type 是 `scene::Transform::StaticTypeHash()`，写完成功后调用 `scene::MarkTransformDirty(clientWorld, entity)`。
- 任一错误立即停止。

- [ ] Step 2: unit 测试

覆盖：

- Capture Transform 只包含 position + rotation payload，不含 scale。
- Apply 后 client Transform position/rotation 改变，scale 不变。
- Apply Transform 后 dirty queue 被标记；运行 `ComputeWorldTransforms` 后 `LocalToWorld` 更新。
- schemaHash mismatch 返回 Err。
- unannounced NetworkEntityId 返回 `EntityNotFound`。
- client 缺 Transform component 返回 `ComponentRequired`。
- unsupported property type 在 schema/build 或 capture 阶段返回 Err。
- apply 中 `SetRawValue` / payload 截断错误被传播。

- [ ] Step 3: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_capture_apply
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_replication_capture_apply
```

---

## Task 8: Replication ECS system 壳

**文件：**

- 创建 `engine/replication/replication_system.h/.cpp`
- 修改 `engine/replication/CMakeLists.txt`
- 创建 `tests/unit/replication/test_replication_system.cpp`
- 修改 `tests/unit/replication/CMakeLists.txt`

- [ ] Step 1: system API

`replication_system.h` 暴露两个薄壳：

```cpp
class ReplicationCaptureSystem final : public ecs::System {
public:
    ReplicationCaptureSystem(ecs::World& world,
                             const ReplicationSchema& schema,
                             const ReplicationComponentSet& componentSet,
                             const ReplicationIdMap& idMap,
                             networking::LoopbackTransport& transport);

    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> ecs::SystemAccess override;
    [[nodiscard]] auto LastError() const -> Result<void> override;
};

class ReplicationApplySystem final : public ecs::System {
public:
    ReplicationApplySystem(ecs::World& world,
                           const ReplicationSchema& schema,
                           const ReplicationComponentSet& componentSet,
                           const ReplicationIdMap& idMap,
                           networking::LoopbackTransport& transport);

    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> ecs::SystemAccess override;
    [[nodiscard]] auto LastError() const -> Result<void> override;
};
```

说明：

- capture/apply 自由函数签名不变；system 壳只负责从 ECS 读取 tick、调用自由函数、驱动 transport。
- `LoopbackTransport`、schema、componentSet、idMap 都是构造期借用成员，不是 ECS resource。
- `LastError()` 保存并返回 `OnUpdate()` 中第一个错误；每次 `OnUpdate()` 开始前重置为 `Ok()`。

- [ ] Step 2: tick 来源

`ReplicationCaptureSystem::OnUpdate()` 必须：

1. `world_.GetSingleton<time::SimulationStep>()`。
2. 从 singleton 读取 `tick`。
3. 调 `CaptureSnapshot(..., tick)`。
4. `EncodeSnapshot` 后经 `transport.Send(bytes)`。

缺失 `SimulationStep` 必须进入 `LastError()`，不能用 `0` 或测试参数 fallback。

`ReplicationApplySystem::OnUpdate()` 不手喂 tick；它只 `Poll()` transport，若无 packet 则 `Ok()` 返回。
收到 packet 后调 `ApplySnapshot(bytes, ...)`。本 pilot 的 apply side 不消费 tick、dt 或 interpolation state，
因此不能声明 `ReadsResource<time::SimulationStep>()`；不要从外部构造参数传 tick。

- [ ] Step 3: DeclareAccess

`DeclareAccess()` 只声明 ECS 状态：

- capture: `Reads<scene::Transform>()`，`ReadsResource<time::SimulationStep>()`。
- apply: `Writes<scene::Transform>()`，并声明 dirty queue 对应访问（按当前 `TransformDirtyQueue` 的 ECS 类型实际落点填写）。
- 两个 system 都设置 `requiresSyncPoint = true` 与 `mainThreadOnly = true`，因为 transport `Send`/`Poll`
  是 world 外部副作用。

禁止：

- 把 `LoopbackTransport` 写进 `ReadsResource<>` / `WritesResource<>`。
- 用 `requiresSyncPoint` / `mainThreadOnly` 代替 ordering。capture 必须注册在 host integrator 之后的 stage
  或由 Stage/DAG 明确保证顺序。

- [ ] Step 4: unit 测试

覆盖：

- capture `DeclareAccess()` 包含 Transform 与 SimulationStep 访问；apply `DeclareAccess()` 包含
  Transform/dirty 写访问且不包含 SimulationStep；两者都不包含 transport 伪 resource。
- capture system 缺失 `SimulationStep` 时 `LastError()` 为 Err。
- capture system 从 `SimulationStep.tick` 写入 snapshot tick；测试不能手传 tick。
- apply system 空队列 `Poll()` 为 Ok。
- apply system 收到 snapshot 后调用 apply 并标 dirty。

- [ ] Step 5: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_system
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_replication_system
```

---

## Task 9: loopback 端到端集成测试

**文件：**

- 创建 `tests/integration/replication/CMakeLists.txt`
- 修改 `tests/integration/CMakeLists.txt`
- 创建 `tests/integration/replication/test_replication_loopback_e2e.cpp`

- [ ] Step 1: integration CMake

`tests/integration/CMakeLists.txt` 添加：

```cmake
add_subdirectory(replication)
```

`tests/integration/replication/CMakeLists.txt`：

```cmake
duct_add_gtest(duct_test_replication_loopback_e2e
    SOURCES test_replication_loopback_e2e.cpp
    LIBS
    duct_core
    duct_ecs
    duct_scene
    duct_networking
    duct_replication
    LABELS "integration;replication"
)
```

- [ ] Step 2: e2e 测试装置

测试必须：

1. 建 host `ecs::World` + `SceneWorld`。
2. 建 client `ecs::World` + `SceneWorld`。
3. 两端用同一个非 null `SceneEntityId` 创建实体：`CreateEntityWithId(sameId)`。
4. 两端都注册 Transform reflection。
5. 两端都创建 `ReplicationComponentSet` 并 `RegisterReplicatedComponent<scene::Transform>()`。
6. 两端分别 `BuildReplicationSchema`。
7. host 创建 `ReplicationIdMap`，为 host entity 分配 `NetworkEntityId`。
8. host `EncodeAnnounce` → `LoopbackTransport.Send`。
9. client `Poll` → `ApplyAnnounce`，填 client `ReplicationIdMap`。
10. host 创建 `VelocityIntegrator` 与 `ReplicationCaptureSystem`，注册进 host `ecs::SimulationDomain`。
11. client 创建 `ReplicationApplySystem`，注册进 client `ecs::SimulationDomain`。
12. 两个 domain 都 `Build()` 成功。
13. host 添加/设置 `Velocity`，调用 `hostDomain.Step(fixedDt, tick)`；tick 必须由 domain 发布到
    `SimulationStep`，capture system 从 singleton 读取。
14. client 调用 `clientDomain.Step(fixedDt, tick)`；apply system 从 transport `Poll()` 并 apply。
15. client 运行 `ComputeWorldTransforms`。
16. 断言 client Transform/LocalToWorld 反映 host 位移。

严禁：

- 直接给 client id map `Insert`。client 映射必须来自经 transport 收到的 announce。
- 跳过 `LoopbackTransport` 直接传 bytes 给 apply。
- 裸调 `VelocityIntegrator::OnUpdate()` / `CaptureSnapshot()` / `ApplySnapshot()` 替代 domain step。
- 在测试里手动写 `SimulationStep.tick` 替代 `SimulationDomain::Step()`。

- [ ] Step 3: e2e 负向子用例

同一个测试文件添加：

- 跳过 announce，直接发 snapshot，`ApplySnapshot` 返回 `EntityNotFound`。
- announce 使用未知 `SceneEntityId`，`ApplyAnnounce` 返回 `EntityNotFound`。

- [ ] Step 4: 定向验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_replication_loopback_e2e
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_replication_loopback_e2e
```

---

## Task 10: 文档同步与 archmap

**文件：**

- 修改 `docs/architecture/05-infrastructure/26-networking.md`
- 修改 `docs/architecture/CODEBASE_REALITY.md`
- 修改 `docs/architecture/IMPLEMENTATION_STATUS.md`
- 生成 `docs/architecture/MAP.md`
- 生成 `docs/architecture/architecture.json`
- 生成 `docs/architecture/05-infrastructure/module-registry.md`

- [ ] Step 1: 更新 networking 主文档 prose 状态表

`26-networking.md` 顶部实现状态表中把 replication 行改为：

```md
| Replication / Delta / 快照 | 🟡 N2 pilot：`duct_replication` 已落地 reflection-driven snapshot + announce，经 loopback 验证身份重对账与 Transform host→client 同步；delta/session/prediction/interest management 仍 deferred |
```

不要改 `networking` front-matter；`duct_networking` 仍只依赖 `core`。

- [ ] Step 2: 更新 CODEBASE_REALITY

同步：

- L12 列表增加/说明 `replication`。
- networking 行不要再说 replication 完全未实现。
- 已实现但会继续承重的缺口中，把 “Networking replication pilot” 改为已落地 N2 pilot，并列出后续仍缺 delta/session/real transport。

- [ ] Step 3: 更新 IMPLEMENTATION_STATUS

Networking Foundation 行改为：

- `duct_networking` 仍是 N0+N1 foundation。
- `duct_replication` 是独立 N2 pilot，消费 networking codec/loopback。
- 未实现项继续列 socket/session/RPC/prediction/interest management。

- [ ] Step 4: archmap 流程

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
pytest tools/archmap/tests
git diff --check
```

若 `archmap` console script 已可用，可用：

```powershell
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

---

## 总体验证

最终至少运行：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
pytest tools/archmap/tests
git diff --check
```

如果只跑定向测试就停，必须在交付说明中列出未跑完整验证的原因。

---

## Stop Conditions

遇到以下情况停止并回报，不要用 fallback 跑通：

- D0 的 `SimulationDomain` 尚未落地，执行者想绕过它继续裸调 capture/apply。
- 想把 `LoopbackTransport` 假装成 ECS resource 写进 `DeclareAccess()`。
- 想从测试或构造参数手喂 replication tick，而不是读取 `SimulationStep` singleton。
- 为了 e2e 方便想手填 client `ReplicationIdMap`。
- 想用 `std::hash` 生成 schemaHash。
- 想把 offset/size/属性名写上 wire 来绕过 schema 对齐。
- 想对组件或 id 做 raw `memcpy` / `WriteBytes(sizeof(T))`。
- `BuildReplicationSchema` 发现 missing registration，但实现者想 warn 后 skip。
- `ApplySnapshot` 遇到缺组件、缺映射、schema mismatch，但实现者想 skip 后继续。
- 需要真实 socket/session/spawn/despawn 才能继续。

---

## Commit slicing 建议

1. `feat(replication): add module skeleton and replicated transform metadata`
2. `feat(replication): add schema and component registration set`
3. `feat(replication): add wire codecs and announce mapping`
4. `feat(replication): add snapshot capture and apply`
5. `feat(replication): add simulation-domain system wrappers`
6. `test(replication): add loopback replication e2e`
7. `docs(replication): document N2 replication pilot`

每个提交都应能通过对应定向测试；最后一个提交跑总体验证。
