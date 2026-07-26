# Multi-Window Certification Lab

`multi_window_lab` 是 M1-E 的 engine-only 真实交互与生命周期认证入口，不是 Editor 产品面。
它复用真实 `Application`、Platform event route、一个 `RHIDevice`、一个 device frame slot 和一次
submission timeline；不 include/link `editor-app`，也不修改现有 panel、dock layout、toolbar 或 chrome。

## 构建

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target multi_window_lab
```

可执行文件：

```text
build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe
```

`--backend vulkan|d3d12` 必填。界面说明固定为英文；本 lab 只提供 UTF-8/IME 输入探针，用户输入的
文本不会被当作产品本地化内容。探针字体只覆盖 ASCII 与固定短语 `中文输入测试`；输入其他中文出现
缺字形不属于该 gate，固定短语本身显示成问号则是失败。

## 自动 detach/redock

脚本只使用锁定的 Dear ImGui 1.92.8 docking internal API，并以
`static_assert(IMGUI_VERSION_NUM == 19280)` fail closed；vendor 升级后必须重新审查脚本，不能静默继续。
lab 单点设置 `ConfigViewportsNoAutoMerge`，使主窗口占满 usable monitor 时，浮动 tool
仍能在屏内确定性创建 native viewport；该选项不进入当前 Editor 产品政策。

```powershell
# 快速生命周期闭环
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode scripted --cycles 1 --quit-on-complete
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend d3d12 --mode scripted --cycles 1 --quit-on-complete

# 正式 100-cycle soak
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode scripted --cycles 100 --quit-on-complete
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend d3d12 --mode scripted --cycles 100 --quit-on-complete
```

脚本从 `Synthetic Inspector` 的稳定 `###Synthetic Inspector` ID 定位窗口，等待初始 dock 稳定，执行
undock → native viewport first-present → redock。最后不会因 ImGui viewport 数回到 1 就提前通过；它还会
等待以下事实连续 8 帧回到初始化基线：

- live auxiliary Window 和 presentation target 均为 0；
- retiring Window lease、pending retirement ticket、unreleased target 均为 0；
- supplemental target collection 和 typed fault queue 均为空；
- RHI live resource 数、支持时的 descriptor live count 与初始值一致；
- sticky backend fault 未置位。

600 帧内不能恢复基线时进程以 `Err` 退出；通过时日志包含
`Scripted certification passed`。`--cycles` 和 `--quit-on-complete` 只允许 scripted mode。

aux redock/close 的 callback 只登记 target retirement 和 Window lease，不执行阻塞等待。下一次 lab
`Tick()` 入口位于 ImGui frame 与 RHI presentation batch 之外；若 diagnostics 显示有 retiring lease/ticket，
lab 在这里显式授权一次 `AllowPresentQueueDrain` lifecycle safe point。Vulkan 在 acquire/GPU submit 前从
target-local present fence pool 非阻塞预留 fence；初始 pool 全 pending 时可在每 target 64-fence budget
内增长，达到上限才让该 target 本帧 `NotReady`，retirement 等待该 target 的全部 pending fence。pool
跨 swapchain generation 保留；最小化产生的零 surface extent 是 deferred `ZeroExtent`，不是 fatal
recreate。primary `WindowRestored` 即使没有伴随新的 framebuffer-resize event，Application 也会从
live framebuffer 重同步 primary target；恢复不能依赖用户再最大化/拖边来解除 deferred zero extent。
D3D12 的 DXGI fallback 在该显式边界完成 GPU/WSI drain；Diagnostics 工具窗口的
`explicit lifecycle drains` 计数可核对它没有进入普通无 retirement 的 frame。

## 人工模式

```powershell
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode manual
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend d3d12 --mode manual
```

