# Editor Workspace 实施手册

> 状态：**Approved architecture / staged implementation underway; product cutover incomplete**。
>
> 最高裁决：
> [`duct-editor-dock-architecture.svg`](../reference/editor-workspace/duct-editor-dock-architecture.svg)，
> SHA-256：`F590E0044A86E7071EA7D66A951FC37FA95C7B672450D420D9E88F5A7BB6EC34`。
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
- `editor_scene_workspace_composer.*`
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
4. Geometry 按批准的交互合同输出无状态 scope rect、Workspace `12` logical px 与 main work area
   `16` logical px 范围走廊；对 Policy 已批准的同一 active scope typed targets 求解固定槽位：普通叶子
   使用中心距 `44` logical px 的固定局部十字，Viewport 复用左、右、下槽位，main work area 与
   Workspace 使用贴范围走廊内边缘的固定外层锚点。每个 target 输出固定 `32 x 32` logical px visible
   rect 和同中心 `40 x 40` logical px hit rect，相邻 hit rect 最小空隙为 `4` logical px；不得缩小、夹紧
   或重排，集合无法完整容纳或 hit rect 重叠时整组安全缺席。边缘重合时从外向内保留两条完整走廊；
   本项不实现 candidate / active scope、稳定计时、滞回或任何正式 Editor 画法。
5. 首先收口单 Pane 的方向 Split proposal：Geometry 使用上一帧已求解目标范围、Pane ideal size、双方
   usable minimum 与 splitter 厚度求出确定的 Split 参数；Layout Ops 应用后返回新 PaneGroup / Split
   节点，Session 在 Normalize 后通过 remap 解析移动 PaneGroup。只有完整 Candidate 通过 Apply、
   Normalize、Structure Validate、Scene Policy 与 Geometry 后，才以该 PaneGroup 在 Candidate Geometry
   中的最终矩形作为精确 PreviewRect。Preview 与 Commit 必须使用同一个 Candidate。Tab 插入、Group
   Drag 与完整浮动树停靠需要各自的 typed operation 数据，按 EW-R7 顺序实施，不在本项伪造近似矩形。
6. Policy 和 Geometry 接收由 Session remap 后的 Candidate anchors；不得自行修复 NodeId 或重建布局。

Gate：PRD 中关键 ASCII 布局逐一成为 policy/geometry 表驱动测试；覆盖重合边缘的完整双走廊、外到内
优先级、顶部缺席、visible/hit rect 分离和 DPI 逻辑尺寸；同一 Candidate 的 preview 和 committed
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
2. Interaction 持有 candidate scope、active scope、范围候选开始时间和滞回状态；候选变化立即清除旧
   target highlight / Preview，持续命中 `50` ms 后激活，active scope 使用 `6` logical px 滞回。
   指针位于任一当前 target hit rect 时 active scope 保持有效，并先于叶子候选重新计算执行 target
   hit-test。稳定计时不进入持久化，也不按帧数解释。
3. Intent 流程固定为 clone Accepted、Apply 到 Candidate、Normalize 并取得 NodeId remap、Validate
   structure、原子 remap Candidate 的 Scene anchors 与 RecoveryAnchor、Policy、Geometry、
   PreparedProposal。
4. Layout Ops 不得代替 Session 执行上述编排；Session 不把 Candidate 可变引用暴露给 Composer、DGUI、
   Persistence 或 Window Host。
5. remap 无法解析任何必需 anchor、stale revision、目标消失、尺寸变化或 Provider 不可用时取消，不修改
   Accepted、accepted anchors、hidden state 或 revision。
6. Commit 原子替换 Layout、anchors、hidden state 和 interaction outcome，revision + 1，dirty = true。

`mainWorkAreaRoot` 的正式语义是 Viewport 拥有的内容子树。Viewport 局部 Split 成功时 Session 将其 remap
到新 Split；main-work-area / workspace 外层 Split 不修改它。Docked Tool Station 只从该子树左右预留
空间，右侧 Panel 与 Bottom Strip 不属于这次预留。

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

状态：R6-A0 合同锁定完成；正式产品代码尚未切换。尚未进入默认产品路径、不会形成第二 owner 的纯
Session / codec / Provider 前置能力，允许按独立自动 Gate 小批提交。第一次切换 Workbench、ProductSurface、
Window 菜单或默认 persistence 路径后，正式路径接线、旧 owner 删除、自动 Gate 与人工 Gate 必须作为一个
原子 Cutover 提交完成；不得留下可合并的双路径中间状态。

