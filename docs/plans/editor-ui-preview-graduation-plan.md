# Editor UI Preview 正式化迁移计划

Status: in progress; G3 shared-surface extraction complete; G4 not started

Branch: `codex/editor-ui-preview`

## 1. 结论

迁移目标不是“用 DGUI 重画一个相似版本”，而是让当前批准的 Preview 视觉实现逐块成为正式
Editor 的唯一实现。

采用受控替换路线：

1. 先冻结可验证的视觉真值；
2. 补齐 DGUI 当前缺失的底层能力；
3. 把视觉算法抽成 Duct-owned widgets；
4. 把页面组合拆成无业务 IO 的 surfaces；
5. Preview 和正式 Editor 共用同一套 widgets/surfaces；
6. 视觉与交互通过后，正式入口切换并删除旧 Preview renderer。

禁止两种做法：

- 把 5700 行文件按函数机械切成多个仍然直接调用 ImGui 的文件；
- 用现有通用控件近似替换，再靠人工反复调到“差不多”。

## 2. 当前问题

- `editor_ui_preview_workspace.cpp` 已不再持有区域级像素绘制算法、native UI 调用或 workspace root
  composition；它只构造本帧 fixture/style，调用一次正式 `EditorWorkspaceSurface`，再把 owning typed
  intents 原子应用到 Preview Session。
- Preview graduation 路径的 native UI 边界已从迁移前的 261 条降至 0 条；临时 typography bridge、
  `imgui::imgui` Preview 链接和 exact-file checker 豁免均已删除。
- DGUI 已覆盖 typed foreground、multicolor fill、outline circle、filled ellipse、cubic Bezier、
  filled convex polygon 和当前滚轮/拖拽/键盘输入；Materials 与 Animation 已成为对应 primitive
  的真实 consumer。
- 正式 `EditorShell` 使用 dockspace，Preview 使用明确的工作区分区；布局 owner 尚未统一。
- Editor Preview 已有 25 场景 app-owned GPU readback 自动截图矩阵，并以 exact pixel / PNG hash
  阻止迁移中的视觉退化。

## 3. 最终运行路径

```text
Platform events
  -> ImGui backend
  -> DGUI primitives / interaction
  -> editor_widgets
  -> editor_surfaces
  -> EditorShell / EditorWorkbench
  -> real services and commands
```

所有权固定如下：

| 层 | 负责 | 不负责 |
|---|---|---|
| DGUI | native 绘制、命中、focus、clip、scroll、drag、输入转换 | Editor 语义和页面布局 |
| editor_widgets | 被批准的控件视觉、局部布局、局部交互结果 | 业务数据和 IO |
| editor_surfaces | 页面组合、响应式规则、ViewModel 校验、Intent 聚合 | filesystem、scene command、应用生命周期 |
| EditorWorkbench/App | 真实数据、持久 UI 状态、命令执行、错误反馈 | 控件像素绘制 |
| Preview route | 固定测试数据、场景切换、视觉捕获 | 产品 IO 和另一套 renderer |

正式数据流采用三个明确合同：

- `EditorWorkspaceViewModel`：当前帧只读数据；
- `EditorWorkspaceUiState`：tab、展开状态、scroll、splitter、popup 等持久 UI 状态；
- `EditorWorkspaceIntent`：选择、导航、修改属性、执行命令等用户意图。

Preview 用固定 fixture 构造同样的 ViewModel 和 UiState；正式 Workbench 用真实服务构造它们并
执行 Intent。两条入口不得各自维护一套绘制代码。

## 4. 视觉不降级合同

### 4.1 视觉真值

迁移前建立 Editor Preview baseline matrix，至少覆盖：

- 100% 与 150% DPI；
- restored 与 maximized；
- Scene / Materials / Animation / Profiler；
- 默认、hover、pressed、selected、focused、disabled；
- Context Deck 开关、Scene/Layers/Sets、Inspector section 展开折叠；
- Asset Browser 的 grid/list、目录收折、splitter 拖拽、需要和不需要 scrollbar 两种状态。

基准更新必须由用户明确批准；测试不得自动刷新基准，也不得用扩大容差隐藏差异。

### 4.2 视觉算法归属

