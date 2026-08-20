---
id: editor-workspace-runtime
layer: 12
title: Editor Workspace Runtime
status: planned
group: tools
cmake_targets: []
depends_on: [core, editor-framework, editor-widgets, dgui, ui-runtime, editor-window-hosts]
standards:
  layer-discipline: n/a
  result-error-handling: n/a
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor Workspace Runtime

## 文档状态与结论

本文是 **planned target architecture**，不是当前实现说明。产品权威
`docs/plans/editor-workspace-product-logic-plan.md` 已由用户于 2026-08-20 批准；实现获准按
`docs/plans/editor-workspace-implementation-plan.md` 的稳定批次顺序推进。批准不改变本文的 planned
状态，也不允许把目标概念写成当前 API。

本模块没有实施 target，front matter 不声明任何实现完成的标准；全部保持 `n/a`，待真实实施批次再
按证据更新。本文出现的
`EditorWorkspaceLayoutOwner`、`StageMaterializationPlan`、`PresentedHiddenReady` 和
`EditorFloatingHostControlAdapter` 都是目标概念，不是现有 API。

目标架构采用一个深的产品布局 owner。产品 topology 是 Pane 位置、Tab/Split、Bottom、Tool Station、
浮动 Host 和恢复关系的唯一真值；DGUI、Dear ImGui DockNode、ini/blob、backend viewport 与 native
window 只能物化或呈现它，不能反向定义产品布局。

```text
typed product command / drag intent
                |
                v
EditorWorkspaceLayoutOwner
 candidate -> validate -> normalize -> solve -> stage -> atomic commit/rollback
 accepted topology / recovery / persistence dirty
                |
                +---- immutable materialization plan ----> DGUI
                +---- typed host intent -----------------> app-private host adapter
                                                            |
                                                            v
                                                  Application + backend
                                                  native lifecycle owner
```

不建设万能 Registry、Service/EventBus、Dock DSL、动态插件 ABI、可替换 solver 或未来多 Workspace。
纯函数可以拆文件，但上层只能面对一个 owner，不能自行拼接调用顺序。

## 1. 范围与当前事实

本文负责单一 Scene Workspace 的布局模型、Dock target/preview/事务、Bottom、Tool Station、Floating
Host、按用户按项目持久化，以及 DGUI/Application 边界。不负责 Pane 业务数据、未来 Workspace、动态
插件 ABI、renderer/device 故障恢复或视觉 token。

当前真实路径：

```text
EditorRenderPath -> EditorWorkbench -> EditorProductSurface::Draw
 -> ComposeEditorSceneWorkspace -> EditorSceneWorkspaceDocking / DguiDockRuntime
 -> EditorProductSurface::Commit 或 AbortFrame
```

| 当前事实 | 已批准的目标差异 |
|---|---|
| 已提交路径仍以 `Documents/Panels/Utilities` 三个固定 Region 组织 DGUI Dock；该结构是待删除旧实现，不是兼容合同 | 首个 Layout Owner 批次直接切为一棵产品树；geometry solver 按最终矩形岛生成 1..N 个 disposable DGUI projection host，不保留 Region membership 产品语义 |
| `Commit()` 接收 native topology，并在过程中直接执行多项 mutation | Owner cutover 后只允许 typed product candidate 单向物化 |
| `AbortFrame()` 只清除 Surface pending frame | 它不能撤销此前 Dock mutation；不能冒充 rollback |
| persistence 同时保存旧产品记录和 DGUI blob | Owner cutover 同批替换为唯一产品 schema；旧版本拒绝加载，不双读、不迁移 |
| 正式 Editor 为 `MultiViewportPolicy::Disabled` | supplemental substrate 不等于产品浮窗已启用 |
| `ISupplementalPresentationPath` 只做 target/result/safe retirement | 它没有 prepare/reveal/close API |
| `EditorWindowHostRuntime` 有代码和测试 | 未接正式 Editor，不能算产品完成 |

真实缺口不是“任何 layout `Result` 必然让 Editor 退出”。多数产品帧错误已有恢复外壳；问题是 Dock
mutation 目前不是完整原子事务，而 `AbortFrame()` 无法撤销已发生的 mutation。

## 2. Design It Twice

| 方案 | 做法 | 结论 |
|---|---|---|
| A 保守演进 | 保留三 Region、native capture/blob 和多个 runtime，逐项补分支 | 拒绝：同一位置继续多 owner |
| B 重划边界 | 一个产品 owner，产品 topology SSOT，DGUI/Host 单向 adapter | **采用**：复杂性集中且调用面窄 |
| C 深度通用化 | 运行期动态 registry、Dock DSL、插件 ABI、多 Workspace、通用 solver | 拒绝：没有真实消费者，先制造维护成本。启动期 Freeze Registry 不是本方案 |

