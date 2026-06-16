# Batch D — N2 网络复制试点（设计 spec）

> **面向 agent 执行者：** 本文件当前是 **设计阶段 spec**（目标 / 架构 / 设计决策 / 范围 / 接缝）。
> 经 owner 审核后，由 `superpowers:writing-plans` 在 **同一文件** 内展开为逐 Task/Step/代码的可执行计划
> （与 [`batch-b-editor-writeback-and-scene-save-spec.md`](batch-b-editor-writeback-and-scene-save-spec.md) 同形）。
>
> **本 spec 是 [`batch-a-dual-execution-domains-spec.md`](batch-a-dual-execution-domains-spec.md) 路线图中 "D" 条目的完整设计版本。**
> A（双执行域）与 B（editor writeback）是它的已落地前置。本计划还依赖
> [`batch-d0-simulation-domain-spec.md`](batch-d0-simulation-domain-spec.md)：D0 先把 fixed-step
> 调度接缝抽成 `ecs::SimulationDomain`，D 再把 replication system 壳注册进去。执行序列为
> A → B → **D0** → **D**。Project seam 另见
> [`batch-e-project-manifest-seam-spec.md`](batch-e-project-manifest-seam-spec.md)，不占用路线图里的
> C（渲染/基础设施加固）。

**目标：** 证明「从反射 `Replicated` 元数据派生复制 schema → 在 host 世界捕获快照 → 经 packet codec 编码 →
通过 loopback transport 传输 → 在 client 世界解码并 apply（含身份重对账 + dirty 协议）」这条端到端回路。
验收：host 的 `VelocityIntegrator` 推进一个实体的 `Transform`，经复制后 **client 世界的 `LocalToWorld`
反映出相同位移**。这同时复证了 A 的 dirty 协议在 client 侧也成立。

**这是 pilot，不是完整 replication 系统**（路线图原话：「经 loopback 将单个 POD 组件 host→client 同步，
证明元数据足够」）。范围严格收敛见 §范围外。

**技术栈：** C++20、EnTT-backed ECS（`duct::ecs`）、反射（`duct::core` reflection）、`duct_networking`
（loopback transport + packet codec + 强类型 net-id）、gtest（`duct_add_gtest`）、CMake。构建/测试经
`tools/run_with_watchdog.ps1` + `tools/with_msvc_env.ps1`（本地 agent 验证用 NMake preset）。

---

## 架构

**新增一个更高层模块 `engine/replication/`（CMake target `duct_replication`）。** 这是本计划最重的一笔结构决策，
理由是 **层级铁律**（AGENTS.md 非协商规则 2：永不引入反向依赖）：

- `duct_networking` 现状是纯低层库，**仅依赖 `duct_core`**（核实：`engine/networking/CMakeLists.txt:17`）。
- 复制逻辑必须读 **反射元数据**（`duct_core` 的 `TypeRegistry`）、迭代 **`ecs::World`**、调用
  **`SceneWorld::FindBySceneId`** 与 **`scene::MarkTransformDirty`**（`duct_scene`）。
- 若把这些塞进 `duct_networking`，networking 就被迫依赖 scene/ecs —— **反向依赖，违规**。

因此复制是一个 **严格位于 networking/scene/ecs/core 之上** 的新模块：

```
duct_core   ──┐
duct_ecs    ──┤
duct_scene  ──┼──▶  duct_replication   （新模块，本计划创建）
duct_networking ┘
```

`duct_replication` 依赖 `duct_networking + duct_scene + duct_ecs + duct_core`，**无反向边、无新的反向依赖**。
`duct_networking` 一行不改，保持纯低层。

> **代价（owner 已确认「哪怕现在麻烦点」）：** 这是 batch-a/batch-b 都刻意避免的 **新 archmap 模块节点**。
> 需要新建一份架构文档 `docs/architecture/.../replication.md`（模板：职责 → 依赖 → 模块划分 → 接口 → 设计决策，
> 带 archmap front-matter），并跑完整 archmap 流程（`archmap check` → `generate` → `check --generated` →
> `pytest tools/archmap/tests`）。这步 **明确列入计划**，不省。

## 组件（每个都是独立可测单元）

