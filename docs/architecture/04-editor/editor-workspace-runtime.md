---
id: editor-workspace-runtime
layer: 12
title: Editor Workspace Runtime
status: v0
path: editor-app/app/workspace/
group: tools
cmake_targets: []
depends_on: [core, platform, editor-framework, editor-widgets, dgui, ui-runtime]
depends_on_planned: [editor-window-hosts]
standards:
  layer-discipline: n/a
  result-error-handling: n/a
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor Workspace Runtime

## 1. 运行时边界

Editor Workspace 由一份 Accepted State、一个事务 owner、四个 Primary 容器和零到多个 floating
root 组成。所有宿主共享同一 `NodeArena`、手势状态机和 persistence document。

```text
FrozenPaneRegistry
          |
          v
Workbench owns editor::workspace::Session
          |
          v
ProductSurface
  snapshot -> geometry -> draw -> typed intents
          |
          v
editor::workspace::Session
  clone -> apply -> normalize -> validate -> policy -> geometry
  -> Prepared Proposal -> preview / atomic commit
          |
          v
editor_workspace.json
```

`editor::workspace::Session` 是 Accepted State、手势、Candidate、revision 和 persistence dirty 的唯一可变
owner。Geometry、Composition、Pane Provider 与 Codec 不持有第二份产品状态。

逻辑输入焦点由 Workbench 的 `InputSession` 持有，Workspace 只提供 Tab 激活、关闭、隐藏、停靠和
浮动迁移的接受结果。Composition 通过 DGUI `InputScope` 观察实际 Tab / 内容交互；观察与
`WorkspaceIntentAccumulator` 分开收集，不向 Workspace 意图追加输入矩形。成功提交后产品层才
把请求映射到已接受的活动 Tab 与真实宿主。布局 revision 不使仍有效的 Pane 身份失效，焦点也不
进入 persistence document。关闭当前 Pane 时使用同组新活动 Tab，再同窗口 Viewport 的回退规则。

配套总图：
[`duct-editor-dock-architecture.svg`](../../reference/editor-workspace/duct-editor-dock-architecture.svg)。

## 2. Accepted State

```text
editor::workspace::AcceptedState
├─ layout
│  ├─ NodeArena
│  └─ floatingRoots[]
│     ├─ runtime window id
│     ├─ Pane tree root
│     └─ logical rect
├─ anchors
│  ├─ viewportLeaf
│  ├─ mainWorkAreaRoot
│  ├─ leftSideRoot?
│  ├─ rightSideRoot?
│  ├─ leftSideRememberedWidth
│  ├─ rightSideRememberedWidth
│  └─ bottomStrip
│     ├─ root?
│     ├─ coverage
│     ├─ collapsed
│     └─ rememberedHeight
├─ toolStation
└─ hidden
```

### 2.1 产品容器

| 容器 | Root | 内容 | 身份规则 |
|------|------|------|----------|
| Main Work Area | `mainWorkAreaRoot` | Viewport 与全部 Local Pane | 始终存在 |
| Left Side | `leftSideRoot?` | Panel / Utility Pane tree | 可缺席，宽度独立记忆 |
| Right Side | `rightSideRoot?` | Panel / Utility Pane tree | 可缺席，宽度独立记忆 |
| Bottom Strip | `bottomStrip.root?` | Utility Pane tree | 可缺席，coverage/collapse/height 独立记忆 |
| Floating Tool Window | `floatingRoots[].root` | Panel / Utility Pane tree | 可有多个；每个 root 对应一个原生 Tool Window |

四个 Primary root 与 floating roots 互不重叠。`viewportLeaf` 是 `mainWorkAreaRoot` 内唯一的 Viewport
叶子。Split、Merge、Normalize、Resize 不得根据结果矩形重判容器身份。

Tool Station 不属于四棵 Pane tree。它是固定在 Workspace 最左侧的产品单元，位置不是可变 Accepted
State。Accepted State 只保存其显示和 Context Deck 产品状态。

### 2.2 Pane tree

Pane tree 只有三种节点：

- `editor::workspace::PaneGroup`：同类别 Tab 组；
- `editor::workspace::BinarySplit`：左右或上下二叉切分；
- `editor::workspace::ViewportLeaf`：Main 中唯一 Viewport 叶子。

Pane Group 内类别必须一致。Left/Right Side 可以包含多个组，但 Bottom Strip 整棵 tree 只能包含
Utility。Viewport 不参与 Tab 合并。

### 2.3 Host 归属