方案 B 不自研 native Dock。Dear ImGui/DGUI 继续负责绘制、命中、runtime mapping 和 native
interaction；Duct 只拥有必须长期稳定的产品 topology、能力和事务。

## 3. Owner 与最小接口

`EditorWorkspaceLayoutOwner` 独占 accepted `SceneWorkspaceLayout`、Pane/Group/Host/Bottom/Tool
Station/recovery、proposal、持久化 dirty 和 layout diagnostic。上层概念接口保持少量：

```text
SnapshotForFrame()
BeginDrag(payload, pointer)
UpdateDrag(pointer, hostFacts) -> DragPresentation
CommitDrag(proposalToken) -> LayoutActionOutcome
CancelDrag()
Apply(WorkspaceCommand) -> LayoutActionOutcome
Load(projectIdentity) / SaveIfDirty()
```

validator、normalizer、solver、codec 可为 owner 内部纯函数，但不得各自保存 lifecycle state或让调用方
知道调用顺序。

| 状态 | 唯一 owner |
|---|---|
| Pane 业务数据 | Pane/Editor domain owner |
| Pane、Host、Tab/Split、active tab、比例、visibility | Workspace Layout Owner |
| ordinary Pane identity/capability/size/default 与 Draw/Availability | 启动期 EditorPaneRegistry Freeze 后的 immutable snapshot |
| candidate、target、exact preview | Workspace Layout Owner |
| Tab/Splitter/Ghost/Preview 绘制和 runtime mapping | DGUI |
| FloatingHostId、recovery、saved user geometry | Workspace Layout Owner |
| native Window/event/presentation/DPI fact/retirement | Application/backend |
| outer chrome 与 X intent | Editor host composition |

## 4. 最小产品模型

### 4.1 启动期 Pane Registry Freeze

普通 Pane 的产品身份不使用封闭 enum catalog。`EditorWorkbench::Initialize` 创建唯一 mutable
`EditorPaneRegistry`，当前五个真实普通 Pane（Asset Browser、Console、Output Log、Hierarchy、
Inspector）通过各自 owned provider 注册；随后 `Freeze()` 恰好一次，得到 move-only immutable
`FrozenEditorPaneRegistry`。mutation capability 不进入 frame/runtime。ProductSurface 持有该 snapshot；
Docking/runtime/composer 只借用同一 snapshot。

```text
EditorPaneRegistration
  EditorPaneStableKey          非空、唯一、可持久化/迁移
  EditorPaneTypeId             Freeze 时分配的 process-local handle，不落盘
  title / icon
  category                     Utility | Panel
  multiplicity                 当前均 SingleInstance
  dockCapabilities
  sizeContract                 ideal / usableMinimum / emergencyMinimum
  defaultPlacement
  unique_ptr<IEditorPaneProvider>   同时提供 Availability(typed context) 与 Draw(typed context)
```

provider 每次调用通过 typed context 借用 domain service，禁止捕获 `EngineContext` service bag
或全局 locator。注册顺序不决定默认位置或产品结果；TypeId 数值即使随注册顺序变化也不得影响产品
结果。Viewport 是 required structural leaf，不注册；Tool Station 不注册；没有真实 provider 的
Materials/Animation/Profiler Pane 不注册。不得持久化 enum ordinal、显示名或 hash。

当前已提交 schema 仍保存旧 Region/blob 形状。首个 Layout Owner cutover 必须直接替换它，不保留
adapter、migrator、双读或 native blob 恢复入口；不支持的旧版本返回 schema mismatch，Workbench 记录
warning 后使用确定性默认布局。accepted model、runtime provider dispatch 和 composer 均只使用 stable
key。正式 visual topology 只能由 accepted product topology 单向投影；native observation 只提供 input、
focus、geometry 与 readiness fact，不能重建或替换 accepted product topology。

### 4.2 Topology 与 Bottom barrier

```text
WorkspaceNode
  = PaneGroup { category, panes[1..N], activePane }
  | Split { axis, children[2..N], weights }
  | MainWorkArea { content }
  | BottomRegion { content, visibility, lastExpandedExtent }

FloatingPaneRoot = PaneGroup | Split
```

`MainWorkArea` 与 `BottomRegion` 是 semantic wrapper，不是普通 Split。Bottom 的完整范围由
`BottomRegion.content` 直接拥有，不通过 node range、路径猜测或 normalize 后 remap 重建。

Bottom 硬不变量：