- 颜色角色和全局字体进入正式 Editor theme source；不得修改 Project Manager 主题来调 Editor。
- 控件高度、局部内边距、线宽、圆角、文字基线、图标尺寸进入对应 widget style/metrics。
- 不把所有 1–4 px 细节塞进全局 Theme，也不在 Surface 中散落 magic number。
- Inspector Section 的多层 relief 是明确的专用 variant；其他组件禁止复用。
- recessed divider 只用于短小工具组分隔；大区域继续依靠 surface 色阶，不恢复白色闭合边框。
- splitter、scrollbar、asset card、tab、header 等批准过的几何和状态必须成为可测试合同。

## 5. 实现批次

### G0 — 冻结证据，不改 UI

- 新增 Editor Preview 捕获脚本、场景矩阵、baseline manifest 和截图目录。
- 建立颜色、字号、几何、分割线、阴影和交互状态 ledger。
- 为纯布局算法补数值测试，特别是 Asset Browser、splitter 和非 overlay scrollbar。

完成门：当前 Preview 可重复生成同一套视觉证据。

当前检查点：Scene / Materials / Animation / Profiler 四个默认页、Console / Output Log 默认状态，
以及 Scene 七种工具、Context Deck 关闭、Select 主区折叠、Hierarchy 的 Layers / Sets、目录折叠、
可见/锁定、Viewport Quad、Scene Transport Playing / Paused、Materials Preview Paused、
Animation Transport Playing / Paused 和 Profiler Capturing 共 25 个状态已纳入
typed scenario matrix，
统一使用 app-owned GPU readback。主视觉基准来自当前真实 2560×1440 显示器的最大化工作区：
100% DPI、client/framebuffer 2560×1392；每个场景均要求三次独立启动的像素 SHA-256 与批准
PNG 逐字节一致。捕获期间产品交互被显式关闭，窗口启动阶段的临时约束也不再覆盖用户持有的
Asset Browser splitter 宽度。1920×1080 和交互状态矩阵按当前产品决策暂缓，不属于本批完成门。

Preview 路由现已唯一拥有 `EditorUiPreviewSession`。Surface / Workspace 的跨帧 UI 状态通过该
Session 显式传递，渲染函数不再持有可变函数静态状态；正式 Project Manager 路径不创建 Session。
迁移后的 2560×1392 默认 Scene 与原基线逐像素一致。

### G1 — 补齐 DGUI 能力

只增加 Preview 已经真实使用的能力：

- Canvas：multicolor fill、outline circle、ellipse、Bezier、convex polygon、foreground layer；
- Interaction：wheel、mouse delta、drag lifecycle、cursor、常用键和文本输入事件；
- Layout：可占位 scrollbar、splitter、裁剪和稳定坐标转换；
- 明确 DIP、framebuffer pixel 和 sRGB8 的转换及 pixel snapping。

完成门：DGUI 单元测试通过；上层 public header 不暴露任何 ImGui 类型。

当前检查点：顶层 `EditorUiPreviewSurface` 已迁移到 DGUI Window/Canvas/HitTarget/Popup；共享
recessed-divider 算法已成为 native-free 色带数据，raised-surface 通过 Canvas 提交。Canvas 现已用
typed layer 区分 Window 与 draw-only Foreground，Tool Rail tooltip 不再取得 native foreground draw
list。Scene Tool Rail 现已完整改走 typed key/input state、Canvas HitTarget 和 Window/Foreground
Canvas draw；Q/W/E/R/T/Insert/Shift+A、工具按钮和 Context Deck toggle 的产品语义仍由 Preview
state owner 持有。
Text input 现可通过 typed source 使用 semantic role 或精确 opaque font binding；固定缓冲区与动态
字符串两条路径共用同一解析合同，失效 binding 显式报错且不回退 theme font。Canvas 现已提供经过
矩形几何校验的 multicolor fill，首个真实 consumer 是 Inspector 专用 section header；public contract
不暴露 native UI 类型。Canvas outline circle 也已具备显式 segment 与 thickness 合同，Inspector
材质缩略图是首个真实 consumer。Canvas filled ellipse / cubic Bezier 现也具备有限几何、正半径/
线宽和 segment 校验，Materials preview sphere 与 node graph 是首个真实 consumer。Canvas filled
convex polygon 也已拒绝少于三个顶点、非有限坐标和非严格凸序列，Animation dope-sheet key 是首个
真实 consumer。DGUI typed key contract 现覆盖 Console 所需的 Enter / Tab / Up / Down；透明文本输入
style 可显式绑定正文与 placeholder 颜色而不泄漏 native style。Preview typography 现只返回
`UiFontBinding`，上层 public header 不再暴露 native font 类型；UI architecture boundary checker
报告 0 项违规。2560×1392 的 21 个批准场景 GPU 捕获均与 G0 baseline 逐字节一致。

