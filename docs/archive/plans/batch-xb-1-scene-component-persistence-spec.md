<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-xb-1 — Scene Component Persistence（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-08-17
> Status: **complete**（文件唯一性按 Decision A 收口为 `(entity, typeHash)`，schemaVersion 不参与唯一性；§12 已按 §10 过滤测试勾选。）
> 上游：[extension-boundary-convergence-plan.md](extension-boundary-convergence-plan.md) §3.1 / §3.1.3 / §7.1 裁决 C
> 事实基线：`codex/editor-ui-preview@b226d3af`
> 语言：中文
> 约束：`AGENTS.md`；`docs/engineering/project-coding-overrides.md` OVR-005 / OVR-007 / OVR-009 / OVR-010
> 相关方向锚：[batch-rf-17-plugin-runtime-render-extensions-spec.md](../../plans/batch-rf-17-plugin-runtime-render-extensions-spec.md)（实现已推迟；本批次不建 plugin）
>
> **本批次只收口 scene 组件持久化。** 不做 pane 注册表、不做 `ITransport`、不新建 engine
> 静态库、不实现 `DeleteEntityCommand`、不发明 Inspector 控件。

---

## 0. 范围

### 0.1 范围内

- 把 `.ductscene` 从并行占位分段（v5）改成自描述组件记录（v6）。
- 一次性破坏性版本跃迁：`kSceneVersion = 6`。不提供 v5→v6 migration。
- `SceneSerializer::Load` 改为携带 typed 诊断的成功载荷；未知组件按裁决 C 无损直通。
- 点名未知 payload 的唯一 owner，并让 `SceneDocument` / `EditorSceneDocument` 走同一条写回路径。
- 显式 persistable / transient / forbidden 分类；禁止再靠“没写就是不存”。
- Inspector 最小标示：只用已有 identity `status` 字段，不新增控件。
- `SceneWorld::DestroyEntity` 必须丢掉被删子树的 unknown payload（写回正确性，不是 Delete 命令）。
- 更新把 Scene v5 写成当前合同的架构文档与测试夹具。

### 0.2 范围外

- ❌ 新 engine 静态库 / `engine/plugin/**`（OVR-005）。
- ❌ pane / workspace / `ITransport` / `EngineContext` 加宽（OVR-009）。
- ❌ 动态加载、DLL host、C ABI（OVR-010）。
- ❌ v5 文件继续打开；不做 compatibility reader。
- ❌ `DeleteEntityCommand`、任意组件 ECS 快照、Hierarchy Delete 产品入口。
- ❌ Prefab / override / save-delta / sibling order 跨文件稳定。
- ❌ 给 `Name` / `Tag` / `Parent` 补 `DUCT_REFLECT`。
- ❌ 把 `CameraComponent` 收进 persistable 白名单。
- ❌ 新 Inspector section、badge、modal、色板；OVR-007 未裁定的视觉。
- ❌ 生产代码出现 `V3` / `Legacy` / `Compat` / `NewXxx`。

---

## 1. 执行协议

### 1.1 必读（按序）

1. `AGENTS.md` — 真实入口、owner、禁止 silent fallback、禁止捷径身份。
2. `docs/architecture/CODEBASE_REALITY.md` — scene / editor-documents 的 real-vs-planned。
3. 本文件全文。冲突时以本文件为准，并回写上游计划。
4. `docs/plans/extension-boundary-convergence-plan.md` §3.1、§3.1.3、§7.1。
5. `docs/architecture/02-systems/05-scene-world.md`、`docs/architecture/01-core/14-serialization.md`、
   `docs/architecture/04-editor/editor-documents.md`。
6. `docs/engineering/project-coding-overrides.md` OVR-005 / OVR-007 / OVR-009 / OVR-010。
7. 现状核对（只读，改代码前再对一次 HEAD）：
   - `engine/scene/scene_serializer.h` / `.cpp`（现 `Load` = `Result<void>`，`kSceneVersion = 5`）
   - `engine/scene/scene_world.h` / `.cpp`（`DestroyEntity`、index rebuild）
   - `engine/ui/editor_documents/scene_document.cpp`（`serializer_->Save(*world_)`）
   - `editor-app/app/workbench/document/editor_scene_document_source.cpp`（同一 `Save(*sceneWorld)`）
   - `editor-app/app/workbench/document/editor_scene_document_controller.cpp`（`GetWorld() = move`）
   - `editor-app/app/workbench/document/editor_scene_binding.cpp`
   - `editor-app/app/product/projection/editor_inspector_projector.cpp`（`identityStatus_ = "Editable"`）
   - `engine/ui/editor_framework/editor_reflection_context.cpp`（只注册 Transform + Camera）
   - `engine/tools/editor_project/project_template.cpp`（`BuildDefaultSceneBlob`）
   - `tests/unit/scene/test_scene_serializer.cpp`

