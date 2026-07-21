---
id: startup-presentation
layer: 1
title: Startup Presentation
status: v0
path: engine/platform/startup_presentation/
group: core
cmake_targets: [duct_startup_presentation]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L1: Startup Presentation

## 职责

`duct_startup_presentation` 是与 SDL `duct_platform` 分离的 platform-family 静态库。它最终只负责一个
冻结布局的原生启动 presentation：消费 owned visual snapshots、显示固定背景/文字/progress slots，并在
终态确定性收口 native 资源。它不是通用 UI renderer，不拥有 Editor/Application/RHI 工作，也不执行
startup transaction。

当前 S1-D foundation 只落纯数据 visual contract、创建前 validation 和跨线程 latest-wins mailbox；尚无
public native window handle 或产品接线。

## 依赖

- PUBLIC/PRIVATE 代码只依赖 `duct_core` 的 `Result<T>` / `Error` contract；
- 不依赖 `duct_platform`、SDL、Application、Editor UI、DGUI/ImGui 或 RHI；
- 当前不链接 WIC、DirectWrite、Direct2D 或 DWM。Windows native backend 落地后，这些系统库只能
  PRIVATE 链入本 target，禁止进入 `duct_platform`。

## 模块划分

- `startup_window.h`：platform-neutral owned data model；
- `startup_window_internal.h`：validation 与 owner-only mailbox；
- `startup_window.cpp`：纯 validation、UTF-8 contract、sequence/progress mailbox 实现；
- 未来 `win32/`：dedicated thread、HWND/message loop、COM 与 native compositor owner。

## 当前接口与不变量

`StartupSplashSpec` 冻结 assets、六个 slots、字体/颜色/typography、placement 和 reveal delay。
`StartupSplashSnapshot` 只携五段 owned 单行 UTF-8 文本、sequence、bounded rational progress 和当前 gate
activity fact。当前 validation 固定：

1. background density catalog 至少包含 100/200/400，所有 tier 非零、唯一、严格升序；
2. physical path 必须为 absolute，expected pixels 必须与 preferred DIP size 和 density metadata 一致；
3. preferred client 与 slot geometry 必须 finite/positive，slot 位于 bounds 内且互不重叠；
4. RGBA channel 位于 `[0,1]`，font path、typography、placement、reveal delay 全部 fail-closed；
5. public text 必须是无 control/newline 的合法单行 UTF-8；progress denominator 非零且 numerator 不越界；
6. bootstrap snapshot 固定 sequence 0 且 progress 为零。mailbox 后续只接受更大的 sequence 和不回退的
   exact rational progress；重复、stale、invalid、regressing update 不得覆盖已接受 snapshot；
7. mailbox 只保留最新 pending owned snapshot，consumer `TakeLatest()` 后 slot 为空。fraction 比较不做
   cross multiplication，避免 `uint64_t` 溢出。

## 设计决策

- layout 在 Create 前验证和冻结；运行期不能注册任意 element/callback；
- 普通文字不复用 filesystem path codec；模块先做 platform-neutral UTF-8 validation，未来 Win32 backend
  仍用显式长度的 native conversion；
- mailbox 的 mutex 是 product/main producer 与 native window consumer 之间的唯一数据共享面；native
  thread 永不回调 Application/Editor；
- background/font 文件存在性、decode、像素内容、色彩空间和 provenance 不属于当前纯模型切片，后续由
  runtime selected-tier validation 与 repo asset gate 分别拥有；
- `duct_platform` 保持零 2D compositor link。任何 production reverse dependency 都是架构违规。

## 当前缺口

尚未实现 `StartupWindow` move-only handle/capability、Win32 create handshake/message loop、sticky async
failure/ClosedByUser、close/join、WIC/DirectWrite/Direct2D/DWM composition、DPI/multi-monitor sizing、Linux
typed Unavailable、Editor product session/link，以及背景/font assets。因此当前只能宣称 visual/model
foundation，不能宣称 native Loading 或最终视觉已完成。

## 验证

`duct_test_startup_window_model` 覆盖完整 spec/snapshot validation、bootstrap sequence 0、latest-wins、
duplicate/stale/invalid/regressing update、跨线程 owned transfer 与最大 `uint64_t` rational 比较。
