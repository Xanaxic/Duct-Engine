# Editor Startup 与 Multi-Window 统一人工验收手册

Status: automated verification passed; prepared for post-push manual acceptance; user sign-off pending

本手册只负责两组需要人眼和真实桌面交互才能裁决的 gate：

- S1-D / S1-E：正式 Editor Splash、首次可见帧、焦点、DPI 与 Project Manager/CLI 启动链；
- M1-C / M1-D / M1-E：真实辅助窗口、detach/redock、关闭/最小化/DPI/IME、双 backend
  一致性和 owner-local 故障恢复。

自动 unit/integration/checker/soak 由实现者在提交前统一执行。人工验收不替代自动验证，也不要求修改
仓库源码。当前 Editor 产品明确保持 `MultiViewportPolicy::Disabled`；M1 的可见验收入口只能是
engine-only `multi_window_lab`，不得把 lab 通过写成“Editor 已启用多窗口”。

当前 `download1.jpg` 衍生背景是本批获准使用的临时图。人工 gate 检查布局、清晰度、动态文案和窗口
交接，不把它冒充最终 clean master；以后替换用户提供的 3200 x 1800 图时，资产文件名和代码布局不变。

## 0. 提交前自动验证记录（2026-07-22）

| 门 | 结果 |
|---|---|
| Windows configure/build | `debug-msvc-vcpkg-ninja` + `DUCT_BUILD_LABS=ON` 通过 |
| Windows non-benchmark CTest | `debug-msvc-ninja-no-benchmark`: 2918/2918 Passed；1 个 D3D12 case 按前置 Skipped；0 Failed |
| Vulkan scripted soak | 100/100；`resources=5, auxWindows=0, auxTargets=0, retirementTickets=0` |
| D3D12 scripted soak | 100/100；`resources=5, auxWindows=0, auxTargets=0, retirementTickets=0` |
| Static/repo gates | include boundary、build graph、error policy、UI architecture、8-file startup asset checker 全绿 |
| Python | tools/build-test 175/175；ArchMap 9/9 |
| Linux portability | GCC 2699/2699 + integration 26/26；Clang 2699/2699 + integration 26/26 |
| Authored UI language | product/lab C++ Han-character scan = 0；Splash/lab 内置文案只有英文 |

上表只记录可自动判定的事实。下方所有可见、焦点、跨显示器、IME 和故障 UX 复选框仍保持空白，
只由人工验收者填写。

## 1. 验收前记录

从仓库根目录执行并把输出填到本文末尾的记录表：

```powershell
git branch --show-current
git rev-parse HEAD
git status --short
Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion
Get-CimInstance Win32_OperatingSystem | Select-Object Caption, Version, BuildNumber
```

若本机没有当前构建，执行：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

验收入口必须存在：

```text
build\debug-msvc-ninja\editor-app\duct_editor.exe
build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe
```

## 2. S1 正式 Editor Splash

### 2.1 准备英文测试项目

