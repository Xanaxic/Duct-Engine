---
id: editor-window-hosts
layer: 12
title: Editor Window Hosts
status: planned
group: tools
cmake_targets: []
depends_on: [core, platform, application, imgui-backend, dgui, ui-runtime]
standards:
  layer-discipline: n/a
  result-error-handling: n/a
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor Window Hosts

> **状态说明：** 本文仍是 planned/removed，不是现行实现说明。`editor_window_host` 的 source 与 tests 不存在（不在 `editor-app/tests`；仅 build `.obj` 残留不算源码）。不得把该 runtime 写成现行仍存在。正式 Editor 当前禁用 Multi-Viewport。
> 产品布局以 `docs/architecture/04-editor/editor-workspace-runtime.md` 为准：模型可以表达「浮着的一棵树」，
> 所有权边界以 [`duct-editor-dock-architecture.svg`](../../reference/editor-workspace/duct-editor-dock-architecture.svg)
> 为最高裁决。
> 系统窗口生命周期未授权实施。下文的 hidden prepare / native show 不是现有 API，也不再按已中止的
> 旧 Window Host Runtime / M4 cutover 顺序实施。

## 结论

Editor Window Host 不是第二个 native window owner。它是 Editor 产品 Host 与现有
Application/ImGui backend supplemental presentation contract 之间的 app-private adapter。

~~~text
EditorWorkspaceSession
  FloatingHostId + accepted topology + X/hide intent
        |
        v
Editor Window Host Adapter
  product host <-> typed backend host mapping
  prepare / stage / arm-reveal / native-show / retire coordination
  outer chrome composition
        |
        v
Application + ImGui backend
  platform::Window
  event routing
  surface / presentation target
  DPI / focus
  GPU-safe retirement
~~~

产品层拥有“这个浮窗是什么、里面有哪些 Pane、X 做什么”；Application/backend 拥有“OS 窗口和 GPU
呈现资源如何创建、路由、提交和安全销毁”。两层不能交换所有权。

## 当前源码基线

当前正式 Editor：

- 只有 Primary Editor Host 产品路径；
- editor-app/app/render/editor_product_ui_host.cpp 明确设置
  MultiViewportPolicy::Disabled；
- EditorRenderPath 已实现 ISupplementalPresentationPath，Application 已有 supplemental target 收集、
  结果回报、事件归属和 retirement 安全点；
- ImGui backend 在 Required policy 下具备 supplemental window/presentation 基础；
- `editor-app/app/workspace/editor_window_host_runtime.*` 与对应 tests 均不存在。仅 stale build `.obj` 不算源码。该 runtime 为 planned/removed，不得写成现行仍存在，也未接入 `EditorProductSurface` / `EditorWorkbench`。

因此：

- backend/lab 能力不等于正式 Editor 浮窗完成；
- 不得把已删除或仅残留 artifact 的 Window Host Runtime 写成可重用现行代码；
- 正式 Editor 保持 MultiViewport Disabled，直到布局模型与系统窗口生命周期都按新架构闭合。

## 职责

Editor Window Host Adapter 负责：

1. 把稳定 FloatingHostId 映射到 typed DGUI/backend host identity；
2. 通过 app-private control seam 协调 hidden prepare、materialization stage 和 arm-reveal；
3. 等 backend 报告目标 `PresentedHiddenReady` 后，让 Session 做 no-fail revision swap，再发布
   已 armed 的 native Host；
4. 把 platform close/move/resize/focus 转成 typed observation，不直接改产品布局；
5. 为每个 Host 组合唯一 outer Window Chrome；
6. 请求 backend retirement，并等待 Application/backend 的安全完成事实后释放映射；
7. 将 Host-local create/present/DPI/focus/fault 事实回报 Session。

它不负责：

- Pane 内容、Scene、Selection 或 Pane UI state；
- Dock target、category、Split depth、size solver 或 recovery policy；
- 保存第二份 topology/native blob；
- 直接 new/delete platform::Window；
- 直接持有 swapchain、PresentationTargetHandle 或 GPU retirement token；
- 定义未来 Workspace tab/host 行为。

## Host kinds

~~~text
PrimaryEditor
  primary outer chrome
  global Editor commands/navigation
  current Scene Workspace
  global status

FloatingPane
  one outer chrome
  one product Pane root
    single Pane
    or Tab Group
    or recursive Split

FloatingToolStation
  one outer chrome
  Tool Rail + Context Deck
  no Tab
  no Split
