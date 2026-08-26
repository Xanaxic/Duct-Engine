# Editor Workspace 产品逻辑合同

> 状态：**Approved for implementation**。
>
> 批准记录：用户于 2026-08-20 明确批准当前产品合同。实现必须按
> `docs/plans/editor-workspace-implementation-plan.md` 的稳定批次顺序推进；本批准不授权脱离该计划扩大
> 产品行为、架构范围或单批 scope。
>
> 架构裁决：产品行为由本文负责；实现所有权、状态模型和 Dock 事务以
> [`duct-editor-dock-architecture.svg`](../reference/editor-workspace/duct-editor-dock-architecture.svg) 为最高
> 裁决。实现必须由唯一 `EditorWorkspaceSession` 持有产品布局状态，其他层只承担各自的只读查询、
> 纯计算、绘制、平台资源或持久化职责。

## 目的

本文只定义 Editor Workspace 各区域对用户应该怎么工作。Dock、Pane、布局树、持久化和渲染层的
实现架构已经由最终架构图裁决，不在本文重复建立第二套模型。

当前已经讨论 **Tool Rail + Context Deck**、**Asset Browser / Console / Output**，以及
**Hierarchy / Inspector** 的 Tab、Split、Group Drag、浮动窗口、矩形铺排、受限尺寸表现、项目级
用户本地布局持久化和布局读取恢复规则。Pane 注册、Dock 状态模型和事务架构由最终架构图与
`docs/architecture/04-editor/editor-workspace-runtime.md` 统一负责。

当前实施范围为主窗口 Dock。本文中的浮动窗口行为统一属于后续 M4 产品合同，必须在主窗口的
Tab、Split、范围目标、Bottom Strip、隐藏/恢复和持久化人工 Gate 完成后单独实施。M4 负责 OS Window
生命周期、跨窗口输入、DPI、presentation target 和 GPU-safe retirement；在 M4 Gate 之前，正式 Editor
保持 `MultiViewportPolicy::Disabled`。

当前主窗口 Dock 收口期间，Tool Station 保持产品默认固定位置，不实现拖动、换边、重新停靠或浮动。
Context Deck 继续使用既有展开/收起产品状态，但本轮普通 Pane Dock 不改变 Tool Station placement。
§1.5 和 §1.6 保留为后续产品方向，不属于当前主窗口 Dock 人工验收范围。

## 1. Tool Rail 与 Context Deck

### 1.1 产品关系

- Tool Rail 用来选择当前工具。
- Context Deck 显示并操作当前工具的上下文参数。
- 两者是一个产品单元，不能各自移动、各自停靠或分开归属。
- 本文和 Workspace 内部状态合同统一使用 **Tool Station** 作为领域名称。最终用户可见标题可以
  独立裁定，但不得因此建立第二套状态类型或改变其产品所有权。

### 1.2 已确定的行为

1. 用户拖动和停靠的是整个 Tool Station，不是单独的 Tool Rail 或 Context Deck。
2. Tool Station 的停靠基准是主工作区（当前主要是 Viewport）的左右两侧，不是整个 Editor
   窗口的最外沿，也不是普通 Pane 的 Tab Dock 区。
3. 只允许停靠在主工作区左侧或右侧；顶部和底部不提供 Tool Station 停靠目标。
4. Tool Rail 和 Context Deck 始终使用竖向排版，不存在顶部/底部横向版本。
5. Context Deck 不使用 overlay。它保留当前这种占据真实布局空间的表现和开合方式。
6. Context Deck 始终位于 Tool Rail 与主工作区之间，向主工作区方向展开。
7. Tool Station 展开时，由主工作区让出空间；相邻的 Hierarchy、Inspector、底部 Pane 等
   不应因为 Tool Station 展开而整体搬家。

### 1.3 左右两侧的位置关系

以下只表达区域顺序，不代表最终像素尺寸：

```text
左侧停靠：相邻左侧区域 | Tool Rail | Context Deck | Viewport
右侧停靠：Viewport | Context Deck | Tool Rail | Hierarchy / Inspector / 相邻右侧区域
```

顶部属于 Workspace 导航和全局工具区，底部属于 Utility 区域；两处都不接收 Tool Station。

### 1.4 右侧停靠的明确规则

右侧是目前讨论最清楚的例子：

```text
Viewport | Context Deck | Tool Rail | Hierarchy / Inspector
```

- Tool Station 位于 Viewport 和右侧 Hierarchy/Inspector 区域之间，不放到它们的外侧。
- 打开 Context Deck 时，Hierarchy/Inspector 保持原位和原宽度。
- Context Deck 占用 Viewport 的空间，因此 Viewport 变窄。
- 关闭或收起 Context Deck 后，释放的空间归还 Viewport。

这条规则避免用户打开工具参数时，Inspector 和右侧整组区域反复横向跳动。

### 1.5 Tool Station 的唯一 Dock Drag 入口

- Tool Rail 顶部、全部工具按钮之前，提供一个固定的 Tool Station Drag Grip。
- Drag Grip 使用紧凑的点阵或短横抓手表达可拖动性，不扩展成完整 Pane Header 或标题栏。
- 只有 Drag Grip 可以开始 Tool Station 的 detach、移动和重新 Dock；Tool Rail 工具按钮、Context Deck
  标题、内容控件和空白区域都不能触发 Tool Station Dock Drag。
- 鼠标移动超过统一拖动阈值后才开始 Drag；点击 Grip 本身不切换工具，也不改变任何状态。
- 拖动中的 payload 始终是完整 Tool Station。Context Deck 当前是否展开、其中的 UI 状态和 Rail 当前
  工具选择都随整体保留。
- Dock Drag 只显示主工作区左侧和右侧两个有效目标。顶部、底部、普通 Pane Tab Group、底部恢复条
  和 Tool Station 外侧的相邻 Pane 都不显示目标。
- 左右目标的 Preview 显示放手后 Tool Rail 与当前 Context Deck 的完整实际矩形；放手结果必须与
  Preview 一致。

### 1.6 Tool Station 浮动窗口

- Tool Rail 和 Context Deck 不能拆成两个独立窗口。
- 两者可以作为完整的 Tool Station 一起成为浮动工具窗口。
- Tool Station 浮动窗口只有一个外层 Window Chrome、一个名称和一个窗口关闭按钮。
- 浮动状态仍保留 Tool Rail 顶部 Drag Grip，用它重新 Dock；外层 Window Chrome 只移动浮动窗口，
  不触发 Tool Station Dock。
- 工作名称使用 `Tools`；正式产品命名仍可单独调整。
- Tool Station 是一个产品单元，因此窗口内部不显示 Tab，不允许 Split，也不能与 Asset Browser、
  Console 或 Output 合并。
- Context Deck 继续占据真实布局空间，不因浮动而改成 overlay。
- 点击 Tool Station 浮动窗口外层 Window Chrome 的 `X` 时，隐藏整个 Tool Station 浮动窗口并保留
  Tool Rail、Context Deck、展开状态和最后一次有效浮动位置；不能自动返回任何停靠位置。

### 1.7 Tool Station 尺寸与 Tool Rail Overflow

- Tool Rail 宽度固定为 40 个逻辑像素，不参与用户缩放或被动压缩。
- Context Deck 展开时，理想、可用下限和紧急下限宽度分别为 280、220、180 个逻辑像素；对应完整
  Tool Station 宽度分别为 320、260、220 个逻辑像素。这三档宽度只适用于 Deck 展开状态。
- Context Deck 收起时，Docked Tool Station 只占 40 个逻辑像素的 Tool Rail，Deck 释放的全部空间
  归还 Viewport，不能保留 180 或 220 个逻辑像素的空白占位。
- 浮动 Tool Station 的 Context Deck 收起时，内容同样只剩 40 个逻辑像素的 Tool Rail；外层 Window
  Chrome 可以受平台最小窗口宽度约束，但多出的窗口区域不属于 Deck，也不能伪装成 Deck 占位。
- Tool Station 的理想高度为占满 Workspace，可用下限和紧急下限高度分别为 320、180 个逻辑像素。
- 用户主动调整时不能把 Context Deck 或 Tool Station 压到可用下限以下；只有显示器、DPI、系统工作区
  等外部环境变化约束主窗口或浮动窗口时，才允许进入紧急尺寸。
- Context Deck 不能因为空间不足自动关闭或把 Tool Station 自动移走；内容高度不足时在 Deck 内容区
  使用纵向滚动。
- Tool Rail 高度不足时，Drag Grip 始终保留，工具按钮保持正常尺寸，不能缩小按钮或显示半个按钮。
- 工具按产品重要性和使用频率采用统一的稳定优先级；来源是内建还是插件不能直接决定保留或溢出。
  当前高度放不下的低频工具进入 Rail 底部的 `...` Overflow Menu。Tool Rail 本身不显示滚动条。
- Overflow Menu 显示完整工具图标、名称和当前选中状态。如果当前工具位于 Overflow Menu 中，
  Context Deck 继续正常显示该工具，`...` 同时显示激活标记。
