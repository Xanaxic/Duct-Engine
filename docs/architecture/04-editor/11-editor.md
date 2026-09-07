---
id: editor
layer: 11
title: Editor
status: v0
group: tools
cmake_targets: []
depends_on: [core, camera, editor-framework, editor-documents, ecs, scene]
depends_on_planned: [scripting]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L11: Editor

## 职责

Editor domain modules provide panel data, document/tool semantics and editor
workflow state. They do not own the native UI substrate. Product composition is
owned by `editor-app`; drawing crosses the DGUI boundary.

## 实际绘制路径

```text
platform events
    -> duct_imgui_backend (native context/input/font/texture/RHI)
    -> duct_dgui (frame/window/canvas/control contract)
    -> editor_widgets (semantic components)
    -> editor_surfaces (pane-local drawing and view models)
    -> editor-app (controller, IO, dialogs, application lifetime)
```

The retired `duct_editor_panels` library is no longer part of this path; `engine/ui/editor_panels` is empty.
There is no standalone `editor-surfaces.md`. The formal
product projects domain state into pane-local `duct_editor_surfaces` models and applies
their typed intents through product owners (`EditorSceneEditCoordinator` for Scene edits)
and app-private UI dispatchers.

## 模块分工

| 层 | 责任 | 不负责 |
|---|---|---|
| `editor-framework` | document/selection/command/input/session/layout ownership | native layout API、raw texture ID、页面绘制 primitive |
| `editor-surfaces` | pane-local stateless drawing and typed intents | controller IO、domain state ownership、native UI calls |
| `editor-tools` | tool activation and gizmo observation | native gizmo implementation |
| `editor-app` | frame lifecycle, controller adaptation, dialogs, file IO and intent execution | direct native UI calls |

## 当前产品入口

- `duct_editor` 无参数进入真实 Project Manager；`--project` 先校验项目再进入 workspace。
- `--pm-visual-preview` 是 dev-only 确定性 fixture/capture 入口；
  `--pm-visual-preview-scenario <id>` 只初始化 scenario/capture state。它与无参数入口、startup-error
  共用正式 renderer、`EditorGraphite` 和 composition tree，不选择或覆盖另一套视觉。
- 正式 Project Manager surface 的 graphite runtime bindings、layout/style 和按钮、徽章、search、select、
  text field、toggle、form label、project row、template card、modal shell、navigation、
  project/template toolbar、status bar、project/template detail panel、panel frame、empty
  message 等可复用绘制控件
  位于 `duct_editor_surfaces`；`editor-app` 的 app-private `ProjectManagerSurfaceRoute` 拥有 transient
  surface state、自绘 chrome 和 formal/preview 装配。正式 route 使用真实 ProjectIndex-backed product
  session，在 finalized frame 后执行 project IO、owner-window async dialog 和 recovery action；dev-only
  preview route 才使用 deterministic mock catalog/handler。Open/Create 经 Manager 完整 teardown 和
  bootstrap revalidation 后顺序进入 workspace，不是 workspace 内运行时项目热切换。