Pane Tab 与 Pane Group 的指针 Ghost 由 `PaneTabStrip` 通过 DGUI 的 frame-owned pointer
preview window 绘制。它跟随 screen-space pointer，跨出来源原生窗口后仍显示；不属于 Accepted
State、Floating Tool Window tree 或 Dock target，不接收输入，也不改变 Workspace 手势 owner。

`editor::workspace::HostId` 只表达当前手势直接命中的宿主：Primary、某个 Floating Tool Window 或
Outside。它不创建第二份布局状态。

- Primary 拥有 Tool Station 与 Main / Left / Right / Bottom roots；
- 每个 Floating Tool Window 只拥有 `floatingRoots` 中的一棵 Pane tree；
- floating tree 不能包含 Viewport；
- Pane Tab 与 Pane Group 可以从 Primary detach、从浮窗 redock 到 Primary，或在浮窗之间移动；
- 原生 caption 只移动 OS 窗口，不能触发 Pane Dock；
- 浮窗 X 原子隐藏完整 root，不执行 Return 或隐式 redock；
- 源浮窗抽取后还有节点时继续存在，Normalize 后为空时才移除该 floating root。

Host 转移仍使用同一 Candidate：先抽取 source，再对明确命中的 target Merge/Split，随后 Normalize、
Validate、Geometry 和原子提交。Outside release 创建新 floating root；没有 Prepared Candidate 时取消，
不得按屏幕位置猜测目标容器。

## 3. Dock 领域语义

Dock Target 是显式领域值：

```text
SceneDockTarget
├─ Pane { paneGroup, placement }
└─ ViewportEdge { scope, edge }
   ├─ scope: Local | Outer
   └─ edge: Left | Right | Bottom
```

### 3.1 Viewport 六 Target

指针位于字面 `viewportLeaf` 时，Session 发布固定模板：

| Target | Candidate 操作 | 容器身份 |
|--------|----------------|----------|
| Local Left | 在 Viewport 左侧切分 | Main |
| Local Right | 在 Viewport 右侧切分 | Main |
| Local Bottom | 在 Viewport 下方切分 | Main |
| Outer Left | 移入或切分 Left Side；清除左 coverage | Left Side |
| Outer Right | 移入或切分 Right Side；清除右 coverage | Right Side |
| Outer Bottom | 移入或切分 Bottom Strip | Bottom Strip |

Local 与 Outer 不存在隐式转换。Local Bottom 只允许一条 Viewport-owned 直接下方分支；位置占用时
disabled。Outer Left/Right 接收具备能力的 Panel 或 Utility，Outer Bottom 只接收 Utility。源 Pane
已属于目标 Outer 容器时该 Outer Target disabled。

Outer 是结果 scope，不是屏幕外 Target。六 Target 全部位于字面 Viewport；Workspace 外沿、Tool
Station、Bottom Strip 和状态栏不发布另一套 Outer Target。

### 3.2 Pane Target

命中同类别 Pane leaf 时发布 Center + L/R/T/B：

- Center 合并或精确插入 Tab；
- L/R/T/B 在目标 leaf 内 Split；
- 结果继承目标 Pane 所属容器；
- Local 内操作保持 Main，Side 内操作保持 Side，Bottom Strip 内操作保持 Bottom Strip；
- 显式命中另一个容器中的 Pane 才发生跨容器移动。

单 Pane Tab 与 Pane Group 使用同一 Target、Policy、Candidate 和 Commit 语义，区别只在抽取粒度。

### 3.3 直接宿主与不透明区域

宿主只可能是字面 Viewport 或同类别 Pane leaf。Pane、Tool Station、Bottom Strip、状态栏、跨类别
Pane、普通空白和窗口边缘都是不透明区域，不能继续向下寻找 Viewport Target。

直接宿主变化时当帧清除旧 Target、highlight 和 Preview。Release 没有 Prepared Proposal 就取消，
不得用邻近、方向、延迟或历史候选猜测。

## 4. Target Geometry

所有数值是 logical px，最终统一乘 Editor UI Scale。

| Target | visible rect | hit rect |
|--------|--------------|----------|
| Pane | `24 x 24` | 同中心 `40 x 40` |
| Viewport Local L/R/B | `24 x 24` | 同中心 `40 x 40` |
| Viewport Outer L/R/B | `32 x 32` | 同中心 `40 x 40` |
| Bottom Strip 四状态 | `32 x 32` | 同中心 `40 x 40` |

- Local 中心距 Viewport 中心 `44`；Outer 中心距 `88`；
- 所有槽位先确定 hit center，再按各自 visible size 绘制；
- visible size 差异不得移动 Target center；
- disabled 保留原槽位，不去重、不重排；
- 六个 Viewport hit rect 无法完整、互不重叠地放入时整组不发布；
- Local 使用轻量方向块；Outer 使用更强方向块与边框；
- Outer Target 与 Bottom Strip 四状态 Target 可见尺寸相同，但图形分别表达 Dock 方向与覆盖范围。