| 单元 | 文件 | 职责 | 依赖 |
|------|------|------|------|
| 复制 schema | `replication_schema.{h,cpp}` | 对每个**显式注册**的组件类型（见决策 9），从反射筛出 `HasHint(Replicated)` 的属性，按 `ComponentTypeDesc::properties` 的稳定顺序（当前反射宏按 `offset` 排序，见决策 2）记录 `(offset, size, PropertyType, typeHash)`。**此结构是进程内存态**，供 capture/apply 本地用 `offset/size` 读写组件 —— `offset` **不上 wire**（见决策 8）。host/client 各自从自己的反射构造，因同源同序而一致。schema **不**扫描整个 `TypeRegistry` 自动发现类型；构建期含审计（决策 9）。**永不硬编码组件列表**（项目规则）。 | `duct_core` |
| 值 codec | `replication_value_codec.{h,cpp}` | 输入是 `(PropertyType, 原始字节缓冲)`，**不直接碰组件**：capture 先用 `PropertyInfo::CopyValue` 把属性拷进 `prop.size` 字节缓冲，codec 再按 `PropertyType` 把缓冲 **重新解释并 LE 编码**（`Float3` = 3×`WriteF32`，`Quat` = 4×`WriteF32`）。decode 反之，产出 `prop.size` 字节缓冲交 `SetRawValue`。未支持类型 **显式返 `Err`** —— 不裸 `memcpy` 组件、不靠端序假设、无 silent fallback。 | `duct_core`、`duct_networking` |
| 协议头 | `replication_wire.{h,cpp}` | 所有 replication packet 共享的 wire 头（决策 10/14 的单一归属）：`enum PacketKind { Announce, Snapshot }`、`kReplicationWireVersion` 常量、`WriteHeader(PacketWriter&, PacketKind)` / `ReadHeader(PacketReader&) -> Result<PacketKind>`（校验 version，不匹配 → `Err`）。snapshot 与 announce **都依赖它**，协议头不挂在任一消息名义下。 | `duct_networking` |
| 快照 | `snapshot.{h,cpp}` | `EncodeSnapshot` / `DecodeSnapshot`，wire layout（决策 10/11）：`WriteHeader(Snapshot)`（经 `replication_wire`）→ `tick` → 实体数 → 每实体（`NetworkEntityId` + 组件数 + 每组件块）。每个**组件块** = `typeHash` + `schemaHash` + `payloadByteCount` + 值字节流。wire **不带**属性名/offset/size（两端从各自反射取同序 schema，见决策 8）。decode 错误路径：未知 `typeHash` / 本地无 schema → `Err`；`schemaHash` 不匹配 → `Err`；整包读完 `AtEnd()` 为假 → `Err`。 | `replication_wire`、schema、codec、id_map |
| announce | `announce.{h,cpp}` | `EncodeAnnounce` / `DecodeAnnounce` / `ApplyAnnounce`：连接建立时 host→client 的身份重对账控制消息（决策 12）。wire layout：`WriteHeader(Announce)`（经 `replication_wire`）→ 条目数 → 每条 `(NetworkEntityId, SceneEntityId)`，其中 `NetworkEntityId` = `WriteU32(id.Value())`、`SceneEntityId` = `WriteU64(hi)`+`WriteU64(lo)`（决策 15，全走 LE codec，禁裸 `WriteBytes(sizeof)`）。`ApplyAnnounce(bytes, clientSceneWorld, idMap)`：client 对每条用 `FindBySceneId(sceneId)` 解析本地 `EntityHandle`，写入 `idMap`。错误路径：错 `packetKind`/`wireVersion` → `Err`；未知 `SceneEntityId`（client 无此实体）→ `Err(EntityNotFound)`；trailing bytes（`AtEnd()` 假）→ `Err`。 | `replication_wire`、id_map、`duct_scene` |
| 身份重对账 | `replication_id_map.{h,cpp}` | `NetworkEntityId ↔ EntityHandle` 双向映射 + host 侧 `NetworkEntityId` 分配器。**不持 `SceneEntityId`**：sceneId 仅在 announce 时一次性经 `FindBySceneId` 解析为本地 `EntityHandle` 后即建立 net-id↔handle 映射，map 本身只存这一对（决策 7）。 | `duct_ecs`、`duct_networking` |
| 捕获 | `capture.{h,cpp}` | `CaptureSnapshot(world, componentSet, idMap) -> bytes`：host 侧读权威状态。**经 `ReplicationComponentSet`（决策 9 的领域门面，内部复用 batch B registry）按 `typeHash` 取组件 `const void*`**，再按 schema 用 `CopyValue` 读属性字节。**不**裸接 editor registry。 | schema、snapshot、id_map、`duct_ecs`、`duct_scene` |
| 应用 | `apply.{h,cpp}` | `ApplySnapshot(bytes, clientWorld, componentSet, idMap) -> Result<void>`：client 侧解码 → IdMap 解析本地 handle → **经 `ReplicationComponentSet`（决策 9）按 `typeHash` 取组件 `void*`** → `SetRawValue` → Transform 则 `MarkTransformDirty`。**不**裸接 editor registry。 | schema、snapshot、id_map、`duct_ecs`、`duct_scene` |
| Simulation system 壳 | `replication_system.{h,cpp}` | `ReplicationCaptureSystem` / `ReplicationApplySystem`：薄 `ecs::System` 包装，`OnUpdate()` 调 capture/apply 自由函数并驱动 `LoopbackTransport`，`DeclareAccess()` 只声明 ECS 状态访问；transport/schema/componentSet/idMap 通过构造期借用。D 的 e2e 必须把它们注册进 `SimulationDomain` 后 `Step()`。 | capture、apply、schema、id_map、`duct_ecs`、`duct_networking` |

> **自由函数仍是核心逻辑，但 D 同时交付薄 `ecs::System` 壳。** `CaptureSnapshot` / `ApplySnapshot`
> 保持只取 `World&`/`SceneWorld&` 等显式依赖，便于单测和复用；`ReplicationCaptureSystem` /
> `ReplicationApplySystem` 是把这些逻辑接入 `SimulationDomain` 的调度边界。D 的 e2e 不能再裸调自由函数来替代
> fixed-step domain。

## 数据流（端到端）

