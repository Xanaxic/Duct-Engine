---
id: editor-app
layer: 12
title: Editor App
status: v0
path: editor-app/app/
group: infrastructure
cmake_targets: [duct_editor_app]
depends_on: [core, application, editor, editor-framework, imgui-backend]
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
组合 ScenePreviewRenderPath(ViewportTexture + ExternalSceneCameraView)、ImGui backend、DockSpace、
ViewportPanel、HierarchyPanel、writeable InspectorPanel，并持有 v0 scene binding、`EditContext`
命令栈、Save 菜单、Edit → Undo/Redo 菜单和 app 侧 `editor_scene_file_io` 原子保存写盘 helper。

Scene binding 当前是项目默认场景 v0 契约：`duct_editor --project <path>` 将 `.ductproj` 传给
`ApplicationDesc::projectPath`，Application 挂载项目 `content_root` 到 `/project`。启动时读取
`EngineContext::project->defaultScene`；文件存在则加载到空 `SceneWorld`，文件缺失则创建 root + light
最小场景并要求首次 Save。File -> Save 仍经同一 defaultScene 写入项目内容根；写盘先落同目录 temp
文件，flush/close 成功后原子替换目标，避免普通保存失败截断旧 scene 文件。该 v0 不是断电/进程崩溃级
durability 合同；那需要后续补平台级 file/directory sync 策略。保存成功后命令栈
`MarkSavePoint()`，后续 dirty 状态由 `EditorCommandStack::IsDirty()` 与首次保存要求共同决定。Ctrl+Z/Ctrl+Y
经 app 侧 shortcut policy 接入；ImGui keyboard capture 时消费不执行，repeat keydown 消费但不重复 undo/redo。
无 project 是明确的空场景启动模式：0 个 scene 实体、无保存目标、Save 菜单不可用；若直接调用 Save 仍显式返回错误。编辑器相机
不进入 scene World，不序列化，而是由 editor app 每帧提交 `SceneCameraView` 给 preview path。无 file
picker、Open/SaveAs、多场景 tab。