## 5. 固定 Workspace Geometry

横向拓扑只有一个合法顺序：

```text
Tool Station | Left Side? | Main Work Area | Right Side?
```

Tool Station 永远是最左单元。Left Side 只能位于 Tool Station 与 Main 之间，Right Side 只能位于 Main
右侧。不存在 Tool Station 右置，也不存在任何 Pane 位于 Tool Station 左侧的合法 Geometry。

Tool Station 展开/折叠只从 Main 取得或归还宽度，不改变 Side 宽度、Pane root 或容器身份。存在 Left Side
时，它会随 `Tool Station | Left | Main` 的固定横向顺序整体平移。

Main Work Area 先作为一个整体求解 Viewport 与 Local Pane。Bottom Strip 再按 coverage 覆盖横向区域，
因此 Bottom Strip 永远位于完整 Main tree 下方，不从 Main 内部截断 Local Pane。

## 6. Bottom Strip coverage

Bottom Strip 状态是：

```text
root? + coverage + collapsed + rememberedHeight
```

四种外部状态：

| Coverage | 覆盖列 |
|----------|--------|
| `Main` | Main |
| `LeftAndMain` | Tool Station + Left Side? + Main |
| `MainAndRight` | Main + Right Side? |
| `Full` | Tool Station + Left Side? + Main + Right Side? |

四个状态 Target 固定排列。Side 当前缺席不构成不可兑现：coverage 仍可明确选择并作为休眠状态保存；
只有完整 Candidate 无法通过 Geometry 或产品合同验证时，对应 Target disabled。Target 不消失、不去重、
不重排，Side 内部 Split 数量也不改变 coverage 状态数。

### 6.1 Outer Dock 联动

Outer Left 必须生成全高 Left Side，因此同一 Candidate 清除左覆盖：

```text
Main -> Main
LeftAndMain -> Main
MainAndRight -> MainAndRight
Full -> MainAndRight
```

Outer Right 对称地清除右覆盖：

```text
Main -> Main
LeftAndMain -> LeftAndMain
MainAndRight -> Main
Full -> LeftAndMain
```

Bottom Strip root 缺席时也更新休眠 coverage。用户之后明确选择 coverage Target 时，最后操作获胜：
Bottom Strip 可再次覆盖对应 Side，但 Side root 与 Side 身份不变。清空 Side 不自动恢复历史 coverage。

Collapse 只折叠 Bottom Strip tree，不改 root、coverage、Tab、active 或 Split。收起状态仍按同一 coverage
占据当前 Tab 行高度。

## 7. Candidate、Preview 与 Commit

每次有效 Target 都执行：

1. 克隆 Accepted State；
2. 抽取 Tab 或 Group；
3. 应用 Pane、Local 或 Outer 操作；
4. Outer Left/Right 同步更新 coverage；
5. Normalize NodeArena、roots 与 recovery 引用；
6. 验证固定拓扑、类别、容器、Policy 与 minimum；
7. 求解完整 Candidate Geometry；
8. 从同一 Candidate 生成 enabled、highlight、coverage selected state 和 Preview；
9. Release 原子接受该 Prepared Proposal。

Preview 必须同时表达 incoming Pane 与 coverage 联动后的 Side/Bottom Strip 最终矩形。Draw 层不能保存
第二份 Candidate，也不能在 Release 时重新求解或 fallback。

Center 合并同样遵守完整 Candidate 合同。单 Tab 与 Group、源 Pane 与目标 Pane 的两个拖动方向都必须
先完成抽取、合并、Normalize 和完整 Geometry 求解；只有这份 Prepared Candidate 成功时才允许 Target
enabled/highlight，Release 直接接受同一份 Candidate，不得在松手时重新合并或走另一条快捷路径。

## 8. 尺寸与失败

- Pane、Viewport、Tool Station、Side 与 Bottom Strip 各自提供 minimum / ideal；
- Local Left / Outer Left 共享 `leftSideRememberedWidth`，Local Right / Outer Right 共享
  `rightSideRememberedWidth`；同方向 Side Column 宽度一致，Outer 只改变纵向 scope；
- Viewport 到 Main root 的水平祖先 split 是 Local Side 边界。用户拖动该边界时，Session 在同一事务中
  更新 split ratio 与对应 remembered width；Outer Side shell splitter 写入同一个方向字段。其余 Pane
  tree splitter 只更新自身 ratio，不得覆盖 Side 宽度；
