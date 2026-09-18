# Editor Startup 与 Multi-Window 统一人工验收手册

Status: evidence is tiered below; foundation/lab acceptance and Editor product acceptance are
reported separately

本手册只负责两组需要人眼和真实桌面交互才能裁决的 gate：

- S1-D / S1-E：正式 Editor Splash、首次可见帧、焦点、DPI 与 Project Manager/CLI 启动链；
- M1-C / M1-D / M1-E：真实辅助窗口、detach/redock、关闭/最小化/DPI/IME、双 backend
  一致性和 owner-local 故障恢复。

自动 unit/integration/checker/soak 由实现者在提交前统一执行。人工验收不替代自动验证，也不要求修改
仓库源码。正式 Editor 当前通过 `ProductUiHost` 强制使用 `MultiViewportPolicy::Required`，并已接通
managed Floating Tool Window、Pane detach/redock、custom Chrome、placement 与 supplemental
presentation 生命周期。Project Manager 仍保持 `Disabled`；engine-only `multi_window_lab` 继续作为底层
双 backend gate，但不能替代正式 Editor 的产品人工验收。

当前 `download1.jpg` 衍生背景是本批获准使用的临时图。人工 gate 检查布局、清晰度、动态文案和窗口
交接，不把它冒充最终 clean master；以后替换用户提供的 3200 x 1800 图时，资产文件名和代码布局不变。

## 0. 证据层级与当前审查基线

本手册中的结果必须保留证据层级，禁止把低层通过外推为高层产品能力：

| 层级 | 证据入口 | 可以证明 | 不能证明 |
|---|---|---|---|
| H0 历史 probe | `docs/reference/*-probe-baseline.md` | 旧锚点的可行性与 admission baseline | 当前 head、正式产品路径或当前机器验收 |
| H1 自动 contract | unit/integration/GPU/checker/soak | Platform、RHI、Application、backend contract 与回归 | 人眼视觉、真实鼠标 detach/redock 或正式 Editor 已启用多窗口 |
| H2 engine-only lab | `multi_window_lab` scripted/manual | foundation 的真实 native auxiliary Window、双 backend detach/redock、故障隔离与生命周期 | Editor panel/layout 产品接线、Editor aux-only frame graph 或产品 UX |
| H3 Editor product | Project Manager/CLI 启动的 `duct_editor.exe` | S1 Splash → Workspace，以及正式 Editor Floating Tool Window 产品接线 | 完整双 backend、多显示器、mixed-DPI 与全平台认证 |

§0.1--§12 保留的是 `codex/worktree@0670cab2` 时代的 foundation/lab 历史证据，不代表当前产品 head。
当前正式 Editor 产品基线为 `codex/editor-ui-preview@9a0d3b00`：代码已强制 Required 并接通 Workspace
Floating Tool Window；默认 Windows 非 benchmark CTest 退出 0，Dock 定向测试 94/94 通过，并完成一次
当前机器的真实交互验收。历史结果仍保留原日期、原 commit 或 working-tree 边界；未在当前 head 重跑的
硬件组合不得改写为“当前 head 新鲜通过”。

当前可声明 H3 v0 产品接线与单机交互通过；尚不能声明 Windows Vulkan/D3D12 全组合、多显示器、
100/125/150/200% mixed-DPI、X11/Wayland 或 installed distribution 已完成认证。

### 0.1 历史提交前自动验证记录（2026-07-22）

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
| S1-11 | Splash 获得焦点后按 Alt+F4 | 整个 Editor 启动被取消并正常退出；不打开 Workspace、不回到 Project Manager、不崩溃或残留 Splash/后台进程 | ☐ Pass ☐ Fail |
| S1-12 | 检查当前产品窗口 | Ready 前后都没有 ImGui aux viewport；Splash 不出现在 M1 lab diagnostics 的 SDL Window/RHI target 记录里 | ☐ Pass ☐ Fail |

