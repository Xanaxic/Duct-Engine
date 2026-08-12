---
id: editor-workspace-runtime
layer: 12
title: Editor Workspace Runtime
status: v0
group: tools
cmake_targets: []
depends_on: [core, editor-framework, editor-widgets, dgui, ui-runtime, editor-window-hosts]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L12: Editor Workspace Runtime

## 职责

Editor Workspace Runtime 是正式 Editor 的产品级 UI composition owner。它拥有 Workspace、Pane、
Window Host 的产品状态，构造每帧 owning snapshot，驱动 DGUI dock host/pane scopes，并在 UI frame
成功 finalization 后提交 typed intents。它不直接调用 native UI，不拥有业务文档数据，也不把 Preview
fixture 接到正式产品路径。

最终产品路径固定为：

```text
EditorRenderPath
  -> EditorProductController
  -> EditorDomainSession + EditorProductUiState
  -> EditorProductFrameSnapshot
  -> EditorWindowHostRuntime
  -> Workspace Host / active Workspace
  -> DGUI pane dock tree
  -> pane-local editor surfaces
  -> finalized intent commit
```

## 当前源码基线

首批 primary Scene workspace product runtime 已实现。当前真实路径为：

```text
EditorRenderPath
  -> EditorWorkbench (domain frame + owning snapshot + style)
  -> EditorProductSurface::Draw
  -> DguiDockRuntime host/pane scopes
  -> pane-local editor surfaces
  -> UI finalization
  -> EditorProductSurface::Commit / AbortFrame
```

当前实现覆盖 primary Scene workspace、按 Documents/Panels/Utilities 分区的 pane catalog/topology、
固定 Tool Rail/Context Deck shell、versioned layout bundle、deterministic region preset、真实
hierarchy/inspector/viewport projection/dispatch、`Window` pane 恢复菜单，以及显式 Draw/Commit/Abort
状态机。`EditorProductUiBackend` 明确使用 `MultiViewportPolicy::Disabled`；辅助
Workspace/Tool window 的原子 move、supplemental presentation、per-monitor DPI 与恢复合同仍是后续 rollout。

旧的 Editor preview runtime、命令行入口、绝对布局 surface 和截图 harness 已删除。正式 Editor 的
`EditorWorkbench -> EditorProductSurface` 是唯一 Editor UI 产品入口；开发验证必须启动这条真实路径，
不得再创建第二个 top-level Editor surface。

必须保留的现有资产是 pane 内部的 typed model/intent、DGUI primitive、主题角色、图标角色和经当前
产品验收确认的实现；必须淘汰的是绝对页面布局、Preview fixture 作为顶层产品状态，以及历史截图作为
视觉真值的做法。

## 所有权划分

| 状态 | 唯一 owner | 禁止事项 |
|---|---|---|
| 文档、场景、选择、命令、工具、viewport camera | `EditorDomainSession` | UI state 复制业务真值 |
| Window Host、Workspace tab 顺序、Pane instance/open state、return anchor | Editor product runtime | DGUI/native payload成为产品真值 |
| dock node、pane window、split geometry、host-scoped native layout blob | DGUI dock runtime | product 解释或合成 native ID/payload |
| platform Window、presentation target、DPI/focus/retirement facts | Application + imgui backend | pane/surface 直接管理 native Window |
| 每帧 borrowed strings/spans 的 backing storage | `EditorProductFrameSnapshot` | surface 保存跨帧 view |
| 文件系统、native dialog、host create/destroy 等副作用 | finalized action queue/controller | draw 阶段直接执行副作用 |

`EditorProductUiState` 只保存 UI 状态：host/workspace/pane topology、active tab、scroll、fold、search、
splitter preference、modal 和 focus。document dirty、selection、transform、tool、asset metadata、play state
仍由 domain owner 提供。

## Workspace 与 Pane 模型

顶层内建 Workspace 是 Scene、Materials、Animation、Profiler。Workspace tab 是产品管理的有序实例，
不是普通 dock pane；每个 Workspace 独立拥有一个 pane dock tree 和 workspace-local UI state。

Pane 是 region dock tree 的叶内容。Scene catalog 包含 required Scene Viewport、Hierarchy、Inspector、
Asset Browser、Console、Output Log。Scene Viewport 属于 Documents，Hierarchy/Inspector 属于 Panels，
Asset Browser/Console/Output Log 属于 Utilities；每个 definition 只属于一个 region，built-in pane 当前
全部 `canFloat=false`。这里的 `canFloat=false` 是产品 topology 提交策略，不是 native tab extraction
禁令。Materials、Animation、Profiler 的现有单页 surface
在迁移时拆成 pane-local surface；视觉只从 `EditorGraphite` 语义 token 和当前 surface contract 产生，
不得照历史截图重写。

Scene Context Bar、Tool Rail 与 Context Deck 是 Workspace Shell 固定区域，不是 Pane，不进入 dock
topology 或 `Window` 菜单；Viewport toolbar/HUD 属于 Viewport Pane。`EditorPaneKind::Toolbox` 不存在。
Primary Scene Viewport 是 required document pane，`canClose=false`；当前没有 multi-viewport instance
factory，因此 document lifecycle 不借用 singleton Tool/Utility 的恢复菜单。

