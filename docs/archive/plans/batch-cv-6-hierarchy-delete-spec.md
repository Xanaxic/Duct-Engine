<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-cv-6 — Hierarchy Delete（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-08-18
> Status: **complete**（实现与合同修订已分批提交；全量默认非 benchmark 测试通过。）
> 上游：`docs/architecture/04-editor/editor-documents.md`、`docs/architecture/04-editor/11-editor.md`、
> `docs/architecture/CODEBASE_REALITY.md` editor-documents 行（CV-6 激活门）
> 前置事实：XB-1 已在 `2ff45cfb` 完成并归档；Scene v6 已拿走固定白名单整场景 dump
> 这块挡板中的格式部分。按文档治理规则，活跃计划不反向链接归档 spec。
> 事实基线：`codex/editor-ui-preview@2ff45cfb`
> 语言：中文
> 约束：`AGENTS.md`；`docs/engineering/project-coding-overrides.md` OVR-005 / OVR-007 / OVR-008 / OVR-009
> 相关：[`ui-language-convergence-plan.md`](ui-language-convergence-plan.md)（UL 不提前做 Delete）；
> [`extension-boundary-convergence-plan.md`](extension-boundary-convergence-plan.md)（**不要**把本批次编号成 XB-2）
>
> **本批次交付可撤销的 Hierarchy Delete。** 不做 pane 注册表、不做 `ITransport`、不新建
> engine 静态库、不把 `CameraComponent` 收成 persistable、不发明 Hierarchy / 菜单 / 工具栏
> 删除控件、不解冻 Dock。

---

## 0. 范围

### 0.1 范围内（必须同批闭合）

四件事是同一条产品路径，禁止拆成“先合命令、以后再接线”：

1. **fail-closed 实体组件枚举 + 会话内子树快照 / 恢复**
   owner 在 `duct_ecs` + `duct_scene`，不是 documents 白名单，也不是 `SceneSerializer` 文件格式。
2. **`DeleteEntityCommand`**
   一条命令删一棵子树；undo/redo 恢复同一组 `SceneEntityId`、会话内兄弟序、typed 组件、unknown 袋。
3. **`SceneWorld::DestroyEntity` 在删除路径上 fail-closed**
   禁止再 `(void)` 吞掉子树销毁错误，禁止先改 index / unknown 袋再在半截失败时返回 Ok。
4. **默认产品 Delete consumer**
   Hierarchy 选出的 primary selection + Delete 键 → `EditorCommandRouter` → 命令栈 → 下一帧
   Hierarchy / Inspector / DomainSession 校验仍合法（selection 必须在 Execute 成功后剪枝）。

### 0.2 范围外

- ❌ 新 engine 静态库（OVR-005）。
- ❌ pane / workspace / `ITransport` / `EngineContext` 加宽（OVR-009）。
- ❌ 把本批次叫做 XB-2 / XB-3，或改 scene 文件格式。
- ❌ `CameraComponent` 改为 Persistable；不发明 Transient 分类。
- ❌ 通用 plugin / 动态组件 DLL。
- ❌ Prefab / override / save-delta / 跨文件 sibling order。
- ❌ 给 `Name` / `Tag` / `Parent` 补 `DUCT_REFLECT`。
- ❌ 新 Hierarchy 行按钮、右键菜单、Edit 菜单项、工具栏 Delete 图标（OVR-007：
  [`control-catalog.md`](../../reference/editor-ui/control-catalog.md) 没有 Scene Delete 控件；
  当前 chrome 的 `File   Edit   ...` 是画出来的字，不是可点菜单）。
- ❌ 确认对话框、软删除、回收站。
- ❌ 一次命令删除多个不相交根（产品 Hierarchy 仍是 `SelectSingle`）。
- ❌ 命令恢复 selection / 展开状态（模型命令不拥有 UI）。
- ❌ 接线 `CreateEntityCommand` / `ReparentEntityCommand` 的产品 UI。
- ❌ Dock 解冻、Splash、UL-1+ 表达层重写。
- ❌ 生产代码出现 `V3` / `Legacy` / `Compat` / `NewXxx`。

---

## 1. 执行协议

### 1.1 批准门

1. 用户把本文 Status 改成 `approved` 并填写批准栏之前，**禁止改** `engine/`、`editor-app/`、`tests/`。
2. 实现 PR 只覆盖本文件；发现合同缺口先改本 spec 再写代码，禁止现场发明第二条删除语义。

### 1.2 必读（按序）

1. `AGENTS.md` — 真实入口、owner、禁止 silent fallback、禁止捷径身份。
2. `docs/architecture/CODEBASE_REALITY.md` — scene / ecs / editor-documents / editor-framework。
3. 本文件全文。冲突时以本文件为准，并回写上游文档。
4. `docs/architecture/04-editor/editor-documents.md`、`docs/architecture/04-editor/11-editor.md`。
5. `docs/architecture/01-core/04-ecs.md`、`docs/architecture/02-systems/05-scene-world.md`。
6. `docs/engineering/project-coding-overrides.md` OVR-005 / OVR-007 / OVR-008 / OVR-009。
7. 现状核对（只读，改代码前再对一次 HEAD）：
   - `engine/ecs/world.h` / `.cpp`（只有模板 `HasComponent<T>`，无实体组件枚举）
   - `engine/ecs/scheduler_type_id.h`（现有 `ComponentTypeId` / `ComponentTypeIdOf<T>()`；
     本批不得再造 `std::type_index` 身份域）
   - `engine/scene/scene_world.h` / `.cpp`（`DestroyEntity`、`CreateEntityWithId`、`SetParentAt`、unknown 袋）
   - `engine/scene/components/scene_unknown_component_store.h`
   - `engine/scene/components/render_visibility.h`、`camera_view.h`、`viewport.h`
     （runtime-computed entity state 与 singleton resource 的边界）
   - `engine/scene/transform_dirty.*`（Restore rollback 与 Destroy 必须维护 dirty queue）
   - `engine/scene/serialization/scene_component_persistence.h`（文件分类表；**不是** undo 快照）
   - `engine/resource/resource_ref.h`（`cachedHandle` 是 transient cache，不能进 undo 快照）
   - `engine/ui/editor_documents/create_entity_command.*`、`reparent_entity_command.*`
   - `engine/ui/editor_framework/editor_command_stack.*`、`edit_context.h`
   - `engine/ui/editor_framework/editor_builtin_actions.cpp`（无 delete action）
   - `editor-app/app/workbench/command/editor_command_router.cpp`
   - `editor-app/app/workbench/command/editor_shortcuts.cpp`
   - `editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.cpp`（只有 select / filter / expand）
   - `editor-app/app/product/editor_domain_session.cpp`（stale selection → `Validate` Err）
   - `tests/unit/editor_documents/test_create_entity_command.cpp`
   - `tests/unit/editor_app/test_editor_scene_panel_integration.cpp`
   - `tests/unit/editor_app/test_editor_shortcuts.cpp`