Splash 是无边框、自动关闭的启动 presentation，不提供关闭按钮。它默认以不抢焦点方式显示；人工执行
S1-11 时，先单击 Splash 让它取得焦点，再按 Alt+F4。系统关闭请求只发出 startup cancellation，底层不会
当场销毁 HWND；必须等 Application 资源回收后再由 `Aborted` 终态关闭 Splash。不要用任务管理器强杀来
代替此项，也不要为了测试增加右上角关闭按钮。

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
| M1-01 | 把 `Synthetic Inspector` 拖出主 dockspace | 产生真实 OS aux window；首次可见即有 panel 内容，无黑/白空窗或连续闪屏 | ☒ P ☐ F | ☒ P ☐ F |
| M1-02 | 把 aux 拖回 docking preview | panel 正常 redock，aux OS window 消失；diagnostics 最终无 target/ticket/Window 残留 | ☒ P ☐ F | ☒ P ☐ F |
| M1-03 | 再拖出并点 aux 标题栏关闭 | 只关闭 aux；main 继续运行，`ShouldQuit` 不被置位 | ☒ P ☐ F | ☒ P ☐ F |
| M1-04 | 三个 synthetic tools 全部拖出 | 主窗口 + 3 个 aux，共 4 个 native windows；仍只有一个 device 和一个 submission timeline | ☒ P ☐ F | ☒ P ☐ F |
| M1-05 | 分别拉伸三个 aux | 只有目标 aux extent/generation 改变；main 和其他 aux 不被错误 resize | ☒ P ☐ F | ☒ P ☐ F |
| M1-06 | 保持 aux 可见并最小化 main | aux 继续响应和刷新；primary minimized 不冻结 supplemental presentation | ☒ P ☐ F | ☒ P ☐ F |
| M1-07 | 最小化全部窗口，再恢复任一窗口 | 无明显 busy-spin/失控占用；恢复后继续渲染和交互 | ☒ P ☐ F | ☒ P ☐ F |
| M1-08 | aux 在 100% 与 200% DPI 显示器之间来回拖动 | 窗口、鼠标命中、裁剪和 framebuffer extent 对齐，无跳位或错误缩放 | ☐ P ☐ F | ☐ P ☐ F |
| M1-09 | 在 `Synthetic Inspector/Input` 依次以 docked → detached aux → redocked 状态输入固定短语 `中文输入测试`，并在 detached 状态点击 `Apply input as native title` | 三种状态均显示原文而不是问号；candidate window 跟随当前 caret/native viewport；离焦窗口停止 text input；native title 保持同一 UTF-8 短语；该子集探针不冒充产品中文字体/文案 | ☒ P ☐ F | ☒ P ☐ F |
| M1-10 | 观察 1/2/4 window 的 diagnostics | submission 仍为每帧一次；增加窗口不出现近似 N 倍 refresh stall；计数/budget 不单调泄漏 | ☒ P ☐ F | ☒ P ☐ F |
| M1-11 | 关闭 main | 进入 primary close/退出流程；不是由某个 aux callback 越权直接销毁 Application | ☒ P ☐ F | ☒ P ☐ F |

## 5. M1 一次性故障注入

在每个 backend 的 manual lab 中使用 Diagnostics 面板按钮依次测试，不必反复重启。一次只 arm 一个：

| ID | Arm 与触发动作 | 通过条件 | Vulkan | D3D12 |
|---|---|---|---|---|
| M1-F1 | `Inject create target`，再拖出 tool | aux 保持隐藏并关闭；显示 typed create fault；main 继续 | ☐ P ☐ F | ☒ P ☐ F |
| M1-F2 | 先拖出 tool，点 `Inject resize`，再拉伸 aux | 只关闭故障 aux；显示 typed resize fault；main 继续 | ☐ P ☐ F | ☒ P ☐ F |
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

## 7. 历史本机实时复验记录（2026-07-22）

> **历史记录：** §7–§12 是 2026-07-22/23 锚定 `codex/worktree@54d7084a` 与
> `codex/editor-ui-preview@9a0d3b00` 的 LIVE-* 验收日志，只用于追溯当时问题与人工操作。
> 当前 head 的证据边界以 §0 与 §13 为准；不得把这里的 `100/100`、Pass 或 Accepted 直接改写成
> 当前 head 的新鲜证据。

本节保留当时远程 `codex/worktree` 在验收机上的实时结果，锚定
`54d7084a + M1 manual working-tree fixes`，不是当前 head 汇总。它只用于追溯当时问题与人工操作；
不得把其中的 `100/100`、Pass 或 Accepted 直接改写为 `0670cab2` 的新鲜证据。

| 项目 | 当前实测 |
|---|---|
| Branch / commit | `codex/worktree` / `54d7084a` + M1 manual working-tree fixes |
| Windows build | `debug-msvc-vcpkg-ninja` 最新完整增量构建 42/42 steps passed；`multi_window_lab` 已重链 |
| Windows CPU/default tests | 2948 scheduled，0 failed；2947 passed + 1 条 D3D12 条件性 case declared Skipped |
| Linux portability | WSL Ubuntu 24.04；GCC 2699/2699 + integration 26/26；Clang 2699/2699 + integration 26/26 |
| Display coverage | 1920 x 1080、100% DPI、单显示器；200% DPI、跨显示器和 4K 项均 `Not run: display unavailable` |
| S1 Project Manager baseline | **Pass (partial)**；无参数启动正式 Project Manager，人工确认显示与基本响应正常 |
| Vulkan scripted soak | **Pass after M1-07 fix**；100/100 passed；最终 `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0` |
| Vulkan manual M1 | M1-01--M1-07、M1-09--M1-11 人工通过；M1-08 因显示环境不可用保持 Not run；1/2/3/4 viewport 与 0/1/2/3 aux 状态对应，全部 redock 后资源和辅助状态回到稳定值；关闭 main 后进程正常退出；aux 拖动帧率体感偏低仍是非阻塞观察 |
| D3D12 scripted soak | **Pass after M1-07 fix**；Agility + validation + GPU-based validation 开启，100/100 passed；最终 `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0` |
| D3D12 manual M1 | M1-01--M1-07、M1-09--M1-11 人工通过；方向、颜色、detach/redock/close/resize/minimize/restore/pacing 与固定中文三态均正常；M1-08 因显示环境不可用保持 Not run |
| 当前裁决 | **Rejected pending remaining manual gates**；Vulkan/D3D12 在当前单显示器环境可执行的常规 M1 项均已签收；双 backend fault injection 和显示器缺失项仍未完成 |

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
- 后续状态：该问题已由 `54d7084a` 修复；验收者随后完成 M1-01--M1-05，反复 detach/redock/close
  后 target、ticket 与 Window 均回收，未再复现 abort。

