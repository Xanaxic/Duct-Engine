---
id: editor-workspace-runtime
layer: 12
title: Editor Workspace Runtime
status: v0
path: editor-app/app/workspace/
group: tools
cmake_targets: []
depends_on: [core, editor-framework, editor-widgets, dgui, ui-runtime]
depends_on_planned: [editor-window-hosts]
standards:
  layer-discipline: n/a
  result-error-handling: n/a
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor Workspace Runtime

## 0. 裁决与状态

本文定义 Duct Editor Dock 的唯一目标架构。配套总图：

- [`duct-editor-dock-architecture.svg`](../../reference/editor-workspace/duct-editor-dock-architecture.svg)
- SHA-256：`271D606606B7AFD553BA9EFE44164046B533B58F6975759806E48E24F16A6B62`

裁决优先级如下：

1. 已批准的产品交互合同；
2. 上述最终架构图；
3. 本文的文字合同；
4. `editor-workspace-implementation-plan.md` 的执行顺序。

旧实现、旧计划、旧测试和 Git 历史都不能反向定义架构。Region、Pane Runtime、Workspace Runtime、
native topology capture 和旧 persistence 已从当前正式 Editor 代码、测试和 CMake 路径删除。

正式 Editor 已切换到本文路径；代码已接线，front-matter 为 `v0`，不得再标成 `planned`。
浮窗 / `MultiViewportPolicy::Required` 未启用。§12 人工 Gate 与独立 M4 浮窗证据仍未关闭。

## 1. 一句话架构

`FrozenEditorPaneRegistry` 说明“有哪些 Pane”；`EditorWorkspaceSession` 独占“Pane 现在怎么摆”；
Scene Policy 决定“这次摆法是否符合产品规则”；DGUI 只画并产生 Intent；Application/backend
继续独占 OS Window、GPU、DPI 和事件。

```text
启动注册者
  -> EditorPaneRegistry::RegisterPane
  -> Freeze() exactly once
  -> FrozenEditorPaneRegistry
             |
             v
EditorWorkbench
  owns Frozen Registry + EditorWorkspaceSession
             |
             v
EditorProductSurface
  snapshot -> compose -> typed intents -> session transaction
             |
             v
DGUI primitives / Pane Providers
  draw only; no product topology ownership
```

## 1.1 总图与数据流

```text
                     ┌────────────────────┐
                     │ Frozen Pane Registry│
                     │ Pane 定义，只读     │
                     └─────────┬──────────┘
                               │ 查，不灌
                               ▼
┌──────────────┐     ┌────────────────────┐     ┌──────────────┐
│ typed Intent │────▶│ Workspace Session  │────▶│ Persistence  │
│ 来自 Dock View│     │ 唯一布局状态        │     │ 只存产品状态 │
└──────────────┘     └─────────┬──────────┘     └──────────────┘
                               │
                 ┌─────────────┴─────────────┐
                 ▼                           ▼
       ┌─────────────────┐         ┌─────────────────┐
       │ Scene Dock Policy│         │ Geometry Solver │
       │ 判断是否合法     │         │ 计算真实矩形     │
       └─────────────────┘         └────────┬────────┘
                                            │
                                            ▼
                                   ┌─────────────────┐
                                   │ DGUI Dock View  │
                                   │ 只绘制，不拥有树│
                                   └────────┬────────┘
                                            │ Intent
                                            └──────────▶ Session
```

Registry 不是每帧灌进 Session 的上游，而是旁边的说明书。Policy、Solver、默认布局构造、读盘对 StableKey，都来查它。

Policy 和 Solver 是 Session **内部**调用的纯函数，不是 DGUI 的上一层。两条实际路径：

```text
绘制
  Session.snapshot + Solver.矩形
    -> DGUI Dock View 只画、命中
    -> 吐 typed Intent

提交
  Intent -> Session
    -> 改候选树 -> Policy -> Solver
    -> 过了就换 Accepted；需要时 Persistence 写盘
```

