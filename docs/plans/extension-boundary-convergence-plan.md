# Extension Boundary Convergence Plan

> Status: **approved macro plan（2026-08-17 维护者裁决；同日按代码复核修订）**
> 立项日期：2026-08-17
> 事实基线：`codex/editor-ui-preview@b226d3af`（原基线 `88873129` 的后代；行号以本提交为准）
> Batch 前缀：`XB`（eXtension Boundary）
> 语言：中文
> 相关：[`batch-rf-17-plugin-runtime-render-extensions-spec.md`](batch-rf-17-plugin-runtime-render-extensions-spec.md)（direction anchor，实现已推迟）
> 可执行 spec：[`batch-xb-1-scene-component-persistence-spec.md`](batch-xb-1-scene-component-persistence-spec.md)（§3.1.3 七条已写死；未实现）
> 约束：`AGENTS.md` Non-Negotiable Rules；`docs/engineering/project-coding-overrides.md` OVR-002 / OVR-005 / OVR-009 / OVR-010
>
> 本文件是**问题账本 + 裁决记录**，不是执行 spec。它的产出是"哪些是硬伤、哪些只是形状不好、
> 哪些现在动了等于白动"，以及每条的裁决前提。当前只批准 `XB-1`（§3.1）；实现以该 spec 为准。
>
> 2026-08-17 修订撤回了"pane 先做 / 现在抽 `ITransport`"。语义裁决 C、OVR-009、
> RHI provider 划掉、RF-17 推迟仍然有效。

---

## 0. 一句话目标

不建插件系统。把**会随扩展恶化**的硬编码持久化清单收口，让加一种可持久化组件
不再破坏存量 scene 格式、也不再改 serializer 手写分段。其余中央清单冻结加宽，
等第二个真实实现再换成注册表。

判据一句话：**仲裁者留核心，参与者做插件。**

树内第一个实现仍要登记。本计划锁的不是"零中心表"，而是：**加类型不再改
on-disk 布局，也不再改 `SceneSerializer` 手写分段。**

### 0.1 本计划不是什么

- **不是** RF-17 Plugin Runtime。实现已推迟（理由见 §5.2）。
- **不是** 动态加载 / DLL host / ABI 契约 / 沙箱。runtime 渲染路径永久不做（OVR-010）。
- **不是** 把 `switch` 全换成注册表。多数 enum 现在换掉收益为零（见 §4）。
- **不是** 新增 engine 静态库。唯一批准的 XB batch 改现有 `duct_scene` 与 scene
  document 入口，不触发 OVR-005。app-private 不是本计划的第一落点。

---

## 1. 为什么不能"万物皆插件"

引擎里有两类东西，混在一起谈会得出错误结论。

**仲裁者**——它的价值来自"只有一个"：

| 模块 | 仲裁什么 | 为什么不能有第二个实现 |
|------|---------|---------------------|
| `frame_graph` | barrier / lifetime / aliasing | RF-00 锁定它是最终 owner。两个 barrier 决策者 = 无法定位的 GPU 竞态 |
| `gpu_runtime` / `render_residency` / `render_transient_runtime` | GPU 资源生命周期 | CODEBASE_REALITY 写的是"唯一 owner"。"唯一 owner"和"可替换实现"定义上冲突 |
| `ecs` World + `SimulationDomain` | tick 顺序、写入权 | 两个调度者 = 帧序不确定 |
| `serialization` + reflection + AssetId/ProjectId | 身份 | 身份是全局不变量，插件不能自带一套 |
| `dgui` | 唯一 native drawing boundary | OVR-004 冻结 widget 层的理由正是防止两套 UI 构建模式共存 |
| `core` / `platform` | `Result<T>` / log / VFS / math | 它不是插件，它是插件契约要用的**词汇表** |

**参与者**——它的价值来自"可以有很多个"：一个 render pass、一个导入器、一个编辑器面板。
在别人定好的规则下参与，失败被显式拒绝，不需要引擎为它降级。

### 1.1 四条判据

不要问"这功能是不是可选的"（那会得出 physics 该做插件这种错答案）。问：

1. 它的输入输出能否被一份**稳定数据契约**完整描述——而不是"把引擎的一半递给它"
2. 它是否**不**持有全局不变量、帧序、生命周期仲裁权
3. 它失败时能否被**显式拒绝**，而不需要引擎降级（对齐 Rule 3：禁止 silent fallback）
4. 它是否**不**在每帧每对象的内层循环里（虚调用 + 无法内联的代价）