### G2 — 建立 Editor Visual Kit

按视觉语义提取，而不是按截图区域随意切函数：

- surface/header/divider/relief；
- workspace tab、local tab、toolbar button、tool rail；
- field、dropdown、toggle、checkbox、segmented control；
- tree row、property row、inspector section；
- asset card、breadcrumb、search/filter/sort、grid/list、thumbnail slider；
- splitter 和非 overlay scrollbar。

每个 widget 接受显式 model/style，返回 typed interaction；不得持有业务对象或全局 Preview
状态。

当前检查点：Scene、Materials、Animation、Profiler 四组 Tool Rail 已统一迁移到正式、无状态的
`DuctToolRail`，短组分割提取为 `DuctCompactDivider`。Tooltip 是 item 的显式可选契约；没有声明
Tooltip 的页面 Rail 不依赖字体，也不会产生悬浮卡片。Preview 仍拥有 selected tool、快捷键与
Context Deck 状态，只把本帧 intent 应用回 Session。Scene Context Deck 已成为正式、无状态、
native-free 的 `EditorSceneContextDeck` surface：七种工具使用 typed variant model，折叠、section、
scroll、choice、toggle、filter、create type 与 pivot action 都返回 owning typed intent；旧 renderer
及其 deck-only helper 已整段删除。100%/125% Tool Rail 几何、点击 intent、无 Tooltip 渲染和
Context Deck model/domain 合同已有单元测试，2560×1392 的 16 场景视觉矩阵继续逐像素命中 G0
baseline。Inspector section header 也已成为正式、无状态的 `DuctInspectorSectionHeader` widget：仅
返回 toggle intent，不持有展开状态；批准的多层 relief 算法由该 Inspector 专用组件单点拥有，禁止
泛化为普通 panel/header 样式。完整 Context Inspector 现已成为无状态
`EditorInspectorSurface`：identity、field、thumbnail、segmented row、checkbox、tag、非 overlay
scrollbar 都消费 borrowed model/style/input，只返回 owning section/scroll intents；Preview adapter
保留固定 mock 数据与 Session 状态执行，不再持有该区域绘制算法。

完成门：每个视觉状态有确定几何测试，并进入截图矩阵。

### G3 — 拆分无状态 Surfaces

建议拆成：

- workspace shell / global toolbar / context toolbar；
- scene viewport / context deck / tool rail；
- hierarchy / scene tabs；
- inspector；
- asset browser / console / output；
- materials；
- animation；
- profiler。

Surface 只组织 widgets，并返回 Intent。先由 Preview adapter 调用；每迁移一块，就删除原文件中
对应的旧绘制函数，禁止同一区域保留两套 renderer。

当前检查点：Scene Hierarchy 与 Context Inspector 已分别迁移为无状态
`EditorSceneHierarchySurface` / `EditorInspectorSurface`。Preview 只保留 mock catalog、Session
状态映射和 intent 应用；Hierarchy 的 tab/filter/selection/expansion/visibility/lock/scroll 与
Inspector 的 section/scroll 均有 typed contract，对应旧绘制实现已删除。Inspector 明确保留
Transform body relief 高度与 row advance 的批准差异，不在抽离时擅自“归一化”。UI boundary 报告由
186 项降至 180 项，2560×1392 的 16 个批准场景继续逐像素命中 G0 baseline。正式反射写回
`InspectorPanel` 尚未切换 consumer，本批没有改其产品合同。