- 紧急高度至少保留 Drag Grip、能够容纳的常用工具、Overflow 入口、Context Deck 标题和一部分可滚动
  内容；不能为了保留更多工具按钮挤掉 Grip 或 Deck 的全部内容。
- Editor 重新变高后，被收起的工具按原始稳定顺序重新出现在 Rail 中，不能根据最近使用顺序重排。

## 2. Asset Browser、Console 与 Output

### 2.1 默认关系

- Asset Browser、Console 和 Output 是三个独立 Pane。
- 默认情况下，三个 Pane 合并在主工作区底部的同一个 Tab Group 中。
- 该底部区域只横跨 Tool Station 与 Viewport 所在的主工作区，不延伸到右侧 Hierarchy/Inspector
  区域下方。
- 为了方便讨论，本文暂称这个默认 Tab Group 为 **Utility Group**；这不是正式命名。

默认位置关系为：

```text
+--------------+----------------------+-----------+
| Tool Station | Viewport             | Hierarchy |
|              |                      +-----------+
+--------------+----------------------+ Inspector |
| Asset Browser / Console / Output    |           |
+-------------------------------------+-----------+
```

### 2.2 Tab、Group Drag 与合并

- 拖动单个 Tab，只移动对应的 Pane。
- Pane Tab Drag 永远只表达 Pane 级操作：同组重排、跨组合并、局部或外层 Split、以及后续浮动；
  它不能改变整个 Bottom Strip 的横向覆盖范围。
- 拖动 Group，则整个 Tab Group 一起移动，保留内部 Tab 和顺序。
- Pane 或 Group 拖到另一个 Group 中间时，与目标合并成一个 Tab Group。
- 两个浮动窗口也可以通过中间合并目标变成同一个 Tab 窗口；合并完成后只保留一个外层窗口。
- 被拆出的 Pane 可以重新拖回默认底部 Utility Group，不需要 Reset Layout。
- 每个 Pane 和 Group 都应提供“移回默认位置”的直接操作；Reset Layout 只用于恢复整个 Workspace。

### 2.3 Split 规则

- 底部区域、其他停靠位置和浮动窗口内部都允许 Split，不存在“底部只能放 Tab”的限制。
- 一次 Split 只有左右或上下两个轴；左、右、上、下只决定新区域落在哪一侧。
- Split 可以递归继续，因此三个 Pane 可以组成任意矩形嵌套组合。
- 每个 Split 区域内部仍然可以容纳单个 Pane 或一个 Tab Group。
- Group 被 Split 时作为整体移动；拖动单个 Tab 进行 Split 时，只拆出该 Pane。

从同一个 Tab Group 连续拆出 Pane，并在同一个横向或纵向连续排列中插入时，采用以下直接操作规则：

- 第一次拆出后形成两个同轴区域，Preview 和提交结果使用二等分；
- 再插入第三个区域时，Preview 必须同时显示三个区域的最终顺序与三等分结果；
- 插入位置由用户命中的左、中、右或上、中、下槽位决定，不能只在末尾继续套一层 Split；
- 该均分规则只作用于被编辑的同轴连续排列。用户在某个叶子内部创建 T 形布局时，只切分该叶子，
  不重排外层其他区域；
- 产品持久状态仍是 `BinarySplit` 树。实现可以在事务内投影同轴连续排列并重建等价二叉 Candidate，
  不能增加第二个 N 叉布局 owner。

必须支持的三 Pane 组合包括但不限于：

```text
三个并排：
+-------+---------+--------+
| Asset | Console | Output |
+-------+---------+--------+

左边一个，右边上下两个：
+-------+---------+
| Asset | Console |
|       +---------+
|       | Output  |
+-------+---------+

右边一个，左边上下两个：
+---------+--------+
| Asset   | Output |
+---------+        |
| Console |        |
+---------+--------+

左边一个，右边两个合并为 Tab：
+-------+------------------+
| Asset | Console / Output |
+-------+------------------+
```

这些不是四种固定模板。它们只是同一套“Tab Group + 递归 Split”规则产生的例子。

### 2.4 停靠目标按范围决定

Asset Browser、Console 和 Output 不使用“必须插在两个固定区域之间”的位置规则。其他区域一旦移动，
这种绝对位置规则就会失效。停靠结果只由用户当前选择的**目标范围**决定。

左侧和右侧继续使用三个范围：

1. **当前叶子**：只 Split 鼠标所指的 Pane、Tab Group 或 Viewport 矩形。
2. **当前主工作区**：Split 当前叶子所属的完整主工作区，例如 Tool Station + Viewport。
3. **整个 Workspace**：在 Workspace 最外侧建立跨越完整宽度或高度的区域。

底部是明确的产品例外。由于 Tool Station、Viewport 和右侧 Panel 可以分别延伸到 Workspace 底边，
一次拖动必须能够直接选择以下四个连续横向范围：

```text
Viewport                         -> [V]
Tool Station + Viewport          -> [L + V]
Viewport + right-side Panels     -> [V + R]
entire Workspace                 -> [L + V + R]
```

这四个结果由 Bottom Strip 自己的专用 Drag Grip 在同一次 Drag 中完成选择，不能要求用户先改变内部
Pane 布局、再通过第二次拖动修正范围。Grip 操作的是唯一 Bottom Strip 整体；无论底栏内部当前是单
Pane、Tab Group 还是递归 Split，都只改变底栏横向范围，不改变内部 Tab 顺序、active Pane 或 Split
结构。Pane Tab、Tab Group Drag 和内部 Split 入口均不能代替该 Grip。

pointer 按下 Grip 后立即建立独立 Span Gesture 并显示 active 反馈；原地持续按住 `250 ms`，或在此之前
移动超过 `6` logical px，才显示一组四个离散范围 Target。固定顺序为 `[V]`、`[L + V]`、`[V + R]`、
`[L + V + R]`。它们不是上、下、左、右方向，也不是四套硬编码布局模板；每个 Target 都绑定同一个
Accepted clone 经 Policy、Geometry 完整验证得到的 Candidate。命中前只显示目标，不显示最终 Preview；
命中后 Preview 必须让用户在放手前看清整个 Bottom Strip 的最终覆盖范围。当前范围仍作为可识别目标
显示，放手属于无变化操作；无法完整生成 Candidate 的其他选项直接缺席。

放到左侧或右侧时使用相同的范围规则。因此 Utility Pane 可以位于 Tool Station 外侧、Viewport 与
右侧区域之间，或者整个 Workspace 的最外侧；这些不是不同的硬编码布局模板。

普通 Pane 不允许停靠到 Viewport、主工作区或 Workspace 的顶部。Editor 顶部已经承载 Workspace
Tab、全局工具栏和上下文控制；再在 Viewport 上方加入普通 Pane，会形成第二条横向 Pane Tab 层级，
既挤压主视图，也让用户分不清 Workspace 导航和 Pane 导航。该规则只禁止**外层顶部停靠**，不禁止
已有 Pane 区域或浮动窗口内部进行上下 Split。

停靠交互必须遵守以下产品规则：

- 拖到兼容 Tab Group 的中间，表示合并成 Tab。
- 当前内建普通 Pane 分成两个稳定的产品类别：Asset Browser、Console、Output 属于 Utility；
  Hierarchy、Inspector 属于 Panel。
- 插件提供的完整独立 Pane 在进入 Workspace 前同样必须具有 Utility 或 Panel 产品类别；Dock、Tab、
  Split 和浮动交互只由该类别与 Pane 能力决定，不能因为来源是插件而降低优先级或增加额外限制。
  Panel 类插件 Pane 可以与 Hierarchy、Inspector 合并为 Tab，Utility 类插件 Pane 可以与 Asset
  Browser、Console、Output 合并为 Tab。插件 Pane 是否属于产品默认布局仍按 §2.9 单独判断。
- 插件只向 Inspector 增加组件或属性编辑内容时，属于 Inspector 内部扩展，不产生新的 Pane 或 Tab，
  也不参与 Dock 布局。
- 同类普通 Pane 拖到对方叶子的左、右、上、下边缘，表示在该叶子内部 Split；同类兼容 Pane 才显示
  中心 Tab 合并目标。
- Utility 与 Panel 跨类时，不显示对方叶子内部的中心或四向 Split 目标，不能形成
  `Hierarchy / Console / Inspector` 这类局部穿插结构。
- Utility 与 Panel 可以通过主工作区、Workspace 或完整 Dock Host 的外层 Split 成为相邻的独立区域；
  Preview 必须覆盖将被切分的完整外层范围，不能只覆盖对方的单个叶子。
- Viewport 只接受左、右、下三个边缘 Split 目标，不能与 Utility Pane 合并成 Tab，也不接受顶部
  Split。
- 主工作区和 Workspace 的普通 Pane 外层目标也只有左、右、下，不提供顶部目标。
- Tool Station 不能接收 Utility Pane，也不能被 Utility Pane 拆开；但用户可以选择包含
  Tool Station 的更外层组合，在该组合外侧建立 Utility 区域。
- Hierarchy 和 Inspector 使用 §3 的 Panel Pane 范围，不进入底部 Utility 区域，也不成为 Utility
  Tab Group 的兼容成员。