```dot
digraph replication_pilot {
    rankdir=TB;
    "host: 分配 NetworkEntityId\nEncodeAnnounce -> Send" [shape=box];
    "client: Poll -> ApplyAnnounce\nFindBySceneId -> 填 IdMap" [shape=box];
    "host SceneWorld" [shape=box];
    "VelocityIntegrator 推进 Transform" [shape=box];
    "CaptureSnapshot\n(schema 筛 position+rotation)" [shape=box];
    "EncodeSnapshot -> bytes" [shape=box];
    "LoopbackTransport.Send" [shape=box];
    "LoopbackTransport.Poll" [shape=box];
    "ApplySnapshot\n解码 -> IdMap 解析 handle\n-> SetRawValue -> MarkTransformDirty" [shape=box];
    "client ComputeWorldTransforms" [shape=box];
    "client LocalToWorld 反映 host 位移\n(验收断言)" [shape=doublecircle];

    // 阶段 1：一次性 announce（经 wire 重对账身份，必须先于 snapshot）
    "host: 分配 NetworkEntityId\nEncodeAnnounce -> Send" -> "client: Poll -> ApplyAnnounce\nFindBySceneId -> 填 IdMap";
    "client: Poll -> ApplyAnnounce\nFindBySceneId -> 填 IdMap" -> "host SceneWorld";

    // 阶段 2：每 tick 更新
    "host SceneWorld" -> "VelocityIntegrator 推进 Transform";
    "VelocityIntegrator 推进 Transform" -> "CaptureSnapshot\n(schema 筛 position+rotation)";
    "CaptureSnapshot\n(schema 筛 position+rotation)" -> "EncodeSnapshot -> bytes";
    "EncodeSnapshot -> bytes" -> "LoopbackTransport.Send";
    "LoopbackTransport.Send" -> "LoopbackTransport.Poll";
    "LoopbackTransport.Poll" -> "ApplySnapshot\n解码 -> IdMap 解析 handle\n-> SetRawValue -> MarkTransformDirty";
    "ApplySnapshot\n解码 -> IdMap 解析 handle\n-> SetRawValue -> MarkTransformDirty" -> "client ComputeWorldTransforms";
    "client ComputeWorldTransforms" -> "client LocalToWorld 反映 host 位移\n(验收断言)";
}
```

host 与 client 是 **两个独立的 `ecs::World` / `SceneWorld`**（同进程、loopback 连接），由集成测试装置分别扮演。
最终断言：client 跑一次 `ComputeWorldTransforms` 后，其 `LocalToWorld` 平移列等于 host 推进后的 position。

---

## 设计决策（开始前必读）

> 这些决策基于 **2026-06-16 逐行读源码核实** 的事实，不从路线图笔记推断。路线图笔记（2026-06-15，
> 见 batch-a spec §D）有 4 处已漂移，下面 §与路线图笔记的偏差 逐条列出修正。

1. **跑在自包含 host↔client 测试装置里，不接入 live game-loop，但必须经 `SimulationDomain`。**
   真实复制单元全部建在 `engine/replication/`（独立拥有、可单测、可被 runtime 接管）。测试装置（集成测试）
   建两个 `ecs::World`/`SceneWorld`、两个 `ecs::SimulationDomain`、一个真实 `LoopbackTransport`，分别扮演
   host/client，证明整条回路。**理由：** 选「硬编码进 `ApplicationRuntimeState`」会撞 A 留下的 PILOT SEAM
   警告；选「裸调自由函数」又会让 D 继续绕过已经补上的固定步调度地基。D0 已把接缝落成
   `SimulationDomain`，所以 D 的验收必须证明复制系统能作为 `ecs::System` 注册和 `Step()`，同时仍避免 GPU/窗口和
   live app 状态机带来的不稳定性。

2. **复制 schema 必须从反射派生，永不硬编码组件列表。** 这是 AGENTS.md 非协商规则 4 + 路线图对 D 的硬约束。
   schema 构造遍历 `ComponentTypeDesc::properties`（`type_registry.h:153`），筛 `prop.HasHint(Replicated)`
   （`type_registry.cpp:123-125`）。**编码顺序 = `ComponentTypeDesc::properties` 的稳定顺序，而非源码声明序：**
   核实 `DUCT_REFLECT_END()` 在注册末尾 **按 `offset` 排序** `desc.properties`（`reflection_macros.h:239-243`）。
   对 Transform 现状两者恰好一致，但 spec 以「注册后 properties 的稳定顺序」为准措辞，避免日后有人误以为 wire
   顺序来自源码声明文本。host 与 client 用 **同一份 schema 构造逻辑**，对各自注册了相同组件类型的 `TypeRegistry`
   派生出同序 schema —— wire 上只需带 `typeHash`，属性的 offset/size/type 两端各自从反射查。

3. **必须新增 `DUCT_PROPERTY_REPLICATED` 宏，并真标注 Transform。** 核实：`PropertyHints::Replicated = 1<<8`
   **已定义**（`type_registry.h:62`），但 **无便捷宏**（`reflection_macros.h` 只有通用 `DUCT_PROPERTY_WITH_HINTS`），
   且 **零组件使用它**（Transform 的 3 个属性全是裸 `DUCT_PROPERTY`，`transform.cpp:1-7`）。路线图笔记称
   「D 直接读取它，无需再落地该位」——**半对**：位存在，但 D 必须补上「component author 能真正标注」这一环。
   本计划加 `DUCT_PROPERTY_REPLICATED(field, display)`（委托 `_WITH_HINTS` 传 `Replicated`），并把 Transform 的
   **position + rotation** 标 Replicated，**scale 不标**。

