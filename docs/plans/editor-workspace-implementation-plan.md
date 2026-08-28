# Editor Workspace 实施手册

> 状态：**默认产品路径已切换；EW-R7 已完成 Reset、Pane Tab 拖动与重排、局部 Split、跨组 Tab
> 合并与精确插入、Bottom Strip 四范围选择、Tab Group Drag，以及 Bottom Strip 收起/展开。
> 当前收口普通 Dock 的直接宿主规则：同类 PaneLeaf 或 Viewport；不提供 main work area / Workspace
> 外层手势，不做跨类透明穿透。Utility 只在 Bottom Strip 缺席时通过 Viewport Bottom 重建默认底栏。随后才是
> EW-R8/M4 浮动**。用户视角与手测两档以
> [`editor-workspace-dock-interaction-plan.md`](editor-workspace-dock-interaction-plan.md) 为准；
> 实现切口以 [`editor-workspace-dock-cut-spec.md`](editor-workspace-dock-cut-spec.md) 为准。
>
> 最高裁决：
> [`duct-editor-dock-architecture.svg`](../reference/editor-workspace/duct-editor-dock-architecture.svg)，
> SHA-256：`271D606606B7AFD553BA9EFE44164046B533B58F6975759806E48E24F16A6B62`。
>
> 次级合同：`../architecture/04-editor/editor-workspace-runtime.md`；产品行为合同：
> `editor-workspace-product-logic-plan.md`。
>
> 本文只安排依赖顺序、验收 Gate 和 Cutover 边界，不定义架构。本文与总图或文字合同时，以总图为准并
> 修正本文；不得为保留计划原文而改变代码所有权、数据流或产品路径。

## 0. 结论

当前 Region + DGUI native topology + Pane/Workspace Runtime 路径整体作废。目标实现从产品二叉树、Scene Policy、
Geometry 和 Session 重建；正式路径一次切换并在同一批删除旧 owner。旧代码不是迁移源，不提供 adapter、
兼容层、双读写、feature flag 或 runtime fallback。

Git 历史保留用于审计和整批回退，不为回退保留生产代码。

## 1. 完成后的唯一产品路径

```text
startup modules
  -> EditorPaneRegistry::RegisterPane
  -> Freeze once
  -> EditorWorkbench(FrozenRegistry, EditorWorkspaceSession)
  -> EditorProductSurface::Draw
  -> ComposeEditorWorkspaceFrame(snapshot, solved geometry, providers)
  -> typed intents
  -> EditorWorkspaceSession transaction
       clone Accepted -> Candidate
       Apply -> Normalize + NodeId remap -> Validate
       remap Scene anchors + RecoveryAnchor
       Evaluate Scene Policy -> Solve exact geometry
       PreparedProposal
  -> atomic accepted-state commit
  -> editor_workspace.json atomic persistence
```

正式 Editor 不经过 `EditorSceneWorkspaceDocking`、`EditorPaneRuntime`、`EditorWorkspaceRuntime` 或
`DguiDockRuntime`。

数据流总图以 `editor-workspace-runtime.md` §1.1 为准：Registry 只读可查；Session 独占可变布局；
Policy / Geometry 是 Session 内部纯函数；DGUI Dock View 只绘制并回传 Intent。

Layout Ops 只对 Session 已克隆的 Candidate 执行 Apply。Clone、Normalize、Validate、Policy、Geometry、
PreparedProposal 和 Commit 的编排权全部属于 Session；任何单项 operation 都不得自行完成其中任一步。

## 2. 永久红线

- 一个 Session 是唯一可变布局 owner。
- 产品模型只有 ViewportLeaf、PaneGroup、BinarySplit。
- Tab 直接保存 StableKey；当前产品范围内每个 StableKey 单实例。
- PRD 约束只进 Scene Policy，不进 Layout Core 或 Pane Descriptor。
- Layout Ops 只 Apply 到调用方提供的 Candidate，不 clone、不 normalize、不 validate、不 commit。
- Normalize 必须返回 source `NodeId` 到 normalized `NodeId` 的 remap；它只描述结构身份变化，不接触
  `SceneWorkspaceAnchors`、`RecoveryAnchor` 或具体 Pane 语义。
- Session 必须在 Normalize 后先 Validate structure，再在同一事务中用 remap 更新 Candidate 对应的
  Scene anchors 与 RecoveryAnchor，然后执行 Policy 和 Geometry；任一步失败都丢弃整个 Candidate。
- DGUI 只画和 hit-test，不拥有、捕获或反写产品 topology。
- Preview 和 Commit 使用同一个 PreparedProposal。
- 持久化只有 `editor_workspace.json` 产品状态；格式版本只存在于 JSON schema 字段中。
- 不保存 Region、WorkspaceKind、runtime/native/DGUI ID、DockNode、ini 或 blob。
- Tool Station 不建模成普通 Pane。
- M4 前正式 Editor 保持 `MultiViewportPolicy::Disabled`。
- 不建立第二套 native window/presentation service。
- Frozen Registry 的纯合同可以先实现，但正式 built-in 注册、Workbench ownership 和 Window menu 读取只能
  在唯一原子 Cutover 中一起切换；禁止提前接入当前 Dock。

## 3. 当前代码处置表

### 保留并清理

- `editor_pane_registry.*`
- `editor_pane_identity.*`
- `editor_pane_provider.h`
- `editor_pane_context.h`
- Pane surface、projector、theme

Registry 清理目标：Descriptor 只剩 StableKey、显示信息、category、capabilities、size contract 和
Provider；删除 Region、Workspace、DefaultPlacement、DGUI identity、Instance identity 和 multiplicity。

### 新写或整份重写

- `editor_workspace_state.*`
- `editor_workspace_layout_ops.*`
- `editor_scene_workspace_policy.*`
- `editor_workspace_geometry.*`
- `editor_workspace_session.*`
- `editor_workspace_intent.h`
- `editor_scene_pane_keys.h`
- `editor_scene_pane_providers.*`
- `editor_scene_workspace_state.h`
- `editor_scene_workspace_layout_defaults.*`
- `editor_workspace_codec.*`
- `editor_scene_product_units.*`
- `editor_product_surface.*`

### Cutover 同批删除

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
- 上述类型对应的旧测试和 CMake 条目