### 1.2 完成后报告

- 被改文件清单（serializer / SceneWorld / 产品入口 / Inspector 投影 / 模板 / 文档 / 测试）。
- 声明：无新 `add_library`；documents 层无第二份组件白名单；无 v5 reader。
- §12 验收清单逐条勾选，并写明用来证明的测试名。

---

## 2. 当前仓库事实（`b226d3af`）

这些是写本 spec 时核对过的事实。实现前若 HEAD 漂移，先更新本节再改代码。

| 事实 | 位置 |
|------|------|
| 格式 `SCN0` + `kSceneVersion = 5`，版本必须精确相等 | `scene_serializer.cpp` |
| MeshRenderer / DirectionalLight / Environment 按实体写默认占位 | 同文件 `Write a default MeshRenderer placeholder...` |
| metadata flag 未知名位 → Load `Err` | `~kKnownMetadataFlags` |
| `Load` = `Result<void>`，`Save` = `Result<vector<byte>>` | `scene_serializer.h` |
| Load 要求空 World；失败必须留下空 World | 现有测试 `FailedLoadLeavesWorldEmpty` |
| 无 unknown 袋；World 不能按 typeHash 枚举任意组件 | `engine/ecs/world.h` 只有模板 `HasComponent<T>` |
| `SceneDocument` / `EditorSceneDocument` 都只 `serializer.Save(*SceneWorld)` | documents + `editor_scene_document_source.cpp` |
| `OpenScene` 先 Load 进临时 `SceneWorld`，再 `desc_.sceneWorld->GetWorld() = move` | `editor_scene_document_controller.cpp` |
| 产品 serializer 用 `EditorReflectionContext::Types()` 构造 | `editor_domain_session.cpp` |
| 该 TypeRegistry 含 `Transform` + `CameraComponent` | `editor_reflection_context.cpp` |
| 编辑器相机是 session state，故意不铸 `CameraComponent` | `editor_viewport_camera.h`；产品 viewport = `ExternalSceneCameraView` |
| `CameraComponent` 有 `DUCT_REFLECT`，可 BinaryWriter 往返，但不进 SceneSerializer | `engine/camera/camera_component.*` |
| `Velocity` 无 `DUCT_REFLECT`，注释写明不序列化；`AddComponent<Velocity>` 只在 `tests/` | `velocity.h` |
| `Name` / `Tag` / `Parent` / `Children` 无反射；Parent 只落盘为 parent `SceneEntityId` | `name_tag.h` / `hierarchy.h` |
| `LocalToWorld` / `TransformDirty` / `RenderVisibility` / `SceneCameraView` / `SceneViewport` 是 runtime | 各 component 头 |
| Inspector 只投影 TypeRegistry 里已注册且实体上存在的组件；`identityStatus_` 恒为 `"Editable"` | `editor_inspector_projector.cpp` |
| 模板空场景 = `serializer.Save(空 SceneWorld)` | `project_template.cpp` `BuildDefaultSceneBlob` |
| `DeleteEntityCommand` 因固定白名单整场景 dump 被挡住 | `editor-documents.md` |
| `duct_camera` 已 PRIVATE 链 `duct_scene` | `engine/camera/CMakeLists.txt` |

### 2.1 真实产品入口（本批次必须闭合）

```text
打开项目默认场景 / File→Open Scene / File→Save / 从模板建项目
  → editor-app binding / EditorSceneDocument / SceneDocument
     / CreateProjectFromTemplate
  → SceneSerializer::Load / Save
  → SceneWorld + ECS World（含本批次的 unknown store）
  → Inspector 投影 identity.status
```

改 serializer 文件但产品 `Load` 仍当 `Result<void>`、Save 仍读不到 unknown 袋、Inspector
仍恒为 `"Editable"`，等于没做 XB-1。

---

## 3. 写死的七条合同（对应计划 §3.1.3）

### 3.1 Load 返回类型与诊断回产品层

```cpp
namespace duct::scene {

struct UnknownComponentReport {
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;
    std::uint32_t count = 0;
    std::vector<duct::core::SceneEntityId> entities{};
};

struct SceneLoadReport {
    std::uint32_t entityCount = 0;
    std::vector<UnknownComponentReport> unknownComponents{};

    [[nodiscard]] auto HasUnknownComponents() const noexcept -> bool {
        return !unknownComponents.empty();
    }
};

class SceneSerializer {
public:
    explicit SceneSerializer(duct::core::TypeRegistry& registry);

    [[nodiscard]] auto Save(const SceneWorld& sceneWorld) const
        -> duct::Result<std::vector<std::byte>>;
    [[nodiscard]] auto Load(SceneWorld& sceneWorld, std::span<const std::byte> data) const
        -> duct::Result<SceneLoadReport>;
};

} // namespace duct::scene
```

硬规则：

