# Editor Workspace 总执行手册

> 状态：**Approved / Ready for EW-01A**。
>
> 产品权威 `docs/plans/editor-workspace-product-logic-plan.md` 已由用户于 2026-08-20 明确批准。
> 批准内容 SHA-256：`7e842021e5bc548dd1d587e5e1cafb219c5a835fcecaf6c7d20172ebba2f43c9`。
> `EW-00` 已完成；后续从 `EW-01A` 开始，一次只执行一个批次。
> 2026-08-20 追加架构裁决：普通 Pane 改为“启动期注册、初始化完成后 Freeze、运行期只读”的
> Pane Registry；本裁决不授权 DLL/plugin ABI、hot unload 或运行中增删注册项。
>
> 本文是唯一总计划。后续不得为 EW-xx 批次另建 plan 文件；每次只执行本文中的一个批次，完成、验收、
> 提交后再进入下一个批次。

## 0. 使用方法

1. 开工前重新读取 `AGENTS.md`、`CLAUDE.md`、`CODEBASE_REALITY.md`、产品 PRD和三份 Workspace/DGUI/
   Window Host 架构文档；代码事实优先 CodeGraph。
2. 确认产品批准 Gate EW-00 已满足。
3. 一次只领取一个稳定编号；不得顺手实现下一批。
4. 按该批的 File Targets、状态变化、不变量、测试和 Stop/No-Go 执行。
5. 自动验证通过后，有 UI 变化的批次必须由用户在正式 `duct_editor` 产品路径人工验收。
6. 用户通过后只提交该批 scope；提交后在本文勾选完成证据，再进入下一批。
7. 任一 Stop/No-Go 触发时停下报告，不用 fallback、旧 blob、native ID、默认布局或扩大接口绕过。

目标名称允许实现时按项目命名习惯微调，但所有权、状态机、不变量和批次边界不得改变。

## 1. Goal / Non-goals

### 1.1 Goal

把当前固定三 Region、native topology observation 和 schema v3/blob 路线，渐进迁移为：

```text
composition root -> RegisterPane(real built-in providers) -> Freeze
                                                      |
                                                      v
                                        immutable Pane Registry snapshot
                                                      |
typed product intent
  -> one EditorWorkspaceLayoutOwner
  -> candidate / validate / normalize / solve / stage
  -> atomic accepted product topology commit or rollback
  -> one-way DGUI materialization
  -> app-private Host coordination
  -> Application/backend native presentation ownership
```

最终交付产品 PRD规定的 Pane Tab/Split/Dock、Bottom、Tool Station、hide/逐个恢复和 floating window，
且每一步都进入正式产品入口、可诊断、可回退、可保存和可人工验证。

### 1.2 Non-goals

- 不做 DLL/plugin ABI、hot unload、运行中 Register/Unregister、运行期注册表热刷新或全局 service locator；
- 本计划只接入当前正式 Scene Workspace 的真实 Pane provider，不加载树外插件，也不伪造尚未实现的
  Materials/Animation/Profiler Pane；
- 不做多 Workspace、跨 Workspace Pane/浮窗或 layout profile；
- 不替换 DGUI/Dear ImGui backend，不自研另一套 Dock renderer；
- 不建立第二套 native window/presentation service；
- 新 schema 不保存 ImGui/DGUI/native/runtime ID、DockNode、ini 或 blob；
- Tool Station 不建模成普通 Pane；
- M4 Gate 前不把正式 Editor 的 `MultiViewportPolicy::Disabled` 改为 Required；
- 不把 lab、单元测试或 backend capability 当成正式产品验收；
- 不混入已有 `editor-app` front matter 缺 `camera` 的 ArchMap 仓库卫生问题。

## 2. Current Repo Facts

### 2.1 正式入口

每个批次必须保持或进入以下真实路径：

```text
EditorRenderPath
  -> EditorWorkbench
  -> EditorProductSurface::Draw
  -> ComposeEditorSceneWorkspace
  -> EditorSceneWorkspaceDocking / DguiDockRuntime
  -> EditorProductSurface::Commit 或 AbortFrame
```

对应当前文件：

- `editor-app/app/render/editor_render_path.*`
- `editor-app/app/workbench/editor_workbench.*`
- `editor-app/app/product/editor_product_surface.*`
- `editor-app/app/product/composition/editor_scene_workspace_composer.*`
- `editor-app/app/workspace/editor_scene_workspace_docking.*`
- `engine/ui/dgui/dgui_dock_runtime.*`

只新增 model/test 而不让上述路径构造、验证、物化或提交它，不算阶段完成。

### 2.2 当前必须保留的现实

| 事实 | 当前证据 | 迁移约束 |
|---|---|---|
| 三个固定 Region | `EditorDockRegion::{Documents,Panels,Utilities}`；composer 调三次 `ComposeRegion` | M1/M2 期间作为兼容 shell，不能提前删除 |
| DGUI capture native topology | `DguiDockRuntime`、`ObserveTopology()` | M1b 正式切换前继续是当前合同 |
| schema v3 + native blob | `EditorWorkspaceLayoutDocument::kSchemaVersion = 3`、`EditorWorkspaceLayoutBundle::dockHosts` | M1d 前继续读写；cutover 同批引入新 writer 与 v3 read-only migrator |
| Abort 非事务回滚 | `EditorProductSurface::AbortFrame()` 只 reset pending | M0 必须先 characterization，M1c 才能收口 transaction |
| 正式 MultiViewport Disabled | `editor_product_ui_host.cpp` | M4 最后 Gate 前不得改变 |
| supplemental 接口窄 | `ISupplementalPresentationPath` 只有 owns/collect/result/safe retirement | app-private adapter 不扩张该接口 |
| 无 PresentedHiddenReady | 当前 backend 没有该状态 | EW-08B 前 Floating No-Go |
| Host runtime 未接正式路径 | `EditorWindowHostRuntime` 主要有独立 unit test | M4 必须接入正式 owner，不能以现有类存在为完成 |
| Pane 身份与定义仍是封闭中心表 | `EditorPaneKind` 有20项，`EditorPaneCatalog::CreateBuiltIn()` 一次性装入；其中大部分 Materials/Animation/Profiler Pane 仍无正式 provider | EW-02A 以启动期 Registry 替换；只注册真实 provider，Freeze 后运行期只读 |
| OVR-009 默认禁止提前建设 Pane Registry | `project-coding-overrides.md` 要求触发点、stable identity、Draw/Availability provider、schema 与 Dock 例外 | 本计划的 2026-08-20 用户裁决只对 Pane 项提供显式准入；EW-02A 必须完整满足该准入，不能只改名 |
| Workspace runtime 架构文档仍写启动闭集 | `editor-workspace-runtime.md` §2/§4.1 仍拒绝 Registry并把Draw/Availability留在composition | 这是本次裁决后的已知文档漂移；当前任务只改总计划，EW-02A 必须同提交更新该架构文档，不能让两份目标合同长期并存 |

### 2.3 当前测试与 CMake

现有测试目标必须优先扩展，不随意制造目标：

| 目标 | 当前测试文件 |
|---|---|
| `duct_test_editor_workspace_host_reducer` | `test_editor_workspace_host_reducer.cpp` |
| `duct_test_editor_workspace_drag_transaction` | `test_editor_workspace_drag_transaction.cpp` |
| `duct_test_editor_workspace_runtime` | `test_editor_workspace_runtime.cpp` |
| `duct_test_editor_pane_runtime` | `test_editor_pane_runtime.cpp`、`test_editor_scene_workspace_docking.cpp` |
| `duct_test_editor_workspace_presets` | `test_editor_workspace_presets.cpp`、`test_editor_workspace_shell_layout.cpp` |
| `duct_test_editor_workspace_persistence` | `test_editor_workspace_persistence.cpp` |
| `duct_test_editor_window_host_runtime` | `test_editor_window_host_runtime.cpp` |
| `duct_test_dgui_dock_contracts` | `tests/unit/dgui/test_dgui_dock_*.cpp` 等 |

planned 新测试文件应加入以上最贴近的现有 target；只有链接边界无法成立时才提出新 target 并停下审查。

## 3. Architecture Decision

采用一个深 owner，不做平行 manager 集群：

- `EditorWorkbench::Initialize` 作为 composition root，在 ProductSurface/Workspace Layout Owner 创建前
  构造 `EditorPaneRegistry`，由当前真实内建
  Pane provider 通过 typed `RegisterPane`（或项目等价名称）逐项注册；随后一次性 `Freeze()`，销毁或
  封闭 mutation capability，只向正式路径交付 immutable snapshot；
- 每个注册项同时提供稳定 migration key、产品 descriptor，以及由Registry拥有、同时暴露Draw与
  Availability的typed provider；
  不能继续由 Registry 存 metadata、composer 用另一份 `switch(EditorPaneKind)` 决定绘制/可用性；
- `EditorWorkspaceLayoutOwner` 只消费 frozen snapshot，不持有 mutable Registry，也不能在运行期注册、
  注销或刷新条目；Product composition 使用同一 snapshot 解析 provider，禁止第二张 Pane 表；
- `EditorWorkspaceLayoutOwner`（planned）持有 accepted product topology、proposal、recovery、dirty 和
  layout diagnostics；
- model/validator/normalizer/geometry solver 是 owner 内部纯函数，无独立生命周期；
- DGUI 只 stage/replay/discard runtime projection；
- app-private Host adapter 只协调 typed request，不拥有 native resource；
- Application/backend 继续唯一拥有 Window、event、presentation 和 retirement。

Registry 的稳定字符串 key 是持久化/迁移合同，process-local typed handle 只用于本次运行且不持久化。
`EditorPaneKind` 只允许暂留在 previous-schema codec/migration adapter；EW-02A 后不能再作为 accepted
topology、provider dispatch 或新 schema 的 Pane type identity。未知 key、缺失 provider 和 temporarily
unavailable Pane 均进入局部恢复记录，不在可见树留下占位。

这不是 shortcut：它把现有五个真实普通 Pane 的 metadata、Draw 与 Availability 收进同一个启动期
扩展边界，让当前正式路径立即消费；同时用 Freeze 保住确定性，不提前建设 DLL 插件平台、多 Workspace
或 backend replacement。

### 3.1 OVR-009 Pane 准入边界

OVR-009 的默认判断是“第二个真实 provider 未出现前不建 Registry”。2026-08-20 的用户明确裁决把
Pane 项触发点提前，并显式批准 stable Pane identity/provider Registry、EW-05A 新 schema 改存 stable
key，以及完成该接线所需的最窄 Dock freeze 例外；本文把 EW-02A 定义为该项的独立 admission batch，
不修改或掩盖 override 文档，也不要求执行前重复申请同一准入。
准入范围只覆盖 `EditorPaneKind`/`EditorPaneCatalog` 到 Pane Registry 的迁移，以及为完成该迁移必须触及
的 Dock freeze 文件和未来 schema migration。它不解冻 OVR-009 中其他中央清单。

EW-02A 只有同时满足以下条件才算获得准入收益：

1. 当前 Asset Browser、Console、Output、Hierarchy、Inspector 的正式 composition 各有真实 provider
   注册并被默认产品路径消费；没有业务 owner 的 planned Pane 不注册；
2. stable key + process-local typed identity、同时承担Draw/Availability的provider同批进入；
3. Layout Owner 与 composer 消费同一 frozen snapshot，原 `EditorPaneKind` dispatch 不再形成第二真值；
4. previous schema 到 stable key 的迁移边界和 EW-05A schema cutover 获得明确计划，不把 enum ordinal
   延续进新 schema；
5. Dock/UI freeze 例外只允许完成上述接线，不夹带新视觉或额外交互。

若实现只能得到“`CreateBuiltIn()` 改名为 `RegisterBuiltIns()`，其余 switch 不动”，触发 Stop/No-Go。

### 3.2 审查后保留的限制及其当前收益