DGUI 吃已经算完的矩形，不吃 Policy 的判定结果。用户输入不绕过画面直达 Session。

Persistence 保存产品状态：二叉树、Tab/比例、Tool Station、隐藏恢复、浮窗产品矩形。不保存 DGUI / native / Region。Tool Station 在 Session 里，不在普通 Pane 树里。

`EditorWorkbench` 拥有 Frozen Registry 和 Session；`EditorProductSurface` 只编排帧。二者是装配，不必画进总图。

## 2. 唯一所有权

| 事实 | 唯一 Owner |
|---|---|
| Pane 描述、能力、尺寸合同、内容 Provider | `FrozenEditorPaneRegistry` |
| 已接受布局、交互状态、隐藏恢复、revision、dirty | `EditorWorkspaceSession` |
| Scene Workspace 产品限制 | `EvaluateSceneDockPolicy` 纯函数 |
| 默认布局 | `BuildDefaultSceneWorkspaceLayout` 纯函数 |
| 精确矩形、splitter、目标和 preview geometry | `SolveWorkspaceGeometry` / `ResolveWorkspaceDockTargets` 纯函数 |
| 每帧绘制和 typed intent 收集 | `ComposeEditorWorkspaceFrame` |
| Pane 自身业务数据 | 对应 domain owner / Pane Provider |
| OS Window、GPU target、DPI、事件和 retirement | Application / backend |
| JSON 编解码和原子文件写入 | stateless persistence codec |

永久禁止第二个 Layout、Pane 或 Workspace owner。`EditorProductSurface` 只编排帧，不保存拓扑。

## 3. Pane Registry

### 3.1 生命周期

1. 内建模块和启动期插件模块调用 `RegisterPane`。
2. Composition root 调用一次 `Freeze()`。
3. `EditorWorkbench` 同时接收冻结 Registry 和 Workspace Session。
4. 运行期只读；当前产品合同不支持 register、unregister、hot unload 或插件 ABI。

### 3.2 Descriptor 允许内容

- `EditorPaneStableKey`
- title / icon
- category：`Utility` 或 `Panel`
- capabilities：Close / Tab / Split / Float
- size contract
- Pane Provider

### 3.3 Descriptor 禁止内容

- Region、Workspace、DefaultNode 或默认坐标
- DGUI / ImGui / native ID
- ReturnAnchor、HostId
- 产品特例或 Scene 停靠规则

当前产品合同中每个 `EditorPaneStableKey` 只有一个实例。布局树和持久化都直接使用 StableKey；不引入
TypeId、Instance GUID 或 Multiplicity。

插件 Pane 默认隐藏，通过 Window 菜单和 `ShowPane` 进入布局。内建 Pane 的默认位置由 Scene 默认布局
按 StableKey 决定；插件只按 category fallback。Inspector 的组件/属性扩展进入独立的
Inspector Extension Registry，不创建 Pane、Tab 或 Dock Node。

### 3.4 Provider 产品帧边界

Viewport 是唯一 `ViewportLeaf`，Tool Station 是树外产品单元；二者都不进入 Pane Registry。正式
Registry 只注册 Hierarchy、Inspector、Asset Browser、Console、Output Log 及未来完整独立 Pane。

内建 Pane Provider 通过 Workbench-owned `EditorScenePaneFrameContext` 借用当前帧 projection、service、
产品 UI state 和 typed intent collector。`EditorProductSurface` 在 Draw 前安装这些借用，在 Commit 或
Abort 后清空；Context 不拥有布局、Provider 业务数据、Session Candidate 或 native topology。Provider
只读取自己的 typed slot、调用现有 Pane surface，并把 surface 返回的 typed intent 追加到当前 pending
product frame。Draw 阶段不执行 domain mutation；Composer 或任一 Provider 失败时，整帧 Pane / Workspace
intents 一起丢弃。

