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
native chrome coordination，以及 command registry。它持有每帧 borrowed `Services`，
但不拥有 Application、backend、native context 或产品 workflow state。

## UI 边界

- `Services::dguiFrame` 是 command/product-surface projection 的 active frame borrow；需要绘制的调用者
  在缺少 active DGUI frame 时返回 `Err`。
- framework 不定义菜单树或菜单绘制 owner。正式主菜单是 editor-app 内部的
  `EditorProductMainMenu` composition，只返回 typed intent；稳定命令由 app-private
  `CommandRouter` 通过 framework `CommandRegistry` 执行。
- framework 不定义 Pane、Dock topology 或 Workspace persistence。正式 Pane composition、布局事务与
  `editor_workspace.json` 持久化由 app-private product Workspace owner 管理；DGUI 只提供底层 runtime。
- `ChromeController` 只协调 Duct-owned chrome geometry 与平台命令，不拥有 workspace layout。

## 服务与状态

`Services` 借用 theme/runtime、reflection、edit context、input、tools、
documents、project session 和 owner window。panel/widget 只返回本帧 `Result`/interaction，
命令执行、dirty state、native dialog 和持久化仍由 editor-app/document owners 管理。

命令 handler 的 `CanExecute` 返回 `Result<CommandAvailability>`，其中 `executable` 与
不可用原因由 handler 一次回答，`reason` 只借用静态字符串。Registry 原样转交该回答；菜单与
surface 不另判断可用性。Router 对不可执行的用户命令返回 Ok，保持 no-op 语义。

`Settings` 是 version 3 的进程级偏好数据合同；`[ui].scale` 只接受
`100_percent`、`125_percent`、`150_percent`，旧版本缺少该字段时迁移为 100%。framework 只负责
解析与原子写入，不拥有加载时机、产品切换或 commit point；这些属于 editor-app 的 bootstrap session。

## 输入绑定与分发边界

`ActionRegistry` / `BindingRegistry` / `InputSystem` 继续提供动作身份、chord 和 context 解析。
文件夹创建、重命名、进入与上一级使用现有 Panel context，Delete 使用已有动作；不按 Pane 扩大
`InputContext`。这些设施不持有逻辑焦点，也不查询 ImGui active ID。Workbench 在实际原生回执后
确定唯一目标，文件夹与取消动作交给产品处理器，其余进入原有 CommandRouter；启动校验使用同一
处理器分类，保证每个 Trigger 都有真实消费者。按键拦截与执行分离，不重新建设 Registry。

## 已移除的旧面

旧 `editor_ui::PropertyRenderer`、旧 ImGui property path、raw texture id 和临时 FOV overlay
不再是兼容 contract。Inspector 通过 reflection 构造 typed property view，并用 DGUI typed edit
controls 提交到 document command stack；不把旧 native implementation 搬回去。

## 验证

framework unit tests 只验证 command/reflection/input/settings/error contracts；native UI
behavior 由 DGUI tests、editor app smoke、正式产品交互 gate 和人工视觉验收验证。历史 fake preview
图片不定义 framework 行为。production framework 目录的 include/call scan 必须没有 ImGui native access。
