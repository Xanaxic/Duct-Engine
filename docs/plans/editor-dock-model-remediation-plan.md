# Editor Dock 模型重整计划

> 状态：设计待批准。实施前需按本文 §7 更新 `docs/architecture/04-editor/dgui.md` 与
> `editor-workspace-runtime.md` 的合同段落。

## 1. 为什么是重整而不是继续修

当前 dock 的崩溃与报错已经历多轮补丁（extent clamp、maximum 约束、split 压缩、
`Transitioning` 状态、binding hint 回退），但故障没有收敛。根因不是某个公式算错，而是**三个
性质不同的问题被当成同一个问题修**：用几何修复手段去解交互准入缺失，用准入直觉去期待几何
崩溃消失。任何一侧单独加固都不可能闭合。

本计划把这三个问题拆开，各自给出唯一 owner，并删掉为了掩盖它们而堆积的重叠语义。

## 2. 三个被混为一谈的问题

### P1 — 停靠准入缺失（交互设计问题）

Dear ImGui docking 没有准入控制。DGUI 的角色是**观测** native tree 再重建 semantic 快照
（`ExtractTopology`），所以任何 pane 能落进任何 leaf。结果：Toolbox 可以变成 Hierarchy 的一个
tab，Console 可以停到 Documents 中央。组合空间是「任意 pane × 任意 leaf × 4 个方位 + tab
合并」，不可枚举，因此也不可测试。

这不是 bug，是当前架构的**允许行为**。补丁修不掉允许行为。

### P2 — 布局硬失败（工程契约问题）

`dgui_dock_constraints.h:54` 明文承诺压缩语义：两侧 minimum 之和大于可用 extent 时，两侧按
`available / S` 等比压缩。也就是说 **pane 合法地会拿到低于自己 minimum 的 extent**。

而 widget 层把「低于下限」当成 `ErrorCode::InvalidData`。全仓共 17 处此类硬失败，其中
`duct_pane_surface.cpp:59,68` 是所有 pane 的公用外壳。一个 `Err` 会一路冒泡到整帧 UI abort。

两个合同直接对撞：一边承诺"可以给你更小"，一边规定"更小就是非法数据"。这是崩溃的**唯一**
根因，与 P1 无关——即使准入做到完美，用户仍能把合法停靠的 pane 拖到只剩 30px。

### P3 — 尺寸语义重叠（工程设计问题）

同一个「多大」的问题目前有五处 owner：pane 静态 constraints、semantic node 任意轴 override、
leaf 聚合、split 求解、`ApplyEquivalentAncestorOverrides` 正交祖先继承。其中 maximum 还要处理
「交集为空时收敛到 minimum」这种病态情况（`CombineLimits`）。语义多但没有一处是权威。

另有一处**单位不一致**：catalog 的 `minimumExtent` 被 surface 当作 content 尺寸使用，却被
`BeginPane` 原样交给 `SetNextWindowSizeConstraints`（native window 外框尺寸）。tab 条与 padding
没有计入，所以 native 侧的下限与 surface 侧的下限差一个 chrome inset。`CapturePaneResult` 的
`Ready` 判定拿 `window->Size`（外框）比 catalog minimum（内容），同一个数被当成两种空间。

## 3. 工业界对照

| 系统 | 细工具条是什么 | 面板准入 | 空间不足 |
|---|---|---|---|
| Qt | `QToolBar`，独立类，独立 `Qt::ToolBarArea` | `QDockWidget::setAllowedAreas()` per-widget | 裁剪 |
| Unreal | 不是 tab，`ETabRole` 无此角色 | host/guest 角色：Major/Nomad 为宿主，Panel/Document 为客 | Slate 裁到可用几何 |
| Blender | Area 的一个 **Region**，Region 不是 Area | Area 只能 split/join，编辑器类型不混 | 裁剪 + 滚动 |
| Unity | Scene View 的 **Overlay**，限宿主窗口边/角/浮动 | 面板可自由停靠（例外） | **collapse** 折叠成箭头 |

两条结论：

