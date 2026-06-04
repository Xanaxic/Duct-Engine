# Duct Engine

> **项目状态**：早期引擎地基阶段。核心子系统（ECS、序列化、场景、资源、渲染 RHI）已有 v0 骨架实现；渲染功能尚浅（清屏 + 三角形 + 纹理四边形），游戏层功能（物理、音频、脚本、编辑器工具）尚未实现。

Duct Engine 是一个 C++20 3D 游戏引擎工程。当前仓库具备完整的基础工程骨架：根 CMake、`duct_core` / `duct_platform` / `duct_rhi` / `duct_frame_graph` / `duct_gpu_bridge` / `duct_ecs` / `duct_serialization` / `duct_scene` / `duct_application` 等核心 target、`duct_runtime` / `duct_editor` 两个入口程序、Application 游戏循环、Vulkan 清屏渲染，以及默认启用的测试全部通过（另有少量 GPU/window 集成测试默认禁用）。

## 当前状态

### 已实现（v0 骨架）

- ✅ Phase 0：全部 Task 0-13 已落地并验证
- ✅ Phase 1 Rendering Core：
  - RHI 公共 API 去 Vulkan 化（Shader/Pipeline/Buffer descriptor、enum、public API）
  - GPU Bridge 上传（CPU-visible + GPU-only staging buffer + Texture Upload）
  - Buffer 写入、Copy、Barrier 能力
  - Frame Graph 资源模型 v1（ResourceHandle、ExecuteContext、Backbuffer）
  - Runtime Triangle Mode（`rendering.mode = "triangle"`）
  - **Texture2D / Sampler / Descriptor v0**：完整 Vulkan 后端实现
    - VulkanTexture / VulkanSampler RAII 封装
    - CopyBufferToTexture（RHI + Vulkan 后端）
    - GPU Bridge UploadTexture2D
    - Descriptor Layout / Set / Pool / Update（UniformBuffer + CombinedImageSampler）
    - BindDescriptorSet（RHI Command List）
  - **Textured Quad GPU Integration Test**：全链路验证 shader 采样纹理
  - **Swapchain robustness / Foundation Batch 4**：
    - `VK_SUBOPTIMAL_KHR` 当帧继续渲染/呈现，并把重建延到下一帧边界
    - present mode 最终兜底固定为 Vulkan 保证可用的 FIFO
    - swapchain image count、frame slot、per-image semaphore / per-frame fence 的索引域已显式对账
  - Include boundary 加固
  - Frame lifecycle failure policy（AbortFrame）
- ✅ Phase 2 Engine Core foundations（v0 骨架）：
  - `duct_ecs`：EntityHandle、World、System、ECB、ComponentTraits、public query helpers
  - `duct_serialization`：TypeRegistry reflection macros、BinaryWriter/Reader、schema evolution、Quat/float3 property support
  - `duct_scene` v0：Transform/Hierarchy/Name/Tag components、SceneWorld、ComputeWorldTransforms、SceneSerializer
  - `duct_resource` v0：ResourceRegistry、ResourceLoadQueue（同步加载）、AssetRegistry
  - `duct_scene_renderer` v0：PBR 光照骨架、场景输出管线
  - `duct_postprocess` v0：后处理管线骨架
  - `duct_camera` v0：ECS Camera 组件与系统
- ✅ Foundation industrialization batches（见 `docs/maintenance/foundation-batches/`）：
  - Batch 0-2：验证基础设施、内存安全门禁、身份地基
  - Batch 3 / 3b：资源与并发契约、最小 GPU deferred retirement
  - Batch 4：交换链鲁棒性（SUBOPTIMAL / FIFO fallback / frame-slot 对账）

### 计划中（尚未实现）

- ⚪ 物理（Jolt Physics 集成）
- ⚪ 音频
- ⚪ Lua 脚本
- ⚪ ImGui 编辑器工具
- ⚪ 异步 / 流式资源加载、热重载
- ⚪ Timeline 信号量 / 帧在飞机制重构
- ⚪ Frame Graph 图编译器（自动 barrier、资源 aliasing、pass 剔除）
- ⚪ Bindless 描述符
- ⚪ VFX / 粒子系统

### 项目验证

| 指标 | 状态 |
| ------ | ------ |
| 编译 | ✅ 通过 |
| CTest | ✅ 默认启用测试全部通过（少量 GPU/window 集成测试 DISABLED，见 `ctest -N`） |
| CI | ✅ GitHub Actions Windows + Linux |
| 代码格式 | ✅ .clang-format 规范 |
| Include Boundary | ✅ check_include_boundaries.py 通过 |

### 如何运行

```bash
# 默认 clear mode
./build/debug/runtime-app/duct_runtime.exe

# 切换为 triangle mode：编辑 config/engine.toml
#   [rendering]
#   mode = "triangle"

# 切换为 textured_quad mode：
#   mode = "textured_quad"
```

### 已知限制

- GPU/window 集成测试（`duct_test_vulkan_clear`、`duct_test_triangle_frame_graph`、`duct_test_textured_quad`）需要 Vulkan GPU + 显示环境。默认 `DISABLED`，需通过 CMake 选项 `DUCT_ENABLE_GPU_TESTS=ON` 或 `debug-vcpkg-gpu` preset 启用。CI 不运行 GPU 测试。
- 所有 GPU 集成测试已改为 RHI-only（不再 include Vulkan backend）。
- Vulkan Synchronization2 已迁移到 submit2/barrier2；frame lifecycle / swapchain robustness 已加固；Timeline 信号量未实现。
- 描述符池为固定上限 v0（无增长 / 无 per-frame reset）。
- 资源加载为同步 v0（无异步 / 无热重载 / 无依赖卸载追踪）。
- 序列化 type hash 仍依赖编译器字符串格式（已有编译期护栏，尚未引入显式稳定名宏）；二进制格式 v2 已使用 CRC-32 校验并拒绝 v1 additive 文件。当前限制见 `docs/architecture/IMPLEMENTATION_STATUS.md`，后续缺口以 `docs/maintenance/industrialization-gap-register.md` 为准。

