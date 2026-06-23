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
- `SetTrivialReflectedPropertyCommand`：以 `SceneEntityId` 寻址，Apply/Revert 时通过
  `SceneCommandContext::World()` 重新解析实体，避免把 runtime handle 存成可撤销命令身份。
  Apply/Revert 接收 `IEditorCommandContext&` 并 `dynamic_cast` 到 `SceneCommandContext*`；
  类型不匹配返回 `Err`，不静默 fallback。覆盖 v0 Inspector 的 trivial value 子集
  (`Bool`/`Int32`/`Float32`/`Float3`/`Enum`)；非平凡或引用型属性返回显式错误。

## 设计决策

- **命令上下文而非 SceneWorld 直传**：`EditorCommandStack::Execute/Undo/Redo` 接收
  `IEditorCommandContext&` 而非 `SceneWorld&`，使同一命令栈机制可服务于 Scene / Material /
  Blueprint / Graph / Timeline 等多种文档类型。命令在 apply/revert 内部 downcast 到自己期望的
  具体上下文类型，类型不匹配即 `Err`。
- **SceneEntityId 作为命令身份**：undo/redo 命令可能跨 UI 帧执行，期间层级编辑会使 runtime
  `EntityHandle` 失效。命令存储持久 `SceneEntityId`，在 apply/revert 时通过 `SceneWorld` 重新解析。
- **documents 单向依赖 framework**：framework 不知道 documents 的存在；documents 实现 framework
  的接口。这保证 framework 可被非 scene 文档类型复用，且 framework 测试不需要拉入 scene 依赖。
