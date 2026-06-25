---
id: editor-app
layer: 12
title: Editor App
status: v0
path: editor-app/app/
group: infrastructure
cmake_targets: [duct_editor_app]
depends_on: [core, application, editor, editor-framework, editor-tools, imgui-backend, imgui-theme]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor App

## 职责

编辑器的 Application 层边界。
通过注入 `RenderPathFactory` 并将 `duct_editor_panels`
连入应用生命周期来包装 `duct_application`。

这是编辑器栈中**唯一**允许包含 `engine/application/` 头文件的库。
面板与控件**不得**依赖本库。

## 禁止包含

- `engine/application/internal/application_internal.h`（内部实现头，限 application.cpp / game_loop.cpp 使用）

## E0 状态

`duct_editor_app` 已通过 `ApplicationDesc::renderPathFactory` 注入 `EditorRenderPath`。当前 editor render path
只保留 RenderPath 边界：ScenePreviewRenderPath(ViewportTexture + ExternalSceneCameraView)、ImGui backend、
viewport texture registration/sampler 和 swapchain ImGui frame-graph pass。Editor 内部服务已收进
`EditorHost`：`EditorShell` / panel registry / layout manager / ViewportPanel、HierarchyPanel、
writeable InspectorPanel、ProjectPanel、`EditorReflectionContext`、`EditContext` 命令栈、
v0 scene binding、Save 菜单、Edit → Undo/Redo 菜单、View → Reset Layout、viewport camera、
editor-side event routing，以及 `EditorThemeRuntimeStore`。`EditorHost` 不持有 `EngineContext`，
每帧通过参数借用 Application-owned services；`EditorServices` 由 `EditorHost` 填充
theme/reflection/editContext、panel/menu/command registries、layout、input、tool manager、
document registry 和 project session。Workspace dockspace 由 `EditorShell` 生成稳定 id
(`duct.editor.main_dockspace`)，panel 绘制主路径是 `EditorPanelRegistry::DrawAll()`。
`EditorHost::Initialize` 解析 global user layout、project-recommended layout 和 project-scoped
user config 路径；`EditorRenderPath::Tick` 在 ImGui backend/context 初始化后、首次 `BeginFrame`
前调用 `EditorHost::LoadLayoutIfNeeded()`，因此 dock layout load 发生在真实 ImGui context 上，
且早于 shell/panel window 创建。

ImGui backend/context 初始化后、首个 editor UI draw 前，`EditorRenderPath` 通过 `EditorHost`
执行三段式主题流程：
`MakeThemeSource(DuctIndustrialGraphite)` → `ResolveThemeTokens(fontResolver, dpiScale)` →
`ApplyThemeToImGuiStyle` + `EditorThemeRuntimeStore::Apply`。当前 backend 仍只有单个内置 ImGui font atlas；
editor app 提供显式 resolver，只接受内置主题声明的 `ImGuiDefault/Regular` 字体 spec；未知 family/style、
非法 size 或缺失 ImGui context 都返回 Err，不做 silent fallback。

Scene binding 当前是项目默认场景 v0 契约：`duct_editor --project <path>` 将 `.ductproj` 传给
`EditorBootstrap`，先经 `LoadProject` 校验，成功后才传给 `ApplicationDesc::projectPath`，
Application 挂载项目 `content_root` 到 `/project`。启动时读取
`EngineContext::project->defaultScene`；文件存在则加载到空 `SceneWorld`，文件缺失则创建 root + light
最小场景并要求首次 Save。File -> Save 仍经同一 defaultScene 写入项目内容根；写盘先落同目录 temp
文件，flush/close 成功后原子替换目标，避免普通保存失败截断旧 scene 文件。该 v0 不是断电/进程崩溃级
durability 合同；那需要后续补平台级 file/directory sync 策略。保存成功后命令栈
`MarkSavePoint()`，后续 dirty 状态由 `EditorCommandStack::IsDirty()` 与首次保存要求共同决定。Ctrl+Z/Ctrl+Y
经 app 侧 shortcut policy 接入；`EditorRenderPath` 在 host frame 前开启 ImGui frame，并把当前
ImGui capture state 注入 `EditorHost`，因此 ImGui keyboard capture 时消费不执行，repeat keydown
消费但不重复 undo/redo。
启动入口由 `EditorBootstrap` 决策：无参数进入 Project Launcher 模式；`--project <path>` 校验失败
进入 Project Launcher 错误状态；空 workspace 只允许通过 `--dev-empty-workspace` 显式开发调试路径进入。
dev-empty workspace 是 0 个 scene 实体、无保存目标、Save 菜单不可用；若直接调用 Save 仍显式返回错误。
编辑器相机不进入 scene World，不序列化，而是由 editor app 每帧提交 `SceneCameraView` 给 preview path。
Project Launcher 当前是独立 `ProjectLauncherRenderPath` 骨架：使用 native titlebar + ImGui 客户区，
通过 CMake 注入的 launcher 专用 engine config 绝对路径创建较小且 resizable 的 OS 窗口
（不改变 workspace 默认窗口尺寸）；`RunProjectLauncher` 在进入 `Application::Create` 前显式预检
该 config 文件存在，避免 `LoadEngineConfig` 缺文件默认化。Launcher 显示 recent-projects 空状态和
startup error，不创建 ScenePreviewRenderPath/EditorHost，也不回退到 workspace。
ProjectIndex 数据模型与 atomic IO 已在 `duct_editor_project` 工具层提供；Project Launcher
尚未接线该 index，Create/Open/Import/Scan/Remove/Reveal UI actions 仍在后续批次。
技术债：当前 launcher skeleton 在 app 层 render path 内直接调用 Dear ImGui immediate API；后续应抽出
editor UI adapter/widgets，避免 Project Launcher 上层长期直接依赖 ImGui 调用。
无 file picker、Open/SaveAs、多场景 tab。
