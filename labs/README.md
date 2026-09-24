# labs/ — Duct Engine 实验沙盒

> `labs/` 是隔离实验入口，不是产品面。写代码前先读本文件和仓库根 `AGENTS.md`
> 的「labs/ Sandbox Rules」一节。

## labs/ 是什么

`labs/` 装的是隔离的实验入口。CMake 注册的 lab 都是独立 `add_executable`，
有自己的 `main()`、窗口和帧循环，只能向下链接它要验证的 engine 库；
`geometry_lab` 是不构建引擎的用户原型（单文件 HTML + Node/Playwright）。

| Lab | 目的 | 依赖 / 运行 | 最近验证 |
| --- | --- | --- | --- |
| `multi_window_lab` | M1-E 真实 detach/redock 与多窗口生命周期认证宿主：一个 Application/device/submission timeline，主窗口 + synthetic tool 原生辅助窗口，双 backend lifecycle/fault/IME/DPI diagnostics | `engine/application` + `engine/platform` + `engine/rendering` + `engine/ui/imgui_backend`；不依赖 `editor-app` | H2 活跃人工认证宿主（scripted soak、故障注入与人工矩阵见 [`multi_window_lab/README.md`](multi_window_lab/README.md)） |
| `native_chrome_lab` | 真实 OS/native window chrome 验证：NativeDecorated / CustomEditorChrome、client hit-test、maximize action owner、SDL video driver、窗口命令、dirty close guard 和 DPI diagnostics（`--mode native` / `--mode custom` / `--dirty` / `--dpi-warning`） | `engine/application` + `engine/platform` + `engine/ui/editor_framework` / `editor_widgets` | 最近验证日期未知（git 历史只记录代码改动，无运行/人工验证记录） |
| `rendering_lab` | 隔离验证渲染管线地基；当前有 app shell + Clear/PBR/Grid screen registry，PBR/Grid 尚未毕业为真实 GPU 管线 | `engine/application` + `engine/rendering/rhi/frame_graph` 装配所需 | 最近验证日期未知（git 历史只记录代码改动，无运行/人工验证记录） |
| `geometry_lab` | 用户几何建模原型：倒角、网格整理/局部变形、交互与自动回归夹具；不依赖或构建引擎 | 非 CMake target；Node + Playwright + 本机 Edge，运行见 [`geometry_lab/README.md`](geometry_lab/README.md) | 2026-09-15 本机自动回归通过（34 项、未捕获页面异常 0），尚未用户人工视觉验收（`geometry-lab-research.md`） |
| `modeling_workspace` | 独立建模工作台原型：场景对象、组件选区、几何操作与事务历史；不覆盖旧 Lab | 非 CMake target；本地 HTML + Three.js + Node；见 [`modeling_workspace/README.md`](modeling_workspace/README.md) | 2026-09-24：Node 12/12、浏览器脚本 16/16；用户视觉验收待定 |

labs 在概念上是 `editor-app` / `runtime-app` 的兄弟，但目的是实验和验证，不是发布。
默认不参与构建。

## UI labs 清理状态

旧 `ui/dgui_lab` 和 `ui/tool_shell_reference` 已在 UI0 架构重建中删除。它们的 gallery、
theme、visual budget 和 tool-shell reference 不属于新编辑器地基，也不会作为兼容来源恢复。
新 DGUI 的 contract 由 `engine/ui/dgui` 单测、fake Project Manager preview 和最终 boundary
checker 验证。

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

默认不构建。CMake 注册的 lab 需要时显式开启：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target native_chrome_lab
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target rendering_lab
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target multi_window_lab
```

`multi_window_lab` 的运行参数、脚本循环、故障注入和人工矩阵见
[`multi_window_lab/README.md`](multi_window_lab/README.md)。

`geometry_lab` 不是 CMake target，不受 `DUCT_BUILD_LABS` 影响；运行方式与证据目录见
[`geometry_lab/README.md`](geometry_lab/README.md)。

`check_include_boundaries.py` 扫描全仓、与 `DUCT_BUILD_LABS` 开关无关。
