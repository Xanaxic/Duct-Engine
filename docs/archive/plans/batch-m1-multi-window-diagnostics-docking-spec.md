# M1 Multi-Window Diagnostics Docking Spec

> Status: completed and archived (2026-07-26)
>
> Closure evidence: the dockable Diagnostics layout and restore path are implemented in
> `labs/multi_window_lab/multi_window_lab_render_path.cpp`; the Vulkan/D3D12 manual acceptance and
> resource-return evidence are recorded in
> `docs/engineering/editor-startup-multi-window-manual-test-runbook.md` §10.

## 目标

修正 `multi_window_lab` 人工测试界面：`Multi-Window Diagnostics` 不再覆盖主 dockspace、拦截
后方工具窗口的鼠标输入。诊断与故障注入能力保持完整，Vulkan 与 D3D12 共用同一行为。

## 当前问题

`DrawDiagnostics()` 每帧把诊断窗口固定在主 viewport 左上角，并组合使用
`ImGuiWindowFlags_NoDocking`、`AlwaysAutoResize`、`NoSavedSettings`。因此窗口只能作为固定浮层存在，
内容增长后会遮住 `Synthetic Hierarchy` 及其他 docked 工具，并阻止点击被遮挡区域。

## 锁定设计

- 将 `Multi-Window Diagnostics` 作为第四个正常 ImGui 工具窗口绘制。
- 删除强制 main viewport、固定位置、固定宽度、背景透明度和 `NoDocking` 浮层约束。
- 默认 dock layout 把 Diagnostics 与 `Synthetic Hierarchy` 放入同一个左侧 tab group。
- Diagnostics 默认保持打开；用户可通过 tab 切换，也可像其他工具窗口一样拖出和重新停靠。
- `Restore initial dock layout` 同时重新打开 Diagnostics，并恢复上述默认 tab group。
- Diagnostics 不计入三个 synthetic M1 tool 的开关、scripted detach/redock 数量或验收窗口计数；
  scripted 流程只继续操作 Hierarchy、Inspector、Metrics。

## 非目标

- 不改变 diagnostics 数据、故障注入语义或 RHI/backend 行为。
- 不把 lab UI 升格为产品 Editor UI。
- 不调整三个 synthetic tool 的默认左右布局。
- 不新增持久化设置或公共 API。

## 验证

1. 构建 `multi_window_lab`。
2. 启动 Vulkan 与 D3D12 manual lab，确认 Diagnostics 默认位于左侧标签组且不覆盖其他面板。
3. 在 Diagnostics 与 Hierarchy 间切换，确认后方区域可点击。
4. 拖出、停靠 Diagnostics，确认它按普通工具窗口工作。
5. 点击 `Restore initial dock layout`，确认四个工具恢复，Diagnostics 与 Hierarchy 回到左侧标签组。
6. 重跑 scripted 1-cycle，确认脚本仍只创建三个 synthetic aux，最终资源与窗口计数回到基线。
