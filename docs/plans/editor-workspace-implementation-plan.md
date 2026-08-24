# Editor Workspace 实施手册

> 状态：**Approved architecture / staged implementation underway; product cutover incomplete**。
>
> 最高裁决：
> [`duct-editor-dock-architecture.svg`](../reference/editor-workspace/duct-editor-dock-architecture.svg)，
> SHA-256：`DFA3EFE8CC0B4A7CE44B1A31D23190AF37063DE24FBC0E4795745829A2B726F3`。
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
  -> layout.v1.json atomic persistence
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
- 持久化只有 `layout.v1.json` 产品状态。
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
- `editor_scene_pane_providers.*` 和 Pane context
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
- `editor_scene_workspace_state.h`
- `editor_scene_workspace_layout_defaults.*`
- `editor_workspace_persistence.*`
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
8. Hide/Show 的产品语义、隐藏状态和恢复链不属于 Layout Core；本阶段只提供后续事务所需的通用结构能力。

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

### EW-R6：一次正式 Cutover + layout.v1

目标：默认 Editor 只剩新路径，旧实现当批消失。

同一个 coherent change 必须完成：

1. 启动模块完成 built-in 与启动插件 Pane 注册，并恰好 Freeze 一次；任何注册或 Freeze 失败都阻止进入
   Workspace。
2. `EditorWorkbench` 同时接管唯一 Frozen Registry 与唯一 EditorWorkspaceSession ownership。
3. Window menu 在同一 Cutover 中改为只从 Frozen Registry 查询可显示 Pane；不得先接到当前 Dock。
4. 正式 `EditorProductSurface` 切到新 composer/session。
5. `layout.v1.json` codec、原子写、未知/损坏 schema 拒绝并构造默认布局。
6. 删除 §3 的全部旧 runtime/model/preset/region/shell/window-host 文件及旧测试。
7. 删除正式 Editor 对 `DguiDockRuntime` 的所有调用和 CMake 引用。

禁止拆成 Frozen Registry 已接旧 Dock、Window menu 双读、Workbench 双 owner、新路径已接入但旧 owner 暂留
或旧路径仍可回退的中间提交。

Gate：`duct_editor` 构建；focused tests；built-in 注册顺序和 Freeze exactly once 的真实启动路径测试；
Workbench、Window menu、ProductSurface 均只有新 owner；旧符号零引用；正式启动、Tab、Split、Hide/Show、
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
6. Reset Layout 与单 Pane “移回默认位置”。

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
- Session 原子 remap Scene anchors/RecoveryAnchor，hide/show 不产生半提交状态；
- Scene Policy 的合法/非法 target scope；
- size/depth/self-nesting；
- exact preview = committed geometry；
- stale revision 和每个失败点不修改 Accepted；
- layout.v1 round-trip、unknown version、corrupt tree、missing key；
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
