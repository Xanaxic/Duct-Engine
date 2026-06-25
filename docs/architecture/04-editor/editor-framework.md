---
id: editor-framework
layer: 10
title: Editor Framework
status: v0
path: engine/ui/editor_framework/
group: editor-ui
cmake_targets: [duct_editor_framework]
depends_on: [core, editor-ui, ecs, scene, resource, camera, serialization, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L10: Editor Framework

## 职责

跨领域编辑器基础设施：Workspace Shell、Viewport 面板、反射上下文、选中上下文、撤销/重做命令栈、
panel/menu/command registry，以及后续编辑器事件总线。
通过显式 registry 对 ECS/Scene 进行反射读写访问。
不依赖 `duct_application`（L12）。

## 当前 v0

- `ViewportPanel` 接收 opaque `EditorTextureId`（由 editor_app 在 imgui_backend 边界从
  `UiTextureId` 转换而来）并绘制，把面板尺寸反馈给 render path。framework 不再依赖
  `duct_imgui_backend` target 或其头文件；仅 PRIVATE 依赖 `imgui::imgui` 本体做 immediate-mode 绘制。
- `EditorReflectionContext` owning `TypeRegistry`、`ComponentInspectorRegistry` 和
  `ComponentEditorRegistry`，启动时注册 Transform 与 CameraComponent 反射/访问器。
- `EditContext` 持有每帧借用的 `SceneWorld*`、`EditorCommandStack` 与 transient `EditorSelection`。
  选中态留在 framework/app，不进入 scene World，也不参与 SceneSerializer。
- `IEditorCommand` / `EditorCommandStack` 提供 apply/revert、显式 `EditorCommandMergeKey` 合并边界、
  redo 清空和 save-point dirty 语义；默认 Execute 不参与 merge，只有同一非零 gesture key 才允许合并。
  命令接收 `IEditorCommandContext&`（非 `SceneWorld&`），由具体 document 模块提供 context 子类。
- `IEditorCommandContext` / `EditorDocumentType` 是 document-agnostic 的命令上下文抽象，供
  `duct_editor_documents` 等 document 模块实现具体 context（如 `SceneCommandContext`）。
- `EditorPanelRegistry` / `EditorMenuRegistry` / `EditorCommandRegistry`：进程内注册项，
  身份为"稳定字符串名 + interned handle"（FNV-1a 派生），不持久化。重复 stableName 注册返回
  `Err`。registry 拷贝 string 进自身 storage，不保留调用方 string_view。`EditorMenuRegistry`
  在 shell-owned menu bar 内绘制菜单项；点击菜单项后通过 `EditorCommandRegistry` 执行命令，
  command handler 返回的 `Err` 由 registry 报告给调用方；`EditorShell` 记录 UI 激活失败并保持
  当前 draw tick 继续，避免菜单/工具栏命令错误中断整帧渲染。
  `PlannedStubPanel` 只作为尚未实现 surface 的稳定占位，Draw 显示 "Not implemented"。
- `EditorServices` borrowed-services bag：每帧传入 panel/menu/command/input/tools/
  projectSession/documents，避免全局单例。EditorHost 在每帧组装并注入。
- `EditorShell`：Workspace 客户区 UI owner。绘制 caption/menu row、toolbar、稳定 dockspace
  (`duct.editor.main_dockspace`) 与 status bar；Phase A 不绘制 custom window chrome 按钮、不注册
  platform hit-test region。toolbar 依据 active document/project dirty state 与 command stack 禁用
  Save/Undo/Redo 等不可用命令。panel 主路径是 `EditorPanelRegistry::DrawAll()`，host 不再直接逐个绘制面板。
- `EditorLayoutManager`：dock 状态唯一所有者（`io.IniFilename = nullptr`）。Load 按优先级
  （user project → project-recommended → global user → built-in default）加载 .ini blob，
  失败降级并记录 diagnostic。Save 用 `SaveIniSettingsToMemory` 原子写。ResetToBuiltInDefault
  丢弃当前 dock 状态。ApplyDockBuilderLayout 接受 shell 生成的 dockspace id 和实际 dockspace size，
  先设置 root node size，再用稳定 ImGui Label（`Title###stableName`）程序化构建默认布局，只在无用户
  布局/reset 时运行。`Load` 必须在 app/host 已创建真实 ImGui context 后、首帧 shell/panel window 创建前调用。
  `BuildDefaultLayoutIni` 只能在真实 dockspace 上已经应用 built-in default 后序列化，避免 transient
  空 ImGui context 写出错误 default_layout.ini。
- `WriteReflectedProperty` 是 framework 层共享写回策略：通过 `PropertyInfo::SetRawValue` 写组件字段，
  并在 Transform 写回前预检 dirty 协议、写回后统一进入 Transform dirty 协议，供 Inspector 命令与后续
  gizmo 命令复用。预检失败不得修改 ECS 值。
- `EditorActionRegistry` / `EditorBindingRegistry` / `EditorInputSystem`：action
  为稳定字符串注册，binding 决定 context/chord；`EditorInputSystem::ResolveFrame` 输出每帧
  `EditorActionState` 列表，处理 context 优先级（Global/Workspace/Panel/Viewport/Gizmo/Modal/
  TextEditing）、Continuous/Trigger/Axis 语义、repeat-keydown 抑制和 ImGui 文本捕获抑制。
  `EditorBuiltinActions` 注册内置 action + 默认 binding 集。
- `EditorInputChord`：key + modifier + axis + held-mouse-button 组合，文本 format/parse
  双向 round-trip；`EditorInputContext` 枚举。
- `EditorSettings`：editor_settings.json schema/path/atomic write/recovery；
  持久化 `EditorViewportCameraTuning`（飞行速度），重启后恢复。
- `EditorViewportCameraTuning`：飞行相机速度调节参数，经 EditorSettings 持久化。
- `ViewportNavigationTool`：RMB+鼠标 editor camera 轨道，WASD/QE/Shift 飞行，
  RMB+滚轮实时调速（几何级数 clamp 后写 EditorSettings），FOV 滚动条。
- `EditorDebugDrawList`：CPU-side draw primitive list，供 editor-app 端
  grid overlay 消费；grid 是 CPU scaffold 生成 draw calls，不经 frame-graph GPU pass。
- `EditorDocumentRegistry`：DocumentId → IEditorDocument 映射，当前 host 使用 one-active-document 策略。
- `EditorProjectSession`：持有当前 `config::Project`（不拆字段），暴露 projectName /
  contentRoot / projectPath 访问器；Editor-side session，不直接操控 Application/VFS mount。
- `EditorDocument` / `EditorDocumentId`：DocumentId 派生自 AssetId/源路径（非随机 Guid）；
  IEditorDocument 接口提供 dirty/save 语义。
- `EditorTransaction`：document-scoped transaction 抽象；工具拖拽通过 active document 调用
  `Begin`/`Preview`/`Commit`，切换工具或关闭 editor host 时显式 `Cancel`。
- 仍不依赖 `duct_application`；Application/RenderPath 接线只属于 `editor-app`。