`DguiDockRuntime` 只从正式 Editor 断开；其他消费者存在时不顺手删除 engine 设施。

## 4. 批次顺序

每批只做本节列出的事。前一 Gate 不通过，不进入下一批。

### EW-R0：边界锁和测试骨架

目标：先让错误架构无法重新进入新 public/app-private state headers。

工作：

1. 增加 source-boundary 检查，目标文件禁止出现 Region、DguiDock、DockNode、NativeHost、Blob。
2. 建立新 pure-core 测试 target/file 列表，不复制旧 runtime 测试。
3. 记录旧文件删除清单和 CMake 引用；不改正式产品路径。

Gate：边界测试在当前旧 header 上按预期 RED；测试原因必须是命中被禁类型，而不是脚本错误。

### EW-R1：冻结 Pane Registry 合同

目标：完成 Pane 元数据与冻结生命周期的独立合同，不宣称正式产品路径已经接入。

工作：

1. Descriptor 收敛到 StableKey、title/icon、category、capabilities、size contract、provider。
2. Descriptor 删除 TypeId、Instance GUID、Multiplicity、Region、Workspace、DefaultPlacement 和 DGUI
   identity。
3. `RegisterPane`、`Freeze`、只读查询和 Freeze 后拒绝注册的合同可由 pure tests 独立证明。
4. 本阶段不把 Frozen Registry 接入当前 Dock、Workbench 或 Window menu，不建立第二条正式 Pane 来源。

Gate：重复 key、非法 capability/size、Freeze 后注册、Provider 缺失和只读查询测试通过。该 Gate 只表示
Registry contract 完成；built-in 启动注册、恰好 Freeze 一次、Workbench ownership 和 Window menu 正式
读取必须到 EW-R6 才能宣称产品闭环。

### EW-R2：纯二叉产品树

目标：建立不依赖 DGUI、platform 和产品特例的 State + Layout Ops。

工作：

1. 实现 NodeArena、ViewportLeaf、PaneGroup、BinarySplit、primaryRoot、floatingRoots。
2. 实现 StableKey singleton、父子关系、root、cycle、orphan、active Tab 验证。
3. 实现 Tab activate/reorder/transfer、PaneGroup merge、binary split 与通用结构 Apply 操作。
4. 所有 Layout Ops 只修改 Session 已克隆的 Candidate；禁止 operation 内部 clone、normalize、validate 或
   commit。operation 失败后的 Candidate 由 Session 丢弃，不能替换 Accepted。
5. Normalize 负责空组/空分支折叠、单子树提升、同轴 split 规范化和 Arena 压缩，并返回完整
   source `NodeId` -> normalized `NodeId` remap。被删除且无保留代表的 source node 必须明确不可解析。
6. remap 只表达 Layout Core 的结构身份变化；Scene anchors 与 RecoveryAnchor 的原子迁移属于 Session。
7. 一次 Dock 只创建一个 BinarySplit；拒绝 N 叉模型和自嵌套。
8. Close/Show 的产品语义、隐藏状态和恢复链不属于 Layout Core；本阶段只提供后续事务所需的通用结构能力。

Gate：pure unit tests 覆盖合法树、每条非法状态、移动不复制、空组折叠、同轴规范化、Normalize 幂等、
remap 对保留/折叠/删除节点的行为，以及成功 operation 留给 Session 统一 Normalize 的 Candidate 状态。
代码审查必须证明 Layout Ops 内没有 Candidate clone、Normalize、Validate 或 Accepted commit。

### EW-R3：Scene 默认布局、Policy 与 Geometry

目标：把产品规则和结构能力分开，并让 Preview 可精确求解。

工作：

1. 默认 builder 用调用方提供的 typed StableKey map 构造 Scene 默认二叉树与 anchors；正式 key 值仍由
   EW-R6 的 built-in 注册单点提供。初始 split ratio 根据当前 Workspace 尺寸、Pane ideal/usable size
   contract、Viewport/Tool Station 可用下限和 splitter 厚度计算，Pane 取得理想尺寸后剩余空间归
   Viewport，无法满足可用下限时明确失败。
2. Scene Policy 按同一个纯函数边界逐项收口：先实现普通 Pane 的 category、typed target scope、
   顶部禁停、方向、capability 与 remapped anchors 校验；再实现只依赖 Candidate、anchors 和 Registry
   的 Bottom Strip 拓扑规则与每棵树八层 Split 硬上限；Tool Station 规则等待其 typed state，尺寸规则
   等待 Geometry 输入。各项都不得修改 Candidate 或把规则下沉到 Layout Core / Pane Descriptor。
3. Geometry Solver 先由 `SolveWorkspaceTreeGeometry` 对调用方给定的 root rect 做纯二叉树平铺，
   字段级输出 leaf/group/split 与 splitter 的精确逻辑矩形；再由 `SolveWorkspaceGeometry` 在同一个
   owner 内组合尺寸合同、Tool Station、产品范围和最小尺寸。树平铺核心不依赖 DGUI，不读取或修改
   Policy、Session、anchors 与 Candidate。
4. Geometry 输出无状态 Workspace、main work area、Viewport 和 leaf rect；对 Policy 已批准的 typed
   targets 求解固定槽位：普通叶子使用中心距 `44` logical px 的固定局部十字，Viewport 复用左、右、下
   槽位。main work area / Workspace target geometry 只供内部 Show、Reset、Recovery 和默认布局命令使用，
   普通 Pane / Group 指针拖动不消费边界走廊。每个 target 输出固定 `32 x 32` logical px visible
   rect 和同中心 `40 x 40` logical px hit rect，相邻 hit rect 最小空隙为 `4` logical px；不得缩小、夹紧
   或重排，集合无法完整容纳或 hit rect 重叠时整组安全缺席。本项不实现任何正式 Editor 画法。