1. **细工具条在任何成熟系统里都不是 dock panel**。它是 host chrome（Qt/Unreal）或宿主编辑器的
   region/overlay（Blender/Unity）。Qt 最说明问题：toolbar 和 dock widget 都能拖能浮动，但是
   **两套平行的 area 枚举，不通婚**。这是刻意的类型隔离，因为两者布局下限性质不同——工具条一轴
   固定另一轴任意，面板两轴皆可伸缩。
2. **没有任何系统把「给的地方太小」当成错误**。全部是裁剪/滚动/省略。Unity 把它写进产品行为：
   非工具条 overlay 停靠到边缘时 collapse，用下拉箭头展开。17 处硬失败在工业界是不存在的物种。

## 4. 目标模型

### D1 — 三层区域模型：Toolbox 移出 dock host

编辑器窗口内的区域分三类，各有独立 owner，互不停靠：

| 层 | 成员 | owner | 用户可否重排 |
|---|---|---|---|
| Chrome | titlebar / global toolbar / context toolbar / status bar | 产品布局 | 否 |
| **Rail** | **Toolbox** | **产品布局** | **否（可折叠 context deck）** |
| Dock | Viewport / Hierarchy / Inspector / Asset / Console / Log | `DguiDockRuntime` | 是，受 D2 约束 |

Toolbox 从 dock 树移出，成为 dock host 左侧的产品固定区（对应 Qt `QToolBar` / Blender region）。
`BuildProductLayout` 把 `dockHost` 的 `min.x` 右移一个 rail 宽度。

**这解掉一整类问题。** 当前树形是：

```text
Root ─ H(WorkArea ─ V(Main ─ H(Toolbox, Documents), Bottom), RightStack)
```

`Bottom`（Asset/Console/Log）是 `Main` 的兄弟，而 `Toolbox` 在 `Main` 内。所以 work tray 一展开
→ `Bottom` 变高 → `Main` 变矮 → **Toolbox 变矮** → rail 装不下 → 整帧崩。截图那个
`DuctToolRail items do not fit` 就是这条链。

Toolbox 移出后：

```text
Root ─ H(WorkArea ─ V(Documents, Bottom), RightStack)
```

Toolbox 高度只取决于 dock host 高度，work tray 开合、Asset 拖拽都碰不到它。「Asset 在 Toolbox
下面还是右边」这个歧义随之消失——rail 全高，不存在"下面"这个位置。

### D2 — Dock Zone 准入

剩余 pane 归三个 zone，每个 pane 在 catalog 里声明其一。跨 zone 拖拽在拖动过程中就没有落点。

| Zone | 成员（Scene） | 语义 |
|---|---|---|
| `Document` | SceneViewport | 中央文档区，持久，不可空 |
| `Panel` | Hierarchy, Inspector | 侧栏检视面板 |
| `Utility` | AssetBrowser, Console, OutputLog | 底部工具托盘 |

实现用 ImGui 公开 API `ImGuiWindowClass::ClassId`（`imgui.h:2807`，注释原文 "Windows of
different classes cannot be docked with each others"），每 zone 一个 class id，并显式
`DockingAllowUnclassed = false`。**不碰 `imgui_internal.h` 状态机，不拦 drag payload，不猜
splitter ID**——符合 dgui.md 现有的 native 边界约定。

Zone 由 leaf 继承：新 leaf 的 zone 等于其来源 pane 的 zone，因此规则在用户操作下封闭。

### D3 — 布局是全函数：按「谁拥有这个尺寸」分类

判据是**这个尺寸由谁决定**，不是「看起来是不是太小」：

**Dock 拥有的尺寸（用户可拖到任意小）→ 必须降级，不得返回 Err。**