Asset Browser graduation 已完成完整 shared surface：正式 borrowed model 使用稳定字符串身份表达
folder/asset，shared projection 单点拥有目录折叠、search/filter/sort，shared layout 单点拥有 toolbar
compact geometry、Sources splitter clamp、grid/list 以及按需预留的非 overlay scrollbar gutter；无状态
`EditorAssetBrowserSurface` 通过 DGUI 绘制 toolbar、Sources、grid/list、menu、splitter 与 scrollbar，所有
导航、选择、筛选、缩放、滚动和 action request 均返回 owning typed intent。Preview adapter 只保留 mock
catalog/membership、导航历史、Session 状态映射和 intent 执行，旧 workspace Asset Browser renderer 已删除。
UI boundary 报告由 180 项降至 139 项，2560×1392 的 16 个批准场景继续逐像素命中 G0 baseline。
这不代表正式 Asset Database workflow 已接通；真实 filesystem/database/action owner 仍是后续产品接线。

Materials graduation 已完成完整 shared surface：borrowed model 以稳定 node ID 表达 category、node、
parameter 和当前 view/tool/options；无状态 `DrawEditorMaterialWorkspace` surface 组合正式 page context
toolbar 与 Tool Rail，并通过 DGUI 绘制 deck、node graph/material preview、参数面板和 node inspector，
只返回 owning view/tool/node/option intents。Preview adapter 只保留 mock catalog、Session 投影和原子
intent 应用，旧 workspace Materials renderer 已删除。UI boundary 报告由 139 项降至 129 项，
2560×1392 的 16 个批准场景继续逐像素命中 G0 baseline。这不代表正式 Material Graph/document/
compile command owner 已接通。

Animation graduation 已完成完整 shared surface：borrowed model 以稳定 track ID、严格有序 keyframe 与
显式 transport 状态表达 clip/rig/timeline；无状态 `DrawEditorAnimationWorkspace` surface 组合正式 page
context toolbar 与 Tool Rail，并通过 DGUI 绘制 deck、rig preview、dope sheet/curve editor、track panel 与
key inspector，只返回 owning view/tool/transport/track/key/option intents。Preview adapter 只保留 mock
track catalog、Session 投影和原子 intent 应用，旧 workspace Animation renderer 及其 native convex/Bezier
draw escape 已删除。UI boundary 报告由 129 项降至 109 项，2560×1392 Animation 基准及完整 16 场景
继续逐像素命中 G0 baseline。这不代表正式 Animation Clip/Skeleton/document/command owner 已接通。

Profiler graduation 已完成完整 shared surface：borrowed model 以稳定 frame ID、归一化 sample/lane block、
hotspot 与 frame-total 行表达 profiling snapshot；无状态 `DrawEditorProfilerWorkspace` surface 组合正式
page context toolbar 与 Tool Rail，并通过 DGUI 绘制 capture deck、frame graph、thread lanes、hotspots 与
frame inspector，只返回 owning domain/tool/capture/frame intents。Preview adapter 单独拥有确定性 fixture、
Session 投影和原子 intent 应用，旧 workspace Profiler renderer 已删除。UI boundary 报告由 109 项降至
105 项，2560×1392 Profiler 基准及完整 16 场景继续逐像素命中 G0 baseline。这不代表正式 Profiler
sample query、capture lifecycle 或数据 owner 已实现或接通。

Work Tray component graduation 已完成：`EditorWorkTrayLayout` 单点计算 drawer、header、content、
resize handle 与关闭 strip，viewport occlusion 消费同一个 layout 结果；无状态 `EditorWorkTraySurface`、
`EditorConsoleSurface` 与 `EditorOutputLogSurface` 分别拥有 shell/tab、Console transcript/input 以及 Output
channel/filter/rows/status 绘制，只返回 owning typed intents。Console / Output 的滚动条只在真实溢出时
预留 gutter，不使用 overlay。Preview adapter 单独拥有确定性 transcript/log fixture、command history /
completion / execution、asset locate/open 语义、Session 投影和原子 intent 应用；旧 Work Tray、Console、
Output renderer 与 native text callback 已删除。`editor_ui_preview_workspace.cpp` 已收缩到 2124 行，UI
boundary 报告由 105 项降至 70 项；新增 Console / Output 基准后，2560×1392 的完整 18 场景仍逐像素
命中 G0 baseline。此检查点只完成三个组件，不包含 shell 与活动内容的正式 Region 组合；这也不代表
正式 Console backend、Output diagnostic source 或 Asset Database workflow 已接通。