| 限制 | 当前收益，为什么保留 |
|---|---|
| 无 DLL/plugin ABI、hot unload、运行中增删注册项 | 避免跨 ABI ownership、provider 悬空和持久布局在运行中失去定义；启动 Freeze 已满足当前扩展边界 |
| 单一 Scene Workspace、无 layout profile | 其他 Workspace 的 Pane 组成、跨 Workspace 浮窗和 Reset 语义尚未获批；提前建 schema 会制造第二次迁移 |
| 不替换 DGUI/Dear ImGui、不自研 Dock renderer | 现有 substrate 已能承担命中与物化；本任务缺口是产品 SSOT/事务，不是 renderer |
| 不建第二套 native window service | Application/backend 已是 Window、event、presentation、retirement owner；第二 owner 会直接破坏故障和销毁顺序 |
| 新 schema 不保存 native/runtime ID/blob | 保证重启、backend rebuild、DPI/显示器变化后的可迁移性和局部恢复 |
| Tool Station 不注册为普通 Pane | 已批准产品合同要求 Rail+Deck 绑定、专用 grip、无 Tab/Split；塞进普通 Pane 会丢失语义 |
| M4 Gate 前保持 MultiViewport Disabled | hidden-ready、no-fail reveal、retirement、DPI 未闭合前启用会把白窗/闪退暴露给用户 |
| EW-05A 前继续写 previous schema | 保持增量迁移可回退；EW-02A–EW-05A 只允许codec边界的显式key/ordinal adapter，cutover后删除writer侧adapter，不形成长期双身份 |
| lab/unit/backend capability 不作产品验收 | 防止“底层能跑”冒充正式 Editor 入口、持久化和恢复已经闭合 |
| 不混修 `editor-app` camera ArchMap 卫生问题 | 与 Pane/Dock 无因果关系，混入只扩大 diff 和回归面，不减少未来重做 |

## 4. Critical Path 与里程碑

```text
EW-00 Product Approval
  -> EW-01A -> EW-01B                         M0
  -> EW-02A -> EW-02B -> EW-02C -> EW-02D    M1a
  -> EW-03A -> EW-03B                         M1b
  -> EW-04A -> EW-04B -> EW-04C               M1c
  -> EW-05A                                   M1d cutover
  -> EW-06A..EW-06I                           M2 visible Dock capability
  -> EW-07A..EW-07E                           M3 recovery hardening
  -> EW-08A..EW-08G                           M4 Floating / native lifecycle
  -> EW-09A -> EW-09B -> EW-09C               final acceptance / deletion / closure
```

生产实现默认全部串行。以下工作可在同一批内部并行，但必须在一个提交前合并验证：

- model property tests 与 production model 实现；
- DGUI private unit tests 与 editor-app adapter tests；
- Windows/Linux host contract tests（不代表人工产品 Gate）；
- traceability/evidence 更新与测试日志整理。

不得并行修改同一个 owner、schema 或 formal product path，也不得跨批提前落未来 API。

### 4.1 里程碑定义

| 里程碑 | 完成定义 | 尚未完成 |
|---|---|---|
| M0 | 当前 accepted snapshot 与每个 mutation/fault 点被 characterization | 无新 Dock UX、无新 SSOT |
| M1a | 正式路径注册真实 Pane provider、Freeze Registry，并 shadow-validate 纯产品模型 | native 仍是实际 materializer authority |
| M1b | 正式路径只从 accepted product plan 单向物化 | 用户命令和新 schema 尚未完整切换 |
| M1c | Show/Hide/Reset/MoveDefault 原子走新 owner | 仍写 schema v3/blob |
| M1d | 新 writer + v3 read-only migration 同批 cutover，停止写 blob | 自由 Dock 尚未全部开放 |
| M2 | 主窗口批准的 Dock/Tab/Split/Bottom/Tool Station Dock UX 完成 | 无正式 Floating |
| M3 | hide/逐个恢复和损坏/环境恢复闭合 | MultiViewport 仍 Disabled |
| M4 | 正式 Floating、chrome、presentation、retirement、DPI Gate 完成 | 旧路径尚待 deletion Gate |
| Final | 全矩阵通过并删除旧 authority/blob 兼容 | 本计划完成 |

## 5. 产品实现矩阵

下表是 Gate，不复制 PRD全文：

| 产品单元 | 局部 Tab/Split | MainWorkArea outer | Workspace outer | Floating | 特殊规则 |
|---|---|---|---|---|---|
| Viewport | 禁止普通 Tab/Float | required structural leaf | 不可移除 | 禁止 | 始终唯一 |
| Utility：Asset/Console/Output | 同类 Tab、Split、Group Drag | 左/右/下 | 左/右/Bottom；顶部禁止 | 单 Pane/Tab/Split | Bottom 可收起 |
| Panel：Hierarchy/Inspector | 同类 Tab、Split、Group Drag | 左/右 | 左/右；顶部/Bottom 禁止 | 单 Pane/Tab/Split | 不进入 Utility Group |
| Tool Station | 不参与普通 Tab/Split | DockLeft/DockRight | 顶部/Bottom 禁止 | 整体 Floating | Rail+Deck 绑定；唯一 grip |

所有 topology 共同要求：矩形铺排无洞、无重叠；无空 Group、单 child Split、同轴套娃、循环或无限递归；
Preview 是最终 exact rectangle；尺寸不足不显示 target；Docked 无 X；X 只在 floating outer chrome 且只
Hide；single floating 无重复 Header/Tab，multi-tab 有 Tab Strip，split leaf 使用 single Header 或 Tab
Strip；hide 后逐个恢复，恢复顺序不得改变最终关系。三个 Utility 全拆开时最大有效 Split 深度为2，
五个核心 Pane同树时为4，任何主窗口/浮窗另有8层硬上限。

## 6. Traceability Matrix

| 产品合同 | 架构合同 | 实施批次 | 必须留下的验收证据 |
|---|---|---|---|
| PRD §1 Tool Station 绑定、左右 Dock、唯一 grip | runtime §4.3；window-hosts Host kinds | EW-02D、EW-06I、EW-08F | model tests + 正式 Editor 左右 Dock/Floating 人工视频或截图 |
| PRD §2.2–2.5 Tab/Group/Split/防递归 | runtime §5–§7 | EW-06C–EW-06E、EW-07D | topology/property tests + exact drop 人工 Gate |
| PRD §2.4、§5.2 顶部禁止与 scope | runtime §6、§11 | EW-06B、EW-06F、EW-06G | target matrix test；顶部永不出现 target 的正式录屏/截图 |
| PRD §2.7、§2.8 Floating chrome/X | window-hosts Outer Chrome/Close | EW-08C–EW-08F | single/tab/split chrome 人工矩阵；X 只 Hide |
| PRD §4 矩形铺排 | runtime §5–§6 | EW-02B、EW-02C、EW-06A、EW-07D | property tests：无洞/重叠/空节点/递归 |
| PRD §4.4 Bottom 唯一收起 | runtime §4.2 Bottom barrier | EW-02C、EW-06H | normalize tests + collapse/expand topology hash 不变 |
| PRD §5 exact preview | runtime §6 | EW-06A–EW-06G | proposal rect == committed rect 自动断言 + 人工 Gate |
| PRD §6 尺寸/overflow | runtime §5、§12 | EW-06A、EW-07D | usable/emergency minima 矩阵；无非法 target |
| PRD §7.1 按用户按项目保存 | runtime §10 | EW-05A | 新 schema round-trip、atomic save、重启人工 Gate |
| PRD §7.2 off-screen/DPI | runtime §10；window-hosts DPI | EW-07E、EW-08G | display topology tests + 跨屏/拔屏人工 Gate |
| PRD §7.3 missing/corruption/singleton | runtime §10 | EW-07C | 局部恢复矩阵；不 Reset 全 Workspace |
| PRD §2.4/§4/§6.7 普通 Pane 能力由类别/合同决定，不按来源硬编码 | OVR-009 Pane admission；runtime §3–§4 | EW-02A、EW-05A、EW-07C | 五个built-in provider验证同一注册合同；stable-key round-trip；unknown/unavailable 局部恢复 |
| PRD §2.8 逐个恢复 | runtime §4.4 visible/dormant | EW-07A、EW-07B | 任意恢复排列最终关系等价 property test |
| 无白窗、无半提交、可恢复错误不退出 | runtime §7、§9 | EW-01B、EW-04A、EW-08B、EW-08G | fault injection 全阶段 snapshot equality |

## 7. 旧组件处置表

| 组件 | 现在 | 改造窗口 | 删除/最终处置 Gate |
|---|---|---|---|
| `EditorSceneWorkspaceDocking` | 正式 facade，必须保留 | EW-02A 起内部委托新 owner；EW-03B 后不接受 native authority | EW-09B：调用方全部只见新 owner 后删除或缩成同名薄 composition facade |
| `EditorWorkspaceRuntime` / host reducer / drag transaction | 表达“整个 Workspace 在 Host 间移动” | M0 characterization；只复用可证明符合新 owner 的纯逻辑 | EW-09B：产品不支持 Workspace floating，删除无消费者旧泛化 |
| `EditorWindowHostRuntime` | 未接正式产品，保留代码/测试 | EW-08A 按 app-private adapter 边界重用或替换 | EW-09B：只保留正式路径消费的 Host control/runtime；删除旧 Workspace Host 语义 |
| `DguiDockRuntime` | 当前 native capture/materializer | EW-03A 增 stage/replay/discard；EW-03B 反转 authority | 永不删除 DGUI；EW-09B 删除仅为反向 authority 服务的 capture glue |
| native blob | schema v3 恢复事实之一 | EW-05A 前完整保留；EW-05A 只读迁移旧文件 | EW-05A cutover 后停止写；EW-09B 在全恢复 Gate 后删除 runtime兼容读取入口 |
| 三 Region shell | 正式 composer geometry | M1 兼容投影；M2 每开放一类 target 就缩小一块 authority | EW-09B：新 topology覆盖全部正式布局且人工 Gate 通过后删除固定 Region authority |
| `EditorPaneCatalog` / `EditorPaneKind` | 20项封闭 enum + 一次性 built-in 中心表；planned Pane 与真实 Pane 混装 | EW-02A 替换为启动期 Registry、真实 provider 与 frozen snapshot；previous schema codec 暂保 enum adapter | EW-05A 后新 schema只写stable key；EW-09B 删除无消费者 catalog/enum dispatch及迁移窗口外 adapter |

## 8. 验证命令目录

### 8.1 File Target Key

为避免后续批次反复写长路径，下列短语严格指向固定文件，不允许执行者自行扩张：

| 短语 | 精确文件 |
|---|---|
| owner files | `editor-app/app/workspace/editor_workspace_layout_owner.h/.cpp`（planned） |
| registry files | `editor-app/app/workspace/editor_pane_registry.h/.cpp`（planned；EW-02A 替换现有 `editor_pane_catalog.h/.cpp`，不得并存两套定义表） |
| model files | `editor-app/app/workspace/editor_workspace_layout_model.h/.cpp`（planned） |
| geometry files | `editor-app/app/workspace/editor_workspace_geometry.h/.cpp`（planned） |
| formal composer | `editor-app/app/product/composition/editor_scene_workspace_composer.cpp` |
| formal commit | `editor-app/app/product/editor_product_surface.h/.cpp` |
| shell layout | `editor-app/app/workspace/editor_workspace_shell_layout.h/.cpp` |
| persistence | `editor-app/app/workspace/editor_workspace_persistence.h/.cpp` |
| DGUI dock runtime | `engine/ui/dgui/dgui_dock_runtime.h/.cpp`、`dgui_dock_topology.h/.cpp` |
| Host adapter | `editor-app/app/workspace/editor_floating_host_control_adapter.h/.cpp`（planned） |

批次中单写 `editor_workspace_*.h/.cpp` 的路径均位于 `editor-app/app/workspace/`；单写
`test_editor_*.cpp` 均位于 `tests/unit/editor_app/`；单写 `test_dgui_*.cpp` 均位于
`tests/unit/dgui/`。除此之外不得把未列出的文件解释为隐含File Target。
`editor_product_surface.h/.cpp` 固定指 `editor-app/app/product/` 下文件；
`editor_scene_workspace_composer.cpp` 固定指 `editor-app/app/product/composition/` 下文件。

仅在实施批次执行；本次写计划不运行构建/CTest。

```powershell
# V00 Configure（build tree 不存在或 CMake 变更时）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja

# V01 Build formal Editor + relevant tests
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_editor_workspace_host_reducer duct_test_editor_workspace_drag_transaction duct_test_editor_workspace_runtime duct_test_editor_pane_runtime duct_test_editor_product_projection duct_test_editor_workspace_presets duct_test_editor_workspace_persistence duct_test_editor_window_host_runtime duct_test_dgui_dock_contracts

# V02 Workspace model/runtime tests
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_editor_workspace_(host_reducer|drag_transaction|runtime|presets|persistence)"

# V03 Pane + formal docking owner tests
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_editor_pane_runtime|duct_test_editor_product_projection|duct_test_editor_utility_pane_integration|duct_test_editor_scene_panel_integration"

# V04 DGUI Dock contracts
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_dgui_dock_contracts"

# V05 Window Host / Product UI Host
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_editor_window_host_runtime|duct_test_editor_product_ui_host"

# V06 Scoped full non-benchmark suite（里程碑/最终 Gate，不是每批默认）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure

# V07 Static boundaries（涉及 DGUI/editor-app 边界时）
python tools/check_include_boundaries.py
python tools/check_ui_architecture_boundaries.py

# V08 Document hygiene
git diff --check
python -m archmap.cli --repo-root . check

# V09 Scoped hidden multi-target GPU evidence（仅 EW-08B/EW-08G）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_vulkan_hidden_multi_target_presentation duct_test_d3d12_hidden_multi_target_presentation
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure -R "duct_test_(vulkan|d3d12)_hidden_multi_target_presentation"
```