### LIVE-VULKAN-M1-06 — primary 最小化退出与多窗口 pacing（2026-07-22）

- Gate：M1-06；同时阻塞 M1-10 pacing 签收。
- 人工现象：主窗口 + aux 可见时最小化 main，所有窗口消失；移动多窗口时存在明显周期性卡顿。
- 退出根因：最小化后的 surface capabilities 报告 `0 x 0`，旧路径把它作为 fatal swapchain-create
  error；recreate 又在新 swapchain 成功前先销毁 present fence pool，导致退出清理追加
  `presentation retirement fence pool storage is inconsistent`。
- pacing 根因：每 target present fence pool 固定为 3（swapchain image count）。四窗口稳定段的可见
  frame interval 为 P50 15 ms、P95 154 ms、P99 167 ms；单窗口基线为 P50 17 ms、P95 19 ms。
  多 target 同步耗尽 pool 后连续返回 `NotReady`，形成约 150 ms 的周期性空洞。
- 同时发现的恢复状态机缺口：`PresentationBatchInactive` 按 RHI 合同不推进 device frame serial/slot，
  但 product lifecycle attempt 继续递增；全窗口 unavailable 后恢复会触发 serial/slot mismatch。
- 修复：Vulkan 把 surface `0 x 0` 分类为 deferred `ZeroExtent`，recreate transaction 保留旧
  swapchain 与跨 generation fence pool；present fence pool 在每 target 64-fence budget 内按需增长；
  product lifecycle serial 与 RHI Active-batch serial 明确分域，resource-slot cursor 只在
  `AcquireOutputs` 后推进。
- 自动证据：Vulkan status/fence/extent、render lifecycle 与 Application frame transaction 定向
  99/99 passed；默认 CTest 2943 scheduled、0 failed（1 declared Skipped）；Vulkan 与 D3D12 scripted
  均 100/100 passed，最终均为
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`，且 stderr 无 validation、device-loss
  或 fatal match。日志：`build/watchdog-logs/20260722-231852-multi_window_lab.out.log`、
  `build/watchdog-logs/20260722-232257-multi_window_lab.out.log`。
- 人工复验：M1-06 Pass；最小化 main 后 aux 未消失，恢复后继续正常，移动窗口未见功能问题或
  明显卡顿。验收者主观认为 aux 拖动帧率仍不算高，但整体体验可接受。该观察不替代 M1-10
  的 submission、refresh stall 与 budget diagnostics 检查；M1-07--M1-11 仍需逐项验收。

### LIVE-VULKAN-M1-07 — 全窗口恢复后 redock hover 失配（2026-07-23）

- Gate：M1-07 Fail before fix。全部窗口最小化期间 CPU/风扇无异常；恢复后所有窗口继续刷新、移动，
  但 aux 拖回 main 时 docking target 对不上，无法正常 redock。
- 根因：Required backend 已声明 `ImGuiBackendFlags_HasMouseHoveredViewport`，Platform 也能在 Win32
  capture 下通过 hit-test 返回鼠标实际下方且忽略 `NoInputs` dragged viewport 的 typed WindowId；但
  backend 只把 captured mouse event 的 source WindowId 喂给 ImGui。最小化/恢复后的 focus/enter/leave
  变化使该陈旧 source identity 持续存在，docking 因而把被拖 aux 而不是 main 当作 hovered viewport。
- 修复：`ImGuiBackend::BeginFrame()` 在处理完 queued event 后、`ImGui::NewFrame()` 前采样物理 desktop
  pointer 与 hovered Duct window，并用同一 snapshot 覆盖 event-time mouse position/viewport identity；
  cursor 同步也在该边界执行。
- RED/GREEN：回归测试先确认旧路径保留伪造 aux 坐标 `(2028, 1150)` 和 aux viewport ID，随后确认修复后
  恢复真实物理坐标 `(1128, 450)` 与 main viewport ID。ImGui platform/viewport 定向测试 35/35 passed。
- 自动证据：修复后 Vulkan 与 D3D12 scripted 均 100/100 passed，最终均为
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`。日志：
  `build/watchdog-logs/20260723-000726-multi_window_lab.out.log`、
  `build/watchdog-logs/20260723-000826-multi_window_lab.out.log`。
