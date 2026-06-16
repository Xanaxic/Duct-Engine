---
id: editor-app
layer: 12
title: Editor App
status: v0
path: editor-app/app/
group: infrastructure
cmake_targets: [duct_editor_app]
depends_on: [core, application, editor, imgui-backend]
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
组合 ScenePreviewRenderPath(ViewportTexture)、ImGui backend、DockSpace、ViewportPanel、HierarchyPanel、
writeable InspectorPanel，并持有 v0 scene dirty 状态与 Save 菜单。

Scene save 当前是项目默认场景 v0 契约：`duct_editor --project <path>` 将 `.ductproj` 传给
`ApplicationDesc::projectPath`，Application 挂载项目 `content_root` 到 `/project`，File -> Save 经
`EngineContext::project->defaultScene` 解析写入项目内容根。无 project 时 Save 显式返回错误；无
file picker、Open/SaveAs、多场景 tab 或 Undo/Redo。