1. 运行 `build\debug-msvc-ninja\editor-app\duct_editor.exe`，确认无参数进入正式 Project Manager。
2. 在 Project Manager 创建一个测试项目，项目名固定为 `ForgeWorkspace`，位置放在 `build\manual-gates\`
   下。不要使用带中文的旧测试项目，以免把用户项目名误看成产品本地化文案。
3. 记下生成的 `ForgeWorkspace.ductproj` 绝对路径。该目录是本地测试数据，不提交。
4. Vulkan 验收完成后复制一份项目，在复制件 `engine.toml` 中只把 `[rendering] backend` 改为
   `"d3d12"`，用于同一产品入口的 D3D12 验收。

### 2.2 启动命令

Project Manager 路径：从正式 Project Manager 点开 `ForgeWorkspace`。

CLI 路径：

```powershell
.\build\debug-msvc-ninja\editor-app\duct_editor.exe --project "<ForgeWorkspace.ductproj 的绝对路径>"
```

Vulkan 与 D3D12 各执行一次 Project Manager 路径和一次 CLI 路径，共四次。

### 2.3 二元 gate

| ID | 动作 | 通过条件 | 结果 |
|---|---|---|---|
| S1-01 | 观察 Splash 全部程序自带文字 | 只出现英文产品文案，例如 `DUCT ENGINE`、`OPENING PROJECT`、`ForgeWorkspace`、英文阶段状态和 `DUCT EDITOR` 版本；没有程序擅自加入的中文 | ☐ Pass ☐ Fail |
| S1-02 | 观察 Splash 版式 | 16:9 小型居中窗口；背景无拉伸/crop/损坏；动态文字与进度条不烘焙在背景中、不越界 | ☐ Pass ☐ Fail |
| S1-03 | 观察启动过程 | 阶段文字和进度真实向前推进，不倒退、不假循环；窗口可移动、遮挡后可重绘，不出现 `Not Responding` | ☐ Pass ☐ Fail |
| S1-04 | 盯住 Workspace 首次出现 | Splash 关闭前没有黑窗、白窗、空 backbuffer 或 Workspace 疯狂闪烁；首次可见 Workspace 已是完整有效帧 | ☐ Pass ☐ Fail |
| S1-05 | 等待交接完成 | Splash 自动关闭且不残留；Workspace 位于前台并能立即接收鼠标/键盘；没有额外任务栏幽灵窗口 | ☐ Pass ☐ Fail |
| S1-06 | 分别走 PM 与 CLI | 两条真实入口行为一致；项目身份和标题正确；失败不被静默吞掉 | ☐ Pass ☐ Fail |
| S1-07 | 分别用 Vulkan 与 D3D12 | 两个正式 backend 都完成 Splash → hidden prepared frame → visible Workspace；不是仅 lab 可用 | ☐ Pass ☐ Fail |
| S1-08 | 启动后立即拖动 Splash | 窗口拖动连续、可重绘；拖动不取消项目启动，也不破坏最终焦点 | ☐ Pass ☐ Fail |
| S1-09 | 在 100% 与 200% DPI 显示器分别启动 | 文字清晰、布局不漂移；200% 下仍保持 16:9 且任一维不超过目标显示器 usable work area 的 70% | ☐ Pass ☐ Fail |
| S1-10 | 快速启动路径 | 若项目在 120 ms reveal delay 内 Ready，则不为展示 Splash 人为拖慢启动；Workspace 仍无黑/白帧并取得焦点 | ☐ Pass ☐ Fail |
| S1-11 | Splash 可见时点右上关闭 | 只关闭 presentation；项目启动事务继续并最终进入 Workspace，不把“关图”误当“取消开项目” | ☐ Pass ☐ Fail |
| S1-12 | 检查当前产品窗口 | Ready 前后都没有 ImGui aux viewport；Splash 不出现在 M1 lab diagnostics 的 SDL Window/RHI target 记录里 | ☐ Pass ☐ Fail |

若有 3840 x 2160、100% DPI 环境，再验证 Splash client 为 800 x 450 physical。没有该环境时记录
`Not run: display unavailable`，不得填 Pass。

## 3. M1 自动脚本复跑入口

下面四条是 deterministic lifecycle/soak 入口。提交前实现者会统一运行；人工验收者只有在复核自动证据
或定位问题时才需要重跑。每个进程必须自行退出且日志含 `Scripted certification passed`：

```powershell
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode scripted --cycles 1 --quit-on-complete
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend d3d12 --mode scripted --cycles 1 --quit-on-complete
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode scripted --cycles 100 --quit-on-complete
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend d3d12 --mode scripted --cycles 100 --quit-on-complete
```

通过时 diagnostics 最终必须连续 8 帧回到初始化基线：1 个 ImGui main viewport、0 个 aux Window、
0 个 aux target、0 个 retirement ticket、0 个 queued fault、无 sticky fatal，RHI live resource 和支持时的
descriptor live count 与初始值一致。

## 4. M1 双 backend 人工矩阵

分别启动：

```powershell
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode manual
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend d3d12 --mode manual
```

每个 backend 都完整执行下表，不能拿 Vulkan 结果代替 D3D12：

| ID | 动作 | 通过条件 | Vulkan | D3D12 |
|---|---|---|---|---|
| M1-01 | 把 `Synthetic Inspector` 拖出主 dockspace | 产生真实 OS aux window；首次可见即有 panel 内容，无黑/白空窗或连续闪屏 | ☐ P ☐ F | ☐ P ☐ F |
| M1-02 | 把 aux 拖回 docking preview | panel 正常 redock，aux OS window 消失；diagnostics 最终无 target/ticket/Window 残留 | ☐ P ☐ F | ☐ P ☐ F |
| M1-03 | 再拖出并点 aux 标题栏关闭 | 只关闭 aux；main 继续运行，`ShouldQuit` 不被置位 | ☐ P ☐ F | ☐ P ☐ F |
| M1-04 | 三个 synthetic tools 全部拖出 | 主窗口 + 3 个 aux，共 4 个 native windows；仍只有一个 device 和一个 submission timeline | ☐ P ☐ F | ☐ P ☐ F |
| M1-05 | 分别拉伸三个 aux | 只有目标 aux extent/generation 改变；main 和其他 aux 不被错误 resize | ☐ P ☐ F | ☐ P ☐ F |
| M1-06 | 保持 aux 可见并最小化 main | aux 继续响应和刷新；primary minimized 不冻结 supplemental presentation | ☐ P ☐ F | ☐ P ☐ F |
| M1-07 | 最小化全部窗口，再恢复任一窗口 | 无明显 busy-spin/失控占用；恢复后继续渲染和交互 | ☐ P ☐ F | ☐ P ☐ F |
| M1-08 | aux 在 100% 与 200% DPI 显示器之间来回拖动 | 窗口、鼠标命中、裁剪和 framebuffer extent 对齐，无跳位或错误缩放 | ☐ P ☐ F | ☐ P ☐ F |
| M1-09 | main/aux 文本框交替做 IME 输入 | candidate window 跟随当前 viewport；旧窗口停止 text input；输入内容只是用户测试数据，不是产品中文文案 | ☐ P ☐ F | ☐ P ☐ F |
| M1-10 | 观察 1/2/4 window 的 diagnostics | submission 仍为每帧一次；增加窗口不出现近似 N 倍 refresh stall；计数/budget 不单调泄漏 | ☐ P ☐ F | ☐ P ☐ F |
| M1-11 | 关闭 main | 进入 primary close/退出流程；不是由某个 aux callback 越权直接销毁 Application | ☐ P ☐ F | ☐ P ☐ F |

## 5. M1 一次性故障注入

在每个 backend 的 manual lab 中使用 Diagnostics 面板按钮依次测试，不必反复重启。一次只 arm 一个：

| ID | Arm 与触发动作 | 通过条件 | Vulkan | D3D12 |
|---|---|---|---|---|
| M1-F1 | `Inject create target`，再拖出 tool | aux 保持隐藏并关闭；显示 typed create fault；main 继续 | ☐ P ☐ F | ☐ P ☐ F |
| M1-F2 | 先拖出 tool，点 `Inject resize`，再拉伸 aux | 只关闭故障 aux；显示 typed resize fault；main 继续 | ☐ P ☐ F | ☐ P ☐ F |
| M1-F3 | `Inject present`，再拖出 tool | 首次 Present 被替换为 typed fault；aux 不先闪出空帧；main 继续 | ☐ P ☐ F | ☐ P ☐ F |
| M1-F4 | 拖出 tool，点 `Inject release`，再 redock/关闭 | 实际 cleanup 仍执行；显示 typed retirement fault；Window 不提前析构 | ☐ P ☐ F | ☐ P ☐ F |

任一故障若造成 main 静默退出、Error 消失、Window/target/ticket 永久增长或空白 aux 先显示，直接判
Fail。真实 release cleanup 同时失败时必须显示 sticky fatal 并保留 Window lease；不能伪装成 recoverable。

## 6. 验收记录

| 项目 | 记录 |
|---|---|
| Branch | |
| Commit | |
| Windows build | |
| GPU / driver | |
| Monitor 1 resolution / scale | |
| Monitor 2 resolution / scale | |
| Vulkan S1 | ☐ Pass ☐ Fail ☐ Not run |
| D3D12 S1 | ☐ Pass ☐ Fail ☐ Not run |
| Vulkan M1 | ☐ Pass ☐ Fail ☐ Not run |
| D3D12 M1 | ☐ Pass ☐ Fail ☐ Not run |
| Failure injection | ☐ Pass ☐ Fail ☐ Not run |
| Splash authored text English-only | ☐ Pass ☐ Fail |
| Black/white frame or repeated flashing observed | ☐ No ☐ Yes |
| Notes / first failing gate ID | |

最终裁决只有两种：

- `Accepted`：所有本机具备条件的 S1/M1 gate 均 Pass；缺少 4K/双显示器等环境的项逐条写明
  `Not run`，不伪造证据；
- `Rejected`：记录第一个失败 gate ID、backend、操作、日志末尾和可复现频率，停止把后续现象混成
  一个问题。

## 7. 本机实时复验记录（2026-07-22）

本节记录远程 `codex/worktree` 在当前验收机上的实时结果。第 0 节是提交前历史记录；若两者冲突，
本节的当前实测优先，不能继续引用历史 `100/100` 作为本机通过证据。

| 项目 | 当前实测 |
|---|---|
| Branch / commit | `codex/worktree` / `f7779971` |
| Windows build | `debug-msvc-vcpkg-ninja` + `DUCT_BUILD_LABS=ON` + GPU tests：1150/1150 build targets passed |
| Windows CPU/default tests | 2850/2850 executed tests passed；68 个 GPU/window tests 因默认配置 disabled |
| Linux portability | WSL Ubuntu 24.04；GCC 2699/2699 + integration 26/26；Clang 2699/2699 + integration 26/26 |
| Display coverage | 1920 x 1080、100% DPI、单显示器；200% DPI、跨显示器和 4K 项均 `Not run: display unavailable` |
| S1 Project Manager baseline | **Pass (partial)**；无参数启动正式 Project Manager，人工确认显示与基本响应正常 |
| Vulkan scripted soak | 100/100 passed；最终 `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0` |
| Vulkan manual M1 | **Fail at M1-01**；首次拖出 `Synthetic Inspector` 后进程进入 fatal shutdown 并调用 `abort()` |
| D3D12 scripted soak | **Pass after fix**；Agility + validation + GPU-based validation 开启，100/100 passed；最终 `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0` |
| 当前裁决 | **Rejected**；D3D12 稳定性已复验通过，但 Vulkan M1-01 崩溃仍未修复，D3D12 UI 方向修复仍待人工可见签收 |

### S1 实时人工进度

- 无参数启动 `duct_editor.exe`：Pass；人工确认 Project Manager 显示和基本响应正常。
- 创建 `ForgeWorkspace` 后经 Project Manager 打开：Splash 短暂显示，Workspace/Workbench 窗口
  随后出现，但启动 gate 因 `Window is already visible` 失败并返回 Project Manager：S1-04、S1-05 Fail。
- 使用同一 `.ductproj` 经 CLI 打开：复现同一错误，进程返回 Project Manager：S1-06 Fail。
- 该结果仍未覆盖 D3D12 正式项目入口、200% DPI、跨显示器或 4K；这些项不能填写 Pass。

### LIVE-D3D12-UI-01 — ImGui 垂直翻转

- 复现：`multi_window_lab.exe --backend d3d12 --mode scripted --cycles 100 --quit-on-complete`。
- 现象：D3D12 窗口内整套 ImGui UI 上下颠倒；Vulkan 同一入口方向正常。
- 频率：当前人工观察为 1/1；仍需修复后复跑确认。
- 影响：D3D12 可见 UI gate 直接 Fail；不是可接受的平台差异。
- 代码定位：ImGui renderer 对所有 backend 使用 `scaleY = +2 / height`、
  `translateY = -1 - displayPosY * scaleY`，而 D3D12 viewport 使用正高度，缺少 D3D12 Y 轴适配。
- 建议修复边界：由 ImGui renderer 按 backend 生成投影常量，或由 RHI 明确定义并统一 NDC Y 契约；
  不应在 lab 脚本或窗口坐标层做补丁式翻转。

### LIVE-D3D12-SOAK-02 — device removed

- 复现：上述 D3D12 100-cycle 命令独立运行两次。
- 现象：`ID3D12Resource::Map(WriteBuffer)` 返回 `HRESULT=0x887A0005`；
  `GetDeviceRemovedReason` 返回 `HRESULT=0x887A002B`，随后 command-list recovery 的
  `CreateCommandList` 同样返回 `0x887A0005`。
- 频率：2/2；大约发生于 cycle 6--10。
- 处置：停止继续重复 GPU soak，避免把同一稳定失败产生的日志数量误当作新证据。
- 边界：此问题与 UI 垂直翻转分开记录；目前没有证据证明两者具有同一根因。

### LIVE-VULKAN-M1-03 — 首次 detach 后 abort

- Gate：`M1-01`。
- 复现：启动 `multi_window_lab.exe --backend vulkan --mode manual`，将
  `Synthetic Inspector` 首次拖出主 dockspace。
- 现象：aux swapchain 创建为 `314x900`，首帧 Presented 后窗口显示；约 240 ms 后弹出
  Microsoft Visual C++ Runtime Library `Debug Error!`，内容为 `abort() has been called`。
- 频率：当前人工复验 1/1；由于首个 gate 已导致进程退出，本轮 M1-02 及后续项未执行。
- 首个运行错误：`Vulkan GPU submission became untrackable during presentation`
  (`vk_device.cpp:317`)。
- 二次退出错误：失败清理进入 `MultiWindowLabRenderPath::Shutdown` 时，
  `DrainInFlightFrames()` 返回 `RenderFrameLifecycle drain requires Idle state`，随后代码调用
  `std::terminate()`；Runtime Library 对话框是该 fatal shutdown 的最终表现，不是首个 GPU/WSI 错误。
- 日志：`build/manual-gates/vulkan-manual.stdout.log`、
  `build/manual-gates/vulkan-manual.stderr.log`。
- 边界：该结果推翻“Vulkan scripted 100-cycle 通过即可代表人工 detach 可用”的推断；scripted
  路径和真实鼠标 detach 没有覆盖同一时序。

### LIVE-S1-HANDOFF-04 — Workspace 提前可见导致正式启动失败

- Gates：`S1-04`、`S1-05`、`S1-06`。
- 项目：`build/manual-gates/ForgeWorkspace/ForgeWorkspace.ductproj`；默认正式 rendering 路径。
- Project Manager 复现：创建项目后 Splash 短暂显示，Workspace/Workbench 窗口出现，随后弹出
  `Project Couldn't Open`；错误为
  `Startup gate: workspace.complete_startup_handoff [Platform/InvalidState] Window is already visible`。