#### 停靠预览

- 用户放手前，预览必须覆盖停靠后真正占用的完整矩形。
- 只覆盖 Viewport 的预览表示局部 Split；横跨主工作区的预览表示组合 Split；横跨整个
  Workspace 的预览表示外层 Split。
- 同一方向存在多个范围时，界面必须通过当前显示的目标层和准确 Preview 让用户明确知道所选范围。
- 放手后的实际结果必须与最后一帧预览一致；不能自动改投相邻范围。
- 当前范围无法容纳 Split 时，不显示或禁用该目标，放手后保持原布局。
- 用户通过当前叶子、主工作区边缘和 Workspace 最外边缘三个明确命中带选择范围；不能在放手后根据
  距离重新猜测或改投另一个范围。
- 具体拖动、目标和 Preview 表现统一遵守 §5。

这些规则允许大量最终排列，但规则本身不随排列数量增长：

> Utility Pane 放到哪个范围的边缘，就 Split 哪个范围。

### 2.5 防止无意义递归

递归 Split 只用于表达真实并列区域，不能因为反复拖动积累空层、单子节点或无限套娃。

#### 实例与深度

- Asset Browser、Console 和 Output 当前各只有一个 Pane 实例；拖动只移动实例，不能复制实例。
- 三个 Utility Pane 全部拆开时，单个布局中的最大有效 Split 深度为两层。
- 五个核心 Pane 全部进入同一布局时，最大有效 Split 深度为四层。
- 单个主窗口或浮动窗口另外设置八层硬上限，作为未来增加 Pane 后的安全保险；达到上限后
  不再显示会继续加深的 Split 目标。

#### 每次布局变化后的整理

- Pane 被拖走后，原位置不能留下空 Pane、空 Tab Group 或空 Split 分支。
- Split 只剩一个非空子区域时，删除该 Split，由剩余区域直接接替父区域。
- 连续同方向的 Split 应整理为同一层排列，不能保留没有产品意义的同轴嵌套。
- 移动现有 Pane 不能增加整个布局中的 Pane 叶子总数。
- 禁止把 Pane、Tab Group、Split 组合或浮动窗口放进自己，或放进自己的任意子区域。

例如，反复拖动后不能保留：

```text
Split
└─ Split
   └─ Split
      └─ Asset Browser
```

整理后的有效结果必须是：

```text
Asset Browser
```

#### 空间门槛与失败表现

- 每个 Pane、Tab Group、Split 子树和 Viewport 都有三档尺寸：理想尺寸、可用下限和紧急下限。
- 理想尺寸用于计算新 Split 的首选比例；新 Split 不要求机械使用 `50/50`。
- 新 Split 必须让两侧都达到各自可用下限，并计入 Split Separator；否则不提供该 Split 目标。
- 首选比例不能满足下限、但目标范围仍放得下时，调整为最接近首选值的合法比例，并在 Preview 中
  直接显示最终真实矩形。
- 用户拖动 Splitter 时，到达任一侧的可用下限后停止，不能继续把 Pane 压成不可操作的细缝。
- 浮动窗口的最小可调整尺寸由当前内部布局的可用下限决定，用户主动缩放时不能把浮动窗口继续缩小。
- 整个 Editor 主窗口被动缩小时，不自动隐藏 Pane、不自动合并 Tab、不改变 Split 结构；只有这时
  允许 Pane 从可用下限压缩到紧急下限，内容通过紧凑布局、裁剪、缩略或滚动保持可恢复。
- 主窗口缩小时，每个 Split 先保持用户最后确定的比例，让两个子树按比例共同缩小。
- 某个子树沿当前 Split 轴到达自己的紧急下限后立即锁住；后续尺寸缺口由另一子树承担。嵌套
  Split 从叶子到根部递归使用同一规则。
- Tool Rail 等明确的固定 Workspace Shell 尺寸不参与比例缩放；普通 Pane、Tab Group 和 Viewport
  不按名称设置“谁先缩、谁后缩”的特殊优先级，它们只通过各自的尺寸合同获得保护。
- 主窗口重新放大时，Split 按用户最后确定的比例恢复分配；缩小时因紧急下限产生的临时偏差不能
  覆盖用户比例或保存成新的手动布局。
- 正常情况下，当前布局连紧急下限都无法容纳时，主窗口不能继续缩小；不能用布局突变代替窗口尺寸
  约束。当前显示器可用工作区本身小于布局紧急下限时，使用 §7.2 的极端环境兜底。
- Tab 合并不增加 Split 深度。
- 如果放手前条件发生变化，导致预览结果不再合法，本次拖动取消并恢复原布局，不能提交一半。
- 深度、尺寸或自嵌套检查失败不能产生空白洞、错位 Pane 或未提交的残缺布局。

### 2.6 浮动窗口能力（M4）

- 单个 Pane 可以成为独立浮动窗口。
- 整个 Tab Group 可以成为一个浮动窗口。
- 浮动窗口内部继续支持 Tab 合并和递归 Split，能力不因离开主窗口而缩水。
- 多个独立浮动窗口可以重新合并为一个 Tab 窗口，也可以合并后再 Split。
- 一个浮动窗口始终只有一个外层 Window Chrome，不因内部有多个 Pane 或 Split 而产生多个
  系统标题栏、最小化按钮、最大化按钮或窗口边框。

### 2.7 Docked 与浮动窗口设计语言

#### 主窗口中的 Docked Pane

- 主窗口中的每个 Docked Pane 叶子顶部始终显示 Pane Tab。叶子只有一个 Pane 时显示一个单 Tab；
  单 Tab 同时承担 Pane 名称、点击激活和拖动该 Pane 的入口，不再叠加另一条 Pane Header。
- 同一叶子有两个或更多 Pane 时，顶部使用同一套 Tab Strip 展示全部 Pane，并提供 Tab 切换、单 Tab
  拖动和 Group Drag；从单 Pane 变为多 Pane 时不能突然换成另一套标题语言。
- Docked Pane Tab 和 Tab Strip 都不显示 `X`。Split 布局中的每个 Docked 叶子独立遵守上述规则。

#### 单 Pane 浮动窗口

- 外层 Window Chrome 直接显示 Pane 名称，例如 `Asset Browser`、`Console` 或 `Output`。
- Chrome 提供唯一的窗口关闭按钮和平台规定的窗口操作。
- 窗口内部不再显示凸出的单个 Tab，也不重复显示一条 Pane 标题栏。
- 单 Pane 不伪装成“只有一个 Tab 的 Tab Group”；名称由外层 Chrome 承担。

#### 多 Pane Tab 浮动窗口

- 外层仍然只有一个 Window Chrome。
- Chrome 标题显示当前激活 Pane 的名称。
- 窗口内容区顶部显示 Tab Strip，用于展示和切换同一组内的多个 Pane。
- Tab Strip 只在同一个区域内存在两个或更多 Tab 时出现；减少到一个 Pane 后立即取消
  Tab Strip，由外层 Chrome 显示该 Pane 名称。

#### 多 Pane Split 浮动窗口

- 外层仍然只有一个 Window Chrome，内部 Split 不产生新的 Window Chrome。
- 每个 Split 叶子区域独立判断是否需要 Tab Strip：两个或更多 Pane 合并时显示，只有一个
  Pane 时不显示凸出 Tab。
- 为了让用户知道每个单 Pane Split 区域是什么，单 Pane 叶子使用扁平的 Pane Header 显示名称；
  Pane Header 不是 Window Chrome，不带最小化、最大化等系统窗口按钮。
- Split 叶子中的 Pane Header 不提供关闭入口；外层 Chrome 的 `X` 是整个浮动窗口唯一的关闭入口。

设计语言可以概括为：

```text
主窗口中的 Docked 单 Pane = 一个 Pane Tab，不叠加 Pane Header
主窗口中的 Docked 多 Pane = 一个 Tab Strip
一个浮动窗口 = 一个 Window Chrome
单 Pane 浮动窗口 = Chrome 显示名称，内容区不重复 Tab 或 Pane Header
多 Pane 浮动窗口 = 各叶子按 Pane 数量显示 Pane Header 或 Tab Strip
```

### 2.8 `X`、隐藏与重新显示

- 主窗口内的 Docked Pane Tab、Tab Strip 和 Tab Group 都不显示 `X`。
- 浮动窗口内部的 Pane Header 和 Tab 也不显示 `X`；`X` 只属于浮动窗口最外层的 Window Chrome。
- Docked Pane 通过 Window 菜单控制可见性。隐藏后该 Pane 不再占用布局空间，当前可见树立即折叠
  空 Tab、空 Split 和空分支；系统只在独立恢复信息中保留它最后一次有效的 Dock 位置关系，不能在
  可见布局里留下占位区域。
- 用户从 Window 菜单重新显示一个曾经 Docked 的 Pane 时，只打开该 Pane，不连带打开同一旧 Group
  或旧 Split 中的其他隐藏 Pane，并保留该 Pane 自己的 UI 状态。