Scene Viewport graduation 已完成完整 shared surface：borrowed model 以四个稳定 cell ID、Single / Quad
layout 和 Stopped / Playing / Paused transport 表达当前视口状态；无状态
`EditorSceneViewportSurface` 单点拥有 viewport canvas、cell border、overlay controls、HUD、layout toggle
和 transport 绘制，只返回 owning layout / cell selection / transport intents。Preview adapter 负责逻辑坐标
缩放、Session 投影和 intent 原子应用；Work Tray occlusion 继续消费同一个 shared layout 结果，旧 workspace
Viewport renderer 及其 native hit/overlay helper 已删除。`editor_ui_preview_workspace.cpp` 已收缩到 1919 行，
UI boundary 报告由 70 项降至 60 项；新增 Quad / Playing / Paused 基准后，2560×1392 的完整 21 场景仍以
exact pixel 与 PNG SHA-256 命中 G0 baseline。这不代表正式 scene texture、camera navigation 或 play-mode
owner 已接入该 surface；本批只闭合 approved Preview 的视觉与状态合同。

Workspace Status Bar graduation 已完成 shared surface：无状态 `EditorStatusBarSurface` 只消费显式
model/style/font 并绘制 page/tool、task、asset、renderer、FPS、ready/warning/error 状态；Preview adapter
负责从 Session fixture 构造 model。对应状态合同和 Scene / Materials / Animation / Profiler 的视觉场景
已进入测试与当前 25 场景矩阵。这不代表正式 task/asset/render diagnostic owner 已接通。

Workspace Shell 的批准背景与结构分割线也已进入无状态 `EditorWorkspaceShellSurface`；旧
`editor_ui_preview_divider.h`、Preview native typography bridge、`editor-app` 对 `imgui::imgui` 的临时
链接和 checker exact-file 豁免均已删除。

Scene Workspace composition graduation 已完成：正式 `EditorWorkspaceLayout` 单点拥有 Context Deck
收折后的宽度回收、Viewport / Viewport Toolbar / Work Tray 对齐和 Quad cell 重建；无状态
`EditorSceneWorkspaceSurface` 单点拥有 Scene Context Toolbar、Tool Rail、可选 Context Deck、Viewport、
Hierarchy 与 Inspector 的绘制顺序、工具目录和快捷键合同，只返回 owning aggregate intents。Preview
adapter 只构造确定性 fixture/style/layout desc，并把整组 Scene intents 原子应用到 Session 投影；旧的
Preview Scene 绘制编排和 Viewport draw adapter 已删除。`editor_ui_preview_workspace.cpp` 当前为 1487 行，
Preview graduation 路径的 UI architecture boundary checker 仍报告 0 项违规，2560×1392 的完整 25
场景继续逐像素与 PNG SHA-256 命中 G0 baseline。

Work Tray Region composition graduation 已完成：无状态 `EditorWorkTrayRegionSurface` 单点拥有 Work Tray
shell 与 Asset Browser / Console / Output Log 活动内容的绘制顺序，同时借用三份稳定 Tab model，以便在
不持有状态的前提下保留同帧切换语义；返回值只包含 owning aggregate intents。Preview frame fixture
单独拥有 Asset Browser 与 Console borrowed backing storage，Console command、Output action 和跨 Tab
导航继续由 Preview adapter 在一个 Session 副本上执行，整组 intents 全部成功后才提交。旧
`DrawEditorUiPreviewWorkTray` 和三套分散的公开 Apply 入口已删除；
`editor_ui_preview_work_tray.cpp` 当前为 458 行，`editor_ui_preview_workspace.cpp` 当前为 1496 行。UI
architecture boundary checker 仍报告 0 项违规，2560×1392 的完整 25 场景继续逐像素与 PNG SHA-256
命中 G0 baseline。

