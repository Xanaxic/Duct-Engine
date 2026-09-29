# Editor Startup 与 Multi-Window 统一人工验收手册

先准备英文测试项目（§2.1），再启动正式 Editor：

```powershell
.\build\debug-msvc-ninja\editor-app\duct_editor.exe --project "<ForgeWorkspace.ductproj 的绝对路径>"
```

无参数启动进入 Project Manager。通过条件在 §2.3。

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

§0.1 与 [2026-07 会话记录](../archive/editor-e6/editor-startup-multi-window-session-log.md)是历史证据，不证明后来的产品 head。可引用的边界在 §13。未按本手册重跑的硬件组合不能写成通过。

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

## 13. 产品证据索引

| 证据层级 | 当前可引用结果 | 精确边界 |
|---|---|---|
| H0 历史 probe | startup 与 multi-window admission baseline 保留 | 分别锚定各 baseline 文件声明的旧 commit；不代表当前 head |
| H1 自动 contract | [会话记录](../archive/editor-e6/editor-startup-multi-window-session-log.md) §12 的 Windows build、CTest 及定向 GPU/Shader 结果 | 使用该节的日期、日志与修复 commit；那次记录之后的 head 需重跑 |
| H2 engine-only lab | [会话记录](../archive/editor-e6/editor-startup-multi-window-session-log.md) §7–§10 的双 backend、故障注入、detach/redock 与 resize 结果 | 只覆盖 foundation/lab；该记录里的缺项仍是缺项 |
| H3 Editor product / S1 | [会话记录](../archive/editor-e6/editor-startup-multi-window-session-log.md) §11 | 只覆盖该节写下的入口；未签收项不能外推 |
| H3 Editor product / multi-window | 2026-08-31 索引记录了一次单机交互通过 | `ProductUiHost` 必须使用 Required；未签收的硬件组合不能外推 |

startup product handoff 与 Floating Tool Window 是否进入正式 Editor 产品路径，只按 §13 表里写明的证据层级引用。backend、DPI 和显示器组合仍要按本手册逐项取证，不能用 lab 结果或一次单机通过代替。