4. **复制 position + rotation，不复制 scale。** 让测试能断言「schema 含 position/rotation、**不含** scale」——
   证明的是 **元数据驱动的筛选**，而非「全字段无脑发」。也更贴近真实引擎（scale 极少逐帧复制）。

5. **值 codec 显式覆盖每个 PropertyType，未支持类型返 `Err`。** `Float3` 编码为 3 个连续 `WriteF32`，`Quat` 为
   4 个 `WriteF32`（核实 `PacketWriter` 有 `WriteF32/F64`、`packet_writer.h:35-46`）。**绝不** 对组件做裸 `memcpy`
   或假设内存布局即 wire 布局 —— 那会把 host 的 padding/端序泄漏上线。本试点只需支持 `Float3` 与 `Quat`
   （Transform 所需）；其余 `PropertyType` 在 codec 里 **显式 `Err(InvalidData)`**，禁止 silent fallback。

6. **client 侧 apply 后必须 `MarkTransformDirty`。** 与 A 的接合点。核实 `ComputeWorldTransforms` 只重刷
   `TransformDirtyQueue` 里排队的实体（A spec 设计决策 2）。client 用 `SetRawValue` 写完 Transform 后，**必须** 调
   `scene::MarkTransformDirty(clientWorld, handle)`（`transform_dirty.h:24`，单一事实源），否则位移到不了
   `LocalToWorld`。这正是验收断言要守的隐藏路径。

7. **身份三角：`NetworkEntityId`（wire）↔ `SceneEntityId`（persistent）↔ `EntityHandle`（本地 runtime）。**
   核实三者都是 **互不可换的强类型**（`network_ids.h:82`、`scene_entity_id.h`、`entity_handle.h`）。
   `NetworkEntityId` 是 session 作用域，**永不替代 `SceneEntityId`**（项目规则）。`ReplicationIdMap` 持
   `NetworkEntityId ↔ EntityHandle` 双向映射；host 侧含一个从 1 起、0 保留为 invalid 的 `NetworkEntityId` 分配器
   （`kInvalidNetworkEntityId`，`network_ids.h:86`）。

8. **wire 格式契约：schema 元数据（offset/size/属性名）永不上 wire。** 这是「schema 从
   反射派生」的直接推论，也是消除「offset 到底传不传」歧义的明确裁定：`replication_schema` 结构在 **进程内存** 里
   记 `offset/size`（capture 用 `CopyValue` 按 offset 读、apply 用 `SetRawValue` 按 offset 写），但 **这些 offset
   只对本进程的内存布局有效**，host 与 client 的布局不保证一致（编译器/padding 差异），所以 **绝不能上 wire**。
   wire 上每个组件块带 `typeHash`（定位类型）+ `schemaHash` + `payloadByteCount`（决策 10/11 的诊断 header）+ 按 schema
   顺序排列的值字节流 —— 但 **不带** offset/size/属性名。两端各自从 **自己的反射** 重建
   schema，因同源（相同组件类型 + 相同 `Replicated` 标注 + properties 稳定顺序）而得到 **同序** 的属性列表，从而对齐值字节。
   值的宽度由 `PropertyType` 经 codec 决定（`Float3`=12 字节、`Quat`=16 字节），**不依赖** `prop.size`（后者是
   本地内存尺寸，可能含 padding）。

9. **显式注册是 schema 的唯一来源；ECS 访问复用 batch B 的 type-erased registry，不重造。** 反射告诉我们「类型 T 的
   哪些属性要复制」，但 **没**告诉我们「从 `World` 怎么按 `typeHash` 拿到 T 的实例指针」——核实 `world.h:74` 只有模板
   `GetComponent<T>` / `ForEachEntityWith<T...>`，无 typeHash→`void*` 的入口。若放任，执行者会为跑通测试直接写
   `world.GetComponent<Transform>()`，破坏「永不硬编码组件列表」。**解法（内部复用，对外领域门面）：** batch B 已在
   `duct_ecs` 落地 `ecs::ComponentInspectorRegistry`（读，`GetInstance(const World&, EntityHandle, typeHash) ->
   ComponentInstanceView{const void*}`）与 `ecs::ComponentEditorRegistry`（写，`void*`），二者已具备所需 fail-fast 契约：
   **未注册 typeHash → `Err(ComponentTypeNotFound)`，绝不 skip**。但 reviewer 正确指出：这两个 registry 的 ownership
   语义在 **editor 边界**（命名、注释、架构文档 `04-ecs.md:142`、`component_editor_registry.h:29` 都讲 Inspector 路径），
   **不应** 把它们裸传进 `CaptureSnapshot`/`ApplySnapshot` 的公开签名 —— 那既泄漏 editor 语义，又无法结构性保证
   「同一注册点同时挂 accessor + 进 schema」。**故 `duct_replication` 建一个领域门面 `ReplicationComponentSet`**：
   内部 **复用** 上述两个 registry（持有实例，不重造 access 机制 —— 不违反 AGENTS 规则 8 的「禁止重复」），对外只暴露
   **replication 语义**：`RegisterReplicatedComponent<T>()` 在同一调用内 (a) 注册读+写 accessor、(b) 把 T 纳入 schema
   的待派生类型集；capture/apply 只接收 `const ReplicationComponentSet&`，经它取组件指针。该门面强制「accessor 与 schema
   同点绑定」这一 **领域不变量**，因此是规则 8 明确允许的「enforces a real domain invariant」的 wrapper，而非被禁的薄包装。

   **构建期审计（owner 要求，禁止运行期 silent fallback）：** `BuildReplicationSchema` 收尾时扫描整个 `TypeRegistry`：
   若存在 **任一组件类型带 `Replicated` 属性、却未经 `RegisterReplicatedComponent` 注册**，**返回 `Err`**（不是 warn、
   不是 skip）。这把 reviewer 指出的 footgun（作者加了 `DUCT_PROPERTY_REPLICATED` 却忘了注册组件）在 schema 构建阶段
   显式拦下，且发生在任何 wire 流量之前。审计是「显式注册为唯一来源」的守卫，**不**改变来源本身（自动发现仅用于报错，
   不用于自动纳入 schema）。