Workspace root composition graduation 已完成：正式 `EditorWorkspaceSurface` 以 typed variant 表达唯一
活动页面，单点解析一份逻辑 `EditorWorkspaceLayout`，拥有 shell background、活动页面、Work Tray、
结构分割线与 Status Bar 的绘制顺序，并聚合 owning page / Work Tray intents。Scene 的 Context Deck
状态和 Work Tray 的 preferred height/open state 都由同一份 page/work-tray model 驱动布局；Preview 不再
重复投影或二次计算 geometry。`DrawEditorUiPreviewWorkspace` 现在只组装具有稳定借用生命周期的 frame
fixture/style，调用一次正式 root surface，再在一个 Session 副本上执行全部 intents，全部成功后才提交。
旧 Preview page dispatch、Work Tray layout/project helper、Status Bar draw adapter 和 shell composition
均已删除；`editor_ui_preview_workspace.cpp` 当前为 1405 行。

G3 已关门：Preview graduation 路径全部通过正式 widgets/surfaces 绘制，Preview 只保留 fixture、Session
投影与 intent 执行。这里仍不宣称正式 Workspace 已接线；真实 document、selection、asset、viewport、
command owner 的接入属于 G4。

完成门：`editor_ui_preview_workspace.cpp` 不再是 composition owner，Preview 全部通过正式
widgets/surfaces 绘制。

### G4 — 接入正式 Editor

- Workbench 从真实 document、selection、asset、viewport、command 服务构造 ViewModel。
- UiState 由正式 workspace owner 持有，进入布局持久化时再定义版本化 schema。
- Intent 映射到现有 command/service；不存在的产品能力显式 disabled 或返回错误，不用假数据兜底。
- 固定顶层 chrome 与工作区骨架；主要区域只通过批准的 splitter 调整。
- 若未来确实需要 docking，只为明确的可停靠区域增加，不让 native dockspace 重新接管全部视觉。

完成门：正常 Editor 和 Preview 对同一状态产生同一组件树与视觉结果。

当前检查点：尚未开始。正式产品入口仍由 `EditorWorkbench::Draw` 构造
`EditorShellDrawDesc` 并调用旧 `EditorShell::Draw`；`EditorPanelRegistry`、`EditorLayoutManager` 和
`DguiDockLayoutService` 仍由 Workbench 持有。计划中的 `EditorWorkspaceViewModel`、
`EditorWorkspaceUiState`、`EditorWorkspaceIntent` 与正式 Workspace route 尚无源码定义。G4 不得使用
Preview fixture 代替真实 document、selection、asset、viewport 或 command owner。

### G5 — 切换与清理

- 默认 Editor 入口切到新 workspace surfaces。
- 删除 Preview 内的 native draw wrapper、静态大状态和旧 renderer。
- 删除 `editor-app` 对 `imgui::imgui` 的 Preview 临时链接。
- 删除架构检查临时豁免。
- native UI boundary checker、构建、单元测试和视觉矩阵全部通过。

当前检查点：第 3、4 项及 native UI boundary checker 已随 G3 提前闭合；默认 Editor 入口仍未切换，
Preview route / fixture / adapter 仍存在，构建、完整单元测试和 25 场景视觉矩阵必须在最终切换提交上
重新执行。因此 G5 仍未完成。

## 6. 提交顺序

1. `test(editor-ui): freeze preview visual matrix`
2. `feat(dgui): close editor preview canvas and interaction gaps`
3. `feat(editor-widgets): add approved editor visual kit`
4. `refactor(editor-ui): migrate workspace shell and scene surfaces`
5. `refactor(editor-ui): migrate inspector and hierarchy surfaces`
6. `refactor(editor-ui): migrate asset browser surface`
7. `refactor(editor-ui): migrate materials animation and profiler surfaces`
8. `feat(editor): connect workspace surfaces to product state and intents`
9. `refactor(editor-ui): remove native preview renderer`

每个提交都必须保持 Preview 可启动，并通过对应的视觉矩阵；不能等全部拆完后再统一修视觉。

## 7. 首个执行范围

第一轮只做 G0 和 G1 的设计闭合：

1. 建立视觉状态清单与捕获入口；
2. 把 Preview 使用到的 native primitive / input 逐项映射到 DGUI 缺口；
3. 定义新增 DGUI public contract 和测试；
4. 不拆 workspace，不改正式 Editor，不调整任何已批准颜色和布局。

这一轮通过后，再开始第一个纵向切片：workspace chrome + 两层 toolbar + context toolbar。