~~~

PrimaryEditor 始终存在。当前不允许把 Scene Workspace 本身拖成辅助窗口，也不定义跨 Workspace Host。
旧 EditorWindowHostKind::Workspace 或同等“整个 Workspace 浮动”概念不是目标产品合同。

## 身份与所有权

| 身份 | 生命周期 | owner | 是否持久化 |
|---|---|---|---|
| FloatingHostId | 产品布局生命周期 | EditorWorkspaceSession | 是 |
| Pane/Group/Node identity | 产品 topology 生命周期 | EditorWorkspaceSession | 是 |
| typed DGUI/backend host id | materialization 生命周期 | Window Host Adapter/backend | 否 |
| platform::WindowId | native window 生命周期 | Application/platform/backend | 否 |
| PresentationTargetHandle | GPU presentation 生命周期 | RHI/Application/backend | 否 |

产品文档绝不保存 runtime/native identity。重启、DPI rebuild、backend reset 后，可以为同一个
FloatingHostId 创建全新的 runtime mapping，而不改变用户布局。

## Drag handle 与 payload

| 起点 | 语义 |
|---|---|
| Docked Pane Tab | 移动一个 Pane instance |
| Tab Group drag 入口 | 移动完整同类 Group，保留 Tab 顺序和 active Pane |
| Floating leaf Pane Header | 从 Split 浮窗中移动该 Pane |
| FloatingPane outer Window Chrome caption | 移动完整 Floating Host；Dock Drag 时 payload 是整个 Host，不抽出内部 Pane |
| FloatingToolStation outer Window Chrome caption | 只移动 native window；重新 Dock 必须使用 Tool Station Grip |
| Tool Station Grip | 移动完整 Tool Station |

Viewport canvas、gizmo、Inspector body、Hierarchy row、scrollbar、splitter、toolbar 按钮和普通内容空白
不是 native window drag handle。Chrome caption 与 Tool Station Grip 的语义不能混用。

## Host lifecycle

~~~text
Absent
  -> PreparingHidden
  -> StagedHidden
  -> ArmedHidden
  -> PresentedHiddenReady
  -> Visible
  -> HideCommitted
  -> Retiring
  -> Absent

PreparingHidden / StagedHidden / ArmedHidden
  -> Failed
  -> Retiring
  -> Absent
~~~

### Prepare

Session 已经产生并验证 DockProposal 后，Adapter 才请求 backend：

- 创建 typed auxiliary viewport/window；
- 建立 supplemental surface/presentation；
- 解析初始 DPI 和 work area；
- 初始化 outer chrome 与空 materialization root；
- 保持 Host hidden。

Prepare 失败只返回 Host-local fact；source Pane/Group 仍在 accepted topology 中。

### Stage 与 Reveal

目标时序只有一套：

~~~text
PrepareHidden
  -> StageHostMaterialization
  -> ArmReveal
  -> PresentedHiddenReady
  -> product no-fail commit
  -> NativeShow
~~~

当前 backend 没有 `PresentedHiddenReady`，以上是 M4 的明确前置能力，不得写成现状。只有以下条件
同时成立才允许进入 no-fail commit：

- product proposal 仍基于当前 accepted revision；
- DGUI 已成功 stage Host 内 topology；
- backend 报告 hidden Host 首帧已经可发布，即 `PresentedHiddenReady`；
- proposal 仍处于可提交状态，且后续 product revision swap 已经没有可失败工作。

Adapter 在 hidden 状态完成首帧可呈现证明；owner 随后做 no-fail accepted revision swap；
`NativeShow` 只发布已 armed 的窗口，不得再分配资源、验证布局或执行可失败准备。若平台/backend
不能提供这个 no-fail publish seam，M4 不得启用。Prepare/stage/arm 失败时 source 不变，prepared Host
安全退休。不能显示空白窗口后再搬 Pane，也不能先删 source 再创建 target。

### Close

收到 native close/X 时：

1. backend 只上报 close intent，不立即销毁 Host；
2. Session 按产品合同原子隐藏 hosted Pane 或 Tool Station；
3. 保存 recovery relation 和 saved user geometry；
4. accepted revision 提交后，Adapter 请求 retire；
5. Application/backend 在安全点完成 event/presentation/GPU retirement；
6. Adapter 释放 runtime mapping。

X 从不执行 Return、Dock、Move to Default 或 Reset：