10. **最小 wire header + 解码后 `AtEnd()` 校验，让「同源同序」假设可诊断。** reviewer 正确指出「只传 typeHash + values」
    过于乐观：host/client 只要 `Replicated` 标注、属性顺序或 codec 支持集有一处漂移，client 可能错位读后续字段而非
    fail-fast。故每个 replication packet 带最小 header：(a) `packetKind`（`Announce` / `Snapshot`，否则两类消息日后混淆，
    见范围节）；(b) `replicationWireVersion`（协议版本，跨版本测试可拒绝）；(c) 每个 component 块前置 `schemaHash`
    + `payloadByteCount`。client 解码时：`packetKind`/`wireVersion` 不匹配 → `Err`；`schemaHash` 与本地反射重建的
    schema 不一致 → `Err(InvalidData)`（明确告知 schema 漂移，而非读出垃圾）；payload 长度对不上 → `Err`。
    **整包解码完成后断言 `PacketReader::AtEnd()`**（核实 `packet_reader.h:48` 已有此 API），有 trailing bytes → `Err`，
    禁止静默残留。**这不等于把 offset/name/size 上 wire**（决策 8 不变）——只是给「同源同序」加一层可诊断保护。日后加
    spawn/despawn、多组件、跨版本时 wire 格式无需重切（header 已预留 `packetKind` 与 `wireVersion`）。

11. **`schemaHash` 必须含字段稳定标识，不能只摘要 `PropertyType` 序列。** reviewer 指出的 silent-corruption 洞：
    `position` 与 `scale` **都是 `Float3`**，若一端复制 position、另一端误复制 scale，仅靠「typeHash + 有序 PropertyType」
    的 hash **可能相同**，client 会把 host 的 position 写进 scale —— 错位但 hash 一致。**故 `schemaHash` 的输入必须含**
    （按 schema 顺序，对每个被复制属性）：组件 `typeHash`、属性数量、**每个属性的稳定字段名**（核实 `PropertyInfo::name`
    存的是 `#FieldName` 字段标识符如 `"position"`，非 DisplayName，`reflection_macros.h:125`）、`PropertyType`、codec
    编码宽度（`Float3`=12 / `Quat`=16）；enum 属性额外含 `enumHash`；如需跨版本辨别再含 `property.version`。
    **绝不**含 `offset`/`size`（本地内存量，决策 8）。测试硬覆盖：**两个 `Float3` 字段选错、但 PropertyType 序列相同
    → `schemaHash` mismatch → `Err`**，锁死这条 silent-corruption 路径。

12. **announce 是经 wire 验证的可执行单元，不是散文。** 身份重对账（`SceneEntityId → EntityHandle` 经 wire）是 D 的
    **核心目标**，故必须落成独立单元 `announce.{h,cpp}`（`EncodeAnnounce`/`DecodeAnnounce`/`ApplyAnnounce`，见组件表）
    **并经 `LoopbackTransport` 真传**，而非让测试手填 `ReplicationIdMap`。reviewer 正确指出：若 announce 只存在于散文、
    e2e 直接预填 IdMap，则「身份经 wire 重对账」这一核心目标 **从未被证明**（fake coverage）。**硬约束：** 端到端集成
    测试 **必须先 `Send`/`Poll`/`ApplyAnnounce`**（client 经此填好 IdMap），**再**发 snapshot —— snapshot 的 apply
    依赖 announce 已建立的映射，缺失映射时 `ApplySnapshot` 返 `Err(EntityNotFound)`（决策 9 错误路径）。announce 复用
    决策 14 的共享协议头（`replication_wire`，`packetKind=Announce`）与 packet codec，不另立 wire 机制。