## Frame 与事务状态机

每帧 action queue 只有以下合法状态：

```text
Idle -> Collecting -> Finalized -> Committed
                         \-----> Aborted
```

硬不变量：

1. snapshot 的 backing storage 活到全部 host/pane draw 完成；surface 只借用 view。
2. workspace/pane move 在 transaction copy 上验证；目标 host 接受之前不得提交 source removal。
3. UI-state intent 可为同帧一致性先归约到 transaction copy；domain/external intent 只能在 frame
   finalization 成功后提交。
4. 任一 draw、host creation、dock normalization 或 intent validation 失败，整批进入 `Aborted`，不得留下
   丢失/重复 instance、永久 placeholder 或半折叠 topology。
5. viewport image extent 来自当前帧已解析的 pane content rect，并在 frame-graph build 前进入 scene
   render runtime；禁止恢复上一帧 panel-size cache 作为最终合同。

## 默认 Scene topology 与折叠规则

Scene 使用三个互不兼容的 typed dock host：Documents、Panels、Utilities。Documents 保留 persistent
document leaf；Panels preset 为 Hierarchy/Inspector 上下 stack；Utilities preset 为
Asset Browser/Console/Output Log tab well。DGUI host class 阻止 pane 进入其他 region。Documents 保留 native
user split；Panels 允许 native tab extraction，但关闭 native free split：Tab regroup 使用 Dear ImGui 原生
tab bar，只额外投影上方/下方两个受约束目标；Utilities 禁止 extraction 与 user split，只保留同一 tab well
内 reorder。Panels 上/下 delivery 由 composition 转成 `EditorPaneDockIntent`，native Tab 通过 topology
observation 提交；`EditorSceneWorkspaceDocking` 在 transaction copy 上归约、验证并提交，不接受横向、递归
或额外 leaf 组合。DGUI 对 settled capture 删除普通空 leaf、递归收折单 child split，并在下一帧从产品已接受
topology rematerialize native tree；关闭 region 内最后一个 pane 后 region 外部尺寸归零，但 shell 保留
remembered extent。

outer layout 由 `ResolveEditorWorkspaceShellLayout` 以 total geometry 求解，不读取 pane minimum/maximum：

- 外层先水平切分 `Left Work Area | Panels`，Panels 覆盖完整 workspace 高度；
- `Left Work Area` 再垂直切分 `Main | Utilities`，Utilities 位于 Tool Rail 与 Documents 下方，绝不延伸到 Panels 下方；
- `Main` 最后水平切分 `Tool Rail | Documents`；Utilities 收起后，Tool Rail 与 Documents 向下补满；
- Tool Rail 宽度为固定 shell metric，Context Deck 只改变固定 shell state；
- Panels 默认 remembered width 为 `334` logical px，由 product splitter 修改；
- 用户拖动 Panels 外层 splitter 时实时停在 `120` logical px；100/125/150% 只改变物理像素下限。该值是
  drag interaction floor，不是 layout hard minimum：编辑器窗口被动缩小时仍允许 Panels 欠尺寸；
- Utilities 默认 remembered height 为 `420` logical px，由 product splitter 修改；
- 没有 open pane 时对应 region extent 为零；重新显示第一个 pane 时恢复 remembered extent；
- 任意有限非负 host extent 和合法 UI Scale 都必须返回有限、非负、互不重叠的区域。

Pane close/show 在 `EditorSceneWorkspaceDocking` 的候选 runtime/topology 上完成并验证后原子替换 live
state。Close 保留 instance ID、dock pane ID，并以同 region 的稳定 sibling pane instance、Tab/Before/After、
split axis/ratio 和 tab index 记录 return anchor；临时 semantic parent node 不进入该持久化合同。Show 对 open
pane 只激活/聚焦，对 closed pane先解析 sibling 当前所在 leaf，再在 transaction copy 上恢复 Tab 或相对
Split；sibling 不存在或恢复结构不合法时才应用 deterministic region preset并返回可观察 diagnostic。
`Window > Panels/Utilities` 只投影当前 active workspace 的 singleton pane；勾选只反映 `open`，命令语义是
ShowPane，不是 TogglePane。
Materials、Animation、Profiler 当前没有正式 Workspace owner；这些 unavailable 页面上的 `Window`
popup 只显示 disabled 的 `Workspace Unavailable`，不得借用 Scene menu model，也不得产生 pane 或 reset
intent。同一 finalized transaction 内如果 active page 已改变，上一页面绘制阶段产生的 menu intent 作废。

`Reset Workspace Layout` 使用与首次启动相同的默认 Scene workspace document 作为唯一默认事实源，但复用
当前稳定 pane instance ID 与 dock pane ID。Reset 在候选 pane runtime 上恢复默认 visibility/host ownership、
清空 return anchor、生成并验证三棵 region topology；全部成功后才清除 native dock runtime，并原子提交默认
shell state、active Viewport 和 pending focus。Reset 后 region 再次 settled 前只能 ProductOnly capture，旧
native blob 不得重新进入持久化。