- 人工边界：scripted redock 不产生真实鼠标 capture/hover；M1-07 仍为 Fail，直到验收者重新执行
  “全部最小化 → 恢复 → 手动 redock”并确认 docking preview 与回收状态正常。

### LIVE-VULKAN-M1-07B — redock 已成功但 primary 需最大化才重绘（2026-07-23）

- Gate：M1-07 继续 Fail。验收者确认 hover 修复后三个 aux 都能拖回 docking target，但 normal-size
  primary 只显示灰色；执行 maximize 后三个已 redock panel 立即全部出现。
- 结论：dock tree 与 panel ownership 没丢，失败边界是 primary presentation availability。Vulkan 在
  minimize 时把 target 保留为 deferred `ZeroExtent`；恢复到原尺寸时 Windows 可以只发
  `WindowRestored`，旧 Application 只消费非零 `WindowFramebufferResize`，因此 target 保持 zero pending。
  maximize 产生的新 resize 恰好解除该状态。
- 修复：`WindowResizeCoalescer` 仅为 primary `WindowRestored` 保留 framebuffer reconciliation 请求；
  `game_loop` 在 event pump 后查询 live framebuffer，成功应用非零 extent 后才确认请求。若恢复查询仍为
  zero，请求跨帧保留；同一 pump 已收到非零 framebuffer resize 时不重复查询；aux restore 不影响 primary。
- 自动回归：`duct_test_window_resize_coalescer` 新增 primary restore、supplemental isolation、non-zero
  resize supersession 三个用例；完整非 benchmark CTest 2947/2947 scheduled、0 failed（2946 passed +
  1 declared skipped）。修复后 Vulkan/D3D12 scripted 各 100/100 passed，最终均为
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`；日志：
  `build/watchdog-logs/20260723-004542-multi_window_lab.out.log`、
  `build/watchdog-logs/20260723-004638-multi_window_lab.out.log`。自动证据本身不替代下述真实 GUI
  复验签收。
- 人工复验：Pass。验收者再次执行“全部三个 tool 拖出 → `Win+D` → 恢复 → 保持 normal-size
  primary 依次 redock 三个 aux”，主窗口立即正常显示，未再依赖 maximize 或 resize；M1-07 正式签收。

### LIVE-VULKAN-M1-09 — 中文 IME 提交显示为问号（2026-07-23）

- Gate：M1-09 blocked before fix。验收者在 `Synthetic Inspector/Input` 提交中文后只看到问号，无法
  区分 UTF-8 数据损坏与字体缺字形，也不能据此签收。
- 根因：SDL text input → typed UTF-8 event → `AddInputCharactersUTF8` 链保持多字节数据；真正缺口是
  legacy single-atlas 只注册 Inter/JetBrains Mono 的 Latin coverage，没有可观察的中文字形。
- 修复：`UiFontAssetDesc` 增加显式 `UiFontGlyphCoverage`；registry 在 atlas 上传前写入对应 glyph
  ranges。lab 使用 OFL 的 63 KB `Duct IME Probe` 子集作为默认字体，只覆盖 ASCII 与固定短语
  `中文输入测试`，不冒充产品 CJK fallback。
- 自动证据：glyph coverage 回归先红后绿；font/IME/SDL event 定向 141/141 passed；完整默认 CTest
  2948 scheduled、0 failed（2947 passed + 1 declared Skipped）；Vulkan/D3D12 scripted 1/1 均回到
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`。
- 人工复验：Pass。验收者确认固定短语在 docked → detached aux → redocked 三态均正常显示；只有
  `Synthetic Inspector` 按设计改变标题，detached/redocked 后标题保持；candidate window 跟随当前
  caret/native viewport，离焦后停止 text input。M1-09 正式签收。

### LIVE-VULKAN-M1-10 — 1/2/4 窗口 pacing 与资源回收（2026-07-23）

- 人工复验：Pass。依次观察全 docked、1 个 aux、2 个 aux、3 个 aux 和最终全部 redock；ImGui
  viewport 数为 1/2/3/4/1，live aux Window 与 target 同步为 0/1/2/3/0，retiring、unreleased、ticket、
  fault 和 sticky fatal 始终为 0。
- submission 证据：各截图中 frame 与 submitted GPU progress 始终只差当前在建帧，submitted 与
  completed 相等；2-window 与 4-window 的 180-sample 平均 CPU frame interval 分别为 17.328 ms 和
  17.422 ms，最终全部 redock 后为 16.767 ms，没有近似随窗口数倍增的 refresh stall。