- FloatingPane X 隐藏该 Host 当前所有可见 Pane；
- FloatingToolStation X 隐藏完整 Tool Station；
- PrimaryEditor X 走正式 Application close workflow。

多 Pane FloatingPane 被隐藏后，Window 菜单一次只恢复用户点选的一个 Pane。完全隐藏时只有 dormant
record 拥有 canonical graph；首次恢复原子消费该 record，visible Host 只拥有投影后的 visible root，
其余 Pane 只保留不可物化的 sparse recovery anchors。不得让 visible 与 dormant root 并存同步。

## Outer Window Chrome

一个 Floating Host 在产品上只能有一个 outer chrome 和一个 X。内部 Split 不创建更多系统标题栏。

产品语言：

- 单 Pane FloatingPane：chrome 标题是 Pane 名，内容无重复 Tab/Header；
- 多 Tab FloatingPane：chrome 标题是 active Pane，内容顶部有 Tab Strip；
- Split FloatingPane：每个单 Pane leaf 有 flat Pane Header，多 Pane leaf 有 Tab Strip；
- 内部 Header/Tab 均无 X；
- FloatingToolStation：chrome 标题是 Tool Station 名，内部无 Tab/Split。

CustomEditorChrome 或 NativeDecorated 是平台 chrome policy，不是 layout state。Windows 当前 Primary
使用 CustomEditorChrome；辅助窗口只有在 caption hit-test、resize、double-click maximize、system menu、
Snap、focus、DPI 和 shadow 都有正式产品证据后才能采用相同策略。其他平台可按平台 policy 使用 native
decoration，但仍须满足“一套逻辑 outer chrome / 一套 X 语义”，不能出现 Duct X 与系统 X 双关闭入口。

Pane surface 不拥有 platform buttons，也不能自行调用 minimize/maximize/close。

## Event、focus、DPI 与 presentation

### Event routing

Application 的 fail-closed routing 保持权威：

- primary window event 走 primary path；
- supplemental event 必须被唯一 ISupplementalPresentationPath owner 声明；
- 未被声明的非 primary event 是错误，不能广播给所有 Pane；
- Adapter 只接收 backend 已 typed 的 Host-local observation。

### Focus

native focus、active tab 和 Pane focus 是三种事实：

- backend/window 报告 native host focus；
- DGUI 报告 leaf/tab focus；
- Session 验证后提交 active Pane。

不能因为窗口创建成功就伪造 Pane focus，也不能用 primary Host focus 替代 auxiliary Host focus。

### DPI

每个 Host 使用自己的 logical extent、framebuffer extent、DPI fact 和 geometry adaptation：

- 跨显示器时使旧 Host-local geometry/DPI fact 失效；
- icon/texture binding 按既有 UI runtime contract 重建；
- 不静默沿用 Primary DPI；
- 环境适配 geometry 只回报 EditorWorkspaceSession，不自动覆盖 saved user geometry。

Host-local DPI/geometry fact 与全局 font atlas generation 是两件事。mixed-DPI 多 Host 的 font atlas
共享/重建策略尚未确定，必须作为 M4 `needs evidence` gate；本文不宣称它已经闭合。

### Presentation

create/resize/acquire/present fault 是 Host-local typed fact。Adapter 不吞掉 fault，也不把“窗口对象存在”
报告成“浮窗成功”。

- Prepare/stage/arm/hidden-present 失败：proposal Recovered，Host hidden 并 retire；
- 已显示 auxiliary target 可恢复 fault：保留 product topology，backend 按既有 policy 恢复或隐藏 runtime
  presentation，不能拖垮 Primary；
- device lost/application lifecycle fault：离开 layout fault domain，走产品级错误边界；
- resource budget exhausted：不创建 Host，source layout 不变。

## 与 EditorWorkspaceSession / DGUI 的边界

`ISupplementalPresentationPath` 只负责 Application frame/event/presentation/retirement ownership：判断
supplemental window 归属、收集 targets、接收 frame result，并在 safe point 服务 retirement。它不提供
prepare/reveal/close API。

app-private Host control adapter 才提供 typed prepare/stage/arm-reveal/native-show/retire request，但不
拥有 native resource。Application/backend 仍是 Window、surface、presentation 和 retirement 的唯一 owner。

~~~text
EditorWorkspaceSession
  owns product Host + topology + geometry facts
  emits MaterializationPlan / HostPrepareRequest
  consumes typed close/move/resize/focus outcome

