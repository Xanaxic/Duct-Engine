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

具体编辑器文档类型及其命令上下文的实现层。每个文档类型（Scene / Material / Blueprint / …）
提供自己的 `IEditorCommandContext` 子类，持有该文档类型命令在 apply/revert 时所需的活态，
并实现该文档类型的具体 `IEditorCommand` 子类。

本模块是 `duct_editor_framework` 之上的一层具体实现：framework 提供 document-agnostic 的
`IEditorCommand` / `IEditorCommandContext` / `EditorCommandStack` 抽象，documents 提供场景
相关的具体命令与上下文。依赖方向严格单向：`documents → framework`，不允许反向。

## 依赖

- `duct_editor_framework`：`IEditorCommand`、`IEditorCommandContext`、`EditorCommandStack`、
  `EditorDocumentType`、`EditorReflectionContext`、`WriteReflectedProperty`。
- `duct_scene`：`SceneWorld`（`SceneCommandContext` 借用引用，命令在 apply/revert 时解析实体）。
- `duct_ecs`：`ComponentEditorRegistry`、`EntityHandle`。
- `duct_core`：`SceneEntityId`、`PropertyInfo`、`Result`、`ErrorCode`。

不依赖 `duct_application`（L12）、`duct_editor_panels`（L11）、`duct_imgui_backend`（L7）。

## 当前 v0

- `SceneCommandContext`：`IEditorCommandContext` 的 Scene 文档实现，持有 `SceneWorld&` 借用引用，
  `DocumentType()` 返回 `EditorDocumentType::Scene`，`World()` 访问器供 scene 命令解析实体。
- `SceneDocument`：借用 `SceneWorld`、`SceneSerializer` 与当前 edit context 的
  `EditorCommandStack`；保存成功后标记 save point，`IsDirty()` 由命令游标与 initial-save
  状态共同决定。
- `CreateEntityCommand`：构造时分配稳定 `SceneEntityId`，首次 Apply 与 Redo 都通过
  `SceneWorld::CreateEntityWithId` 消费同一身份；可设置初始名称和父级，配置失败时回滚
  新实体。`EntityId()` 让未来 UI 在提交命令前获得可用于 selection 的持久身份。
- `ReparentEntityCommand`：创建命令时记录 before/after 父 `SceneEntityId` 与有父状态下的
  sibling index；Apply/Revert 通过 `SceneWorld::SetParentAt` 恢复会话内精确兄弟序位，
  不直接修改 `Parent` / `Children` 组件。
- `SetTrivialReflectedPropertyCommand`：以 `SceneEntityId` 寻址，Apply/Revert 时通过
  `SceneCommandContext::World()` 重新解析实体，避免把 runtime handle 存成可撤销命令身份。
  Apply/Revert 接收 `IEditorCommandContext&` 并 `dynamic_cast` 到 `SceneCommandContext*`；
  类型不匹配返回 `Err`，不静默 fallback。覆盖 v0 Inspector 的 trivial value 子集
  (`Bool`/`Int32`/`Float32`/`Float3`/`Enum`)；非平凡或引用型属性返回显式错误。
- `SetTransformCommand`：同样以 `SceneEntityId` 寻址，通过 `SceneWorld::SetTransform`
  写回并进入统一 transform dirty queue。

当前没有 `DeleteEntityCommand`。现有 `SceneSerializer` 只支持向空 World 加载整场景固定组件
集合，ECS 也没有 fail-closed 的任意组件枚举/快照/恢复合同，不能安全实现递归子树删除的
完整 undo。正式实施合同见
`docs/plans/batch-cv-6-delete-subtree-snapshot-spec.md`：它不是可独立提前合并的前置地基，
只在 Editor 重写进入可编辑 Hierarchy 时激活，并要求 ECS 快照、Scene 事务恢复、
`DeleteEntityCommand` 与默认产品 Delete consumer 同批闭合。禁止在 documents 层维护固定
组件白名单或复制 SceneSerializer 格式。

## 设计决策

- **命令上下文而非 SceneWorld 直传**：`EditorCommandStack::Execute/Undo/Redo` 接收
  `IEditorCommandContext&` 而非 `SceneWorld&`，使同一命令栈机制可服务于 Scene / Material /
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
