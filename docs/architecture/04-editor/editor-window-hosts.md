---
id: editor-window-hosts
layer: 12
title: Editor Window Hosts
status: v0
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

## 1. 结论

正式 Editor 只有两种宿主：

```text
Primary Editor Window
  Tool Station + Main / Left / Right / Bottom roots

Floating Tool Window
  exactly one Pane tree root
    Pane Group
    or recursive Binary Split
```

浮窗不是第二套 Workspace，也不是独立 Dock 系统。`editor::workspace::Session` 继续拥有唯一
Accepted State；`floatingRoots` 只是同一 `NodeArena` 中若干 Pane tree 的宿主归属。Primary 与浮窗之间、
浮窗与浮窗之间的移动都走同一个 Pane Tab / Pane Group 手势、Candidate、Normalize、Validate 和原子提交
路径。

浮窗 kind 唯一。宿主不会按窗口位置自动改变 Local、Outer、Side 或 Bottom Strip 身份。

## 2. 真实产品路径

```text
Workbench
  owns editor::workspace::Session
        |
        v
ProductSurface
  materializes Primary + each floating root
  draws Pane trees and compact Tool Window chrome
  collects typed Dock / close / maximize intents
        |
        v
AuxiliaryHostWindowScope
  creates one managed auxiliary ImGui viewport per floating root
        |
        v
ProductUiHost / ImGui backend
  owns platform viewport mapping, supplemental target and first-present reveal
        |
        v
Application / platform / RHI
  owns native Window, event routing, presentation and retirement
```

产品层决定“哪个 Pane tree 属于哪个宿主”；DGUI/backend 决定“这个宿主如何成为可呈现的原生窗口”。
两层不保存彼此的 identity，也不重复拥有 topology。

当前实现位于：

- `editor-app/app/product/editor_product_floating_tool_windows.h` / `editor-app/app/product/composition/editor_product_floating_tool_windows.cpp`：accepted root 对照、Chrome 登记/注销、运行态映射、placement 过滤、辅窗/标题栏/内容组合；
- `editor-app/app/product/editor_product_surface.cpp`：主窗组合、当帧意图累加器、调用浮窗 Compose；
- `editor-app/app/workspace/editor_workspace_session.*`：detach、redock、close、placement 与持久化 dirty；
- `editor-app/app/render/editor_render_path.cpp`：创建、关闭和辅助 presentation target 报告与退休；
- `editor-app/app/render/editor_render_path_tick.cpp`：先处理 UI 缩放、布局和状态，再按布局启动场景帧；
- `editor-app/app/render/editor_render_path_frame.cpp`：构建产品帧图，处理提交、呈现、取消和帧退休；
- `engine/ui/dgui/dgui_auxiliary_host_window.*`：Duct-owned auxiliary host scope；
- `editor-app/app/render/editor_product_ui_host.*`：managed viewport query、Chrome 配置、maximize/restore；
- `engine/ui/imgui_backend/imgui_viewport_owner_internal.*`：aux Window/target 生命周期与首帧显示；
- `engine/platform/sdl3/*`：owner relation、Custom Editor Chrome、尺寸与 work-area 约束。

## 3. 身份与所有权

| 身份 | owner | 生命周期 | 是否持久化 |
|------|-------|----------|------------|
| Pane / Node identity | `editor::workspace::Session` | Workspace topology | 是 |
| Floating root + logical rect | `editor::workspace::Session` | Workspace topology | 是 |
| `editor::workspace::FloatingWindowId` | `editor::workspace::Session` | 当前进程的 materialization | 否，加载时重新分配 |
| DGUI platform viewport id | DGUI / ImGui backend | native host | 否 |
| `platform::WindowId` | Platform / backend | native Window | 否 |
| presentation target | RHI / Application / backend | GPU presentation | 否 |

`ProductSurface` 持有 app-private `FloatingToolWindows`，其中的 `FloatingToolWindowRuntime` 只映射当前进程所需的 product floating id、DGUI viewport、platform Window 和内容矩形。它不是第二份布局状态；根从 Accepted State 消失后映射随即注销并交给 backend 退休。

## 4. Drag 与 redock

三种拖动必须严格区分：

| 起点 | 动作 |
|------|------|
| Floating Tool Window 原生 caption | 只移动整个 OS 窗口，不启动 Dock |
| Pane Tab | 移动一个 Pane |
| Pane Group Grip | 移动完整 Pane Group，保留 Tab 顺序和 active Pane |