- CLI 复现：以 `--project` 打开同一项目，得到相同的 `Window is already visible`；因此失败属于
  PM 与 CLI 共用的 Workspace handoff，而不是 Project Manager 创建后的单一路由。
- 频率：Project Manager 1/1；CLI 1/1。
- 状态机违例：`game_loop` 在 deferred reveal 阶段调用 `Window::Show(NoActivate)`，但平台窗口已经
  可见；隐藏 prepared frame 到首次 Presented 再统一 reveal 的契约没有闭合。
- 伴随清理错误：返回 Project Manager 时两次记录
  `Another Win32 subclass replaced the Duct window procedure`。它发生在失败清理期间，目前作为伴随
  ownership 错误保留，不能替代上述首个 handoff 错误。
- CLI 日志：`build/manual-gates/s1-cli-20260722-135840.stdout.log`、
  `build/manual-gates/s1-cli-20260722-135840.stderr.log`。

### LIVE-S1-HANDOFF-04 — 修复后自动与受控运行证据（2026-07-22）

- 规范化修复：窗口 custom chrome 不再独占替换 `GWLP_WNDPROC`，改用 Win32 标准
  `SetWindowSubclass`/`DefSubclassProc` 链；Deferred handoff 增加显式
  `NativeRevealObserved` 状态。若首个合格 Present 时平台已报告窗口可见，Application 不重试
  `Window::Show`，但仍要求下一次 event pump 和稳定的 visible Present 才能 `Ready`。