| 位置 | 现报错 | 降级行为 |
|---|---|---|
| `duct_pane_surface.cpp:59,68` | inset / 内阴影装不下 | inset 按可用空间等比收缩至 0，content rect 退化为空 rect |
| `duct_tool_rail.cpp:194` | items 重叠 | 见下三档 |
| `editor_scene_viewport_pane_surface.cpp:27` | quad 布局太小 | 单 cell 模式；再小则空 rect |
| `duct_dock_empty_state.cpp:117` | 中央空态太小 | 逐级省略 detail → title → icon |
| `editor_workspace_empty_surface.cpp:129` | 恢复按钮装不下 | 按钮改图标；再小则只留消息 |
| `editor_profiler_workspace_surface.cpp:1150,1180,1297` | 三处内容太小 | 裁剪 + 滚动 |
| `editor_animation_workspace_surface.cpp:1478,1489` | track/timeline 装不下 | 裁剪 + 滚动 |

`DuctToolRail` 的三档 fit（对应 Unity overlay collapse）：

```text
Full       全部 item + 辅助按钮
Reduced    省略辅助按钮，保住工具 item
Clipped    裁剪 + 可滚动
装不下     pane 停在 Transitioning，只画 chrome 不画内容
```

#### D3.1 — 降级不等于允许溢出

「降级」必须给出确定形态，否则只是把崩溃换成视觉破坏。**溢出内容一律不得画出所属 rect**，
这是硬约束，不是实现者的自由选择。对照 Qt `QFontMetrics::elidedText` + `Qt::TextElideMode`
与 Blender 的 region 裁剪 + 滚动。

| 内容类型 | 空间不足时 | 禁止 |
|---|---|---|
| 单行标签、属性名、tab 标题 | 省略号截断（默认尾部；路径类用中部） | 画出 rect 外、缩小字号 |
| 数值输入框、属性值 | 保留输入框，内部文字省略号 | 隐藏输入框（会失去编辑能力） |
| 列表、树、日志 | 裁剪 + 垂直滚动 | 压缩行高 |
| 工具 item 之类的等距序列 | 见 `DuctToolRail` 三档 | 重叠 |
| 图标 + 文字组合 | 先丢文字保图标，再丢图标 | 两者都缩 |

**当前缺口**：`DguiCanvas` 有 `MeasureText`（`dgui_canvas.h:108`）与 `BeginClipScope`
（`dgui_canvas.h:59`），但**没有 elide 设施**。B1 必须先在 `dgui_canvas` 或
`editor_widgets` 增加一个 elide primitive（返回截断后的 `string_view` + 是否被截断），
否则各 surface 会各自手写截断逻辑，重新长出第二套语义。

字号**不随空间缩放**——`dgui.md` 已规定 `UiFontBinding::sizePx` 是唯一实际逻辑字号，surface
不得以另一字号重采样同一 font handle。缩字号会直接违反该条款。

**产品拥有的尺寸（受平台最低窗口尺寸保护）→ 保留 Err，那是真 bug。**

| 位置 | 为何保留 |
|---|---|
| `duct_workspace_tab_strip.cpp:83,156` | 高度是产品 metrics 常量；宽度受 `SDL_SetWindowMinimumSize`（`window_sdl3.cpp:1194`）保护 |
| `duct_secondary_window_chrome.cpp:95` | 窗口 chrome 尺寸产品自定 |
| `duct_structured_modal.cpp:123` | modal 尺寸产品自定 |
| `editor_chrome_controller.cpp:506` | titlebar 尺寸产品自定 |
| `BuildProductLayout`（`editor_product_surface.cpp:271`） | 平台已强制最低窗口尺寸，触发即 bug |

几何非有限、rect 反转、缺字体纹理**在两类里都保留 Err**——那是程序错误，不是空间不足。

### D4 — 尺寸语义收敛到三层

| 层 | 唯一 owner | 回答 |
|---|---|---|
| Pane 内容下限 | catalog `minimumExtent` | 这个 pane 内容至少要多大 |
| Zone 策略 | zone 定义 | 这类区域的固定/受限维度 |
| Split 分配 | `ResolveDguiDockSplitExtents` | 实际怎么分 |

并统一单位：catalog minimum 是 **content** 空间；DGUI 在 native 边界加 chrome inset 后才交给
`SetNextWindowSizeConstraints`；`Ready` 判定改为在 content 空间比较。

