# Duct Engine

> **项目状态**：早期引擎地基阶段，但已不是空壳。核心 runtime（Core、Platform、RHI/Vulkan +
> D3D12 resource/copy/draw Forward slice、ECS、Serialization、Scene、Resource、Scene Renderer、Application）
> 已有真实实现；Editor v0 已能运行 DockSpace + Viewport + Hierarchy/Inspector 写回、
> project-mode 默认场景保存、Open Scene / Save As、Undo/Redo、认证 caption/menu/toolbar/status chrome 和 gizmo tools；
> SimulationDomain、Project manifest seam、Networking N0+N1 地基、N2 replication pilot、
> DGUI Foundation 已完成 UI0 架构重建；旧 UI Lab、旧 visual effects/budget 和临时 editor
> 空 workspace 入口已删除；批准的 Project Manager renderer 已切为正式产品 surface，dev-only
> preview 参数仅保留 scenario/capture 视觉 oracle。正式 Manager 已接入真实 ProjectIndex、项目
> 操作与有序 Workspace handoff。
> Physics、audio、scripting、runtime UI、save system 等 gameplay-facing 模块仍是 planned。

Duct Engine 是一个 C++20 3D 游戏引擎工程。当前仓库具备 40 个 `engine/` 静态库 target、
3 个产品入口（`duct_runtime`、`duct_editor`、`duct_asset_importer`）和 1 个构建工具入口
（`duct_generate_editor_box`；opt-in lab 入口见 [labs/README.md](labs/README.md)）、Application 游戏循环、
Vulkan/SDL3 runtime、D3D12 resource/copy/draw Forward slice、场景渲染、资源/序列化、SimulationDomain、
Project manifest、编辑器 v0、UI/渲染实验沙盒和网络/复制地基。当前真实/计划边界以
[docs/architecture/CODEBASE_REALITY.md](docs/architecture/CODEBASE_REALITY.md) 为准。

## 当前状态

### 已实现 / 已落地的 v0 地基

- ✅ Core / Platform / Jobs
  - `duct_core`：数学、Result/error、日志、VFS、CVar、内存分配/泄漏报告、稳定身份、
    `.ductproj` Project manifest parser、反射 metadata、时间 primitive。
  - `duct_platform`：SDL3 window、event、input、timer 抽象。
  - `duct_jobs`：enkiTS-backed JobSystem、job counters、`ParallelFor`、main-thread pinned jobs、显式 shutdown。
- ✅ Rendering / Resource
  - `duct_rhi` / `duct_rhi_dispatch` + `duct_rhi_vulkan` / `duct_rhi_d3d12`：Vulkan 1.3
    backend、swapchain、command list、pipeline、descriptor、buffer/texture、Texture2D/TextureCube、
    Sync2；D3D12 已接通 adapter、resource/copy/readback、descriptor/pipeline、command-list draw
    和 Forward product path，ray tracing / bindless / async transfer 等仍是后续。
  - `duct_render_core` / `duct_render_runtime` / `duct_render_transient_runtime`：render runtime
    公共 contract、Forward provider registry、frame lifecycle 和 FrameGraph transient physicalization runtime。
  - `duct_frame_graph`：compile plan 已拥有 pass 注册、state/lifetime/barrier、queue sync、
    conservative alias、pass culling、debug dump 和 history/AS scratch contract；transient texture/buffer
    physicalization 已接到 RHI placed-resource seam。
  - `duct_gpu_runtime` / `duct_gpu_upload`：GPU lifecycle、descriptor、upload/readback ticket、retirement
    与 Resource-facing upload request glue；upload ticket 带 staging-copy/direct-write visibility proof。
  - `duct_render_assets` / `duct_render_residency`：render-side typed asset policy 与 GPU mesh/texture/material/environment
    typed residency owner。
  - `duct_scene_renderer`：ECS scene extraction、PBR light v0、CPU frustum culling、skybox/IBL v0；
    GPU mesh/texture/material/environment residency record 由 `duct_render_residency` 拥有。
  - `duct_render_overlays`：产品 overlay pass 地基与 analytic editor grid，读取 scene depth、写回 scene color。
  - `duct_postprocess`：Reinhard tonemap pass。
