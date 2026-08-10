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

当前实现覆盖 primary Scene workspace、pane catalog/topology、Context Deck/Work Tray fold、versioned
layout bundle、deterministic preset、真实 hierarchy/inspector/viewport projection/dispatch，以及显式
Draw/Commit/Abort 状态机。`EditorProductUiBackend` 明确使用 `MultiViewportPolicy::Disabled`；辅助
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

Pane 是 dock tree 的叶内容。Scene 初始 catalog 至少包含 Toolbox、Scene Viewport、Hierarchy、
Inspector、Asset Browser、Console、Output Log。Materials、Animation、Profiler 的现有单页 surface
在迁移时拆成 pane-local surface；视觉只从 `EditorGraphite` 语义 token 和当前 surface contract 产生，
不得照历史截图重写。

Scene Context Bar 是 Workspace 固定区域，随整个 Scene Workspace 移动；Tool Rail 与 Context Deck
共同组成一个 Toolbox Pane；Viewport toolbar/HUD 属于 Viewport Pane。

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

语义树为 `Scene.Root -> Main/Bottom`；Main 为 `Toolbox/(Documents/RightStack)`，RightStack 为
Hierarchy/Inspector，Bottom 为 Asset Browser/Console/Output Log。

- 移除 Hierarchy：Inspector 填满 RightStack；反之亦然。
- 两者都移除：RightStack 消失，Documents 向右扩展。
- Context Deck 收折：Tool Rail 保留，中心区域部分向左扩展。
- Toolbox detach/hide：左节点消失，中心区域向左扩展。
- Bottom 移除一个 pane：Bottom 节点保留；全部移除：Bottom 消失，Main 向下扩展。
- Viewport detach：`Scene.Documents` 保留为空的永久 drop target。
- 普通空 leaf 删除；只剩一个 child 的 split 收折且 child 继承 parent rect。

Scene 的尺寸策略属于 pane catalog 与 semantic topology，不由 product surface 每帧拼装：

- Context Deck 展开时宽度固定为 `263` logical px，折叠时固定为 `40` logical px，不允许 splitter
  改写这两个状态的宽度；
- Hierarchy/Inspector 所在 RightStack 的默认与最小宽度均为 `334` logical px，最大宽度为 `520`
  logical px；
- Work Tray 首选高度为 `420` logical px，最小高度为 `260` logical px；展开状态的最大高度按
  `max(preferred, min(560 logical px, hostHeight * 45%))` 求解。host 小到无法同时容纳各区 minimum
  时，统一进入 DGUI 的 effective-minimum 等比压缩规则；
- Scene Viewport nominal minimum 为 `480 x 270` logical px。以上 logical extent 都随统一 UI Scale
  缩放，当前帧 host resize 和 splitter drag 必须在首次可见布局前收敛。

这些规则由产品 pane runtime 与 DGUI topology facts共同验证，不能依赖未记录的 Dear ImGui 自动清理行为。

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

1. versioned product document 保存 host/workspace/pane identity、顺序、open state、window placement、
   return anchor、preset、pane UI state 和 active identity；
2. host-scoped opaque DGUI blob 保存对应 dock subtree 的 native payload。产品层只保存，不读取或合成。

恢复顺序固定为：校验 product schema -> 重建产品实例 -> 尝试 scoped native restore -> 失败则应用
确定性 Duct preset -> 保留可恢复产品状态并上报 diagnostic。禁止 silent fallback 和 partially restored
topology。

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
