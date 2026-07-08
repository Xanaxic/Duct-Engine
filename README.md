# Duct Engine

> **项目状态**：早期引擎地基阶段，但已不是空壳。核心 runtime（Core、Platform、RHI/Vulkan +
> D3D12 resource/copy/draw Forward slice、ECS、Serialization、Scene、Resource、Scene Renderer、Application）
> 已有真实实现；Editor v0 已能运行 DockSpace + Viewport + Hierarchy/Inspector 写回、
> project-mode 默认场景保存、Open Scene / Save As、Undo/Redo、认证 caption/menu/toolbar/status chrome 和 gizmo tools；
> SimulationDomain、Project manifest seam、Networking N0+N1 地基、N2 replication pilot、
> DGUI Foundation（真实字体、Duct-owned style/layout/draw/effects/widgets、visual budget）、
> opt-in `dgui_lab` / `ui_authoring_tool_reference_shell` / `rendering_lab` / `native_chrome_lab` 已落地。
> Physics、audio、scripting、runtime UI、save system 等 gameplay-facing 模块仍是 planned。

Duct Engine 是一个 C++20 3D 游戏引擎工程。当前仓库具备 42 个 `engine/` 静态库 target、
3 个默认可执行入口（`duct_runtime`、`duct_editor`、`duct_asset_importer`）和 4 个 opt-in lab
入口（`dgui_lab`、`ui_authoring_tool_reference_shell`、`rendering_lab`、`native_chrome_lab`）、Application 游戏循环、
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
  - `duct_frame_graph`：v0 pass 注册、依赖校验、顺序执行。
  - `duct_gpu_runtime` / `duct_gpu_upload`：GPU lifecycle/runtime 与 Resource-facing upload request glue；
    texture upload 使用显式 RHI format，当前支持 tightly packed RGBA8/RGBA16F/R16G16F。
  - `duct_scene_renderer`：ECS draw collection、PBR light v0、GPU mesh/texture/material/environment cache、CPU frustum culling、skybox/IBL v0。
  - `duct_render_overlays`：产品 overlay pass 地基与 analytic editor grid，读取 scene depth、写回 scene color。
  - `duct_postprocess`：Reinhard tonemap pass。
- ✅ ECS / Serialization / Scene
  - `duct_ecs`：World、EntityHandle、components、ECB、System access metadata、顺序 ECS Scheduler、
    fixed-step `SimulationDomain`。
  - `duct_serialization`：Binary format v2、CRC-32、schema validation、stable reflection names、enum metadata/property 支持。
  - `duct_scene`：SceneWorld、Transform/Hierarchy/Name/Tag/EnvironmentComponent、SceneSerializer v5、SceneEntityId 双向 remap。
  - `duct_resource`：AssetRegistry、ResourceRegistry、ResourceRef/Handle、同步 ResourceLoadQueue；
    `.ducttexture` CPU-side format 覆盖 RGBA8、RGBA16F、R16G16F，`.ductenv` 覆盖 RGBA16F environment cube / irradiance / GGX prefilter payload。
  - `duct_camera`：CameraComponent、ProjectionType enum reflection、CameraSystem。