- 如果原 Tab Group、Split 侧位和相邻锚点仍然存在且仍接受该 Pane，则恢复原 Tab 顺序或原 Split
  关系。原精确位置失效时，沿保存的位置关系逐级寻找最近仍然有效的布局锚点，并在该锚点范围
  内恢复；不能为了复原旧关系而移动、拆分或覆盖用户隐藏后已经形成的新布局。
- 原位置链中不存在任何仍然有效的布局锚点时，该 Pane 回到自己的产品默认位置。重新显示曾经
  Docked 的 Pane 不能自动创建 Floating Window；浮动恢复只适用于下文明确记录为浮动的 Pane。
- 单 Pane 浮动窗口点击 `X` 后，隐藏该 Pane 及其浮动窗口，保留 Pane UI 状态和最后一次有效浮动位置。
- 多 Pane 浮动窗口点击 `X` 后，隐藏整个浮动窗口和其中全部 Pane，保留内部 Tab/Split 结构、Tab
  顺序、当前激活 Tab、Pane UI 状态和最后一次有效浮动位置。
- 点击 `X` 不得把任何 Pane、Tab Group 或 Tool Station 自动送回主窗口，也不得改变主窗口已有布局。
- 多 Pane 浮动窗口被隐藏后，用户重新显示某一个 Pane 时，只恢复该 Pane，不能把同一浮动窗口中的
  其他隐藏 Pane 一起打开。
- 系统保留关闭前的 Tab/Split 布局骨架。隐藏 Pane 不占空间、不留下空 Tab、空 Split 或占位区域；
  当前可见布局是原骨架只保留已重新显示 Pane 后的规范化结果。
- 第一个重新显示的 Pane 独占关闭前的浮动窗口矩形。之后每重新显示一个 Pane，就按原骨架恢复它与
  当前已显示 Pane 的 Tab/Split 关系、Tab 顺序和 Split 比例。
- 恢复顺序不能改变最终结果。例如原布局为左侧 Asset、右侧 Console/Output 上下 Split，无论三个
  Pane 以什么顺序重新显示，全部显示后都恢复为同一布局；只显示其中两个时，空分支必须自动折叠。
- 如果用户重新显示某个 Pane 后又主动拖动、Dock、合并或 Split，该操作立即成为新的布局事实。后续
  恢复其他 Pane 时不能为了复原旧骨架而移动这个 Pane；只能使用仍然有效的旧关系，找不到有效关系时
  将新恢复的 Pane 作为独立浮动窗口显示。
- 用户重新显示某个 Pane 后主动移动或缩放浮动窗口，也视为新的布局事实。后续 Pane 的旧关系在当前
  窗口内放不下时，不能偷偷放大、移动或改造该窗口；新恢复的 Pane 改为独立浮动。
- 如果用户没有修改恢复中的浮动窗口，但显示器、可用工作区、DPI 或 Pane 最低尺寸发生变化，系统可以
  为适配新环境调整窗口：先限制到当前屏幕工作区，再尝试维持原 Tab/Split 结构和全部可用下限。
- 新环境只能容纳紧急下限时，保留原结构并让相关 Pane 进入紧急尺寸表现；连紧急下限也无法容纳时，
  新恢复的 Pane 改为独立浮动，不能破坏已经显示的窗口。
- 向现有 Tab Group 恢复 Pane 时同样重新计算 Group 下限。新 Pane 提高 Group 下限后，只有在用户未
  修改窗口且当前屏幕放得下时才允许最小幅度扩大窗口；否则该 Pane 独立浮动。
- 环境适配、紧急尺寸或独立浮动都不能借机自动 Dock，也不能重新打开用户没有选择的其他 Pane。
- “移回默认位置”和“Reset Layout”是用户明确触发的独立操作，不能复用 `X` 的语义。

### 2.9 Reset Layout

- Reset Layout 只重置当前项目、当前 Scene Workspace 的排版，不重置整个 Editor，也不影响其他未来
  Workspace 的独立布局。
- 重置范围包括 Pane 的 Dock/Tab/Split 拓扑、Tab 顺序、激活项、Split 比例、Bottom Strip 的默认
  `[L + V]` 横向范围、收起状态与记忆高度，以及当前 Workspace 关联的 Floating Window 布局。
- 重置后，产品默认 Pane 按本文规定的默认布局和默认可见性重新出现；当前 Workspace 的 Floating
  Window 被解除，默认 Pane 回到默认 Dock 位置。不属于产品默认布局的 Pane（包括插件 Pane）不强行
  塞入默认布局，重置后保持隐藏，但其 Pane 自身状态和插件数据必须保留。
- Reset Layout 不得改变当前项目、当前场景、未保存修改、当前 Entity/Asset 选择、Asset Browser
  当前目录、Pane 搜索与筛选条件、Console/Output 内容、Pane 内部 UI 状态或插件数据。它只重摆窗口，
  不重置窗口中的工作内容。
- 执行前显示一次简短确认：`Reset the current workspace layout?`，只提供 `Reset` 和 `Cancel`。
  `Cancel` 不产生任何布局变化。
- Reset 必须一次性生成完整默认布局。任何恢复步骤失败时保留重置前的最后有效布局并写入内部诊断
  日志，不能留下半重置状态、关闭项目、丢失工作内容或导致 Editor 退出。

## 3. Hierarchy 与 Inspector

### 3.1 产品关系与默认位置

- Hierarchy 和 Inspector 是两个独立 Pane，不是类似 Tool Rail + Context Deck 的绑定产品单元。
- 默认情况下，两者在 Viewport 右侧上下 Split：Hierarchy 在上，Inspector 在下。
- 两者的联系是数据关系，不是布局关系：Hierarchy 改变当前选择，Inspector 显示当前选择。
- 移动、浮动、Split、合并为 Tab 或暂时被其他 Tab 遮住，都不能改变当前选择或两者的数据关系。

默认位置关系为：

```text
+-----------+
| Hierarchy |
+-----------+
| Inspector |
+-----------+
```

### 3.2 停靠、Tab 与 Split

- Hierarchy 和 Inspector 可以分别拖动、停靠、浮动、上下 Split 或左右 Split。
- 两者可以互相合并为 Tab，但不能与 Asset Browser、Console、Output 合并成同一个 Tab Group。
- Hierarchy 和 Inspector 的 Workspace 外层停靠方向只有左侧和右侧；不能停靠到顶部或底部，也不能
  进入底部 Utility 区域。
- 两者在已有左/右 Panel 区域或兼容浮动窗口内部仍可上下 Split 或左右 Split。
- Utility 区域可以在 Workspace 左侧或右侧与 Hierarchy/Inspector 区域相邻；这种关系是两个区域
  的外层 Split，不代表两类 Pane 可以混入同一个 Tab Group，也不允许 Utility Pane 局部 Split
  Hierarchy/Inspector 叶子，或让 Hierarchy/Inspector 局部 Split Utility 叶子。
- 两者不能与 Viewport 合并成 Tab，也不能进入或拆开 Tool Station。
- 每个 Pane 都可以单独“移回默认位置”；该操作恢复右侧默认位置，不要求 Reset Layout。

### 3.3 Group Drag 与浮动窗口

- 默认右侧上下 Split 的 Hierarchy + Inspector 不是 Tab Group，没有一个可把两者整体拖走的
  Group Drag 标题栏。
- 两者合并成同一个 Tab Group 后，可以通过 Group Drag 一起移动。
- 两者位于同一个浮动窗口时，拖动外层 Window Chrome 会移动整个窗口及其内部 Tab/Split 布局。
- 单独浮动时使用 §2.7 的单 Pane 窗口语言；合并或 Split 后使用同一节的多 Pane 规则。
- Hierarchy 和 Inspector 当前各只有一个 Pane 实例；拖动只移动，不复制。

## 4. 所有 Dock Pane 的矩形铺排约束

本节同时适用于 Asset Browser、Console、Output、Hierarchy、Inspector，以及与它们兼容的 Utility
或 Panel 插件 Pane。

### 4.1 Dock 不是自由摆放

- Docked Pane 没有自由的 X/Y 坐标，不能像画布对象一样任意错位。
- 每次 Split 都必须把目标父区域完整切成两个非空矩形。
- 两个子区域必须共同铺满父区域，不能重叠，也不能在中间留下无人拥有的空洞。
- 递归 Split 可以形成 T 形分割线，但所有 Pane、Viewport 或其他有效区域的组合仍必须铺满
  所属矩形。

合法示例：

```text
+-----------+-----------+
| Hierarchy | Viewport  |
+-----------+           |
| Inspector |           |
+-----------+-----------+
```

非法示例：

```text
+-----------+
| Hierarchy |
+-----------+        <- 无人拥有的空洞
              +-----------+
              | Inspector |
              +-----------+
```

### 4.2 拖走与整理

- Pane 被拖出原 Split 后，兄弟区域立即接管释放的完整矩形。
- 原 Split 只剩一个非空子区域时，Split 自动消失。
- 空 Pane、空 Tab Group、空 Split 分支和只包含一个子区域的 Split 都不能留在有效布局中。
- 这些整理规则与 §2.5 的深度整理同时执行，不能先显示残缺布局再等待后续修复。