1. 带未知组件的合法 v6 文件必须 `IsOk()`。禁止再为“当前 build 不认识的组件 typeHash”返回 `Err`。
2. 每个未知 `(typeHash, schemaVersion)` 聚合成一条 `UnknownComponentReport`；`entities` 去重、顺序稳定（按 identity table 首次出现序）。
3. 格式错误、CRC 失败、版本不等于 6、空 World 约束失败、null/重复 `SceneEntityId`、截断、未知 **envelope** flag —— 仍是 `Err`。C 不放松格式门。
4. `OpenProjectDefaultScene` / `OpenEditorStartupScene` 改为 `Result<SceneLoadReport>`（无磁盘文件的空启动返回默认空 report，仍 `Ok`）。
5. `OpenSceneDocumentResult` 在 `Opened` 时必须带上同一次 `SceneLoadReport`。取消/未打开时 report 保持默认空。
6. 产品调用方不得把 report 丢在地上：至少 `DUCT_LOG` 一条带 typeHash / schemaVersion / count 的显式记录。禁止只打 log 却把 `Load` 缩回 `Result<void>`。
7. Inspector 的数据源是 §3.2 的 store，不是这份 report 的副本。report 是加载瞬间的 Result 载荷。

现有 `Result<void> Load` 签名删除。全仓同步。不要留 overload 当兼容层。

### 3.2 未知 payload 的 owner

**逻辑 owner：`SceneWorld`。** 唯一允许查询/改 unknown payload 的公共 API 在 `SceneWorld`。

**物理存储：ECS `World` 单例 `SceneUnknownComponentStore`。** `SceneWorld` 构造时安装，与现有 `TransformDirtyQueue` 同构：协议归 `SceneWorld`，字节跟 `World` 走。

必须这样选的仓库证据：`EditorSceneDocumentController::OpenScene` 只移动 `World`，不移动 `SceneWorld` 成员。若袋子只活在 `SceneWorld` 字段里，当前产品换场景路径会静默丢掉 opaque——那是 C 的反面。禁止把“再加一次手工 transfer”当成最终设计；要让现有 World-assign 自动保真。

禁止：

- documents / binding / projector 自建第二份袋
- serializer 函数内的临时 `unordered_map` 当会话期末袋
- 把 opaque 塞进某个实体上的伪组件来“骗过”ECS

`SceneWorld` 最低公共 API（名字可微调，语义不行）：

```cpp
[[nodiscard]] auto HasUnknownComponents(duct::core::SceneEntityId id) const -> bool;
[[nodiscard]] auto GetUnknownComponents(duct::core::SceneEntityId id) const
    -> std::vector<UnknownComponentRecord>; // 拷贝或小型 view，禁止返回悬空
```

`UnknownComponentRecord` 至少含 `typeHash`、`schemaVersion`、`payload` 的只读视图。payload 字节与文件中完全一致。

`DestroyEntity` 在销毁子树前，按这些实体的 `SceneEntityId` 从 store 删除记录。漏删则 Save 会写出幽灵实体的组件，或对着已删 id 写回——均为 `Err` 级合同破坏。

`RebuildIndices` 不得清空 store。它只重建 `SceneEntityId` / tag 索引。Load 失败回滚后 World 必须空、store 必须空。

缺 store 的 World：`Save` / `Load` / `DestroyEntity` 视为 scene runtime mis-wire，返回 `Err`，debug/development 可断言。禁止静默 `Ensure` 出空袋假装从来没有未知组件。

### 3.3 Save 从同一 owner 写回

`Save(const SceneWorld&)` 的写回集合 = 当前 persistable 实例 ∪ 该 `SceneWorld` 背后 store 里的全部 unknown 记录。

- `SceneDocument::Save` 与 `SaveSceneDocument` 继续只调用 `serializer.Save(*sceneWorld)`。禁止在 documents / editor-app 再读一遍组件表。
- 未知记录按 `typeHash + schemaVersion + 原始 payload` 原样写出。禁止重解释、禁止丢 trailing 字节、禁止按当前 schema“升级”。
- `(SceneEntityId, typeHash)` 在一份文件里最多一次。`schemaVersion` **不是**唯一性的一部分。同一 typeHash、不同 schemaVersion 是 Load `Err`，不是“当前实例 + 旧 schema 双写”。store 与 persistable 不得对同一对重复写；当前 typed 实例与同 typeHash 的 unknown 并存时 Save `Err`。
- store 里若出现当前 World 已不存在的 `SceneEntityId` → `Save` `Err`（索引/销毁协议破了）。
- 两条文档路径必须在测试里共用同一 serializer 合同，而不是各写各的。

### 3.4 Inspector 最小标示

只用已有 `EditorInspectorIdentityModel.status`。