这条 app-private frame seam 不扩张成 `void*`、`std::any`、ServiceLocator、通用 callback command、
PaneKind switch 或新的中央 Pane intent variant。当前没有真实 plugin ABI、hot unload 或运行期注册 owner；
树内启动模块只允许在同一个 mutable Registry 冻结前注册自己拥有的 Provider。真实插件 Pane 的业务状态
和 typed intent 仍由其模块自己的 domain owner / Provider 合同负责，Workspace 不为未来插件伪造第二套
命令系统。

## 4. 唯一状态模型

```text
EditorWorkspaceSession
├─ accepted : EditorWorkspaceAcceptedState
│  ├─ layout : EditorWorkspaceLayout
│  ├─ anchors : SceneWorkspaceAnchors
│  ├─ toolStation : EditorWorkspaceToolStationState
│  └─ hidden : EditorWorkspaceHiddenState
├─ interaction : EditorWorkspaceInteractionState
├─ revision
└─ persistenceDirty
```

代码类型是 `EditorWorkspaceAcceptedState` + `EditorWorkspaceSession`，没有 `EditorWorkspaceState`。

`EditorWorkspaceLayout` 只有：

```text
primaryRoot : NodeId
floatingRoots[] : { root : NodeId, logicalRect }
nodes : NodeArena<NodeId, NodeContent>

NodeContent =
  ViewportLeaf
  | PaneGroup { tabs: StableKey[], active: StableKey }
  | BinarySplit { axis, first, second, ratio }
```

### 4.1 硬不变量

- 全布局恰好一个 `ViewportLeaf`，不可关闭、不可成为 Tab。
- `PaneGroup.tabs` 非空、无重复；`active` 必须属于 `tabs`。
- 同一 StableKey 在 primary、floating 和 hidden 三者中只能出现一次。
- `BinarySplit` 恰好两个不同的有效子节点，ratio 有限且在合同范围内。
- 每个非根节点恰好一个父节点；禁止环、共享子树、孤儿和空节点。
- `primaryRoot` 必须可达 Viewport；floating root 不得包含 Viewport。
- 一次 Dock 操作只创建一个 `BinarySplit`。
- 产品树本身就是二叉树。禁止先建 N 叉产品树再映射成 DGUI 二叉树。

状态模型禁止出现 Region、WorkspaceKind、DguiId、DockNode、SemanticNode、NativeHost 或 Blob。

`BuildDefaultSceneWorkspaceLayout` 接收冻结 Pane Registry、typed `SceneWorkspacePaneKeys` 和当前
Workspace 布局尺寸。正式 StableKey 值由启动期 built-in 注册单点提供，默认布局不从旧 catalog 或
Pane 名称推导持久身份。右侧 Panel 与 Bottom Strip 优先取得 Pane size contract 的理想尺寸，
Hierarchy / Inspector 按理想高度比例分配，Viewport 获得剩余空间；任一分支无法满足 Pane、Viewport
或 Tool Station 可用下限时返回明确错误。构造结果同时返回 `SceneWorkspaceAnchors`，不把产品锚点写进
Layout Core。

### 4.2 Session-owned product state

`EditorWorkspaceAcceptedState` 是一次提交原子替换的产品值。Layout、Scene anchors、Tool Station 和
hidden recovery 不得拆成可独立提交的 owner。`revision`、`persistenceDirty` 和 Interaction 是 Session
运行时元数据，不属于持久化产品值。

`SceneWorkspaceAnchors::mainWorkAreaRoot` 指向 **Viewport 拥有的内容子树**，不是同时包住右侧 Panel 或
Bottom Strip 的外层父节点。默认布局中它与 `viewportLeaf` 相同；当 Pane 直接停靠到 Viewport 时，Session
把它原子提升为新 Split。`mainWorkAreaRoot` 也供 Show、Reset、Recovery 和默认布局等内部命令定位，
普通 Pane Tab / Pane Group 拖动不向用户发布 main-work-area 或 Workspace 外层目标。这个语义保证
Tool Station 不挤压右侧 Panel；Bottom Strip 是否延伸到 Tool Station 或右侧 Panel 下方，由自己的横向
span 明确决定。