5. 首先收口单 Pane 的方向 Split proposal：Geometry 使用上一帧已求解目标范围、双方 usable minimum
   与 splitter 厚度求出局部 `50/50` Split 参数；目标叶子过窄时，Session 在 Candidate 中只移动最近
   同轴祖先分隔线，为局部等分腾出空间。Layout Ops 应用后返回新 PaneGroup / Split 节点，Session 在
   Normalize 后通过 remap 解析移动 PaneGroup。只有完整 Candidate 通过 Apply、
   Normalize、Structure Validate、Scene Policy 与 Geometry 后，才以该 PaneGroup 在 Candidate Geometry
   中的最终矩形作为精确 PreviewRect。Preview 与 Commit 必须使用同一个 Candidate。Tab 插入、Group
   Drag 与完整浮动树停靠需要各自的 typed operation 数据，按 EW-R7 顺序实施，不在本项伪造近似矩形。
6. Policy 和 Geometry 接收由 Session remap 后的 Candidate anchors；不得自行修复 NodeId 或重建布局。

Gate：PRD 中关键 ASCII 布局逐一成为 policy/geometry 表驱动测试；覆盖内部 typed target、普通宿主
顶部缺席、visible/hit rect 分离和 DPI 逻辑尺寸；同一 Candidate 的 preview 和 committed
geometry 字段级一致。

### EW-R4：Session 事务

目标：建立唯一可变 owner。

状态：纯核心与自动 Gate 已完成；正式 Editor 的可见 Dock View 和产品接线仍分别属于 EW-R5、EW-R6，
因此不得把本项完成写成产品 Dock 已切换。

工作：

1. Session 拥有 Accepted + Interaction、anchors、Tool Station、hidden、revision、dirty；
   `RecoveryAnchor` 只存在于 Session-owned hidden state。
   - 首先建立 `EditorWorkspaceAcceptedState` 原子产品值；`revision`、dirty 和 Interaction 不进入该值。
   - `floatingRoots` 同时保存 root NodeId 与 Duct 逻辑矩形，禁止由 Window Host 补第二份产品位置。
   - Tool Station placement 使用 docked/floating typed variant；状态只保存 placement、可见性和 Context
     Deck 展开状态。
   - Docked hidden Pane 保存有序 Tab/Split recovery candidates；完整 floating tree 隐藏时使用
     Session-owned 共享 recovery group blueprint，Pane 只保存 group identity。
   - Scene anchors 和共享 recovery group 的当前可见 root 是必需引用；无法 remap 时取消事务。单个
     recovery candidate 是可选 fallback，无法 remap 时删除，全部失效后回产品默认位置。
2. Interaction 持有 Pane pointer gesture 与当前 PreparedProposal。Dragging 每帧直接命中同类 PaneLeaf
   或 Viewport；跨类 Pane、Tool Station、工作区空白和窗口边缘返回无宿主。宿主变化立即清除旧 target
   highlight / Preview；普通 Pane / Group 手势不保存候选范围、激活范围、等待时间或滞回。
3. Intent 流程固定为 clone Accepted、Apply 到 Candidate、Normalize 并取得 NodeId remap、Validate
   structure、原子 remap Candidate 的 Scene anchors 与 RecoveryAnchor、Policy、Geometry、
   PreparedProposal。
4. Layout Ops 不得代替 Session 执行上述编排；Session 不把 Candidate 可变引用暴露给 Composer、DGUI、
   Persistence 或 Window Host。
5. remap 无法解析任何必需 anchor、stale revision、目标消失、尺寸变化或 Provider 不可用时取消，不修改
   Accepted、accepted anchors、hidden state 或 revision。
6. Commit 原子替换 Layout、anchors、hidden state 和 interaction outcome，revision + 1，dirty = true。

`mainWorkAreaRoot` 的正式语义是 Viewport 拥有的内容子树。Viewport Split 成功时 Session 将其 remap 到
新 Split；Show、Reset、Recovery 和默认布局等内部命令可以用它定位。普通指针拖动不提供
main-work-area / workspace 外层 Split。Docked Tool Station 只从该子树左右预留空间，右侧 Panel 与
Bottom Strip 不属于这次预留。

Gate：每个事务步骤的失败注入都证明完整 Accepted state 与 revision 不变；Normalize 重编号和分支折叠测试
证明 Scene anchors、RecoveryAnchor 与 Layout 在同一次提交中迁移；成功提交只增加一次 revision。

### EW-R5：Immediate Dock View

目标：使用 DGUI primitives 表达产品树，不使用 DGUI native Dock topology。

状态：纯核心与自动 Gate 已完成；Composer 已能表达 Tab 激活、单 Pane Dock、二叉产品树 splitter
resize、target 和 preview，但正式 Editor 仍保持原路径。产品接线与人工交互验收只在 EW-R6 的一次性
Cutover 中进行。

工作：

1. Composer 绘制单/多 Tab strip、active state、二叉产品树 splitter、target 和 preview。
2. Provider 只获得自己的 content rect 和 pane context。
3. Tab 激活、单 Pane Dock 和二叉产品树 splitter resize 只产生 typed intent；Session 通过同一原子事务
   边界执行命令或 Dock proposal。Group Drag 与 Tool Station 重新停靠需要各自完整产品合同，留在
   EW-R7，不在本阶段伪造。
4. 本阶段冻结 `ComposeEditorWorkspaceFrame` 的 snapshot / geometry / feedback 输入与 typed intent 输出
   合同；正式 `EditorProductSurface` 每帧 snapshot、compose、收集 intent 并交 Session 的唯一接线，
   只在 EW-R6 的一次性 Cutover 中启用，不建立并行产品路径。

Gate：focused UI tests 验证 hit target/intent；代码边界检查证明正式 composer 没有 DockNode、DockBuilder、
DguiDockRuntime 或 topology capture。

### EW-R6：一次正式 Cutover + Editor Workspace 持久化

目标：默认 Editor 只剩新路径，旧实现当批消失。

状态：Cutover 已进入提交历史：Workbench、ProductSurface、Window 菜单与 persistence 已共同切换，
旧 owner、旧测试和 CMake 条目已删除。提交 `0d194418` 是本轮交互重设计的代码基线；其自动证据不能
替代后续逐阶段人工交互验收。

#### R6-A0 当前仓库事实

- `EditorWorkbench` 注册五个 built-in Pane、Freeze 一次，并拥有唯一 Frozen Registry 与 Session。
- `EditorProductSurface` 从 Session Accepted 求解 Geometry，绘制 Viewport / Tool Station，并调用
  `ComposeEditorWorkspaceFrame`；五个 Provider 通过 borrowed typed frame slot 绘制和收集 intent。