| 选中实体 | `identityStatus_` |
|----------|-------------------|
| 无 unknown 记录 | `"Editable"`（保持现状） |
| 有 ≥1 条 unknown 记录 | `"Has unknown components"` |

硬规则：

- `locked` 仍为 `false`。C 不是整文档只读，也不是锁实体。
- 不新增 section、row variant、badge、色、icon、modal。
- 不把 unknown payload 投成可编辑属性。
- 投影从 `SceneWorld::HasUnknownComponents(selectedId)` 读取，不读过期的 binding report。
- 文案是数据字段内容，不是新控件家族；任何进一步视觉必须另走 OVR-007，不在 XB-1。

### 3.5 一次性版本跃迁

- 公共常量放到 `scene_serializer.h`：`inline constexpr std::uint32_t kSceneFormatVersion = 6;`
- magic 仍为 `0x304E4353`（`SCN0`）。
- `version != 6` → `ErrorCode::SchemaVersionMismatch`。包括 5 和未来的 7。
- 仓库内不保留 v5 reader 分支，不写 `if (version == 5)`。
- 已有 `.ductscene` 打不开是**接受的破坏**。模板 / 空场景 / 测试 blob 全部用新 `Save` 重建。
- 禁止在生产标识符里用 `V6` / `Legacy` / `Compat` 当类型名。版本就是整数 `6`。

### 3.6 未登记 reflected 组件

三个不相交集合：

| 集合 | 成员（XB-1 冻结） | Save | Load |
|------|-------------------|------|------|
| **Persistable** | `Transform`（每个 identity 实体必须有）、`MeshRenderer`、`DirectionalLight`、`EnvironmentComponent` | 有则写记录 | 认识则 `AddComponent` |
| **Envelope**（不是组件记录） | `SceneEntityId` 表、`Parent`→parent id、`Name`、`Tag` | 仍走 metadata | 仍走 metadata |
| **Runtime-only**（无反射或非权威） | `LocalToWorld`、`TransformDirty`、`TransformDirtyQueue`、`Children`、`Velocity`、`RenderVisibility`、`SceneCameraView`、`SceneViewport` | 忽略 | 不读 |
| **Forbidden if present** | `CameraComponent` | 实体上存在 → `Err` | 若文件里出现其 typeHash：按 **unknown** 直通（当前 persistable 表不认识它） |

分类表是显式登记，不是“serializer 没 include 就不算”。

Save 开始时：

1. 对 `TypeRegistry` 里每一个 `ComponentTypeDesc`：若不在分类表中 → `Err`（合同洞，哪怕没有任何实体拥有它）。这关掉“编辑器 TypeRegistry 有 Camera、serializer 却看不见”的静默路径。
2. 对分类为 Forbidden 的类型：用登记的 type-erased `Has()` 扫所有带 `SceneId` 的实体；任一命中 → `Err`，消息含 stable type name 与至少一个 `SceneEntityId`。
3. Runtime-only 且未进 TypeRegistry 的类型（`Velocity`）保持不可见，不报错。

XB-1 **不**把 `CameraComponent` 标成 Transient。Transient = 故意跳过 = 今天的洞。产品路径不铸该组件；runtime preview 若对带 Camera 的 `SceneWorld` 走文档 Save，必须失败。

以后若要持久化相机，另开 batch 把它改登记为 Persistable，并加 codec。不在本批次预留半注册。

本批次也不做通用 ECS 组件枚举。因此：一个既无反射、又未进分类表的类型，Save 仍不可见。那是 `DeleteEntityCommand` 的前置，不是 XB-1。XB-1 只关闭**已反射差集**。

### 3.7 不新库、不第二份白名单

- 只改现有 `duct_scene`，外加产品入口 / 投影 / 模板 / 测试 / 文档。
- `duct_camera` 可调用 `duct_scene` 的分类登记 API（依赖方向已合法）。
- `SceneDocument` / `EditorSceneDocument` / binding **禁止**出现组件类型清单、flag、或 `if constexpr` 白名单。
- persistable codec 只住在 `engine/scene/**`。

---

## 4. 格式合同（v6）

小端。主机必须 little-endian（保留现有 `static_assert`）。

```text
u32  magic                  # 0x304E4353 "SCN0"
u32  version                # 6
u32  entityCount

# identity table，record 序只是布局，不是身份
SceneEntityId[entityCount]  # 每条 hi u64 + lo u64；禁止 Null；禁止重复

u32  metadataSize
u8   metadata[metadataSize] # 见 4.1

u32  recordCount
ComponentRecord[recordCount]
# 文件必须在最后一条 record 后结束；多余 trailing bytes → Err
```

### 4.1 metadata envelope

只表达 Hierarchy / Name / Tag。**不再**为 MeshRenderer / Light / Environment 留 presence flag。

每个实体按 identity table 顺序：