### 1.2 灰色地带：physics（最容易切错的一个）

它看着完全符合插件条件（PhysX / Jolt / Bullet 可换），但它写 Transform、参与 fixed-step、
要和 `scene::MarkTransformDirty` 的 dirty 协议交互。正确的切法是**劈成两半**：

```
physics backend（碰撞检测、求解器、broadphase）        → 参与者
physics domain（谁在哪个 stage 写 Transform、
                谁拥有 dirty 协议、
                谁仲裁与 replication 的写入顺序）      → 仲裁者
```

animation 同理：evaluator 可替换，skinning output slot 是核心。
RF-04 已经定义了 output slots 但没有 producer——**那些 slot 正是核心侧该留的东西**。

---

## 2. "插件"这个词混了三件事

| | 是什么 | duct 现状 |
|---|--------|----------|
| **(a) 树内静态注册扩展点** | provider 接口 + descriptor + `Create()` | ✅ 渲染侧已有 |
| **(b) 可选编译模块** | `DUCT_RHI_ENABLE_D3D12`、`DUCT_BUILD_LABS` | ✅ 已有 |
| **(c) 真·动态加载** | DLL/so、稳定 C ABI、第三方、热重载 | ❌ 零 |

"万物皆插件"的幻想基本都在 (c)。而 (c) 在 duct 上有一个**硬冲突**：

`Result<T>`、`std::unique_ptr` owner、`std::string` 都不能安全跨 DLL 边界。跨边界只能退化成
错误码 + opaque handle，然后两侧各写一层翻译。而 duct 当前最值钱的东西——唯一 GPU owner、
generation-checked handle、transactional physicalization——正好是第一个被拆掉的。

**收益：省一次重启。** 这笔交易不值。

> **已立为 OVR-010**：动态加载只允许工具链 / 离线 cook，**永久不进 runtime 渲染路径**。
> RF-17 §2 原先写"不要求第一批实现 dynamic loading sandbox"；本计划把它收成永久禁令，
> 不是推迟。

### 2.1 已经形状正确的两个样板

收口时**照这两个抄**，不要另起：

- `RenderRuntimePipelineRegistry`（`engine/rendering/render_runtime/render_runtime_pipeline_registry.h:193`）
  —— `unique_ptr` 持有 provider、有 `PipelineId()` / `Descriptor()` / `Create()`。这是完整形状。
- `RenderRegistry`（`engine/rendering/render_core/render_registry.h:32`）
  —— 只是 `unordered_map<string, descriptor>`，无生命周期、无 unregister、无依赖解析。
  但 `RenderRegistryDescriptor` 里**已经有 `extensionDomain` 和 `declaringPluginId` 两个字段**
  （`render_registry.h:25-26`）却没有 owner：意图已经在了，坑已经挖好了。
  ExtensionDomain 的词汇表该长在这儿，不用新起。

---

## 3. 真正的硬伤

本节只保留**现在不修就会随扩展恶化、或已经挡住产品路径**的项。形状不好但只有一个
实现者的清单见 §4，不在这里排队。

### 3.1 Scene component persistence —— 唯一结构性硬伤，也是唯一批准的 XB-1

三层问题叠加，**证据**（`engine/scene/scene_serializer.cpp`）：

**(1) 中心表认识具体组件**

```
:47  constexpr std::uint8_t kFlagHasMeshRenderer     = 1 << 3;
:48  constexpr std::uint8_t kFlagHasDirectionalLight = 1 << 4;
:49  constexpr std::uint8_t kFlagHasEnvironment      = 1 << 5;
```

`SceneSerializer` 直接 include 并逐段手工处理 `MeshRenderer` / `DirectionalLight` /
`EnvironmentComponent`。加 `RigidBody` / `Animator` / `AudioSource` / `NavAgent` / `OceanComponent`
的每一个，都要改这个文件。

**(2) 并行数组 + 默认占位 → 文件大小 O(实体数 × 组件类型数)**

`:316` 的注释很直白：

```
// Write a default MeshRenderer placeholder so we always have entityCount objects.
```

即：一个只有 Transform 的实体，也要为每种已知组件各写一份默认占位。**加一个组件类型 =
所有实体都变大。**

**(3) 严格版本相等，无 migration reader**

```
:42   constexpr std::uint32_t kSceneVersion = 5;
:525  if (version != kSceneVersion) { ...fail... }
```

配合 (2)，结论是：**每加一种组件类型 = 一次破坏性格式变更 = 作废所有已存在的 scene 文件。**

