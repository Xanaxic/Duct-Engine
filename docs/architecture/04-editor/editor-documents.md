---
id: editor-documents
layer: 10
title: Editor Documents
status: v0
path: engine/ui/editor_documents/
group: editor-ui
cmake_targets: [duct_editor_documents]
depends_on: [core, editor-framework, ecs, scene]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L10: Editor Documents

## 职责

场景编辑命令与命令上下文的实现层。产品 `SceneDocument` 由 `editor-app/app/workbench/document/`
所有，负责 source identity、保存与 dirty 状态；本模块不另建文档实现。
`DocumentType` 的 Material / Blueprint / Prefab / Animation / Graph / Timeline 没有对应实现类，不得把枚举成员写成已实现文档类型。

本模块是 `duct_editor_framework` 之上的一层具体实现：framework 提供 document-agnostic 的
`ICommand` / `ICommandContext` / `CommandStack` / `CompositeCommand` 抽象，documents 提供场景
相关的具体命令与上下文。依赖方向严格单向：`documents → framework`，不允许反向。

## 依赖

- `duct_editor_framework`：`ICommand`、`ICommandContext`、`CommandStack`、`CompositeCommand`（顺序执行、逆序撤销与失败补偿）、
  `DocumentType`、`ReflectionContext`、`WriteReflectedProperty`。
- `duct_scene`：`SceneWorld`（`SceneCommandContext` 借用引用，命令在 apply/revert 时解析实体）。
- `duct_ecs`：`ComponentEditorRegistry`、`EntityHandle`。
- `duct_core`：`SceneEntityId`、`PropertyInfo`、`Result`、`ErrorCode`。

不依赖 `duct_application`（L12）或 `duct_imgui_backend`（L7）。

## 当前 v0

- `SceneCommandContext`：`ICommandContext` 的 Scene 文档实现，持有 `SceneWorld&` 借用引用，
  `DocumentType()` 返回 `DocumentType::Scene`，`World()` 访问器供 scene 命令解析实体。
- `CreateEntityCommand`：构造时分配稳定 `SceneEntityId`，首次 Apply 与 Redo 都通过
  `SceneWorld::CreateEntityWithId` 消费同一身份；Create Empty / Empty Child 经 coordinator 消费。可设置初始名称和父级，配置失败时回滚
  新实体。`EntityId()` 让调用方在提交命令前获得可用于 selection 的持久身份。
- `CreateMeshEntityCommand`：工厂 `Create(CreateMeshEntityDesc)` 持有调用方分配的
  `SceneEntityId`、名称、Transform、可选 parent 与 mesh/material `AssetId`。`Apply` 按
  CreateEntityWithId → SetName → SetTransform → 可选 SetParent → Add `MeshRenderer`
  顺序执行，任一步失败销毁半成品；`Revert` 按持久身份销毁。命令不写 selection，也不识别
  产品 sample 或 builtin 目录；具体产品动作负责选择正式资源。
- `CreateDirectionalLightCommand`：构造时分配稳定 `SceneEntityId`，Apply 创建名为
  `Directional Light` 的实体并添加默认 `DirectionalLight`（castsShadow=false）；失败回滚半成品，
  Undo 删除实体，Redo 复用身份。Editor 的 `Create → Light → Directional` 通过命令栈消费，
  coordinator 在提交后选中新对象；阴影与 bias 继续由现有 Inspector 属性命令编辑和保存。
- `RenameEntityCommand`：记录稳定 `SceneEntityId` 及 before/after 名称；Apply/Revert 重新解析实体
  并调用 `SceneWorld::SetName`，无名对象也可往返。coordinator 在创建命令前去掉首尾空白，
  空名或名称不变时不提交，不使用 merge key。Hierarchy 编辑目标、草稿与聚焦属于产品 UI 状态。
- `ReparentEntityCommand`：创建命令时记录 before/after 父 `SceneEntityId` 与有父状态下的
  sibling index，以及 before/after local TRS。先 ComputeWorldTransforms 再由 child/destination
  LocalToWorld 分解 after-local，失败不改 authored 状态。Apply 写 parent/index/after-local；
  Revert 写 parent/index/before-local，保持世界矩阵；不直接修改 Parent / Children。
  `CreateReparentEntitiesCommand` 过滤选中子孙，按选择顺序计算执行时兄弟位置并合成一个撤销步；
  Set Parent / Clear Parent 由 coordinator 消费，`CanReparentEntities` 查询成环及可执行目标。
- `SetTrivialReflectedPropertyCommand`：以 `SceneEntityId` 寻址，Apply/Revert 时通过
  `SceneCommandContext::World()` 重新解析实体，避免把 runtime handle 存成可撤销命令身份。
  Apply/Revert 接收 `ICommandContext&` 并 `dynamic_cast` 到 `SceneCommandContext*`；
  类型不匹配返回 `Err`，不静默 fallback。覆盖 v0 Inspector 的 trivial value 子集
  (`Bool`/`Int32`/`Float32`/`Float3`/`Quat`/`Enum`)；非平凡或引用型属性返回显式错误。