- Primary root 最多一个 BottomRegion；只含允许进入底部的 Utility；
- collapsed 只改变呈现，不复制、移走或重建 content；
- 同轴 flatten 绝不穿过 BottomRegion/MainWorkArea；
- move in/out、collapse/expand、remove/restore 同一事务更新 wrapper 与 content；
- wrapper 即使只剩一个 child 仍保留；禁止凭几何猜语义范围。

### 4.3 Tool Station

Tool Rail + Context Deck 是绑定 product unit，不进入普通 Pane Tab/Split。

```text
ToolStationState
  visibility                Visible | Hidden
  lastVisiblePlacement      DockLeft | DockRight | Floating
  savedFloatingGeometry
  deckState
```

位置与 visibility 分开。`ShowToolStation` 恢复恰好一个实例到 `lastVisiblePlacement`；Floating 使用
saved geometry 做环境适配。Hide 不修改 last placement，也不丢几何。

### 4.4 Floating Host 的 visible/dormant 单真值

同一 `FloatingHostId` 在任一 accepted revision 只能属于一个集合：

```text
VisibleFloatingHost { id, canonicalVisibleRoot, savedUserGeometry, runtimeAdaptedGeometry? }
DormantFloatingHost { id, canonicalDormantRoot, savedUserGeometry }
```

visible host 只在 visible 集合拥有 root；dormant host 只在 dormant 集合拥有 dormant graph/root 和
saved geometry；集合归属就是 visibility，不再另存 bool，也不允许一个 ID 同时出现。

浮窗 X 隐藏完整 Host 时，事务把 visible root **移动**到 dormant record 并删除 visible record。逐个恢复：

1. 首次点击从 dormant canonical graph 投影出只含所选 Pane 的 visible root；
2. 同一事务消费 dormant record，为其余 Pane 生成稀疏 `RecoveryAnchor`（父关系、Tab 顺序、split
   side/weight）；
3. anchor 不是 tree、不能 materialize、不能拥有 root；
4. 后续恢复消费 anchor，插入当前 visible canonical root；
5. 绝不让 visible root 与完整 dormant graph 并存并同步。

再次完整隐藏时，从当前 accepted visible root 生成唯一 dormant root；旧 anchors 同事务合并或清除。
局部损坏只丢相关 anchor，并恢复该 Pane 到产品默认位置。

## 5. Invariants 与 Normalize

每个 candidate 必须满足：单实例 Pane 最多一处、Viewport 恰好一次；Group 非空且 category 一致；Split
至少两个 child，weights 有限正值；无循环、自嵌套、重复 node；无相邻同轴 Split且深度受限；Utility/
Panel 不混组；Panel 外层只左右，Utility 外层左右/Bottom，普通 Pane 无顶部外层；semantic wrapper
唯一；visible/dormant Host 互斥；Tool Station 不进普通 tree。

Normalize 固定顺序：

1. 删除失效 Pane 引用与重复单实例；
2. 删除空 Group；
3. 折叠普通 Split 的空 child 与单 child；
4. 不跨 wrapper 地拉平相邻同轴 Split；
5. 归一化 weights 并验证深度、类别、尺寸；
6. 单独验证 MainWorkArea、Bottom、Host sets 和 Tool Station；
7. 生成 canonical candidate，或整体拒绝。

Normalize 必须幂等，不能从屏幕矩形猜 Bottom、默认位置或恢复关系。

## 6. Target、Preview 与 typed commands

拖动 target scope 只有：当前叶子、Main Work Area、Workspace、Floating Host。普通 Pane 无顶部外层
target；类别和区域限制以产品 PRD 为准。

```text
DockProposal
  baseRevision
  payload
  targetScope / targetNode / operation
  candidateTopologyHash
  solvedFinalRectangles / previewGeometry
  requiredHostOperations
  token
```

Preview 与 Commit 消费同一个 solved proposal。不合法 target 不显示；revision、payload、Host geometry/
DPI generation 或 target 改变后 token 失效，放手只返回 Cancelled，不能现场重算到别处。

目标命令至少包括 `ShowPane`、`HidePane`、`ResetWorkspaceLayout`、`MovePaneToDefault`、
`MoveGroupToDefault`、Tool Station show/hide、Bottom expand/collapse 和 `CommitDockProposal`。

`MovePaneToDefault` / `MoveGroupToDefault` 必须在一个 candidate 中：移除 source、normalize source、
解析默认 target、插入 Pane 或保留 Tab 顺序/active Pane 的完整 Group、更新 recovery、处理空浮窗、
validate/solve/stage、commit 后标 persistence dirty。失败保留完整旧 snapshot；不能实现成 Hide+Show 两次
提交，也不能只移动 active Tab 冒充 Group。