- Splitter resize 是 Press / Move / Release 手势。Press 冻结 Accepted State、完整 Workspace Geometry
  与指针起点；每次 Move 都从这份快照加当前指针位移重新求解，不能把上一帧重排后的 Geometry 当成
  新起点。同方向 Local 与 Outer 同时存在时，拖 Local 边界调整两列占用的总宽度，再解出共享列宽；
  两个边界不能在同一帧分别反向改写 remembered width；
- 左右 Side Column 把 remembered width 作为首选宽度，而不是当前 Geometry 的准入门槛；Candidate
  Column 的 usable minimum 更大时，直接 Group Dock、单 Pane Dock 和 Tab/Group 合并都在同一
  Candidate 中提升对应 remembered width；临时空间收紧只能缩小本次实际宽度，不能反向覆盖记忆值；
- Side Candidate 先建立完整拓扑再求解 Geometry。求解器可以把现有左右 Side 和 Main 内相邻分支压到
  当前 size tier 的 minimum，为新列让出空间；Tool Station 与 Bottom Strip 不参与横向借空间；
- Pane 方向 Split 与 Local Bottom 都以 50/50 为偏好，按移出源 Pane 后两棵子树各自的 minimum
  夹紧。先建立完整 Candidate 拓扑，再自底向上测量并自顶向下分配；不以旧目标组的尺寸或强制等分
  提前拒绝。优先使用目标区域，其次由同一宿主的祖先和柔性 shell 让出空间；不改变用户指定的 scope；
- Primary 和每个 Floating Host 分别选择 usable / emergency minimum，其他浮窗的紧凑状态不能降低
  当前宿主的约束。usable 是首选，emergency 是紧凑下限；空间确实不足时才禁用目标；
- Floating Candidate 在现有矩形仍放不下紧凑下限时，可扩到最小足够尺寸，并在观测到的 monitor work
  area 内调整位置；work area 不进入持久布局。Primary 只内部重排，不改变 OS 尺寸或最大化状态；
- Hover 不改变 native window。PreparedProposal 同时确定几何预览与最终布局，溢出原浮窗的预览借用
  DGUI 的无输入桌面预览窗。提交后现有 FloatingToolWindows 发出一次 placement request，等待 backend
  平台同步再接受位置回写；旧帧 placement 不能覆盖该请求，关闭窗口同时删除等待状态；
- Side 没有脱离完整 Workspace 的固定硬上限；当前可拖动上限由 Geometry 在扣除 splitter、固定 Tool
  Station、Main 与另一侧活动 minimum 后动态给出。Candidate Column minimum 可以扩大 Side；只有完整
  Workspace 的活动 minimum 仍然放不下时 Target disabled；不得因为当前 ratio 或 remembered width
  暂时放不下就提前禁用，也不退回 50/50 或另一种 scope；
- Split ratio、Side width、Bottom height 在提交前验证；
- Candidate 无法满足 minimum 时 Target disabled；
- Geometry 可以在真实 minimum 内夹紧比例，不能换 scope、把方向拆分改成 Tab 合并或移动 Target 来伪装成功；
- 无法生成完整 Geometry 时返回显式错误并取消 Candidate。

Workspace 手势在应用真正失焦、指针位置无效或按键区间已经结束而没有 release 时取消；取消清除
候选与拖影，不产生布局提交。内部 Editor 窗口之间的焦点转移保留有效拖动。原始窗口焦点事件与
应用焦点由 backend 区分，ProductSurface 消费 DGUI 的有效性事实，不比较 ImGui 的无效坐标哨兵。

## 9. Persistence

`editor_workspace.json` 使用 `duct.editor.workspace.layout` schema v5。旧 schema（含 v4）不迁移，
继续按现有加载失败规则保留源文件并采用默认 workspace。

v5 精确保存：

- NodeArena、floating Pane tree、logical rect 与 recovery；
- Main / Left / Right / Bottom roots；
- Viewport anchor 与 Side remembered widths；
- Bottom Strip `root? / coverage / collapsed / rememberedHeight`；
- Tool Station visibility 与 Context Deck 状态，不保存左右 placement；
- Viewport 布局预设、active 槽位与四个稳定槽位的 projection、position、yaw/pitch、FOV、near/far
  和 orthographicHeight、focusDistance。v5 要求 focusDistance 字段，缺失或非有限值返回 Err，
  有限距离下限钳到 0.001；缺字段文件沿现有加载规则回默认，不迁移或提升 schema。
  运行态唯一 owner 是 ViewportController；AcceptedState.viewport 是
  codec 加载/保存载体，Session 接收和提交时清空，不参与 Session 活状态校验。codec 解码验证视口，
  Workbench 加载后恢复 controller；controller 与加载/上次成功保存基线比较产生 PersistenceDirty。
  正常关闭仅在 Session 或 controller 变脏时采集并原子保存，成功后确认基线；无变化不写盘；