13. **`schemaHash` 算法钉死为 `duct::core::StableTypeHash`（FNV-1a 64-bit），喂 canonical ASCII 串，禁用 `std::hash`。**
    决策 11 定了 hash 的 **输入字段**，本决策定 **怎么算**，否则执行者可能用 `std::hash` 或随意拼接 —— 二者跨平台/跨运行
    **不稳定**，schemaHash 会变成隐患而非保护。核实仓库已有 `duct::core::StableTypeHash(std::string_view) -> std::uint64_t`
    （FNV-1a，`constexpr`，`engine/core/hash/stable_type_hash.h:16`）。**规则：** `schemaHash` 是 `std::uint64_t`，由
    `StableTypeHash` 对一个 **canonical ASCII 串** 求值；该串按决策 11 的字段顺序拼接，用固定分隔符（如
    `"<typeHashHex>|<fieldName>:<PropertyTypeInt>:<widthBytes>;..."`），数值一律十六进制/十进制 ASCII（**非** 原始
    LE 字节，避免端序歧义）。**禁用** `std::hash`、`std::hash` 组合、或任何随实现/运行变化的 hash。**测试：** 一条
    **golden hash 单测** 固化 Transform（position+rotation）的 schemaHash 期望值，钉死跨平台稳定性 + 防意外格式漂移。

14. **共享协议头独立成 `replication_wire.{h,cpp}`，不挂在 snapshot 名义下。** reviewer 正确指出：早稿让 announce「复用
    snapshot 的 header/codec」，把通用协议头变成 snapshot 的附属实现，日后加 spawn/despawn 消息时边界不干净。**故抽出
    最小单元** `replication_wire`：只负责 `enum class PacketKind : std::uint8_t { Announce, Snapshot }`、
    `kReplicationWireVersion` 常量、`WriteHeader(PacketWriter&, PacketKind)` 与 `ReadHeader(PacketReader&) -> Result<PacketKind>`
    （`ReadHeader` 校验 version 不匹配 → `Err`）。snapshot 与 announce **都依赖它**、对称使用，协议头有唯一归属。日后
    spawn/despawn 只需在 `PacketKind` 加枚举值 + 各自消息单元依赖同一 `replication_wire`，不动既有消息。

15. **wire 上的 id 一律走 LE codec 的具名字段写入，禁裸 `WriteBytes(sizeof(...))`。** 与决策 5（值 codec 不裸 memcpy
    组件）同源的原则，扩展到身份类型。核实 `NetworkEntityId` 是 `StrongId<…, std::uint32_t>`（`network_ids.h:82`、
    `Value()` 取值）；`SceneEntityId` 是 `TypedGuid`，内部为两个公开 `std::uint64_t hi/lo`（`typed_guid.h:12-18`，含
    `(hi, lo)` 构造）。**规则：** `NetworkEntityId` → `WriteU32(id.Value())`，decode `NetworkEntityId{reader.ReadU32()}`；
    `SceneEntityId` → `WriteU64(id.hi)` + `WriteU64(id.lo)`（固定 hi 先 lo 后），decode `SceneEntityId{hi, lo}` 强类型重构。
    全程经 `PacketWriter`/`PacketReader` 的 LE 具名 API。**禁止** `WriteBytes(reinterpret_cast … sizeof(SceneEntityId))`
    —— 那会泄漏 struct 布局/padding、依赖端序，违反 wire 独立于内存布局的原则。**测试：** announce 单测加 golden bytes，
    固化 `(NetworkEntityId, SceneEntityId)` 的确切 LE 字节序列。

16. **Replication system 壳的 tick 来自 ECS，transport 不伪装成 ECS resource。**
    `ReplicationCaptureSystem` / `ReplicationApplySystem` 通过构造函数借用
    `LoopbackTransport`、`ReplicationComponentSet`、schema、`ReplicationIdMap` 等外部对象。`OnUpdate()` 运行时从
    `SimulationStep` singleton 读取 tick，严禁测试或外部参数手喂 tick；这与「e2e 禁止手填 IdMap」同一条纪律：调度事实
    应由 domain 发布。`DeclareAccess()` 只声明 **ECS 状态**：capture 至少
    `Reads<scene::Transform>() + ReadsResource<time::SimulationStep>()`；apply 至少
    `Writes<scene::Transform>()`，并声明写 dirty queue 对应 resource/组件访问（按 D0/现有 ECS 类型实际落点填写）。
    `LoopbackTransport` 是 world 外部队列，不是 ECS singleton/resource，不能为了让 metadata 好看而写进
    `ReadsResource<>`。由于 `Send`/`Poll` 有外部副作用，两个壳都应设置 `requiresSyncPoint = true` 与
    `mainThreadOnly = true`；排序仍由 Stage 和 access/DAG 负责，不能把这两个布尔字段当成跨系统 ordering 替代品。

## 范围：仅更新 + 一次性 announce（不做 spawn/despawn）

host 与 client 各自 **已持有** SceneEntityId 已匹配的实体（测试装置在两端用 `CreateEntityWithId(同一 sceneId)`
建好）。复制分两阶段：

- **一次性 announce**（连接建立时）：host 为每个被复制实体分配 `NetworkEntityId`，发 `(NetworkEntityId, SceneEntityId)`
  对；client 用 **现有** `SceneWorld::FindBySceneId(sceneId)`（`scene_world.h:44`）解析出本地 `EntityHandle`，
  在 `ReplicationIdMap` 建立 `NetworkEntityId → EntityHandle` 映射。
