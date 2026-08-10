---
id: editor-framework
layer: 10
title: Editor Framework
status: v1
path: engine/ui/editor_framework/
group: editor-ui
cmake_targets: [duct_editor_framework]
depends_on: [core, editor-widgets, dgui, ui-runtime, ecs, scene, resource, camera, serialization, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L10: Editor Framework

## 职责

跨领域 editor foundation：shell、viewport panel、reflection/edit context、selection、
command stack，以及 panel/menu/command registries。它持有每帧 borrowed `EditorServices`，
但不拥有 Application、backend、native context 或产品 workflow state。

## UI 边界

- `EditorServices::dguiFrame` 是 panel/shell 绘制的必需 owner；没有 active DGUI frame 直接返回
  `Err`。
- `EditorShell` 通过 `DguiWindowScope`、DGUI dockspace owner 和 editor widgets 组织 workspace
  chrome、panel registry 和 layout；不包含 `<imgui.h>`，不链接 native UI target。
- `ViewportPanel` 接收 `ui_runtime::UiTextureHandle`，用 DGUI canvas 绘制 viewport texture，
  反馈 content rect/size 给 render path；不暴露 raw `ImTextureID`。
- `EditorPanelContext` 只传 Duct-owned texture handle、service bag 和 viewport flags；旧
  `EditorTextureId` raw seam 已删除。
- layout manager 只读写 Duct-owned versioned layout blob 和路径，不调用 native DockBuilder/ini
  API。旧无版本/native layout 文件不会被迁移或覆盖；Load 只返回 explicit recovery report，
  用户后续显式 Save 才写入新格式。built-in layout descriptor 必须透传当前活动
  `DguiContext`，由 DGUI 验证 dockspace capability 的 generation 与 frame 归属；framework 不自行
  推断 native context identity。

## 服务与状态

`EditorServices` 借用 theme/runtime、reflection、edit context、registries、layout、input、tools、
documents、project session 和 owner window。panel/widget 只返回本帧 `Result`/interaction，
命令执行、dirty state、native dialog 和持久化仍由 editor-app/document owners 管理。

`EditorSettings` 是 version 3 的进程级偏好数据合同；`[ui].scale` 只接受
`100_percent`、`125_percent`、`150_percent`，旧版本缺少该字段时迁移为 100%。framework 只负责
解析与原子写入，不拥有加载时机、产品切换或 commit point；这些属于 editor-app 的 bootstrap session。

## 已移除的旧面

旧 `editor_ui::PropertyRenderer`、旧 ImGui property path、raw texture id 和临时 FOV overlay
不再是兼容 contract。Inspector 通过 reflection 构造 typed property view，并用 DGUI typed edit
controls 提交到 document command stack；不把旧 native implementation 搬回去。

## 验证

framework unit tests 只验证 registry/command/reflection/layout/error contracts；native UI
behavior 由 DGUI tests、editor app smoke、正式产品交互 gate 和人工视觉验收验证。历史 fake preview
图片不定义 framework 行为。production framework 目录的 include/call scan 必须没有 ImGui native access。