- 不保存 process-local `editor::workspace::FloatingWindowId`、DGUI viewport id、platform WindowId 或 native monitor
  identity；加载时为每个 restored floating tree 重新分配 runtime id。

Decoder 要求 schema、version、字段集合、类型和全部布局不变量精确成立。任何不匹配返回显式错误。
加载失败保留源文件，产品入口采用 deterministic default；保存使用原子替换。

## 10. 默认布局与恢复

默认 Scene Workspace：

- Tool Station 固定最左；
- Viewport 独占 Main；
- Left Side 缺席；
- Hierarchy / Inspector 组成 Right Side；
- Asset Browser / Console / Output Log 组成 Bottom Strip；
- Bottom Strip coverage 为 LeftAndMain。

Show、Reset、Close 与 Recovery 使用显式容器身份，不复用屏幕位置或 Target 命中猜测。恢复 Candidate
必须经过 Registry、Policy、Layout 与 Geometry 验证。

## 11. 模块边界

| 文件 | 职责 |
|------|------|
| `editor_scene_workspace_state.*` | roots、Side sizes 与 Bottom Strip 状态 |
| `editor_scene_workspace_policy.*` | Pane 类别、capability 与 Target 合法性 |
| `editor_workspace_layout_ops.*` | Tab/Group 抽取、合并、Split、Normalize |
| `editor_workspace_geometry.*` | 固定 Workspace 外壳、Pane tree、Target、Preview 与 Resize |
| `editor_workspace_recovery.*` | Close/Show/关闭浮窗的纯规划：返回候选，不提交、不分配浮窗 ID |
| `editor_workspace_session.cpp` | Intent 分发、接受状态提交与持久化确认；批量 Intent 遇错即停 |
| `editor_workspace_docking.cpp` | 停靠目标、候选布局与释放时的 Prepared Proposal 匹配 |
| `editor_workspace_gestures.cpp` | 同一 Session 内的拖动、Resize、Bottom Strip 长按与浮窗脱离手势 |
| `editor_workspace_composition.*` | DGUI 绘制与 typed intent 收集 |
| `editor_workspace_codec.*` | schema v5 精确编解码与原子 IO |
| `editor_scene_workspace_layout_defaults.*` | deterministic Scene 默认布局 |
| `editor_product_surface.cpp` | Primary/floating host materialization、Chrome 与 platform 动作；Workspace intents 交给 Session::Apply |

每项状态只有一个 owner。不得为错误中间模型保留 wrapper、别名、兼容转换或重复 Geometry truth。

## 12. 完成门槛

自动验证至少覆盖：

- Tool Station 永远最左、Side 不越界；
- Local 24、Outer 32、Bottom 四状态 32、全部 hit 40；
- 固定中心、disabled 不消失不重排；
- 单 Pane / Group 的 Local、Outer、Pane Target；
- 整组直接左右 Dock 与逐个 Dock 后合并得到相同 remembered width 和最终列宽；
- Local/Outer 左右同宽，左右共用同一容量算法，窄空间自动借用柔性宽度且不回退 50/50；
- remembered width 暂时放不下时使用 minimum 与首选值之间的最大可行宽度，记忆值不被写小；
- 只有完整 Workspace 的活动 minimum 确实放不下时，左右 Target 才对称 disabled；
- 四 coverage × Outer Left、四 coverage × Outer Right；
- Bottom root 缺席/存在、展开/收起与两种操作顺序；
- Local 与 Side 内 Split/Merge 的容器身份稳定；
- Tab/Group Center 合并双向都能高亮并提交同一 Prepared Candidate；
- Main、Left Side、Right Side 内的左右 Pane Split 使用同一容量准入规则；
- Preview、coverage selected state 与 Commit 一致；
- Primary→floating、floating→Primary、floating→floating 的 Tab/Group transfer；
- 浮窗 X、源 root 归一化、placement 更新与 runtime id 重建；
- compact Chrome、初始 SizeContract、minimum/work-area 约束、首帧呈现后显示和安全 retirement；
- schema v5 exact round-trip、v4 回默认、损坏输入与原子保存。

正式 Editor 还必须在 100%、125%、150% UI Scale 下完成产品合同的 Primary Dock 与 Floating Tool
Window 人工 Gate。自动测试不能替代最终交互、Chrome、任务栏/owner、多显示器、DPI 和 placement 恢复
验收。
