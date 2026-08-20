# Editor Workspace 总执行手册

> 状态：**Approved / EW-02A implemented / EW-02B requires clean cutover**。
>
> 产品权威 `docs/plans/editor-workspace-product-logic-plan.md` 已由用户于 2026-08-20 明确批准。
> 批准内容 SHA-256：`7e842021e5bc548dd1d587e5e1cafb219c5a835fcecaf6c7d20172ebba2f43c9`。
>
> `EW-00`、`EW-01A`、`EW-01B`、`EW-02A` 已完成。当前工作树中的 EW-02B 代码只是未验收草稿；
> 它把 Pane category 映射到固定 Region，并保留三个 DGUI Host 产品边界，不得按现状提交。

本文是唯一 Editor Workspace 实施计划。产品行为以批准 PRD 为准，目标架构以
`docs/architecture/04-editor/editor-workspace-runtime.md` 为准。本文只决定实施顺序、文件范围和 Gate。

## 0. 执行规则

1. 一次只执行一个 EW 批次；本批完成、验证、人工验收并提交后才能进入下一批。
2. 每批必须进入正式路径：

   ```text
   EditorRenderPath
     -> EditorWorkbench
     -> EditorProductSurface::Draw / Commit
     -> ComposeEditorSceneWorkspace
     -> EditorWorkspaceLayoutOwner
     -> DGUI materialization
   ```

3. model、helper、测试或 lab 存在，不代表产品闭合；必须证明正式入口构造并消费唯一 Owner。
4. 不为 Git 回滚建立运行时兼容层。批次失败由版本控制整体回退，不在产品里保留旧 Owner、旧 schema、
   旧 blob、固定 Region 或 shadow path。
5. 不支持的布局版本返回 schema mismatch，保留原文件，记录 warning，并使用确定性默认布局。这是明确的
   版本拒绝，不是双读、迁移或兼容恢复。
6. 有用户可见变化的批次必须启动正式 `duct_editor` 由用户人工验收；自动测试不能代替产品 Gate。
7. 任一 Stop/No-Go 触发时停止，不用 native ID、默认模板硬编码、第二张 Pane 表或扩大接口绕过。

## 1. 目标与边界

### 1.1 目标

直接建立并长期保留这一条路径：

```text
startup RegisterPane(real provider) -> Freeze Pane Registry
                                      |
                                      v
typed command / typed drag proposal
  -> one product Split + PaneGroup tree
  -> one EditorWorkspaceDockPolicy
  -> one EditorWorkspaceLayoutOwner
  -> validate / normalize / solve / stage
  -> atomic accepted revision or unchanged old revision
  -> one-way DGUI/ImGui projection-host materialization
  -> Application-owned native presentation
```

最终实现批准 PRD 中的 Pane Tab/Split/Dock、Bottom、Tool Station、Hide/逐个恢复和 Floating Window。

### 1.2 Non-goals

- 不做 DLL/plugin ABI、hot unload、运行中 Register/Unregister 或全局 service locator；
- 不做多 Workspace、跨 Workspace Pane/浮窗或 layout profile；
- 不替换 DGUI/Dear ImGui backend，不自研第二套 Dock renderer；
- 不建立第二套 native Window/presentation service；
- 不保存 ImGui/DGUI/native/runtime ID、DockNode、ini 或 blob；
- Tool Station 不建模成普通 Pane；
- Floating Gate 前不启用正式 MultiViewport；
- 不把 lab、unit 或 backend capability 当成正式产品验收；
- 不混入无关 ArchMap、camera 或 UI 视觉清理。

## 2. 当前事实与立即裁决