不得为普通 Workspace 批次运行全量 GPU rendering gate。M4 只有触及真实 supplemental presentation/GPU
retirement 的批次才运行已有 multi-window GPU/integration gate；lab 结果只作底层证据，不能替代正式 Editor
人工 Gate。

## 9. EW-00 — Product Approval Gate（Completed）

- [x] 产品 PRD 已由用户于 2026-08-20 明确批准；批准内容 SHA-256 为
  `7e842021e5bc548dd1d587e5e1cafb219c5a835fcecaf6c7d20172ebba2f43c9`。
- [x] 架构文档仍为与该 PRD 一致的 planned target；批准只解除实施阻塞，不把 planned 能力写成已实现。
- [x] 当前实施范围只包含单一 Scene Workspace；Pane 类别与 Dock 矩阵以已批准 PRD 为准。启动期
  Pane Registry 属于本计划；树外插件加载、DLL/plugin ABI、hot unload、多 Workspace 和跨 Workspace
  浮窗仍不在本计划范围内。
- **用户结果：** 无 UI变化；这是开工授权，不是实现批。
- **Entry/Owner：** 无代码 mutation；由用户和文档状态控制。
- **File targets：** 只允许批准者修改产品 PRD状态；执行 agent 不自行修改。
- **错误/回退：** 未批准或批准内容不完整时保持 blocked。
- **测试/命令：** `git diff --check`；核对 PRD标题状态和 SHA。
- **完成证据：** 本节批准日期、用户明确批准记录和产品 PRD 内容 SHA-256。
- **Stop/No-Go：** 后续若产品合同被修改或重新标记为未批准，立即停止当前批次并重新执行 EW-00。
- **Commit：** 无功能提交；批准记录若需要提交，由用户单独处理。

## 10. M0 — 当前事实与故障边界

### EW-01A — Formal Entry Characterization

- **为什么现在做/前置：** EW-00；先冻结真实路径，避免新 model 只活在单测。
- **用户结果：** 正式 Editor 视觉和行为完全不变；价值是把当前输出、accepted state 与保存结果锁成迁移基线。
- **Entry/Owner：** `EditorRenderPath -> Workbench -> ProductSurface -> Composer ->
  EditorSceneWorkspaceDocking/DguiDockRuntime -> Commit/AbortFrame`；当前 owner 不变。
- **File targets：**
  - `tests/unit/editor_app/test_editor_scene_workspace_docking.cpp`
  - `tests/unit/editor_app/test_editor_workspace_persistence.cpp`
  - `tests/unit/editor_app/test_editor_workspace_runtime.cpp`
  - `editor-app/app/product/editor_product_surface.cpp`（仅增加可测试 seam 时）
  - `tests/unit/editor_app/test_editor_product_projection.cpp`（正式路径投影断言）
- **状态/API：** 定义 test-only `AcceptedWorkspaceSnapshot` helper，完整捕获 document、Pane state、三 Region
  topology/revision、shell、active Pane、native blob presence；不得成为 production public type。
- **不变量：** characterization 不改变任何 mutation 顺序、默认布局、schema 或 MultiViewport policy。
- **错误/回退：** 测试 helper 序列化失败即测试失败；不在产品中吞错。
- **自动测试矩阵：** 默认启动、Show/Hide/Reset、native observation、Commit 成功、Abort 前无 mutation、
  capture ProductOnly/NativeSnapshot、重新加载 v3。
- **人工 Gate：** 无；视觉必须保持不变。
- **验证命令：** V01、V02、V03。
- **完成证据：** 当前正式调用链每段至少一条测试；snapshot 字段清单入测试注释；所有基线绿。
- **Stop/No-Go：** 发现正式路径绕过 `EditorSceneWorkspaceDocking` 或存在另一持久化 owner，停下修订计划。
- **Commit：** `test(editor): characterize formal workspace entry path`

### EW-01B — Fault Injection 与 Abort 边界

- **为什么现在做/前置：** EW-01A；M1 前必须证明哪些 mutation 无法被 `AbortFrame()` 撤销。
- **用户结果：** 无 UI变化；为后续“错误不闪退且不半提交”提供可重复证据。
- **Entry/Owner：** 在正式 Commit 调用链注入 test-owned fault；ProductSurface 仍负责 pending frame，Docking
  仍是当前 mutation owner。
- **File targets：**
  - `editor-app/app/product/editor_product_surface.h/.cpp`
  - `editor-app/app/workspace/editor_scene_workspace_docking.h/.cpp`
  - `tests/unit/editor_app/test_editor_scene_workspace_docking.cpp`
  - `tests/unit/editor_app/test_editor_product_projection.cpp`
  - `tests/unit/editor_app/editor_workspace_fault_injection_test_support.h`（planned，test-only）
- **状态/API：** test-only stage enum 覆盖 observe、close/show/hide/reset、finalize materialization、capture；
  production build 不暴露可变全局 fault registry。
- **不变量：** `AbortFrame()` 只清 pending 的当前事实必须有测试；不得声称它已 rollback Dock mutation。
- **错误/回退：** 每个 fault 后比较 EW-01A 完整 snapshot，记录哪些字段已变；M1c 前保持红色 characterization
  或明确 expected-difference，不用 silent restore 掩盖。
- **自动测试矩阵：** 每个 stage before/after fault；Commit 中途 Err；Abort；下一帧重入；诊断只出现一次。
- **人工 Gate：** 无。
- **验证命令：** V01、V02、V03。
- **完成证据：** fault-stage 表和 before/after 差异均由测试锁定。
- **Stop/No-Go：** 若注入必须污染 release ABI 或引入全局 Service/EventBus，停下改用构造依赖/test friend。
- **Commit：** `test(editor): characterize workspace commit fault boundaries`

## 11. M1a — 纯产品 Model、Default、Validate、Normalize

### EW-02A — Deep Owner Skeleton 与 Startup Pane Registry Freeze

- **为什么现在做/前置：** EW-01B；以本节作为 OVR-009 Pane 项的独立 admission batch，先把真实
  provider、稳定身份与唯一 owner 一起接上，但不改变视觉和 native authority。
- **用户结果：** 无视觉变化；正式 Editor 启动时注册当前真实普通 Pane，初始化完成后 Freeze，运行期
  布局只读同一份 Registry snapshot。
- **Entry/Owner：** `EditorWorkbench::Initialize` 创建唯一 mutable `EditorPaneRegistry`；
  Asset Browser、Console、Output、Hierarchy、Inspector 的 product provider 逐项调用 typed
  `RegisterPane`；注册完成后 `Freeze()` 产出 move-only immutable `FrozenEditorPaneRegistry`，并移交
  `EditorProductSurface::Create` 持有。Registry mutation capability 不进入 frame/runtime service。
  ProductSurface先拥有frozen Registry再构造Layout Owner；`EditorWorkspaceLayoutOwner`与composer借用
  同一snapshot，前者拥有布局，后者通过注册provider绘制/查询可用性。
- **File targets：**
  - `editor-app/app/workspace/editor_workspace_layout_owner.h/.cpp`（planned）
  - `editor-app/app/workspace/editor_workspace_layout_model.h/.cpp`（planned）
  - registry files
  - `editor-app/app/workspace/editor_pane_catalog.h/.cpp`（迁移并删除，不保留 parallel catalog）
  - `editor-app/app/workspace/editor_pane_runtime.h/.cpp`
  - `editor-app/app/workspace/editor_scene_workspace_docking.h/.cpp`
  - `editor-app/app/product/composition/editor_scene_workspace_composer.cpp`
  - `editor-app/app/product/editor_product_surface.h/.cpp`
  - `editor-app/app/workbench/editor_workbench.h/.cpp`
  - `editor-app/app/CMakeLists.txt`
  - `tests/unit/editor_app/test_editor_workspace_runtime.cpp`
  - `tests/unit/editor_app/test_editor_workspace_layout_model.cpp`（planned，加入 runtime target）
  - `tests/unit/editor_app/test_editor_pane_registry.cpp`（planned，加入 runtime target）
  - `docs/architecture/04-editor/editor-workspace-runtime.md`
- **状态/API：** target concepts：
  - `EditorPaneStableKey`：非空、稳定、可版本迁移的字符串合同；新 schema只保存该 key；
  - `EditorPaneTypeId`：Freeze时分配的process-local typed handle，只在本次运行使用，绝不持久化；
  - `EditorPaneRegistration`：stable key、title/icon、category、multiplicity、capabilities、size contract、
    default placement、`unique_ptr<IEditorPaneProvider>`（或等价owned typed provider）；provider同时提供
    `Availability(typed context)`与`Draw(typed frame context)`，形状参考现有
    `RenderRuntimePipelineRegistry`的owned provider边界，不复制其rendering语义；
  - `EditorPaneRegistry::RegisterPane(...)`、`Freeze()`、`FrozenEditorPaneRegistry::Resolve(...)`；具体名称可
    按项目惯例调整，但 Register -> Freeze -> read-only 生命周期不可改变；
  - `EditorWorkspaceLayoutOwner::Create(frozenRegistry, ...)`、`SnapshotForFrame()`。
  provider 生命周期由ProductSurface持有的frozen Registry明确拥有；provider通过每次调用传入的typed context
  借用 domain service，禁止捕获 `EngineContext` service bag或调用全局 locator。
- **不变量：** stable key唯一且非空；TypeId不跨进程/不落盘；每个可注册普通 Pane必须有非空owned
  provider且同时实现Draw/Availability；注册顺序不决定默认位置/Tab顺序，TypeId数值即使随注册顺序
  改变也不得影响任何产品结果；Freeze恰好一次；Freeze后无可达mutation API；
  Layout Owner/composer共享同一snapshot；Viewport是结构叶而非注册Pane；Tool Station不注册；没有真实
  provider的Materials/Animation/Profiler Pane不注册；不持久化enum ordinal/hash/display name。
- **previous schema边界：** `EditorPaneKind` 只允许留在previous-schema codec中。EW-02A–EW-05A期间，
  reader把旧ordinal显式映射为stable key，旧writer只在codec边界把stable key显式映射回旧ordinal；
  accepted model、runtime provider dispatch和新schema不得继续使用。该最窄双向adapter保留到EW-05A
  cutover/支持窗口Gate，不得扩散成第二 identity；cutover后writer侧映射立即删除。
- **错误/回退：** duplicate key、空key、缺provider、非法descriptor、formal bootstrap注册了无真实产品
  owner的Pane、double freeze
  或 required Scene Pane缺失均使正式初始化显式失败；unknown/unavailable persisted key进入局部恢复，
  不 fallback 到第二表、不静默构造默认provider。当前visual topology仍由旧Docking提供。
- **自动测试矩阵：** 每个真实Pane由自己的provider成功注册；duplicate/empty key、null provider、
  provider Availability/Draw返回typed Err、illegal capability/category/size/default、Viewport/Tool Station
  rejection；formal frozen snapshot精确包含五个真实普通Pane且不含Materials/Animation/Profiler key；Freeze
  后lookup/iteration确定性、unknown lookup、TypeId不序列化、registration order permutation；provider
  availability与draw各从formal composition调用一次；formal path只有一个snapshot identity；旧ordinal到
  stable key双向全映射且未知ordinal/不可编码key显式失败。
- **人工 Gate：** 无，视觉必须完全一致；对比当前正式Editor默认截图。
- **验证命令：** V00（新增/删除CMake file）、V01、V02、V03、V07、V08。
- **完成证据：** CodeGraph证明正式启动路径逐项Register并Freeze；五个真实普通Pane经provider绘制；
  `EditorPaneCatalog::CreateBuiltIn()`和composer/owner中的`EditorPaneKind` dispatch不再是产品路径；
  Registry snapshot有唯一owner/consumer链；当前截图无差异。