## 5. 删除清单

D1/D4 使以下机制失去存在理由。**这些是净删除，不是搬家。**

### 随 Toolbox 移出 dock 而删除

| 目标 | 位置 | 说明 |
|---|---|---|
| Toolbox node 宽度 override | `editor_workspace_constraints.cpp:121-145` | 25 行。Toolbox 不再是 dock node |
| `scene_preset_nodes::Toolbox` / `Main` | `editor_pane_catalog.h:104-105` | 两个 semantic node 消失 |
| Toolbox preset 分支 | `editor_workspace_presets.cpp:263-288` | 26 行，含两处宽度预检 |
| `iconOnlyWhenDocked` 整条通路 | `dgui_dock_pane.h:35`、`dgui_dock_runtime.cpp:161-173,199-217,251` | `RequestNativeDockTabFillWidth`、`fillDockNodeTab`、tab 名 padding 计算、icon 居中分支 |
| `toolboxContextDeckExpanded` 影响 dock 几何 | `editor_pane_runtime.h:48` + constraints 消费点 | 折叠状态退化为纯 Toolbox 内部 UI 状态 |
| 其余 workspace 的 Toolbox 节点 | `materials/animation/profiler_preset_nodes::Toolbox` | 同构处理 |

### 随尺寸语义收敛而删除

| 目标 | 位置 | 说明 |
|---|---|---|
| 任意轴 node override | `DguiDockNodeSizeConstraints`（`dgui_dock_topology.h:68-71`） | 被 zone 策略取代。当前两个消费者（Toolbox 宽、Work Tray 高）分别由 D1 和 zone 策略接管 |
| 正交祖先继承 | `ApplyEquivalentAncestorOverrides`（`dgui_dock_constraints.cpp:143-160`） | 18 行。override 消失后无继承对象 |
| `ValidateDguiDockNodeSizeConstraints` | `dgui_dock_constraints.cpp:176-187` | 校验对象消失 |
| maximum 空交集**运行时**收敛 | `CombineLimits`（`dgui_dock_constraints.cpp:74-79`） | 改为静态不可达，见下 §5.1。删的是运行时兜底分支，**不是 `maximumExtent` 本身** |
| 单位换算重复 | `ResolveNativePaneSizeConstraints` + `CapturePaneResult` 的 epsilon 补偿（`dgui_dock_runtime.cpp:620-633`） | 统一到 content 空间后 `kGeometryEpsilon` 及其注释里那段解释都不再需要 |

### 5.1 — `maximumExtent` 保留，病态分支改为静态不可达

`maximumExtent` 表达真实视觉意图（「侧栏不该长成主区」），**保留**。要删的只是
`CombineLimits` 里那段运行时兜底：当 tab 合并后 maximum 交集为空时，「minimum 优先、maximum
收敛到 minimum」。

那段兜底存在的前提是「任意 pane 可以 tab 合并」。D2 zone 准入之后，能共享一个 leaf 的 pane
集合 = 该 zone 的成员集合，是**编译期已知的有限集**。于是空交集可以在 catalog 构造时静态排除：

> **Zone 约束一致性规则**：同一 `(workspaceKind, zone)` 内所有 pane definition，其
> `[minimum, maximum]` 区间在每个轴上必须有非空交集。`EditorPaneCatalog::Create` 校验此规则，
> 违反返回 `InvalidData`。

代入当前 catalog 验证该规则今天即成立：

| Zone | 成员 | 宽度区间交集 | 高度区间交集 |
|---|---|---|---|
| `Document` | SceneViewport | `[480, ∞)` | `[270, ∞)` |
| `Panel` | Hierarchy, Inspector | `[334, 520]` | `[240, ∞)` |
| `Utility` | AssetBrowser, Console, OutputLog | `[420, ∞)` | `[260, ∞)` |

三个 zone 全部非空，**所以这条规则不是重构，是把现状锁住**——它不改任何当前行为，只保证以后
往 catalog 加 pane 时不会悄悄造出病态组合。规则成立后，运行时那段收敛分支不可达，删掉是净化
而非降级。