| 当前事实 | 裁决 |
|---|---|
| EW-02A 已提交启动期 Pane Registry、真实 provider 和 Freeze | 保留；这是正确扩展边界 |
| Registry descriptor 当前仍含固定 Region/native semantic placement | EW-02B 改成产品默认位置；不表达永久物理区域 |
| 正式代码仍有 `Documents/Panels/Utilities` 三个固定 Region/Host | EW-02B 同批删除固定 identity/membership；默认几何仍可生成三个临时 projection island，但它们不是产品 Region |
| 当前 persistence 仍有 v4/native blob | EW-02B 同批替换新 product schema，并删除 blob 类型、writer、reader |
| 当前 native observation 可以反推 topology | EW-02B 后只允许 typed product command 改树；native 只报告输入/焦点/几何/readiness |
| 当前工作树已有 Layout model/Owner 草稿 | 只复用符合本文合同的代码；固定 Region、反向 observation 和二轨逻辑必须重写或删除 |
| 正式 MultiViewport 仍 Disabled | Floating 批次完成 hidden-ready、retirement、DPI Gate 前保持 |

已经提交的 Git 历史不回滚。EW-02B 用一个向前修正提交完成 Registry contract 和 Layout architecture
收口；不能为了让该提交更小而保留错误边界。

## 3. 唯一目标架构

### 3.1 Pane Registry 只描述 Pane

```text
EditorPaneRegistration
  stableKey                 持久身份
  processLocalTypeId        运行期 handle，不落盘
  title / icon
  category                  Utility | Panel
  capabilities              close / tab / split / float
  sizeContract              ideal / usable / emergency
  defaultPlacement          首次布局与“移回默认位置”
  owned typed provider      Availability + Draw
```

硬规则：

- `category` 只决定兼容组和 Policy 输入，不映射永久 Region；
- `defaultPlacement` 只决定默认构造和归位，不限制用户之后的合法位置；
- Registry 不保存 DGUI Host、native semantic node 或 ImGui ID；
- Viewport 是 required structural leaf，不注册；Tool Station 是绑定产品单元，不注册；
- Freeze 后运行期只读，不存在第二张 catalog/switch 表。

### 3.2 产品布局只有一棵树

```text
WorkspaceNode
  = ViewportLeaf { pane }
  | PaneGroup { category, panes[1..N], activePane }
  | Split { axis, children[2..N], weights }
  | MainWorkArea { content }
  | BottomRegion { content, visibility, lastExpandedExtent }
```

- 普通 Pane 是 `PaneGroup` 内容，不是布局节点类型；
- `Split` 是 N 叉产品结构；同轴嵌套在 normalize 时 flatten；
- `MainWorkArea`、`BottomRegion` 是语义 barrier，不是固定几何 Region；
- Utility 位于底部时进入 `BottomRegion`；移动到左/右后离开 Bottom，但仍是 Utility；
- Primary Workspace 恰好一个 Viewport 和一个 MainWorkArea，至多一个 BottomRegion；
- 无空 Group、单 child Split、循环、重复 node、重复 singleton 或不可达 node。

### 3.3 Dock Policy 集中判断合法性

`EditorWorkspaceDockPolicy` 是普通类型化产品 policy，不做动态 Zone Registry、DSL 或插件脚本。

Policy 输入至少包含：payload category/capabilities、target scope、target group/category、operation、尺寸事实和
当前 topology。输出为合法 target 或拒绝原因。

| Payload | 局部 Group | MainWorkArea outer | Workspace outer | Bottom |
|---|---|---|---|---|
| Utility | 同类 Tab、上下/左右 Split | 左/右/下 | 左/右/下 | 允许，且可整体收起 |
| Panel | 同类 Tab、上下/左右 Split | 左/右 | 左/右 | 禁止 |
| Viewport | 不接受普通 Tab | required structural leaf | 不可移除 | 禁止 |
| Tool Station | 不进普通树 | 专用左/右 Dock | 顶部/底部禁止 | 禁止 |

普通 Pane 没有顶部外层 target。Utility 与 Panel 可以在外层成为相邻子树，但不能在局部 Group 中混合。

### 3.4 Owner 与原子事务

`EditorWorkspaceLayoutOwner` 独占 accepted tree、revision、active Pane、Bottom、Tool Station、Floating Host、
recovery anchor、dirty 和 diagnostic。

```text
accepted R
 -> clone candidate
 -> apply typed operation
 -> validate + normalize + solve exact geometry
 -> stage immutable materialization
 -> all fallible work complete
 -> no-fail swap to R+1
 -> publish prepared mapping
```