```text
u8   flags          # bit0 HasParent, bit1 HasName, bit2 HasTag
                    # 其它位必须为 0，否则 Err（这是 envelope，不是组件扩展点）
if HasParent: SceneEntityId parent
if HasName:   u32 byteLen + utf8 bytes
if HasTag:    u32 byteLen + utf8 bytes
```

`metadataSize` 必须恰好覆盖上述流。短/长都是 `Err`。

Sibling order 仍不落盘。Load 用现有 `SetParent` 重建，不承诺 `Children` 次序。

### 4.2 ComponentRecord

```text
SceneEntityId entity        # 必须已在 identity table
u64  typeHash               # StableTypeHash(stable name)
u32  schemaVersion          # 写入时的 ComponentTypeDesc.schemaVersion
u32  payloadSize
u32  payloadCrc             # CRC-32/ISO-HDLC，覆盖 payload 字节（与 BinaryWriter 同一算法）
u8   payload[payloadSize]   # 见 4.3
```

约束：

- `entity` 必须能在 identity table 查到。
- 同一 `(entity, typeHash)` 不得出现两次（与 schemaVersion 无关）。
- 每个 identity 实体必须恰好有一条 `Transform` 记录（按 typeHash 计，含 schema-mismatch）。缺或多 → `Err`。仅有一条 mismatch Transform 时 Load 可成功（记录进 store，`CreateEntityWithId` 仍安装当前 Transform）；随后 Save 必须 `Err`，因为会同时写出当前 Transform 与 unknown Transform。
- 可选 persistable 类型：有实例才有记录。禁止再为“没有该组件的实体”写默认占位。
- `payloadCrc` 失败 → `Err`。未知记录也走这条门：C 的“CRC 覆盖 opaque”就是它。
- `recordCount` 过大导致剩余字节不够 → `Err`，且不得先对 World 做不可回滚的半成品。现有“先校验再碰 World”的纪律保留。

### 4.3 payload

Persistable 类型的 payload 是一份 **单对象** `BinaryWriter` 文档（`kBinaryFormatVersion == 2`）：`BeginDocument` → 恰好一次 `WriteObject` → `EndDocument`。Load 时 `BinaryReader::BeginDocument` + `ValidateChecksum` + `ReadObject` + `HasReadAllObjects`。内层 checksum 与外层 `payloadCrc` 都要过。

未知 typeHash：不调用 `ReadObject`。整段 payload 原样进 store。外层 `payloadCrc` 仍必须验证。

已知 typeHash 但 `schemaVersion` 与当前 `ComponentTypeDesc.schemaVersion` 不同：

- 该实体上**没有**同 typeHash 的第二条记录时：**按未知直通**（进 store，进 report，不 `AddComponent`）。
- 该实体上已有同 typeHash 的另一条记录（例如当前 schema 的 Transform + 旧 schema 的 Transform）：Load `Err`。这不是 C 的无损直通，而是双权威。
- 禁止字段级 migration，禁止部分读取。

可选 persistable（MeshRenderer / Light / Environment）在文件里只有 mismatch 记录、没有当前 schema 记录时，与“完全不认识的类型”走同一条 C 路径。Transform 例外见 §4.2：mismatch-only Transform Load 后 Save 必须失败。

### 4.4 加类型不再加版本

登记一个新 persistable 类型（未来 RigidBody 等）：

- 不改 v6 布局；
- 不改 `SceneSerializer` 手写分段；
- 只加分类表 + codec；
- 旧文件没有该 typeHash 的记录，仍然能开。

这是本批次相对 v5 的唯一架构收益。实现若仍按类型写平行 section，视为没完成。

---

## 5. Persistable 分类表

放在 `duct_scene` 内，例如 `engine/scene/serialization/scene_component_persistence.h`。不是新 CMake target。

```cpp
enum class SceneComponentPersistence : std::uint8_t {
    Persistable,
    Forbidden,
};

struct SceneComponentPersistenceEntry {
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;
    SceneComponentPersistence persistence = SceneComponentPersistence::Persistable;
    // type-erased presence; Forbidden / Persistable 都要填
    bool (*has)(const duct::ecs::World&, duct::ecs::EntityHandle) = nullptr;
    // 仅 Persistable
    duct::Result<void> (*writePayload)(const duct::ecs::World&, duct::ecs::EntityHandle,
                                       duct::core::TypeRegistry&,
                                       std::vector<std::byte>& outPayload) = nullptr;
    duct::Result<void> (*readPayload)(duct::ecs::World&, duct::ecs::EntityHandle,
                                      duct::core::TypeRegistry&,
                                      std::span<const std::byte> payload) = nullptr;
};
```