- ✅ ECS / Serialization / Scene
  - `duct_ecs`：World、EntityHandle、components、ECB、System access metadata、顺序 ECS Scheduler、
    fixed-step `SimulationDomain`。
  - `duct_serialization`：Binary format v2、CRC-32、schema validation、stable reflection names、enum metadata/property 支持。
  - `duct_scene`：SceneWorld、Transform/Hierarchy/Name/Tag/EnvironmentComponent、SceneSerializer v6、SceneEntityId 双向 remap。
  - `duct_resource`：AssetRegistry、ResourceRegistry、ResourceRef/Handle、同步 ResourceLoadQueue；
    `.ducttex` CPU-side format 覆盖 RGBA8、RGBA16F、R16G16F，`.ductenv` 覆盖 RGBA16F environment cube / irradiance / GGX prefilter payload。
  - `duct_camera`：CameraComponent、ProjectionType enum reflection、CameraSystem。
- ✅ Editor v0
  - `duct_editor_app` 装配 `EditorRenderPath` 与 Project Manager render path。
  - 自写 `duct_imgui_backend`，不使用 Dear ImGui 官方 SDL/Vulkan backend。
  - DockSpace、Viewport panel、ViewportColor texture、Hierarchy + 可写 Inspector、EditorReflectionContext。
  - 输入路由由 backend capture state → DGUI → viewport → global 的优先级统一处理。
  - `duct_ui_theme`、`duct_ui_runtime`、`duct_dgui` 分别负责 token、runtime 资源和唯一 native drawing facade。
  - Editor raster icon atlas 由 `resources/source/design/{brand,icons/<size>}/*.svg`（`class` 只有
    `brand`/`icon` 两种）+ `editor_icons.manifest.json` 通过
    `tools/ui_icon_atlas/build_editor_icon_atlas.py` 确定性生成，provenance 记录 source hash 与
    generated atlas hash。
  - `duct_dgui` 是编辑器唯一 native drawing facade：拥有 frame/window/canvas、ID、布局、输入命中、
    popup/modal、text/icon/image 和 Duct-owned interaction result；上层 production code 不得直接调用 ImGui。
  - `duct_imgui_backend` 只拥有 native context、font/icon/texture registry、frame token 和 RHI 提交；
    资源缺失、句柄失效或固定 texture ceiling 超限均返回显式错误。
  - `duct_editor_widgets` 已认证 button、toolbar、status pill、shell bar、viewport/gizmo
    相关 primitive；button/status/shell chrome 当前内部组合 DGUI primitives，editor product
    chrome 已接回 caption/menu/toolbar/status。
  - Project Manager renderer 已切入真实产品入口：无参数 `duct_editor` 与 invalid `--project`
    startup-error 都进入 app-private `ProjectManagerSurfaceRoute` 和唯一正式 surface；
    `--pm-visual-preview` 只覆盖 dev-only scenario/capture。正式 route 读取真实 ProjectIndex，支持
    Create/Open/Import/Scan Folder/Browse/Reveal/Remove/显式 reset；Scan Folder 使用 Application-owned
    JobSystem、cooperative cancel 和 generation/revision guarded atomic index commit，不阻塞 UI tick；
    Create/Open 成功后先完整销毁 Manager Application，再由 bootstrap 重新校验项目并启动 Workspace。
  - `EditorCommandStack`、EditorSceneDocument/SceneDocument、SetTransformCommand、Translate/Rotate/Scale gizmo tools
    已接入 document-scoped transaction。
- ✅ Project manifest seam
  - `.ductproj` v1、`ProjectId`、项目内 `engine.toml`、`/project` VFS mount。
  - `duct_runtime --project <path>` / `duct_editor --project <path>` 统一从项目 manifest 启动；
    `duct_editor` 无参数启动 Project Manager。
    两个入口都支持 `--engine-resource-root <path>` 显式指定内置 `/engine` 资源目录；
    `duct_runtime` 在项目 engine.toml 未配置 `[resources] engine_resource_dir` 时必须提供该参数。
  - Editor File → Open Scene / Save / Save As 通过 document controller 和 owner-window native dialogs；
    project mode 默认 Save 写 `Project.defaultScene` 相对 content root；无项目时先进入 Project Manager，
    不再提供临时空 workspace 入口。