#### 3.1.1 真实产品入口（不是"改 serializer 文件"就能闭合）

```text
打开项目默认场景 / OpenScene / File→Save
  → editor-app scene binding / EditorSceneDocument / SceneDocument
  → SceneSerializer::Load / Save
  → SceneWorld + ECS World
  → Inspector 投影（当前只认已注册反射组件）
```

现合同：

- `SceneSerializer::Load` / `Save` 都是 `Result<void>` / `Result<vector<byte>>`，没有诊断载荷。
- `Load` 要求空 World；读到未知 metadata flag 直接失败
  （`scene_serializer.cpp` 对 `~kKnownMetadataFlags` 的检查）。
- `SceneDocument::Save` 只把当前 World 交给 serializer；World 里没有未知组件袋。
- `EditorReflectionContext` 只注册 `Transform` + `CameraComponent`。
- `docs/architecture/04-editor/editor-documents.md` 写明：没有 fail-closed 的任意组件
  快照，所以 `DeleteEntityCommand` 不能单独合入。固定白名单 serializer **现在就挡住
  Hierarchy Delete**，不是等 RigidBody 才痛。

§7.1 的 C 是这条入口上的验收语义，不是格式内部的小行为。§3.1.3 已写进
[`batch-xb-1-scene-component-persistence-spec.md`](batch-xb-1-scene-component-persistence-spec.md)；
改代码以该 spec 为准。

#### 3.1.2 可反射集合 ⊃ 可持久化白名单

`Velocity` 不是漏数据：`engine/scene/components/velocity.h` 明确写 *"Not serialized
(no DUCT_REFLECT): authoritative runtime state only"*，全仓 `AddComponent<Velocity>`
只出现在 `tests/`。

`CameraComponent` 不是同一类：

- 有 `DUCT_REFLECT`，进了 Inspector。
- editor viewport camera 刻意不做成 `CameraComponent` 实体，注释写明是怕 serializer
  只能 skip（`editor-app/app/workbench/viewport/editor_viewport_camera.h`）。
- serializer 对它完全不认识。

默认产品路径今天大概不会丢编辑器相机，因为那是 session state。真实规则仍是：
**可反射集合大于可持久化白名单；差集被静默丢掉。** XB-1 必须把 persistable set
做成显式登记；不在表里的 reflected 组件，Save 返回 `Err` 或明确标成 transient，
禁止再靠"没写就是不存"。
必须写死的合同（已落入 spec）

完整可执行合同见
[`batch-xb-1-scene-component-persistence-spec.md`](batch-xb-1-scene-component-persistence-spec.md)。
本账本只保留七条标题，避免和 spec 双源：

1. `Load` → `Result<SceneLoadReport>`；未知组件必须成功加载。
2. 未知 payload：逻辑 owner = `SceneWorld`，物理存储 = `World` 单例（跟 OpenScene 的 World-assign 走）。
3. Save 只从该 owner 写回；两条 Scene 文档路径不得自建第二份袋。
4. Inspector 只用已有 identity `status` 字符串；不发明控件。
5. `kSceneFormatVersion = 6`；无 v5→v6 migration。
6. 未登记 reflected 类型 Save `Err`；`CameraComponent` = Forbidden，不是 Transient。
7. 不新增 engine 静态库；documents 层无1.2）。
7. 不新增 engine 静态库；不在 documents 层复制第二份组件白名单。

**为什么它是唯一的 XB-1**：这是唯一一条"不修则每次扩展都付破坏性代价"的，
也是 Delete / 未知组件 / Camera 闭环的前置。其余各条只是形状不好，拖着不会恶化。

---

## 4. 形状不好但**现在动等于白动**

这些项方向对，但**触发点未到**。现在建注册表，会得到一张只有一个注册者的表——
焊点换了个位置，一寸没动。OVR-009 冻结加宽；需要加项时，那就是触发点。