- workspace 的 shell、viewport、hierarchy、inspector、project panel 和 chrome 通过
  DGUI frame/canvas/widgets 绘制；viewport texture 使用 opaque
  `ui_runtime::UiTextureHandle`。Global Toolbar 与 Scene/Materials/Animation/Profiler Context
  Toolbar、Scene Viewport、Scene Context Deck、Scene Hierarchy 以及 Context Inspector 已作为无状态
  `duct_editor_surfaces` surface 接收；Workspace Status Bar 同样接收稳定 segment ID、借用 label、
  readiness tone、font/style/layout，并通过 `DuctCompactDivider` 仅绘制短小 segment 分隔。它不伪造
  Command Palette 点击语义，app-private adapter 只负责按 workspace 状态组装同步借用的 view model。
  Workspace Shell 负责 workspace 底色、Scene 右侧 stack 底板和长结构边界；结构边界的 profile
  私有于 shell，不冒充短小 component divider。旧绝对布局 root 与 Work Tray wrapper 已删除；正式
  composition 只从 `EditorProductSurface` 进入 pane-local surfaces。Typography 只传递 opaque
  `UiFontBinding`，不反查 native font atlas。
  这些 surface 接收
  model/style/fonts/input 并返回 typed intents；Scene Viewport 使用稳定 cell ID、Single / Quad layout、
  typed transport state 和 Work Tray occlusion layout，只返回 owning layout / selection / transport intents；
  Context Deck 用 typed variant 区分 Select、五种
  Transform 工具和 Create，scroll 上限由实际内容计算；Hierarchy 接收动态扁平 DFS 行模型，负责
  折叠/筛选投影与非 overlay 溢出滚动，并返回 tab、filter、stable-id selection、expansion、
  visibility、lock、scroll intents；Context Inspector 接收 identity/section/row 模型，保留专用
  section relief、asset thumbnail 与非 overlay scrollbar，并只返回 section/scroll intents。
  app-private preview adapter 只负责
  preview state 映射与 intent 执行，不再拥有这些区域的绘制算法。Hierarchy 投影仍不新增
  删除控件；正式 Delete 入口由 `EditorWorkbench::HandleEvent` 将精确 `Delete @ Workspace`
  binding 解析成 `duct.action.edit.delete`，再按 command 的 `defaultActionName` 反查
  `EditorCommandId`，通过 `EditorCommandRouter` / `EditorCommandStack` 执行
  `DeleteEntityCommand`。文本输入占用、Inspector merge gesture、活跃 gizmo session 或无有效
  primary 时，事件仍由 binding owner 消费，但 `CanExecute` 阻止命令执行；成功执行后才剪枝失效
  selection。
- 旧 writable `InspectorPanel` 已随退役 panel library 删除；正式 Context Inspector 的 property
  Begin/Update/Commit/Cancel 由 `EditorSceneEditCoordinator` / `EditorSceneInteractionSession`
  拥有。row `editing` 由 session 的 active Inspector key 投影；Inspector UI state 只保留
  scroll/collapse。section/scroll 仍走 app-private dispatcher。
- Asset Browser、Materials、Animation、Profiler、Console 与 Output Log 已分别成为无状态 shared surface：
  Asset Browser 接收稳定 folder/asset identity 与目录投影，Materials 接收稳定 node/parameter graph，
  Animation 接收稳定 track/keyframe timeline，Profiler 接收稳定 frame/sample/lane/metric snapshot；
  Console 接收 context/transcript/draft/history 状态，Output Log 接收
  channel/severity/entry/status 状态；各
  surface 通过 DGUI 单点绘制其 toolbar、deck、主内容和附属面板，只返回 owning typed intents。
  app-private dev-only visual-review fixture 仅提供显式人工审查数据，不进入正式产品路径。Materials / Animation / Profiler surfaces 不在正式产品路径上。正式 Asset Database、Material Graph、Animation
  document/command 与 Profiler
  sample-query/capture owner、Console backend 均尚未接通。Output Log 由
  `EditorProductSurface` 上的 `EditorOutputLogStore` 拥有：core `QueryRecentLogRevision` /
  `ReadRecentLogDelta` 提供 ring revision 与增量条目，store 持有格式化历史、channel intern 与预过滤
  view，pane-local surface 绘制可见行窗口。本阶段不把
  Preview fixture 伪装为产品数据服务。Console / Output 的 scrollbar 仅在溢出时预留真实 gutter，
  不覆盖内容或相邻分割线。
- 旧 `editor_ui` property renderer、旧 gallery、临时空 workspace 和旧 native visual
  path 已删除；新的 property-field 产品面必须在 DGUI/widgets/surface owner 上重新接入。

## Viewport 输入归属

Viewport 图像和变换 Gizmo 都不提交 native hit target，也不请求 native 全局 mouse capture。
`AddImage` 只画图；ImGuizmo `Manipulate` 只做 handle 命中、hover、激活与矩阵操作。指针归属和匹配的
button release 由 app-private 纯状态机 `EditorViewportInputRouter` 单独拥有：

- 输入是 `ResolveEditorSceneViewportEventTarget` 的精确几何判定；输出是 route 决策（`Engine` 即
  直接 `PassThrough`，`Editor` 进入 mouse consume 或 keyboard
  shortcut/UI 仲裁）与期望的指针模式。
- Native backend 在 Workbench 前接收所有事件，以便 pane chrome 正常交互；但 ImGui 的
  `WantCaptureMouse` 仅因鼠标位于 pane window 就可能为真，不能代表 Viewport 产品 owner，因此不参与
  pane 内 pointer route。产品层以 viewport geometry、overlay claim 与 chrome claim 做最终仲裁。