- ✅ Editor v0
  - `duct_editor_app` 装配 `EditorRenderPath` 与 Project Manager render path。
  - 自写 `duct_imgui_backend`，不使用 Dear ImGui 官方 SDL/Vulkan backend。
  - DockSpace、Viewport panel、ViewportColor texture、Hierarchy + 可写 Inspector、EditorReflectionContext。
  - 输入路由已收口到 ImGui → Viewport → global 的优先级。
  - `duct_ui_runtime` 是 UI runtime owner；theme/icon/draw context 由 engine UI 层统一提供。
  - Editor raster icon atlas 由 `resources/source/ui/icons/<class>/<role>_<size>.svg` +
    `editor_icons.manifest.json` 通过 `tools/ui_icon_atlas/build_editor_icon_atlas.py` 确定性生成，
    provenance 记录 source hash 与 generated atlas hash。
  - `duct_dgui` 已落地为 Duct-owned UI visual foundation：从 theme runtime 派生 style/metrics，
    提供 Duct-owned geometry/layout、draw primitives、visual budget/quality resolver、
    frame stats、cheap/product-tier effects、Cinematic blur request gate、base widgets 和
    virtual list。
  - `duct_imgui_backend` 支持 asset-backed ImGui font registry、显式 UI texture budget、
    icon atlas 与 DGUI effect atlas 加载/register；缺字体、缺纹理、预算超限走显式错误/诊断。
  - `duct_editor_widgets` 已认证 button、toolbar、status pill、shell bar、viewport/gizmo
    相关 primitive；button/status/shell chrome 当前内部组合 DGUI primitives，editor product
    chrome 已接回 caption/menu/toolbar/status。
  - Project Manager v0 是真实产品入口：无参数 `duct_editor` 打开 Manager，invalid `--project`
    打开 Manager 并显示错误；recent rows 以稳定 `ProjectId` 为身份，Create/Open 成功后尝试更新
    recent index 并进入现有 workspace path。若 recent index 损坏或写入失败，Manager 显示诊断但
    不覆盖损坏 index，也不阻断已验证/已创建项目进入 workspace。
  - `EditorCommandStack`、EditorSceneDocument/SceneDocument、SetTransformCommand、Translate/Rotate/Scale gizmo tools
    已接入 document-scoped transaction。
- ✅ Project manifest seam
  - `.ductproj` v1、`ProjectId`、项目内 `engine.toml`、`/project` VFS mount。
  - `duct_runtime --project <path>` / `duct_editor --project <path>` 统一从项目 manifest 启动；
    `duct_editor` 无参数启动 Project Manager。
    两个入口都支持 `--engine-resource-root <path>` 显式指定内置 `/engine` 资源目录。
  - Editor File → Open Scene / Save / Save As 通过 document controller 和 owner-window native dialogs；
    project mode 默认 Save 写 `Project.defaultScene` 相对 content root；dev-empty/no-project
    workspace 是 `Unsaved` dirty scene document，Save 显式要求 SaveAs，不会写默认路径。
- ✅ Networking N0+N1 + N2 pilot
  - `duct_networking` 只依赖 `duct_core`。
  - wire-scoped runtime identity、little-endian `PacketWriter` / `PacketReader`、single-endpoint loopback transport。
  - core reflection 增加 `PropertyHints::Replicated`，仅表示静态复制资格。
  - `duct_replication` 作为独立 pilot target，已落地 reflected schema、announce、full snapshot capture/apply
    和注册进 `SimulationDomain` 的 capture/apply system 壳。
- ✅ Labs / DGUI QA path
  - `dgui_lab`：opt-in DGUI QA lab，当前保留 DGUI Foundation、Theme Gallery、
    Icon/Button/Toolbar/Panel Shell/Viewport Chrome/Dialog and Feedback/DGUI Quality Matrix 和
    Diagnostics 独立窗口；Control 窗口只持有 runtime-only QA 状态，Diagnostics 可只看
    failing/warn matrix。旧 Project Manager / Editor Workspace / Window Chrome 产品 fixture、
    Project Manager showcase 和 widget inspector 已从 lab path 移除。
  - `ui_authoring_tool_reference_shell`：UI Authoring Tool Reference Shell，冻结当前
    DGUI/UI authoring 工具外壳的布局、颜色、面板组织和交互节奏；它不是 DGUI runtime UI、
    Duct Engine 产品 UI、editor-app UI 或正式 Workbench 架构基础，正式 UI Authoring
    Workbench 后续另起入口。
  - `rendering_lab`：E7.6 Rendering Lab foundation，当前是独立 clear/present shell +
    Clear/PBR/Grid screen registry；PBR spheres 和 grid line pipeline 尚未毕业为真实 GPU 管线。

### 计划中 / 尚未实现 / v0 缺口

- ⚪ 物理（Jolt Physics 集成）、音频、Lua 脚本、runtime UI、save system。
- ⚪ Content Browser、Console、Profiler、Graph、Sequencer、Play Mode。
- ⚪ 多场景 tab、mouse picking / box selection、keymap IO。
- 🟡 Project Manager 后续缺口：recent project rows、文本路径 Open、文本目录 Create、owner-window
  async native Browse、recent index atomic IO、损坏 index 保护和显式 reset UI 已接入；完整
  project manager、运行时切换项目、per-project registry 隔离仍未实现。
