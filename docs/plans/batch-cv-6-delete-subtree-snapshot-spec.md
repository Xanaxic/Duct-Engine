# Batch CV-6 — Delete 通用子树快照、事务恢复与产品闭环可执行规格

> Status: **deferred / activation-gated**
>
> Date: 2026-07-26
>
> Parent plan: `docs/plans/convergence-remediation-plan.md`
>
> Activation owner: 后续获批的 Editor 重写实施计划
>
> 核心裁决：**CV-6 不得作为“先建好以后再用”的独立基础设施批次执行。它只在 Editor
> 重写真正进入可编辑 Hierarchy / Delete 产品路径时激活，并与默认 `duct_editor --project`
> 消费者在同一实施链、同一 merge group 内闭合。**

---

## 0. 一句话目标

为“在编辑器 Hierarchy 中递归删除整棵实体子树并可无损 undo/redo”建立工业级合同：

1. ECS 层能够对实体的**全部实际组件**做 fail-closed 的 type-erased 快照与恢复；
2. Scene 层拥有稳定身份、父子关系、兄弟序位和事务回滚；
3. Editor Documents 层提供不持有 UI 状态的 `DeleteEntityCommand`；
4. 重做后的 Hierarchy 通过活动 `SceneDocument` 的 `EditorCommandStack` 消费该命令；
5. 自动化与真实产品路径共同证明能力闭合。

只有 1～5 同时成立才算 CV-6 完成。模块、测试、文档或孤立命令类型单独存在均不算完成。

---

## 1. 激活门禁

### 1.1 必须同时满足的开工条件

执行者在修改代码前必须逐项证明：

1. 已有一份用户批准的 Editor 重写实施计划，并明确包含可编辑 Hierarchy。
2. 该计划已确定默认产品入口：`duct_editor --project` → Workspace → active
   `SceneDocument` → Hierarchy intent → app/controller → `EditorCommandStack`。
3. Delete 的交互入口、命令提交 owner、活动文档选择方式和失败呈现 owner 已在该计划中点名。
4. CV-6 的 ECS、Scene、Documents 地基与真实 Hierarchy Delete 消费者将进入同一实施链和
   同一 merge group；不得先合并前三层，再留下“以后接 UI”。
5. 开工时已重新核对当前 `World`、`SceneWorld`、`SceneSerializer`、command stack 和 Editor
   入口，确认本计划的事实未漂移。
6. 删除语义仍是用户已确认的：**删除目标实体及其整棵后代子树**。

任一项不满足：**停止，不实现 CV-6。**

### 1.2 激活时必须补全的产品文件清单

本计划不猜测尚未获批的 Editor 重写文件结构。激活 CV-6 时，执行者必须先把以下真实文件
补入获批 Editor 计划或本文件的执行记录：

- Hierarchy surface/panel 的 typed Delete intent 定义与产生位置；
- active SceneDocument / command stack 的解析位置；
- app/controller 把 intent 转换为 `DeleteEntityCommand` 的位置；
- command failure 的用户可见诊断 owner；
- Delete 后 selection 修正的 UI owner；
- 对应产品路径测试和人工验收入口。

若只能写出“未来 UI 调用命令”，却无法点名真实入口文件与 owner，门禁不通过。

---

## 2. 当前仓库事实与能力缺口

以下是 2026-07-26 的开工前事实；激活时必须按源码复核，不能只信本计划：

1. `engine/ecs/world.h` 的组件 API 是模板接口，底层 EnTT registry 为 `World` 私有状态；
   当前没有运行时可枚举、可注册、fail-closed 的通用组件快照/恢复合同。
2. 现有 reflection/type registry 负责类型信息访问，不等同于“该实体实际拥有哪些组件”，也
   不提供完整的 owned payload clone/restore 合同。
3. `SceneSerializer` v5 面向**整场景持久化**，只覆盖固定组件集合，加载目标要求为空
   `World`，且不保存本任务要求的会话内兄弟序位。它不是任意子树 undo 快照。
4. `SceneWorld::DestroyEntity` 已递归删除子树，但当前路径不是可逆事务；实现中的 cycle
   guard、递归错误传播和 transform dirty/index 清理需要在本批次重新审计并加固。
