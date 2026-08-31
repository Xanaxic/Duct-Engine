# Editor Workspace 实施与验收计划

> **已归档（2026-08-31）**：本计划对应的 Dock 与 Floating Tool Window v0 已进入正式 Editor
> 产品路径。当前合同和仍需执行的平台人工矩阵由架构文档与人工验收手册继续持有，本文件不再作为
> 活跃实施入口。

> 产品合同：
> [`editor-workspace-product-logic-plan.md`](editor-workspace-product-logic-plan.md)
>
> 架构合同：
> [`editor-workspace-runtime.md`](../../architecture/04-editor/editor-workspace-runtime.md)
>
> 视觉合同：
> [`control-catalog.md`](../../reference/editor-ui/control-catalog.md) 与
> [`duct-editor-dock-architecture.svg`](../../reference/editor-workspace/duct-editor-dock-architecture.svg)

## 1. 本批目标

在不改变已认可 Pane 内 Dock 体验的前提下，干净替换当前错误的 Workspace 外壳与 Target 合同：

- Tool Station 永久固定在最左侧；
- Viewport 内只有 Local L/R/B 与 Outer L/R/B 六个 Target；
- Local 只修改 Main，Outer 只修改 Side 或 Bottom Strip；
- Outer Side Dock 与 Bottom Strip coverage 在同一个 Candidate 中原子联动；
- Bottom Strip 四状态功能、Collapse 和 rememberedHeight 保持完整；
- Preview、coverage 选择与 Commit 使用同一个 Session-owned Candidate；
- Pane Tab 与 Pane Group 可从 Primary detach 为原生 Floating Tool Window，并可显式 redock 到 Primary
  或另一个浮窗；
- 浮窗使用紧凑 Chrome、真实 Primary owner、minimum/work-area 约束与持久 placement；
- 删除错误模型及其测试，不保留兼容包装、双状态或历史命名。

本批不新增第二种 Workspace 浮窗、新 Pane 类型、第二/第三层 Local Bottom，也不允许 Tool Station
拖动或换边。原生浮窗只有一种 `Floating Tool Window`，它只是同一 Workspace topology 的宿主投影。

## 2. 真实产品路径

```text
EditorWorkbench owns FrozenEditorPaneRegistry + EditorWorkspaceSession
        |
        v
EditorProductSurface::Draw
  -> SolveWorkspaceGeometry
  -> Compose Primary + floating Workspace frames
  -> DguiAuxiliaryHostWindowScope
  -> typed EditorWorkspaceIntent
        |
        v
EditorWorkspaceSession
  -> build Candidate
  -> update roots + Bottom Strip coverage
  -> normalize / validate / policy / geometry
  -> Prepared Proposal
  -> preview or atomic commit
        |
        v
EditorWorkbench persistence -> SaveEditorWorkspaceAtomic
        +
EditorProductUiHost / ImGui backend
  -> managed auxiliary Window + supplemental presentation
  -> first Presented then Show
```

实现存在、helper 可调用或 focused test 通过都不等于产品闭环。正式 Editor 必须实际走这条路径。

## 3. 唯一状态模型

`SceneWorkspaceAnchors` 只保留产品真实状态：

```text
viewportLeaf
mainWorkAreaRoot
leftSideRoot?
rightSideRoot?
leftSideRememberedWidth
rightSideRememberedWidth
bottomStrip { root?, coverage, collapsed, rememberedHeight }
floatingRoots[] { runtimeWindowId, root, logicalRect }
```

Tool Station 的横向位置是固定拓扑，不是可切换状态。若现有状态或 codec 中仍保留左右 placement，必须
在本批删除当前 footprint，而不是增加兼容分支。

硬不变量：