- **Stop/No-Go：** 实现范围超出本节3.1已批准的OVR-009准入、仍需第二份switch/catalog、provider依赖全局service
  locator、Freeze后仍能增删条目、需要DLL/plugin ABI/hot unload、或EW-05A无法把stable key写入新schema
  时停下；不得退回closed enum或只做重命名。
- **Commit：** `refactor(editor): freeze startup pane registry`

### EW-02B — Product Topology、Default 与 Validate

- **为什么现在做/前置：** EW-02A；建立可表达 PRD矩形树的最小模型。
- **用户结果：** 无视觉变化；owner 将旧三 Region 默认布局投影为新 product topology 并 shadow-validate。
- **Entry/Owner：** formal Docking 创建 preset 后交 owner 构造 candidate；旧 Region 仍负责实际绘制。
- **File targets：**
  - `editor_workspace_layout_model.h/.cpp`（planned）
  - `editor_workspace_layout_owner.h/.cpp`（planned）
  - `editor_scene_workspace_defaults.h/.cpp`
  - `editor_workspace_presets.h/.cpp`
  - `tests/unit/editor_app/test_editor_workspace_layout_model.cpp`（planned）
  - `tests/unit/editor_app/test_editor_workspace_presets.cpp`
- **状态/API：** target variant `PaneGroup | Split | MainWorkArea | BottomRegion`；`BuildDefaultLayout()`、
  `ValidateLayout()`；node identity 只在 product model 内稳定，不借用 `ImGuiID`/`DguiDockHostId`。
- **不变量：** required Viewport 恰好一次；Group 非空、同 category、active member；Split 2..N child；
  weights finite/positive；无循环、重复 node、重复单实例；深度策略严格为Utility三Pane有效深度2、五个
  核心Pane有效深度4、任意Host硬上限8，规则集中在一个产品policy中。
- **错误/回退：** shadow validation Err 记录 diagnostic 并阻止该批完成，不替换当前 UI。
- **自动测试矩阵：** 默认 tree golden-as-structure（非 native ID）、所有非法节点、重复 singleton、循环、
  depth boundary、权重边界、4096 deterministic generated layouts。
- **人工 Gate：** 无。
- **验证命令：** V01、V02、V03。
- **完成证据：** 每帧正式 default topology 可由 owner 验证；旧 UI输出不变。
- **Stop/No-Go：** 默认 product tree 无法无损表达当前批准布局时停下同步 PRD/架构，不增加特殊 node。
- **Commit：** `feat(editor): model validated scene workspace topology`

### EW-02C — Normalize 与 Bottom Semantic Barrier

- **为什么现在做/前置：** EW-02B；后续拖动前先定义掉空洞、套娃和 Bottom 范围漂移。
- **用户结果：** 无视觉变化；旧 topology 仅被 shadow-normalize 并比较语义。
- **Entry/Owner：** owner 内部 `NormalizeCandidate`；formal path 每次 accepted snapshot 构造后调用。
- **File targets：**
  - `editor_workspace_layout_model.h/.cpp`（planned）
  - `editor_workspace_layout_owner.cpp`（planned）
  - `editor_workspace_shell_layout.h/.cpp`
  - `tests/unit/editor_app/test_editor_workspace_layout_model.cpp`（planned）
  - `tests/unit/editor_app/test_editor_workspace_shell_layout.cpp`
- **状态/API：** `BottomRegion {content, visibility, lastExpandedExtent}` 是 wrapper/barrier；不使用 node range
  或 remap 猜范围。Normalize 顺序固定为 invalid/duplicate -> empty group -> empty/single split -> same-axis
  flatten（不跨 wrapper）-> weights -> semantic validation。
- **不变量：** `N(N(x)) == N(x)`；Bottom 最多一个且只含 Utility；collapse 不改 content topology；
  MainWorkArea/Bottom 即使单 child 仍保留；无空节点和同轴套娃。
- **错误/回退：** normalize 失败不接受 candidate；保留旧 accepted revision和完整 diagnostic path。
- **自动测试矩阵：** 幂等/property、跨 barrier 同轴 split、空 Bottom、collapse hash、move in/out candidate、
  deeply nested input、max depth、无洞矩形前置。
- **人工 Gate：** 无。
- **验证命令：** V01、V02。
- **完成证据：** product Bottom范围不依赖 native tree或几何猜测；property tests 全绿。
- **Stop/No-Go：** 需要复制第二棵 collapsed topology 或 remap 才能保留 Bottom 时立即停。
- **Commit：** `feat(editor): normalize workspace topology with bottom barrier`

### EW-02D — Visible/Dormant Host 与 Tool Station State

- **为什么现在做/前置：** EW-02C；先把最终状态语义建好，M2/M3/M4 才不返工。
- **用户结果：** 无视觉变化；正式路径 shadow-project 当前 Tool Rail/Deck 和主 Host 状态。
- **Entry/Owner：** Layout Owner 独占 Host sets 和 Tool Station；composer 只消费 immutable snapshot。
- **File targets：**
  - `editor_workspace_layout_model.h/.cpp`（planned）
  - `editor_workspace_layout_owner.h/.cpp`（planned）
  - `editor_workspace_shell_layout.h/.cpp`
  - `tests/unit/editor_app/test_editor_workspace_layout_model.cpp`（planned）
  - `tests/unit/editor_app/test_editor_workspace_runtime.cpp`
- **状态/API：** `VisibleFloatingHost`/`DormantFloatingHost` 互斥 variant；
  `ToolStationState {visibility,lastVisiblePlacement,savedFloatingGeometry,deckState}`；target names 可调整。
- **不变量：** Host ID 只在一个 set；visible 只有 visible root，dormant 只有 dormant root；Tool Station
  不进 Pane tree；Show 恢复恰好一个 station 到 last placement。
- **错误/回退：** shadow projection 不匹配即 diagnostic/test failure；当前仍不创建辅助窗口。
- **自动测试矩阵：** duplicate Host ID、visible+dormant conflict、dormant graph validity、Tool Station
  hide/show、left/right/floating saved placement、invalid geometry。
- **人工 Gate：** 无。
- **验证命令：** V01、V02、V03。
- **完成证据：** 正式每帧 snapshot 包含这些产品状态但视觉完全不变。
- **Stop/No-Go：** 需要把 Tool Station 拆成两个 Pane 或保存 visibility+set 双重事实时停下。
- **Commit：** `feat(editor): model host visibility and tool station state`

## 12. M1b — DGUI One-way Materialization

### EW-03A — DGUI Stage / Replay / Discard Seam

- **为什么现在做/前置：** EW-02D；先给 DGUI 可丢弃 staging，再反转 authority。
- **用户结果：** 无视觉变化；当前 native capture/restore/blob 完整保留。
- **Entry/Owner：** DGUI private runtime 接受 owner 生成的 immutable plan；不理解 Pane category/Bottom。
- **File targets：**
  - `engine/ui/dgui/dgui_dock_runtime.h/.cpp`
  - `engine/ui/dgui/dgui_dock_topology.h/.cpp`
  - `engine/ui/dgui/dgui_dock_materialization.h/.cpp`（planned；仅在现有 runtime 无法保持深接口时新增）
  - `engine/ui/dgui/CMakeLists.txt`（若新增文件）
  - `tests/unit/dgui/test_dgui_dock_runtime_topology.cpp`
  - `tests/unit/dgui/test_dgui_dock_runtime_lifecycle.cpp`
  - `tests/unit/dgui/test_dgui_dock_materialization.cpp`（planned，加入 dock contracts）
- **状态/API：** target concepts `StageMaterialization(plan)`、`ReplayStaged(token)`、`PublishStaged(token)`、
  `DiscardStaged(token)`；token generation-bound、host-scoped、single-use。
- **不变量：** staging 不改 accepted product state；discard 清干净 native mapping；public header无 ImGui type；
  current capture APIs不删除。
- **错误/回退：** stage/replay 任一 Err 都 discard；cleanup no-throw但把 contract failure延迟到下一显式调用。
- **自动测试矩阵：** success、invalid plan、stale token、wrong host/generation、replay mismatch、discard twice、
  fault at each native step、current capture regression。
- **人工 Gate：** 无，像素/交互保持不变。
- **验证命令：** V00（若 CMake改动）、V01、V04、V07。
- **完成证据：** 新 seam 有 unit evidence；旧 capture/blob tests 仍全绿。
- **Stop/No-Go：** seam 要暴露 `ImGuiDockNode`/`ImGuiID` 或让 DGUI保存 product category时停下。
- **Commit：** `feat(dgui): add discardable dock materialization staging`

### EW-03B — Formal Path Authority Cutover（Persistence 暂不切）

- **为什么现在做/前置：** EW-03A；让产品 topology 真正成为正式帧的唯一布局输入。
- **用户结果：** 视觉和已允许交互保持不变；内部不再由 settled native tree决定 accepted product layout。
- **Entry/Owner：** ProductSurface/Composer 从 Layout Owner snapshot 建 plan，DGUI stage/replay；Commit 发布
  product revision与mapping；Abort discard。`ObserveTopology` 不再更新 accepted product topology。
- **File targets：**
  - `editor_workspace_layout_owner.h/.cpp`（planned）
  - `editor_scene_workspace_docking.h/.cpp`
  - `editor_scene_workspace_composer.cpp`
  - `editor_product_surface.cpp`
  - `tests/unit/editor_app/test_editor_scene_workspace_docking.cpp`
  - `tests/unit/editor_app/test_editor_product_projection.cpp`
  - `tests/unit/dgui/test_dgui_dock_runtime_native_interaction.cpp`
- **状态/API：** target `BuildMaterializationPlan()`、`AcceptMaterialization()`、`DiscardMaterialization()`；
  native observation缩为 input/focus/geometry事实。schema v3 writer/blob仍保留兼容，不能反夺 authority。
- **不变量：** 同一 accepted revision只产生一个 plan；Draw不改产品 state；Abort discard staged mapping；
  native tree不能反写 product root。
- **错误/回退：** stage/replay失败返回 owner `Recovered` diagnostic并保留旧 accepted snapshot/mapping；
  renderer/device error不伪装 layout recovery。
- **自动测试矩阵：** native tree drift、active drag transient、stage failure、Commit success、Abort、下一帧 replay、
  v3/blob capture兼容。
- **人工 Gate：** 无新增 UX，但必须启动正式 Editor核对默认布局、Show/Hide/Reset与旧版一致。
- **验证命令：** V01、V02、V03、V04、V07。
- **完成证据：** 删除正式路径对 `ObserveTopology` authority的调用；CodeGraph证明新 owner在真实链路。
- **Stop/No-Go：** 为保持 UI必须再次从 native snapshot重建 product topology时停下修 seam。
- **Commit：** `refactor(editor): make product topology drive dock materialization`

## 13. M1c — 正式命令、Outcome、Diagnostic、Rollback

### EW-04A — Atomic Candidate 与 Recoverable Outcome

- **为什么现在做/前置：** EW-03B；正式命令前先关闭 Abort无法回滚 mutation的缺口。
- **用户结果：** 无新控件；布局内部失败时保持上一布局，不因 recoverable Dock fault退出 Editor。
- **Entry/Owner：** ProductSurface把 typed intent交 Layout Owner；owner执行 clone/apply/validate/normalize/
  solve/stage/commit；Surface只消费 closed outcome。
- **File targets：**
  - `editor_workspace_layout_owner.h/.cpp`（planned）
  - `editor_workspace_transaction.h/.cpp`（planned；仅 owner文件无法保持可读时新增）
  - `editor_workspace_diagnostics.h/.cpp`（planned；bounded typed record，不建 EventBus）
  - `editor_product_surface.cpp`
  - `tests/unit/editor_app/test_editor_workspace_runtime.cpp`
  - `tests/unit/editor_app/test_editor_scene_workspace_docking.cpp`
- **状态/API：** `LayoutActionOutcome = Applied | Cancelled | Recovered`；accepted revision单调；candidate
  私有；diagnostic含 operation/stage/revision/error/recovery，不含第二状态机。
- **不变量：** 所有可失败工作在 no-fail swap前；一次 intent最多一次 outcome；Recovered不改 accepted
  snapshot；dirty只随 Applied改变。