- 自动回归：custom-chrome 链式子类、5 个 startup-handoff unit、Vulkan 正常 deferred、原生提前 reveal、
  reveal 后 extent drift 共 9 项通过。提前 reveal GPU test 在首帧提交前直接调用 SDL native show，
  验证 Application 不会把严格 `Show` 错误吞成成功。
- 真实 CLI 受控运行：`duct_editor.exe --project ForgeWorkspace.ductproj` 运行 8 秒后仅由测试脚本终止；
  进程保持运行，日志没有 `Project launch returned`、`Window is already visible` 或
  `Another Win32 subclass`。日志：`build/manual-gates/s1-native-reveal-20260722-145339.stdout.log`、
  `build/manual-gates/s1-native-reveal-20260722-145339.stderr.log`。
- 人工边界：这不是 Project Manager 点击路径的人工签收；S1-04、S1-05、S1-06 仍需验收者以 PM 与 CLI
  各实际启动一次后填写结果。D3D12 正式入口也仍未在本节判定通过。

### LIVE-D3D12-UI-01 — 修复后代码与自动证据（2026-07-22）

- 根因：Duct 产品 shader ABI 把逻辑 NDC Y 约定为向下，但正高度 D3D12 viewport 的 native NDC Y
  方向相反；所有 HLSL vertex stage 直接写逻辑 clip position，导致整套输出垂直翻转。这不是 ImGui
  projection 常量独有问题。