- 导航手势是状态机而非 per-event 布尔：在 Viewport 图像上按下 `duct.action.viewport.navigate`
  绑定的右键即进入捕获，直到同一按键抬起才结束。期间同一窗口的鼠标与键盘输入路由到引擎，忽略
  UI claim 与指针是否已离开 rect；捕获期间交给引擎的 Down 键或鼠标按钮，其匹配 Up 即使晚于右键释放也
  保持 Engine owner，避免 `platform::Input` 留下卡住的 WASD、modifier 或 mouse button。
- `EditorBindingRegistry` 是离散快捷键的唯一 chord 数据源。UI backend 先处理 native event，随后
  `EditorWorkbench::HandleEvent` 对 KeyDown **无条件**做精确 Trigger 解析，并通过 command
  `defaultActionName` 的唯一反向索引排队 `EditorCommandId`；repeat KeyDown 只 claim，不重复执行。
  未 claim 的键：导航捕获时 `PassThrough` 进入 `platform::Input`；否则若 imgui 仍要键盘或文本则
  `Consumed` 留给控件；其余 `PassThrough`。`wantCaptureKeyboard` 不再决定能否解析快捷键。
  `ResolveFrame` 只生成 Continuous / Axis 状态，不再产生第二份 Trigger。
  `TickViewportNavigation` 在 `BeginEditorFrame` 里于 `ResolveFrame` 之后立刻消费这些 action，因此
  overlay、picking 与 Scene extract 共用最终相机；`EndEditorFrame` 不再更新导航。
- Q/W/E/R 与 Shift+C 是 Toolbox / Tool Station 的工具切换，绑定在 `Workspace`，与按钮、菜单走同一
  `action → command` 表。Idle 链是 `{Panel, Workspace, Global}`，不要求 Viewport 键盘焦点。文本使用
  `{TextEditing}`，仅产品 `Ctrl+S` 进入 command，编辑键由文本控件消费；modal 使用 `{Modal}`。
  导航捕获期间只激活 `{Viewport}`，因此工具 chord 不会切换工具，Escape 由 Viewport cancel binding
  结束捕获。`EditorInputContext::Gizmo` 留给以后的 gizmo 局部 chord，idle / 焦点链不再注入它。
  导航捕获期间 router 覆盖
  `wantCaptureKeyboard`，已聚焦 text field 不能造成“光标已隐藏但相机不动”。窗口失焦、窗口关闭与
  进程退出会清空完整 routing state；pane 消失或帧 abort 只结束手势，保留已归引擎的控制键直到匹配
  Up；teardown 清空全部状态。
- `duct.action.interaction.cancel` 是唯一不映射 document command 的 Trigger：Workbench 按 dirty
  modal、RMB navigation、Workspace gesture、Scene interaction、Create tool、idle 的优先级处理。
  Idle Escape 仍被消费，不进入 Application 的默认退出。Primary 与 supplemental window 使用相同
  action/context 规则；Global 表示 Editor application scope，不表示 primary window。
- Router 只输出期望指针模式；唯一副作用点是幂等的 `SyncPointerMode()`，在事件处理后（按下即隐藏光标，
  不留一帧绝对位移）、帧末和 teardown/abort 三处调用 `Window::SetRelativePointerMode`。
- 已知限制：相对指针模式的 capability 在 X11/Wayland 上 fail-closed，Linux 会降级为"路由照常接通、
  但光标不隐藏且在屏幕边缘停住"，并显式记录一条降级日志，不静默假装成功。
- Scene Viewport pane 的 `paneHovered`/`imageHovered` 由 DGUI 输入快照的 screen-space 指针位置对
  pane/image rect 做纯几何包含判断得出，不注册任何 hit target。左键按下后的最终 router route
  决定 `EditorViewportController::SetViewportKeyboardOwned`；pane 再以 interaction、有效 preview、
  keyboard owner、图内和非 chrome 几何算出局部许可，DomainSession 最后排除 RMB navigation
  capture，得到传给 `Manipulate` 的 `activationAllowed`。vendored ImGuizmo 不读取全局 hovered item
  猜测，也不反向抢 ImGui 全局 mouse capture。
