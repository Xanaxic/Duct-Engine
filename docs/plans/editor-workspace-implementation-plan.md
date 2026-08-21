# Editor Workspace 实施计划

> 状态：**架构已写，代码未开始替换**。
>
> 产品权威：`docs/plans/editor-workspace-product-logic-plan.md`（2026-08-20 批准）。
> 目标架构：`docs/architecture/04-editor/editor-workspace-runtime.md`。
>
> 上一版 EW-02B / LayoutOwner / 固定 Region cutover 已中止，不得恢复执行。

## 怎么做

按新架构 **整段替换** 当前 Scene Workspace 布局路径。不做新旧兼容，不包一层新 API，不留旧
owner 给 Git 回退用。

当前代码仍是 EW-02A：三个固定 Region、DGUI Host、preset、native topology 反写。那是被否的第一版，
替换时删掉，不是演进。

用户本地现有布局文件，落地那天作废：读不了就留下原文件，用默认布局。不迁移、不双读。

本计划 **不授权开始写代码**。用户明确说开始替换后再动 `editor-app/app/workspace/`。

## 替换时要换掉

- `editor_dock_region.h`：Documents / Panels / Utilities
- `editor_workspace_presets.*`：按 Region 生成默认 DGUI 树
- `editor_workspace_shell_layout.*`：屏幕切成三个 Region 矩形
- `editor_scene_workspace_docking.*`：当前上帝对象，含 native 反写
- `editor_workspace_persistence.*`：旧 schema / Region / blob 字段
- `editor_workspace_runtime.*`、`editor_workspace_host_reducer.*`、
  `editor_workspace_drag_transaction.*`：把 Workspace 当顶层可拖 Tab，PRD 未要求

窗格绘制留下：Viewport / Hierarchy / Inspector / Asset Browser / Console / Output / Toolbox 的
surface 和 projector。启动期 Pane Registry 可以留作登记入口，但不再映射永久 Region。

## 替换时必须满足

- 底下是窗格登记 + 布局树 + Scene 规矩 + 一条改树入口；
- Tool Station 是吸附件，不是普通窗格；
- DGUI 只画，不改谁在哪个 Tab；
- Hide 不按剩余窗格重建默认布局；
- 布局文件只有一版产品摆法；旧文件拒绝并回默认；
- 不接正式 Multi-Viewport，不预埋多 Workspace。

## 验证

有用户可见变化时，启动正式 `duct_editor` 做人工验收。自动测试不能代替。

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor
```

涉及架构 front-matter 时才跑 archmap；只改正文不手改 `MAP.md` / `architecture.json` /
`module-registry.md`。