1. `viewportLeaf` 是 `mainWorkAreaRoot` 的唯一 Viewport 后代；
2. Main / Left / Right / Bottom / floating roots 互不重叠；
3. 横向顺序只有 `Tool Station | Left? | Main | Right?`；
4. Main 包含 Viewport 与全部 Local Pane；
5. Pane Group 类别同质，Bottom Strip root 只含 Utility；
6. Split、Merge、Normalize、Resize 不重判容器身份；
7. Bottom Strip root 缺席不清除 coverage、collapsed、rememberedHeight；
8. floating tree 不含 Viewport，runtime/native identity 不进入持久格式；
9. 非法 enum、node、root、ratio、coverage 或 geometry 返回显式错误。

## 4. Dock 目标矩阵

| 宿主 | Target | 允许内容 | 提交结果 |
|------|--------|----------|----------|
| Viewport | Local Left | Panel / Utility | Split `viewportLeaf`，留在 Main |
| Viewport | Local Right | Panel / Utility | Split `viewportLeaf`，留在 Main |
| Viewport | Local Bottom | Panel / Utility | Split `viewportLeaf`，留在 Main |
| Viewport | Outer Left | Panel / Utility | 移入 / Split Left Side，并清除左 coverage |
| Viewport | Outer Right | Panel / Utility | 移入 / Split Right Side，并清除右 coverage |
| Viewport | Outer Bottom | Utility | 移入 / Split Bottom Strip，复用其持续状态 |
| Pane leaf | Center | 同类别 | Tab 合并 / 精确插入 |
| Pane leaf | L/R/T/B | 同类别 | 在目标 Pane 容器内 Split |

附加规则：

- Local Bottom 已占用时 disabled；
- Outer Target 指向源 Pane 当前容器时 disabled；
- 所有 Target 固定槽位，disabled 不消失、不去重、不重排；
- Pane、Tool Station、Bottom Strip、状态栏与空白不穿透；
- 单 Tab 与 Group 使用同一个目标矩阵和同一提交函数族；Center 合并先准备并求解完整 Candidate，
  正向与反向拖动只有在同一 Prepared Candidate 可提交时才高亮。

左右宽度合同：

- Local Left 与 Outer Left 以 `leftSideRememberedWidth` 为宽度基线；
- Local Right 与 Outer Right 以 `rightSideRememberedWidth` 为宽度基线；
- Geometry 用一个 Side Column extent resolver 同时服务 Local 与 Outer；同方向 Preview 与 Commit
  宽度一致，Outer 只比 Local 延伸到 Workspace 底部；
- resolver 把 remembered width 与 Candidate Column usable minimum 的较大值作为首选宽度；变大时
  同一 Candidate 原子提升对应 remembered width，直接 Group Dock 与逐个 Dock 后合并必须得到相同
  结果；临时收紧的实际宽度不写回较小 remembered width；
- Side split 先用中性 ratio 建立完整 Candidate，再由 Candidate Geometry 统一求解最终宽度；求解器可把
  现有 Side 与 Main 内相邻分支压到当前 size tier minimum，Tool Station 与 Bottom Strip 不参与横向借用；
- 首选宽度放不下时取 Candidate Column minimum 与首选值之间的最大可行宽度；Side 的可拖动上限由
  完整 Workspace 扣除固定 Tool Station、Main、另一侧与 splitter 的活动 minimum 后动态给出。只有完整
  Workspace 的活动 minimum 仍放不下时 Candidate 才失败并保持 Target disabled，不退回 50/50；
- root 已存在时 Side 内 Pane Split 只改变内部 ratio，不创建或覆盖第二份 Side width；
- Resize 时以 Accepted topology 判定边界语义：Viewport 到 Main root 水平祖先链上的 split 属于 Local
  Side，必须把最终列宽换算为 logical px 并与 ratio 原子写回同方向 remembered width；Outer Side shell
  splitter 写入同一字段。其余 Pane tree split 只改 ratio；
- Resize intent 使用 Press / Move / Release；Session 在 Press 保存 Accepted State、完整 Geometry 与指针
  起点，Move 只从该快照求解。Local 与 Outer 同方向并存时，Local 边界以两列总占用变化求共享宽度，
  禁止按上一帧 Geometry 递归反馈；