## Agent 代码准则

为保证后续多 Agent 协作时风格一致、可审计、可维护，仓库内统一遵循：

- 工作区 AI 入口（各助手共用，IDE 中立，唯一真身）：[AGENTS.md](AGENTS.md)
- 主规范文档：[docs/engineering/agent-coding-guidelines.md](docs/engineering/agent-coding-guidelines.md)
- 项目覆盖模板：[docs/engineering/project-coding-overrides.md](docs/engineering/project-coding-overrides.md)
- 新项目接入清单：[docs/engineering/new-project-agent-setup-checklist.md](docs/engineering/new-project-agent-setup-checklist.md)

建议在新增项目时复用这三层结构，并仅通过项目级 override 文档维护差异项。

## 已验证命令

Windows 普通 PowerShell 环境下，推荐先通过 [tools/with_msvc_env.ps1](tools/with_msvc_env.ps1) 导入 MSVC 构建环境，再调用 CMake/CTest。这样不需要手工切换到 Developer PowerShell，也能避免标准库头文件与 Windows SDK 工具缺失问题。

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug
.\tools\with_msvc_env.ps1 cmake --build --preset debug
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
```

如果构建或测试可能长时间运行，使用 [tools/run_with_watchdog.ps1](tools/run_with_watchdog.ps1) 包裹命令。它会打印 heartbeat，超过 no-output timeout 会终止进程树并输出日志尾部，避免静默构建长时间空等。

Windows 本地 agent 验证优先使用 `debug-vcpkg-nmake`。它仍然是 MSVC x64/AMD64 + 本地 vcpkg，但绕开当前 Codex/PowerShell 环境里会静默停住的 Ninja 命令执行路径。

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
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
```

在当前仓库状态下，`debug-vcpkg-nmake` 的定向构建与测试已经验证通过。

`debug-vcpkg` 仍保留为本地 vcpkg Debug 构建的 legacy NMake alias；新的 Windows 本地验证默认使用 `debug-vcpkg-nmake`。

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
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

Linux/GCC/Clang 可移植性验证通过 CI 的 Ubuntu matrix 覆盖；Windows 本机可通过 WSL 复跑同一类非 GPU 验证。WSL 里需要可运行的 Linux 发行版、CMake/Ninja/GCC/Clang/Python3、Vulkan loader 开发包、SDL3 所需的 X11/Wayland 开发包，以及可用的 Linux `VCPKG_ROOT`。

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

仓库同时提供了 VS Code / Cursor 可直接复用的配置：

- [ .vscode/tasks.json ](.vscode/tasks.json) 中的 `configure clang-cl debug` / `build clang-cl debug` / `test clang-cl debug`
- [ .vscode/launch.json ](.vscode/launch.json) 中的 `LLDB Debug Runtime (clang-cl)` / `LLDB Debug Editor (clang-cl)`
- [ .vscode/extensions.json ](.vscode/extensions.json) 中的 CodeLLDB / clangd / CMake Tools 推荐扩展

要使用 LLDB 调试，请安装 CodeLLDB 扩展（`vadimcn.vscode-lldb`）。

GPU/window 集成测试（需要 Vulkan GPU + 显示器）：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure
```

## 运行入口

```powershell
.\build\debug\runtime-app\duct_runtime.exe
.\build\debug\editor-app\duct_editor.exe
.\build\debug-clangcl\runtime-app\duct_runtime.exe
.\build\debug-clangcl\editor-app\duct_editor.exe
```

## 依赖说明

当前仓库通过 [tools/bootstrap_vcpkg.ps1](tools/bootstrap_vcpkg.ps1) 准备 [vcpkg.json](vcpkg.json) 中声明的依赖。vcpkg 源码检出位于 `extern/vcpkg`，固定 commit 记录在 [cmake/vcpkg-version.txt](cmake/vcpkg-version.txt)；manifest 依赖默认安装到 `build/debug/vcpkg_installed`。如果你已经有外部 vcpkg 环境变量，也可以使用 `debug-vcpkg-env`。

当前顶层依赖包括：SDL3、Vulkan Headers、Vulkan Memory Allocator、fmt、GoogleTest、Tracy、zstd、EnTT、Assimp、stb、nlohmann-json。

Windows 可执行文件图标来自仓库根目录的 [Duct_Engine_logo.svg](Duct_Engine_logo.svg)，生成脚本位于 [tools/generate_windows_icon.ps1](tools/generate_windows_icon.ps1)。

## 仓库结构

```text
engine/        引擎静态库源码
runtime-app/   运行时入口
editor-app/    编辑器入口
tests/         单元测试
cmake/         公共 CMake 模块
config/        默认配置
docs/          架构与实施文档
```

## 下一步

Phase 0、Phase 2 核心骨架和 foundation batches 0-4 已完成主要地基加固。下一阶段重点：补跑 GPU/window validation，并按 `docs/maintenance/industrialization-gap-register.md` 继续推进后续架构缺口（Frame Graph 编译器、异步资源、bindless / descriptor、GPU 上传 / allocator 等）和 Scene Renderer、资源管线、编辑器工具等上层功能。