ShowPane 产生的 focus 请求保持 pending，直到 finalized composition 观察到对应 native pane 已 focused，
或 settled native topology 已把它确认为 active tab；仅仅向 DGUI 提交 `requestFocus` 不能算成功确认。
未物化、切换中的 region 不会伪造确认，下一帧继续重试同一稳定 pane instance。

Documents/Panels 的 native drag 可短暂产生 `rawFloating`，但 built-in pane 不得以该状态进入产品
topology。`EditorSceneWorkspaceDocking` 在 dragging、release frame 以及紧随其后的一个 native settlement
frame 保留最后一份 accepted topology；Panels 上/下 constrained delivery 替换本帧 observation，并在
finalized action 中原子提交；native Tab 结果通过 settled topology observation 提交。若 settlement 后仍是
raw floating，owner 只提升对应 region 的 topology revision，使下一帧
重放最后一份 accepted topology；若 native capture 产生不在受约束集合内的 Panels topology，也走同一稳定
replay 路径并写 warning diagnostic。
该回滚不修改 pane identity、region、return anchor 或持久化状态，也不触发整帧 UI recovery。

## 视觉合同

Workspace Host 在 chrome/workspace bar 下先绘制连续 backdrop；DGUI 只计算真实 dock geometry，
pane-local surface 在各自 content rect 内绘制。backdrop 必须在 pane 外缘、4 px pane gap、splitter gap、
空 Documents drop target 和 detached host 周围可见。

视觉数据的唯一真值是 `MakeEditorGraphiteSource()` 与 `ui-theme.md` 的语义映射；Dock runtime 只替换
geometry/host ownership，不得依据旧 Editor 或 preview 截图重画 pane。当前 Object 选中等视觉状态必须由
theme role、widget/surface 和几何代码产生，并在正式产品路径上人工验收。截图只能记录本次运行证据，
不能成为下一次实现的输入。

## 持久化与恢复

持久化分两层：

1. schema v3 product document 保存 host/workspace/pane identity、顺序、open state、window placement、
   same-region return anchor、region preset、shell remembered extents 和 active identity；
2. host-scoped opaque DGUI blob 保存对应 dock subtree 的 native payload。产品层只保存，不读取或合成。

native blob 是可选加速层，不是 product state 的替代品。只有当前帧确实 materialize、产品 owner 接受了
同一 topology revision、且 native observation 已 settled 的 region 才允许抓取 blob；zero-area、未物化、
drag/release settlement 或本帧刚发生 topology mutation 的 region 显式按 ProductOnly 保存 `nullopt`。
若 owner 声明 NativeSnapshot，DGUI capture 的失败仍是硬错误，不得吞掉并伪装成 ProductOnly。

恢复顺序固定为：校验 product schema -> 重建产品实例 -> 尝试 scoped native restore -> 失败则应用
确定性 Duct preset -> 保留可恢复产品状态并上报 diagnostic。禁止 silent fallback 和 partially restored
topology。ProductOnly 的 `blob=nullopt` 是显式保存结果，不是 native restore 失败，因此使用 preset 时不产生
warning diagnostic；只有 blob 存在但损坏或与 host 不兼容时才报告 warning。return anchor 的稳定 sibling
暂时关闭属于正常 preset 恢复并记录 Info；anchor 数据或恢复 topology 真正不合法时才记录 Warning。

schema v2 读入时显式迁移到 v3：有稳定 sibling 的 return anchor 保留相对关系并丢弃旧临时 parent
node；无 sibling 的旧 anchor 清除并记录 diagnostic。host 边界未变化，因此 v2 host-scoped native blob
原样保留。schema v1 仍走既有 single-host 到 three-region-host 迁移，并直接产出 v3 product document。

## 迁移边界

下列旧绝对布局合同已经从产品构建和源码中删除，不得恢复为兼容 bridge：

- `EditorWorkspaceSurface`；
- `EditorSceneWorkspaceSurface`；
- `EditorWorkspaceLayout`；
- `EditorWorkTrayRegionSurface`；
- preview-only session/runtime route 与 Editor preview capture harness。

默认 Editor 已走 `EditorWorkbench -> EditorProductSurface`；legacy `EditorShell` 仍编译供清理前兼容测试，
但不得重新接回产品绘制入口。Project Manager 自己的受控 visual fixture 只验证 Project Manager 正式
surface，不是 Editor preview，也不能托管 Editor workspace。

## 验证

- `unit/ui_theme` 锁定 `EditorGraphite` source 值和 selection/scrollbar 语义；DGUI/widget tests 锁定
  role 映射、geometry 与 interaction contract。
- 正式 Editor 路径可用于复现交互和捕获当次证据，但没有 checked-in exact-pixel/PNG-hash gate。
- reducer、dock topology、host lifecycle、persistence、current-frame viewport geometry 和真实 product
  entry path 分别需要 unit/integration/manual evidence，单独 surface build 不证明架构闭合。