DGUI Materializer
  owns Tab/Split/Pane Header/drag visuals and runtime mapping
  may draw chrome primitives requested by the Adapter, but does not own chrome semantics
  does not own product topology or persistence

Window Host Adapter
  coordinates product Host with backend lifecycle
  does not own native resources

Application / ImGui backend
  owns OS window, presentation, routing and retirement
~~~

禁止的反向依赖：

- DGUI 不能创建 Workspace instance 或决定 X 语义；
- Adapter 不能解析 Utility/Panel/Bottom/Tool Station 规则；
- Session 不能读取 ImGuiViewport、ImGuiID、HWND 或 swapchain；
- Pane surface 不能直接调用 platform/window backend；
- Application 不能读取 Pane category 或 product Dock tree。

## 持久化

Window Host 不单独保存文件，也不保存第二份布局。EditorWorkspaceSession 的 project-scoped product
document 使用互斥 variant：visible Host 保存 canonical visible root；dormant Host 保存 canonical dormant
root。集合归属表达 visibility，一个 Host ID 不得同时出现在两处。其余保存：

- FloatingHostId 和 kind；
- 对应集合唯一拥有的 product root；
- saved user monitor intent、position 和 size；
- 逐个恢复所需、不可物化的 sparse recovery anchors。

不保存：

- runtime/backend/native identities；
- presentation resource；
- runtimeAdaptedGeometry；
- DGUI/ImGui blob。

恢复时先校验产品 Host/root，再 prepare hidden native Host，stage/arm 并取得
`PresentedHiddenReady`，随后 no-fail product commit 和 `NativeShow`。显示器缺失、
off-screen 或 DPI 变化只产生 runtime adapted geometry；用户主动 move/resize 后才更新 saved geometry。

## 错误边界

Host create、materialize、reveal、close coordination 和 retire request 的可恢复错误，必须回到 Workspace
Session 的 recoverable action outcome；不得直接穿透 Editor frame 令产品退出。

但 Adapter 不能把 renderer/device/application 级故障伪装成 Dock rollback。分类以
editor-workspace-runtime.md 的 fault domain 为准。

所有 Host diagnostic 至少包含：

- FloatingHostId；
- runtime host/window identity（只进日志）；
- lifecycle state；
- product revision；
- operation/stage；
- ErrorCode；
- requested/resolved monitor/DPI；
- recovery/retirement action。

## 验证

### Unit / integration

- prepare 失败不移除 source；
- `PresentedHiddenReady` 必须发生在 product commit 前，`NativeShow` 只能发生在 commit 后；
- 当前 backend 缺少该 seam 时正式 Floating 保持禁用；
- native close 等待 hide commit；
- retire 完成前 runtime mapping 不释放；
- stale close/move/resize observation 不改 accepted revision；
- single Pane / Tab / Split / Tool Station Host kind 映射；
- supplemental event 只到唯一 owner；
- target-local presentation fault 不影响 Primary；
- off-screen/DPI adaptation 不覆盖 saved geometry。

### 正式产品人工门

- active/inactive outer chrome；
- caption exclusion 与 resize edges/corners；
- maximize/restore/system menu/Snap（平台支持时）；
- 单 Pane、多 Tab、Split 和 Tool Station 的 Header/Tab/X 语言；
- 100/125/150/200% DPI 跨屏；
- 多显示器、拔屏、任务栏 work area 变化；
- X hide、逐个恢复、redock、退出重进；
- create/present/retire fault 不闪退、不留空窗。

这些必须在正式 Editor 路径完成。backend 能创建 supplemental window 或 lab 能 present，都不能单独把本模块状态从 planned 改为 implemented。不存在可构造的 EditorWindowHostRuntime source/tests。

## Evidence

- docs/plans/editor-workspace-product-logic-plan.md
- docs/architecture/04-editor/editor-workspace-runtime.md
- docs/architecture/04-editor/dgui.md
- docs/architecture/04-editor/imgui-backend.md
- docs/architecture/05-infrastructure/12-application.md
- editor-app/app/workspace/editor_window_host_runtime.h/.cpp（不在源码树；非现行 runtime）
- editor-app/app/render/editor_product_ui_host.cpp
- editor-app/app/render/editor_render_path.h/.cpp
- engine/application/supplemental_presentation_path.h
- engine/application/render_frame_transaction.cpp
- engine/application/event_routing.cpp
- engine/ui/imgui_backend/imgui_backend.h/.cpp
- engine/ui/imgui_backend/imgui_viewport_owner_internal.h/.cpp