### 4.3 浮动窗口例外

- 任意错位和相互遮挡只属于不同的独立浮动窗口。
- 每个独立浮动窗口必须有自己的 Window Chrome、名称和关闭按钮。
- 同一个浮动窗口内部仍然是矩形铺排，不能因为窗口可以自由移动，就允许内部 Pane 留洞。
- 如果视觉上两个 Dock Pane 互相错位，但中间空间由 Viewport 或其他 Pane 完整占据，则布局合法；
  如果中间是无人拥有的空白，则布局非法。

### 4.4 只有 Bottom Strip 可以收起

- 收起/展开是 Bottom Strip 的位置能力，不是 Pane、Tab Group 或任意 Split 节点的通用能力。
- Bottom Strip 横向范围同样是位置能力，由 Bottom Strip 专用 Drag Grip 操作；该 Grip 的 payload 是
  `bottomStrip.root` 所代表的完整子树，不是当前激活 Pane、某个 Tab Group 或内部 Split 叶子。
- 只有贴住 Workspace 底边的完整 Dock 子树显示一个收起/展开按钮；左侧、右侧、内部 Split 和
  浮动窗口都不显示该按钮。
- Bottom Strip 右上角的容器级控制组固定把横向范围入口放在左、收起/展开入口放在最右；两个入口
  使用独立命中、状态和产品动作，不能把单击与长按复用成同一按钮的两种语义。
- 底部子树无论当前是单 Pane、Tab Group，还是由多个 Pane 组成的递归 Split，点击收起都作为整体
  收起，不能只折叠其中一个内部叶子。
- 收起后释放底部区域的实际高度给上方相邻区域，并保留一条紧凑的底部恢复条；这不是关闭 Pane，
  也不改变其中 Pane 的打开状态、Tab 顺序或 Split 结构。
- 点击恢复条展开后，底部子树重新占用真实布局空间并恢复收起前的完整结构；展开不使用 overlay。
- 记忆高度（remembered height）属于整个 Bottom Strip，不属于某个 Pane 或 Tab Group。把新的
  Utility Pane 合并进收起的底部子树时，不改变记忆高度，也不提前改动当前可见布局。
- 底部恢复条是否接受 Dock，只判断 Pane 类型、目标 Group 和 Tab 合并关系是否合法，不根据当前窗口
  高度或未来展开尺寸拒绝目标。窗口暂时不够高时，合法的 Dock Target 和 Tab 插入 Preview 仍然显示。
- 用户之后展开底部区域时，先以记忆高度为基础；如果当前底部子树需要更高，并且增高后
  Viewport 仍能保持可用下限，则把底部增高到该子树的可用高度。空间不足时，底部只取得在保持
  Viewport 可用下限前提下能够分配的最大高度，内部 Pane 按 §6 进入紧凑呈现或内容滚动。
- 展开时空间不足不能自动把 Pane 改成浮动窗口、撤销之前的 Dock、改变 Tab/Split 拓扑或覆盖用户保存
  的记忆高度。主窗口受外部环境强迫低于正常下限时，继续遵守 §2.5 和 §6 的临时退化规则。
- 底部恢复条在收起状态下仍接收 Asset Browser、Console、Output、兼容 Utility 插件 Pane 及其
  Utility Group 的 Dock Drag。放手后，拖动对象进入隐藏的底部 Dock 子树，底部可以继续保持收起，
  不强制自动展开。
- 拖到恢复条中的某个 Tab 名称时，拖动的单 Pane 或 Utility Tab Group 合并到该 Tab 所属 Group，
  并按鼠标位置显示准确的 Tab 插入槽。
- 拖到恢复条空白处时，拖动对象合并到收起前最后激活的底部 Tab Group。
- 收起状态只接受 Tab 合并，不提供局部 Split 或整个底部子树 Split 目标；需要创建左右/上下 Split
  时，用户必须先展开底部区域。
- 包含可见 Split 的完整浮动窗口不能停靠到收起的恢复条，必须先展开底部后再选择真实 Split 目标。
- 收起状态的 Preview 只显示恢复条中的 Tab 插入位置或目标 Group 高亮，不绘制无法兑现的展开区域
  Split Preview。
- Hierarchy、Inspector 和其他不兼容 Pane 不接受底部恢复条的 Dock Target。
- 左侧和右侧 Pane 仍可调整尺寸、拖动、Dock、浮动或通过 Window 菜单控制可见性，但没有一键收起
  成边条的按钮。

## 5. Dock Drag、目标与 Preview

本节是 Asset Browser、Console、Output、Hierarchy、Inspector、兼容 Utility/Panel 插件 Pane 和
兼容浮动窗口共用的产品交互。
它参考成熟引擎编辑器的 Dock Target + 区域 Preview 模式，不使用解释文字、范围标签或确认弹窗。

### 5.1 开始拖动与 Drag Ghost

- 用户按下 Docked Pane Tab、Tab Group 的拖动入口、浮动 Split 叶子的 Pane Header，或允许拖动的
  Window Chrome 时，不能立即进入 Dock Drag。
- 鼠标移动超过拖动阈值后才开始拖动，普通点击不能误触 Dock。
- Bottom Strip 专用 Drag Grip 使用同一拖动阈值，但进入独立的 Bottom Strip Span Drag；它不建立
  Pane Tab、Group Drag、Floating Preview 或普通范围 Scope 状态。
- 拖动开始后，源布局保持最后一次有效状态，在放手前不提前拆除 Pane 或 Split。
- 鼠标旁显示低透明度 Drag Ghost；Ghost 表达正在移动的单 Pane、Tab Group 或浮动布局整体。
- Drag Ghost 不能遮住鼠标、Dock Target 或最终区域 Preview；目标和 Preview 始终绘制在其上方。
- Drag Ghost 明显离开原 Pane/Tab Group 区域且当前没有命中任何 Dock Target 时，转为带单一 Window
  Chrome 的 Floating Preview。Preview 显示放手后浮动窗口的准确位置和矩形，在 Editor 主窗口内部
  和外部使用同一表现。
- 鼠标随后命中有效 Dock Target 时，Floating Preview 消失并切换为对应 Dock Preview；离开目标后，
  如果仍在原区域之外，则恢复 Floating Preview。任何时刻只能显示一种最终结果 Preview。

### 5.2 局部、主工作区与 Workspace 目标

- Dock Drag 同一时刻只显示一个产品范围的目标，不能把当前叶子、主工作区和整个 Workspace 三套
  目标同时铺在界面上。范围由鼠标当前所在的内容区或边缘命中带决定。
- 底部四范围选择是本条的唯一例外，但它不从 Pane Tab 的鼠标位置推断。用户按下 Bottom Strip 专用
  Grip 后立即进入独立 Span Gesture；原地持续按住 `250 ms` 或移动超过 `6` logical px 后，才在 Grip
  附近显示同一组离散 Target：`[V]`、`[L + V]`、`[V + R]`、`[L + V + R]`。目标组在本次 Gesture 内
  保持稳定并限制在 Workspace 内，不能跟随指针追逐；每个 Target 必须绑定一个已通过完整事务验证的
  Candidate。它们不能依靠 release 后的位置猜测，也不能要求第二次拖动修正。
- 鼠标位于一个可接收停靠的普通 Pane 叶子内部、且未进入更外层边缘命中带时，只显示该叶子的局部
  目标：中心合并目标和上、下、左、右四个 Split 目标。
- 普通 Pane 叶子的局部目标必须先通过类别兼容性判断：Utility 只向 Utility 显示局部目标，Panel 只向
  Panel 显示局部目标；Utility 与 Panel 跨类时，该叶子不显示中心或四向局部目标。
- 目标不显示说明文字。中心与可用方向目标使用稳定的形状和位置表达含义。
- Viewport 是特殊叶子：只显示左、右、下三个 Split 目标，不显示中心合并目标和顶部目标。
- 鼠标进入当前主工作区左、右、下边缘的命中带时，局部目标消失，只显示主工作区外层目标；命中后
  Split 整个主工作区。主工作区顶部没有普通 Pane 目标。
- 鼠标继续进入整个 Workspace 最外侧左、右、下边缘的命中带时，叶子和主工作区目标都消失，只显示
  Workspace 外层目标；命中后 Split 整个 Workspace。Workspace 顶部没有普通 Pane 目标。
- 范围命中优先级从外到内为 Workspace 外边缘、主工作区边缘、当前叶子内部；一个鼠标位置只能命中
  其中一个范围。当前范围内也只显示拖动对象真正可用的方向。
- Tool Station 使用 §1 的专用规则，只能通过自己的 Drag Grip 停靠到主工作区左侧或右侧。
- 从一个范围进入另一个范围时使用很短的统一稳定延迟和边界滞回，避免鼠标经过边缘时目标闪烁或在
  两层之间反复切换；范围一旦激活，用户不需要继续等待。
- 同一时刻只能有一个目标处于高亮状态，也只能有一个最终 Preview；不展示任意中间祖先层目标。