Bottom Strip anchor 除了指向 Utility-only 产品子树，还保存一个由语义边界组成的横向 span。左边界只能
选择 Workspace 左边界或 Viewport 内容左边界，右边界只能选择 Viewport 内容右边界或 Workspace
右边界，二者组合恰好表达 `[V]`、`[L + V]`、`[V + R]` 和 `[L + V + R]` 四种连续范围。span 属于
Session Accepted state，与 root NodeId 一起 Normalize/remap 和持久化；它不是 Geometry 猜出的临时结果，
也不是第二个布局 owner。Geometry 使用该 span 组合 Tool Station、普通 Pane 树和右侧 Panel 的实际矩形。
Dock 操作必须先重组合法 BinarySplit Candidate 再求解该组合；禁止只覆盖求解后的某个 node rect、制造
不受产品树拥有的空洞或让普通 Pane 子树彼此重叠。

Bottom Strip 横向 span 是完整底栏容器的产品状态，不是任一 Pane Tab、PaneGroup 或内部 Split 的属性。
只有 Bottom Strip 专用 Drag Grip 发起的 Session-owned Span Gesture 提供显式宽度选择；该 Gesture 与
Pane Tab、PaneGroup 和普通 Dock Gesture 互斥，payload 始终引用 `bottomStrip.root` 所代表的完整子树。
普通 Dock 不发布 span Target，也不得根据指针位置、停留时间或 release fallback 推断宽度；但 Viewport
左右局部 Dock 必须在同一个 PreparedProposal 内把已有 span 原子扩到新 Pane 所在一侧，使新 Pane 始终
止于 Bottom Strip 上方。这个扩展是 Dock Candidate 的结构协调，不是第二条宽度选择路径。

Tool Station 是独立产品单元，不进入普通 Pane 树。其状态只保存用户选择的 placement、可见性和
Context Deck 展开状态。placement 是 typed variant：docked placement 只允许主工作区左/右；floating
placement 只保存 Duct 逻辑矩形。当前工具、Provider 业务数据、宽高合同、求解后矩形和 native window
identity 都不属于 Workspace Session。

Docked Pane 隐藏恢复使用按精确程度排序的 typed candidates：Tab candidate 保存 PaneGroup 与插入索引；
Split candidate 保存目标节点、轴、前后位置和 first-child ratio。候选只描述恢复意图，Show 时仍须通过
当前 Policy 和 Geometry。Normalize 后可解析的 candidate 原子 remap；已失效的可选 candidate 从链中
移除。链为空表示使用产品默认位置，不是错误。

完整 floating tree 被隐藏时，单 Pane anchor 无法保留顺序无关的 Tab/Split 恢复语义。Session-owned
hidden state 因此保存共享 floating recovery group：稳定 group identity、原始产品树 blueprint、逻辑
矩形，以及可选的当前可见 floating root。Hidden Pane 通过 group identity 引用同一 blueprint。第一个
恢复的 Pane 使用原矩形；后续 Pane 从同一 blueprint 投影并 Normalize，因此恢复顺序不能改变全部 Pane
显示后的最终结构。blueprint 是恢复信息，不是第二棵当前可见产品树。

Scene anchors 是 Candidate 的必需引用；任何一个无法 remap 都取消事务。Recovery candidates 是有序
fallback，单个 candidate 无法 remap 时只删除该 candidate。共享 floating recovery group 的当前可见
root 若存在则是必需引用；无法 remap 时取消事务，不能让 group 与可见 floating tree 脱节。

### 4.3 Window menu 与普通 Workspace 命令