- `SceneSerializer` 在 Save/Load 时幂等登记四个 persistable 内置类型（含它们的 `RegisterReflection`）。
- `CameraComponent` 由 `duct_camera` 提供 `RegisterCameraScenePersistence(...)`，分类为 `Forbidden`，`has` 包一层 `World::HasComponent<CameraComponent>`。
- 产品路径：`EditorReflectionContext::Create` 在登记 Camera 反射的**同一处**登记 Forbidden。漏登则 Save 因 §3.6 第 1 步对 TypeRegistry 的覆盖检查失败。
- 登记重复 typeHash 且描述不一致 → `Err`。幂等重复且一致 → `Ok`。
- 本批次不引入 `Transient` 枚举值。需要时另开 batch，避免又变成静默 skip。

`Name` / `Tag` / `Parent` 不进这张表。

---

## 6. 入口状态机与不变量

### 6.1 Load

前置：`World.GetEntityCount() == 0`，且 store 空（随空 World）。非空 → `Err`，不改 World。

成功后：

- identity 实体均经 `CreateEntityWithId`；
- Transform / 可选 persistable 已挂上；
- Parent / Name / Tag 已按现有 SceneWorld API 恢复；
- unknown / schema-mismatch 记录只在 store 里；
- `RebuildIndices` 可在 Load 末尾调用；失败则整个 Load 失败且 World+store 回到空。

失败后：实体数为 0，store 为空。允许先在临时缓冲解析完再提交，禁止边建边失败留下半场。

### 6.2 Save

前置：每个带 `Transform` 的实体都有非空唯一 `SceneId`（保留现合同）。缺 / 重复 → `Err`。

扫描顺序：identity table 按现 Save 的 `ForEachEntityWith<Transform>` 收集序。记录写出序：先按实体在 table 中的位置，再按 `typeHash` 升序。测试应对此稳定序做断言，避免 CRC/往返抖动。

### 6.3 Open / 换场景

`OpenScene` 保持“先 Load 临时 World，再 `GetWorld() = move`”可以。store 是 World 单例，所以会一起过去。实现不得改成只拷贝实体却丢掉单例。

失败回滚仍必须恢复旧 World（现有 `previousWorld` 路径），因而也恢复旧 store。

### 6.4 Destroy

`SceneWorld::DestroyEntity` 是 unknown 记录的唯一合法删除点（实体死了）。XB-1 不提供“用户删除未知组件但保留实体”的 UI。

---

## 7. 文件目标

### 7.1 必须改

| 文件 | 改什么 |
|------|--------|
| `engine/scene/scene_serializer.h` / `.cpp` | v6 格式；`Load`→`Result<SceneLoadReport>`；去掉平行占位段 |
| `engine/scene/scene_world.h` / `.cpp` | 安装 store；查询 API；`DestroyEntity` 清袋 |
| `engine/scene/serialization/scene_component_persistence.h`（+ `.cpp` 如需要） | 分类表 + 四内置 codec |
| `engine/scene/CMakeLists.txt` | 新源文件进现有 `duct_scene` |
| `engine/camera/camera_component.h` / `.cpp` | `RegisterCameraScenePersistence` |
| `engine/ui/editor_framework/editor_reflection_context.cpp` | Create 时登记 Camera Forbidden |
| `engine/ui/editor_documents/scene_document.cpp` | 只适应新 `Save`；不读组件类型 |
| `editor-app/app/workbench/document/editor_scene_binding.h` / `.cpp` | `Result<SceneLoadReport>` |
| `editor-app/app/workbench/document/editor_scene_document_controller.h` / `.cpp` | Open 结果带 report |
| `editor-app/app/workbench/document/editor_scene_document_source.cpp` | 继续 `Save(*sceneWorld)` |
| `editor-app/app/product/editor_domain_session.cpp` | 消费新 Load 返回值并 log report |
| `editor-app/app/product/projection/editor_inspector_projector.cpp` | §3.4 status |
| `engine/tools/editor_project/project_template.cpp` | 随 `Save` 产出 v6；无手写 v5 blob |
| `tests/unit/scene/test_scene_serializer.cpp` 及所有直接调用 `Load` 的测试 | 新签名 / 版本 6 / 去掉占位布局假设 |
| `tests/integration/editor/test_editor_scene_binding.cpp` 等产品入口测试 | report 贯通 |
| `docs/architecture/02-systems/05-scene-world.md` | 当前事实改为 v6 + 自描述记录 |
| `docs/architecture/01-core/14-serialization.md` | 如有 Scene v5 表述则改 |
| `docs/architecture/CODEBASE_REALITY.md` | scene 行：Serializer v6，不再写 v5 占位段 |
| `docs/architecture/04-editor/editor-documents.md` | 固定白名单 dump 的表述改为 v6；Delete 仍未交付 |
| `docs/plans/extension-boundary-convergence-plan.md` | 链到本 spec（本 PR 可先做） |

### 7.2 不准改（本批次）

- `EditorPaneKind` / `EditorWorkspaceKind` / Dock / 布局 schema
- networking / loopback transport
- `engine/ecs/world.h` 的模板查询合同（不借机做通用组件枚举）
- DGUI widget API、Inspector row variant 集合
- RF-17 / `engine/plugin/**`