Pane Tab / Group Grip 超过统一阈值后：

- 指针离开全部已知宿主并放手：创建新的 floating root；
- 指针进入 Primary 的 Viewport/Pane target：按 Primary 的 Local、Outer、Pane 规则 redock；
- 指针进入另一个浮窗的 Pane target：在目标 floating root 内 Merge 或 Split；
- 从多 Split 浮窗抽走一个 leaf/group：只重写源浮窗剩余 tree；源 root 归一化为空时才关闭源宿主；
- 没有 Prepared Candidate：取消，不按最近位置、方向或历史宿主猜测。

直接拖动 Group 与逐个拖入再合并必须产生同一种 topology。Host 变化不会赋予 Pane 新类别，也不会把
Local/Outer 容器身份带入浮窗；再次 redock 时，最终身份只由本次明确命中的 Primary target 决定。

## 5. Floating Tool Window Chrome

每个浮窗只有一条 outer Chrome 和一个关闭入口。当前合同：

- 高度 `28` logical px；窗口控制宽度 `36` logical px；
- 标题取浮窗 tree 中首个可见 group 的 active Pane 标题；
- 只显示 Maximize/Restore 与 Close；
- 控制区只包含 Maximize/Restore 与 Close；标题区不叠加宿主类型副标题；
- active/inactive 只使用现有 Editor theme role，不另建颜色系统；
- 极窄宽度优先保留合法 caption 与关闭能力，可选控制按布局能力退让，绝不因 Chrome 放不下让整帧
  进入 recovery error。

Chrome 的 title rect 是唯一 caption hit region。按钮 rect 必须从 caption 中排除；平台 resize edge/corner
与客户端按钮命中由同一个 `WindowHitTestProvider` 提交，不能再以主窗口标题高度代替浮窗真实高度。

## 6. 尺寸、位置与可访问性

浮窗 minimum 由当前 Pane tree 的 `emergencyMinimum` 加 Chrome 高度得到，不使用固定产品窗口尺寸。
每帧将该约束提交给 managed Window；Platform 对未变化值幂等，因此稳定帧不会重复触发原生 frame
recalculation 或 placement normalization：

首次 detach 的 content extent 按轴将来源 Pane/Group 尺寸限制在当前 tree SizeContract 的
`emergencyMinimum…ideal` 区间。来源尺寸在合理范围内时保持不变；全宽 Bottom Strip 或全高 Side
不会把其宿主跨度原样带入新浮窗，也不另设与 Pane 合同脱节的固定最大尺寸。

```text
minimum content = floating root emergency minimum
minimum host height = minimum content height + 28
work-area policy = KeepAccessible
accessible title height = 28
accessible horizontal span = 72
```

Windows Custom Editor Chrome 在约束变化时立即重新规范化当前 placement，因此把窗口拖得过小、跨 DPI
或工作区变化不会让 Chrome geometry 变成非法状态。窗口可部分越过屏幕，但必须保留足够 caption 区域供
用户取回。

Session 只在没有活动 Dock/resize 手势时批量接收当前浮窗内容 rect；只更新仍存在的 floating root，
一次更新原子递增 revision/dirty。schema v4 保存 tree 与 logical rect，不保存 runtime floating id、viewport id、
WindowId、monitor handle 或 ImGui blob。

## 7. Native Window 与 presentation 生命周期

正式 Editor 在创建 `ProductUiHost` 时要求 `MultiViewportPolicy::Required`。Primary Window 与 primary
target 由 backend 借用；每个 Floating Tool Window 的 Window、surface 和 target 由 backend 拥有。

```text
product floating root exists
  -> DGUI opens managed auxiliary host scope
  -> backend creates hidden owned Window + supplemental target
  -> product configures size constraints, Custom Editor Chrome and hit testing
  -> first successful Presented outcome
  -> backend shows native Window, or accepts an already-observed native reveal

floating root disappears or native close is requested
  -> product removes/hides the complete root through Session
  -> DGUI scope disappears
  -> backend quarantines events and retires target/Window at a safe point
```

浮窗绝不由产品在空白未呈现状态主动显示。若 Win32/SDL 在首个 `Presented` 前已经原生 reveal，
viewport owner 观察并接纳该事实，不重复调用严格的 `Show()`，也不把健康浮窗误判为本地 fault。
辅助 target 的 `Presented` 不能推进 Primary startup readiness。