#### 范围走廊与切换参数

- 所有尺寸使用逻辑像素，并随 Editor UI Scale 换算为物理像素。Workspace 最外侧左、右、下范围
  走廊宽度为 `12` logical px；主工作区左、右、下范围走廊宽度为 `16` logical px；当前叶子不建立
  第三条隐形边缘走廊，未命中外层走廊时，鼠标所在叶子就是默认局部范围。
- 当主工作区某条边与 Workspace 外边缘重合时，两条走廊必须形成从外向内连续且完整的范围车道：
  最外侧 `12` logical px 选择 Workspace，紧邻其内侧的 `16` logical px 选择主工作区。不得让外层
  优先级通过简单覆盖把主工作区走廊压缩成不足 `16` logical px 的残余区域。
- 范围走廊只选择当前产品范围，不直接表示某个 Dock 动作，也不能仅凭走廊命中产生 PreparedProposal
  或在 release 时提交。范围激活后，用户仍需压中该范围内一个可见的合法 Dock Target。
- 进入不同的候选范围时，旧目标高亮和旧 Preview 立即清除，并立即给出候选范围反馈；候选范围持续
  命中 `50` ms 后成为激活范围。计时使用真实时间，不按帧数解释；同一激活范围内切换方向目标不再
  重复等待。
- 上述 `50` ms 与范围滞回只属于 Pane / Group / Window 的局部、主工作区和 Workspace Scope 切换。
  Bottom Strip Span Gesture 由专用 Grip 显式进入，不使用范围走廊、`50` ms 稳定计时或 Scope 猜测；
  四个范围 Target 在原地持续按住 `250 ms` 或超过拖动阈值后立即可见。
- 激活范围使用 `6` logical px 的边界滞回。指针在边界附近小幅往返时保持当前范围；只有离开当前
  范围的滞回区域并让新候选范围持续 `50` ms，才完成范围切换。滞回只稳定范围，不锁定方向目标。
- Dock Target 的可见矩形固定为 `32 x 32` logical px，实际 hit rect 固定为同中心的
  `40 x 40` logical px。`4` logical px 是相邻 hit rect 之间的最小空隙，因此局部十字槽位的中心距
  固定为 `44` logical px，可见矩形之间保留 `12` logical px；可见矩形和 hit rect 是两个明确输出，
  不得通过放大图形来代替扩大命中区。
- 普通 Pane 叶子的局部目标使用以叶子中心为原点的固定十字槽位：中心是 Tab 合并，左、右、上、下
  分别位于固定方向槽位；某个方向被 Policy 拒绝时，其余槽位不重排、不重新居中。Viewport 使用同一
  组固定局部槽位坐标，但中心与顶部目标缺席。
- 主工作区和 Workspace 的外层目标使用固定边缘锚点：左、右目标分别贴各自范围走廊的内边缘并向
  内容侧展开，纵向居中；下目标贴底部范围走廊的内边缘并向内容侧展开，横向居中。可见矩形位于
  内容侧，hit rect 在同中心基础上向走廊扩展 `4` logical px。
- Policy、尺寸、深度或类别规则判定不可用的目标直接缺席；不得先显示一个目标，再在 release 后拒绝。
  Geometry 不缩小、不夹紧、不重排目标；目标集合无法完整容纳或 hit rect 发生重叠时，整组目标安全
  缺席。当前范围内没有任何合法目标时，只保留 Drag Ghost，不生成 Preview。

### 5.3 Split Preview

- 鼠标压中某个方向目标后，该目标高亮，并显示最终占用区域的半透明实心 Preview。
- Preview 使用 Duct 主题中的专用 Dock Preview 颜色和描边，不照抄其他产品的蓝色。
- Preview 必须显示放手后的准确矩形，而不是近似范围。
- Preview 计算结果必须已经包含目标范围、实际 Split 比例、两侧可用下限、Viewport 可用下限、
  Split Separator 和深度限制。一般 Split 继续按尺寸合同求解；§2.3 规定的同轴连续排列拆分必须
  显示二等分或三等分的完整最终几何。
- Preview 不能只返回拖入 Pane 的单个矩形。会调整已有兄弟区域时，必须同时显示全部受影响区域、
  最终分隔线和最终顺序；Tab 合并则显示准确插入槽。
- 局部目标只覆盖当前叶子；主工作区目标横跨完整主工作区；Workspace 目标横跨完整内容区。
- 普通 Pane 不产生任何位于 Viewport、主工作区或 Workspace 顶部的 Preview。
- 用户从目标上移开后，目标高亮和 Preview 立即消失，Drag Ghost 继续跟随鼠标。
- 放手后的区域、顺序和尺寸必须与最后一帧 Preview 一致，不能提交后跳到另一个范围。
- 仅进入范围走廊或激活范围不足以显示 Split Preview；只有命中可见 Dock Target 且完整 Candidate
  已通过 Apply、Normalize、Structure Validate、Scene Policy 和 Geometry 后，才能显示该
  PreparedProposal 的精确 Preview。release 时没有 PreparedProposal 就取消本次 Dock，Accepted
  状态保持不变。

### 5.4 Tab 合并与插入 Preview

- 兼容 Pane 或 Tab Group 的中心目标表示 Tab 合并，不表示 Split。
- 命中中心目标时不显示 Split 矩形，而是在未来 Tab Strip 中显示待插入 Tab 的形状预览。
- 如果目标当前只有一个 Docked Pane Tab，Preview 必须显示它与拖入 Pane 组成多 Tab Strip 后的准确
  Tab 插入位置。
- 用户直接拖到已有 Tab Strip 时，根据鼠标位置显示准确的 Tab 插入槽，不能一律追加到末尾。
- Viewport 不显示中心合并目标和顶部 Split 目标；Tool Station 不显示普通 Pane 的中心或方向目标。
- 当目标只允许 Split、不允许 Tab 合并时，中心目标直接缺席，不能显示后再拒绝。

### 5.5 不同拖动对象的能力

#### 单 Pane

- 可以与兼容同类 Pane 合并为 Tab、在兼容同类普通 Pane 区域的四边 Split，或拖离原区域成为单 Pane
  浮动窗口；停靠到 Viewport、主工作区或 Workspace 时只能选择该 Pane 类别允许的外层方向。
- Preview 只代表该 Pane。

#### Tab Group

- 可以与兼容同类 Tab Group 合并，也可以作为整体在兼容同类普通 Pane 区域的四边 Split；外层停靠
  使用该 Group 类别允许的方向，所有普通 Pane 类别都不提供顶部目标。
- Group Drag 保留内部 Tab、当前激活 Tab 和 Tab 顺序。
- Preview 代表整个 Group，不能只画当前激活 Pane。

#### Bottom Strip Span Grip

- payload 始终是唯一 `bottomStrip.root` 及其内部完整结构，不能降级为当前 Pane 或第一个 PaneGroup。
- 只显示四个横向范围 Target，不显示 Tab 合并、局部 Split、主工作区方向或 Workspace 方向目标。
- 命中 Target 后，Preview 表达整个 Bottom Strip、所有受影响相邻区域和最终 Splitter；内部 Tab/Split
  结构保持不变。
- 当前范围 Target 保持可见并显示当前状态；在它上面放手不修改 Accepted、revision 或 dirty。

#### 包含 Split 的浮动窗口

- 可以作为完整浮动布局停靠到某个有效边缘，保留其内部 Tab/Split 结构。
- 可见 Split 布局不能直接塞进另一个叶子的中心并伪装成单个 Tab Group，因此中心合并目标缺席。
- 用户若要合并其中某个 Pane 或 Tab Group，必须拖动该 Pane 或 Group，而不是整个 Split 窗口。
- 同一个浮动窗口可以通过外层 Split 包含彼此独立的 Utility 子树和 Panel 子树，但两类 Pane 在窗口
  内部仍不能局部穿插或合并为 Tab。
- 混合类别浮动窗口作为整体重新 Dock 时，只显示其内部全部类别共同允许的外层方向。当前 Utility
  允许左、右、下，Panel 只允许左、右，因此同时包含两类的浮动窗口只能整体 Dock 到左侧或右侧。

### 5.6 无效目标与窄区域

以下情况不显示相应目标，也不显示 Preview：

- Split 后任意一侧低于最小可用尺寸；
- Viewport 会被压到最小尺寸以下；
- 操作会超过 Split 深度上限；
- 拖动对象与目标是同一位置，或者目标位于拖动对象自己的子区域；
- 目标正在关闭、隐藏或已因其他有效操作改变；
- 目标不接受当前拖动对象的类型。

Pane 太窄，无法容纳完整局部目标时：

- 不缩小目标图形或命中面积，也不把剩余方向重新居中；
- 当前合法目标集合无法按固定槽位完整容纳时，不显示该组局部目标；
- 用户移动到对应边缘命中带后，仍可使用主工作区或 Workspace 目标，不能在叶子内部自动弹出另一层
  目标。

### 5.7 放手、取消与浮动