- 资源证据：RHI live resource 在全部状态均为 5，最终 redock 后仍为 5，没有单调增长。人工界面曾把
  `baseline` 显示为 1；根因是 manual mode 在首帧惰性创建 ImGui render resources 之前取样。lab 已改为
  等待 8 个 warmup frame，并且只在单 viewport、无 aux/retirement/fault 状态下记录 manual baseline；
  这是诊断取样错误，不是资源泄漏。
- 修复后自动证据：`multi_window_lab` 定向构建通过；Vulkan 与 D3D12 scripted 1-cycle 均通过并回到
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`。

### LIVE-VULKAN-M1-11 — primary close（2026-07-23）

- 人工复验：Pass。验收者在新版 Vulkan manual lab 中确认 warmup 后 RHI resource 显示为稳定
  `5 (baseline 5)`，随后点击 main 右上角关闭；所有窗口随 primary close 流程退出，无错误弹窗、
  残留窗口或卡死。Vulkan 在当前单显示器环境可执行的 M1 gate 全部完成。

### LIVE-D3D12-M1-COLOR-03 — UI 颜色与固定中文修复后复验通过（2026-07-23）

- 人工结果：验收者按 Vulkan 流程完整操作 D3D12 manual lab；UI 方向正常，detach/redock、aux close、
  三窗口全拖出/拖回、resize、最大化后 redock、pacing 和 primary close 均无功能问题。因此
  M1-01--M1-07、M1-09--M1-11 签收；M1-08 仍受显示环境限制。
- 中文边界：lab 探针字体只含固定短语 `中文输入测试` 的字形；输入其他中文显示 `?` 是已声明的子集
  限制，不是 D3D12 IME 数据损坏。验收者已确认固定短语在 docked/detached/redocked 三态均正常，
  native title 保持中文且没有问号；M1-09 正式签收。
- 颜色现象：同一 ImGui 主题在 D3D12 显著深于 Vulkan。Vulkan SDR swapchain attachment 为 sRGB；
  D3D12 flip-model swapchain 使用 `R8G8B8A8_UNORM` storage，并把同一 UNORM format 同时作为 RTV 与
  `PresentationTargetInfo::colorFormat`，导致线性 ImGui shader 输出缺少 sRGB encode。
- 修复：DXGI swapchain storage 与 `ResizeBuffers` 继续使用 flip-model 要求的
  `R8G8B8A8_UNORM`；back buffer 显式创建 `R8G8B8A8_UNORM_SRGB` RTV，RHI 对外报告实际 attachment
  format `R8G8B8A8_SRGB`，从而让 FrameGraph/PSO/RTV 与 Vulkan 颜色空间一致。没有在 lab/theme/shader
  中硬调颜色。
- RED/GREEN：`D3D12ClearIntegration` 先因实际返回 UNORM 而失败，修复后通过；`multi_window_lab`
  D3D12 validation + GPU-based validation scripted 1-cycle 通过，最终
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`，无 PSO/RTV format validation error。
- 人工复验：Pass。验收者确认新版 D3D12 颜色正常，不再显著深于 Vulkan；sRGB attachment parity
  正式签收。

### LIVE-D3D12-M1-FAULT-04 — 一次性故障注入（2026-07-23）

- M1-F1：Pass。点击 `Inject target creation` 后拖出 `Synthetic Inspector`，aux 直接关闭，没有留下
  空白窗口；main 继续运行；`Recovered supplemental faults` 显示
  `presentation-target-create ... Injected one-shot presentation-target creation failure`。
- M1-F2：Fail before fix。验收者先拖出 `Synthetic Metrics`，再点击 `Inject resize` 并拉伸；typed
  `presentation-target-resize` fault 正常入队，但 aux 仍可继续 resize/redock。根因是 resize fault 在
  Dear ImGui `UpdatePlatformWindows()` 的 `Renderer_SetWindowSize` callback 内设置
  `PlatformRequestClose`，同一次 platform update 末尾又被 Dear ImGui 清除。
- M1-F2 修复：Duct viewport record 持久保存 resize-failure close request，并在
  `UpdatePlatformWindows()` 返回后重新提交。真实帧序回归先红后绿；ImGui viewport backend 20/20
  passed；`multi_window_lab` 已重新链接。
- M1-F2 人工复验：Pass。验收者在重启后的新版 D3D12 lab 中重新执行 resize injection；
  `Synthetic Metrics` 正确关闭，main 继续运行，`Recovered supplemental faults` 显示 typed
  `presentation-target-resize` fault。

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

- `debug-msvc-vcpkg-ninja` 最新完整增量构建：42 个 build steps 完成，0 failed。
- `debug-msvc-ninja-no-benchmark` 默认 CTest：2948 scheduled，0 failed；2947 passed，1 条
  D3D12 条件性 case declared Skipped。日志：
  `build/watchdog-logs/20260723-015028-with_msvc_env.out.log`。