失败不改变 accepted tree/revision。Surface/Composer 不持有第二份 layout state，也不决定调用顺序。

### 3.5 DGUI 只是编译目标

- 一棵主窗口产品树经 geometry solve 后，按 Tool Station/MainWorkArea/Bottom 等语义 barrier 切成
  1..N 个矩形 projection island；每个 island 生成 disposable DGUI host/root；
- projection host 的数量、root 和 Pane membership 由当前 accepted tree 与 solved geometry 生成，不按
  Pane category 固定为 Documents/Panels/Utilities，也不进入 persistence；
- N 叉 product Split 在 materializer 内确定性编译为 DGUI/ImGui 二叉节点；二叉限制不得泄漏回产品模型；
- DGUI 可以拥有 runtime mapping、hit-test、Tab/Splitter 绘制和 native interaction fact；
- DGUI 不保存 accepted product topology，不反写 Pane membership，不参与产品 schema；
- Floating Host 后续每个窗口可有自己的投影 root，但仍消费同一种产品树节点。

### 3.6 Persistence 一次切换

新 schema 只保存 stable product facts：Pane stable key、tree、Tab order/active、weights、Bottom、Tool Station、
Floating visible/dormant state、saved user geometry、recovery anchors 和 schema version。

不保存 Region、DGUI Host、runtime TypeId、native node、blob、ini、runtime adapted geometry 或 presentation
resource。旧 schema 不迁移、不双读；版本不匹配时保留原文件并恢复确定性默认布局。

## 4. 执行路径

```text
Completed: EW-00 -> EW-01A -> EW-01B -> EW-02A

Next:
EW-02B  Single-owner product cutover
  -> EW-03  Atomic commands and diagnostics
  -> EW-04  Drag proposal and exact preview
  -> EW-05  Tab / local split / group drag
  -> EW-06  Outer dock / Bottom / Tool Station
  -> EW-07  Hide / restore / corruption recovery
  -> EW-08  Floating host and native lifecycle
  -> EW-09  Final product acceptance and architecture closure
```

## 5. 实施批次

### EW-02B — Single-owner Product Dock Cutover

这是一个不可拆分的架构切换批。内部可以按测试顺序工作，但只有全部完成后才提交。

**用户结果**

- 默认布局视觉不变；
- 当前 Show/Hide/Reset 行为不退化；
- 内部只剩一棵产品树和一个 accepted Owner；
- 不再维护三 Region、old preset、native blob 或 native topology authority。

**必须完成**

1. 修正 Pane Registry contract：删除 category 到固定 Region 的映射；default placement 改为产品默认
   group/anchor；capabilities 保持完整并成为 Policy 输入。
2. 完成 `ViewportLeaf | PaneGroup | Split | MainWorkArea | BottomRegion`、stable product node identity、
   validator、normalizer 和集中 Dock Policy。
3. `EditorWorkspaceLayoutOwner` 进入正式 `EditorSceneWorkspaceDocking` 路径，独占 accepted revision。
4. 默认 Scene tree 从 Frozen Pane Registry 构造；默认形状与批准 PRD 一致。
5. geometry solver 从完整产品树生成矩形 projection islands；DGUI 为每个 island 单向生成临时 Host；
   N 叉 Split 确定性降为二叉 runtime nodes。
6. 删除正式路径的 native observation -> accepted topology 反向更新；保留的 observation 只能是 input/focus/
   geometry/readiness fact。
7. 新 product topology schema 同批接入正式加载/保存；删除旧 Region/blob 类型、writer、reader 和测试 fixture。
8. 删除 `editor_workspace_presets.*`、旧 Region preset、旧 native default-placement ID、旧 capture/restore glue、
   无消费者兼容 wrapper。
9. 更新 architecture/CODEBASE_REALITY 事实；不得把未完成 Dock UX 写成已实现。

**主要文件**