5. `CreateEntityCommand` 与 `ReparentEntityCommand` 已使用稳定 `SceneEntityId`，证明
   Documents 命令不得持久保存运行时 `EntityHandle`。
6. `EditorCommandStack` 在 `Apply` / `Revert` 失败时不推进 cursor；Delete 命令必须保持这项
   失败不改栈位置的合同，并保证 Scene 状态同样不发生部分提交。
7. 当前 Hierarchy 是只读产品面；Create/Reparent 尚未接旧 UI，也没有
   `DeleteEntityCommand` 或真实 Delete intent。

因此，下列做法全部禁止：

- 用 `SceneSerializer` 保存临时整场景，再从空 World 重载；
- 在 Documents 层维护固定组件白名单；
- 对未知组件做 `memcpy`、裸字节复制或静默跳过；
- 用路径、record 顺序、运行时 handle 或 hash 代替 `SceneEntityId`；
- 删除后把子实体提升到父级；
- 只交付 foundation/tests，宣称“等 UI 重做时再接”。

---

## 3. 范围

### 3.1 必须交付

- ECS：通用、显式注册、fail-closed 的组件快照/恢复注册表。
- Scene：完整子树捕获、确定性恢复、身份/层级/序位重建与失败回滚。
- Scene：`DestroyEntity` 的错误传播、结构一致性和 dirty/index 清理加固。
- Editor Documents：稳定身份的 `DeleteEntityCommand`。
- Editor product path：重做后的 Hierarchy Delete intent 到活动文档 command stack 的真实接线。
- 测试：ECS、Scene、Documents、产品集成和人工 UI gate。
- 文档：ECS、Scene、Editor Documents、Editor 产品入口和 codebase reality。

### 3.2 非目标

- 不改变 SceneSerializer v5 或任何持久化格式版本。
- 不实现复制/粘贴、duplicate、prefab、跨场景移动或资产级 snapshot。
- 不把 command、snapshot 或 restore service 变成 UI owner。
- 不在 command 中决定 Delete 后选中谁。
- 不提供“尽量恢复能识别的组件”的降级模式。
- 不建立第二套 ECS registry、第二套 Scene identity map 或第二套 hierarchy owner。
- 不顺手重构 Editor 其它面板、渲染、资产或网络系统。

---

## 4. 锁定的架构

### 4.1 依赖方向

```text
Editor Hierarchy surface
    -> editor-app controller / active document owner
        -> editor_documents::DeleteEntityCommand
            -> scene::SceneWorld subtree snapshot/restore API
                -> ecs component snapshot registry
                    -> ecs::World / EnTT storage
```

依赖只能向下。ECS 不知道 Scene；Scene 不知道 Editor；Documents 不知道具体 Hierarchy
布局；UI 不得直接写 `Parent` / `Children` 组件或访问 EnTT registry。

### 4.2 ECS：`ComponentSnapshotRegistry`

计划新增一个 ECS-owned 注册表，职责只有三项：

1. 根据实体的**实际 EnTT storage 集合**识别其全部组件类型；
2. 为每种已注册类型生成 owned、type-erased payload；
3. 用显式 restore context 把 payload 恢复到目标实体。

计划合同：

- `EntityComponentSnapshot`：一个实体的完整组件快照集合。
- `ComponentSnapshotRegistry`：component type → capture/restore adapter 的唯一映射 owner。
- `ComponentRestoreContext`：恢复时提供旧 `EntityHandle` / `SceneEntityId` 到新
  `EntityHandle` 的只读 remap 视图和必要的低层服务。
- adapter 必须显式注册；重复注册、类型不匹配、payload 损坏均返回 `Result` 错误。
- 每个 adapter 必须声明且只能声明一种恢复模式：可立即恢复、等待完整 entity remap 后恢复，
  或由上层 domain owner 恢复。每份 payload 必须被恰好处理一次。
- capture 必须先枚举实体的实际组件类型，再确认每一种都有 adapter；发现未知类型时在
  **任何 Scene 变更发生前**失败。