## 7. 原子事务与错误边界

```text
Accepted R
 -> clone candidate -> apply -> validate -> normalize -> solve exact geometry
 -> build immutable StageMaterializationPlan
 -> stage DGUI / hidden host resources
 -> all fallible work complete
 -> no-fail product commit R+1
 -> publish already-armed presentation
 -> retire obsolete runtime projection
```

`StageMaterializationPlan` 是未来 seam。source/target、Bottom/Tool、recovery、Host membership 和 dirty
必须同属 candidate。

`LayoutActionOutcome` 为 closed result：`Applied(revision)`、`Cancelled(reason)`、
`Recovered(stage, diagnosticId)`。Recoverable layout/Host/materialization fault 在 owner 内记录并消费，
不弹错误、不退出 Editor；device lost/Application lifecycle fault 仍走既有 fatal contract。

M0 必须对 apply、validate、normalize、solve、DGUI stage/replay/discard、Host prepare/arm、persistence
encode/write、retire request 逐阶段 fault injection。每处失败后逐字段比较 Pane membership、roots、Bottom、
Tool Station、Host sets、anchors、active Pane、ratios、saved geometry、dirty/revision；除 diagnostic 外必须与
旧 accepted snapshot 完全一致。写盘失败不回滚成功内存布局，但保持 dirty 并重试。

## 8. DGUI 单向物化

M1b 后：

```text
accepted product topology
 -> immutable materialization plan
 -> DGUI stage into disposable runtime mapping
 -> replay/verify
 -> publish mapping or discard
```

DGUI 可返回 pointer、native drag payload、focus、content geometry 和 readiness observation；不能把 settled
native tree 反写为 accepted product topology。DockNode、ImGuiID、ini/blob 不进 product schema。

当前 DGUI 仍有 native tree/window membership capture 和 host-scoped blob。首个 Layout Owner cutover
必须在同一批内增加单向 stage/replay/discard seam、切换正式 Workspace，并删除反向 capture/blob
authority；不得提交一个需要旧 native tree 才能继续工作的中间态。

## 9. Floating Host 与 Application

`ISupplementalPresentationPath` 继续只承担 Application 的 supplemental window ownership 判断、target
收集、frame result 和 safe-point retirement；它没有 prepare/stage/reveal/show/close API，也不应扩张成
Dock window service。

未来 app-private `EditorFloatingHostControlAdapter` 可提供 typed `PrepareHidden`、
`StageHostMaterialization`、`ArmReveal`、`NativeShow`、`RequestRetire`，但只协调映射；Window、surface、
presentation target 和 retirement token 仍由 Application/backend 唯一拥有。

当前 backend 没有 `PresentedHiddenReady`。M4 前必须补并验证唯一 reveal 时序：

```text
PrepareHidden -> StageHostMaterialization -> ArmReveal
 -> PresentedHiddenReady        // 新前置能力；窗口仍隐藏，首帧可发布
 -> product no-fail commit
 -> NativeShow                  // 只发布已 armed 窗口，不再分配或验证
```

所有可失败工作在 commit 前结束。若平台/backend 不能把 `NativeShow` 收敛为 no-fail publish，M4 不启用。
Prepare/stage/arm 失败保留旧 revision并安全 retire hidden resources。成功 show 后的 target-local loss 是
下一轮 Host fault。X 只在 floating outer chrome；Docked 无 X；X 只 Hide，不 Return/Default/Reset。

## 10. 持久化、恢复与 DPI

产品布局按用户、按项目保存。新 schema 保存 product topology、Tab/order/ratios、Bottom、Tool Station
placement/visibility/geometry、互斥 visible/dormant Host、saved user geometry、sparse anchors 和 schema
version。不保存 DGUI/native IDs、DockNode、blob、runtime adapted geometry、
presentation resource 或 font atlas generation。

恢复顺序：read -> require current schema -> resolve Registry/missing Pane -> repair local corruption/singletons
-> validate/normalize -> adapt Host geometry -> accept in memory -> one-way materialize。缺失 Pane 不留空
node；版本未知、根不可读或 normalize 后无有效根时保留原文件，记录 warning，并恢复整个默认布局。

当前 v4 仍是旧布局形状和 native blob 结构，但 Pane identity 已直接使用 stable key。首个 Layout
Owner cutover 同批切到真正的 product topology schema，并删除 native blob 字段和读取入口；不承担
v3/v4 布局迁移。旧版本读取失败时保留原文件，Workbench 使用确定性默认布局；新 schema atomic
write 成功后才成为当前用户状态。