| 项 | 事实（已核实，`b226d3af`） | 为什么现在别动 | 触发点 |
|----|---------------------------|--------------|--------|
| **Application 总装** | `application.cpp:701-709` 用 `make_unique` 装 `ComputeWorldTransforms` / `CameraSystem` / `VelocityIntegrator` / `SimulationDomain`，再 `RegisterSystem` | 这四个全是核心侧、全都只有一个实现。改成注册制后焊点从 `application.cpp` 搬到 `registrar.cpp` | 第一个**可选** system，即 physics（不存在） |
| **Asset manifest** | `ManifestAssetKind` 含 `Unknown` 共 9 项（Mesh / Material / 4 个 PBR 纹理槽 / `BuiltinTexture` / `EnvironmentMap`）；`rootMeshAssetId` 出现在 `AssetManifest` / `ManifestMountResult` / `LoadPlan` | manifest 已是 v3，只有一个 importer。现在重构 schema 是在给一个用户设计通用格式 | 第二种导入格式（FBX / USD） |
| **Material schema** | `MaterialModelId { StandardPBR = 1 }`；`MaterialTextureSlot` 固定 4 槽 | 只有一个 shading model | material-editor（planned） |
| **Editor document type** | `EditorDocumentType` 7 项封闭 enum | 现有 7 项里只有 Scene 真正实现 | 第二个真实 document provider |
| **Editor input context** | `EditorInputContext` 7 项封闭 enum，注释已留 TODO：升级成 registered `EditorInputContextId` | 注释已经记住了，不会丢 | panel-local context 真的需要用户注册时 |
| **Editor settings** | 固定 `EditorSettings` struct | 还没有插件字段往里塞 | 第一个 feature settings |
| **Shader layout role** | `PipelineLayoutGroupRole` 中央写死 role → Vulkan set / D3D register space | 只有 Forward 一个 renderer | 第二个 renderer |
| **Editor pane identity** | `EditorPaneKind` 是 **20** 项封闭 enum（`SceneViewport` … `FrameInspector`）。`EditorPaneDefinition` 已有 `stableName` / title / icon / region / multiplicity 等 descriptor。`editor-app` 内 `EditorPaneKind::` 53 处 / 11 文件；测试另有一批。布局 v3 把 `pane.kind` 写成枚举序号 | 20 个 pane 全是 built-in；产品接通的是 Scene 那 6 个。Materials / Animation / Profiler 仍是 planned / unavailable。catalog 缺的是 Draw / Availability / service bind **provider**，不是把 enum 换成字符串。只换 identity、不换 provider，焊点从 enum 挪到 `BuiltInDefinitions()` + composer/projector 的 `switch`。只在末尾追加序号时旧布局不坏，所以它暂时不像 scene 那样随扩展恶化。真换 key = 布局 schema bump，且 `EditorSceneWorkspaceDocking` 在 UI Language Contract §9 Dock 冻结清单里 | 第二个真实 pane 消费者，或 Dock 解冻且必须换 identity。到点时独立 batch 必须带 provider，并单独批布局 schema + Dock 冻结例外 |
| **Editor workspace kind** | `EditorWorkspaceKind` 4 项封闭 enum（Scene / Materials / Animation / Profiler） | 后三个 workspace 仍是 planned 壳 | 第二个真实 workspace 实现 |
| **Networking transport** | `replication_system.h` 存的是 `LoopbackTransport*`。`loopback_transport.h` 注释预期 UDP / ENet / Steam，但全仓没有 `ITransport`。实现者只有 loopback，消费者只有 N2 pilot + 测试 | 现有 `Send/Poll` 覆盖不了连接、可靠信道、多端点、MTU。现在抽接口会得到过窄合同，第二个真实 transport 来时大概率重写。这和 Application 那四条系统是同类 | 第一条真实 socket / session batch，接口与实现同批交付，不单独开 XB |

### 4.1 这些地方现在的正确动作：定规矩，不建机制

对上表所有项执行同一条规则（已落为 OVR-009）：

> **冻结加宽。** 不许再往这些 enum / struct 加项；不许往 `EngineContext` 加
> `PhysicsSystem*` / `OceanSystem*` / `AudioSystem*` 这类 feature 指针。
> 需要加项时，**那就是触发点到了**，走独立 batch 把它换成注册表。

`EngineContext`（`engine/application/engine_context.h`）现在有 **17** 个字段。
它们仍是 foundation-level execution context（Platform / Window / Input / RHI /
presentation target / VFS / registries / Project / World / SceneWorld /
`ComputeWorldTransforms*` / `CameraSystem*` / GpuRuntime / JobSystem），**不算糟**。
其中 `CameraSystem*` 与 `ComputeWorldTransforms*` 是祖父条款：允许保留，不能当
`OceanSystem*` 的样板。没有这条规则，五年后它是 God Object。

同时明确否掉一件事：**不要 `services.Get<T>()` 式全局 ServiceLocator。** 它会把
"谁依赖谁"从编译期移到运行时，正好抹掉 duct 现在最强的那部分纪律。