- Window 菜单只从 Frozen Registry 与 Session Accepted 投影 StableKey、标题、分组和可见状态；
  Close / Show / Reset 只走 Session typed command，Reset 先经过确认 modal。
- 正式持久化路径是项目级 `editor_workspace.json`；坏文件保留并记录诊断，Workbench 构造确定性默认
  Session。DPI rebuild 保留同一个 Session，只按新尺寸重求 Geometry。
- 旧 Region、Pane/Workspace Runtime、旧 docking owner、旧 persistence、相关测试和 CMake 条目已删除；
  正式 `editor-app` 对 DGUI native Dock topology 零引用。
- R6 Cutover 已进入提交历史，后续 EW-R7 的 Reset、Tab Gesture、Split、Merge 与 Bottom Strip span
  都在这条唯一产品路径上继续实现和验证。自动测试数量以当前 `ctest` 输出为准，不在计划中保留会漂移的
  固定计数；后续可见能力仍须按 EW-R7 各自的人工 Gate 单独验收。

#### R6-A0 唯一入口与 owner

```text
EditorWorkbench::Initialize
  -> initialize domain/project owners
  -> resolve initial product Workspace rect
  -> RegisterEditorScenePanes(EditorPaneRegistry, EditorScenePaneFrameContext)
  -> any already-assembled startup pane modules register before Freeze
  -> Freeze exactly once
  -> load editor_workspace.json or build deterministic default
  -> create the only EditorWorkspaceSession
  -> create topology-free EditorProductSurface

every product frame
  EditorWorkbench-owned Frozen Registry + Session
    -> EditorProductSurface snapshot + SolveWorkspaceGeometry
    -> draw Viewport / Tool Station product units
    -> ComposeEditorWorkspaceFrame
    -> built-in Pane Providers draw their own content rect
    -> finalized frame commits typed Pane intents and Workspace intents
    -> Session is the only layout mutation boundary
```

`EditorWorkbench::Impl` 的成员销毁顺序必须保证 Pane frame context 先构造、后析构；Frozen Registry 中的
Provider 可以借用该 context，但不能借用 `EditorProductSurface::Impl`、Session Candidate 或 native
topology。`EditorProductSurface` 只接收 Registry / Session 引用，不拥有或复制它们。

#### R6-A0 built-in Provider 合同

1. 新增 `editor_scene_pane_providers.*`，注册五个普通 Pane：
   - `scene.hierarchy`：Panel；
   - `scene.inspector`：Panel；
   - `scene.asset_browser`：Utility；
   - `scene.console`：Utility；
   - `scene.output_log`：Utility。
2. Viewport 是唯一 `ViewportLeaf`，不进入 Registry、Window 菜单或 Close/Show；Tool Station 也是树外产品
   单元，不伪装成 Pane。
3. `EditorScenePaneFrameContext` 是 Workbench-owned 的借用型帧交换边界。ProductSurface 在 Draw 前安装
   当前帧 projection、service、产品 UI state 和 typed intent collector，在 Commit / Abort 后清空；它不
   保存布局、Provider 业务状态或第二份 pending topology。
4. built-in Provider 只读取自己的 typed slot，调用现有 Pane surface，并把 surface 返回的 typed intent
   追加到 ProductSurface 当前 pending frame。Draw 阶段不得执行 domain mutation；Provider/Composer 失败
   时丢弃整帧 pending Pane / Workspace intents。
5. 不增加 `void*`、`std::any`、ServiceLocator、通用 callback command、PaneKind switch 或新的中央 Pane
   intent variant。当前没有真实启动插件消费者，因此 R6 不伪造 plugin ABI、hot unload 或运行期注册
   管理器；树内启动模块仍可在同一 mutable Registry 上调用既有 `RegisterPane`，Freeze 后一律拒绝。
   非内建 Pane 在默认 Candidate 中一律进入 hidden state，只能通过 `ShowPane` 和 category fallback 首次
   进入可见树。

#### R6-A0 Workspace 命令合同

1. Window 菜单 item identity 从 `EditorPaneInstanceId` 改为 `EditorPaneStableKey`；分组和标题只读 Frozen
   Registry，勾选状态只读 Session Accepted 的 visible / hidden 单实例事实，并保持冻结注册顺序。
2. Close、Show、Reset 都是普通 typed command：携带 base revision，由 Session clone Accepted、Apply、
   Normalize、Validate、原子 remap anchors / recovery、Policy、Geometry 后一次 Commit。任一步失败都保持
   Accepted、revision 与 dirty 不变。
3. `ClosePane` 只允许具有 Close capability 的普通 Pane；它从可见树移除 Pane、记录有序 typed recovery
   candidates 并进入 hidden state，再立即规范化空 Tab / Split。Window 菜单取消勾选使用该命令；Viewport
   和 Tool Station 不走该命令。
4. Show 优先使用当前仍合法的 recovery candidates；全部失效后使用 Scene 默认落位：内建
   Hierarchy / Inspector 恢复右侧 Panel 关系，内建 Utility 恢复 Bottom Strip Tab 顺序；未知启动 Pane
   只按 category fallback，Panel 在 Workspace 右侧创建合法独立 PaneGroup，Utility 在 main work area
   底部创建合法独立 PaneGroup。fallback 仍须满足 capability、Policy 和 usable minimum，失败时继续
   hidden，不静默改投其他位置。
5. Reset 使用 `BuildDefaultSceneWorkspaceLayout` 一次构造完整 Candidate，保留 Pane 自身业务/UI 状态，
   默认 Pane 恢复默认可见性，非默认启动 Pane 保持 hidden；确认 modal 的 Reset 成功后才提交。Reset 不
   复用 Close/Show recovery，也不分步骤改树。
6. R6 不实现 Group Drag、Tab reorder/merge、Bottom Strip collapse、Tool Station redock 或 native
   floating；普通 Pane 交互属于 R7，Tool Station redock 和 native floating 继续延后。Window 菜单、
   Tab 激活、splitter resize 与已实现的单 Pane Dock 必须在 Cutover 后走同一个 Session。

#### R6-A0 Editor Workspace 持久化合同