- Pane leaf 左右等分的可用容量由完整 Workspace 决定，不按 Main / Left Side / Right Side 或
  Local / Outer 身份分叉；先调整目标 aligned ancestor，再缩减其他柔性列到当前 size-tier minimum，
  借用结果必须写入同一 Candidate 后再生成 Preview 与 Commit；
- Local Bottom 保留既有 minimum-aware 50/50 intent，Pane leaf 方向 Split 保留现有等分合同；两者均不受
  本条影响。

## 5. Bottom Strip coverage 联动

四种状态是两个 coverage bit 的外部投影：Main、LeftAndMain、MainAndRight、Full。

Outer Left 原子清除左覆盖：

```text
Main         -> Main
LeftAndMain  -> Main
MainAndRight -> MainAndRight
Full         -> MainAndRight
```

Outer Right 原子清除右覆盖：

```text
Main         -> Main
LeftAndMain  -> LeftAndMain
MainAndRight -> Main
Full         -> LeftAndMain
```

要求：

- Bottom Strip root 缺席时也更新休眠 coverage；
- Outer Dock 后不保留一份旧 span 等待未来恢复；
- 用户随后执行 Span Gesture 时，以最后一次明确选择覆盖 Side；
- Span Gesture 只改变 coverage，不改变任何 root 或 Pane tree；
- Side 当前缺席时四个 coverage 仍可选择并持久保存；只有完整 Candidate 非法时才 disabled；
- 清空 Side 不自动恢复旧 coverage；
- Collapse 不改变 coverage；
- Preview 必须同时显示 Side 最终高度和 Bottom Strip 最终覆盖范围。

## 6. Target 几何

| Target | visible rect | hit rect |
|--------|--------------|----------|
| Pane / Local | `24 x 24` logical px | 同中心 `40 x 40` |
| Outer | `32 x 32` logical px | 同中心 `40 x 40` |
| Bottom Strip 四状态 | `32 x 32` logical px | 同中心 `40 x 40` |

- Local 中心距 `44`，Outer 中心距 `88`；
- visible 与 hit 分开求解；大小差异不能移动中心；
- 六个 Viewport Target 的位置、顺序和中心固定；
- Bottom Strip 四状态 Target 的位置、顺序和中心固定；
- 完整模板无法容纳时整组缺席，不发布残缺或重排模板；
- UI Scale 统一作用于逻辑尺寸。

## 7. 事务顺序

1. 从指针所在字面宿主枚举固定 Target；
2. 为 Target 从 Accepted State 克隆完整 Candidate；
3. 抽取 Tab 或 Group，并 remap source root；
4. 执行 Local、Outer 或 Pane 操作；
5. Outer Left / Right 同步更新 Candidate 的 coverage；
6. Normalize NodeArena、roots 与 recovery 引用；
7. 验证布局、容器、Policy、minimum 与固定拓扑；
8. 求解 Candidate 的完整 Geometry；
9. 同一 Candidate 发布 enabled、highlight、coverage 选中态和 Preview；
10. Release 原子接受 Prepared Proposal，递增 revision / dirty。

禁止 Draw 层直接改 Accepted State；禁止 Release 重新猜 Target；禁止失败后 fallback 到另一种 scope。

## 8. 干净替换要求

本批必须删除，而不是兼容：

- `Left Side | Tool Station | Main` 的错误横向顺序；
- Tool Station 右置的状态、geometry、codec 分支和测试；
- “任何 Dock Gesture 都绝不修改 Bottom Strip span”的错误总规则；
- Outer Left 在 Full coverage 下仍保留 Full 的测试；
- 六个 Viewport Target 全部 `24 x 24` 的视觉合同；
- Bottom Strip 四状态 Target 被缩成 `24 x 24` 的实现与快照；
- Local Left / Right 使用 `available * 0.5` 的边缘 Dock 分支；
- Tab 与 Group 各自维护 Outer root / coverage 的重复 Candidate 分支；
- 为错误返工增加的兼容 wrapper、重复 owner、别名和过长补丁式函数名。