- **错误/回退：** 复用 EW-01B所有 fault点，逐字段 snapshot equality；写盘错误不在本批处理。
- **自动测试矩阵：** 每阶段 fault、stale revision、double commit、discard cleanup、diagnostic once、下一帧可用。
- **人工 Gate：** 无；可用 test hook触发 recoverable fault时正式 Editor不得退出，但不要求生产 UI按钮。
- **验证命令：** V01、V02、V03、V04。
- **完成证据：** EW-01B expected differences全部变为 snapshot equality或明确外部 fatal classification。
- **Stop/No-Go：** no-fail commit后仍需分配、校验、调用可失败DGUI操作时停下重排事务。
- **Commit：** `feat(editor): commit workspace mutations atomically`

### EW-04B — Show / Hide / Reset 正式路径

- **为什么现在做/前置：** EW-04A；先迁移已有用户命令，验证owner真实消费。
- **用户结果：** Window菜单Show/Hide和Reset行为保持一致；错误时静默保留旧布局并写内部diagnostic。
- **Entry/Owner：** Main menu intent -> ProductSurface Commit -> Layout Owner command -> DGUI plan。
- **File targets：**
  - `editor_workspace_layout_owner.h/.cpp`（planned）
  - `editor_scene_workspace_docking.h/.cpp`
  - `editor_product_surface.cpp`
  - `editor_workspace_presets.h/.cpp`
  - `tests/unit/editor_app/test_editor_scene_workspace_docking.cpp`
  - `tests/unit/editor_app/test_editor_utility_pane_integration.cpp`
  - `tests/unit/editor_app/test_editor_scene_panel_integration.cpp`
- **状态/API：** typed `ShowPane`、`HidePane`、`ResetWorkspaceLayout`；隐藏保存恢复anchor；Reset只作用当前
  Scene Workspace。
- **不变量：** Viewport不可Hide；single-instance不复制；Reset原子；Docked无X；当前仍无自由Floating。
- **错误/回退：** 无合法anchor时使用产品default placement并记录Recovered/Info；非法candidate整体rollback。
- **自动测试矩阵：** 每个已注册且available的Scene Pane show/hide、already visible/hidden、provider转为
  unavailable、unknown stable key、Viewport reject、Reset from mutated tree、fault matrix、dirty revision。
- **人工 Gate：** 正式 Editor逐个Show/Hide/Reset；视觉和现状一致，无错误弹窗/闪退。
- **验证命令：** V01、V02、V03。
- **完成证据：** 正式menu命令不再直接调用旧PaneRuntime mutation。
- **Stop/No-Go：** 需保留一份并行open bool与tree membership才能工作时停下消除双真值。
- **Commit：** `refactor(editor): route pane visibility through layout owner`

### EW-04C — Move Pane / Group to Default

- **为什么现在做/前置：** EW-04B；实现PRD明确的逐项归位，不用全Reset。
- **用户结果：** Pane或完整Tab Group可原子移回默认位置；只恢复所选payload。
- **Entry/Owner：** Pane/Group context command intent -> ProductSurface Commit -> Layout Owner。
- **File targets：**
  - `editor_workspace_layout_owner.h/.cpp`（planned）
  - `engine/ui/editor_widgets/duct_workspace_tab_strip.h/.cpp`
  - `editor-app/app/product/composition/editor_scene_workspace_composer.cpp`
  - `editor_product_surface.cpp`
  - `tests/unit/editor_app/test_editor_workspace_runtime.cpp`
  - `tests/unit/editor_app/test_editor_scene_workspace_docking.cpp`
- **状态/API：** typed `MovePaneToDefault(PaneInstanceId)`、`MoveGroupToDefault(PaneGroupId)`；target名称
  可按项目调整，语义不可改。
- **不变量：** source remove+normalize+default insert+anchor更新+dirty同一事务；Group保留Tab顺序/active；
  不能实现为两次Hide/Show；一次只恢复一个payload。
- **错误/回退：** default target不可用、尺寸不合法、stage失败均保留旧snapshot；diagnostic说明stage。
- **自动测试矩阵：** Pane/Group、source split collapse、empty floating placeholder（模型态）、Bottom、already
  default、invalid ID、fault injection。
- **人工 Gate：** 正式Editor分别移动单Pane和多Tab Group，确认其余布局不动。
- **验证命令：** V01、V02、V03。
- **完成证据：** command从真实菜单进入owner；snapshot和dirty断言通过。
- **Stop/No-Go：** UI没有明确Pane/Group drag/context target可承载命令时停下请用户确认入口，不新增特殊按钮。
- **Commit：** `feat(editor): move panes and groups to default placement`

## 14. M1d — Schema Cutover

### EW-05A — New Product Schema + v3 Read-only Migrator

- **为什么现在做/前置：** EW-04C；新owner和正式命令稳定后一次切断blob writer。
- **用户结果：** 重启后布局按项目恢复；旧v3用户文件首次读取可迁移；不要求用户Reset。
- **Entry/Owner：** Workbench `LoadLayoutIfNeeded`/shutdown capture -> Layout Owner codec；仍走当前用户项目路径。
- **File targets：**
  - `editor_workspace_persistence.h/.cpp`
  - `editor_workspace_layout_owner.h/.cpp`（planned）
  - `editor_workbench.cpp`
  - `tests/unit/editor_app/test_editor_workspace_persistence.cpp`
  - `tests/fixtures/editor_workspace_layout/`（planned，仅确定性文本fixtures）
- **状态/API：** 新schema version在实现时明确递增；production标识使用
  `ReadPreviousWorkspaceLayout`/`MigrateWorkspaceLayout`，禁止`V3`/`Legacy`/`Compat`命名；新document只含
  product topology、Bottom、Tool、visible/dormant Host、saved geometry、anchors、Pane stable keys。
- **不变量：** 同批进入新writer和v3 read-only migrator；cutover前旧writer/blob不删；cutover后不写
  blob/native IDs；migrator不修改源文件；首次new atomic save成功后才替代。
- **错误/回退：** migrate/validate/write失败保留旧文件和accepted memory，保持dirty并记录diagnostic；
  不覆盖损坏文件，不退出Editor。
- **自动测试矩阵：** previous schema有/无blob、损坏blob、每个旧`EditorPaneKind` ordinal到stable key、
  valid new round-trip、unknown version、unknown/unregistered key、provider unavailable、truncated/local
  corruption、atomic temp/rename failure、missing Pane、duplicate singleton、断言输出无enum ordinal、
  runtime TypeId或`dock_host blob`。
- **人工 Gate：** 用真实v3项目启动、修改布局、退出、重进；确认新文件和布局，无错误弹窗。
- **验证命令：** V01、V02、V03；里程碑追加V06；V08只记录已有camera ArchMap blocker，不混修。
- **完成证据：** writer字节检查无blob/native ID/runtime TypeId/enum ordinal；previous schema fixture只读
  迁移到Pane stable key；正式重启证据。
- **Stop/No-Go：** 新writer或migrator不能在同一提交完成，禁止cutover；不得先停写旧格式。
- **Commit：** `feat(editor): cut over workspace product layout schema`

## 15. M2 — 渐进开放主窗口 Dock 能力

M2 每批只增加一种用户能力。所有批次继续使用正式主窗口，MultiViewport保持Disabled。

### EW-06A — Drag Proposal、Guide 与 Exact Preview

- **为什么现在做/前置：** EW-05A；所有Drop操作必须先共享同一个proposal/geometry事实。
- **用户结果：** 拖动已批准的Pane Tab时出现drag ghost、合法guide和最终矩形preview；本批放手一律Cancel，
  不改变布局。
- **Entry/Owner：** DGUI pointer/drag observation -> composer -> Layout Owner `BeginDrag/UpdateDrag` -> immutable
  `DragPresentation` -> DGUI canvas绘制。
- **File targets：**
  - `editor_workspace_layout_owner.h/.cpp`（planned）
  - `editor_workspace_geometry.h/.cpp`（planned；owner内部pure solver）
  - `editor_scene_workspace_composer.cpp`
  - `engine/ui/editor_widgets/duct_workspace_dock_preview.h/.cpp`（planned）
  - `editor-app/app/CMakeLists.txt`、`engine/ui/editor_widgets/CMakeLists.txt`（仅新增文件时）
  - `tests/unit/editor_app/test_editor_workspace_drag_transaction.cpp`
  - `tests/unit/editor_app/test_editor_workspace_layout_model.cpp`（planned）
- **状态/API：** `DockProposal {baseRevision,payload,targetScope,targetNode,operation,solvedRects,preview,token}`；
  `BeginDrag/UpdateDrag/CancelDrag`。Preview/commit以后必须复用该token。
- **不变量：** 顶部无target；尺寸不足不显示；rect finite、无洞/重叠；stale revision/DPI/host geometry使token
  失效；Draw只返回presentation。
- **错误/回退：** solver/geometry错误取消drag并记diagnostic，不改变layout；Esc/pointer release outside取消。
- **自动测试矩阵：** current leaf/MainWorkArea/Workspace候选、四边edge、顶部reject、minima、separator、
  stale token、zero/narrow host、100/125/150/200% logical geometry。
- **人工 Gate：** 正式Editor验证ghost/guide/preview，无Drop mutation；preview不是固定百分比假框。
- **验证命令：** V01、V02、V03、V04。
- **完成证据：** exact rect来自solver；截图覆盖合法/非法/窄区域。
- **Stop/No-Go：** DGUI另算一份preview或实现需要读取raw DockNode geometry时停下。
- **Commit：** `feat(editor): preview exact workspace dock proposals`

### EW-06B — Single Pane / Current Leaf Commit

- **为什么现在做/前置：** EW-06A；先开放最小、局部、可逆的真实Drop。
- **用户结果：** 单Pane可在当前合法leaf内Tab插入或围绕leaf落到批准方位；顶部仍无target。
- **Entry/Owner：** drag token -> ProductSurface finalized intent -> Layout Owner `CommitDrag` -> DGUI stage -> atomic commit。
- **File targets：** owner/model/geometry planned files；`editor_scene_workspace_composer.cpp`；
  `editor_product_surface.cpp`；`test_editor_workspace_drag_transaction.cpp`；
  `test_editor_scene_workspace_docking.cpp`。
- **状态/API：** payload `PaneInstanceId`；operations `InsertTabAtIndex`、`SplitLeafBefore/After`；命名可调。
- **不变量：** payload单实例；source与target同一transaction；不产生空source；category合法；committed rect
  等于proposal rect；depth/minima满足。
- **错误/回退：** stale/invalid/failed stage只Cancelled或Recovered；source保持原位。
- **自动测试矩阵：** same leaf tab、left/right/top/bottom local split（仅产品允许的局部方向）、source collapse、
  self-drop no-op、category reject、faults。
- **人工 Gate：** 正式Editor逐方向Drop；放手结果与preview一致；Undo不在本产品合同内不得临时伪造。
- **验证命令：** V01、V02、V03、V04。
- **完成证据：** first visible Dock路径完整闭合且重启可恢复。
- **Stop/No-Go：** 只能依靠native auto-dock而无法提交product proposal时停下。
- **Commit：** `feat(editor): dock single panes within current leaves`

### EW-06C — Tab Reorder 与 Merge

- **为什么现在做/前置：** EW-06B；先完成Group内部最常用行为，再做Group Drag。
- **用户结果：** 同类Pane可精确插入Tab位置、重排、合并；active Tab行为稳定。
- **Entry/Owner：** DGUI tab drag observation -> owner proposal -> atomic commit -> materialization。
- **File targets：** owner/model files；`dgui_dock_runtime.*`（只扩typed observation）；composer；
  `test_dgui_dock_runtime_native_interaction.cpp`；`test_editor_workspace_drag_transaction.cpp`。
- **状态/API：** `InsertTabAtIndex`/`ReorderTab`；native payload只作为输入事实，不成为identity。
- **不变量：** Utility/Panel不混；Group非空；Tab顺序和active唯一；single Tab仍有产品drag handle；无X。
- **错误/回退：** invalid index/category/stale drag取消；native transient不反写product。
- **自动测试矩阵：** first/middle/last、same index no-op、active/non-active、cross-category reject、overflow strip、faults。
- **人工 Gate：** Asset/Console/Output与Hierarchy/Inspector分别重排/合并，Tab视觉和命中正常。
- **验证命令：** V01、V02、V03、V04。
- **完成证据：** product order是唯一持久化事实；重启顺序不变。
- **Stop/No-Go：** active Tab必须由DGUI ini恢复才能正确时停下。
- **Commit：** `feat(editor): reorder and merge workspace tabs`

### EW-06D — Group Drag