- 规范化修复：新增唯一 D3D12 clip-space adapter，scene、skybox、tonemap、analytic grid 与 ImGui
  vertex stage 在写 `SV_Position` 前恰好一次把 logical clip 转换为 D3D12 native clip；Vulkan shader
  ABI 不变。全部 DXIL artifact 已从对应 HLSL 重编译，并由 shader package provenance 继续约束。
- 自动证据：D3D12 Forward shader contract 覆盖 adapter 的唯一调用和禁止 pass-local Y 翻转；相关
  shader/package 测试通过。
- 人工边界：仍需验收者在 D3D12 可见窗口确认文字、标题栏、dock 内容与拖出 follower 均为正向后，
  才能把本项从“代码修复”填写为人工 Pass。

### LIVE-D3D12-SOAK-02 — 根因与修复后证据（2026-07-22）

- 根因证据：默认 RTX 2060 + validation 的最小 repeated-follower gate 会卡在 frame-slot fence；同一
  executable 强制 Intel UHD 630 可通过。调试器同时报告
  `D3D12_ERROR_INVALID_REDIST`：宿主 `D3D12Core.dll` 与 `D3D12SDKLayers.dll` 版本不匹配。
  原 `Map(WriteBuffer)` device-removed 错误只是设备已丢失后的后续症状。