**该规则不约束 zone 策略 override。** 折叠态 Work Tray 需要 `minimum == maximum == 折叠高度`，
这是 zone 策略在 zone 根节点上的**替换**（不是 pane 约束的合成），精确相等是它的正确形态，
不受本规则限制。两者是不同机制：pane 约束参与合成，zone 策略直接替换合成结果。

### 保留但需要复核

`ResolveDguiDockSplitExtents` 的压缩语义**保留**——它是正确的，且是 D3 的前提。但其
`minimumsCompressed` 分支在 `ResolveNativeDockSplitBounds`（`dgui_dock_runtime.cpp:334-345`）里
那段 `HasCentralNodeChild` 启发式要删：那是在 maximum 语义下才需要的病态兜底。

## 6. 批次

| 批 | 内容 | 门 |
|---|---|---|
| **B1a** | elide primitive（D3.1 缺口） | 单测：截断点、是否截断标志、CJK 边界 |
| **B1b** | D3 降级渲染，dock-owned 9 处 | 现有 dock 测试全绿 + 新增极小 extent 单测；**溢出不越界**断言 |
| **B2** | D1 Toolbox 移出 dock host + 删除清单第一段 | Scene workspace 手动门：拖 work tray 到极限、拖 Asset、切 workspace 均不报错 |
| **B3a** | zone 声明（catalog 元数据）+ §5.1 一致性规则 | 纯静态：catalog 校验单测。**行为零变化** |
| **B3b** | D4 尺寸语义收敛 + 删除清单第二段 | 固定种子 property 门（4,096 次 resize，见 dgui.md 现有条款） |
| **B4** | D2 zone 准入执行（`ClassId` + `DockingAllowUnclassed=false`） | native docking 回归门：尝试跨 zone 拖拽必须无落点 |

顺序依赖（B3a 单独成批的原因）：删除 `CombineLimits` 病态分支（B3b）依赖 §5.1 规则成立，而该
规则依赖 zone 作为 catalog 元数据存在。但 zone 的**执行**（B4）不是前提——声明是惰性元数据，
执行才是行为变更。把两者拆开，B3b 可以在 B4 之前安全落地。

B1a/B1b 先行的理由：它们单独就能消灭崩溃族，且不依赖后续结构改动。B4 最后，因为它改变用户可达
的拓扑空间，需要前面几批的几何契约已经稳定。

每批结束后 Scene workspace 必须可正常启动并交互——不接受"中间批次暂时不可用"。

## 7. 需同步更新的架构文档

- `docs/architecture/04-editor/dgui.md` — Typed Dock Runtime 合同段：加 zone 准入与 content-space
  单位约定；删 node override 相关条款；`Transitioning` 判据改为 content 空间。
- `docs/architecture/04-editor/editor-workspace-runtime.md` — Toolbox 不再是 pane；preset 树形更新。
- `docs/architecture/04-editor/editor-widgets.md` — 加"布局是全函数"约定、三档 fit 语义、
  D3.1 溢出处置表与新增的 elide primitive 合同。

front-matter 若涉及 `standards` 声明变更，按 AGENTS.md §Architecture Doc Changes 走
`archmap check` → `generate` → `check --generated` → `pytest tools/archmap/tests`。

## 8. 未决

- Rail 宽度在 context deck 展开时是否仍可被用户拖动？当前 `preferredExtent.width = 263`
  与 `minimumExtent.width = 40` 两档切换。移出 dock 后拖拽需要产品自己实现 splitter，或改为纯
  两档切换（Blender 的 T-panel 可拖，Unity overlay 不可拖）。**建议先做两档切换**，B2 不引入
  新 splitter。
- `Utility` zone 是否允许 pane 拖到中央成为 Document 的 tab？Unreal 允许 PanelTab 进 MajorTab，
  Qt 不允许跨 area。**建议先严格禁止**，B4 落地后按实际手感再放宽——放宽比收紧安全。