---

## 5. 建议否掉 / 推迟的

### 5.1 RHI backend provider —— 建议整条划掉

GPT 把它排 P1（`RhiBackendId` 字符串 + provider 自声明 capability，让 Application 不再认识 Vulkan）。
**建议不做。**

`kRhiApiVersion == 5` + generation-checked `PresentationTargetHandle` + move-only exactly-once
submission token + retirement ticket，共同意味着 **backend 必须与 core 同头文件编译**。
在这个契约下永远不会有树外 RHI backend。

而树内可选编译**已经解决了**：`rhi_dispatch`（102 行）是唯一 public factory owner，
`DUCT_RHI_ENABLE_D3D12=OFF` 时返回 explicit disabled、不 silent fallback。
把 enum + dispatch switch 换成字符串注册表，相对现状收益为零，只是多一层间接。

这是 §2 的 **(b)**，不是 **(c)**。已经完成了。

### 5.2 RF-17 Plugin Runtime —— 建议推迟实现，保留方向

RF-17 是 active spec，方向对（built-in 也走最终 manifest/lifecycle/registry；先 static-linked；
明确"不得退化为 callback list"，与 OVR-002 一致）。但**现在不该实现**：

1. **`engine/plugin/**` 不存在，且 spec 自己写 depends on RF-16**（meshlet / virtual geometry，
   未实现）。
2. **OVR-005 准入**：新 engine 静态库必须指出当期默认产品路径的真实消费者。而现在整个仓库的
   扩展点实例是：**一个 pipeline（Forward）、一个 overlay（analytic grid）、一个 importer（glTF）、
   一个项目模板（empty-project）。**
3. **插槽的形状只能由第二个插头验证。** 第一个实现能通过任何抽象，包括错的抽象。现在把
   §6 那十一项契约 + 十一态生命周期写出来，会得到一套只有 Forward 一个用户的状态机，
   等真接第二个 pipeline 时大概率重写。

**建议**：RF-17 保留在 `plans/` 作为方向锚，但在其 header 标注"实现推迟至存在第二个真实
extension 消费者"。当前只按 §3.1 收口 scene persistence——**不新建库**，也不提前给
pane / transport 建只有一个注册者的表。

### 5.3 三层模型（这个要留住）

GPT 的收尾判断是对的，与本计划一致：

```
Architecture Module Registry   →  架构地图（谁依赖谁 / 初始化顺序 / 层级）
        ↓
Plugin / Feature Manifest      →  安装与生命周期合同（装了谁 / 版本 / ABI / capability）
        ↓
Extension Registries           →  能力接入口（pane / pipeline / codec / document / ...）
```

**三者不要揉成一个万能 `PluginManager`。** 第一层 duct 已经有了（archmap + `module-registry.md`，
**不要推倒**）。第三层当前只批准 scene persistence 这一条。第二层是 RF-17，推迟。

---

## 6. 建议顺序

按 **缺陷严重度 ÷ 准入成本**，并服从 OVR-009：只有一个实现者时不建注册表。

| # | 项 | 为什么这个位置 | 准入成本 |
|---|----|--------------|---------|
| **XB-1** | **Scene component persistence**（§3.1） | 唯一会随扩展恶化的硬伤；也挡住 Hierarchy Delete。§7.1 已裁决语义 C，但入口/owner 必须写进 spec 才算可执行 | 中（自描述组件段 + 一次性格式版本跃迁 + Load 合同 + opaque owner + Inspector 诊断） |
| — | §4 全部（含 pane identity、workspace kind、`ITransport`） | 冻结加宽，等触发点 | 零（只是规则） |
| — | RHI provider（§5.1） | 已划掉 | — |语义 C 与 §3.1.3 已写入 [XB-1 spec](batch-xb-1-scene-component-persistence-spec.md)
| — | RF-17（§5.2） | 推迟，保留方向锚 | — |

当前**只批准 XB-1**。可执行 spec 已拆出；不批准 XB-2/XB-3 编号占位。pane 与 transport 回到触发点后再单独立项。

---

## 7. 已裁决事项（2026-08-17）

### 7.1 未知组件的持久化语义 → **裁定采用 C：保留并原样写回，附强制显式诊断**

场景文件里出现当前 build 不认识的组件（插件未装 / 版本回退）时，**保留其 opaque payload 并在
保存时原样写回**。