- payload 必须拥有数据，不得借用 component 地址、EnTT storage 或临时 allocator 内存。
- adapter 可使用类型的复制语义、自定义 clone 语义或专用序列化语义，但必须由该类型 owner
  明确提供；禁止全局 blanket `memcpy`。
- 含 `EntityHandle` 或其它会话运行时引用的组件必须提供显式 remap adapter；不得把旧 handle
  原样写回。
- `SceneEntityId`、`Parent`、`Children` 等 Scene-owned identity/structure 组件使用
  owner-managed 模式：adapter 仍参与完整性检查，但不得绕过 `SceneWorld` 直接 emplace；
  Scene 恢复完稳定身份与层级后必须显式确认这些 payload 已由 owner 处理。未确认即失败。
- registry 只解决 component payload，不负责 SceneEntityId、父子关系、兄弟序位或 UI 状态。

### 4.3 注册 owner

注册表必须由已有 Editor/Scene composition root 显式组装，不能使用进程级可变 singleton。
优先复用 `editor_framework::EditorReflectionContext` 已有的类型注册生命周期；若开工复核证明
它不是 Scene document 创建路径的 owner，则停止并在 Editor 重写计划中重新点名 composition
owner，禁止为了继续推进新建隐藏全局状态。

内建 Scene/ECS 组件的 adapter 由其最低合法 owner 注册；Editor-only 组件不得下沉到 ECS。

### 4.4 Scene：`SceneSubtreeSnapshot`

Scene 层拥有结构语义。计划快照至少包含：

- root `SceneEntityId`；
- 每个节点的稳定 `SceneEntityId`；
- 每个节点的 `EntityComponentSnapshot`；
- 节点在子树内的 parent identity；
- 每个节点的兄弟序位；
- root 删除前的外部 parent identity（可空）；
- root 在外部 parent 下或 root 集合中的原始序位；
- 捕获所需的版本/完整性标记，仅用于会话内合同校验，不是持久文件 schema。

捕获顺序固定为确定性 preorder；恢复正确性不能依赖 record 偶然顺序，显式 parent identity 和
sibling index 才是事实源。

### 4.5 Scene：事务恢复算法

恢复必须分为不可跳过的阶段：

1. **全量 preflight**：校验 snapshot 完整性、所有 SceneEntityId 当前均未占用、外部 parent
   仍存在、全部 adapter 可用、payload 类型匹配、层级无环且兄弟序位合法。
2. **创建 detached entities**：用原始 `SceneEntityId` 创建全部节点，但先不建立 hierarchy。
3. **恢复 immediate 组件**：通过 ECS registry 恢复声明为可立即恢复的 payload，每份只恢复
   一次。
4. **构建 runtime remap**：建立 snapshot identity / old handle 到新 handle 的完整映射。
5. **恢复需要 remap 的组件引用**：对应 adapter 通过 `ComponentRestoreContext` 解析引用，
   不重复恢复 immediate payload。
6. **恢复子树内部 hierarchy**：只通过 `SceneWorld` owner 原语建立 parent/children。
7. **接回外部 parent / root sequence**：恢复 root 原始位置。
8. **确认 owner-managed payload**：Scene 校验 identity/hierarchy payload 与已恢复结构一致，
   然后重建 identity index、transform dirty queue 和派生状态。
9. **提交**：只有以上全部成功才向调用方返回新 root handle。

阶段 2 之后任一步失败，必须逆序销毁本次创建的全部实体，重建受影响的 index/dirty 状态，并
返回包含原始错误和 rollback 结果的显式错误。rollback 失败不能被覆盖或只写日志。

### 4.6 删除前捕获与删除事务

`DeleteEntityCommand` 的首次 Apply 不是“先删再想办法恢复”，固定顺序为：

1. 根据稳定 root `SceneEntityId` 解析当前实体；
2. 完整捕获并 preflight 整棵子树；
3. 保存 immutable snapshot；
4. 调用加固后的 `SceneWorld::DestroyEntity`；
5. 只有 Destroy 全部成功，命令才进入 Deleted 状态。

若 capture 失败，World 零变更。若 Destroy 失败，SceneWorld 必须保证无部分删除；做不到则
CV-6 不得交付，必须先补 Scene transaction boundary。