保留：Pane 内 Split/Merge 行为、已认可拖动阈值、Bottom Strip 四状态入口、Collapse、持久高度与正式
Session 事务边界。

## 9. 自动验证矩阵

- State / Codec：固定 Tool Station 左侧、四 root 互斥、coverage dormant round-trip、非最左 placement 拒绝；
- Geometry：`Tool Station | Left? | Main | Right?`，Side 全高/被 coverage 截断的四种组合；
- Geometry：Local 24、Outer 32、Span 32、全部 hit 40，固定中心与 disabled 不重排；
- Geometry：Local/Outer Left 同宽、Local/Outer Right 同宽、左右方向无关的借空间、窄空间不退回 50/50；
- Policy：类别、capability、Local Bottom、Outer Bottom 与非法 Candidate；
- Session：单 Tab / Group 的 Local、Outer、Pane Target；
- Session：从对侧 Side 自动借空间、首选宽度软降但不写小 remembered width、真正不足时左右对称禁用；
- Session：四 coverage × Outer Left、四 coverage × Outer Right；
- Session：Bottom root 存在/缺席/收起时的 dormant coverage 联动；
- Session：先 coverage 后 Outer、先 Outer 后 coverage；
- Session：Local 内 Split/Merge 保持 Main，Side 内 Split/Merge 保持 Side；
- Composition：Preview、coverage selected state、highlight 与 Commit 使用同一 Candidate；
- Hit testing：Tool Station、Pane、Bottom Strip、状态栏和空白不穿透；
- Persistence：当前唯一 schema exact round-trip、损坏输入、原子 IO。
- Host transfer：Primary→floating、floating→Primary、floating→floating 的 Tab 与 Group；
- Host lifecycle：浮窗 X、源 root 保留/清空、连续 create/destroy、first-present reveal 与 retirement；
- Chrome/platform：28/36 紧凑尺寸、极窄合法布局、minimum/work-area、maximize/restore/close、Win32
  owner 与无 taskbar entry；
- Persistence：floating tree + logical rect round-trip，process-local floating id 不持久化。

建议验证命令：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
git diff --check
```

## 10. 正式 Editor 人工 Gate

在 100%、125%、150% UI Scale 下，人工逐项执行：

1. 确认 Tool Station 永远最左，Pane 永远不能出现在它左侧；
2. 核对 Local 24、Outer 32、Bottom 四状态 32、全部 hit 40；
3. 核对六 Target 和四状态 Target 固定居中、disabled 不移动；
4. 单 Tab 与 Group 分别完成 Local L/R/B、Outer L/R/B；
5. Local 与 Side 内分别 Split、Merge、Tab、Resize，确认身份不变；
6. 四 coverage 分别执行 Outer Left；
7. 四 coverage 分别执行 Outer Right；
8. 交换 coverage 与 Outer Dock 的操作顺序；
9. 在 Bottom root 缺席、存在、展开、收起时重复；
10. 每次核对 Preview、coverage 选中态与最终 Commit；
11. 双向执行同类别 Pane 的 Center 合并，并分别验证单 Tab 与 Group；
12. 在 Main、Left Side、Right Side 内分别执行左右 Pane Split，确认准入结果对称；
13. 单 Tab 与 Group 分别从 Primary detach，并 redock 到 Primary；
14. 在两个浮窗之间 Merge/Split，抽走一个 leaf 后确认源浮窗只在空时关闭；
15. 用原生 caption 移动窗口，确认不会启动 Dock；用 Pane Tab/Group Grip redock，确认不会移动整个窗口；
16. 验证 compact Chrome、极窄 resize、最大化/恢复、X、Snap 与工作区边缘可取回；
17. 验证浮窗不出现在任务栏、不是 topmost、不会错误落到主窗口后面；
18. 重启后核对固定拓扑、容器身份、Bottom Strip 状态与浮窗 placement。

人工 Gate 未完成前，只能声明自动合同闭环，不能声明 Dock 交互最终验收完成。