- **为什么现在做/前置：** EW-06C；Group已有稳定顺序/active语义后才能整体移动。
- **用户结果：** Group drag入口移动完整Tab Group；不会只拖active Pane。
- **Entry/Owner：** group handle -> `PaneGroupId` payload -> same proposal/commit pipeline。
- **File targets：** owner/model files；`engine/ui/editor_widgets/duct_workspace_tab_strip.h/.cpp`；
  `engine/ui/editor_widgets/duct_panel_shell.h/.cpp`；composer；drag transaction tests；pane integration tests。
- **状态/API：** payload variant新增`PaneGroupId`；Group snapshot包含ordered panes/active/category。
- **不变量：** 原Group顺序/active保持；source/target原子；不能拆组；single Pane payload语义不变。
- **错误/回退：** target不接完整Group、size/depth不满足或stage失败则整体不动。
- **自动测试矩阵：** Group->empty leaf、Group->same-category Tab、Group->Split、self/descendant target reject、
  source collapse、faults。
- **人工 Gate：** 拖完整Asset/Console/Output Group，确认ghost/preview/结果都是完整组。
- **验证命令：** V01、V02、V03、V04。
- **完成证据：** group payload从唯一handle进入正式owner；无按显示名推断。
- **Stop/No-Go：** UI没有独立group handle或会与single-tab drag歧义时停下请用户确认，不猜手势。
- **Commit：** `feat(editor): move workspace tab groups atomically`

### EW-06E — Recursive Local Split

- **为什么现在做/前置：** EW-06D；在局部完成任意合法矩形组合，再开放outer scopes。
- **用户结果：** leaf内可横/纵Split并继续组合；自动normalize，无阶梯空洞或无限递归。
- **Entry/Owner：** current-leaf proposal -> model tree mutation -> normalize/solve -> stage/commit。
- **File targets：** owner/model/geometry files；composer；workspace model/drag tests；DGUI topology tests。
- **状态/API：** N-ary normalized Split；max depth单一常量；same-axis插入直接进入父Split而非套娃。
- **不变量：** 2..N child、finite weights、无single child/same-axis child/self nesting；usable minima决定target；
  环境被动缩小与用户主动split限制分开。
- **错误/回退：** depth/size拒绝时target不显示；race/stale只Cancel；normalize失败回滚。
- **自动测试矩阵：** 左二右一、右二左一、上下/左右混合、same-axis flatten、max depth-1/max depth、
  drag-out collapse、4096 generated operations。
- **人工 Gate：** 按PRD示例组合三Pane，确认铺满矩形、无洞、splitter可用。
- **验证命令：** V01、V02、V03、V04。
- **完成证据：** property tests和正式截图覆盖不对称嵌套。
- **Stop/No-Go：** 需要无限递归或任意重叠坐标才能表达布局时停下。
- **Commit：** `feat(editor): support normalized local pane splits`

### EW-06F — MainWorkArea Outer Targets

- **为什么现在做/前置：** EW-06E；从局部扩大到围绕主工作区，但不碰Workspace最外层。
- **用户结果：** 合法Pane/Group可停到MainWorkArea左/右/下；顶部不出现。
- **Entry/Owner：** scope resolver选择`MainWorkArea` wrapper；其余pipeline不变。
- **File targets：** owner/model/geometry files；composer；shell layout；drag/model/shell tests。
- **状态/API：** target scope `MainWorkArea`；wrapper identity不被normalize删除。
- **不变量：** Panel只左/右；Utility左/右/下；顶部禁止；Viewport保留usable minimum；Tool Station不走此payload。
- **错误/回退：** scope消失、尺寸不足、category不合法不显示target；commit stale回滚。
- **自动测试矩阵：** Utility/Panel×left/right/bottom/top、Pane/Group、Viewport minima、Bottom相邻边界。
- **人工 Gate：** 正式Editor分别拖Utility和Panel验证target矩阵，顶部永不亮。
- **验证命令：** V01、V02、V03。
- **完成证据：** target matrix自动断言与正式截图一致。
- **Stop/No-Go：** MainWorkArea范围需从像素/Region猜测时停下；必须来自semantic wrapper。
- **Commit：** `feat(editor): dock panes around the main work area`

### EW-06G — Workspace Outer Targets

- **为什么现在做/前置：** EW-06F；最后开放主窗口最外层批准目标。
- **用户结果：** Panel可Workspace左/右，Utility可左/右/Bottom；顶部仍禁止。
- **Entry/Owner：** scope resolver选择Primary workspace root；product tree提交后兼容shell只物化结果。
- **File targets：** owner/model/geometry files；composer/shell layout；drag/model/integration tests。
- **状态/API：** target scope `WorkspaceRoot`；不新增Top enum capability。
- **不变量：** 类别矩阵严格；global toolbar/chrome/status不进入Dock root；Viewport仍唯一；无outer空洞。
- **错误/回退：** 无法满足全Workspace minima时target隐藏；失败保留布局。
- **自动测试矩阵：** 每类×每边、Group、root split normalization、window极窄、top reject。
- **人工 Gate：** Inspector/Hiearchy与Utility分别外层Dock；确认不影响global toolbar/chrome。
- **验证命令：** V01、V02、V03。
- **完成证据：** PRD三种蓝色外层布局可重现且可拖回。
- **Stop/No-Go：** 为实现顶部需要多余Tab条或改变Workspace导航时停下，顶部属于禁止项。
- **Commit：** `feat(editor): add approved outer workspace dock targets`

### EW-06H — Bottom Region Dock 与唯一 Collapse

- **为什么现在做/前置：** EW-06G；Bottom barrier已稳定，才开放其完整用户行为。
- **用户结果：** Utility可进入底部、在底部Tab/Split；只有Bottom有collapse按钮，收起后恢复条保留，展开
  恢复原拓扑和高度。
- **Entry/Owner：** Bottom target/collapse intent -> owner wrapper mutation -> shell projection/materialization。
- **File targets：** owner/model/geometry files；`editor_workspace_shell_layout.*`；
  `editor_scene_workspace_composer.cpp`（当前Bottom leading accessory/collapse owner）；
  model/shell/pane integration tests。
- **状态/API：** `SetBottomRegionVisibility(Collapsed|Expanded)`、`lastExpandedExtent`；content root不复制。
- **不变量：** Bottom唯一、只Utility、collapse不改content hash/tab/order/ratio；其他区域无collapse按钮；
  collapsed Tab merge按PRD例外规则。
- **错误/回退：** extent非法恢复产品default并diagnostic；materialization失败保持原visibility和topology。
- **自动测试矩阵：** empty/one/tab/split Bottom、collapse/expand、drag while collapsed、height clamp、重启、
  Panel reject、第二Bottom reject。
- **人工 Gate：** 底部多组合收起/展开；其他区域确认无collapse入口；重启保持。
- **验证命令：** V01、V02、V03。
- **完成证据：** topology hash测试证明无第二棵collapsed tree。
- **Stop/No-Go：** 实现要求缓存第二份Bottom topology或用node range remap时停下。
- **Commit：** `feat(editor): implement semantic bottom dock region`

### EW-06I — Tool Station 左右 Dock 与 Grip

- **为什么现在做/前置：** EW-06H；普通Pane规则稳定后单独接绑定product unit。
- **用户结果：** 用户只通过Tool Station grip整体拖动；可DockLeft/DockRight；Deck始终在Rail与Viewport之间，
  仍为竖向、非overlay。
- **Entry/Owner：** toolbox grip intent -> Layout Owner ToolStation command -> shell geometry projection；不进DGUI Pane tree。
- **File targets：** owner/model files；`editor_workspace_shell_layout.*`；
  `editor_scene_workspace_composer.cpp`；`engine/ui/editor_surfaces/editor_toolbox_surface.h/.cpp`；
  `engine/ui/editor_widgets/duct_tool_rail.h/.cpp`；shell/model/product integration tests。
- **状态/API：** `MoveToolStation(DockLeft|DockRight)`、grip typed interaction；Floating值保留但本批不执行。
- **不变量：** Rail+Deck绑定；一个station；顶部/Bottom无target；普通Pane不能与它Tab/Split；右Dock时顺序
  `Viewport | Deck | Rail | Panel`。
- **错误/回退：** 目标尺寸不足不显示；shell solve失败旧placement保留。
- **自动测试矩阵：** left/right、deck open/closed、Panel存在/隐藏、窄窗口、invalid普通Pane target、grip唯一。
- **人工 Gate：** 正式Editor左右拖动、展开/关闭Deck、确认Panel不被放到错误外侧。
- **验证命令：** V01、V02、V03。
- **完成证据：** 只有grip开始Tool Station Dock Drag；内容点击不拖。
- **Stop/No-Go：** 需要把Rail/Deck注册为两个Pane或改成横向布局时停下。
- **Commit：** `feat(editor): dock the bound tool station left and right`

## 16. M3 — Hide、逐个恢复与损坏恢复

### EW-07A — Floating-group Hide 与 Dormant Canonical Graph

- **为什么现在做/前置：** EW-06I；先完成纯产品hide/restore语义，再创建native浮窗。
- **用户结果：** 在model/formal menu层可隐藏一个未来floating group并逐个Show；主窗口已有Pane行为不退化。
- **Entry/Owner：** Window menu Show/Hide -> Layout Owner；M4前不创建OS window。
- **File targets：** owner/model files；ProductSurface menu dispatch；persistence；runtime/persistence tests。
- **状态/API：** `HideFloatingHost`把visible root移动为唯一`DormantFloatingHost`；首次Show投影visible root并
  生成sparse `RecoveryAnchor`，原子消费dormant record。
- **不变量：** Host ID只在visible/dormant之一；无两棵root同步；anchor不可materialize；X语义预留为Hide。
- **错误/回退：** graph投影/anchor构建失败保留dormant原状；不恢复全部Pane。
- **自动测试矩阵：** single/tab/split dormant、首次恢复每个可能Pane、再次hide、corrupt anchor、schema round-trip。
- **人工 Gate：** 无native浮窗；通过Window menu fixture/正式菜单只验证逐个Show结果，不要求浮窗视觉。
- **验证命令：** V01、V02、V03。
- **完成证据：** snapshot断言visible/dormant互斥；new schema不含重复root。
- **Stop/No-Go：** 需要同时保留完整dormant graph和visible root时停下。
- **Commit：** `feat(editor): preserve dormant floating host relationships`

### EW-07B — Restore Order Independence

- **为什么现在做/前置：** EW-07A；产品明确逐个恢复，但最终关系不能依赖点击顺序。
- **用户结果：** 同一hidden group按任意顺序逐个Show，最终Tab/Split关系相同。
- **Entry/Owner：** ShowPane消费对应anchor；只操作accepted product topology。
- **File targets：** owner/model files；`test_editor_workspace_layout_model.cpp`（planned）；runtime/persistence tests。
- **状态/API：** anchor含stable lineage、Tab index/active、split side/weight；不得保存native path/ID。
- **不变量：** 所有恢复排列normalize后结构等价；single-instance不复制；active Pane按最后明确用户Show决定，
  不改变结构等价性。
- **错误/回退：** 某anchor失效只把该Pane放default并记录Recovered；其余关系保留。
- **自动测试矩阵：** 2/3/4 Pane全排列、nested split、Tab+Split混合、重复Show、interleaved hide、保存重启。
- **人工 Gate：** 用三Pane按两种顺序恢复，最终布局一致。
- **验证命令：** V01、V02、V03。
- **完成证据：** permutation property test和正式步骤记录。
- **Stop/No-Go：** 只能记录整棵第二topology才能做到顺序无关时停下重设anchor算法。
- **Commit：** `test(editor): guarantee order-independent pane restoration`

### EW-07C — Missing Pane、Local Corruption、Singleton Conflict

- **为什么现在做/前置：** EW-07B；持久化恢复必须局部修复，不能Reset全局。
- **用户结果：** 缺失/损坏Pane不会阻止Editor启动；有效布局保留，相关Pane按规则恢复。
- **Entry/Owner：** Workbench load -> codec candidate -> owner repair/validate -> accept -> materialize。
- **File targets：** persistence、owner/model files；persistence fixtures；persistence/runtime tests。
- **状态/API：** typed recovery reason：unknown stable key、missing registration、provider unavailable、
  invalid local subtree、duplicate singleton、unknown root；
  diagnostics内部记录，不新增弹窗。
- **不变量：** missing Pane不留空node；有效saved位置优先于default duplicate；两个冲突saved位置则删除冲突并
  恢复一个default；只修相关分支。
- **错误/回退：** 根不可读/unknown schema/normalize后无根才全default；保留原文件。
- **自动测试矩阵：** 每类Pane missing、nested local corruption、duplicate cases、active missing、anchor missing、
  multiple simultaneous independent faults。