- `editor-app/app/workspace/editor_pane_identity.*`
- `editor-app/app/workspace/editor_pane_registry.*`
- `editor-app/app/workspace/editor_workspace_layout_model.*`
- `editor-app/app/workspace/editor_workspace_layout_owner.*`
- `editor-app/app/workspace/editor_workspace_materialization.*`
- `editor-app/app/workspace/editor_scene_workspace_defaults.*`
- `editor-app/app/workspace/editor_scene_workspace_docking.*`
- `editor-app/app/workspace/editor_workspace_persistence.*`
- `editor-app/app/product/composition/editor_scene_workspace_composer.*`
- `editor-app/app/product/editor_product_surface.*`
- 对应 CMake、runtime、projection、persistence tests

**自动 Gate**

- default tree structure；
- invalid/duplicate/cycle/unreachable/empty/single-child/same-axis/depth/weight；
- category compatibility、default placement 不限制合法移动范围；
- Utility 左/右/下和 Panel 左/右 Policy matrix；顶部永不产生 target；
- N 叉 product Split -> 1..N projection islands -> binary DGUI trees 的 semantic coverage；
- projection host membership 由产品节点和几何决定，不由 Pane category/旧 Region 决定；
- 4096 deterministic generated layouts；
- invalid candidate、materialization fault、schema write fault 后 accepted snapshot/revision 不变；
- 新 schema round-trip 且输出中没有 Region/native ID/blob；旧 schema 明确拒绝；
- static search 不存在 old preset、native blob authority、category->Region mapping。

**Stop/No-Go**

- 需要同时保留 old/new owner 才能启动；
- 需要从 settled native tree 重建 accepted product tree；
- 一个普通 Pane 必须永久绑定物理 Region；
- N 叉产品树无法投影而要求把产品模型改回二叉；
- 新 schema 不能表达当前默认布局；
- 为缩小 diff 保留任何运行时 compatibility wrapper。

**提交**：`refactor(editor): cut over product-owned workspace layout`

### EW-03 — Atomic Commands and Diagnostics

- 将 Show/Hide/Reset/MovePaneToDefault/MoveGroupToDefault 全部改为 typed owner command；
- source remove、normalize、target insert、anchor、dirty 同一事务；
- `LayoutActionOutcome = Applied | Cancelled | Recovered`，diagnostic bounded 且只记录一次；
- Viewport 不可 Hide；单实例不复制；一次归位只恢复所选 Pane 或 Group；
- 所有 fault 保留完整 accepted snapshot；写盘失败保留 dirty，内存布局不回滚。

主要验证：Window menu 正式路径、每个 registered Pane、already visible/hidden、invalid ID、provider unavailable、
default target unavailable、每阶段 fault。

### EW-04 — Drag Proposal and Exact Preview

- 建立 typed payload、target scope、operation、base revision、solved rectangles 和 single-use token；
- target scope 只有 CurrentLeaf、MainWorkArea、Workspace、FloatingHost；
- `QueryDropTargets` 只返回 Policy 合法目标；不合法目标不显示；
- Preview 与 Commit 消费同一个 proposal；revision、geometry/DPI generation 或 target 变化后 token 失效；
- 预览矩形必须等于最终提交矩形，尺寸不足时不显示 target。

### EW-05 — Tab、Local Split 与 Group Drag

- 单 Pane Tab reorder/merge；
- 同类 Pane/Group 上下左右 local Split；
- Group Drag 保留 Tab 顺序、active Pane 和内部 Split；
- normalize 删除空 Group、折叠单 child、flatten 同轴 Split且不跨 semantic wrapper；
- 三个 Utility 必须支持批准 PRD中的全部矩形组合，不实现固定模板。

每个可见能力单独人工 Gate；不得一次批量开放后让用户猜是哪一步坏了。

### EW-06 — Outer Dock、Bottom 与 Tool Station

- MainWorkArea/Workspace 外层目标按 Policy 开放：Utility 左/右/下，Panel 左/右，无顶部；
- Utility 与 Panel 跨类只能形成外层相邻子树，不能局部混组；
- BottomRegion 是唯一可收起位置；collapse 不复制或改变 content tree；恢复条只接受 PRD批准目标；
- Tool Rail + Context Deck 作为绑定 Tool Station，只能左/右 Dock，使用唯一 Drag Grip，不进普通 Pane tree。