- Scene Viewport pane chrome（Layout / Transport，以及 layout control 启用时的 Quad cell）用与绘制相同的几何判定指针占用。产品点选发生在 pane 返回这些事实之后；`EditorDomainSession` 初始化时通过 `LoadResourceNow<T>` 持有正式 Box mesh/material，任一资源缺失则在打开 Scene 前失败。Create 工具激活时 Viewport LMB 由 `EditorSceneEditCoordinator::PlaceBox` 经 `CreateMeshEntityCommand` 写入 Scene history。preview texture unavailable 时 overlay 仍可 tick Gizmo（`activationAllowed=false`），但不改变 Selection。
- Viewport 选择反馈不新增 Selection owner。`EditorWorkbench` 在 `EndEditorFrame` 后把
  `EditContext.selection.selected` 映射为当前 Scene 的稳定 `SceneEntityId`；`EditorRenderPath`
  在 Extract 前把这些 ID 复制进 `RenderViewRequest.objectMask`。Forward 几何路径只对
  `StaticMesh + Opaque` 写入 ObjectMask；AlphaTest、Transparent、缺失 GPU draw 的实体
  不画方卡/AABB 替代轮廓。Extract 或 Build 失败会清掉当帧 request，错误通过 `Result` 显式传播。
- `IndexedObjectMaskPass` 在 tonemap 前以最终相机和当帧 world transform 写 transient
  SelectionDepth / SelectionClass；`EditorSelectionOutlinePass` 在 tonemap 后采样 SceneDepth +
  SelectionDepth + Class 并写回 ViewportColor。主题色来自 `UiColorRole::SelectionOutline`；可见边为 2px 外轮廓，遮挡边为
  1px、低 alpha 同色轮廓，不做 X-ray 填充。CPU `EditorViewportPicker` 仍拥有点击选择，Gizmo
  仍由 DGUI pane overlay 绘制并位于最终 UI composite，不进入 selection mask。

## Workspace / Window Host 现行路径

正式 Editor 使用一个 `EditorWorkspaceSession` 管理 Primary 与 Floating Tool Window 共用的 Pane topology。
最终帧路径为 `EditorProductSurface -> owning frame snapshot -> Primary/floating materialization ->
pane-local surface -> finalized intent commit`。

- Pane Tab、Pane Group Grip、Window caption 是三个互不重叠的 drag contract；
- Primary 与 Floating Tool Window 两类 Host 的 Chrome、close、DPI、focus、supplemental presentation 与
  retirement 分别由产品、DGUI/backend 和 Platform 的明确 owner 协调；
- Floating Tool Window kind 唯一，只承载同一 NodeArena 中的一棵 Pane tree；
- caption 只移动 OS Window，Pane Tab/Group Grip 才能 detach/redock；
- domain、product UI、DGUI native host 和 platform/GPU state 各有唯一 owner；
- 旧 `EditorWorkspaceSurface`、`EditorSceneWorkspaceSurface`、`EditorWorkspaceLayout`、
  `EditorWorkTrayRegionSurface` 及其 orphan shell 已删除；pane 内 typed surface 继续复用，视觉只读
  `EditorGraphite`，禁止按旧 Editor/preview 截图重画；
- 正式路径缺少 real service 时显式 disabled/error，不接 Preview fixture。

当前 Scene workspace 走
`EditorWorkbench -> EditorProductSurface -> ComposeEditorWorkspaceFrame`；每个 floating root 再经
`DguiAuxiliaryHostWindowScope -> EditorProductUiHost -> ImGui supplemental presentation` 成为原生窗口。
目标布局见 `editor-workspace-runtime.md`，窗口合同见 `editor-window-hosts.md`。正式 Editor 显式使用
`MultiViewportPolicy::Required`，Project Manager 保持 Disabled。

## 验证

- `tools/check_ui_architecture_boundaries.py` 锁定 editor widgets、surfaces、framework、panels 和 tools
  的 native UI 边界；当前 Preview graduation 路径报告 0 项违规，`editor-app` 不再直接 include、
  调用或链接 native Dear ImGui 绘制 API，历史 preview exact-file allowlist 已删除。
- backend/DGUI native tests 位于显式 allowlist；其余高层测试只验证纯模型、intent、document
  和 workflow contract。
- `unit/ui_theme`、DGUI/widget/surface contract tests 锁定主题语义、几何和交互；dev fixture 只用于
  复现与当次截图，不存在可反向定义产品样式的 checked-in preview baseline。
