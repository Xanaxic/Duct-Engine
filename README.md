# Duct Engine

Duct Engine 是一个 C++20 3D 游戏引擎，产品入口是 runtime、editor 和 asset importer。

已经实现的行为，以及仍只是设计的部分，以 [代码库现状](docs/architecture/CODEBASE_REALITY.md) 和 [实现状态矩阵](docs/architecture/IMPLEMENTATION_STATUS.md) 为准。模块职责从 [架构总览](docs/architecture/00-overview.md) 进入。文档放哪见 [docs/README.md](docs/README.md)。给 agent 的工作入口是 [AGENTS.md](AGENTS.md)，编码约定在 [agent-coding-guidelines.md](docs/engineering/agent-coding-guidelines.md)。

## 验证与运行

### 项目验证入口

| 指标 | 状态 |
| ------ | ------ |
| 编译 | Windows 本地使用 `debug-msvc-vcpkg-ninja`；失败或静默停滞时回退 `debug-clangcl-vcpkg` |
| CTest | 默认非 GPU 测试走 `debug-msvc-ninja-no-benchmark`；compiler fallback 对应 `debug-clangcl` |
| CI | `.github/workflows/ci.yml` 覆盖 hosted Ubuntu CPU/tooling 门禁；渲染相关 PR 记录本地 GPU 证据需求，但不调度仓库中不存在的 GPU runner |
| 代码格式 | `.clang-format` + 钉死的 `tools/clang-format-version.txt`；`python tools/check_clang_format.py --root . --version-only` |
| Include Boundary | `python tools/check_include_boundaries.py` |

### 关键专题入口

- Asset Browser 架构与 owner 边界：[duct-asset-browser-architecture.svg](docs/reference/rendering/duct-asset-browser-architecture.svg)
- Editor Workspace / Dock 当前合同：[docs/reference/editor-workspace/README.md](docs/reference/editor-workspace/README.md)
- 内存观测与采样操作手册：[docs/engineering/memory-checks.md](docs/engineering/memory-checks.md)

### 如何运行

```bash
# 唯一受支持的运行模式是 scene（config/engine.toml [rendering] mode；其它值在配置加载时被拒绝）
./build/debug-msvc-ninja/runtime-app/duct_runtime.exe

# 从项目 manifest 启动
# 项目内 engine.toml 未提供 [resources] engine_resource_dir 时，runtime 必须额外指定内置资源根
./build/debug-msvc-ninja/runtime-app/duct_runtime.exe --project path/to/game.ductproj --engine-resource-root resources/engine
./build/debug-msvc-ninja/editor-app/duct_editor.exe --project path/to/game.ductproj

# 无参数 editor 启动 Project Manager（同样使用 scene mode 与内置 /engine 资源）
./build/debug-msvc-ninja/editor-app/duct_editor.exe

# 从非 repo-root 工作目录启动 runtime/editor 时，显式指定内置资源目录
./build/debug-msvc-ninja/runtime-app/duct_runtime.exe --engine-resource-root path/to/resources/engine
./build/debug-msvc-ninja/editor-app/duct_editor.exe --engine-resource-root path/to/resources/engine

# scene mode 会从 --engine-resource-root 或 [resources] engine_resource_dir 挂载 /engine，并加载内置
# sample mesh/material。preview sample 不创建默认 environment；当场景显式提供 EnvironmentComponent
# 时，preview path 仍可解析 /engine 下的 kiara_1_dawn.ductenv 和 brdf_lut.ducttex。
# IBL 验证路径是 real-content DamagedHelmet E2E；缺失资源会显式失败。
# editor 的产品资源根来自 bootstrap：显式 --engine-resource-root，或未提供时按默认 CWD 路径加载
# config/engine.toml 的 [resources] engine_resource_dir；它不读取项目内 engine.toml 的 [resources] 段。
```

## 常用验证命令

Windows 普通 PowerShell 环境下，推荐先通过 [tools/with_msvc_env.ps1](tools/with_msvc_env.ps1) 导入 MSVC 构建环境，再调用 CMake/CTest。这样不需要手工切换到 Developer PowerShell，也能避免标准库头文件与 Windows SDK 工具缺失问题。

如果构建或测试可能长时间运行，使用 [tools/run_with_watchdog.ps1](tools/run_with_watchdog.ps1) 包裹命令。它会打印 heartbeat，超过 no-output timeout 会终止进程树并输出日志尾部，避免静默构建长时间空等。

Windows 本地验证使用 `debug-msvc-vcpkg-ninja`。它是 MSVC `cl` + Ninja + repo-local vcpkg
的并行路径；只有当前 MSVC 路径真实失败或无输出停滞时，才回退到
`debug-clangcl-vcpkg`。仓库不再提供 NMake preset。

首次在一台 Windows 机器上配置仓库，或发现 `extern/vcpkg` 为空时，先执行本地依赖 bootstrap。完整说明见 [docs/engineering/local-windows-setup.md](docs/engineering/local-windows-setup.md)。

```powershell
.\tools\print_env_report.ps1
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows -AllowClone
```

日常构建前可重复运行 bootstrap；它会复用已 pin 的 `extern/vcpkg` 并确保 manifest 依赖安装到本地 build tree。