- 在有效目标上放手：一次性提交与 Preview 相同的 Dock 结果。
- Bottom Strip Span Grip 在有效范围 Target 上放手时，只提交 `bottomStripSpan` 与为兑现该 span 所需的
  等价 BinarySplit 重组；内部 Pane、Tab、active 和 Split 结构不得改变。在当前范围 Target 上放手是
  无变化操作。
- 在原 Pane 或原 Tab Group 范围内放手且没有产生新的合法 Tab 顺序时：取消本次拖动并恢复原位置。
- Drag Ghost 已明显离开原区域、当前没有命中 Dock Target 且正在显示 Floating Preview 时放手：按
  Preview 创建或移动浮动窗口。鼠标是否仍在 Editor 主窗口内部不改变该结果。
- 将 Floating Preview 拖出 Editor Dock Host 后放手：使用相同规则创建或移动浮动窗口，不要求用户
  为了生成浮窗必须先越过主窗口边界。
- 按 `Esc`：取消拖动并恢复最后一次有效布局。
- Docked Pane Tab、浮动 Split 叶子的 Pane Header 和 Group Drag 入口的上下文菜单提供
  `Float / Undock`，作为不依赖拖动精度的明确入口；执行结果与在无 Dock Target 的 Floating Preview
  上放手相同。
- 如果放手前有效条件发生变化，本次操作取消并恢复原布局，不能提交一半或留下空洞。
- Dock 提交必须是原子事务：成功时完整提交 Preview 所表达的新布局；任何一步失败时恢复拖动开始前的
  最后有效布局，Pane、Tab、Split、窗口和可见状态都不能处于半提交状态。
- 取消、拒绝或失败采用无声回滚，不显示 Toast、状态栏错误或要求用户处理布局错误的对话框，更不能
  导致 Editor 退出。
- 失败原因写入内部诊断日志。重复失败仍不能通过弹窗把恢复责任交给用户；它代表需要修复的 Editor
  缺陷，而不是一种需要用户理解的新交互状态。

### 5.8 产品参考边界