Windows owned Tool Window 使用真实 Primary Window 作为 native owner：它不创建第二个进程，不出现在任务栏，
不是 topmost，但与主窗口保持 owner 关系。SDL 的 `UTILITY` flag 只用于没有显式 parent 的独立 utility；
有 parent 时禁止让 SDL 偷换成私有隐藏 owner，否则会造成遮挡、任务栏和后续窗口 owner 污染。

## 8. Close 与恢复

点击浮窗 X 或收到该 Window 的 native close：

1. 产生带 `baseRevision` 的 `editor::workspace::CloseFloatingWindowIntent`；
2. Session 原子移除完整 floating root，并把其中 Pane 写入既有 hidden/recovery 状态；
3. runtime mapping 注销，backend 安全退休原生资源；
4. Pane 通过 Window 菜单的既有 Show 路径逐个恢复。

关闭职责分三层，不藏进不透明析构链：

| 阶段 | owner | 合同 |
|------|-------|------|
| 关闭 veto | `editor::workspace::Session` | Chrome X 由产品直接生成 `CloseFloatingWindowIntent`；native close 先到 backend，backend 对 managed host 只标记 `PlatformRequestClose`，产品下一帧转成同一 intent。Session 按 `baseRevision` 原子接受或拒绝，拒绝时保留原 topology |
| 发起原生销毁 | DGUI host scope + ImGui/backend | Session 接受后产品停止提交该 root、host scope 消失；ImGui 在 `UpdatePlatformWindows` 对失去宿主的 viewport 调用 `Platform_DestroyWindow`，backend 在该回调内 `BeginRetirement` 并移入 retirement 账本。产品不直接销毁原生窗口 |
| 等待 presentation retirement | backend viewport owner | target 释放得到 retirement ticket，`RetiringWindow` 轮询到 `IsPresentationTargetRetired` 才结束原生 lease；每帧 PollOnly，Shutdown 时允许 present queue drain 且必要时 WaitIdle，device lost 放弃而不伪造完成 |

X 只执行完整 floating root 的关闭/隐藏。Pane 内部没有第二个系统 X。

## 9. 错误边界

- descriptor、minimum、viewport identity、Chrome geometry 或 hit-test 非法：返回显式 `Result` 错误；
- auxiliary create/acquire/present fault：保持 owner-local typed fault，并进入 backend retirement；
- source/target revision 过期：Session 拒绝 intent，不重放到新 topology；
- placement 更新包含未知/重复 floating id：整批拒绝，不部分写入；
- native owner 与请求 parent 不一致：Platform 创建失败，不接受错误关系；
- 主窗口、设备或 Application 级故障不伪装成 Dock rollback。

## 10. 验证

自动验证至少覆盖：

- Tab 与 Group 从 Primary detach；
- Tab/Group 从浮窗 redock 到 Primary；
- 浮窗之间 Merge/Split；
- 抽走浮窗 leaf 后源 root 保留或在空时删除；
- close 隐藏完整浮窗内容；
- tree + placement round-trip，runtime id 不持久化；
- Chrome 28/36、窄窗口合法降级、maximize/restore/close；
- 初始 SizeContract、minimum/work-area 约束与命中区域；
- Windows owner relation、无 `WS_EX_APPWINDOW`、连续 create/destroy 不泄漏隐藏 owner；
- supplemental first-present reveal、fault 与 retirement。

正式人工 Gate 仍需覆盖：多显示器与 100/125/150/200% DPI、caption move、resize、Snap、maximize/restore、
X、Primary/浮窗/浮窗之间 redock、任务栏与 owner 遮挡、窗口移出工作区后的可取回性，以及重启 placement
恢复。自动测试和启动烟测不能代替这些视觉与平台交互事实。

## Evidence

- `docs/architecture/04-editor/editor-workspace-runtime.md`
- `docs/reference/editor-workspace/duct-editor-dock-architecture.svg`
- `editor-app/app/product/editor_product_surface.cpp`
- `editor-app/app/workspace/editor_workspace_session.h/.cpp`
- `engine/ui/dgui/dgui_auxiliary_host_window.h/.cpp`
- `editor-app/app/render/editor_product_ui_host.h/.cpp`
- `editor-app/app/render/editor_render_path_internal.h`（帧生命周期与借用者的析构顺序）
- `engine/ui/editor_widgets/duct_tool_window_chrome.h/.cpp`
- `engine/ui/imgui_backend/imgui_viewport_owner_internal.h/.cpp`
- `engine/platform/sdl3/platform_sdl3.cpp`
- `engine/platform/sdl3/window_sdl3.cpp`