### 1.3 完成后报告

- 被改文件清单（ecs 枚举 / SceneWorld 快照 / DestroyEntity / Delete 命令 / router / shortcut / 测试 / 文档）。
- 声明：无新 `add_library`；documents 层无组件类型清单；未复制 SceneSerializer 字节格式；未新控件。
- §9 验收清单逐条勾选，并写明用来证明的测试名。

### 1.4 批准栏

```
批准人：用户
日期：2026-08-18
完成提交：`ab2e795a`（ECS/Scene 快照基础）+ `be303a48`（产品 Delete 路径）。
```

---

## 2. 当前仓库事实（`2ff45cfb`）

这些是写本 spec 时核对过的事实。实现前若 HEAD 漂移，先更新本节再改代码。

| 事实 | 位置 |
|------|------|
| 没有 `DeleteEntityCommand`。本文件是 CV-6 可执行 spec；实现前 CODEBASE_REALITY 不得把本文件写成已落地 | `engine/ui/editor_documents/` |
| `CreateEntityCommand` 构造期发 `SceneEntityId`；Revert 时若仍有 children 则 `InvalidState` | `create_entity_command.cpp` |
| `ReparentEntityCommand::Create` 记录 before/after parent + sibling index，经 `SetParentAt` 恢复 | `reparent_entity_command.cpp` |
| 命令身份是 `SceneEntityId`，不存 `EntityHandle` | `editor-documents.md` |
| 命令不拥有 selection / 菜单 / binding | 同上 |
| `EditorCommandStack::Execute`：`Apply` Err 不入栈；`Undo`/`Redo` 失败不移动 cursor | `editor_command_stack.cpp` |
| `SceneWorld::CreateEntityWithId` 固定挂 `Transform` + `LocalToWorld` + `TransformDirty` + `SceneId`，失败回滚 | `scene_world.cpp` |
| `DestroyEntity` 用匿名 `CollectSubtree`（孩子先于自己）；先改 tag/id index 和 unknown 袋，再 `(void)world_->DestroyEntity` | `scene_world.cpp` |
| unknown 袋是 World 单例，按 `SceneEntityId` 存 opaque record；Destroy 已擦子树 | `scene_unknown_component_store.h` |
| 文件持久化分类表按 typeHash，只有 Persistable / Forbidden；**没有**会话快照 API | `scene_component_persistence.h` |
| `World` 不能枚举一个实体上的任意组件 | `engine/ecs/world.h` |
| ECS 已有进程内 `ComponentTypeId` / `ComponentTypeIdOf<T>()`，当前注释把它限定为 scheduler-local；ECB 也已用它做组件诊断身份 | `scheduler_type_id.h`、`ecb.h` |
| EnTT erased storage 只给 storage runtime id / type info；不能从 erased storage 凭空恢复 `std::type_index`。若要枚举，`World` 必须维护唯一 storage-id → `ComponentTypeId` / diagnostic / instance 访问映射 | `world.h` / EnTT registry boundary |
| `ResourceRef::cachedHandle` 明确是 transient runtime cache；持久身份只有 `assetId` | `resource_ref.h` |
| `RenderVisibility` 是 Culling 每帧写回的 entity-local 结果；`SceneCameraView` / `SceneViewport` 是 singleton resource | `render_visibility.h`、`camera_system.cpp` |
| `EditorReflectionContext::Create()` 不接收 `SceneWorld`；Camera snapshot codec 不能从该函数直接登记到某个 SceneWorld | `editor_reflection_context.*`、`editor_domain_session.cpp` |
| 产品 Hierarchy 已能投影 DFS 行并 `SelectSingle`；无 Delete intent | `editor_hierarchy_intent_dispatcher.cpp` |
| 产品 Inspector / gizmo 消费 `EditContext.selection` | `edit_context.h` |
| `EditorDomainSession::Validate`：selection 里任何 stale handle / 失 `SceneId` → Err | `editor_domain_session.cpp` |
| 已有命令：`duct.command.file.*`、`edit.undo` / `edit.redo`、工具切换；无 `edit.delete` | `editor_command_router.cpp` |
| 已有 action：save / undo / redo / viewport / tools；无 delete | `editor_builtin_actions.cpp` |
| 产品 Delete 键**没有**走 `EditorInputSystem` 绑定；Undo/Save/Redo 的权威触发是 `ResolveEditorShortcut` | `editor_shortcuts.cpp`、`editor_workbench.cpp` |
| 命令栈可能有 active Inspector merge gesture；ToolManager 可能有 active gizmo `EditorTransaction`。离散 Delete 不得穿透这两个事务 owner | `editor_command_stack.cpp`、`editor_tool_manager.*`、`editor_transaction.*` |
| chrome `File   Edit   ...` 是画出来的字符串，Window 才是可点菜单 | `editor_product_surface.cpp` |
| 全局工具栏只有 New/Open/Save + Undo/Redo，无 Delete | `editor_global_toolbar_surface.cpp` |
| UL 计划明确不提前做 Hierarchy Delete | `ui-language-convergence-plan.md` §0.2 |
| XB-1 已完成归档；后续 CV-6 明确不是 XB-2，pane / transport / RF-17 仍冻结 | `extension-boundary-convergence-plan.md` §6 |

### 2.1 真实产品入口（本批次必须闭合）