- ⚪ Networking delta、spawn/despawn、RPC、session/socket、prediction/reconciliation、interest management、authority/security policy。
- ⚪ 异步 / 流式资源加载、热重载、依赖卸载追踪。
- ⚪ Skybox / IBL 后续硬化：当前已接可见 skybox pass、environment bind group set=2、BRDF LUT、
  Poly Haven HDRI demo environment、CPU IBL baker provenance sidecar 和 scene shader IBL v0；
  real-content DamagedHelmet E2E 是 IBL smoke/golden 候选验证路径，preview sample 不承担 IBL
  验证；texture readback 公共合同、基础 clear-to-color golden 和 DamagedHelmet environment
  golden 已落地，仍缺 project-level environment import/cook UI、完整 image-diff/post-process
  golden 和更宽的 cross-backend perf/visual gate。
- ⚪ Frame Graph 图编译器（自动 barrier、资源 aliasing、pass 剔除）。
- ⚪ Bindless 描述符、GPU memory/residency、staging ring。
- ⚪ VFX / 粒子系统、terrain、PCG、weather、AI navigation。

### 项目验证入口

| 指标 | 状态 |
| ------ | ------ |
| 编译 | Windows 本地优先使用 `debug-vcpkg-nmake`；命令见下文 |
| CTest | 默认非 GPU 测试走 `debug-nmake-no-benchmark` 或对应 preset |
| CI | `.github/workflows/ci.yml` 覆盖 hosted Ubuntu CPU/tooling 门禁；渲染相关 PR 额外要求 self-hosted Windows GPU 门禁 |
| 代码格式 | `.clang-format` 规范 |
| Include Boundary | `python tools/check_include_boundaries.py` |

### 如何运行

```bash
# 默认 clear mode
./build/debug/runtime-app/duct_runtime.exe

# 从项目 manifest 启动
./build/debug/runtime-app/duct_runtime.exe --project path/to/game.ductproj
./build/debug/editor-app/duct_editor.exe --project path/to/game.ductproj
./build/debug/editor-app/duct_editor.exe

# 从非 repo-root 工作目录启动 scene/editor 时，显式指定内置资源目录
./build/debug/runtime-app/duct_runtime.exe --engine-resource-root path/to/resources/engine
./build/debug/editor-app/duct_editor.exe --engine-resource-root path/to/resources/engine

# 切换为 triangle mode：编辑 config/engine.toml
#   [rendering]
#   mode = "triangle"

# 切换为 textured_quad mode：
#   mode = "textured_quad"

# 切换为 scene mode：
#   mode = "scene"
# scene mode 会从 --engine-resource-root 或 [resources] engine_resource_dir 挂载 /engine，并加载内置
# sample mesh/material。preview sample 不创建默认 environment；当场景显式提供 EnvironmentComponent
# 时，preview path 仍可解析 /engine 下的 kiara_1_dawn.ductenv 和 brdf_lut.ducttexture。
# IBL 验证路径是 real-content DamagedHelmet E2E；缺失资源会显式失败。
# 默认 clear / triangle / textured_quad 不要求 /engine 资源。
```

### 已知限制

- GPU/window 集成测试（Vulkan clear / triangle / textured quad / cube texture / real model，
  以及 D3D12 clear / resource / command-list / Forward / real model gates）需要本机 GPU + 显示环境。默认 local flow
  仍 `DISABLED`，需通过 CMake 选项 `DUCT_ENABLE_GPU_TESTS=ON` 或 `debug-vcpkg-gpu` preset 启用。
  渲染相关 PR 由 self-hosted Windows GPU runner 跑 strict gate；该 runner 缺 GPU、窗口、driver、
  fetched assets 或出现 GTest skip 都是门禁失败。
- GPU 集成测试通过 public RHI/dispatch 入口验证后端行为；backend-private 单元测试仍可直接链接具体后端 target。
- Vulkan Synchronization2 已迁移到 submit2/barrier2；frame lifecycle / swapchain robustness 已加固；Timeline 信号量未实现。
- 描述符池为固定上限 v0（无增长 / 无 per-frame reset）。
- 资源加载为同步 v0（无异步 / 无热重载 / 无依赖卸载追踪）。
- Project manifest 是最小 v0 seam：Project Manager v0 已支持最近项目、文本路径 Open、文本目录
  Create、owner-window async native Browse、recent index 损坏保护和显式 reset UI；暂无完整
  project manager、运行时切换项目或 per-project registry 隔离。