### 4.7 Editor Documents：`DeleteEntityCommand`

命令保存：

- root `SceneEntityId`；
- 首次 Apply 成功后生成的 immutable `SceneSubtreeSnapshot`；
- 显式状态，而不是多个互相独立的 bool。

状态机固定为：

```text
ReadyToDelete --Apply--> Deleted --Revert--> Restored --Apply/Redo--> Deleted
```

硬约束：

- 构造/工厂阶段只接受稳定 identity，不保存 runtime handle。
- 首次 Apply 捕获当时的真实子树并删除。
- Revert 用 snapshot 事务恢复相同 identity、组件、hierarchy 和 sibling order。
- Redo 必须验证当前世界仍与“已恢复的这棵子树”匹配；若实体已被其它操作改动或 identity
  冲突，fail closed，不得删除一个已经漂移的结构。
- Apply/Revert 失败时命令状态、Scene 状态和 command stack cursor 全部不变。
- 命令不参与 merge，不持有 selection，不触发重绘，不显示 toast。

### 4.8 产品接线

Editor 重写必须提供 typed Delete intent。真实执行路径固定为：

1. Hierarchy 根据当前 selection 和 active document 产生 Delete intent；
2. app/controller 校验 active document 是 SceneDocument 且目标仍存在；
3. controller 构造 `DeleteEntityCommand`；
4. 交给该 SceneDocument 的 `EditorCommandStack::Execute`；
5. 成功后由 UI owner 修正 stale selection；
6. 失败由现有产品诊断 surface 呈现，不能只打日志或静默忽略。

UI 禁止直接调用 `SceneWorld::DestroyEntity`。自动化测试必须证明默认产品 controller 路径确实
提交了命令，而不是只测 isolated command。

---

## 5. 计划文件范围

### 5.1 ECS

- `engine/ecs/component_snapshot_registry.h`（新增）
- `engine/ecs/component_snapshot_registry.cpp`（新增）
- `engine/ecs/world.h`
- `engine/ecs/world.cpp`
- `engine/ecs/CMakeLists.txt`
- `tests/unit/ecs/test_component_snapshot_registry.cpp`（新增）
- `tests/unit/ecs/CMakeLists.txt`

`World` 只暴露完成此 domain contract 所需的最小枚举/捕获 seam；不得公开裸 EnTT registry。

### 5.2 Scene

- `engine/scene/scene_subtree_snapshot.h`（新增）
- `engine/scene/scene_subtree_snapshot.cpp`（新增）
- `engine/scene/scene_world.h`
- `engine/scene/scene_world.cpp`
- `engine/scene/CMakeLists.txt`
- `tests/unit/scene/test_scene_subtree_snapshot.cpp`（新增）
- `tests/unit/scene/CMakeLists.txt`

若现有 Scene target/test 布局在激活时已变化，以当前 owner 为准，但不得跨层放置。

### 5.3 Editor framework / documents

- `engine/ui/editor_framework/editor_reflection_context.h`
- `engine/ui/editor_framework/editor_reflection_context.cpp`
- `engine/ui/editor_documents/delete_entity_command.h`（新增）
- `engine/ui/editor_documents/delete_entity_command.cpp`（新增）
- `engine/ui/editor_documents/editor_documents.h`
- `engine/ui/editor_documents/CMakeLists.txt`
- `tests/unit/editor_documents/test_delete_entity_command.cpp`（新增）
- `tests/unit/editor_documents/CMakeLists.txt`

若开工复核证明 registry composition 不属于 `EditorReflectionContext`，不得强塞；按 §4.3
停止并重新确定 owner。

### 5.4 产品 UI

具体文件由 §1.2 在 Editor 重写获批后补齐。**该清单未补齐前，5.1～5.3 也不得开工。**

### 5.5 文档