Window 菜单从 Frozen Registry 按冻结顺序投影 Panel / Utility item，item identity 是 StableKey；勾选状态
只查询 Session Accepted 中该 Pane 当前位于 visible tree 还是 hidden state。Viewport 与 Tool Station 不在
这组菜单项中。

Activate、Close、Show、Resize 和 Reset 都通过带 base revision 的 typed command 进入 Session。`ClosePane`
只允许具有 Close capability 的普通 Pane，并在移除可见 Pane 时记录 typed recovery、进入 hidden state、
折叠空 Tab / Split；Window 菜单取消勾选使用该命令。Show 先按当前仍合法的 recovery candidates 恢复；
全部失效后，内建 Pane 使用 Scene 默认关系，未知启动 Pane 使用 category fallback：Panel 在 Workspace
右侧创建合法独立 PaneGroup，Utility 在 main work area 底部创建合法独立 PaneGroup。fallback 不可通过
Policy / usable minimum 时 Pane 继续 hidden，不改投其他位置。

Reset 由 `BuildDefaultSceneWorkspaceLayout` 一次产生完整 Candidate，保留 Pane 自身业务/UI 状态；默认 Pane
恢复默认可见性，非默认启动 Pane 保持 hidden。上述命令都必须走 clone、Apply、Normalize、Validate、
anchor/recovery remap、Policy、Geometry 和一次 Accepted swap；失败不能部分修改 Accepted、revision 或
dirty。

## 5. 纯核心与产品 Policy

### 5.1 Layout Core

Layout Core 只负责通用结构：

- insert/remove/move tab；
- merge PaneGroup；
- binary split；
- close/show；
- primary/floating root 操作；
- normalize 空组、单子分支、无意义同轴嵌套；
- validate 树结构与 StableKey 唯一性。

Layout Core 不知道 Hierarchy、Inspector、Utility、Tool Station 或顶部禁停。

### 5.2 Scene Workspace Policy

所有 PRD 约束集中在一个 Scene Policy：

- category 的 Tab/Split 兼容性；
- Viewport、leaf、内部 main work area / workspace 和 Bottom Strip horizontal span target；
- 顶部不接受普通 Pane；
- Tool Station 只在主工作区左右吸附且不进入普通树；
- Bottom Strip、Hierarchy、Inspector、Utility Pane 的产品规则；
- capability 和 size contract；
- 最大深度、自嵌套与无意义递归限制；
- default placement 和 RecoveryAnchor 解析。

`EvaluateSceneDockPolicy` 接收已完成结构校验的 Candidate、Session remap 后的
`SceneWorkspaceAnchors`、冻结 Pane Registry 和 typed proposal。proposal 的 target variant 明确区分
Pane leaf、Viewport、main work area、Workspace 和 Bottom Strip 横向 span；Policy 只判定，不修改
Candidate、anchors 或 Registry。普通拖动入口只发布同 category 的 leaf target 和 Viewport target：
Viewport 对 Panel 只允许左/右，对 Utility 允许左/右，并仅在 Bottom Strip 缺席时允许下方重建默认底栏。
main work area / Workspace target 是 Show、Reset、Recovery 和默认布局等内部命令的 typed 能力，不参与
普通指针拖动。

`ValidateSceneWorkspacePolicy` 负责不依赖具体 proposal 的全局产品规则，并由
`EvaluateSceneDockPolicy` 先行调用。它要求 Bottom Strip anchor 指向 primary tree 中持续贴住底边的
Utility-only 子树，并对 primary tree 与每棵 floating tree 分别执行八层 Split 硬上限；它不计算尺寸、
不修复 anchors，也不改变 Candidate。

Pane Descriptor 不承载这些约束。换产品 Workspace 时替换 Policy，不改 Layout Core。

## 6. Dock 交互事务

Composer 只画并发出 typed intents。DGUI/ImGui 不直接改树，也不存在 capture native topology、反向映射、
失败再 rollback 的路径。