- `SetTransformCommand`：同样以 `SceneEntityId` 寻址，通过 `SceneWorld::SetTransform`
  写回并进入统一 transform dirty queue。`CreateSetTransformsCommand` 合成整批一个撤销步；
  `CreateResetTransformsCommand` 保留其它 local 分量并跳过目标值相同的对象，空工作返回 null 命令。
  `CaptureTransformTargets` 冻结选中根的 before-local/world/parent-world；
  `TransformChangesFromWorldDelta` 从冻结矩阵求每帧候选 local，整批分解成功后才交给 preview mutation。
  世界 delta 可绕共同轴心或各自原点；多对象 gizmo 的一个 Transaction 由产品 session 所有。
- `InstantiateSubtreeCommand`：共享只读 move-only SubtreeSnapshot，保存创建时生成的旧→新
  ID / Tag 保留映射与根放置、名称。Apply 调用 SceneWorld::RestoreSubtreeWithIds；Revert
  经新根 ID 销毁整棵子树，Redo 使用同一 ID、名称与 Tag 决定，不写选择。
  `CreateDuplicateEntitiesCommand` 现抓选中根快照并追加到原父级，返回原选择的副本 ID；
  `CreatePasteEntitiesCommand` 共享剪贴板快照与复制时根的世界矩阵；无父级参数，全部根
  放到顶层。可选世界平移用于视口菜单落点粘贴，整批平移世界矩阵后相对 identity 分解
  成根 local，保持旋转、缩放与相对位置。分解失败不提交，整批成功
  才提交。多根合成一个 CompositeCommand。两工厂一次收集 Name 到局部集合，从快照元数据
  读取根名，空闲则保留，冲突才编号；仅冲突时去掉末尾 `.NNN`（恰好三位数字），
  从 `.001` 起取最小空闲编号，超过 999 继续 `.1000`，无名根及子级名称不变。
  使用现有 FindByTag 与局部集合决定逐实体 Tag 保留；不建立索引或跨帧缓存。
  `CaptureSceneClipboard` 捕获选中根快照与世界矩阵，名称与 Tag 同源于快照元数据；
  coordinator 不记录复制来源或父级，Copy / Cut 剪贴板均可重复粘贴，文档切换保留。
  `MedianWorldOrigins` 计算非空目标列表的世界原点平均值，由 gizmo Median 和视口 Paste 共用。
- `DeleteEntityCommand`：只保存 root `SceneEntityId` 与 move-only
  `SubtreeSnapshot`。`Create` 在同一 SceneWorld 上完成捕获，`Apply` 销毁，`Revert` 恢复，
  `Redo` 通过持久 ID 再次销毁；未登记组件或任一 SceneWorld 预检失败时不产生命令或不增加历史。

- `CreateDeleteEntitiesCommand`：接收完整的选中 ID，在内部过滤选中子孙；在捕获任何快照前，读取根的兄弟
  位置并降序稳定排序，无父根排最后并保留输入顺序。单根直接返回 DeleteEntityCommand，多根
  返回 CompositeCommand。逆序撤销因而先恢复较小兄弟位置；共享模块私有 FindSiblingIndex 和公共 FilterSelectedRoots，
  不改变 SceneWorld 快照恢复合同。

- `FilterSelectedRoots`：按输入顺序保留没有选中祖先的对象，解析失败返回错误，不改场景。
  删除、重父、多对象变换及 editor-app 的 Frame Selected 共用这份祖先过滤；视图定位随后
  遍历根的子树，与文档命令共享选择语义，但不进入 CommandStack。

递归删除的组件枚举、快照、恢复和层级事务由 ECS/SceneWorld 所有，documents 不维护固定组件
白名单，也不复制 `Serializer` 文件格式。`Serializer` 仍只负责 scene 文件的
load/save；`DeleteEntityCommand` 的 undo/redo 不经过 serializer。

## 命令与文档边界

- **命令上下文而非 SceneWorld 直传**：`CommandStack::Execute/Undo/Redo` 接收
  `ICommandContext&` 而非 `SceneWorld&`，使同一命令栈机制可服务于 Scene / Material /
  Blueprint / Graph / Timeline 等多种文档类型。命令在 apply/revert 内部 downcast 到自己期望的
  具体上下文类型，类型不匹配即 `Err`。
- **SceneEntityId 作为命令身份**：undo/redo 命令可能跨 UI 帧执行，期间层级编辑会使 runtime
  `EntityHandle` 失效。命令存储持久 `SceneEntityId`，在 apply/revert 时通过 `SceneWorld` 重新解析。
- **层级 owner 保持在 SceneWorld**：documents 命令只保存持久身份和会话序位，不直接写 ECS
  hierarchy component。循环检查、父子双向一致性、精确插入和 dirty 协议都由 SceneWorld
  公共原语执行。
- **模型命令不拥有 UI 状态**：Create/Reparent 不持有 selection、不触发重绘，也不注册
  action/menu/binding；UI 重写批次只负责构造命令并提交到活动文档命令栈。
- **documents 单向依赖 framework**：framework 不知道 documents 的存在；documents 实现 framework
  的接口。这保证 framework 可被非 scene 文档类型复用，且 framework 测试不需要拉入 scene 依赖。