- **每 tick 更新**：host 捕获快照（仅被复制属性值，按 `NetworkEntityId` 索引），client 解码后经 IdMap 解析
  本地 handle 并 apply。

这 **仍完整证明** 了三角重对账 + schema 派生 + 快照/编码/apply 回路。它 **不** 包含 client 侧实体的创建/销毁。

### spawn/despawn 接缝（本计划不建，但定调以免日后重写）

owner 要求「别埋坑、后期好维护」。关键认识：**埋坑的不是"少做 spawn"，而是"单元建得脏、日后加 spawn 得重写"。**
本计划的一次性 announce 机制，**正是 spawn 包的子集**。日后加 spawn/despawn 是 **纯追加**，下表逐项列出增量，
确保下一个 agent 一眼看到怎么接、不踩雷：

| 单元 | 本试点（update-only） | 加 spawn/despawn 时的增量 |
|------|----------------------|--------------------------|
| `NetworkEntityId` 分配器 | announce 时一次性分配 | 改为 per-spawn 调用 **同一个** 分配器 —— 接口不变 |
| `ReplicationIdMap`（双向） | 必建（本计划核心） | **不变** —— spawn 只是多调一次 `Insert` |
| client 取本地 handle | `FindBySceneId`（现有） | 加一个「缺失则 `CreateEntityWithId` 创建」分支 |
| spawn 包类型 | — | 纯新增（announce 包已是其形状：`NetworkEntityId + SceneEntityId`） |
| despawn 包类型 | — | 纯新增一个包类型 + client 调 `DestroyEntity` |
| 快照格式 | tick + 实体列表 + 值 | **不变** —— spawn/despawn 是独立的控制消息，不污染快照 |

前提是上述单元都建到工业标准（见 §架构「组件」的单元边界与独立单测）。「现在麻烦点」花在 **单元质量**
上，不是花在往试点里硬塞超范围功能（那反而违背 YAGNI 与当前 preserve & harden 阶段）。

## 范围外（不要构建）

- **会话 / 连接协商 / 角色状态机。** 测试装置显式扮演 host/client 两端，与 `duct_networking` 自身的延迟一致
  （核实：networking 无 session/peer/role 概念，是有意延迟）。
- **delta / 变更检测。** 路线图笔记把它列为「must-build」——本计划判定 **超范围**，试点做 **全量快照**（每 tick
  发全部被复制属性）。变更检测是后续 batch。
- **client → host 方向、prediction、interpolation、lag compensation。** 单向 host→client。A 已产出
  `SimulationStep.interpolationAlpha` 的生产者但无消费者；本计划同样不消费 alpha。
- **真实 socket transport（UDP/ENet/...）。** 只用现成 `LoopbackTransport`。
- **wire format 与磁盘 v4 序列化耦合。** codec **独立于** 反射持久化序列化（设计如此）。`NetworkEntityId`
  为 session 作用域，永不写盘、永不替代 `SceneEntityId`。
- **多组件类型。** 试点只复制 `Transform`。schema/codec 写成 **泛型**（按反射驱动），但只验证 Transform 这一条。

## 错误处理（禁止 silent fallback）

全程 `Result<T>`，与项目惯例一致。每条失败路径显式上抛、不静默吞：

- **schema 构建审计失败**（`TypeRegistry` 有 `Replicated` 属性的类型未经 `RegisterReplicatedComponent` 注册）→
  `Err`（决策 9，发生在任何 wire 流量之前）。
- 未注册的 `typeHash`（capture/apply 经 registry 取不到 accessor）→ `Err(ComponentTypeNotFound)`（决策 9，复用
  batch B registry 既有契约，绝不 skip）。
- `packetKind` / `replicationWireVersion` / `schemaHash` 不匹配（决策 10）→ `Err(InvalidData)`，明确告知 schema 漂移。
- 未支持的 `PropertyType`（codec 未覆盖）→ `Err(InvalidData)`。
- `ReplicationIdMap` 缺失映射（收到未 announce 的 `NetworkEntityId`）→ `Err(EntityNotFound)`。
- 截断 / 越界的 packet（`PacketReader` 事务性读已保证 cursor 不动）→ `Err` 上抛。
- 解码完成后 `PacketReader::AtEnd()` 为假（有 trailing bytes）→ `Err`（决策 10，禁止静默残留）。
- `SetRawValue` / `MarkTransformDirty` 失败 → `Err` 上抛（apply 中途失败立即停止，不继续 apply 后续实体）。

## 测试

- **每个单元独立单测**（`tests/unit/replication/`）：schema 派生（筛 Replicated、按 properties 稳定顺序、含
  position/rotation 不含 scale）、**schema 构建审计（有 Replicated 属性但未注册组件 → Err，决策 9）**、值 codec
  （`Float3`/`Quat` 往返 + 未支持类型返 Err + golden LE 字节）、snapshot 编解码往返、**wire header 校验
  （packetKind/wireVersion/schemaHash 不匹配 → Err；trailing bytes → Err，决策 10）**、**schemaHash golden 值 +
  「两 Float3 字段选错但 PropertyType 序列相同 → mismatch」（决策 11/13）**、**announce 编解码往返 + 未知 SceneEntityId
  → Err(EntityNotFound) + 错 packetKind/version/trailing → Err（决策 12）**、`ReplicationIdMap` 双向 + 分配器 +
  缺失映射返 Err、**capture/apply 经 `ReplicationComponentSet` 取未注册 typeHash → Err(ComponentTypeNotFound)**。