### EW-07 — Hide、逐个恢复与损坏恢复

- Floating visible/dormant Host 互斥，不能保存两棵同步树；
- X 只 Hide，不 Return/Default/Reset；Docked 无 X；
- 首次逐个恢复消费 dormant canonical graph并生成稀疏 anchors；后续恢复顺序不改变最终关系；
- missing Pane、unknown stable key、局部 corruption、singleton conflict 只修相关分支；
- off-screen/DPI adaptation 不覆盖 saved user geometry。

### EW-08 — Floating Host and Native Lifecycle

- 使用 Application-owned supplemental presentation；不建立第二 Window service；
- app-private adapter 只协调 PrepareHidden/Stage/Arm/Show/Retire typed request；
- 所有可失败工作在产品 commit 前结束；`NativeShow` 只能发布已 ready 的窗口；
- 完成 single Pane、multi-tab、split Floating 和 Tool Station Floating；
- single floating 无重复 Header/Tab；multi-tab 有 Tab Strip；X 只在 outer chrome；
- hidden-ready、retirement、target-local loss、DPI/多屏 Gate 全部通过后才改变正式 MultiViewport policy。

### EW-09 — Final Product Acceptance and Closure

- 完整执行产品 PRD矩阵；
- 正式 Editor 重启验证默认、保存、恢复、Bottom、Tool Station、Floating、多屏/DPI；
- fault matrix 无白窗、无半提交、可恢复错误不退出；
- CodeGraph证明唯一 owner/entry/materialization/persistence 链；
- static search 无旧 preset、三 Region 产品 authority、native blob、native topology reverse owner、Compat/
  Legacy/New 命名；
- 更新架构事实、CODEBASE_REALITY 和计划状态；完成后把本计划移入 `docs/archive/`。

## 6. 验证命令

```powershell
# Configure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja

# Formal Editor + focused workspace tests
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor duct_test_editor_workspace_runtime duct_test_editor_pane_runtime duct_test_editor_product_projection duct_test_editor_workspace_layout_model duct_test_editor_workspace_materialization duct_test_editor_workspace_persistence duct_test_dgui_dock_contracts

# Focused tests
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_editor_(workspace|pane|product)|duct_test_dgui_dock"

# Static boundaries and docs
python tools/check_include_boundaries.py
python tools/check_dgui_backend_boundary.py
git diff --check
```

每个架构切换和最终 Gate 追加完整 non-benchmark suite。涉及 architecture front matter 时才运行 archmap
generate/check；只改正文不手改生成文件。

## 7. 全局 Stop / No-Go

出现任一情况立即停止：

- 产品 PRD 与实现需要的行为冲突且没有用户裁决；
- 正式路径绕过 Layout Owner，或存在第二 accepted/persistence owner；
- Registry metadata、Provider dispatch、Dock Policy 分散成多张表；
- Category 被用作永久屏幕位置或 native Host membership；
- native/DGUI ID、blob 或 adapted geometry进入产品 schema；
- 为过渡保留 old/new 双路径、shadow compare、旧布局 adapter、migrator 或 compatibility wrapper；
- recoverable Dock/Host fault 只能通过退出 Editor 处理；
- Floating 需要第二 native Window/presentation owner；
- 新视觉语言没有产品 PRD/control catalog依据。

## 8. 最终完成定义

只有同时满足以下条件才完成：

- 一棵产品 Split/PaneGroup tree、一份 Dock Policy、一个 Layout Owner；DGUI projection host 只是可丢弃矩形切片；
- Pane Registry 只声明身份/能力/默认位置，不固定物理 Region；
- DGUI/ImGui/Application 只物化或呈现，不拥有产品布局；
- 正式入口完成 Tab/Split/Dock/Bottom/Tool Station/Hide/逐个恢复/Floating；
- Persistence 只保存产品 schema，旧版本明确拒绝，无兼容代码；
- 所有 mutation 原子、可诊断、失败不半提交；
- 自动 Gate、正式 Editor人工 Gate、跨屏/DPI 和 fault matrix 全部通过；
- 文档与代码一致，不把 planned capability 写成 implemented。