**为什么不是 A（显式拒绝）**：Rule 3 禁止的是 silent fallback——**silent** 是关键词，不是
fallback。"读到未知组件就打不开项目"会让任何版本回退、任何插件缺失变成项目级别的砖，
而这不是数据完整性要求的，是数据完整性要求的**反面**：A 方案下用户唯一的出路是拿旧 build
打开、删掉组件、再存一次，那才是真正的数据丢失。

**为什么不是 B（只读）**：它把"有一个组件不认识"升级成"整个文档不能编辑"，惩罚面过宽，
且要在 document 层新增 read-only 状态机（`EditorSceneDocument` 目前没有），成本高于 C 而收益更低。

**C 必须满足的硬条件**（缺任一条即为违规实现，不是 C）：

1. **诊断必须可见且进 `Result` 链**——不是 log 一行了事。加载结果必须带 typed
   `UnknownComponentReport`（stable type id + 数量 + schema version），由产品层显式呈现。
2. **payload 按 stable type id + schema version 原样保存**，禁止重新解释、禁止部分升级、
   禁止丢弃 trailing 字节。
3. **Editor 必须显式标示**该实体携带未知组件（Inspector 可见），不允许静默通过。
4. **CRC / 完整性校验照旧覆盖** opaque 段。
5. **版本严格相等规则不受影响**——`scene_serializer.cpp:40-41` 那句针对的是**整体格式版本
   漂移**，与"已知格式内的未知组件段"是两件事。C 不放松格式版本门。

即：**未知组件 → 显式记录、显式呈现、原样保真**。这既不是 silent，也不是 fallback，
是无损直通（lossless passthrough）。

> 记账：本裁决要求 scene 格式具备**自描述组件段**（stable type id + schema version + length），
> 这正是 §3.1 要做的事。C 不是额外成本，是 §3.1 的验收条件之一。
>
> C 的可执行验收已写入
> [`batch-xb-1-scene-component-persistence-spec.md`](batch-xb-1-scene-component-persistence-spec.md)。
> 现代码仍是 `Result<void>` Load、无 opaque 袋；实现以该 spec 为准，不得只改 serializer 文件。

### 7.2 "冻结加宽"→ **已批准，落为 OVR-009**

已写入 [`docs/engineering/project-coding-overrides.md`](../engineering/project-coding-overrides.md)
`OVR-009: 中央扩展清单冻结加宽`。§4 表格是该条的事实依据与触发点清单。

### 7.3 §5.1 与 §5.2 → **两条均批准**

- **RHI backend provider：划掉。** 不列入任何后续 batch。
- **RF-17：推迟实现，保留方向锚。** 其 header 已改为
  `direction anchor — 实现已推迟`，并回指本计划 §5.2。开工前置条件是**存在第二个真实
  extension 消费者**。

### 7.4 2026-08-17 复核修订

对照 `b226d3af` 核实后撤回两条原排序：

- **Pane 注册制不再是 XB-1。** 计入 §4。理由：只有 built-in 消费者；缺 provider 不是缺
  字符串 key；布局按枚举序号落盘；Dock 文件冻结；只追加序号时旧布局不坏。
- **`ITransport` 不再单独开 XB。** 计入 §4，并进第一条真实 socket / session batch。
- **动态加载禁令**从建议句升为 OVR-010。
- **C 保持有效**，但补上入口、owner、无 migration、persistable set 四条闭合条件。
- 同日拆出 [XB-1 可执行 spec](batch-xb-1-scene-component-persistence-spec.md)，把 §3.1.3 七条写成验收合同。

### 7.5 动态加载 → **已批准，落为 OVR-010**

runtime 渲染路径永久不做 DLL/so host。工具链 / 离线 cook 不在禁令内。

---

## 8. 本计划的自我约束
`XB-1` 的执行面在
  [`batch-xb-1-scene-component-persistence-spec.md`](batch-xb-1-scene-component-persistence-spec.md)可执行步骤。当前只批准拆 `XB-1` spec
  （§3.1 + §7.1 + §3.1.3）。
- **一次只开一个 XB batch。**
- 本计划不批准任何新 engine 静态库。
- 生产代码禁止出现 `V3` / `Legacy` / `Compat` / `NewXxx`（沿用 UI Language Contract 约束）。
- 不批准单独的 pane 注册表 batch，除非 §4 触发点到达，且该 batch 带 provider、布局
  schema 与 Dock 冻结例外。
- 不批准单独的 `ITransport` batch。
- §3 / §4 事实断言以 `b226d3af` 为准。代码改动后需重新核对行号与计数。