- Editor workspace / Project Manager 目前在 ImGui font atlas 初始化后检测到 DPI scale 变化会显式返回
  错误；尚未实现运行时 font atlas / UI backend 重建或 restart-required 产品状态。
- Editor 当前仍是单活动 scene document；底层 Open Scene 默认拒绝覆盖 dirty active document，产品路径先进入
  Workbench Save/Discard/Cancel decision surface；Save As 会 rekey document source/binding；no-project/dev-empty
  是 Unsaved dirty scene document，source save state 会进入 SaveAsRequired。
- DGUI 当前仍是 foundation；Project Manager 已作为首个产品流程接入，Content Browser、Console、Settings
  尚未接入。Cinematic blur 目前只有 request/budget gate，没有真实 offscreen blur pass。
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
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```

`debug-vcpkg` 仍保留为本地 vcpkg Debug 构建的 legacy NMake alias；新的 Windows 本地验证默认使用 `debug-vcpkg-nmake`。

可选快速路径：`debug-msvc-vcpkg-ninja` 使用 MSVC `cl` + Ninja + 同一个本地 vcpkg install tree。它用于本机提速验证；如果 Ninja 仍受本地 AV/进程锁影响，回退到 `debug-vcpkg-nmake`。

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

构建/测试诊断工具集中放在 [tools/build_test](tools/build_test)。常用入口：

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-vcpkg-nmake -PlanOnly
python tools\build_test\audit_build_graph.py --root .
python tools\build_test\report_test_topology.py --root . --min-bundle-targets 4
python -m pytest tools\tests tools\build_test\tests -q
```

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
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure
```

渲染相关 PR 的 strict GPU gate 使用 fetched real-content assets：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu-assets
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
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
Editor / UI icon 资产交付标准见 [docs/engineering/ui-icon-asset-standards.md](docs/engineering/ui-icon-asset-standards.md)；source SVG 放在 `resources/source/ui/icons/<class>/`，运行 `python tools\ui_icon_atlas\build_editor_icon_atlas.py --check` 校验 runtime atlas/generated headers/provenance 是否同步。toolbar glyph、Asset Browser 图标和 brand/app 图标不要混用。

## 仓库结构

```text
engine/        引擎静态库源码
runtime-app/   运行时入口
editor-app/    编辑器入口
labs/          opt-in 实验沙盒（ui/dgui_lab / ui/authoring_tool_reference_shell / rendering_lab / native_chrome_lab）
tests/         单元测试
cmake/         公共 CMake 模块
config/        默认配置
docs/          架构与实施文档
```

## 下一步

当前下一阶段有三条并行主线：

1. Editor UI 产品化：`dgui_lab` 只保留 DGUI QA 职责；`ui_authoring_tool_reference_shell`
   只作为 UI authoring 工具外壳视觉参考。正式 UI Authoring Workbench 后续应另起入口，
   独立建立 versioned UI asset、validation、preview 和 handoff contract。Project Manager
   已作为首个 DGUI 产品入口接回，后续继续硬化完整 project manager、Content Browser /
   Console / Profiler 产品路径。
2. 渲染演进：沿 DamagedHelmet real-content E2E 硬化已接通的 skybox/IBL v0，补 project-level
   environment import/cook UI、更完整的 image-diff/post-process golden 和资源/descriptor scaling；
   GPU texture readback/golden 基础已经落地；analytic editor grid 已毕业到产品 overlay pass；
   `rendering_lab` 继续承载 clear/PBR/grid 实验，后续重点是 post-chain、lighting/shadow/GI、
   GPU-driven/meshlet、tooling/golden/perf。
3. 承重 seam 硬化：physics/gameplay systems 接入 `SimulationDomain`、多场景保存模型、
   Replication 的 delta/spawn/session 扩展、Frame Graph 编译器、异步资源和 GPU memory/descriptor scaling。

活跃计划见 [docs/plans/](docs/plans/)。