```text
Workspace 打开场景
  → Hierarchy 行点击
      → DispatchEditorHierarchyIntents
      → EditContext.selection.SelectSingle(entity)
  → 用户按 Delete（键盘未被文本输入 capture）
      → ResolveEditorShortcut → EditorShortcutAction::Delete
      → EditorCommandRouter::ExecuteByName("duct.command.edit.delete")
      → DeleteEntityCommand::Create(sceneWorld, primarySceneEntityId)
      → EditorCommandStack::Execute(cmd, SceneCommandContext)
          Apply = SceneWorld::DestroyEntity(root)
      → router 剪掉已死 selection
  → 下一帧 DomainSession::Validate Ok
  → Hierarchy 不再投影该子树；Inspector 无 primary
  → Ctrl+Z / 工具栏 Undo
      → DeleteEntityCommand::Revert = SceneWorld::RestoreSubtree
      → 同一组 SceneEntityId / 兄弟序 / 组件 / unknown 袋回来
      → selection 保持空（用户再点一行）
```

只加命令测试、产品路径仍按 Delete 无反应，或 Delete 后留下 stale selection 把 `Validate` 打红，等于没做 CV-6。

改 `World` 枚举但 documents 仍按固定类型手写恢复，等于没做 CV-6。

---

## 3. 写死的合同

### 3.1 一条命令，一个根，整棵子树

- `DeleteEntityCommand` 只接受 **一个** 根 `SceneEntityId`。
- Apply 删除该根及其全部后代（与今天 `DestroyEntity` 的子树定义相同）。
- 产品 consumer 取 `EditContext.selection.primary` 的 `SceneEntityId`。当前 Hierarchy 只有 `SelectSingle`，因此用户可见行为是“删当前选中实体及其孩子”。
- 禁止本批次发明多根 Delete、或把 `selected` 里每个实体各丢一条命令（重叠子树会破坏 undo）。
- 无 primary / primary 已无 `SceneId`：router **Ok no-op**，不碰命令栈（对齐 Undo 在 `CanUndo==false` 时的 router 行为）。
- `DeleteEntityCommand::Create` 时根不存在：`Err(EntityNotFound)`，不产出命令。

### 3.2 快照是会话值，不是 scene 文件

- 快照只活在 `DeleteEntityCommand` 里，服务 undo/redo。
- **禁止** `SceneSerializer::Save` 一个子树再 Load 回来当 undo。
- **禁止** documents 层 `#include` 业务组件头、维护类型清单、或复制 v6 record 字节布局。
- 文件分类表（Persistable / Forbidden）继续只服务于 Save/Load。Forbidden 的 `CameraComponent` **必须**能进会话快照，否则带 Camera 的测试实体一删就不能 Undo。这不是把它改成 persistable。

### 3.3 fail-closed 枚举

`duct_ecs::World` 必须能访问“该实体当前挂着的每一个 entity-local 组件 storage”（EnTT storage 迭代留在 `world.cpp` 内，**不**把 `entt::registry` 漏出公共头）。

本批复用并推广现有 `ComponentTypeId` / `ComponentTypeIdOf<T>()` 作为 **ECS 进程内组件身份**。
它仍然不跨进程、不持久化、不进 scene/save/network；只把 `scheduler_type_id.h` 的注释从
“scheduler-local”校正为“ECS process-local”。禁止新增 `std::type_index`、`typeid().hash_code()`
或第二套 snapshot-only 数字身份。

`World::AddComponent<T>` 是 entity storage 类型进入 World 的唯一公开入口。它必须幂等登记
`EnTT storage id → ComponentTypeIdOf<T>() + diagnostic name + typed instance access` 元数据；
发生 storage-id 冲突时在组件 mutation 前 `Err`。该映射随 `World` move，`Clear()` 清实体但保留
类型元数据；公共 API 不暴露 EnTT id。

`SceneWorld::CaptureSubtree` 对子树每个实体：

1. 用 Scene 的 snapshot codec 表 + 下面 §3.4 的 accounted 集合消化组件。
2. unknown 袋按该实体 `SceneEntityId` 整表拷贝进快照。
3. 若仍有未被消化的 storage → `Err`，消息含诊断用 type name 与 `SceneEntityId`。Delete 不得开始。

没有 codec、又不在 accounted 集合里的类型（包括测试里新加的 dummy 组件）必须挡住删除。这就是 XB-1 留给本批次的“通用枚举”缺口；本批次仍**不**声称能克隆任意未登记 C++ 类型。

### 3.4 谁负责克隆，谁只记账

snapshot codec 是可失败的初始化，不得塞进当前非 fallible `SceneWorld` 构造函数后再 `(void)`
吞结果。增加幂等 `SceneWorld::InitializeSnapshotCodecs() -> Result<void>`，登记 Scene 默认
entity-local codec；未初始化时 `CaptureSubtree` 返回 `NotInitialized`。默认 Editor 产品路径由
`EditorDomainSession::Initialize()` 在打开 startup scene 前依次调用：

1. `sceneWorld.InitializeSnapshotCodecs()`；
2. `camera::RegisterCameraSceneSnapshot(sceneWorld)`；
3. 任一步失败，Editor 初始化失败，不进入可编辑 Workspace。

默认 **entity-local** codec：

| 类型 | 快照 | 恢复 |
|------|------|------|
| `Transform` | 拷贝 | 覆盖 `CreateEntityWithId` 放上去的默认值 |
| `MeshRenderer` | 自定义拷贝：保留 mesh/material `assetId` + `visible`；两个 `cachedHandle` 强制置空 | 无则 Add，有则覆盖；资源缓存由正常 resolve 路径重建 |
| `DirectionalLight` | 拷贝 | 同上 |
| `EnvironmentComponent` | 自定义拷贝：保留 environment `assetId` + `isActive`；`cachedHandle` 强制置空 | 无则 Add，有则覆盖；资源缓存由正常 resolve 路径重建 |
| `Name` / `Tag` | 拷贝字符串 | 经 `SetName` / `SetTag`；快照里没有则恢复后也不该有 |
| `Velocity` | 有则拷贝 | 有则 Add |

**只记账、禁止当普通 blob 回写 runtime handle / runtime-computed 值：**