---

## 8. 实现顺序

1. 在 `duct_scene` 落地 store + `SceneWorld` API + `DestroyEntity` 清袋。单测不依赖新格式。
2. 落地分类表与四个 persistable codec；Camera Forbidden 登记。
3. 重写 `SceneSerializer` 为 v6。删除 v5 平行 section / 占位 / 组件 metadata flag。
4. 改 `Load` 签名；先让 unit serializer 测试全绿。
5. 接通 binding / OpenScene / domain session / 模板。
6. Inspector `identity.status`。
7. 补 C 语义测试（§9）。
8. 改架构文档与 CODEBASE_REALITY。跑 §10 命令。

不要先改文档声称 v6 已落地。代码与测试过后再改“当前事实”。

---

## 9. 测试合同

最低集合。允许加，不允许用“间接覆盖”代替。

### 9.1 格式 / serializer（`tests/unit/scene`）

| 测试意图 | 断言 |
|----------|------|
| 空场景往返 | entityCount 0，report 无 unknown |
| 仅 Transform / Name / Tag / Parent | 值与 `SceneEntityId` 往返；无占位记录 |
| MeshRenderer / Light / Environment 混合存在 | 无组件的实体文件中无该 typeHash |
| 文件体积 | N 个仅 Transform 实体的文件不再随“已知类型数”线性膨胀到占位规模（对比：不得再出现 entityCount 条默认 MeshRenderer） |
| v5 头 / version≠6 | `SchemaVersionMismatch`，World 空 |
| 坏 magic / 截断头 / 截断 table / 截断 record | `Err`，World 空 |
| 非空 World Load | `Err` |
| 缺 `SceneId` Save | `Err` |
| 失败 Load 不留实体、不留 store | 与现 `FailedLoadLeavesWorldEmpty` 同强度 |
| 未知 typeHash 记录 | `Load` Ok；report 含 hash/version/count/id；World 无该类型组件；`Save` 字节级写回该 payload（含 trailing） |
| 已知可选 persistable 但 schemaVersion 不同、且无同 typeHash 第二条记录 | 走 unknown，Save 原样写回 |
| 同一 `(entity, typeHash)` 两条记录（含不同 schemaVersion） | Load `Err` |
| 仅有一条 mismatch Transform | Load Ok（unknown + 默认 Transform）；随后 Save `Err` |
| store 含不在 live save set 的 SceneEntityId | Save `Err` |
| 记录写出序 | identity table 序，再按 typeHash 升序 |
| payloadCrc 损坏 | `Err` |
| Transform 缺失记录 | `Err` |
| TypeRegistry 有 Camera 但未登记分类 | Save `Err` |
| 已登记 Forbidden 且实体带 `CameraComponent` | Save `Err`，不写文件 |
| `Velocity` 在实体上 | Save `Ok`，文件无 Velocity |
| `DestroyEntity` 后 Save | 不得再出现该 id 的 unknown 记录 |

### 9.2 产品入口

| 测试意图 | 断言 |
|----------|------|
| `OpenProjectDefaultScene` 打开含 unknown 的 v6 | `Ok` 且 report.HasUnknownComponents() |
| `OpenScene` 换场景 | 新 World 带 store；旧场景 unknown 不泄漏进新场景 |
| `OpenScene` 失败回滚 | 旧 World + 旧 store 恢复 |
| `SceneDocument` / `EditorSceneDocument` Save | 写回 unknown；两路径都不必、也不许认识 typeHash |
| 模板 `BuildDefaultSceneBlob` | 产出 version=6，能被当前 Load 打开 |
| Inspector 投影选中带 unknown 的实体 | `status == "Has unknown components"` |
| 选中普通实体 | `status == "Editable"` |

现有 `OpensExistingDefaultSceneWithoutEditorCameraEntity` 继续成立：默认打开路径不得铸 Camera 实体。

`FindMetadataOffset` 这类 **v5 布局刮刀** 必须删掉或按 §4 重写。禁止测试继续假设“三个定长 section + flag”。

---

## 10. 验证命令

Windows / PowerShell。优先 MSVC + Ninja。

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target `
  duct_scene duct_camera duct_editor_documents duct_editor_framework `
  duct_test_scene_serializer duct_test_scene_document `
  duct_test_editor_scene_binding duct_test_editor_scene_document_controller

.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R `
  "SceneSerializer|SceneDocument|EditorSceneBinding|EditorSceneDocument|CreateProjectFromTemplate|EditorInspector"