布局 owner 只处理 host-local logical geometry、monitor/work area、DPI 与 runtime adaptation。全局 font
atlas generation 仍属 ui-runtime/backend。mixed-DPI 多 Host 的 atlas/rebuild 策略未定，是 M4
`needs evidence` gate；不得承诺已闭合。环境适配不覆盖 saved geometry，只有用户完成 move/resize 才更新。

## 11. 产品一致性

- 普通 Pane 无顶部外层 Dock；Utility/Panel 局部不混；Panel 外层只左右，Utility 外层左右下；
- Docked 无 X；X 只在 floating outer chrome；
- single floating 无重复 Tab/Header；多 Tab 有 Tab Strip；Split leaf 使用 single Header 或 Tab Strip；
- Bottom 只有一个区域可收起，且不复制 topology；
- Tool Station 是绑定单元，只 DockLeft/DockRight/Floating/Hidden；
- 其余 Dock 范围、Group Drag、exact preview、尺寸和逐个恢复均以产品 PRD 为准。

这些是架构一致性约束；具体实施授权和单批边界以总执行手册为准。

## 12. 已批准的实施顺序

- **M0**：冻结入口/mutation/snapshot；逐阶段 fault injection 和完整 snapshot 对比；不改布局。
- **M1a**：启动期 Pane Registry 已完成；Registry 只声明身份、能力和默认位置，不声明永久物理 Region。
- **M1b**：一次性切换产品 model/policy/normalize/owner、主窗口 projection-host materialization 和新 product
  topology schema；同批删除三 Region 产品 authority、旧 preset、native capture/blob 路径，不提交双轨中间态。
- **M1c**：正式 Show/Hide/Reset/MoveToDefault 和 recoverable outcomes、dirty/rollback。
- **M2**：按批准 PRD 接主窗口 leaf/MainWorkArea/Workspace 的 Dock/Tab/Split 与 exact preview。
- **M3**：逐个恢复、局部损坏、stale/depth/size 和 fault recovery 硬化。
- **M4**：先补 PresentedHidden seam/app-private adapter，再做 Floating；mixed-DPI/font 有证据后才改变
  正式 Editor 的 Disabled policy。

每批可验证、可回退。M1b 必须作为一个完整切换批通过后才提交；失败时依靠 Git 回退整个批次，不在
生产代码中保留旧实现作运行时回退。

## 13. 验证合同

- Normalize 幂等；无空 Group、单 child Split、同轴套娃、循环、自嵌套和深度失控；
- Bottom barrier 经任意 normalize 保留完整 content；visible/dormant Host 互斥；逐个恢复无第二棵 tree；
- Tool Station Show 恢复 lastVisiblePlacement/saved geometry；
- 每个 fault point 后完整 accepted snapshot 不变；Preview/Commit 共用 proposal；
- MovePane/GroupToDefault 原子、更新 anchors、标 dirty；Bottom collapse 不改变 content；
- DGUI replay 或 Host prepare/arm 失败只 discard staging；NativeShow 前无可失败产品工作；
- 新 topology writer 断言不存在 blob/native Region 字段；旧布局版本显式拒绝并恢复默认；
- missing Pane、局部损坏、singleton conflict、off-screen/DPI 不覆盖 saved geometry；
- 正式人工门覆盖 exact preview、Header/Tab/X、hide/逐个恢复/default/reset、重启、多 DPI/多屏和 fault。

## 14. 仍需用户决定

- 第一个真实新 Pane/插件 Pane 的 identity、availability/provider 与扩展合同；
- mixed-DPI 多 Host 的 font atlas 策略；
- 未来多 Workspace、跨 Workspace Pane/浮窗和独立 layout profile。

## Evidence Reviewed

设计参考 Unreal Slate `FTabManager/FLayout`、Unity Editor layouts、O3DE/Qt docking、Visual Studio tool
windows 与 Dear ImGui Docking/Multi-Viewport 的官方边界；只借所有权、恢复和生命周期经验，不照搬全部
自由度或视觉。

仓库证据：`editor_product_surface.cpp`、`editor_scene_workspace_docking.*`、
`editor_workspace_persistence.*`、`dgui_dock_runtime.*`、`supplemental_presentation_path.h`、
`editor_window_host_runtime.*`、`editor_product_ui_host.cpp`。

## Next Step

产品合同、M0 和 Pane Registry 已完成。下一步执行总手册 `EW-02B` 的单 Owner cutover；该批必须同时
移除旧 Region/blob authority，不能拆出兼容阶段或 shadow 路径。