| 类型 | 原因 |
|------|------|
| `SceneId` | 身份键，用 `CreateEntityWithId` |
| `LocalToWorld` | `CreateEntityWithId` 重建；再 `MarkTransformDirty` |
| `TransformDirty` | 同上 |
| `Parent` / `Children` | 只存 parent `SceneEntityId` + sibling index；经 `SetParentAt` / `ClearParent` 恢复 |
| `RenderVisibility` | Culling 每帧派生；Capture 只确认已 accounted，Restore 不添加，下一次 culling 重建 |

**不是实体组件：**

| 类型 | 处理 |
|------|------|
| `TransformDirtyQueue` | 不进快照 |
| `SceneUnknownComponentStore` | 按实体拷贝 `UnknownComponentRecord` 向量；Destroy 已有擦除，Restore 写回 |
| `SceneCameraView` / `SceneViewport` | singleton resource，不进入 entity storage 枚举，不进子树快照 |

`CameraComponent`：**禁止** `duct_scene` 依赖 `duct_camera`。在 `duct_camera` 提供
`RegisterCameraSceneSnapshot(scene::SceneWorld&)`（或等价、挂在已有 `RegisterCameraReflection`
旁边的 Scene 入口），由 `EditorDomainSession::Initialize` 在真实 `SceneWorld` 上调用并传播失败。
`EditorReflectionContext::Create` 继续只拥有 reflection/editor registry，不接 `SceneWorld`。
产品编辑会话里若实体带
Camera 而没登记 codec，Capture 必须 `Err`（fail-closed），不得跳过。

其它模块以后若往场景实体上挂组件：先登记 codec，否则 Delete 会拒。不要在 documents 补名单。

### 3.5 恢复事务

`RestoreSubtree` 必须满足：

1. **Validate snapshot（无 mutation）**：内部 id 唯一、边只指向快照内实体或唯一外部父、
   sibling index 合法、typed blob 与 codec 身份一致、unknown record 的 entity id 一致。
2. **Preflight world（无 mutation）**：全部 `SceneEntityId` 尚未占用；外部父仍存在且 SceneId
   匹配；所有非空 Tag 在当前世界可用；所需 codec 全部已登记；unknown store 与 dirty queue
   singleton 均存在。任一失败立即 `Err`，实体数、索引、unknown store、dirty queue 全部不变。
3. **Commit**：用快照 id 走 `CreateEntityWithId`；先创建全部实体并写回 typed 组件 / Name /
   Tag / unknown 袋，**再**按快照边做 `SetParentAt`；成功后每个实体保持 dirty queued，等待正常
   transform flush。
4. **Unexpected failure rollback**：实现保留只针对本次创建实体的 journal，并在 commit 前保存
   `TransformDirtyQueue` 的精确 before-state。失败时移除本次实体及其 id/tag/unknown/parent 边，
   把 dirty queue 恢复到 before-state，再返回原错误；rollback 自身失败作为 related error 附加，
   禁止伪报 Ok。
5. 恢复时若某个 id 已被占用：`Err(AlreadyExists)`，且必须在 Preflight 阶段发现。
6. 根若原来有父：恢复后必须回到原来的 parent + sibling index。外部父已不存在则 Preflight
   `Err(EntityNotFound)`；根若原来是 scene root，恢复后仍无父。
7. 子树内部兄弟序必须回到 Capture 时的 `Children` 顺序。

### 3.6 DestroyEntity 在删除路径上的硬条件

当前实现先改 index / unknown，再 `(void)` 销毁，成功路径还一律 `Ok`。本批次必须改成：

1. 用新的 Result 型 traversal 收集子树。遇到 invalid child、重复 child、cycle、缺/重复
   `SceneId`、或 `Parent` / `Children` 双向不一致，必须在任何 mutation 前 `Err`；禁止沿用当前
   `CollectSubtree` 的“invalid/cycle 直接跳过”语义。
2. 预检 `SceneUnknownComponentStore` 与 `TransformDirtyQueue` 均存在，并确认每个 handle 仍有效、
   SceneId 与 index 一致；任一失败不 mutation。
3. ECS 增加 `World::DestroyEntities(span<EntityHandle>) -> Result<void>`：先校验整组 handle 全部
   有效且不重复；任一个无效则零 mutation。校验成功后，EnTT destroy + entity count 更新是同一段
   不再返回业务错误的提交，孩子先于父销毁。禁止在 Scene 层循环调用单体 `DestroyEntity` 形成
   可见的半棵树。
4. Scene 先完成第 1/2 条全部预检，再从外部 parent 的 Children、tag/id index、unknown 袋和
   dirty queue 中移除整棵子树，最后调用批量销毁。进入 mutation 后只允许这些已预检、无回调、
   无第二失败出口的内存操作；不接受“意外失败后留下半删世界”的合同。

Delete 的 Apply **只**调用这个 `DestroyEntity`，不在命令里再手写一遍子树拆解。

### 3.7 命令形态

对齐 `ReparentEntityCommand`：

```text
DeleteEntityCommand::Create(SceneWorld&, SceneEntityId rootId)
    -> Result<unique_ptr<DeleteEntityCommand>>
```

- Create 内 `CaptureSubtree`；Capture Err 则没有命令对象。
- 命令只存快照（含根 id、子树、附着信息）。不存 `EntityHandle`。
- `Apply`：再解析根；已不在 → `Err(EntityNotFound)`；在则 `DestroyEntity`。
- `Revert`：`RestoreSubtree`。
- `Label()`：`"Delete Entity"`。
- 不 `MergeWith`。
- `Apply`/`Revert` 经 `dynamic_cast<SceneCommandContext*>`，类型不对 → `Err(ComponentTypeMismatch)`，与现命令一致。

### 3.8 产品 consumer 与输入

权威触发与 Undo 相同：**workbench 快捷键路径**，不是新的 Hierarchy 控件。

必须落地：