1. 项目级用户文件名固定为 `editor_workspace.json`，JSON 内部 schema version 为整数 `3`；旧
   `workspace_layout.duct` 不读取、不迁移、不改写，Git 和用户磁盘上的旧文件都不是新 codec 的输入。
2. JSON 顶层固定为 schema literal `duct.editor.workspace.layout`、整数 version `3` 和单个 Accepted
   product state。节点使用 codec-local 引用重建 NodeArena；不得序列化运行时 `EditorWorkspaceNodeId`
   数值、DGUI/native/runtime ID 或 blob。
3. codec 保存 primary/floating 产品树、StableKey tabs/active、axis/ratio、Scene anchors、Tool Station、
   hidden recovery、`floatingRoots[].logicalRect` 和 Tool Station floating placement 的逻辑矩形；不保存
   Interaction、revision、dirty、求解后的 Geometry 或 Provider 状态。
4. decode 顺序固定为 parse schema -> rebuild nodes/local references -> resolve Registry StableKey -> Validate
   Accepted -> Validate Scene Policy -> Solve current Geometry。未知 version、损坏树、重复/缺失 key 或尺寸
   不可解都返回明确诊断，保留原文件并由 Workbench 构造确定性默认 Session；codec 自身不做 fallback。
5. missing file 是首次使用，直接构造默认布局；路径查询/读取失败与内容拒绝必须记录诊断后使用默认，
   但 Registry Freeze 或默认布局构造失败必须阻止进入 Workspace，不能启动空壳。
6. Session 暴露带 revision 的 persistence snapshot 和成功确认；只有同 revision 的 atomic write 成功后
   才清 dirty。写失败或写入期间 revision 已前进时保留 dirty，并沿现有显式日志/错误路径报告。
7. 新状态与 DGUI generation 无关。删除 Workbench / RenderPath 的布局 Capture / Restore DPI 路径；UI
   rebuild 保留同一个 Session，下一帧只根据新 Workspace rect、UI scale 和 size tier 重求 Geometry。

#### R6-A0 Cutover 实施顺序

1. 先写 RED：built-in 注册顺序、Freeze exactly once、Provider failure frame abort、StableKey Window menu、
   Close/Show/Reset 原子性、`editor_workspace.json` round-trip/rejection、DPI rebuild Session identity、旧符号边界；用
   test-only Panel / Utility Provider 证明冻结前注册、默认 hidden、`ShowPane` category fallback，不把测试
   Provider 接入产品启动路径。
2. 抽出 ProductSurface 与 Workbench 共用的纯 product layout geometry，移除默认布局尺寸的重复来源。
3. 实现 built-in Provider + frame context，再让 Workbench 在既有 Workspace startup gate 内完成注册、Freeze、
   load/default 和 Session 构造；不新增 startup gate 数量或第二个 composition root。
4. ProductSurface 一次切到新 composer/session，同时接回 Viewport、Tool Station、五个 Pane 的真实
   projection/intent dispatch；Provider 不可用继续走现有显式 unavailable surface。
5. Window 菜单与 Session 命令同批切 StableKey；实现 Reset confirmation 和默认 Candidate。
6. 整份重写 persistence 与项目文件名，删除 DPI 布局快照路径。
7. 删除 §3 旧文件、旧 composer owner、旧 frame pane identity、旧测试和 CMake 条目；保留仍由其他
   独立消费者使用的 engine DGUI 设施。
8. 自动 Gate 全绿后启动正式 `duct_editor`，由用户人工验证产品布局、Pane Tab 和 unavailable
   content 激活。Dock target/preview、Group Drag、隐藏/显示、Reset、重启恢复和 DPI 在 EW-R7 分批
   实现并分别验收；视觉 Gate 通过后提交唯一产品所有权路径。

同一个 coherent change 必须完成：

1. 启动模块完成 built-in 与当前真实存在的启动 Pane 注册，并恰好 Freeze 一次；当前没有启动插件消费
   者时不得创建占位 plugin manager。任何注册或 Freeze 失败都阻止进入 Workspace。
2. `EditorWorkbench` 同时接管唯一 Frozen Registry 与唯一 EditorWorkspaceSession ownership。
3. Window menu 在同一 Cutover 中改为只从 Frozen Registry 查询可显示 Pane；不得先接到当前 Dock。
4. 正式 `EditorProductSurface` 切到新 composer/session。
5. `editor_workspace.json` codec、原子写、未知/损坏 schema 拒绝并构造默认布局。
6. Close / Show / Reset 进入 Session 原子命令，Window 菜单只使用 StableKey + Frozen Registry。
7. 删除 §3 的全部旧 runtime/model/preset/region/shell/window-host 文件及旧测试。
8. 删除正式 Editor 对 `DguiDockRuntime` 的所有调用和 CMake 引用。

禁止拆成 Frozen Registry 已接旧 Dock、Window menu 双读、Workbench 双 owner、新路径已接入但旧 owner 暂留
或旧路径仍可回退的中间提交。

Gate：`duct_editor` 构建；focused tests；built-in 注册顺序和 Freeze exactly once 的真实启动路径测试；
Workbench、Window menu、ProductSurface 均只有新 owner；旧符号零引用；正式启动、Tab、Split、隐藏/显示、
重启恢复人工验收。

### EW-R7：产品交互补齐

目标：在唯一架构上补完已批准的主窗口 Dock 行为。每次只交付一个用户可以独立判断的可见能力，
自动 Gate 通过后必须停下等待人工验收；用户没有明确说“通过”，不得提交该阶段，也不得开始下一阶段。

#### 当前仓库事实

- 当前已提交基线为 `codex/editor-ui-preview@7f34f7d9`；R7 从 `0d194418` 开始的重设计提交均保留在同一
  产品路径上，没有新建第二套 Dock owner。
- Pane Tab 交互已经由 Session-owned `Pressed / Dragging / Commit / Cancel` 手势负责；inactive Tab 可以在
  同一手势中点击激活或越过阈值开始拖动。Composer 绘制 Ghost、插入占位和精确 destination index。
- 同组重排、跨 PaneGroup 精确插入与中心合并已经使用同一 Candidate transaction；源组折叠、Tab 顺序和
  active Pane 由 Normalize 与 Session 原子提交维护。