- font/IME/SDL event 定向回归：141/141 passed；Vulkan/D3D12 scripted smoke：各 1/1 passed。
- startup/platform/D3D12 diagnostics/shader/Vulkan+D3D12 GPU 定向回归：158/158 passed。
- D3D12 fence + hidden multi-target 定向回归：11/11 passed。
- D3D12 `multi_window_lab` validation + GPU-based validation：100/100 cycles passed，资源归零。
- ArchMap：`check`、`generate`、`check --generated` clean；ArchMap pytest 9/9 passed。

### 当前未重跑的自动范围

- 本 working tree 未重新执行 Linux/WSL portability 与 opt-in benchmark；不得引用本节更早提交的结果
  作为当前改动后的新证据。

### 明确未完成人工签收的任务

- S1：只确认 Project Manager baseline 正常；修复后的 PM/CLI 项目启动、Vulkan/D3D12 正式入口及
  S1-01--S1-12 整体矩阵尚未形成完整人工签收。
- D3D12 UI：正向显示、颜色、detach/redock/close 与固定中文三态均已人工通过。
- Vulkan M1：M1-01--M1-07、M1-09--M1-11 已人工通过；aux 拖动帧率体感偏低作为非阻塞观察保留；
  M1-08 因当前无 200% DPI 第二显示器为 Not run。
- D3D12 M1：M1-01--M1-07、M1-09--M1-11 已人工通过；M1-08 因显示环境不可用为 Not run。
- 故障注入：D3D12 M1-F1--M1-F2 已人工通过；D3D12 M1-F3--M1-F4 与 Vulkan M1-F1--M1-F4
  尚未人工审核。
- 显示环境：200% DPI、跨显示器及 4K 项因当前硬件环境不可用而 Not run。

当前 working tree 不是整套人工验收 Accepted；下一步执行双 backend fault injection。
M1-08 等待真实 100%/200% DPI 双显示器环境，不得把 scripted soak、
自动测试或单屏缩放替代为人工 Pass。

## 9. 下班前提交交接（2026-07-23）

### 今日最终状态

- Vulkan 与 D3D12 在当前单显示器环境可执行的常规 M1 项均已人工签收；两者 M1-08 因缺少
  100%/200% DPI 双显示器保持 Not run。
- D3D12 M1-F1、M1-F2 已人工通过。M1-F2 曾复现“typed resize fault 已记录但 aux 不关闭”，已修复
  Dear ImGui platform update 清除瞬时 close request 的真实帧序缺口，并由人工复验签收。
- D3D12 M1-F3 已观察到 `present ... Injected one-shot presentation-target present failure`，且
  `Synthetic Inspector` 关闭；但验收者未能确认过程中是否出现空白/黑白闪窗，因此本项仍不签收，
  明日需在诊断面板改造后重跑。
- `Multi-Window Diagnostics` 当前以强制左上角浮层覆盖 dockspace 并拦截后方输入，严重妨碍人工测试。
  已选定“作为第四个普通 dockable 工具窗口、默认与 `Synthetic Hierarchy` 共用左侧标签组”的方案，
  此处记录的是当时尚未实现的现场状态；后续实现与双 backend 人工签收见 §10。

### 本提交最新验证边界

- resize close request 真实 platform-update 帧序回归先红后绿。
- ImGui viewport backend：20/20 passed。
- `multi_window_lab` 已在 `debug-msvc-vcpkg-ninja` 重新链接。
- `clang-format --dry-run --Werror`（本次改动的 ImGui viewport 源码/测试）通过；`git diff --check`
  通过。
- 完整默认 CTest 的最近结果仍为本文件上节记录的 2948 scheduled、0 failed；M1-F2 最后增量之后只
  重跑了上述 20 项定向测试，不得把它表述为最后增量后的全量重跑。

### 明日唯一续接顺序

1. 实现并验证 Diagnostics 普通 dockable 工具窗口改造（后续已在 §10 闭合）。
2. Vulkan/D3D12 各跑一次 scripted 1-cycle，确认仍只操作三个 synthetic tools 且最终资源归零。
3. 重跑 D3D12 M1-F3，明确检查首次 present 前没有空白/黑白窗口闪现；通过后执行 M1-F4。
4. 执行 Vulkan M1-F1--M1-F4。
5. S1 完整人工矩阵与双显示器 M1-08 继续作为独立未完成项保留，不与本轮 fault injection 混签。

## 10. Diagnostics docking 续接（2026-07-23）

- 实现：`Multi-Window Diagnostics` 已删除强制 main viewport、固定位置/宽度/透明度以及
  `NoDocking`/auto-resize/no-saved-settings 浮层约束，成为第四个普通 dockable 工具窗口。
- 默认布局：Diagnostics 与 `Synthetic Hierarchy` 共用左侧 tab group；Inspector 仍在右侧，
  Metrics 仍在中央。Diagnostics 不进入三个 synthetic tool 的开关、scripted 操作数量或验收窗口计数。