#### R6-A0 当前仓库事实

- `EditorProductSurface::Impl` 仍直接拥有 `EditorSceneWorkspaceDocking`，正式 Draw 仍调用
  `ComposeEditorSceneWorkspace`；`ComposeEditorWorkspaceFrame` 在正式产品路径没有调用者。
- `EditorWorkbench` 仍通过 `LoadLayoutIfNeeded` 在 DGUI context 建立后读取旧
  `EditorWorkspaceLayoutBundle`，DPI rebuild 仍 Capture / Restore 旧布局快照。
- Window 菜单仍从旧 `EditorPaneCatalog` / `EditorPaneRuntimeState` 投影 `EditorPaneInstanceId`。
- `EditorWorkspaceSession` 已有 Accepted、Interaction、revision、dirty、Tab 激活、单 Pane Dock、
  splitter resize、Close/Show/Reset 与带 revision 的持久化成功确认；Show 按 Tab、Split、Scene/category
  fallback 顺序恢复 docked Pane，并从共享 blueprint 投影 floating Pane；Reset 一次重建完整默认
  Candidate，并把非内建注册 Pane 保持为 hidden。
- `editor_scene_pane_providers.*` 与 `EditorScenePaneFrameContext` 已实现五个内建 Pane 的稳定注册、typed
  借用帧槽和 typed intent 收集；尚未由正式 `EditorWorkbench` / `EditorProductSurface` 安装或消费。
- `editor_workspace_codec.*` 已实现 Accepted product state 的确定性 JSON round-trip、严格拒绝和原子 I/O；
  尚未接管正式 Workbench 默认路径，当前正式路径仍只使用旧 `workspace_layout.duct` 合同。
- 旧 owner 删除清单当前覆盖 `28` 个代码/测试文件、约 `5891` 行；旧合同在 `33` 个生产文件和 `11`
  个测试文件中仍有消费者。旧 persistence 的 header / implementation / test 共约 `1551` 行，必须整份
  改成产品状态 codec，不能局部保留旧 Bundle、Region 或 native blob。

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
   floating；这些仍属于 R7 / M4。Window 菜单、Tab 激活、splitter resize 与已实现的单 Pane Dock 必须
   在 Cutover 后走同一个 Session。

#### R6-A0 Editor Workspace 持久化合同

1. 项目级用户文件名固定为 `editor_workspace.json`，JSON 内部 schema version 为整数 `1`；旧
   `workspace_layout.duct` 不读取、不迁移、不改写，Git 和用户磁盘上的旧文件都不是新 codec 的输入。
2. JSON 顶层固定为 schema literal `duct.editor.workspace.layout`、整数 version `1` 和单个 Accepted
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
8. 自动 Gate 全绿后启动正式 `duct_editor`，提醒用户人工验证 Tab、Splitter、Dock target/preview、
   隐藏/显示、Reset、重启恢复和 DPI；人工通过后才创建唯一 Cutover commit。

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

目标：在唯一架构上补完已批准 PRD，不加第二套模型。

顺序：

1. 只消费 R3 Geometry 与 R4 Interaction 的正式 Immediate Dock View：绘制单一 active scope、合法
   drop targets 和 exact preview，不在 DGUI 重算走廊、计时、滞回、Policy 或 Candidate；
2. typed Tab insertion、Tab merge/reorder、group drag 与完整浮动树停靠；
3. Bottom Strip 收起/展开与逐 Pane 恢复；
4. Tool Station 左右 dock、Context Deck 和 floating product state；
5. 键盘、取消、focus、resize/DPI 边界；
6. 单 Pane “移回默认位置”。

每个可见小批必须进入正式 Editor，由用户人工验收后再继续。纯 Geometry / Session 批次只做自动 Gate；
第一次接入可见 candidate scope feedback、Dock Target 与 Preview 时，必须明确停下并提醒用户介入交互
与视觉验收，不得自动继续后续可见批次。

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
7. 后续交互按一个可见行为一个提交。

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
- M4 前需要启用正式 MultiViewport 才能证明 docked 功能。
