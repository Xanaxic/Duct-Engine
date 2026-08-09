---
id: editor
layer: 11
title: Editor
status: v0
group: tools
cmake_targets: [duct_editor_panels]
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
    -> editor_surfaces / editor_panels (page composition and view models)
    -> editor-app (controller, IO, dialogs, application lifetime)
```

`duct_editor_panels` consumes `EditorServices` and returns `Result`/typed
interaction intents. It may read editor domain state through the service bag,
but it must not include a native UI header, use a native ID, or execute
filesystem/platform/application operations.

## 模块分工

| 层 | 责任 | 不负责 |
|---|---|---|
| `editor-framework` | document/selection/command/input/session/layout ownership | native layout API、raw texture ID、页面绘制 primitive |
| `editor-panels` | hierarchy/project/inspector domain view models and panel intents | controller IO、native UI calls |
| `editor-tools` | tool activation and transform transaction semantics | native gizmo implementation |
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
  私有于 shell，不冒充短小 component divider。开发 fixture 共用的 `EditorWorkspaceSurface` 以 typed
  variant 表达唯一活动页面，单点解析一份绝对 workspace layout，并按 shell background、活动页面、
  Work Tray、shell divider、Status Bar 的固定顺序组合确定性场景。它只是 pane/docking 迁移前的开发
  bridge，不拥有视觉真值，也不是正式产品最终 composition root。Preview typography bridge 只解析并传递 opaque
  `UiFontBinding`，不再反查 native font atlas。
  这些 surface 接收
  model/style/fonts/input 并返回 typed intents；Scene Viewport 使用稳定 cell ID、Single / Quad layout、
  typed transport state 和 Work Tray occlusion layout，只返回 owning layout / selection / transport intents；
  Context Deck 用 typed variant 区分 Select、五种
  Transform 工具和 Create，scroll 上限由实际内容计算；Hierarchy 接收动态扁平 DFS 行模型，负责
  折叠/筛选投影与非 overlay 溢出滚动，并返回 tab、filter、stable-id selection、expansion、
  visibility、lock、scroll intents；Context Inspector 接收 identity/section/row 模型，保留专用
  section relief、asset thumbnail 与非 overlay scrollbar，并只返回 section/scroll intents。
  app-private preview adapter 只负责
  preview state 映射与 intent 执行，不再拥有这些区域的绘制算法。当前 Hierarchy 产品面仍只读：
  CV-2 已提供
  `CreateEntityCommand` / `ReparentEntityCommand`，但旧 UI 尚未消费；Delete 尚无命令与
  产品入口。Editor 重写进入可编辑 Hierarchy 时必须激活
  `docs/plans/batch-cv-6-delete-subtree-snapshot-spec.md`，把通用子树快照、事务恢复、
  `DeleteEntityCommand` 与真实 Hierarchy consumer 同批交付。
- Context Inspector 当前只接 Preview adapter；正式反射写回 `InspectorPanel` 尚未改为该 surface
  consumer，本批不宣称真实 property edit workflow 已迁移。
- Asset Browser、Materials、Animation、Profiler 与 Work Tray 已分别成为完整无状态 shared surface：
  Asset Browser 接收稳定 folder/asset identity 与目录投影，Materials 接收稳定 node/parameter graph，
  Animation 接收稳定 track/keyframe timeline，Profiler 接收稳定 frame/sample/lane/metric snapshot；
  Work Tray 单点计算 drawer/viewport occlusion，`EditorWorkTrayRegionSurface` 同时借用三个稳定 Tab
  model，组合 shell 与本帧活动的 Asset Browser / Console / Output Log，并聚合各子 surface 的 owning
  intents；Console 接收 context/transcript/draft/history 状态，Output Log 接收
  channel/severity/entry/status 状态；各
  surface 通过 DGUI 单点绘制其 toolbar、deck、主内容和附属面板，只返回 owning typed intents。
  app-private Preview adapter 仅拥有确定性 fixture/catalog、borrowed backing storage、Session 投影和跨
  页面/Work Tray 原子 intent 应用；Preview 每帧只调用一次正式 root surface，旧 workspace renderer 和
  Preview-only root composition 已删除。正式 Asset Database、Material Graph、Animation
  document/command 与 Profiler
  sample-query/capture owner、Console backend 与 Output diagnostic source 均尚未接通，本阶段不把
  Preview fixture 伪装为产品数据服务。Console / Output 的 scrollbar 仅在溢出时预留真实 gutter，
  不覆盖内容或相邻分割线。
- 旧 `editor_ui` property renderer、旧 gallery、临时空 workspace 和旧 native visual
  path 已删除；新的 property-field 产品面必须在 DGUI/widgets/surface owner 上重新接入。

## 锁定的 Workspace / Window Host 方向（planned）

正式 Editor 后续不把当前绝对布局 root 直接接到真实数据，而采用两级 owner：产品层管理有序
Workspace Hosts/Workspace tabs，DGUI 管理每个 Workspace 内的 Pane Dock Tree。最终帧路径为
`EditorProductController -> owning frame snapshot -> Window Host -> active Workspace -> pane-local surface ->
finalized intent commit`。

- Workspace tab、Pane tab、Window chrome 是三个互不重叠的 drag contract；
- Primary/Workspace/Tool 三类 Window Host 的 chrome、close、DPI、focus、supplemental presentation 与
  retirement 由产品 host runtime 协调；
- domain、product UI、DGUI native dock 和 platform/GPU state 各有唯一 owner；
- 当前 `EditorWorkspaceSurface`、`EditorSceneWorkspaceSurface`、`EditorWorkspaceLayout`、
  `EditorWorkTrayRegionSurface` 在 pane fixture 迁移完成后删除；pane 内 typed surface 继续复用，视觉
  只读 `EditorGraphite`，禁止按旧 Editor/preview 截图重画；
- 正式路径缺少 real service 时显式 disabled/error，不接 Preview fixture。

详细合同见 `editor-workspace-runtime.md` 与 `editor-window-hosts.md`。首批 primary Scene workspace 已走
`EditorWorkbench -> EditorProductSurface -> DguiDockRuntime -> pane-local surfaces -> finalized Commit`；
multi-window/auxiliary host rollout 仍按 `editor-window-hosts.md` staged，默认 multi-viewport 明确关闭，
不得把尚未接通的辅助窗口能力写成已完成事实。

## 验证

- `tools/check_ui_architecture_boundaries.py` 锁定 editor widgets、surfaces、framework、panels 和 tools
  的 native UI 边界；当前 Preview graduation 路径报告 0 项违规，`editor-app` 不再直接 include、
  调用或链接 native Dear ImGui 绘制 API，历史 preview exact-file allowlist 已删除。
- backend/DGUI native tests 位于显式 allowlist；其余高层测试只验证纯模型、intent、document
  和 workflow contract。
- `unit/ui_theme`、DGUI/widget/surface contract tests 锁定主题语义、几何和交互；dev fixture 只用于
  复现与当次截图，不存在可反向定义产品样式的 checked-in preview baseline。