- **一条端到端集成测试**（`tests/integration/replication/`）：建 host+client 两个世界、两个
  `ecs::SimulationDomain` + 真实 `LoopbackTransport`。
  **阶段 1（announce，必须先做且经 wire）：** host 分配 `NetworkEntityId` → `EncodeAnnounce` → `Send` → client
  `Poll` → `ApplyAnnounce`（client 经 `FindBySceneId` 填好自己的 `ReplicationIdMap`）。**测试装置严禁手填 IdMap**——
  client 的映射只能来自经 transport 收到的 announce，否则「身份经 wire 重对账」未被证明（决策 12）。**阶段 2（更新）：**
  host domain 注册 `VelocityIntegrator` + `ReplicationCaptureSystem`，client domain 注册 `ReplicationApplySystem`；
  测试通过 `hostDomain.Step(fixedDt, tick)` 让 integrator 推进并 capture/send，通过
  `clientDomain.Step(fixedDt, tick)` poll/apply，然后 client 跑 `ComputeWorldTransforms` → 断言 client
  `LocalToWorld` 平移列 == host 位移。**负向子用例：** 跳过阶段 1 直接发 snapshot →
  `ApplySnapshot`/`ReplicationApplySystem` 返 `Err(EntityNotFound)`（证明映射确实来自 announce，而非预填）。
  无需 GPU/窗口。
- ImGui / GPU 输入注入不涉及（本计划纯逻辑）。

## 后续接缝（不建，定调）

1. **live app/game-loop wiring**：D 只在自包含 host/client 测试装置里证明 `SimulationDomain` 注册与 `Step()`。
   真正接入 runtime 的会话/角色状态机、peer lifecycle、连接协商、transport ownership 仍是后续 batch，不能在 D
   里硬塞进 `ApplicationRuntimeState`。
2. **spawn/despawn**：见上方接缝表。
3. **delta 压缩 / 多组件 / 真实 transport / 双向**：各为独立后续 batch，本计划的泛型 schema/codec、system 壳与
   `SimulationDomain` 边界为其预留。

## 文档同步（强制）

- **新建架构文档**：`docs/architecture/` 下为 `duct_replication` 新建模块文档（职责→依赖→模块划分→接口→设计决策，
  带 archmap front-matter），跑完整 archmap 流程（`archmap check` → `generate` → `check --generated` →
  `pytest tools/archmap/tests`，并重生成 `MAP.md` / `architecture.json` / `module-registry.md`）。**这是本计划
  与 batch-a/b 的关键不同 —— 它引入新模块节点，必须走 archmap。**
- **更新现实文档**：`CODEBASE_REALITY.md` / `IMPLEMENTATION_STATUS.md` 中 networking 相关条目（当前述「standalone
  island、未接入」）更新为「replication 试点已消费，端到端回路已验证」。
- **更新 networking 主架构页**：`docs/architecture/05-infrastructure/26-networking.md` 顶部实现状态表（核实 `:27` 行当前
  仍写「Replication / Delta / 快照 | 🔵 deferred」）改为反映 D：新增/改写一行说明「`duct_replication`（新模块）已落地
  N2 reflection-driven snapshot + announce 试点（经 loopback 验证身份重对账与 Transform 同步）；完整 delta / session /
  prediction / interest management 仍 deferred」。**只改 prose 状态表（blockquote），不动 front-matter** —— `duct_networking`
  仍 `depends_on: [core]`（核实 `26-networking.md` front-matter `:8`），复制层是 **独立的 `duct_replication` 模块**依赖
  networking，而非 networking 反向依赖 scene/ecs。故此项只触碰散文、不改依赖事实、不触发 archmap。若不同步此页，新模块文档
  虽存在，但 networking 主页仍写「replication deferred」，会误导后续 agent。

## 与路线图笔记的偏差（2026-06-16 核实修正）

| 路线图笔记（2026-06-15） | 核实结果 | 处理 |
|---|---|---|
| networking 「28 个测试」 | 实为 **25** | 仅记录，无影响 |
| 「`Replicated` 位已存在，D 直接读取，无需再落地该位」 | 位存在但 **无便捷宏 + 零组件使用** | D 补 `DUCT_PROPERTY_REPLICATED` + 标注 Transform（设计决策 3） |
| 「schedule 中的 replication 阶段」「snapshot 捕获、diff/变更检测」 | 原稿缺 `SimulationDomain` 地基；diff 超范围 | 先落 D0，再在测试装置里建两个 `SimulationDomain` 并注册 replication system 壳（决策 1/16）；全量快照不做 diff（范围外），但加最小 wire header + schemaHash fail-fast（决策 10） |
| 隐含「networking 已够、直接接入」 | networking 依赖 `duct_core` only，复制需 scene/ecs | 新建 `duct_replication` 高层模块，避免反向依赖（架构） |
| 隐含「reflection schema 派生即足够拿到组件」 | `world.h` 无 typeHash→`void*` 入口；batch B 已建 type-erased registry | 复用 `ComponentInspectorRegistry`/`ComponentEditorRegistry`，不重造（决策 9） |