- **人工 Gate：** 使用fixture项目启动，确认进入Editor、无错误弹窗、有效区域未重排。
- **验证命令：** V01、V02、V03。
- **完成证据：** 局部before/after snapshot证明未Reset无关区域。
- **Stop/No-Go：** repair需要猜两个冲突saved位置哪个正确时停下，按default规则处理而非猜。
- **Commit：** `fix(editor): recover workspace layout corruption locally`

### EW-07D — Stale、Depth、Size 与几何退化

- **为什么现在做/前置：** EW-07C；真实用户快速拖动/窗口缩放会制造过期proposal和不足空间。
- **用户结果：** target随空间实时消失；放手过期proposal只取消；被动缩小时内容按PRD退化，不重排拓扑。
- **Entry/Owner：** pointer/host geometry generation -> proposal validator/solver；Pane surface继续拥有内部responsive表现。
- **File targets：** owner/geometry/model files；shell layout；各Pane现有responsive实现仅在测试暴露缺口时改；
  drag/model/shell/Pane integration tests。
- **状态/API：** proposal绑定revision、host logical extent、DPI generation；size contract ideal/usable/emergency；
  depth policy为2/4/8三条产品限制，不压成一个随意常量。
- **不变量：** 用户主动split/resize不能低于usable；环境被动变化可到emergency；再不足只裁切/滚动，不自动
  Hide/Dock/Reset；max depth target不显示。
- **错误/回退：** stale = Cancelled非Error；非finite geometry = Recovered并保留layout；无silent clamp写回。
- **自动测试矩阵：** revision/extent/DPI stale、usable边界±1、emergency、zero extent、max depth、tab group max
  size、Console/Output横向内容scroll与toolbar不scroll。
- **人工 Gate：** 缩放主窗口、拖splitter到边界、Tab overflow；无闪退/随机重排。
- **验证命令：** V01、V02、V03、V04。
- **完成证据：** target/minima矩阵和正式窄窗口截图。
- **Stop/No-Go：** 为塞下布局必须自动改变用户topology时停下。
- **Commit：** `fix(editor): reject stale and undersized dock proposals`

### EW-07E — Off-screen 与 Saved Geometry

- **为什么现在做/前置：** EW-07D；M4前先完成纯geometry恢复，不依赖native window。
- **用户结果：** 保存的浮窗位置在显示器变化后会回到可见work area；系统适配不覆盖用户原保存值。
- **Entry/Owner：** persistence restore -> display snapshots -> owner runtime adapted geometry；M4 adapter只消费结果。
- **File targets：** `editor_workspace_persistence.*`；owner/model files；platform display seam（只读现有）；
  persistence tests。
- **状态/API：** `savedUserGeometry`与`runtimeAdaptedGeometry`分开；user move/resize completion才promote。
- **不变量：** DisplayId/runtime DPI不持久化为稳定identity；环境适配不改dirty；用户操作才更新saved值。
- **错误/回退：** monitor missing/off-screen/clamp生成diagnostic；无display facts则使用primary usable bounds的明确
  recovery，不猜旧native handle。
- **自动测试矩阵：** display removed、work area/taskbar change、partially/fully off-screen、DPI change、tiny display、
  user move after adaptation、environment restored。
- **人工 Gate：** 可先用geometry fixture；真实多屏Gate留EW-08G。
- **验证命令：** V01、V02。
- **完成证据：** saved/runtime geometry分离的round-trip和dirty断言。
- **Stop/No-Go：** 需要持久化platform WindowId/DisplayId才能恢复时停下。
- **Commit：** `feat(editor): adapt floating geometry without overwriting user state`

## 17. M4 — Floating Host 与 Native Lifecycle

### EW-08A — App-private Host Control Adapter

- **为什么现在做/前置：** EW-07E；先建正确控制边界，正式MultiViewport仍Disabled。
- **用户结果：** 无UI变化；formal render path拥有可测试adapter但不创建可见浮窗。
- **Entry/Owner：** Layout Owner发typed Host request -> editor-app private adapter ->既有backend/Application；
  `ISupplementalPresentationPath`保持原接口。
- **File targets：**
  - `editor-app/app/workspace/editor_floating_host_control_adapter.h/.cpp`（planned）
  - `editor_window_host_runtime.h/.cpp`
  - `editor_render_path.h/.cpp`
  - `editor_product_ui_host.h/.cpp`
  - `editor-app/app/CMakeLists.txt`
  - `tests/unit/editor_app/test_editor_window_host_runtime.cpp`
  - `tests/unit/editor_app/test_editor_product_ui_host.cpp`
- **状态/API：** private typed requests `PrepareHidden`、`StageHostMaterialization`、`ArmReveal`、`NativeShow`、
  `RequestRetire`；adapter只持mapping，不持native resources。
- **不变量：** Application/backend唯一拥有Window/presentation/retirement；layout owner看不到HWND/ImGuiViewport；
  policy仍Disabled。
- **错误/回退：** prepare mapping失败清理临时mapping；无visible side effect；typed diagnostic回owner。
- **自动测试矩阵：** ownership、wrong Host ID、duplicate prepare、retire unknown、lifecycle ordering、interface未扩张。
- **人工 Gate：** 无。
- **验证命令：** V00、V01、V05、V07。
- **完成证据：** CodeGraph显示formal render path消费adapter；`ISupplementalPresentationPath`签名不变。
- **Stop/No-Go：** 需要新建第二window service或把control方法塞进supplemental接口时停下。
- **Commit：** `refactor(editor): add private floating host control adapter`

### EW-08B — PresentedHiddenReady Seam

- **为什么现在做/前置：** EW-08A；没有hidden首帧ready事实就不能原子显示浮窗。
- **用户结果：** 无可见浮窗；backend可在隐藏状态证明首帧已准备，测试不会闪白窗。
- **Entry/Owner：** adapter arm -> ProductUiHost/backend hidden presentation -> typed readiness observation。
- **File targets：** `engine/ui/imgui_backend/imgui_viewport_backend.h/.cpp`、
  `imgui_viewport_owner_internal.h/.cpp`、`imgui_viewport_callbacks_internal.h/.cpp`；
  `editor_product_ui_host.*`；adapter；Application supplemental frame/retirement实现文件仅用于新增typed fact；
  `dgui_auxiliary_host_window.*`；`tests/unit/imgui_backend/test_imgui_viewport_backend.cpp`、
  `tests/unit/editor_app/test_editor_product_ui_host.cpp`、`test_editor_window_host_runtime.cpp`。
- **状态/API：** target state `PresentedHiddenReady`是app/backend private fact，不进product persistence；
  `NativeShow`只发布已armed host，不分配/校验。
- **不变量：** `ArmReveal -> PresentedHiddenReady -> product no-fail commit -> NativeShow`唯一顺序；ready前不可见；
  show后失败属于下一轮Host fault。
- **错误/回退：** create/acquire/present/timeout失败保持hidden并safe retire；source product layout不动。
- **自动测试矩阵：** each stage fault、extent drift、DPI drift、stale proposal、show before ready reject、retire during arm、
  no-fail show contract。
- **人工 Gate：** 开发/集成证据可检查无可见窗口；不能用lab宣布产品Floating完成。
- **验证命令：** V01、V04、V05、V07、V09。
- **完成证据：** fault注入证明commit前所有fallible work结束；hidden-present证据。
- **Stop/No-Go：** `NativeShow`仍可因分配/验证失败且无法前移时，正式Floating保持Disabled并停。
- **Commit：** `feat(editor): stage hidden auxiliary presentation before reveal`

### EW-08C — Single Pane Floating + Outer Chrome/X

- **为什么现在做/前置：** EW-08B；先开放最简单Host，验证完整formal lifecycle。
- **用户结果：** 单Pane可拖出正式独立窗口；一个outer chrome标题和X，内容无重复Tab/Header；X只Hide。
- **Entry/Owner：** drag outside -> owner proposal -> adapter prepare/stage/ready -> owner commit -> NativeShow；
  native X -> typed intent -> owner hide commit -> retire。
- **File targets：** owner/model/geometry；adapter/window host runtime；composer/ProductSurface；
  `engine/ui/editor_widgets/duct_secondary_window_chrome.*`；`dgui_auxiliary_host_window.*`；
  `test_editor_window_host_runtime.cpp`、`test_editor_product_ui_host.cpp`、`test_editor_scene_workspace_docking.cpp`。
- **状态/API：** `FloatingPane` Host kind；single root presentation profile；X intent只`HideHostedPanes`。
- **不变量：** 一个outer X；Docked无X；close不Return/Default/Reset；retire前mapping不释放；primary不受fault影响。
- **错误/回退：** prepare/ready失败source仍Docked；X hide失败窗口保持visible；commit后才retire。
- **自动测试矩阵：** drag out/redock、X、OS close、create/present fault、stale close、single-instance、save/restart。
- **人工 Gate：** 正式Editor验证标题、drag、resize、focus、X hide、Window menu逐个Show、无白/黑帧。
- **验证命令：** V01、V02、V03、V04、V05；该里程碑运行相关GPU/integration gate。
- **完成证据：** 正式产品录屏/截图和日志；lab不计完成。
- **Stop/No-Go：** 出现Duct X+系统X双入口、空白窗先出现、source先消失时停下。
- **Commit：** `feat(editor): float single panes through managed hosts`

### EW-08D — Multi-tab Floating 与 Host Merge

- **为什么现在做/前置：** EW-08C；复用已验证Host lifecycle，只增加Tab组合。
- **用户结果：** 多Pane可合并为一个floating Tab window；outer标题跟active Pane，内部显示Tab Strip。
- **Entry/Owner：** Pane/Group drag到Floating Host leaf -> owner proposal -> existing host stage/commit。
- **File targets：** owner/model/geometry；composer；window host chrome；DGUI runtime；drag/DGUI/host tests。
- **状态/API：** visible Host root为PaneGroup；merge/reorder与主窗口使用同一operations。
- **不变量：** 一个outer chrome/X；Tab同category；single->multi时出现Tab Strip，multi->single时去除重复strip；
  X隐藏整Host但逐个Show。
- **错误/回退：** host target stale/category/size失败不动source/target；merge stage原子。
- **自动测试矩阵：** single+single、group merge、reorder、active title、X dormant、逐个restore、redock。
- **人工 Gate：** Asset/Console/Output合并浮窗，切Tab、X、逐个恢复、拖回主窗口。
- **验证命令：** V01、V02、V03、V04、V05。
- **完成证据：** chrome/tab语言符合PRD，重启恢复。
- **Stop/No-Go：** 单Pane仍残留无意义Tab或每Tab出现X时停下。
- **Commit：** `feat(editor): merge panes into floating tab hosts`

### EW-08E — Split Floating 与 Group/Host Drag

- **为什么现在做/前置：** EW-08D；最后开放floating内部递归Split和完整Host Dock。
- **用户结果：** floating window内部可Tab/Split；leaf按single Header/multi Tab Strip；完整Host可通过outer
  caption移动窗口，通过产品Dock入口整体回Dock。
- **Entry/Owner：** leaf/group/host typed payload ->同proposal pipeline；caption native move不等于Dock drag。
- **File targets：** owner/model/geometry；adapter/window host；composer/widgets；drag/model/DGUI/host tests。
- **状态/API：** Floating root `PaneGroup|Split`；payload区分Pane/Group/Host；Host redock保留内部root。
- **不变量：** outer chrome唯一；split leaf无额外system chrome/X；caption只native move；Dock handle语义不混；
  深度/尺寸/normalize规则与主窗口相同。
- **错误/回退：** partial host move禁止；target失败完整Host留原位；retire在redock commit后。
- **自动测试矩阵：** one-left/two-right、two-left/one-right、nested axes、group+split、Utility与Panel作为
  分离子树共存于同一floating Split、mixed Host整Dock只允许共同方向left/right、host redock、caption exclusion、faults。
- **人工 Gate：** 正式Editor复现PRD不对称三Pane图；拖窗、内部split、整体拖回，无闪退/洞。
- **验证命令：** V01–V05相关scope。
- **完成证据：** 正式录屏覆盖single/tab/split三种chrome语言。
- **Stop/No-Go：** floating内部需要另一套topology/solver或caption误触Pane Dock时停下。
- **Commit：** `feat(editor): support split floating pane hosts`

### EW-08F — Tool Station Floating