- ✅ Networking N0+N1 + N2 pilot
  - `duct_networking` 只依赖 `duct_core`。
  - wire-scoped runtime identity、little-endian `PacketWriter` / `PacketReader`、single-endpoint loopback transport。
  - core reflection 增加 `PropertyHints::Replicated`，仅表示静态复制资格。
  - `duct_replication` 作为独立 pilot target，已落地 reflected schema、announce、full snapshot capture/apply
    和注册进 `SimulationDomain` 的 capture/apply system 壳。
- ✅ Labs / UI0 cleanup
  - 旧 `dgui_lab` 与 `ui_tool_shell_reference` 已删除；它们的 gallery、theme、visual budget
    和工具壳视觉 brief 不属于新编辑器地基。
  - 新 DGUI 由 engine 单测、正式 Project Manager surface、dev-only visual oracle 和 boundary
    checker 验证。
  - `rendering_lab`：E7.6 Rendering Lab foundation，当前是独立 clear/present shell +
    Clear/PBR/Grid screen registry；PBR spheres 和 grid line pipeline 尚未毕业为真实 GPU 管线。

### 计划中 / 尚未实现 / v0 缺口

- ⚪ 物理（Jolt Physics 集成）、音频、Lua 脚本、runtime UI、save system。
- ⚪ Content Browser、Console、Profiler、Graph、Sequencer、Play Mode。
- ⚪ 多场景 tab、mouse picking / box selection、keymap IO。
- 🟡 Project Manager 后续缺口：正式模板目录当前只有 `empty-project`；Duplicate、Rename、
  Save as Template、Template Folder、Delete Template 和 Custom Template persistence 尚未实现，
  Favorite/Refresh 尚未进入 surface intent contract，Check for Updates 仍不可用。Workspace 内运行时
  项目热切换和 per-project registry 隔离也仍未实现。
- ⚪ Networking delta、spawn/despawn、RPC、session/socket、prediction/reconciliation、interest management、authority/security policy。
- ⚪ 异步 / 流式资源加载、热重载、依赖卸载追踪。
- ⚪ Skybox / IBL 后续硬化：当前已接可见 skybox pass、environment bind group set=2、BRDF LUT、
  Poly Haven HDRI demo environment、CPU IBL baker provenance sidecar 和 scene shader IBL v0；
  real-content DamagedHelmet E2E 是 IBL smoke/golden 候选验证路径，preview sample 不承担 IBL
  验证；texture readback 公共合同、基础 clear-to-color golden 和 DamagedHelmet environment
  golden 已落地，仍缺 project-level environment import/cook UI、完整 image-diff/post-process
  golden 和更宽的 cross-backend perf/visual gate。
- 🟡 Frame Graph 后续缺口：AS native backing/barrier execution、async queue waits/signals，
  以及 Forward 产品 pass 迁移到 transient 声明后的更完整 physicalization 覆盖。
- 🟡 GPU memory / descriptor 后续缺口：bindless product path、persistent mapped physical staging ring、
  dedicated async transfer queue、virtual texture streaming、sparse/tiled binding、ray tracing execution 和 live defrag relocation。
- ⚪ VFX / 粒子系统、terrain、PCG、weather、AI navigation。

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

### 已知限制

- GPU/window 集成测试（Vulkan clear / triangle / textured quad / cube texture / real model，
  以及 D3D12 clear / resource / command-list / Forward / real model gates）需要本机 GPU + 显示环境。默认 local flow
  仍 `DISABLED`，需通过 CMake 选项 `DUCT_ENABLE_GPU_TESTS=ON` 或
  `debug-msvc-vcpkg-ninja-gpu` preset 启用。
  GitHub-hosted PR CI 没有 GPU runner，只记录渲染相关改动需要本地 strict gate 证据；不得把
  远程 skip 写成 GPU 通过。显式注册 self-hosted Windows GPU runner 后，仍可通过手动 workflow
  dispatch 执行同一 strict gate；缺 GPU、窗口、driver、fetched assets 或出现 GTest skip 都会失败。