| 项 | 合同 |
|----|------|
| action | `duct.action.edit.delete` / display `"Delete"` / `Trigger` |
| command | `duct.command.edit.delete` / display `"Delete"` / `defaultActionName = "duct.action.edit.delete"` |
| shortcut | `KeyCode::Delete`，无修饰键；加入 `ResolveEditorShortcut` |
| 文本输入 | `wantCaptureKeyboard == true` 时与其它快捷键一样只 Consumed、不触发 |
| 活跃编辑事务 | `commandStack.IsMergeGestureActive()` 或 `toolManager.Transaction().IsActive()` 时只 Consumed、不触发；Delete 不替别的 owner 自动 Cancel |
| 无选中 | Consumed + 无 action（对齐空 undo 栈的 Ctrl+Z） |
| 有 primary | `EditorShortcutAction::Delete` → router |
| router | 无 scene / 无 primary → Ok no-op；有则 Create+Execute；成功后剪枝 selection |
| selection 剪枝 | 从 `selected` / `primary` 去掉 `FindBySceneId` 失败或 `IsEntityValid` 失败的 handle；primary 没了就按 `EditorSelection::Remove` 的规则改到剩余第一个或清空 |
| Hierarchy | **不**新增 intent / 行按钮 / 右键菜单。现有 select 已经是 consumer 的前半段 |
| 工具栏 / 主菜单 | **不**加 Delete 入口 |

可登记 `RegisterBuiltinActionsAndBindings` 的 Delete 绑定（Workspace 或 Global），但 **不得**让
TextEditing 或 active merge/tool transaction 误删实体。本批次以 `ResolveEditorShortcut` +
`wantCaptureKeyboard` + transaction availability gate 为产品验收路径；action 绑定不得成为第二条
互相打架的删除语义。Router 在执行前必须防御性复查 transaction gate，不能只信 UI availability。

### 3.9 失败与脏状态

- Create/Execute 失败：栈不变，与 `CreateEntityCommand` 测试同构。
- Apply 在 Destroy 之前必须已经有完整快照，因此 Apply 失败只应来自根消失或 Destroy 预检失败；此时世界应未被本命令改动。
- Revert 失败：cursor 不动，`CanUndo` 仍为真；若 Restore 按 §3.5 回滚，世界应回到 Revert 之前（已删除）。
- Delete 成功后 `SceneDocument` / 命令栈 `IsDirty()` 为真，直到 Undo 回到 save point 或再 Save。

### 3.10 层与依赖

```text
editor-app (shortcut / router / selection prune)
    → duct_editor_documents (DeleteEntityCommand)
        → duct_scene (CaptureSubtree / RestoreSubtree / DestroyEntity)
            → duct_ecs (ForEachComponentOnEntity + ComponentSnapshotRegistry)
```

- `duct_ecs` 不依赖 scene / camera / documents。
- `duct_scene` 不依赖 camera / documents / editor-app。
- documents 不出现组件类型表。
- 不新增 `add_library`。

---

## 4. API 形状（实现必须贴这个，允许改名但不得改职责）

### 4.1 ECS

`engine/ecs/component_snapshot.h`（或同等名字，必须在 `duct_ecs`）：

```cpp
struct ComponentPresence {
    ComponentTypeId type;                 // 复用 ComponentTypeIdOf<T>()；0 也是合法进程内 id
    std::string_view diagnosticName; // 仅诊断，不是稳定身份
    const void* instance = nullptr;  // 只在回调期间有效
};

class ComponentSnapshotRegistry {
public:
    template <typename T, typename SnapshotT, typename CaptureFn, typename RestoreFn>
    auto Register(std::string_view diagnosticName, CaptureFn&& capture, RestoreFn&& restore)
        -> Result<void>;

    template <typename T>
    auto RegisterCopyable() -> Result<void>; // 同一 T 重复登记一律 Err(AlreadyExists)

    [[nodiscard]] auto Contains(ComponentTypeId type) const noexcept -> bool;

    [[nodiscard]] auto Clone(ComponentTypeId type, const void* instance) const
        -> Result<ErasedComponentBlob>;

    [[nodiscard]] auto Restore(World& world, EntityHandle entity, const ErasedComponentBlob& blob)
        const -> Result<void>;
};
```

`Register<T, SnapshotT>` 是正式自定义入口：capture 把当前 `const T&` 转成 session-only
`SnapshotT`，restore 把 `const SnapshotT&` 写回指定 entity，并允许返回 `Err`。MeshRenderer /
Environment 用它清 transient cache，Camera 用它保持模块边界，测试 dummy 用它验证 restore 失败
rollback。`RegisterCopyable<T>` 只是 `T → T` 的便利入口，不得成为所有组件的强制策略。

registry 对同一 `ComponentTypeId` 的第二次登记一律报 `AlreadyExists`，不猜两个 lambda 是否“相同”。
`SceneWorld::InitializeSnapshotCodecs()` 自己保证幂等：先在临时 registry 完成全部默认登记，全部成功后
一次性交换；已经完整初始化则直接 `Ok`，失败不能留下半张表。Camera helper 通过只读 diagnostic name
查询实现幂等：只有已登记名称精确等于 Camera 固定 diagnostic name 时返回 `Ok`；不同 diagnostic name
显式返回冲突错误且不替换原 codec。同名但不同实现无法由当前 diagnostic identity 区分，这是当前限制，
不引入第二套类型 ID。

`World` 增加：

```cpp
[[nodiscard]] auto DestroyEntities(std::span<const EntityHandle> entities) -> Result<void>;

[[nodiscard]] auto ForEachComponentOnEntity(
    EntityHandle entity,
    const std::function<Result<void>(const ComponentPresence&)>& visit) const -> Result<void>;
```

- `DestroyEntities` 先校验全部 handle 有效且唯一；失败零 mutation，成功提交阶段不再有业务失败点。
- 无效实体 → `Err(EntityNotFound)`。
- 只枚举 **entity storage**，不枚举 `registry.ctx()` 单例。
- storage 迭代实现留在 `world.cpp`；新增公开类型和签名不得出现 EnTT 类型，也不得扩大
  `world.h` 当前已有的 EnTT 编译边界泄漏。
- `World` 内部把 EnTT storage id 映射到唯一 `ComponentTypeId`；找不到元数据或发现冲突时
  `ForEachComponentOnEntity` 返回 Err，不跳过该 storage。