- `docs/architecture/01-core/04-ecs.md`
- `docs/architecture/02-systems/05-scene-world.md`
- `docs/architecture/04-editor/editor-documents.md`
- `docs/architecture/04-editor/11-editor.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `docs/plans/convergence-remediation-plan.md`
- 获批的 Editor 重写实施计划

不得手改 ArchMap 生成物。

---

## 6. 实施顺序与提交门禁

CV-6 激活后仍按小步提交，但所有提交属于一个不可拆分 merge group。

### CV6-A — ECS fail-closed component snapshot

1. 先写未知组件拒绝、owned payload、custom component round-trip 和 remap adapter 的失败测试。
2. 实现 registry、adapter contract 和最小 World 枚举 seam。
3. 验证 public header 自包含、无 Scene/Editor 反向依赖。

期望提交：

`feat(ecs): add fail-closed component snapshot registry`

### CV6-B — Scene subtree transaction

1. 先写三层子树 round-trip、兄弟序位、identity 冲突、缺失外部 parent、未知 adapter、
   fault injection rollback 和 malformed hierarchy 测试。
2. 实现捕获、preflight、detached restore、remap、hierarchy commit 和 rollback。
3. 加固 `DestroyEntity` 的全量错误传播、cycle detection、dirty queue 和 index 一致性。

期望提交：

`feat(scene): add transactional subtree snapshot restore`

### CV6-C — Delete command

1. 先写首次 Delete、Undo、Redo、dirty/save point、stale identity、subtree drift 和失败不推进
   cursor 测试。
2. 实现显式命令状态机和 immutable snapshot。
3. 确认 command 不拥有 selection/UI/diagnostic。

期望提交：

`feat(editor): add transactional delete entity command`

### CV6-D — 重做后的 Hierarchy 产品消费

1. 在获批 Editor 重写的真实文件中增加 typed intent。
2. 只由 app/controller 解析 active SceneDocument 并提交命令。
3. 补产品 controller 集成测试与人工 UI gate。
4. 更新产品 reality 与架构文档。

期望提交的 scope/subject 由 Editor 重写计划统一规定；不得单独合并 A～C。

---

## 7. 必须覆盖的测试矩阵

### 7.1 ECS

- serializer 不认识的自定义 `string` / `vector` component 可无损 round-trip。
- 带非平凡复制/析构语义的 component 不发生借用、double free 或地址复用。
- 实体存在一个未注册 component 时，capture 在零变更状态下明确失败。
- 重复 adapter、payload type mismatch、损坏 payload 明确失败。
- 内部 entity reference 和外部 entity reference 分别按 remap policy 恢复。
- 已失效的外部 runtime reference 按 adapter 的显式错误策略失败，不静默置空。

### 7.2 Scene

- 至少三层递归子树：所有 `SceneEntityId`、全部组件、parent/children、兄弟序位恢复一致。
- root entity 与 nested entity 删除均覆盖。
- root 原外部 parent 有/无两种路径。
- capture 期间发现环、重复 identity、非法 sibling index 时零变更失败。
- restore 时 identity 冲突、外部 parent 消失、adapter 缺失时零变更失败。
- 每个事务阶段 fault injection 后，World 与调用前逐字段一致，无孤儿 entity/index/dirty record。
- Destroy 子树后 identity index、transform dirty queue 和 hierarchy 双向关系无残留。

### 7.3 Editor Documents

- Delete → Undo → Redo，稳定 id、组件、层级和序位完全一致。
- Delete 后 document dirty；Undo 回到 save point 时 dirty 语义与现有 command stack 一致。
- Apply/Revert 失败不推进 cursor，不改变命令状态。
- Undo 后被其它操作改动的子树在 Redo 时 fail closed。
- 目标 stale、identity 冲突、restore rollback failure 的错误可辨识。
- Create/Reparent/SetTransform 与 Delete 混合栈顺序正确。

### 7.4 产品路径

- 默认 `duct_editor --project` 的真实 Workspace 路径能从 Hierarchy intent 进入活动文档命令栈。
- 没有 active SceneDocument、selection stale、root entity 不可删时 intent disabled 或返回明确
  产品错误，不能 crash。
- 成功 Delete 后 UI 不继续持有 stale selection；具体选择谁由 Editor 重写计划决定。
- Ctrl+Z / Ctrl+Y 经同一活动文档恢复/重删，不走旁路。
- 自动化测试至少覆盖 controller intent → command stack；不能只测 surface 或 command。

---

## 8. 人工验收

在重做后的 Editor 中使用真实项目和至少一棵三层实体树：

1. 选中含多个组件和多个子实体的父实体；
2. 从正式 Hierarchy Delete 入口删除；
3. 确认整棵子树消失、Hierarchy 无残留、Inspector/selection 无 stale 引用；
4. Undo，确认实体身份、可见属性、父级和兄弟顺序恢复；
5. Redo，确认相同子树再次删除；
6. 保存、关闭并重开 scene，确认持久化结果符合当前命令栈最终状态；
7. 人为制造一个可观测失败条件，确认 UI 显示明确错误且 Scene 未部分改变。

截图只能证明 UI 结果，不替代 identity/component/hierarchy 自动断言。

---

## 9. 验证命令

按开工时仓库最新 preset 执行；Windows 默认只用 MSVC + Ninja：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
python tools\check_include_boundaries.py
python tools\check_ui_architecture_boundaries.py
archmap check
archmap generate
archmap check --generated
python -m pytest tools\archmap\tests -q
git diff --check
```