- GPU 集成测试通过 public RHI/dispatch 入口验证后端行为；backend-private 单元测试仍可直接链接具体后端 target。
- Vulkan Synchronization2 已迁移到 submit2/barrier2；frame lifecycle / swapchain robustness 已加固；Timeline 信号量未实现。
- 描述符 / GPU memory scaling 仍是 v0+foundation：Vulkan descriptor pools 有上限增长和预算诊断，
  D3D12 有 bounded descriptor storage，`GpuRuntime` / `RenderResidencyManager` 已拥有 lifecycle 与 residency
  账本；bindless product path、persistent staging ring、async transfer queue 和完整 streaming/defrag 仍未实现。
- 资源加载为同步 v0（无异步 / 无热重载 / 无依赖卸载追踪）。
- Project manifest / Manager workflow 已形成 v0 闭环：Project Manager 支持真实最近项目、
  Open/Create/Import/cancellable background Scan Folder、owner-window async Browse、Reveal/Remove、recent index 损坏保护、
  显式 reset 和 Manager teardown 后的 Workspace handoff；仍不支持 Workspace 内运行时项目热切换、
  per-project registry 隔离或完整模板管理。
- Editor workspace / Project Manager 的 UI 通过 DGUI frame/canvas 绘制；DPI 变化仍要求 backend/runtime
  显式重建，不能绕过 DGUI 或静默复用失效的 font/texture handle；backend texture generation
  allocator 跨 rebuild 保持单调并在耗尽时显式失败。
- Editor 当前仍是单活动 scene document；底层 Open Scene 默认拒绝覆盖 dirty active document，产品路径先进入
  Workbench Save/Discard/Cancel decision surface；Save As 会 rekey document source/binding。
- DGUI 当前仍是 foundation；Project Manager 已作为首个产品流程接入，Content Browser、Console、Settings
  尚未接入。旧 cinematic/effect gallery 不再属于 UI foundation。
- Replication 仍是 N2 pilot：full snapshot + loopback 验证，不包含 delta、spawn/despawn、真实 transport/session、prediction、authority/security policy。
- 持久反射类型应使用 stable literal 路径；parser-derived type name 仅适合 transient/test 路径。二进制格式 v2 使用 CRC-32 校验并拒绝 v1 additive 文件。当前限制见 [docs/architecture/IMPLEMENTATION_STATUS.md](docs/architecture/IMPLEMENTATION_STATUS.md)。

## Agent 代码准则

为保证后续多 Agent 协作时风格一致、可审计、可维护，仓库内统一遵循：

- 工作区 AI 入口（各助手共用，IDE 中立，唯一真身）：[AGENTS.md](AGENTS.md)
- 主规范文档：[docs/engineering/agent-coding-guidelines.md](docs/engineering/agent-coding-guidelines.md)
- 项目覆盖模板：[docs/engineering/project-coding-overrides.md](docs/engineering/project-coding-overrides.md)
- 新项目接入清单：[docs/engineering/new-project-agent-setup-checklist.md](docs/engineering/new-project-agent-setup-checklist.md)

建议在新增项目时复用这三层结构，并仅通过项目级 override 文档维护差异项。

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

构建/测试诊断工具集中放在 [tools/build_test](tools/build_test)。常用入口：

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

## 下一步

当前下一阶段有三条并行主线：

1. Project Manager 后续演进：在已闭合的真实 ProjectIndex/workspace handoff 上补完整模板管理、
   Favorite/Refresh surface contract、项目设置持久化，并在有明确产品需求时单独设计 Workspace 内
   项目热切换与 per-project registry 隔离；继续保持唯一 renderer 和 DGUI/native dialog 边界。
2. 渲染演进：沿 DamagedHelmet real-content E2E 硬化已接通的 skybox/IBL v0，补 project-level
   environment import/cook UI、更完整的 image-diff/post-process golden 和资源/descriptor scaling；
   GPU texture readback/golden 基础已经落地；analytic editor grid 已毕业到产品 overlay pass；
   `rendering_lab` 继续承载 clear/PBR/grid 实验，后续重点是 post-chain、lighting/shadow/GI、
   GPU-driven/meshlet、tooling/golden/perf。
3. 承重 seam 硬化：physics/gameplay systems 接入 `SimulationDomain`、多场景保存模型、
   Replication 的 delta/spawn/session 扩展、Frame Graph 编译器、异步资源和 GPU memory/descriptor scaling。

活跃计划见 [docs/plans/](docs/plans/)。
