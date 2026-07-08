# labs/ — Duct Engine 实验沙盒

> `labs/` 是隔离实验入口，不是产品面。写代码前先读本文件和仓库根 `AGENTS.md`
> 的「labs/ Sandbox Rules」一节。

## labs/ 是什么

`labs/` 装的是隔离的实验性可执行程序。每个 lab 都是独立 `add_executable`，
有自己的 `main()`、窗口和帧循环，只能向下链接它要验证的 engine 库。

| Lab | 目的 | 依赖 |
| --- | --- | --- |
| `ui/dgui_lab` | opt-in DGUI QA lab，验证 DGUI/theme/icon/widget matrix、visual budget、effect diagnostics 和 frame stats；不承载产品 Workbench、Project Manager mock 或 authoring 路线 | `engine/ui/*` + platform/rhi/application 装配所需 |
| `ui/authoring_tool_reference_shell` | opt-in UI Authoring Tool Reference Shell；冻结 DGUI/UI authoring 工具外壳的布局、颜色、面板组织和交互节奏，不是正式 Workbench | `engine/tools/ui_authoring` + `engine/ui/*` + platform/rhi/application 装配所需 |
| `native_chrome_lab` | 真实 OS/native window chrome 验证：NativeDecorated / CustomEditorChrome、hit-test、窗口命令、dirty close guard 和 DPI diagnostics | `engine/application` + `engine/platform` + `engine/ui/editor_framework` / `editor_widgets` |
| `rendering_lab` | 隔离验证渲染管线地基；当前有 app shell + Clear/PBR/Grid screen registry，PBR/Grid 尚未毕业为真实 GPU 管线 | `engine/application` + `engine/rendering/rhi/frame_graph` 装配所需 |

labs 在概念上是 `editor-app` / `runtime-app` 的兄弟，但目的是实验和验证，不是发布。
默认不参与构建。

## dgui_lab 当前边界

`dgui_lab` 现在只保留 DGUI QA surface：

- DGUI Foundation
- Theme Gallery
- Icon / Button / Toolbar Matrix
- Panel Shell / Viewport Chrome / Dialog and Feedback Matrix
- DGUI Quality Matrix
- Diagnostics

它不再包含 Project Manager / Editor Workspace / Window Chrome 产品 fixture，不再包含
Project Manager showcase 或 widget inspector。未来 UI Authoring Workbench 必须走新的
asset-centric 工具路线，不能复用旧 `labs/ui_lab` 产品壳，也不能把 `dgui_lab`
QA router/app state 当作 Workbench 壳。

## authoring_tool_reference_shell 当前边界

`authoring_tool_reference_shell` 是 UI Authoring Tool Reference Shell。它只保留当前样板间的
工具外壳视觉参考：

- Menu Bar / Tool Bar / Library / Canvas / Inspector / Hierarchy / State Matrix /
  Diagnostics / Status Bar 的区域组织。
- Cursor-black 背景、灰黑面板和 Half-Life orange accent 的工具壳方向。
- Canvas artboard、受限 splitters、左右/底部工具面板的交互节奏。

它不是 DGUI runtime UI reference，不是 Duct Engine 产品 UI reference，不是 editor-app UI
reference，也不是正式 Workbench 的架构基础。后续正式 UI Authoring Workbench 另起入口；
本 lab 只作为可打开的 visual reference executable。

## 三条硬规则

这些规则由 `tools/check_include_boundaries.py` 强制，违反则 CI 红：

1. **labs 只能向下依赖 `engine/`。** 不许 include `editor-app/` 或 `runtime-app/`。
2. **没有任何生产代码可以依赖 labs。** `engine/`、`editor-app/`、`runtime-app/`、`tests/`
   一律禁止 include `labs/**`。
3. **要进产品的组件必须毕业到 `engine/` 或对应产品 owner。** lab 里的代码不是最终交付物，
   产品面不会直接拿 lab 实现。

## 与生产面的不同尺度

- lab 里允许快速试错：写死常量、临时布局、demo 代码都可以，因为边界规则保证它污染不到生产。
- lab 仍遵守基本卫生：`duct::` 命名、`Result<T>` 错误处理、不引入反向依赖、`.clang-format`。

## 构建

默认不构建。需要时显式开启：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target dgui_lab
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target ui_authoring_tool_reference_shell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target native_chrome_lab
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target rendering_lab
```

`check_include_boundaries.py` 扫描全仓、与 `DUCT_BUILD_LABS` 开关无关。