本批次若只改 ECS/Scene/Documents/UI controller，通常不触发 rendering GPU gate；若实际 Editor
重写文件进入路径分类器要求的 GPU 范围，则必须按当时 `AGENTS.md` 执行严格 GPU gate，禁止
凭本段旧判断跳过。

---

## 10. 文档同步要求

完成时必须诚实更新：

- ECS 文档：adapter 注册 owner、fail-closed 枚举、payload ownership、remap policy。
- Scene World 文档：subtree snapshot/restore transaction、Destroy invariants、index/dirty owner。
- Editor Documents：Delete command 状态机、stable identity、failure/dirty contract。
- Editor：真实 Hierarchy intent → active document command stack 产品路径和 selection owner。
- `CODEBASE_REALITY.md`：只有产品接线与测试都存在后，才可写“Delete 已实现并被消费”。
- convergence macro plan：CV-6 由 deferred 改为 completed，并记录真实 merge/evidence。

---

## 11. 完成定义

以下全部打勾后才可关闭 CV-6：

- [ ] 开工门禁通过，产品文件与 owner 已点名。
- [ ] 任意实际 component 的捕获是 fail-closed，不存在固定白名单或 silent skip。
- [ ] runtime entity references 有显式 remap policy。
- [ ] 递归子树恢复稳定 `SceneEntityId`、全部组件、hierarchy 和 sibling order。
- [ ] capture、delete、restore 任一失败均无部分 Scene 变更。
- [ ] `DeleteEntityCommand` 的 Apply/Revert/Redo 状态机和 command stack cursor 正确。
- [ ] 重做后的 Hierarchy 在默认产品路径真实消费该命令。
- [ ] Delete 后 selection 与错误呈现由明确 UI owner 处理。
- [ ] ECS、Scene、Documents、产品集成测试全部通过。
- [ ] MSVC + Ninja 全量非 benchmark 测试通过。
- [ ] include/UI architecture/ArchMap/generated/diff checks 全部通过。
- [ ] 人工 Editor Delete → Undo → Redo → Save → Reload gate 通过。
- [ ] 架构与 reality 文档同步。

**如果只完成基础设施与命令、没有默认产品消费者，CV-6 仍是未完成。**

---

## 12. 停止条件

出现任一情况立即停止并报告，不自行降级：

1. Editor 重写计划或真实 Hierarchy consumer 尚未获批/点名。
2. 实际组件无法完整枚举，或某个生产组件没有合法 adapter owner。
3. 恢复需要修改持久 Scene schema。
4. SceneWorld 无法提供失败无部分提交的删除/恢复 transaction boundary。
5. 必须公开裸 EnTT registry、引入 ECS → Scene/Editor 反向依赖或进程级可变 singleton 才能继续。
6. 某个 EntityHandle-bearing component 的 remap 语义从仓库证据无法确定。
7. selection、Delete confirmation、root deletion policy 等产品行为出现两个长期合同都合理而当前
   Editor 计划未裁决。
8. 只能用 silent skip、固定白名单、整场景 reload、路径 hash 或其它捷径才能通过局部测试。

这些不是“后续优化项”，而是 CV-6 工业合同尚未成立的证据。
