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

跨领域 editor foundation：reflection/edit context、selection、command/document/input state、
native chrome coordination，以及 command registry。它持有每帧 borrowed `EditorServices`，
但不拥有 Application、backend、native context 或产品 workflow state。

## UI 边界

- `EditorServices::dguiFrame` 是 command/product-surface projection 的 active frame borrow；需要绘制的调用者
  在缺少 active DGUI frame 时返回 `Err`。
- framework 不定义菜单树或菜单绘制 owner。正式主菜单是 editor-app 内部的
  `EditorProductMainMenu` composition，只返回 typed intent；稳定命令由 app-private
  `EditorCommandRouter` 通过 framework `EditorCommandRegistry` 执行。
- framework 不定义 pane、dock topology 或 workspace persistence。正式 pane composition、布局事务与
  `workspace_layout.duct` 持久化由 app-private product workspace owner 管理；DGUI 只提供底层 runtime。
- `EditorChromeController` 只协调 Duct-owned chrome geometry 与平台命令，不拥有 workspace layout。

## 服务与状态

`EditorServices` 借用 theme/runtime、reflection、edit context、input、tools、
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

framework unit tests 只验证 command/reflection/input/settings/error contracts；native UI
behavior 由 DGUI tests、editor app smoke、正式产品交互 gate 和人工视觉验收验证。历史 fake preview
图片不定义 framework 行为。production framework 目录的 include/call scan 必须没有 ImGui native access。