- Restore：`Restore initial dock layout` 会重新打开 Diagnostics 与三个 synthetic tools，并恢复上述
  tab group。
- 构建：`multi_window_lab` 38/38 build steps passed。
- scripted gate：Vulkan 与 D3D12 各 1-cycle passed；两者最终均为
  `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`。日志：
  `build/watchdog-logs/20260723-112609-multi_window_lab.out.log`、
  `build/watchdog-logs/20260723-112615-multi_window_lab.out.log`。
- 人工边界：Diagnostics 默认 tab、切换点击、detach/redock 与 Restore 行为仍需人工签收；通过后继续
  D3D12 M1-F3/F4，再执行 Vulkan M1-F1--F4。

### 人工复验结果

- Diagnostics docking：D3D12 下默认与 Hierarchy 共用左侧 tab，Hierarchy 后方内容可点击；
  Diagnostics detach、redock 与 `Restore initial dock layout` 均通过。Vulkan 下默认 tab group、
  docked 操作以及 Diagnostics 自身 detach/redock 的对称复核均通过。
- D3D12 M1-F3：Pass。Present 注入消费后 Inspector 直接关闭，未观察到黑/白/空白窗口；typed
  `present` fault 可见，main 继续正常响应。
- D3D12 M1-F4：Pass。已显示的 Inspector 在 release 注入后正常 redock；typed `retirement` fault
  可见，main 正常，未出现提前销毁或卡死。
- Vulkan M1-F1：Pass。target-create 注入后 Inspector 直接关闭，typed
  `presentation-target-create` fault 可见，main 正常。
- Vulkan M1-F2：Pass。resize 注入后拉伸 Metrics，故障 aux 正确关闭；typed `resize` fault 可见，
  main 正常。
- Vulkan M1-F3：Pass。Present 注入后 Inspector 直接关闭，未观察到黑/白/空白窗口；typed
  `present` fault 可见，main 正常。
- Vulkan M1-F4：Pass。release 注入后 Inspector 正常 redock；typed `retirement` fault 可见；
  diagnostics 显示 aux Window/target/ticket 均回到 0，main 正常。

双 backend fault injection 与当前显示环境可执行的 Diagnostics docking 当前全部人工签收。剩余
人工范围为 S1 正式 Editor 的环境受限项，以及因硬件缺失而保持 Not run 的双显示器 M1-08。

## 11. S1 正式 Editor 人工验收（2026-07-23）

### 四入口结果

| Backend | Project Manager | CLI `--project` |
|---|---|---|
| Vulkan | Pass；Splash 与 Workspace 交接正常 | Pass；直接进入 Workspace，与 PM 路径一致 |
| D3D12 | 首轮 Fail，修复后 Pass | 修复后 Pass；直接进入 Workspace |

- 四次最终通过的启动均未观察到黑屏、白屏、空 Workspace、卡死、错误弹窗或 Splash/任务栏残留。
- Splash 显示时间很短；验收者确认快速路径体感正常，但无法在本轮可靠观察进度动画，也未完成
  完整进度动画观察。不得把 S1-03 据此填写 Pass。
- S1-08：Pass。验收者在 D3D12 Project Manager 路径中抓住可见 Splash 背景完成拖动，随后项目
  正常进入 Workspace；拖动未取消启动或破坏交接。
- S1-11：Pass。2026-07-24 验收者从 CLI 项目入口启动正式 Editor，单击 Splash 取得焦点后按
  Alt+F4；整个 Editor 正常退出，未打开 Workspace、未返回 Project Manager，未观察到崩溃、
  Splash 或后台进程残留。该关闭请求发生在 backend 分叉之前，共享 Win32 startup cancellation
  链路，不要求分别重复 Vulkan/D3D12。
- 当前显示环境无法覆盖 200% DPI、跨显示器或 4K；S1-09 的完整 DPI 矩阵保持 Not run。

### D3D12 正式入口阻断与修复

- 首轮现象：从 Project Manager 打开 `ForgeWorkspace` 后返回 Project Manager，启动门
  `workspace.complete_startup_handoff` 报
  `D3D12 root signature does not cover shader reflection`，Workspace 未显示。
- 诊断改进：根签名兼容性错误现在携带反射资源名、kind、register、space、count 与 entry point；
  正式入口复现明确定位为
  `AnalyticGridPushConstants (constant-buffer, register=0, space=3, entry=main)`。
- 根因：analytic grid pipeline 没有 bind group，D3D12 push constants 按公共映射应位于
  `b0, space0`；两个 analytic-grid HLSL 错误沿用了 scene pipeline 的 `space3`。
- 修复：vertex/fragment HLSL 统一改为 `register(b0, space0)`，并使用清单声明的
  `dxc.exe 1.9.0.5180` 重新生成 `analytic_grid.vs.dxil` 与 `analytic_grid.ps.dxil`。未修改根签名
  算法去兼容错误 Shader ABI。