- **为什么现在做/前置：** EW-08E、EW-06I；普通floating稳定后接特殊绑定单元。
- **用户结果：** Tool Station整体浮动；outer标题/X；内部无Tab/Split；X Hide，Show恢复上次Floating几何。
- **Entry/Owner：** Tool Station grip -> owner placement command -> adapter FloatingToolStation profile。
- **File targets：** owner/model/shell；adapter/window host runtime；secondary chrome；Tool widget/composer；tests。
- **状态/API：** `lastVisiblePlacement=Floating`、`savedFloatingGeometry`；Host kind FloatingToolStation。
- **不变量：** Rail+Deck绑定、竖向、非overlay；无普通Pane target；X Hide全station；Show只有一个实例。
- **错误/回退：** float失败保持DockLeft/Right；X hide transaction失败保持visible；geometry适配不覆盖saved。
- **自动测试矩阵：** left/right->float、float->left/right、X/show、deck open/closed、duplicate reject、off-screen。
- **人工 Gate：** 正式Editor完整往返与重启；确认无Tab、无第二X、Deck朝向正确。
- **验证命令：** V01、V02、V03、V05。
- **完成证据：** Tool Station没有进入Pane tree或new schema Pane list。
- **Stop/No-Go：** 需要复用普通Pane Group才能floating时停下。
- **Commit：** `feat(editor): float the bound tool station`

### EW-08G — Supplemental Fault、Retirement、DPI 与 Enable Gate

- **为什么现在做/前置：** EW-08F；只有完整生命周期和mixed-DPI证据后才允许正式启用multi-viewport policy。
- **用户结果：** 多浮窗跨屏、拔屏、resize/focus/close稳定；单个aux fault不拖垮Primary。
- **Entry/Owner：** Application event routing/supplemental frame result/safe retirement -> render path -> adapter ->
  owner typed Host outcome。
- **File targets：** `editor_render_path.*`、`editor_product_ui_host.*`、adapter/window host；
  `engine/application/supplemental_presentation_path.h`仅在事实确实不足且不加入control API时修改；backend
  `imgui_viewport_backend.*`、`imgui_viewport_owner_internal.*`、`imgui_font_atlas.*`、
  `imgui_font_registry.*`；`test_imgui_viewport_backend.cpp`、`test_imgui_font_atlas.cpp`、
  `test_application_render_path_lifecycle.cpp`、`test_event_routing.cpp`及editor_app Host tests。
- **状态/API：** Host-local DPI/geometry facts与global font atlas generation分开；mixed-DPI策略必须在本批
  写成明确实现合同并获得证据，不能由plan预猜共享/分Host方案。
- **不变量：** supplemental event唯一owner；retire safe point前不销毁resource；target-local fault不影响Primary；
  no silent fallback；正式policy只在全部Gate通过的最终提交点从Disabled切到批准的strict policy。
- **错误/回退：** target fault隐藏/恢复runtime presentation但不损坏product topology；device lost走产品fatal；
  enable后回归失败可单提交revert回Disabled，不改schema。
- **自动测试矩阵：** event ownership、acquire/present/resize fault、retire ordering、multiple Host、DPI generation、
  font stale binding、off-screen、primary remains interactive。
- **人工 Gate：** 正式Editor 100/125/150/200%跨屏、多显示器拔插、任务栏work area、focus、Snap/系统菜单
  （平台支持时）、X/重启；无白黑帧或闪退。
- **验证命令：** V01、V04、V05、V06、V07、V09。
- **完成证据：** 自动+正式人工矩阵全部通过后才有policy diff；保存日志/截图/录屏。
- **Stop/No-Go：** mixed-DPI/font策略未定、PresentedHidden不可靠、retire有悬空resource或事件广播时保持Disabled。
- **Commit：** `feat(editor): enable verified managed floating hosts`

## 18. Final Integration 与 Deletion Gate

### EW-09A — Full Formal Product Acceptance

- **为什么现在做/前置：** EW-08G；先验收完整新路径，不删除旧救生索。
- **用户结果：** PRD全部操作在正式Editor可连续完成、保存、退出重进和恢复。
- **Entry/Owner：** 完整正式链路；不使用lab、test-only Registry snapshot或手工改layout文件替代交互。
- **File targets：** production代码只修验收发现的本功能缺陷；integration tests；本文勾选证据。
- **状态/API：** 不新增架构；冻结accepted schema和command surface。
- **不变量：** Traceability Matrix每行有自动和/或人工证据；无旧authority参与成功路径。
- **错误/回退：** 每个故障场景保留accepted layout；失败则回到对应EW批次修复，不能在本批做大杂烩提交。
- **自动测试矩阵：** V06全量非benchmark、V07、所有EW target；重复操作序列和重启。
- **人工 Gate：** PRD完整矩阵：Dock/Tab/Group/Split/Bottom/Tool/Floating/X/逐个恢复/Reset/Default/尺寸/DPI。
- **验证命令：** V01–V07；不滥用无关GPU rendering gate。
- **完成证据：** 一份带build SHA、平台、DPI/显示器、步骤、结果的正式验收记录。
- **Stop/No-Go：** 任一功能只能靠Reset Layout恢复、出现闪退/空窗/布局丢失，EW-09B不得开始。
- **Commit：** 验收本身无代码提交；发现项回归各自风险中心提交，例如`fix(editor): ...`。

### EW-09B — Delete Old Authority / Blob Compatibility

- **为什么现在做/前置：** EW-09A全部通过；这是唯一允许删除旧路径的Gate。
- **用户结果：** 行为不变；代码不再维护双authority或写/读native blob兼容入口。
- **Entry/Owner：** CodeGraph确认正式路径只经Layout Owner；DGUI只materialize；Workbench只读new schema。
- **File targets：**
  - `editor_scene_workspace_docking.*`（删除旧authority或缩为composition facade）
  - `editor_workspace_runtime.*`、host reducer、drag transaction（删除无消费者Workspace-floating泛化）
  - `editor_workspace_persistence.*`（删除blob compatibility读取/类型）
  - `editor_pane_catalog.*`、`EditorPaneKind`调用点（删除旧catalog/中心dispatch；previous-schema adapter按
    支持窗口单独裁决）
  - `editor_dock_region.h`、shell/composer（删除固定三Region authority；保留必要视觉projection）
  - `dgui_scoped_dock_layout.*`仅删除无其他消费者的Workspace blob seam；不得伤及DGUI合法消费者
  - CMake与对应旧测试；测试删除必须由新测试覆盖映射证明
- **状态/API：** 删除`EditorWorkspaceLayoutBundle::dockHosts`、旧native restore decision、反向
  `ObserveTopology` authority、`EditorPaneCatalog::CreateBuiltIn()`和accepted/runtime中的`EditorPaneKind`
  dispatch；具体删除前逐符号CodeGraph影响分析。
- **不变量：** 新owner/schema/materializer/Host路径不变；不能为减少diff保留dead compatibility wrapper。
- **错误/回退：** 一个独立提交；任何回归可整提交revert；不与新功能混合。
- **自动测试矩阵：** 全量原EW矩阵；static search断言产品schema无blob/native ID；include/CMake无dead files。
- **人工 Gate：** 重跑核心Dock、重启恢复、Floating/X；视觉不变。
- **验证命令：** V00、V01–V08；ArchMap既有camera blocker仍单独报告。
- **完成证据：** CodeGraph/`rg`证明旧authority/blob writer无正式消费者；全量和人工Gate通过。
- **Stop/No-Go：** v3迁移仍在支持窗口且删除会使未迁移用户无法读时，保留最窄read-only migrator；不能删除
  migrator来追求“干净”。
- **Commit：** `refactor(editor): remove legacy workspace layout authority`

### EW-09C — Architecture Closure 与状态更新

- **为什么现在做/前置：** EW-09B；只有真实产品、迁移和人工证据完成后更新文档状态。
- **用户结果：** 无行为变化；仓库文档如实反映完成与仍延期范围。
- **Entry/Owner：** 以正式SHA和证据为输入，不从计划勾选推断实现。
- **File targets：** `CODEBASE_REALITY.md`、Workspace/DGUI/window-host/editor-app架构文档、本文；生成的ArchMap
  输出只通过官方generate更新。此批未来执行时允许修改文档，当前写计划不修改它们。
- **状态/API：** 把真实完成批次从planned更新为有证据状态；记录启动期Registry/Freeze为已实现边界；
  DLL/plugin ABI、hot unload、运行中注册和多Workspace仍保持deferred。
- **不变量：** 不把lab、backend substrate、planned API写成产品完成；不删除PRD历史决策。
- **错误/回退：** 证据不全则状态保持planned/partial；不为过checker伪造front matter。
- **自动测试：** ArchMap check/generate/check-generated、archmap pytest、`git diff --check`。
- **人工 Gate：** 对照EW-09A验收记录和最终SHA。
- **验证命令：** V08，加仓库AGENTS规定的ArchMap generate/check-generated命令。
- **完成证据：** 文档、代码、CMake、tests、产品证据一致。
- **Stop/No-Go：** camera parity等已有仓库卫生阻断必须单独处理和提交，不伪装成EW完成工作。
- **Commit：** `docs(editor): close workspace runtime implementation`

## 19. 每批完成清单

执行任一EW实施批次时，提交前逐项勾选：

- [ ] 前置EW批次的commit和证据存在；
- [ ] 本批只修改File Targets内文件，额外文件已先报告原因；
- [ ] 正式entry path确实消费新能力；
- [ ] 当前与目标API没有混写；planned名称没有伪装成已存在；
- [ ] 涉及Pane定义时，只有启动期Register -> Freeze -> runtime read-only一条路径；没有第二catalog、
  `EditorPaneKind` provider switch或运行期mutation入口；
- [ ] 不变量有自动测试；错误和rollback有fault test；
- [ ] 未删除后续迁移仍依赖的旧component/blob/schema；
- [ ] 自动命令通过，或原样记录独立既有阻断；
- [ ] 有UI变化时完成正式Editor人工Gate；无UI变化时明确记录视觉保持不变；
- [ ] `git diff --check`通过；
- [ ] 用户验收当前批；
- [ ] 只创建一个Conventional Commit，未顺手实现下一批。

## 20. 全局 Stop / No-Go

出现以下任一情况必须停止当前批并报告：

1. 产品PRD仍未批准，或实现需要新产品行为决定；
2. 正式路径绕过Layout Owner，能力只存在于test/lab/helper；
3. 同一Pane位置、Bottom范围、Host visibility或recovery存在两个canonical owner；
4. Preview与Commit使用不同geometry/target计算；
5. rollback需要Reset全Workspace、重启Editor或静默吃掉错误；
6. 新schema需要native/runtime ID/blob；
7. M1d前必须停写v3，或new writer/migrator不能同批进入；
8. M4前必须启用Required才能测试普通Dock；
9. `ISupplementalPresentationPath`被要求承担prepare/reveal/close控制；
10. `NativeShow`前仍有未完成的可失败工作；
11. mixed-DPI/font、retirement或event ownership没有证据；
12. 实现要求DLL/plugin ABI、hot unload、运行期Registry mutation、多Workspace、第二window service或
    backend replacement；或实现把Registry退化为改名后的built-in中心表；
13. 需要用“按需处理、适当重构、相关测试”代替精确决定；
14. 工作树有与本批重叠且来源不明的用户改动；
15. 只能用lab或mock证明产品完成。

## 21. 最终完成定义

只有同时满足以下条件，本总任务才完成：

- [ ] EW-00批准；EW-01A至EW-09C按顺序完成；
- [ ] 正式入口只由一个product topology owner决定布局；
- [ ] 正式启动路径由真实Pane provider逐项注册，初始化后Freeze；Layout Owner与composer只消费同一
  immutable snapshot，运行期无Register/Unregister；
- [ ] accepted topology和新schema以Pane stable key为持久身份；process-local TypeId不落盘，未知/缺失/
  unavailable Pane继续局部恢复；
- [ ] DGUI只单向materialize，new schema不含native/blob；
- [ ] 所有产品矩阵行为、exact preview、尺寸和递归限制通过；
- [ ] hide/逐个恢复对顺序稳定，missing/corruption/singleton局部恢复通过；
- [ ] Floating遵守PresentedHiddenReady -> no-fail commit -> NativeShow；
- [ ] supplemental event/presentation/retirement和mixed-DPI Gate通过；
- [ ] 正式Editor人工验收完成，lab未被当作替代证据；
- [ ] 旧authority和可删除blob兼容通过EW-09B deletion Gate移除；
- [ ] 文档状态与真实代码/CMake/tests一致。

若其中任何一项未完成，必须明确写“尚未完成”，不能用“基础已具备”代替产品闭环。