`ErasedComponentBlob` 是 registry 私有可移动值盒，带 `ComponentTypeId`、typed destructor 与 restore
函数。不要做成 scene 文件 record；不要复刻 ECB blob 实现，若两者共享的只是少量正确对齐的
typed-box 机制，先在 `duct_ecs` 内复用现有约定而不是复制第二份 owner。

### 4.2 Scene

`engine/scene/scene_subtree_snapshot.h`：

```cpp
class SceneSubtreeSnapshot {
public:
    SceneSubtreeSnapshot(SceneSubtreeSnapshot&&) noexcept;
    // 不可拷贝
    [[nodiscard]] auto RootId() const noexcept -> core::SceneEntityId;
    [[nodiscard]] auto EntityCount() const noexcept -> std::size_t;
};

class SceneWorld {
    [[nodiscard]] auto InitializeSnapshotCodecs() -> Result<void>;
    [[nodiscard]] auto CaptureSubtree(ecs::EntityHandle root)
        -> Result<SceneSubtreeSnapshot>;
    [[nodiscard]] auto RestoreSubtree(const SceneSubtreeSnapshot& snapshot)
        -> Result<void>;
    template <typename T, typename SnapshotT, typename CaptureFn, typename RestoreFn>
    [[nodiscard]] auto RegisterSnapshotCodec(std::string_view diagnosticName,
                                             CaptureFn&& capture, RestoreFn&& restore)
        -> Result<void>;
};
```

`CaptureSubtree` / `RestoreSubtree` 是 SceneWorld 的公共原语。命令不得直接扫 ECS。

`InitializeSnapshotCodecs()` 重复调用且默认集合一致时 Ok；发生 identity/codec 冲突时 Err。
Camera 等上层模块仍通过 `RegisterSnapshotCodec` 显式加入，不得让 `duct_scene` 反向依赖它们。

快照内每个实体至少包含：`SceneEntityId`、optional parent id、optional sibling index、Name/Tag、typed blobs、unknown records。具体成员可私有。

### 4.3 Documents / Router

- 新文件：`delete_entity_command.h` / `.cpp`，列入现有 `duct_editor_documents`。
- `editor_documents.h` 注释补上 `DeleteEntityCommand`。
- `EditorCommandRouter` 增加 Delete handler；剪枝逻辑放 router，不放命令。
- `EditorShortcutAction` 增加 `Delete`。
- `ResolveEditorShortcut` 签名若仍只传 `canSave/canUndo/canRedo`：再加 `canDelete`（primary 存在即为 true）。不要另开一套快捷键状态机。
- `canDelete` = primary 有效且 command stack 无 active merge gesture、ToolManager transaction 非 active；
  router 执行时再次检查同一条件，避免 availability 与执行时刻之间漂移。

---

## 5. 实现任务顺序

只在 Status = approved 后执行。每个任务保持最小 diff。

1. **统一 ECS 进程内组件身份 + 枚举 + snapshot registry**：推广现有 `ComponentTypeId` 注释；
   `World::AddComponent<T>` 维护 storage 元数据；新增 `duct_test_component_snapshot`，先证明未知/
   冲突 storage fail-closed。
2. **Scene snapshot 显式初始化 + Capture/Restore + Result 型 hierarchy traversal + DestroyEntity
   预检/dirty-queue 维护** + scene 单测（unknown、兄弟序、preflight、失败 rollback）。
3. **Camera snapshot 登记**（`EditorDomainSession::Initialize` 的真实 SceneWorld 路径）+ 证明未登记
   则带 Camera 的 Capture Err、登记后可往返且 Save 仍 Forbidden；初始化失败阻止 Workspace。
4. **`DeleteEntityCommand`** + documents 单测（对齐 Create 的 identity / dirty / 失败不入栈）。
5. **Router + shortcut + selection 剪枝** + shortcuts / panel integration 测试。
6. **文档**（§8）把“没有 Delete”改成当前事实。

禁止先画 Hierarchy 删除按钮再补命令。

---

## 6. 测试合同

新增测试必须遵守 OVR-006：禁止 `EXPECT_TRUE(a == b)`；一个 `TEST` 一个行为。

### 6.1 ECS（`tests/unit/ecs`，固定新建 `duct_test_component_snapshot`）

| 建议 TEST 名 | 必须断言 |
|--------------|----------|
| `ForEachComponentOnEntityReportsCopyableInstance` | 挂一个 copyable dummy，回调见到与 `ComponentTypeIdOf<Dummy>()` 相同的 id |
| `ForEachComponentOnEntitySkipsSingletons` | `SetSingleton` 的类型不出现在实体枚举里 |
| `ForEachComponentOnEntityInvalidEntityErrors` | `EntityNotFound` |
| `DestroyEntitiesRejectsAnyInvalidHandleWithoutMutation` | 一组 handle 中混入 invalid 或重复值时 Err，所有原实体仍有效、entity count 不变 |
| `DestroyEntitiesCommitsWholeValidatedBatch` | 全部有效时一次销毁整组，entity count 精确减少 |
| `SnapshotRegistryRoundTripsCopyableComponent` | Clone + Restore 后字段相等 |
| `SnapshotRegistryUnknownTypeErrors` | 未登记 `ComponentTypeId` → Err，不得返回空 blob |
| `SnapshotRegistryUsesExistingEcsComponentIdentity` | registry / World presence / ECB 诊断使用同一 `ComponentTypeIdOf<T>()`，无第二身份域 |

### 6.2 Scene