- 局部方向 Split 已支持切命中叶子。2026-08-27 起拖动手势不再做同轴三等分重排；后续以切命中叶子
  与统一尺寸尺子为准，见 `editor-workspace-dock-cut-spec.md`。
- Bottom Strip Accepted state 已使用 `root + horizontal span`，并通过独立 Span Grip / Span Gesture 发布
  `[V]`、`[L + V]`、`[V + R]`、`[L + V + R]` 四个固定 Target；schema version `3` 保存该状态以及
  Bottom Strip 的收起状态和记忆高度。
- Reset、Tab drag/reorder、Local Split、Tab merge、Bottom Strip span、Tab Group Drag 和 Bottom Strip
  收起/展开已进入提交历史。外层左右已接到手势但未单独收口。尚未开始的能力是默认位置恢复；不得把
  该项写成当前已实现能力。下一刀不是默认位置恢复。

因此 R7 不是继续扩大现有单 Pane Dock，而是按下面顺序替换其交互合同。保留 BinarySplit、Registry、
Workbench、Session 唯一 owner、Policy、Geometry 和 persistence 边界。

#### R7 执行协议

1. 每阶段开始前重新核对本计划、产品逻辑合同和架构 SVG；冲突时以 SVG 和最新产品裁决为准。
2. 每阶段只修改该阶段列出的产品路径、测试和必要文档，不顺手实现后续能力。
3. 实现完成后先运行 focused tests、`duct_editor` build 和 `git diff --check`，再启动正式 Editor。
4. 向用户提供该阶段的固定手测清单并停下。不得用自动测试代替人工交互结论。
5. 用户明确通过后，只提交该阶段文件；提交完成后才能讨论下一阶段。
6. 用户判定失败时，只修当前阶段或整体撤回当前阶段，不跨阶段打补丁。
7. 生产代码、测试、注释和诊断只使用领域命名，不出现 R7、阶段号、批次号、`V1/V2`、`New/Old`、
   `Legacy/Compat` 或被拒方案的否定式命名。

#### 阶段文件边界

| 可见阶段 | 主要产品文件 | 主要自动 Gate |
|---|---|---|
| Reset Layout | `editor_product_surface.cpp`、既有 modal/DGUI popup owner | `duct_test_editor_widgets`、`duct_test_editor_workspace_product_path`、`duct_test_editor_workspace_session` |
| Tab drag/reorder | `duct_pane_tab_strip.*`、`editor_workspace_intent.h`、`editor_workspace_composition.*`、`editor_workspace_feedback.h`、`editor_workspace_session.*` | `duct_test_editor_widgets`、`duct_test_editor_workspace_composition`、`duct_test_editor_workspace_session`、`duct_test_editor_workspace_product_path` |
| Local Split | `editor_workspace_layout_ops.*`、`editor_scene_workspace_policy.*`、`editor_workspace_geometry.*`、`editor_workspace_session.*`、`editor_workspace_composition.*` | `duct_test_editor_workspace_layout_ops`、`duct_test_editor_scene_workspace_policy`、`duct_test_editor_workspace_geometry`、`duct_test_editor_workspace_session`、`duct_test_editor_workspace_product_path` |
| Tab merge | `duct_pane_tab_strip.*`、`editor_workspace_intent.h`、`editor_workspace_session.*`、`editor_workspace_composition.*` | `duct_test_editor_workspace_layout_ops`、`duct_test_editor_workspace_session`、`duct_test_editor_workspace_composition`、`duct_test_editor_workspace_product_path` |
| Bottom span | `editor_scene_workspace_state.h`、`editor_workspace_accepted_state.*`、`editor_scene_workspace_layout_defaults.*`、`editor_scene_workspace_policy.*`、`editor_workspace_geometry.*`、`editor_workspace_session.*`、`editor_workspace_codec.*` | state、accepted-state、defaults、policy、geometry、session、codec 与 product-path 对应 focused targets |
| Group Drag | 已通过的 Tab drag/target/preview 文件，加 `duct_pane_tab_strip.*` 的 Group 入口 | widgets、layout-ops、session、composition、product-path focused targets |
| Bottom collapse | Accepted state、Policy、Geometry、Session、Codec 与 Bottom Strip 产品绘制 owner | accepted-state、policy、geometry、session、codec、product-path focused targets |
| Default return | Session、默认布局 builder、Window/Pane command 接线、Codec | defaults、session、codec、product-path focused targets |

表中未列出的文件默认不动。实现时若必须越界，先停下说明真实依赖，不得把范围扩大藏在阶段提交里。

#### Reset Layout 恢复能力

**用户获得什么**：Window 菜单中的 Reset 和 Cancel 可以重复使用；Reset 只恢复 Workspace 排版，失败
不会中断 Editor 帧。

**实现范围**：

- 修正 Reset modal 的几何所有权，弹窗第一帧不得从未稳定的 native window rect 构造空区域；
- 保持 `DuctStructuredModal` 的严格非空几何合同，不在 widget 内增加静默 fallback；
- Reset 继续一次构造完整 Candidate，并由 Session 原子提交；
- 不修改任何 Dock drag、target、preview、Tab 或 Tool Station 行为。

**自动 Gate**：modal 首帧、重复打开、Cancel、Reset、失败保持 Accepted/revision 的 focused tests。

**人工 Gate**：连续执行 Cancel、Reset、再次 Reset；Editor 不报错，默认布局准确恢复，Pane 内容状态不被清空。

#### 单 Pane 拖动、Ghost 与同组排序

**用户获得什么**：点击任何 Tab 仍只激活；移动超过统一阈值后才开始拖动；拖动期间始终有 Ghost；
同一 Tab Strip 内可以按准确插入槽调整顺序。

**实现范围**：

- 用 Session-owned `Idle -> Pressed -> Dragging -> Commit/Cancel` 状态机替换“按下 active Tab 立即 Dock”；
- inactive Tab 同样可以在一次手势中开始拖动，未越过阈值的 release 才提交 activation；
- Ghost 复用已批准 Pane Tab 的图标、字体、紧凑宽度和上圆角视觉，使用低透明度并与 pointer 保持偏移；
- `DuctPaneTabStrip` 输出稳定 press/hold/release 与 insertion geometry，Composer 只翻译 typed intent；
- Session 使用现有 `MoveEditorWorkspacePaneTab` 对同组 Candidate 排序，Preview 显示原位置占位和准确插入槽；
- 拖出当前 Tab Strip、release 到无有效目标或按 Esc 时无声取消；本阶段不显示外部 Dock Target。

