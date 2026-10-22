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
- `ViewportCameraState` 携带 Perspective / Top / Front / Left / Right、orthographicHeight 和显式
  focusDistance。观察点为 position + forward × focusDistance；有限距离下限钳到 0.001，非有限值
  在相机入口返回 Err。投影切换绕同一观察点，透视转正交按当前 vFOV 与距离换算高度，正交转
  透视按高度反算距离，不再从构造平面反推。Frame Selected / All 同步设置观察距离。导航工具在
  正交视图中只沿平面平移、只改高度缩放，不改变 yaw/pitch、观察距离或法向位置。相机轴向
  由 BuildViewportCameraAxes 共用；Right 从 +X 看向 -X，Left 从 -X 看向 +X，两者沿 ZY 平面
  的水平平移互为镜像。投影矩阵与拾取射线的生成、
  稳定槽位集合、布局/active、相机持久化由 editor-app 拥有，framework 不保存第二份状态。
  nearPlane 是透视近裁剪设置；正交深度区间为 [-farPlane, farPlane]，支持相机平面两侧的物体。
  工具描述显式传入 orthographic，经 editor_widgets 传给 DGUI gizmo，不从矩阵元素推断投影种类。

## 服务与状态

`Services` 借用 theme/runtime、reflection、edit context、input、tools、
documents、project session 和 owner window。panel/widget 只返回本帧 `Result`/interaction，
命令执行、dirty state、native dialog 和持久化仍由 editor-app/document owners 管理。

`CommandStack::EditSequence()` 是作者写入边界的单调序号，不是undo cursor或保存版本。
每次实际进入Apply/Revert（含合并拖动、Undo/Redo、取消回滚）即递增；失败可能保留修改，
不因返回错误而回退序号。入口拒绝、开始/提交手势、保存点和历史裁剪不递增。
`Transaction`在预览写入及回滚边界同步记录，因此Gizmo拖动未提交时也可使输入快照失效；
选择和观察相机移动不经过作者写入边界。`SourceEditSequence()` 另计影响源输入的变更；
派生结果关联命令声明 `ChangesSourceInputs=false`，仍增加完整编辑序号和 dirty/undo 历史。
`CompositeCommand` 对子命令的 `ChangesSourceInputs` 取 OR：纯派生组合不改变源输入序号，
含作者输入修改的组合仍改变。空组合在创建时拒绝。
产品 bake 在冻结时记录 SourceRevision 作为持久 provenance；接受结果与发布前检查文档代际、
源输入序号和相关资产 locator，避免关联结果本身触发重烘。

命令 handler 的 `CanExecute` 返回 `Result<CommandAvailability>`，其中 `executable` 与
不可用原因由 handler 一次回答，`reason` 拥有文案，可安全返回含场景实体名的动态原因。Registry 原样转交该回答；菜单与
surface 不另判断可用性。Router 对不可执行的用户命令返回 Ok，保持 no-op 语义。

`Settings` 是 version 3 的进程级偏好数据合同；`[ui].scale` 只接受
`100_percent`、`125_percent`、`150_percent`，旧版本缺少该字段时迁移为 100%。framework 只负责
解析与原子写入，不拥有加载时机、产品切换或 commit point；这些属于 editor-app 的 bootstrap session。

## 输入绑定与分发边界

Play 观察相机复用 `ViewportNavigationTool::Tick`，`ViewportNavFrameDesc.pointerCaptured` 代替
navigate action 的按住状态。`InputFrameDesc.pointerCaptured` 只替代 Viewport context 中
带 held-button gate 的 hover／按钮门槛，不影响其他 context 或无门槛 chord。
产品沿已有 ResolveInput 路径传入捕获事实，Modal 优先；框架不拥有会话相机或第二条解析路径。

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