| 建议 TEST 名 | 必须断言 |
|--------------|----------|
| `CaptureSubtreeRestoresPersistentIdsAndSiblingOrder` | 父+两孩，删父，Restore 后 id / `GetChildren` 顺序相同 |
| `CaptureSubtreeCopiesUnknownRecords` | 子树 unknown payload 字节级回来 |
| `CaptureSubtreeFailsOnUnregisteredComponent` | 实体上挂测试 dummy、未登记 → Capture Err，世界未删 |
| `RestoreSubtreePreflightsIdCollisionWithoutMutation` | 先占住其中一个 id，Restore Err；实体数/index/unknown/dirty queue 完全不变 |
| `RestoreSubtreePreflightsTagCollisionWithoutMutation` | 外部实体占用快照 Tag，Restore Err 且无 mutation |
| `RestoreSubtreePreflightsMissingExternalParent` | 删除后再删外部 parent，Restore Err 且无 mutation |
| `RestoreSubtreeRollbackRestoresDirtyQueueExactly` | 登记一个 restore 会返回 Err 的测试 codec，使 commit 中途失败；rollback 后 queue.entities / queued 与 before-state 相同，不加 production test hook |
| `DestroyEntityRejectsInvalidSubtreeBeforeMutation` | 预检失败时 index / unknown / 实体数不变 |
| `DestroyEntityRejectsInvalidChildReference` | Children 含 stale handle 时 Err，不跳过坏 child |
| `DestroyEntityRejectsCycleAndParentMismatch` | cycle 或 Parent/Children 不对称时 Err，世界不变 |
| `DestroyEntityRemovesSubtreeFromDirtyQueue` | 成功删除后 queue 不含任何被删 handle |
| `DestroyEntityClearsSubtreeUnknownRecords` | 保持 XB-1 已有覆盖；若已存在则不要复制一份巨测 |
| `RestoreDoesNotRestoreRuntimeVisibility` | Capture 时有 `RenderVisibility`，Restore 后无该组件，下一 culling 可重建 |
| `CaptureIgnoresSceneCameraViewAndViewportSingletons` | singleton 不进入 entity snapshot，Restore 不改其 before-state |
| `RestoreClearsResourceRefRuntimeCaches` | Mesh/Material/Environment `assetId` 保留，cached handle 为 Null |

### 6.3 Documents（新 `duct_test_delete_entity_command`）

| 建议 TEST 名 | 必须断言 |
|--------------|----------|
| `ExecuteUndoRedoRestoresPersistentIdentityAndName` | 对齐 Create 的 identity 测试 |
| `SubtreeMeshRendererAndUnknownSurviveUndo` | 孩子上的 MeshRenderer + unknown 都回来 |
| `UndoRestoresOriginalSiblingIndexAmongSurvivingSiblings` | 父下 A B C，删 B，Undo 后仍是 A B C |
| `CameraComponentRestoredButSaveStillForbidden` | Undo 后仍有 Camera，`SceneSerializer::Save` 仍 Err |
| `UnregisteredComponentRefusesCreateWithoutHistory` | Create capture Err，不产生命令，`CanUndo==false`，实体仍在 |
| `MissingRootFailsWithoutHistory` | `EntityNotFound` |
| `WrongContextTypeFailsWithoutTouchingWorld` | 非 `SceneCommandContext` |
| `SceneDocumentDirtyFollowsDeleteAndUndo` | 对齐 Create 的 dirty/save point 测试 |

### 6.4 产品入口

| 建议 TEST 名 | 必须断言 |
|--------------|----------|
| `EditorShortcuts.DeleteRequestsDeleteWhenSelectionAvailable` | 仿 Ctrl+Z |
| `EditorShortcuts.DeleteWithoutSelectionStillConsumes` | action = None，route = Consumed |
| `EditorShortcuts.WantCaptureKeyboardConsumesDeleteWithoutAction` | 扩现有 capture 测试或新测 |
| `EditorShortcuts.ActiveMergeGestureConsumesDeleteWithoutAction` | Inspector merge active 时不触发 Delete |
| `EditorShortcuts.ActiveToolTransactionConsumesDeleteWithoutAction` | Gizmo transaction active 时不触发 Delete |
| `EditorScenePanelIntegration.HierarchySelectionDeleteRemovesSubtreeAndUndoRestores` | 真投影 → 真 select intent → router/命令删子树 → Undo 后 Hierarchy 再投影仍有原 id / 名 |
| `EditorScenePanelIntegration.DeletePrunesStaleSelection` | Execute 后 `selection` 不含已删 handle（可直接测 router helper / session Validate） |

产品测试允许在没有完整 `EditorDomainSession` 时测 dispatcher + router 的组合，但必须走 **真实** `DeleteEntityCommand` 与 `SceneWorld`，禁止 mock 掉 Destroy。

---

## 7. 验证命令

Windows / PowerShell。优先 MSVC + Ninja。长命令包 `tools\run_with_watchdog.ps1`。

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- `
  .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target `
  duct_ecs duct_scene duct_camera duct_editor_documents duct_editor_framework `
  duct_test_world duct_test_component_snapshot duct_test_scene_world `
  duct_test_camera_reflection duct_test_create_entity_command duct_test_reparent_entity_command `
  duct_test_scene_document duct_test_delete_entity_command `
  duct_test_editor_shortcuts duct_test_editor_delete_integration

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest `
  --preset debug-msvc-ninja-no-benchmark -N --no-tests=error -R `
  "World|ComponentSnapshot|SceneWorld|SceneSerializer|DestroyEntity|CameraReflection|CameraSystem|DeleteEntity|CreateEntity|ReparentEntity|SceneDocument|EditorShortcuts|EditorDeleteIntegration|EditorScenePanel"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest `
  --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R `
  "World|ComponentSnapshot|SceneWorld|SceneSerializer|DestroyEntity|CameraReflection|CameraSystem|DeleteEntity|CreateEntity|ReparentEntity|SceneDocument|EditorShortcuts|EditorDeleteIntegration|EditorScenePanel"