- [Unreal Engine Layout Customization](https://dev.epicgames.com/documentation/en-us/unreal-engine/layout-customization?application_version=4.27)：
  Panel Tab 拖动、Dock Target、浮动与布局恢复的产品参考。
- [Unity Customizing Your Workspace](https://docs.unity3d.com/cn/2018.3/Manual/CustomizingYourWorkspace.html)：
  Tab Area、Dock Zone，以及浮动窗口继续容纳 Tab/Split 的产品参考。
- [O3DE Customizing Editor Layout](https://www.docs.o3de.org/docs/user-guide/editor/customizing/) 与
  [Fancy Docking](https://docs.o3de.org/docs/tools-ui/component-library/uidev-styled-dock-component/)：
  四向 + 中心目标、Pane 相对停靠、Editor 外层目标，以及标题拖离原区域且避开 Dock Target 后直接
  Undock 的产品参考。Duct 只借鉴其目标和 Preview 表达，不照搬全部方向：普通 Pane 的 Viewport、
  主工作区和 Workspace 顶部目标明确删除。
- [Dear ImGui Docking](https://github.com/ocornut/imgui/wiki/docking) 及其
  [docking 分支源码](https://raw.githubusercontent.com/ocornut/imgui/docking/imgui.cpp)：
  inner/outer Drop Rect、最终矩形 Preview 和 Tab 合并 Preview 的交互参考；不作为 Duct 产品状态、
  布局持久化或视觉颜色的权威。

## 6. Pane 在受限尺寸下的呈现

本节定义用户可见的退化规则和首轮逻辑像素基线。新建 Split 的 Dock 目标是否合法仍按 §5.6 的可用
下限判断；底部恢复条中的 Tab 合并是 §4.4 明确规定的例外，不根据未来展开尺寸拒绝目标。主窗口或
浮动窗口因外部环境被动缩小时，Pane 按本节进入紧凑表现，不能通过增加不可预测的布局层级来掩盖
空间不足。

### 6.1 Tab Strip

- Tab Strip 始终保持单行，不换行，也不使用下拉菜单代替被遮住的 Tab。
- 可用宽度减少时，各 Tab 标题先缩短并显示省略号，例如 `Asset…`、`Con…`、`Out…`，但每个 Tab
  必须保留统一的最小可点击和可拖动宽度，不能继续压成无法分辨或可靠操作的细缝。
- 全部 Tab 达到最小宽度后仍然放不下时，Tab Strip 在内部横向滚动，不显示传统横向滚动条；右侧只在
  溢出时显示紧凑的左、右浏览箭头。鼠标悬停在 Tab Strip 上时，滚轮或触控板也可以横向浏览。
- 当前激活 Tab 必须始终自动滚动到可见范围。用户拖动 Tab 到 Strip 左右边缘时自动滚动，使被遮住的
  Tab 仍可参与重排、合并和拖出；滚动不能改变 Tab 顺序。
- 鼠标悬停在被截短的 Tab 上时显示完整 Pane 名称。
- 标题缩短只影响显示，不改变 Tab 顺序、当前激活项、拖动目标或命中区域。

### 6.2 Pane 内部工具栏

- Pane 内部工具栏始终保持单行，不能因 Pane 变窄而自动换行，也不能直接裁掉仍然可用的操作。
- 空间不足时按固定阶段退化：带文字的操作先变为图标；可伸缩的搜索框和路径显示随后缩短；仍然
  放不下的低频操作进入 `...` Overflow Menu。
- 图标、短标签和 Overflow Menu 只是同一操作的不同呈现，不能改变命令语义、可用性判断或状态。
- 每个 Pane 后续必须明确自己的高频操作、可伸缩区域和进入 Overflow Menu 的固定顺序；运行时不能
  根据偶然绘制顺序随机隐藏控件。

### 6.3 Asset Browser

- 宽度足够时，Asset Browser 保持 `Sources + Assets` 左右双栏结构，并允许用户调整 Sources 宽度。
- 宽度不足以维持双栏可用下限时，Sources 自动收起，Assets 占据完整内容宽度；这属于 Asset Browser
  内部响应式表现，不是 Bottom Strip 收起能力，也不改变 §4.4“只有 Bottom Strip 可以收起”的规则。
- Sources 收起后，当前路径始终可见；用户通过紧凑的 `Sources` 入口临时打开目录选择界面。
- Pane 重新变宽后恢复双栏，并恢复收起前用户设置的 Sources 宽度。
- Assets 资源网格不使用横向滚动条；宽度减少时降低每行资源数量并自然重排。
- Asset Browser 工具栏的固定保留顺序为：
  1. Search 与当前路径；
  2. Add、Import、返回与前进；
  3. Grid/List 等视图切换；
  4. Filter、Sort 与缩略图尺寸。
- 极窄状态优先显示紧凑 Search、Add、Import、返回、前进和 `...`；Filter、Sort、Grid/List 与缩略图
  尺寸进入 `...`。当前激活的 Overflow 操作状态必须继续可见，不能因为进入菜单而被重置。

### 6.4 Console 与 Output

- Console 和 Output 的筛选工具栏始终占一行。宽度受限时，文字筛选项变为图标或短标签，低频操作
  进入 `...`；高度受限时，工具栏不能挤占全部内容区，日志至少保留一行可见内容。
- 日志内容区使用纵向滚动，不允许工具栏挤占全部内容高度。
- Console 的命令输入框是核心操作，始终保留在底部。进入紧急高度时，至少保留一行日志和一行命令
  输入框。
- Console 与 Output 工具栏的固定保留顺序为：
  1. Search、Error 与 Warning；
  2. All 与 Pause；
  3. Auto-scroll；
  4. Info、Debug 与 Clear。
- 极窄状态优先显示 `All`、Error/Warning 短标签与数量、Search、Pause 和 `...`；Info、Debug、
  Auto-scroll 与 Clear 进入 `...`。Console 底部命令输入框不参与工具栏压缩排序。

### 6.5 Hierarchy 与 Inspector

- Hierarchy 的 Scene/Layers/Sets 保持单行，宽度不足时使用与 §6.1 相同的标题省略和悬停完整名称规则，
  但不因此增加 Tab 浏览箭头或另一套选择菜单。
- Hierarchy 工具区的固定保留顺序为：Search；Scene/Layers/Sets；可见性、筛选和其他低频操作。
- 极窄状态保留紧凑 Search 与缩短后的 Scene/Layers/Sets；可见性、筛选和其他低频操作进入 `...`。
- Inspector 不增加全局横向工具栏。组件标题和属性名可以省略；添加、删除、重置等组件级操作进入
  对应组件的 `...`；属性编辑控件优先保留规定的最小可操作宽度。

### 6.6 横向滚动

- Tab Strip 不显示传统横向滚动条，先使用标题省略，达到 Tab 最小宽度后按 §6.1 使用内部横向滚动和
  浏览箭头；Pane 工具栏不横向滚动，使用 §6.2 的分阶段紧凑规则。
- Asset Browser 的资源网格不横向滚动，使用响应式重排；Sources 和 Hierarchy 的长名称使用省略号，
  悬停显示完整名称。
- Inspector 不使用整个 Pane 的横向滚动条；属性名可以缩短，编辑控件必须保留规定的最小可用宽度。
- Console 和 Output 的原始日志、调用栈、文件路径等需要保持行结构的内容允许横向滚动。横向滚动条
  只属于日志内容区，不得连同筛选工具栏一起滚动。

总规则是：操作界面通过紧凑呈现适应空间，原始文本和数据通过内容区滚动保持完整。

### 6.7 首轮尺寸基线

以下尺寸均使用逻辑像素，是首轮产品视觉验证基线。尺寸指 Dock Host 内一个 Pane 叶子的完整矩形，
包含 Docked Pane Tab、Tab Strip 或浮动 Split 叶子的 Pane Header，以及 Pane 内部工具栏、实际内容
和内部滚动条；不包含浮动窗口的外层系统 Chrome，也不包含 Split Separator。Separator 由父 Split
在两个子树尺寸之外额外计算。

理想尺寸用于新布局的首选分配；可用下限用于 Dock Target、Splitter 和浮动窗口最小尺寸判断；紧急
下限只允许在显示器、DPI 或系统工作区变化强迫主窗口或浮动窗口适配新环境时使用。用户主动拖动
Splitter 或缩放浮动窗口只能到可用下限。具体语义和缩放顺序继续遵守 §2.5。

| 区域 | 理想尺寸 | 可用下限 | 紧急下限 |
|---|---:|---:|---:|
| Viewport | 占据全部剩余空间 | 640 × 360 | 480 × 270 |
| Asset Browser | 720 × 320 | 480 × 220 | 300 × 140 |
| Console | 640 × 260 | 400 × 160 | 280 × 120 |
| Output | 640 × 260 | 400 × 160 | 280 × 120 |
| Hierarchy | 320 × 320 | 240 × 180 | 180 × 100 |
| Inspector | 340 × 480 | 280 × 260 | 220 × 140 |

- 插件 Pane 同样必须具备理想尺寸、可用下限和紧急下限三档产品尺寸合同，不能因为是插件就绕过
  Dock Target、Splitter 或环境退化规则；具体数值不从某个内建 Pane 名称猜测，由后续插件 Pane
  合同明确。在尺寸合同缺失前，该插件 Pane 不进入可见 Workspace。
- Viewport 不设置固定理想尺寸；其他区域满足自身下限后，Viewport 获得剩余空间。
- 与 Viewport 新建 Split 时，先尝试沿 Split 轴给新 Pane 或 Group 分配其理想尺寸，剩余空间全部归
  Viewport；理想尺寸放不下时，把新 Pane 尺寸夹紧到同时满足双方可用下限的最大合法值。连双方可用
  下限和 Separator 都放不下时，不显示该 Dock Target。
- Asset Browser 在可用下限仍保持 Sources + Assets 双栏；进入紧急尺寸后按 §6.3 收起 Sources，
  工具栏进入紧凑模式，并至少保留一行资源。
- Console 与 Output 使用相同尺寸，避免两者合并为 Tab 后因切换激活 Pane 而改变 Group 下限。
- Hierarchy 进入紧急尺寸后缩短名称并保证 Search 与少量树节点可见；Inspector 进入紧急尺寸后缩短
  属性名、保留输入控件最小宽度并纵向滚动。
- Tab Group 的理想尺寸、可用下限和紧急下限都在宽、高两个轴上分别取组内全部 Pane 的最大值。
  当前激活 Tab 不影响 Group 尺寸，切换 Tab 不能引发布局跳变。

例如 Asset Browser、Console、Output 合并时，可用下限为 `480 × 220`；Hierarchy 与 Inspector
合并时，可用下限为 `280 × 260`。

## 7. 布局持久化与恢复

### 7.1 保存范围与归属

- 每个项目拥有独立的 Workspace 布局，但布局是用户个人状态，保存在用户本地，不写入项目资产，
  不进入项目仓库，也不要求同一项目的不同用户共享。
- 当前产品范围只保存该项目的单个 Scene Workspace 布局；切换项目时恢复该用户上次在该项目 Scene
  Workspace 中的布局。未来多 Workspace 的独立布局方向遵守 §8，但不在当前合同中提前定义存储结构。
- 保存内容包括主窗口中的 Pane/Tab/Split 结构、顺序、激活项、比例、可见状态、Bottom Strip 的横向
  span、收起状态及记忆高度，以及浮动窗口内部的 Tab/Split 结构。

### 7.2 浮动窗口状态（M4）

- 浮动窗口保存所在显示器、位置、大小、显示或隐藏状态，以及窗口内部的 Pane、Tab 和 Split 结构。
- 恢复时如果原显示器不存在、工作区发生变化或保存矩形落在所有可用屏幕之外，窗口必须限制并移动到
  当前主显示器的可用工作区内，不能恢复到用户看不见的位置。
- 显示器、DPI 或工作区变化引起的限制只修正无法兑现的窗口几何，不得借机自动 Dock、重排主窗口或
  打开用户没有选择的 Pane。
- 如果当前显示器可用工作区连布局紧急下限都无法容纳，窗口限制到完整可用工作区，保留原 Tab/Split
  拓扑并允许叶子暂时低于紧急下限；内容使用既定裁切和滚动规则，不能自动关闭 Pane、重新 Dock 或
  改写保存布局。这是外部环境无法兑现尺寸合同的最终兜底，不是正常可调整尺寸。
- 环境约束解除后，主窗口、浮动窗口和 Split 恢复用户最后保存的尺寸与比例；环境适配产生的紧急尺寸
  或低于紧急下限的临时尺寸都不能保存成新的用户布局。
- 系统因显示器移除、DPI 变化、系统工作区变化或窗口越界而自动限制、移动或缩放浮动窗口时，结果只
  是临时环境适配位置，不覆盖用户最后保存的显示器、位置和大小。
- 浮动窗口处于临时环境适配位置后，用户主动完成移动或缩放，新的显示器、位置和大小立即成为新的
  用户布局事实并覆盖旧几何；之后环境恢复时不能再把窗口跳回旧显示器或旧位置。
- 用户在临时环境适配后主动 Dock、隐藏、与其他 Pane 合并或改变内部 Split，同样以该操作完成后的
  结果作为新的布局事实。只有明确完成的用户操作可以覆盖保存值；系统限制窗口、DPI 调整和任务栏
  工作区变化本身都不能伪装成用户操作。

### 7.3 版本、缺失 Pane 与损坏恢复

- 当前持久化合同只有 `editor_workspace.json`（内部 schema version `2`）。加载必须按一个原子验证流程完成：解析文件、校验
  schema、解析全部 StableKey、验证二叉树结构与单实例约束，并确认 Scene Policy 和 Geometry 能接受
  最终布局。
- JSON 损坏、schema 不匹配、StableKey 不存在、单实例重复、树结构非法或最终布局无法通过产品约束时，
  整份保存布局判定为无效。系统不能猜测用户意图，也不能把部分通过的子树与默认布局拼接成新事实。
- 无效布局文件保留原样并写入明确诊断；Editor 使用当前产品合同生成的确定性默认布局进入 Workspace，
  不自动改写原文件，不弹出要求用户修复布局的对话框，也不能阻止项目进入 Editor。
- Asset Browser、Console、Output、Hierarchy、Inspector 和 Tool Station 都是单实例产品单元。任何一个
  单元在 primary、floating 和 hidden 状态之间出现重复，整份保存布局均判定为无效。
- 默认布局成为本次 Session 的 Accepted 状态，但读取失败本身不标记为用户布局修改。只有后续明确的
  用户布局操作才设置 dirty，并通过原子保存写入新的 `editor_workspace.json` 产品状态。

## 8. 多 Workspace 延后边界

- 本文当前只定义一个正在使用的 Workspace，现阶段指 Scene Workspace。本文中的 Workspace、
  Reset Layout、默认位置、Pane 可见性和布局持久化均按这个单 Workspace 范围解释。
- 未来产品方向是 Scene、Materials、Animation、Profiler 等 Workspace 分别拥有独立布局；一个
  Workspace 中的 Dock 变化不应直接改写另一个 Workspace 的布局。
- 该方向不是当前实现要求。Materials、Animation、Profiler 的 Pane 组成和产品工作流尚未确定，当前
  Dock 工作不能为了预埋未来能力而顺手接入或伪造这些 Workspace。
- 跨 Workspace 拖动 Pane、切换 Workspace 时 Floating Window 是否继续显示、通用 Pane 是否共享实例
  或状态、以及 Reset Layout 是否提供跨 Workspace 操作，全部延后讨论。
- 在上述行为明确前，当前计划和后续实现不得把“未来各 Workspace 独立布局”表述为已经完成、已经
  接线或已经形成持久化公共合同。

## 9. 后续讨论规则

- 一次只讨论一个区域或一种操作，不把所有 Dock 组合一起开工。
- 每个结论先回答用户看到什么、能做什么、操作后哪里移动，再谈代码。
- 未明确决定的行为必须留在待讨论项中，不能由实现者自行补全。
- 等主要区域的产品逻辑全部稳定后，再统一对照并修订架构文档和实现计划。