**自动 Gate**：click 不误拖、阈值、任意 Tab drag、每个插入索引、无变化取消、Esc、stale revision、
source order 在 Preview 前不改变。

**人工 Gate**：逐个点击三个 Utility Tab；拖动但不越阈值；把第一个移到中间/末尾、最后一个移到开头；
拖出 Strip 后取消。Ghost、占位、插入槽和最终顺序必须一致。

#### 局部 Split

**用户获得什么**：从同一 Group 拆出 Pane 时对半切开所指的那一格。目标格偏窄但 Workspace 仍有
可用空间时，Editor 自动移动最近的同轴外部分隔线，不要求用户先手动把目标格拉宽。三个并排通过再次
切开当前格得到，不重排已有同轴兄弟。

**实现范围**：

- 产品持久状态仍只写 `BinarySplit`；局部 Split 的新节点固定使用 `50/50`；
- 当前叶子无法直接容纳两个合法半区时，Candidate 只允许调整最近同轴祖先比例，并保留相邻子树的
  usable minimum；没有可行 Candidate 时该方向目标缺席；
- T 形布局只切分命中的叶子，不重排外层兄弟；同轴情况下也必须保留这次局部分割的产品边界；
- `EditorWorkspaceDockPreviewGeometry` 输出扩张后的受影响矩形和最终局部等分结果；Preview 与 Commit
  使用同一个 Prepared Candidate；
- 不按“未来可能继续 Split”提前预留空间，不接受近似 Preview。

**自动 Gate**：横向/纵向二等分、窄叶子自动让位、T 形局部不影响外层、无可行空间时目标缺席、
Preview 等于 Commit，以及连续操作后的 Normalize/anchors/Pane singleton 不变量。

**人工 Gate**：完成两个并排、三个并排、两个上下、三个上下、左右各一种 T 形和三种横向顺序；每次
Preview 与放手结果一致。该阶段结束时使用已经通过的 Reset 恢复默认布局，不要求尚未实施的中心合并。

#### 跨 PaneGroup 的 Tab 合并与插入

**用户获得什么**：拆开的 Pane 可以拖回另一个兼容 PaneGroup，并插入鼠标指定的左、中、右位置；
不再固定追加到末尾。

**实现范围**：

- 增加带明确 destination index 的 typed Tab insertion proposal；
- 中心 Target 和直接命中 Tab Strip 使用同一个 insertion contract；
- PreparedProposal 输出未来 Tab Strip 的准确插入槽，Commit 使用同一个 Candidate；
- Utility 与 Panel 跨类目标继续缺席；本阶段不增加新的方向 Split 语义。

**自动 Gate**：单 Tab/多 Tab 目标的所有插入位置、跨类拒绝、源空组折叠、反向合并、Preview=Commit。

**人工 Gate**：先使用已经通过的局部 Split 建立两个或三个独立组，再把 Console、Output 反复合并到
Asset Browser 前/中/后；顺序、active Tab、内容和布局不能丢失，最后应能恢复单一 Tab Group。

#### Bottom Strip 四范围一次拖动

**用户获得什么**：拖动 Bottom Strip 专用 Grip，一次直接选择 `[V]`、`[L + V]`、`[V + R]` 或
`[L + V + R]`，不需要二次修正；Pane Tab 的重排、合并和 Split 语义保持不变。

**实现范围**：

- 将 Bottom Strip anchor 收敛为 `root + horizontal span`；span 的左右边界分别在 Workspace 与 Viewport
  语义边界中选择，恰好产生四种连续范围；
- 增加与 Pane Tab Gesture 互斥的 Session-owned Bottom Strip Span Gesture；唯一入口是 Bottom Strip
  专用 Grip，payload 始终是 `bottomStrip.root` 所代表的完整子树，不得复用 Pane Tab 或 Group Drag payload；
- 原地持续按住 `250 ms` 或超过统一拖动阈值后立即发布四个离散范围 Target；真实帧时间由正式产品路径
  传入并只由 Session-owned Span Gesture 累计，不复用普通 Pane / Group 的直接宿主判定或 release
  位置猜测；目标组在 Drag 内保持稳定并限制在 Workspace 内；
- Session 必须先从 Accepted clone 出 Candidate，移除 drag payload、Normalize，再按目标 span 重组
  primary BinarySplit；span 不是 Geometry 的节点矩形覆盖指令；
- Geometry 组合普通二叉树与固定 Tool Station，求出四种最终矩形；Tool Station placement 本阶段不变；
- Scene Policy 验证 span 连续、包含 Viewport、Utility-only、贴住底边并满足尺寸合同；
- 四个选择都由同一次 Drag 中的离散 Target 产生完整 PreparedProposal，不能在 release 时猜测范围；
- codec 同步保存 span；不增加旧形状兼容读取或第二份布局状态。

**视觉前置 Gate**：Bottom Strip Grip、四个离散 Target 的排列与内部范围图形必须先写入
`docs/reference/editor-ui/control-catalog.md` 并由用户批准；未经批准不得实现本阶段可见 UI。

**自动 Gate**：四种 span 的结构、几何、Policy、Preview=Commit、round-trip、坏 span 拒绝和 Pane singleton。

**人工 Gate**：从同一个 Bottom Strip Grip 一次拖动分别完成四种底部结果；每种结果中内部 Tab 顺序、
active Pane 和 Split 结构保持不变。随后 Reset、重启恢复、再次拖动回默认 `[L + V]`，Tool Station 与
右侧 Panel 的延伸关系必须与 Preview 一致。Pane Tab 重排、合并和局部 Split 必须继续通过既有人工 Gate。

#### Tab Group Drag

**用户获得什么**：两个或以上 Tab 合并时显示已批准的 Group Drag 入口；拖动整组保留 Tab 顺序和 active。

**实现范围**：复用已经通过的 Drag/Ghost/Target/Preview/Session 管线，只增加 PaneGroup payload 和对应
typed operation；不增加第二套状态机，不实现 floating。