主 dockspace 有 `Synthetic Hierarchy`、`Synthetic Inspector`、`Synthetic Metrics` 三个无产品语义的
synthetic tool windows，以及一个普通 dockable `Multi-Window Diagnostics` 工具窗口。Diagnostics
默认与 Hierarchy 共用左侧标签组，可正常拖出和重新停靠，但不计入 scripted detach/redock 数量或
三个 synthetic tool 的验收窗口计数。拖出一个 synthetic tool 得到 2 个 native windows；三个全部
拖出得到主窗口 + 3 个 aux，即 4 个 native windows。Diagnostics 显示：

- backend、ImGui viewport 数、typed WindowId/target ID、每个 target extent/format；
- submitted/completed GPU progress、Submitted/Inactive report 和 per-target outcome 计数；
- 显式 lifecycle drain 次数；
- live/retiring Window、live/unreleased target、pending ticket、fault queue 与固定 budget；
- RHI resource、descriptor live/initial/high-water 数和 CPU frame interval。

manual baseline 不在 `ImGuiBackend::Initialize()` 返回时立即记录；lab 先等待 8 个 warmup frame，让
惰性创建的 ImGui render resources 进入稳定状态，并且只在单 viewport、无 aux、无 retirement/fault
时取样。warmup 完成前 Diagnostics 显示 `baseline warming up`，不得把初始化瞬间的不完整计数当作
泄漏基线。

必须在 Vulkan、D3D12 分别人工验证：detach 首次可见即有内容、redock、aux close 不退出 app、primary
close、每个 aux 独立 resize、primary minimized 时 aux 继续、all minimized 不 busy-spin、100%↔200%
DPI monitor、main/aux 之间的 UTF-8/IME focus，以及 2/4 native-window pacing。

IME gate 在 `Synthetic Inspector/Input` 中严格输入 `中文输入测试`：docked、detached aux、redocked 三种
状态都必须显示原文而不是问号，候选窗跟随当前 caret/native viewport；点击
`Apply input as native title` 后，detached native title 也必须保持同一短语。

## 一次性故障注入

故障注入是 internal lab/test seam，不在 `ImGuiBackend` 产品公开 API 中。manual mode 可使用
Diagnostics 工具窗口按钮，或启动参数：

```powershell
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode manual --inject create-target
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode manual --inject resize
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode manual --inject present
.\build\debug-msvc-ninja\labs\multi_window_lab\multi_window_lab.exe --backend vulkan --mode manual --inject release
```

每次只允许 arm 一个 stage，触发后立即消费：

| stage | 触发动作 | 通过条件 |
| --- | --- | --- |
| `create-target` | 拖出任一 tool | aux 保持隐藏并关闭；typed create fault 可见；main 不退出 |
| `resize` | 先拖出，再拉伸 aux | 只关闭故障 aux；typed resize fault 可见；main 不退出 |
| `present` | 拖出任一 tool | 首次 Present 被替换为 typed present fault，aux 不先闪出空帧；main 不退出 |
| `release` | 拖出后 redock/关闭 aux | 实际 release/retirement cleanup 仍执行，typed retirement fault 可见，Window 不提前析构 |

scripted mode 与 `--inject` 互斥，避免把“预期的 owner-local 故障”误判成 detach/redock soak 失败。
真实 release cleanup 若也失败会保留 Window lease 并进入 sticky fatal，不会伪装成 recoverable fault。

## 平台边界

- 本批认证目标是 Windows Vulkan 与 D3D12；两条正式路径都开启 validation。Windows D3D12 executable
  通过 `D3D12SDKVersion`/`D3D12SDKPath` 选择构建时部署在 `D3D12/` 的 vcpkg Agility Core + SDK
  Layers，不依赖宿主系统 DLL 版本碰巧匹配；部署缺失或版本不一致必须显式初始化失败。
- X11 必须有独立 capability + GPU/manual evidence 后才能标 supported。
- Wayland multi-viewport 当前不得宣称可用；Required 初始化失败必须保留 typed diagnostic。
- lab 通过不等于 Editor 产品启用 multi-viewports；当前 Editor/Project Manager 明确保持 Disabled。