```

目标名以 CMake 实际 `add_test` / `add_executable` 为准；跑之前先确认，不要编造。若本机默认 preset 不可用，再退回 `debug-clangcl-vcpkg`。

文档若改了 `docs/architecture/**` front-matter：按 `AGENTS.md` 走 `archmap check` / `generate` / `check --generated`。只改 prose、不改 front-matter 则不必。

---

## 11. 文档义务

实现落地后必须把“当前事实”从 Scene v5 平行占位段改成 v6 自描述记录。至少：

- `docs/architecture/02-systems/05-scene-world.md`（含“Scene v5 固定 section”的组件注释）
- `docs/architecture/CODEBASE_REALITY.md` scene / editor-documents 行
- `docs/architecture/04-editor/editor-documents.md`（Delete 仍未交付，只改 serializer 原因描述）

计划文件保持账本，不写实现步骤。

---

## 12. 完成定义

- [x] `Load` 为 `Result<SceneLoadReport>`；含未知组件的合法文件成功返回。
  证明：`UnknownComponentLoadsAndSavesBackVerbatim`、`OpenSceneCarriesUnknownComponentLoadReport`。
- [x] 未知袋的逻辑 owner 是 `SceneWorld`，物理存储是 `World` 单例；OpenScene 的 World-assign 不丢袋。
  证明：`InstalledBySceneWorldConstruction`、`OpenSceneSwitchDoesNotLeakPreviousUnknownStore`、`OpenSceneFailureKeepsPreviousUnknownStore`。
- [x] `SceneDocument` 与 `EditorSceneDocument` 只通过 `Save(*SceneWorld)` 写回同一袋。
  证明：`SceneDocumentTest.SaveWritesUnknownComponentsBack`、`EditorSceneDocument.SaveWritesUnknownComponentsBack`。
- [x] Inspector 仅改 identity `status` 文案；无新控件。
  证明：`InspectorMarksUnknownComponentsInIdentityStatus`、`InspectorProjectsAfterSerializerLoadAndSave`。
- [x] `kSceneFormatVersion == 6`；无 v5 reader；旧文件 `SchemaVersionMismatch`。
  证明：`NonCurrentVersionReturnsSchemaMismatch`、`EditorProjectTemplate.DefaultSceneRoundTripsAsZeroEntities`。
- [x] Camera 在产品 TypeRegistry 上有 Forbidden 分类；带 Camera 的实体 Save 为 `Err`；无分类则 Save 为 `Err`。
  证明：`ForbiddenCameraComponentFailsSave`、`UnclassifiedReflectedTypeFailsSave`。
- [x] `Velocity` 仍不落盘且不报错。
  证明：`RuntimeOnlyVelocityIsIgnored`。
- [x] 无新 engine `add_library`；documents 无组件白名单。
  证明：`engine/scene` 仍只暴露既有 `duct_scene`；两条 Save 路径均为 `serializer.Save(*world)`。
- [x] `DestroyEntity` 清除子树 unknown 记录。
  证明：`DestroyEntityClearsSubtreeUnknownRecords`、`DestroyEntityRemovesUnknownRecordsFromSave`。
- [x] §9 测试全绿；§10 命令已跑。
  证明：`debug-msvc-ninja-no-benchmark` 过滤 `SceneSerializer|SceneDocument|EditorSceneBinding|EditorSceneDocument|EditorInspector|SceneUnknown|EditorScenePanel` = 101/101；另跑 `EditorProjectTemplate.DefaultSceneRoundTripsAsZeroEntities`。
- [x] 架构文档的“当前事实”已改为 v6。
  证明：`05-scene-world.md`、`CODEBASE_REALITY.md`、`editor-documents.md`、`25-save-system.md`、`identity-handles.md`、`scene-identity-prefab.md`。
- [x] 生产代码无 `V3` / `Legacy` / `Compat` / `NewXxx` 迁移名。

---

## 13. 明确不在本批次交付的后续

- Hierarchy Delete / `DeleteEntityCommand`：后续已由 CV-6 独立完成并归档。本批次只拿走
  “固定白名单整场景 dump”这块挡板中的格式部分；fail-closed 实体组件枚举由 CV-6 交付。
- `CameraComponent` 成为 persistable 场景相机。
- 通用、未登记类型的任意克隆（CV-6 只覆盖已登记 snapshot codec + accounted 集合）。
- pane / transport / plugin runtime。

---

## 14. 给实现者的禁止清单

1. 不要为了让旧 `.ductscene` 还能开而留双 reader。
2. 不要把 unknown 袋放进 document 好“少改 SceneWorld”——OpenScene 会拆穿它，或者逼出第二条 Save 路径。
3. 不要给 Camera 开 Transient 好让 preview 世界能 Save。那是把洞合法化。
4. 不要新增 Inspector section 来“显示更好”。先改 `status` 字符串。
5. 不要新建 `duct_scene_persistence` 库。
6. 不要在 serializer 里 `#include` 更多业务组件头来换一种手写分段。新类型只进分类表。
7. 不要实现 Delete UI。