```powershell
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows
```

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

clang-cl fallback 使用同一个本地 vcpkg installed tree，适合在 MSVC+Ninja 配置或构建失败时验证 ABI-compatible LLVM 前端路径。

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug-clangcl --output-on-failure
```

NMake preset 已移除。不要通过 `-G "NMake Makefiles"` 临时重建旁路。

构建/测试诊断工具集中放在 [tools/build_test/README.md](tools/build_test/README.md)。常用入口：

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -PlanOnly
python tools\build_test\audit_build_graph.py --root .
python tools\build_test\report_test_topology.py --root . --min-bundle-targets 4
python -m pytest tools\tests tools\build_test\tests -q
```

可选：如果你想在 VS Code / Cursor 里改用 `clang-cl` 编译、`lld-link` 链接、`lldb` 调试，可以使用仓库新增的 `debug-clangcl-vcpkg` / `debug-clangcl` preset。

需要注意两点：

1. Windows 上这条链路仍然是 **LLVM 前端 + MSVC ABI**，所以依然需要通过 [tools/with_msvc_env.ps1](tools/with_msvc_env.ps1) 导入 MSVC 头文件、STL 和 Windows SDK 环境。
2. 根 CMake 与 [tools/with_msvc_env.ps1](tools/with_msvc_env.ps1) 会自动优先检测 `DUCT_LLVM_BIN`、`D:\Compiler\LLVM-x64\bin`、`C:\Program Files\LLVM\bin`。如果你的 LLVM x64 安装在其他位置，请设置 `DUCT_LLVM_BIN` 指向 LLVM 的 `bin` 目录。

```powershell
$env:DUCT_LLVM_BIN = 'C:\Program Files\LLVM\bin'
.\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug-clangcl --output-on-failure
```

Linux/GCC/Clang 可移植性由 CI 的 Ubuntu matrix 覆盖；Windows 本机可通过 WSL 复跑同一类非 GPU 验证。WSL 里需要可运行的 Linux 发行版、CMake/Ninja/GCC/Clang/Python3、Vulkan loader 开发包、SDL3 所需的 X11/Wayland 开发包，以及可用的 Linux `VCPKG_ROOT`。

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

仓库同时提供了 VS Code / Cursor 可直接复用的配置：

- [ .vscode/tasks.json ](.vscode/tasks.json) 中的 `configure clang-cl debug` / `build clang-cl debug` / `test clang-cl debug`
- [ .vscode/launch.json ](.vscode/launch.json) 中的 `LLDB Debug Runtime (clang-cl)` / `LLDB Debug Editor (clang-cl)`
- [ .vscode/extensions.json ](.vscode/extensions.json) 中的 CodeLLDB / clangd / CMake Tools 推荐扩展

要使用 LLDB 调试，请安装 CodeLLDB 扩展（`vadimcn.vscode-lldb`）。

GPU/window 集成测试（需要 Vulkan/D3D12 GPU + 显示环境）：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
.\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure
```

渲染相关改动的本地 strict GPU gate 使用 fetched real-content assets：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
```

## 运行入口

```powershell
# canonical Windows 树（compiler fallback 为 build/debug-clangcl）
.\build\debug-msvc-ninja\runtime-app\duct_runtime.exe
.\build\debug-msvc-ninja\editor-app\duct_editor.exe
```

## 依赖说明

当前仓库通过 [tools/bootstrap_vcpkg.ps1](tools/bootstrap_vcpkg.ps1) 准备 [vcpkg.json](vcpkg.json) 中声明的依赖。vcpkg 源码检出位于 `extern/vcpkg`，固定 commit 记录在 [cmake/vcpkg-version.txt](cmake/vcpkg-version.txt)；manifest 依赖默认安装到 `build/debug/vcpkg_installed`。如果你已经有外部 vcpkg 环境变量，也可以使用 `debug-vcpkg-env`。

当前顶层依赖包括：SDL3、Vulkan Headers、Vulkan Memory Allocator、fmt、GoogleTest、Tracy、zstd、EnTT、Assimp、stb、nlohmann-json。

Windows 可执行文件图标来自仓库根目录的 [Duct_Engine_logo.svg](Duct_Engine_logo.svg)，生成脚本位于 [tools/generate_windows_icon.ps1](tools/generate_windows_icon.ps1)。
Editor / UI icon 资产交付标准见 [docs/engineering/ui-icon-asset-standards.md](docs/engineering/ui-icon-asset-standards.md)；brand source SVG 放在 `resources/source/design/brand/`，功能 UI icon 放在 `resources/source/design/icons/<size>/`，运行 `python tools\ui_icon_atlas\build_editor_icon_atlas.py --check` 校验 runtime atlas/generated headers/provenance 是否同步。brand 资产和功能 UI icon 不要混用。

## 仓库结构

```text
engine/        引擎静态库源码
runtime-app/   运行时入口
editor-app/    编辑器入口
tools/         构建/开发工具与离线 tool 目标
labs/          opt-in 实验沙盒（见 labs/README.md）
tests/         单元测试
cmake/         公共 CMake 模块
config/        默认配置
docs/          架构与实施文档
```

活跃计划在 `docs/plans/`。目录约定见 [docs/README.md](docs/README.md)。