```

本 spec 已核对现有 target；`duct_test_component_snapshot` / `duct_test_delete_entity_command` 是本批
明确新增的两个测试 target。实现时若 CMake 命名必须变化，先同步本节，不得让 ctest 命中旧二进制
或零测试。第一条 `ctest -N` 必须确认上述正则确实包含本批新增用例，再运行第二条。
若本机默认 preset 不可用，再退回 `debug-clangcl-vcpkg`。

文档若改了 `docs/architecture/**` front-matter：按 `AGENTS.md` 走 `archmap check` / `generate` /
`check --generated`。只改 prose、不改 front-matter 则不必。

---

## 8. 文档义务（实现落地后）

把“当前没有 Delete”改成当前事实，至少：

- `docs/architecture/04-editor/editor-documents.md` — 补命令；删掉“不能安全实现”的过期原因。
- `docs/architecture/04-editor/11-editor.md` — Hierarchy 不再写“只读 / 无产品入口”。
- `docs/architecture/CODEBASE_REALITY.md` editor-documents 行 — 有命令、有产品 Delete 键；去掉悬空“规格已保存但不能合”。
- `docs/architecture/01-core/04-ecs.md` — `ForEachComponentOnEntity` + snapshot registry。
- `docs/architecture/02-systems/05-scene-world.md` — Capture/Restore 是会话原语，不是 v6 文件格式。
- `engine/ecs/scheduler_type_id.h` 与对应 ECS 文档 — `ComponentTypeId` 是 ECS process-local 组件
  身份，scheduler / ECB / snapshot 共用；仍严禁持久化。

本文件在实现完成前留在 `docs/plans/`。完成后按 `docs/README.md` 迁到 `docs/archive/`。
迁移时先删除或改写活跃计划/架构文档中的 CV-6 文件链接；活跃文档不得反向链接 archive。

计划账本保持账本：XB 计划不得把 CV-6 收成 XB-2。

---

## 9. 完成定义

实现 PR 勾选（批准本 spec **不**等于完成实现）：

- [x] `World::ForEachComponentOnEntity` 能列出实体组件且不泄漏 EnTT。
- [x] scheduler / ECB / snapshot 共用一个 `ComponentTypeIdOf<T>()` 身份域；无 `std::type_index` 第二身份。
- [x] snapshot codec 走显式 fallible 初始化；EditorDomainSession 在真实 SceneWorld 上登记 Scene + Camera codec，失败不进入 Workspace。
- [x] 未登记 storage 使 `CaptureSubtree` / `DeleteEntityCommand::Create` 失败，不产生命令，世界与命令栈不变。
- [x] `RestoreSubtree` 恢复 `SceneEntityId`、兄弟序、Name/Tag、默认 persistable、unknown 袋。
- [x] Restore preflight / rollback 保证失败时实体、索引、unknown store、dirty queue 与 before-state 一致。
- [x] ResourceRef 只恢复 assetId 且 cachedHandle 清空；RenderVisibility 不恢复；SceneCameraView/SceneViewport singleton 不受影响。
- [x] `CameraComponent` 经 camera 登记进入会话快照；Save 仍 Forbidden。
- [x] ECS 批量销毁先整组校验再无失败提交；Scene `DestroyEntity` 对 invalid child / cycle /
  Parent-Children 不一致 fail-closed，维护 dirty queue，不循环调用单体销毁制造半删状态。
- [x] `DeleteEntityCommand` 经 `EditorCommandStack` Execute/Undo/Redo。
- [x] documents 无组件白名单、无 SceneSerializer 子树 dump。
- [x] 无新 engine `add_library`。
- [x] Delete 键走 `ResolveEditorShortcut`；无选中 no-op；文本 capture、active merge 和 active tool transaction 均不删实体。
- [x] Execute 成功后 selection 不含死 handle；`EditorDomainSession::Validate` 仍能过。
- [x] 无新用户可见 Delete 控件 / 菜单 / 工具栏图标。
- [x] §6 测试全绿；§7 命令已跑。
- [x] §8 架构文档已改为当前事实。
- [x] 生产代码无 `V3` / `Legacy` / `Compat` / `NewXxx`。

## 9.1 当前实现与验证证据（2026-08-18）

- Scene/Camera contract 已落地：`ComponentSnapshotRegistry::GetDiagnosticName` 与
  `SceneWorld::GetSnapshotCodecDiagnosticName` 只读查询同一个 `ComponentTypeId` registry；
  Camera helper 只有在 diagnostic name 精确匹配时幂等成功；不同 diagnostic name 显式返回
  `AlreadyExists` 且不替换原 codec。同名但不同实现无法由当前 diagnostic identity 区分，是已知限制。
- Delete product path 已接通：`EditorWorkbench::HandleEvent` → `ResolveEditorShortcut` →
  `duct.command.edit.delete` → `EditorCommandRouter::DeleteSceneEdit` →
  `EditorCommandStack` → `DeleteEntityCommand` → `SceneWorld`。命令只保存 root
  `SceneEntityId` 与 move-only snapshot；capture/destroy、restore、redo-by-ID 和成功后 selection
  剪枝均由真实对象执行。
- 文本输入占用、active merge gesture、active tool transaction、未登记组件失败均有独立测试；
  router 失败时 selection 与命令历史保持不变。未新增 UI 删除控件、菜单、toolbar 或 scene 文件格式。
- 实际验证：MSVC + Ninja 全量构建 `127/127` 成功；默认非 benchmark CTest
  `3398/3398` 通过（74 个 GPU 测试按 preset 禁用）；修订后聚焦测试 `79/79`、ECS/Scene
  快照测试 `46/46`、Delete 产品路径测试 `28/28` 通过。include boundary、clang-format
  dry-run 与 `git diff --check` 均通过。所有长命令均经 watchdog 执行。
- `DeleteEntityCommand::Create` 按批准合同立即 capture；未登记组件在 Create 阶段失败，不产出
  可绕过预检的命令对象。

---

## 10. 给实现者的禁止清单

1. 不要把 `SceneSerializer` 当 undo。
2. 不要在 `delete_entity_command.cpp` 里列 `Transform` / `MeshRenderer` / …
3. 不要为了让 Delete 能过而跳过未登记组件。
4. 不要把 Camera 改成 Persistable 或 Transient。
5. 不要加 Hierarchy 垃圾桶按钮或右键菜单“显得更完整”。
6. 不要在命令里写 selection。
7. 不要一次删多个根。
8. 不要新建 `duct_scene_snapshot` 库。
9. 不要把本批次编号成 XB-2。
10. 不要在 Status 仍是 draft 时改产品代码。

---

## 11. 明确不在本批次交付的后续

- Create / Reparent 的产品按钮或快捷键。
- 多选删除、Edit 菜单、Hierarchy context menu。
- `CameraComponent` 场景相机持久化。
- pane 注册表、`ITransport`、RF-17 plugin。
- 把 snapshot registry 做成稳定 ABI / 文件格式。
- Dock / Splash / UL 表达层。