Pane Tab Gesture 与 Bottom Strip Span Gesture 是 Session Interaction 中两个互斥的 typed 状态机。前者
只处理 Pane 级重排、同类叶子合并 / Split 和 Viewport 左右 / 缺席底栏时的下方恢复；后者只能由
Bottom Strip Grip 建立，并只发布四个横向 span Target。Span Gesture 不复用 Pane Tab payload。

```text
Begin drag
  payload + baseRevision
        |
        v
previous-frame solved rectangles hit-test
        |
        v
clone Accepted -> Candidate
        |
        v
Apply -> Normalize -> Validate structure
      -> Evaluate Scene Policy -> Solve exact geometry
        |
        +-- fail: no proposal, no preview, Accepted unchanged
        |
        `-- pass: PreparedProposal { Candidate, exactPreviewGeometry }
                           |
                     mouse release
                           |
                baseRevision still current?
                    | no             | yes
                  cancel          atomic swap
                                  revision + 1
                                  dirty = true
```

Preview 直接使用 PreparedProposal 的精确 geometry；提交使用同一个 Candidate。因此预览结果和放手结果
必须一致。revision 过期、目标消失、尺寸不足或 Policy 失败都只取消本次操作，不产生半提交状态。

PreparedProposal 不再把 Preview 压缩成“移动 Pane 的一个矩形”。它输出 immutable
`EditorWorkspaceDockPreviewGeometry`：所有受影响区域的最终矩形、最终 splitter、可选 Tab 插入槽和
高亮 Target。Composer 只绘制这份结果，不读取 Candidate，也不自行重算顺序或比例。单 Pane、同轴
二/三分、Tab 插入和 Bottom Strip 四范围都使用这一份 Preview 合同。

方向 Split 的尺寸参数由 Geometry 根据上一帧已求解目标矩形、移动内容 ideal size、双方 usable minimum
和 splitter 厚度通过 `ResolveWorkspaceDockSplit` 纯求解；Layout Ops 只消费求解结果并返回新
PaneGroup / Split 节点，不读取 Pane Descriptor 或 Scene Policy。Normalize 后，Session 使用 remap
解析移动子树节点；`ResolveWorkspaceDockPreviewGeometry` 从同一个 Candidate Geometry 投影全部受影响
区域、splitter 与 Tab 插入槽。Geometry 不克隆、不 Apply、不 Normalize Candidate，也不另算一份
近似 Preview。

## 7. Geometry 与 Immediate Dock View

Geometry Solver 输入只包括已接受/候选产品树、anchors、尺寸合同、workspace rect 和 DPI scale；输出：

- 每个 leaf/group/split 的精确矩形；
- splitter 矩形；
- Workspace、main work area、Viewport 和当前 leaf 的无状态矩形；
- 供内部命令和 Geometry 单元验证使用的 Workspace / main work area 边界几何；普通 Pane 指针拖动不
  消费这些边界来切换宿主；
- Policy 已批准 typed targets 的固定槽位几何：普通叶子使用中心距 `44` logical px 的固定局部十字，
  Viewport 复用左、右、下槽位；main work area 与 Workspace 的 target geometry 只服务内部 typed 命令；
- 每个 target 独立输出固定 `32 x 32` logical px visible rect 与同中心 `40 x 40` logical px hit rect；
  Geometry 不缩小、夹紧或重排，集合无法完整容纳或 hit rect 重叠时整组安全缺席；
- PreparedProposal 的完整 preview geometry，包括受影响区域、splitter 和 Tab 插入槽；
- 可用下限和紧急下限的求解结果。

`SolveWorkspaceTreeGeometry` 是 Geometry Solver 内部的纯二叉树平铺核心：输入一个产品树 root、
Duct 自有逻辑矩形和 splitter 厚度，输出该树所有节点与 splitter 的精确矩形。它不依赖 DGUI，
也不负责 Tool Station、尺寸合同、drop target 或 proposal preview。`SolveWorkspaceGeometry` 组合产品
矩形、边界几何和尺寸合同；`ResolveWorkspaceDockTargets` 接收该求解结果与 Policy 已批准的 typed
targets，在同一个 Geometry owner 内输出 target visible/hit rect。proposal preview 仍由后续完整
Geometry 路径求解。

普通 Pane pointer gesture 只有 `Idle`、`Pressed` 和 `Dragging`；Pressed 保存 source、press position 与
base revision，只有超过阈值才进入 Dragging。Dragging 每帧直接命中同类 PaneLeaf 或 Viewport，跨类
Pane、Tool Station、工作区空白和窗口边缘都返回无宿主。宿主变化立即清除旧 highlight / Preview；只有
命中当前宿主的合法 target hit rect，Session 才沿固定事务链构造 PreparedProposal。这里没有候选范围、
延迟激活、滞回或透明穿透。

Bottom Strip Span Gesture 由专用 Grip 显式进入；Session 累计正式产品帧提供的真实时间，原地持续按住
`250 ms` 或超过统一拖动阈值后，Geometry 直接输出一组稳定的四个 span Target，Session 为每个合法
Target 准备完整 Candidate。目标组必须限制在 Workspace 内，并在本次 Gesture 中保持固定，不能根据
当前指针逐帧追逐。

`ComposeEditorWorkspaceFrame` 使用 DGUI primitive 自己绘制 Tab、Tab Strip、splitter、drop target 和
preview，并调用 Pane Provider 绘制内容。它消费 Geometry 的独立 visible rect / hit rect，绘制时不
放大 target 图形来伪装 hit area，也不持有 candidate / active scope 或计时状态。它不调用正式 Editor
的 ImGui DockNode/DockBuilder，也不读取或写入 ImGui ini。

## 8. 持久化

唯一文件为产品状态 `editor_workspace.json`；格式版本由 JSON 内部 schema 字段表达。只保存：

- primary/floating 二叉树；
- StableKey Tab 和 active Tab；
- split axis/ratio；
- Scene anchors；
- Bottom Strip root 与横向 span；
- Tool Station 状态；
- hidden Pane 与 RecoveryAnchor；
- 必要的产品级浮窗矩形（浮窗阶段启用）。

禁止保存 DGUI/ImGui/native/runtime ID、DockNode、ini、native topology 或 blob。

Codec 无状态；写入使用原子替换。未知 schema 返回明确的 SchemaVersionMismatch，由 Workbench 保留原文件
并构造确定性默认布局。没有旧 schema reader、迁移器、双读、双写或运行时 fallback。

项目级用户文件名固定为 `editor_workspace.json`。旧 `workspace_layout.duct` 不读取、不迁移、不改写。JSON 顶层
只有 schema literal `duct.editor.workspace.layout`、整数 version `3` 和 Accepted product state。节点使用
codec-local references 重建 NodeArena；运行时 `EditorWorkspaceNodeId` 数值不进入文件。产品逻辑矩形只包括
`floatingRoots[].logicalRect` 和 Tool Station floating placement；Codec 不保存 Interaction、revision、dirty、
求解后的 Geometry 或 Provider 状态。Bottom Strip 保存 `root`、左右边界、`collapsed` 和
`rememberedHeight`，这些字段构成当前 schema 的完整合同。

decode 必须先 parse schema，再重建节点与 codec-local 引用、解析 Registry StableKey、验证 Accepted / Scene
Policy，最后用当前 Workspace rect 求解 Geometry。Codec 只返回值或明确错误，不自行选择默认布局。missing
file 由 Workbench 解释为首次使用；未知 version、损坏树、重复/缺失 StableKey、路径查询或读取失败都保留
原文件并记录诊断，再由 Workbench 构造确定性默认 Session。Registry Freeze 或默认布局构造失败则阻止进入
Workspace，不能显示空壳。

Session 提供带 revision 的 persistence snapshot。只有对应 revision 的 atomic write 成功后才能确认并清除
dirty；写失败或写入期间 revision 已前进时 dirty 保持。布局不再依赖 DGUI generation，因此 DPI / UI
backend rebuild 保留同一个 Session，只在下一帧用新矩形和 scale 重算 Geometry，不 Capture / Restore
产品布局。

## 9. Platform 与浮窗边界

产品布局可表达 `floatingRoots`，但浮窗 / `MultiViewportPolicy::Required` 未启用。
正式 Editor 保持 `MultiViewportPolicy::Disabled`，不改为 Required。

Workspace Session 只拥有“哪棵产品树是浮动的”和产品矩形；Application/backend 继续拥有 native
Window、swapchain/presentation target、DPI、事件路由和 GPU-safe retirement。Editor Window Host 只能是
这两层之间的 app-private adapter，不能保存第二份产品 topology。

## 10. 文件处置

### 保留并清理

- `editor_pane_registry.*`
- `editor_pane_identity.*`：删除 Region、DGUI、DefaultPlacement、实例身份
- `editor_pane_provider.h`
- Scene Pane providers/context
- Pane surface/projector/theme

### 重写或新增

- `editor_scene_pane_keys.h`
- `editor_scene_workspace_state.h`
- `editor_scene_workspace_layout_defaults.*`
- `editor_workspace_codec.*`
- `editor_product_surface.*`
- `editor_scene_product_units.*`
- `editor_workspace_state.*`
- `editor_workspace_layout_ops.*`
- `editor_scene_workspace_policy.*`
- `editor_workspace_geometry.*`
- `editor_workspace_session.*`
- `editor_workspace_intent.h`

### 在正式路径切换时删除

- `editor_dock_region.h`
- `editor_pane_runtime.*`
- `editor_workspace_model.*`
- `editor_workspace_runtime.*`
- `editor_workspace_host_reducer.*`
- `editor_workspace_drag_transaction.*`
- `editor_workspace_presets.*`
- `editor_workspace_shell_layout.*`
- `editor_scene_workspace_docking.*`
- 当前 `editor_window_host_runtime.*`
- 当前 `editor_scene_workspace_defaults.*`
- 对应旧测试与 CMake 条目

正式 Editor 立即断开 `DguiDockRuntime`。只有全仓其他消费者归零后才决定是否删除 DGUI 自身的该设施；
不得借本批破坏 lab 或其他独立消费者。

## 11. Failure Contract

- Registry 重复 StableKey、非法 descriptor 或 Freeze 后注册：启动失败。
- 加载布局结构非法、StableKey 不存在或 schema 不支持：报告明确错误并使用确定性默认布局；不改写坏文件。
- Intent/Policy/geometry 失败：当前交互取消，Accepted 不变。
- Composer/Provider 绘制失败：整帧按现有 recoverable frame contract 失败，不提交 pending intent。
- persistence 写失败：Accepted 保留、dirty 保留并报告错误，不伪装已保存。
- native host create/present/retire 失败：由 platform contract 报告，不能污染产品树或造成 Editor 崩溃。

## 12. 架构完成条件

当前为 `v0`（代码已接线）。升到更高完成态仍需以下证据；浮窗 / `MultiViewportPolicy::Required` 未启用，不得计入已完成：

1. 正式 Editor 从 `EditorWorkbench` 构造并消费唯一 Session；
2. Workspace public/app-private state headers 无 Region、DGUI Dock、native ID 或 blob；
3. pure tree/policy/geometry/session 测试通过；
4. 正式 Editor 不调用 DGUI native Dock topology；
5. `editor_workspace.json` round-trip 和损坏/未知版本拒绝通过；
6. 用户在正式 Editor 完成 Dock、Tab、Split、Hide/Show、重启恢复的人工 Gate；
7. 浮窗仅在独立 M4 Gate 后计入完成声明。