**自动 Gate**：Group payload 保留内部顺序/active、源树折叠、Split/merge、跨类拒绝、取消原子性。

**人工 Gate**：合并两个和三个 Tab 后整组移动、Split、合并、取消；单 Tab 不显示 Group Drag 入口。

#### Bottom Strip 收起与展开

**用户获得什么**：只有贴住 Workspace 底边的完整 Utility 子树可以整体收起；恢复后结构、顺序和高度不变。

**视觉合同**：收起入口与恢复条已写入
`docs/reference/editor-ui/control-catalog.md`，并由用户批准。Chevron 走 SVG / `AddIcon`；恢复条是
现有 Pane Tab 条收成一行，不发明第二套皮，不把左右 Split 熔成一条总 Tab 条。未经目录变更不得改外观。

**实现范围**：Session 在 `bottomStrip` 上持有 collapsed 旗标与 remembered height；Geometry 收起时把唯一底栏压成 Tab 行高度，不改 Split 比例当真相。收起态冻结底栏分割条，只接受 Utility Tab 合并。恢复条复用 Pane Tab，不画内容。

**自动 Gate**：四种 span、单 Pane/Tab/Split Bottom Strip、收起/展开、插入、持久化和非法目标缺席。

**人工 Gate**：四种底部范围分别收起/展开；含三个 Split 时整体收起；重启后恢复状态和高度。

#### 默认位置与主窗口交互收口

**用户获得什么**：单 Pane 和 PaneGroup 可以直接回到产品默认位置；不再依赖手工猜 Target 或整局 Reset。

**实现范围**：接入明确命令和当前 Session transaction；补齐 focus、Esc、resize/DPI、重复 drag、持久化
边界；不实现 Tool Station redock 或 native floating。

**自动 Gate**：每个内建 Pane 默认位置、Group 默认关系、连续操作、DPI rebuild Session identity、持久化失败。

**人工 Gate**：从四种底部范围、左右 Panel 和局部 Split 分别恢复默认；重启后保持；Reset 仍可独立工作。

#### EW-R7 明确不做

- Tool Station drag、换边、redock 或 floating；
- native floating window、跨窗口 drag 或 MultiViewport；
- Materials、Animation、Profiler 的布局预埋；
- 旧 Dock adapter、兼容读取、双 owner、feature flag 或备用 runtime path。

### EW-R8 / M4：Native Floating Windows

这是独立 Gate，不与 docked layout 混做。

前提：R0-R7 稳定，Application/backend capability 和错误路径满足
`editor-window-hosts.md`。届时才允许把正式 Editor 的 MultiViewport policy 从 Disabled 改为 Required。

Session 仍只保存产品 floating root；Window Host Adapter 只物化 native window，不保存第二份 topology。

## 5. 测试合同

至少覆盖：

- Registry freeze 和 StableKey singleton；
- built-in 注册顺序、Freeze exactly once、Workbench ownership 和 Window menu 单一 Registry 来源；
- Binary tree 全部结构不变量；
- Tab move/merge/reorder、Split 和 normalize；
- Layout Ops 只 Apply Candidate，Normalize 返回 NodeId remap；
- Session 原子 remap Scene anchors/RecoveryAnchor，close/show 不产生半提交状态；
- Scene Policy 的合法/非法 target scope；
- size/depth/self-nesting；
- exact preview = committed geometry；
- Pressed / Dragging / Commit / Cancel 状态转换、阈值、Ghost 和无 proposal release；
- 同组 Tab reorder、跨组精确插入与 source group 折叠；
- 同轴切命中叶子、T 形局部不重排外层；拖动手势不得再把 run 改写成三等分；
- Bottom Strip 四种 horizontal span 的 Policy、Geometry、Preview 与 codec round-trip；
- stale revision 和每个失败点不修改 Accepted；
- `editor_workspace.json` round-trip、unknown version、corrupt tree、missing key；
- 正式路径无旧 owner/native topology；
- Provider failure 的整帧错误传播。

不得把 lab、backend capability 或只构造 pure helper 当成正式产品验收。

## 6. 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "editor.*workspace|editor.*pane|editor.*product"
python tools/check_include_boundaries.py
git diff --check
```

改动 architecture front matter 时再运行：

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
python -m pytest tools/archmap/tests -q
```

## 7. 提交切片

推荐逻辑提交：

1. `docs(editor): establish workspace architecture authority`
2. `test(editor): lock workspace architecture boundaries`
3. `refactor(editor): simplify frozen pane registry`
4. `feat(editor): add binary workspace state and policy`
5. `feat(editor): add workspace session and immediate dock view`
6. `refactor(editor): cut over editor workspace runtime`
7. R7 以后按 Reset、Tab drag/reorder、local Split、Tab merge、Bottom Strip span、Group Drag、collapse、
   default return 的可见行为分别提交；每个提交只在对应人工 Gate 通过后创建。

第 6 个提交必须原子完成新正式路径与旧路径删除。失败时用 Git 整体 revert/reset 该开发批，不在 runtime
加入 fallback。

## 8. Stop 条件

出现以下任一情况立即停下修正架构或计划：

- 新 state header 需要包含 DGUI/native topology 类型；
- Layout Core 开始判断具体 Pane 名称或 category；
- Layout Core 或 Normalize 开始读写 Scene anchors、RecoveryAnchor、hidden state 或 revision；
- 任一 Layout Operation 自行 clone、Normalize、Validate、Policy、Geometry 或 commit；
- Normalize 改变 NodeId 却不能返回 source -> normalized remap；
- Pane Descriptor 开始保存默认节点、Region 或恢复位置；
- Preview 和 Commit 需要分别求解；
- 为了保留旧文件而增加 adapter、migrator、dual path 或 feature flag；
- EW-R6 前把 Frozen Registry 接入当前 Dock、Workbench 或 Window menu；
- Cutover 需要保留两个 Pane 来源、两个 Layout owner 或两条可写路径；
- ProductSurface、Composer、Persistence 或 Window Host 开始保存第二份 topology；
- Bottom Strip span 只能靠覆盖求解后 node rect、制造重叠/空洞或绕过 BinarySplit 才能表达；
- M4 前需要启用正式 MultiViewport 才能证明 docked 功能。