- 自动证据：D3D12 根签名诊断定向测试通过；D3D12 overlay Shader contract 与 analytic-grid
  tests 5/5 passed；`python tools/validate_shaders.py --root .` passed。
- 人工复验：D3D12 Project Manager 与 CLI 两条正式产品路径均正常进入 Workspace。

### 当前 S1 裁决

- 已通过：S1-01、S1-02、S1-04、S1-05、S1-06、S1-07、S1-10 的当前显示环境可观察部分，
  以及 S1-11。
- 未独立签收：S1-03（进度动画过快）、S1-12（M1 registry/ImGui aux viewport 独立观察）。
- 环境不可用：S1-09 的 200% DPI、跨显示器与 4K 部分。

因此 S1 四入口主路径已闭合，但完整 S1 表仍不是全项 Accepted；剩余快速交互项与显示环境项必须保留
真实人工边界。

## 12. 最新全量 Windows 自动验证（2026-07-23）

- 完整增量构建：`debug-msvc-vcpkg-ninja --parallel 4` 最终 up-to-date 并通过。默认无限并行曾
  同时拉起大量 MSVC linker 后停滞，改为有界并行完成；最终确认日志：
  `build/watchdog-logs/20260723-132947-with_msvc_env.out.log`。
- 修复前全量非 benchmark CTest：2950 scheduled；2947 passed，2 failed，1 条 D3D12 条件性
  case declared Skipped。两项失败独立重跑后仍稳定失败，不是测试顺序污染。日志：
  `build/watchdog-logs/20260723-133016-with_msvc_env.out.log`、
  `build/watchdog-logs/20260723-133640-with_msvc_env.out.log`。

### 自动测试失败根因与修复

1. `D3D12ResourceDrawIntegration.PublicCommandListDrawSubmitTracksResourceLifetime`
   - 根因：D3D12 presentation target 已按正式 sRGB attachment contract 报告
     `R8G8B8A8_SRGB`，旧测试仍用写死的 `R8G8B8A8_UNorm` 创建 graphics pipeline；
     `SetPipeline` 正确拒绝了不兼容格式。
   - 修复：测试从 `GetPresentationTargetInfo()` 获取实际 `colorFormat`；测试内增加局部 RAII
     batch guard，保证断言提前退出时仍 exactly-once abort，并让首个错误保持可见。
2. `RealModelE2EIntegration.ImportsAndRendersRealGltfModel`（Vulkan）
   - 根因：`SubmitAndPresent` 成功后，测试无条件把 Ok result 传给 `PrefixError`，后者按严格错误
     分支契约调用 `TakeError()` 并触发 Fatal。
   - 修复：只在提交结果为 Err 时调用 `PrefixError`，成功时显式返回 `Result<void>::Ok()`。

- 两项测试分别运行通过，随后组合运行 2/2 passed。
- 修复后全量非 benchmark CTest：2950 scheduled；2949 passed，0 failed，1 条 D3D12 条件性
  case declared Skipped；总耗时 241.56 秒。日志：
  `build/watchdog-logs/20260723-134949-with_msvc_env.out.log`。

当前默认 Windows 非 benchmark CTest 全绿；条件性 Skipped 保持原有平台能力语义，不计为失败。

## 13. 当前产品基线证据索引（2026-08-31）

| 证据层级 | 当前可引用结果 | 精确边界 |
|---|---|---|
| H0 历史 probe | startup 与 multi-window admission baseline 保留 | 分别锚定各 baseline 文件声明的旧 commit；不代表当前 head |
| H1 自动 contract | §12 记录的 Windows build、CTest 及定向 GPU/Shader 结果 | 使用各条记录中的日期、日志与修复 commit；本次纯文档修改未重跑 |
| H2 engine-only lab | §7--§10 记录的双 backend scripted/manual、fault injection、detach/redock 与 resize 结果 | 只验收 foundation/lab；M1-08 的 200% DPI 双显示器仍为 `Not run` |
| H3 Editor product / S1 | §11 的 Vulkan/D3D12 × Project Manager/CLI 四入口通过；S1-11 startup cancellation 通过 | 只证明 Splash → Workspace；S1-03、S1-12 与完整 S1-09 仍未全项签收 |
| H3 Editor product / multi-window | v0 wired；当前机器交互通过 | `ProductUiHost` 强制 Required；Workspace Floating Tool Window 已接通；完整硬件矩阵仍未认证 |

因此，当前可以声明“startup product handoff 与 Floating Tool Window v0 已进入正式 Editor 产品路径，
且当前机器交互通过”；不能声明“所有 backend / DPI / 显示器组合已认证”。后续平台认证仍必须按本手册
逐项建立 H3 证据，不能用 H2 lab 或单机通过代替完整矩阵。
