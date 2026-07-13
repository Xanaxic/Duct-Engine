---
id: editor-app
layer: 12
title: Editor App
status: v1
path: editor-app/app/
group: infrastructure
cmake_targets: [duct_editor_app]
depends_on: [core, platform, application, render-runtime, render-pipeline-forward, pipeline-cache, editor, editor-framework, editor-tools, editor-project, editor-widgets, dgui, imgui-backend, ui-theme, ui-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor App

## 职责

`duct_editor_app` 是 Application/RenderPath 与 editor product workflow 的装配层。它创建
window/RHI/render lifecycle，初始化 native backend 与 `EditorUiRuntime`，把 `UiDrawContext`
交给 `DguiFrame`，再把 Project Manager、Workbench、panels 和 surfaces 组合起来。

## 强制 UI 边界

editor-app 不包含 `<imgui.h>`，不调用 `ImGui::*`，不使用 `ImVec*`/`ImDrawList`/raw texture id。
所有 editor/Project Manager 绘制通过：

```text
ImGuiBackend (native/GPU owner)
  -> EditorUiRuntime (theme/icon/texture service)
  -> DguiFrame + DguiWindowScope/DguiCanvas
  -> editor widgets/surfaces
  -> app-owned state transition and IO
```

backend 的类名保留 `imgui_backend` 只是实现事实；native type 不越过 backend/DGUI boundary。

## Product paths

- 无参数启动进入 Project Manager；`--project` 先经 bootstrap 校验，成功才进入 workspace。
  旧 `--dev-empty-workspace` 已删除。
- `ProjectManagerRenderPath` 创建 DGUI frame/window，并在 normal surface 与 app-private
  `ProjectManagerVisualPreviewRoute` 之间严格二选一。两条 composition route 共用同一 Product
  UI Host、DGUI runtime/backend 和 GPU lifecycle；preview 是受保护视觉 oracle，不是另一套
  native/GPU renderer，也不读取真实项目 IO。
- `EditorRenderPath` 在真实 scene preview 前开启 backend frame，Workbench 在其中创建 DGUI
  frame；viewport texture 使用 `UiTextureHandle`，由 DGUI canvas 绘制。
- shell/panels/widgets/surfaces 只返回 `Result` 与 action intent；controller/document/app
  owner 执行 project IO、native dialog、dirty decision 和 application lifetime。
- custom chrome 的 OS hit-test 由 platform/controller geometry contract 负责；旧 FOV/resize
  native overlay 已删除。

## 生命周期不变量

1. backend `BeginFrame()` 成功后才能 `DguiFrame::Begin()`。
2. DGUI window/canvas 必须在 active DGUI frame 内使用；frame 结束前关闭所有 scopes。
3. backend `EndFrame()` 返回 finalized token 后才允许 render graph UI pass。
4. runtime/backend teardown 前清空所有 borrowed frame state；失败不以默认主题、空图标、
   隐藏窗口或伪造 texture 继续。
5. `EditorProductUiHost` 只有 `Ready` / `FrameActive` 可以借用 live backend；调用顺序和
   lifecycle phase 错误返回 `InvalidState`，无效 descriptor/session identity/尺寸/handle 返回
   `InvalidData`，尚未建立 backend 服务返回 `NotInitialized`。
6. framebuffer resize 在 `Ready` / `FrameActive` 转发 resize controller；`Cold` / `Destroyed` /
   `RebuildPending` 保持 inactive/frozen no-op，`Failed` 显式返回 `InvalidState`。
7. Product UI Host 的 font resolver 是 private generation-bound borrow，只授予 app-private
   `ProjectManagerVisualPreviewRoute`；非法状态或缺失 backend 是 fatal invariant violation，不能
   通过空 resolver 或默认字体继续。

## 验证

`duct_editor.exe --pm-visual-preview` 与 `--pm-visual-preview-scenario <id>` 是 dev-only visual
oracle 入口；`docs/reference/editor-ui/` 保存
基准截图/颜色 ledger。全量 CMake/CTest、include-boundary checker、UI architecture checker
和 icon-role generator check 必须通过。PM2 project-manager spec 不属于 UI0 修改范围。