- 规范化修复：Windows D3D12 final executable 导出由 vcpkg Agility header 驱动的
  `D3D12SDKVersion` 与 `D3D12SDKPath=.\\D3D12\\`；构建系统把同一 `directx12-agility` 包的 Core
  与 SDK Layers 部署到该目录。本次两者均为 `1.619.3.0.20260519.1`，不再依赖宿主 Graphics Tools
  的系统 DLL 版本组合。
- diagnostics contract：DRED、debug layer 与 GPU-based validation 在任何 device probe 前由
  config-aware process policy 一次性建立；重复同 policy 幂等，device probe 后切换 policy fail closed。
- hang 防线：fence completion 先识别 `UINT64_MAX` device-removal sentinel；等待以有界间隔复查
  `GetDeviceRemovedReason()`，device loss 返回 typed error，不再把 sentinel 当作已完成或只做无限等待。
- 自动 GPU gate：默认 RTX 2060、validation + GPU-based validation 开启，1-target、4-target 与
  20-cycle repeated visible follower 共 3/3 passed；fence classification 8/8 passed。
- 实际 lab：同配置 D3D12 scripted 100-cycle passed，正常 shutdown，最终
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`，未发生 device removal。日志：
  `build/watchdog-logs/20260722-172246-multi_window_lab.out.log`。

## 8. 下班前提交交接（2026-07-22）

### 已完成的自动证据

- `debug-msvc-vcpkg-ninja` 全量增量构建：392 个 build steps 完成，0 failed。
- startup/platform/D3D12 diagnostics/shader/Vulkan+D3D12 GPU 定向回归：158/158 passed。
- D3D12 fence + hidden multi-target 定向回归：11/11 passed。
- D3D12 `multi_window_lab` validation + GPU-based validation：100/100 cycles passed，资源归零。
- ArchMap：`check`、`generate`、`check --generated` clean；ArchMap pytest 9/9 passed。

### 明确未完成的测试

- `debug-msvc-ninja-no-benchmark` 全量 CTest 按验收者要求提前停止：398/2930 已完成且均 passed；
  test 399 正在执行时终止，剩余 2532 项没有形成结果，不能声明全量通过。日志：
  `build/watchdog-logs/20260722-175418-with_msvc_env.out.log`。
- 本次提交前不再启动其它编译、CTest、Linux/WSL 或 benchmark。

### 明确未完成人工签收的任务

- S1：只确认 Project Manager baseline 正常；修复后的 PM/CLI 项目启动、Vulkan/D3D12 正式入口及
  S1-01--S1-12 整体矩阵尚未形成完整人工签收。
- D3D12 UI：shader 方向修复已有自动 contract，但正向显示、拖出 follower、redock/close 仍未人工复验。
- Vulkan M1：M1-01 仍是已知 `abort()` 失败；因此 M1-02--M1-11 未继续人工审核。
- D3D12 M1：修复后的 M1-01--M1-11 未完成人工矩阵。
- 故障注入：Vulkan/D3D12 的 M1-F1--M1-F4 均未人工审核。
- 显示环境：200% DPI、跨显示器及 4K 项因当前硬件环境不可用而 Not run。

当前提交不是整套人工验收 Accepted；下次继续时优先复现并解决 Vulkan M1-01，然后依次完成上述
人工矩阵，不得把 scripted soak 或自动测试替代为人工 Pass。
