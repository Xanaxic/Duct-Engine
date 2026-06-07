---
id: foundation-lifetime
layer: 0
title: Foundation Lifetime
status: v0
path: engine/core/
group: core
cmake_targets: []
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Foundation Lifetime

## 职责

定义 Duct Engine 的底层生命周期词汇、服务所有权、借用规则和关闭顺序约束。本文是
`02-core-foundation.md` 的补充：该文仍描述 Core Foundation 能力范围，本文只规定跨模块共享
对象如何创建、借用、关闭和失效。

本文区分当前 v0 事实与长期目标，避免把临时对象、非 owning 指针或 runtime handle 提升为持久契约。

## 依赖

- `02-core-foundation.md` - Core Foundation 当前基础能力。
- `05-infrastructure/12-application.md` - 当前 `Application` 拥有运行时服务并编排关闭。
- `03a-rendering-rhi.md` / `03b-gpu-resource-bridge.md` - GPU 资源释放必须服从 RHI 同步。
- `docs/standards/layer-discipline.md` - 下层不得反向持有上层服务。

## 生命周期词汇

| 术语 | 含义 | 可跨帧 | 可落盘 |
|---|---|---:|---:|
| owning | 创建并负责销毁对象或资源的实体，通常用值成员、`unique_ptr` 或 registry slot 表达 | 是 | 仅持久数据本身 |
| borrowed | 非 owning 指针、引用、`span`、`string_view` 或 context 视图；不延长目标生命周期 | 仅 owner 保证时 | 否 |
| transient | 临时计算结果、构建中状态或一次调用内对象 | 否 | 否 |
| persistent | 跨进程、跨版本或用户数据的一部分；必须有稳定 ID 和版本策略 | 是 | 是 |
| frame-local | 只在当前帧或当前 frame resource fence 退休前有效 | 否 | 否 |
| cached | 可丢弃、可重建的运行时加速状态，如 resolved handle cache | 是，受 owner 约束 | 否 |
| backend-private | RHI/Vulkan/平台后端内部对象；不得泄漏到 public engine contract | owner 内部 | 否 |

## 当前 v0

- `Application::Impl` 是当前最外层 runtime owner：持有 `Platform`、`Window`、`Input`、`Timer`、
  `RHIDevice`、`ApplicationRuntimeState` 和 app-level `IRenderPath`。
- `ApplicationRuntimeState` 当前拥有 `JobSystem`、`VFS`、`AssetRegistry`、`ResourceRegistry`、
  `World`、`SceneWorld`、`ComputeWorldTransforms`、`CameraSystem` 和 `GPUResourceBridge`。
- `EngineContext` 是 `Application::Impl::BuildEngineContext()` 生成的非 owning 服务视图。它的字段是
  borrowed 指针，供 render path 当前调用使用。
- Render paths 当前通过 `Shutdown(EngineContext&)` 和自身析构释放持有的 RHI 资源；需要释放 GPU
  资源的路径必须先确保相关 GPU work 已完成。当前 `Application::~Application()` 在销毁 render path
  和 `GPUResourceBridge` 前调用 `RHIDevice::WaitIdle()`。
- Vulkan backend 当前已对 buffer / texture / sampler 落地最小 fence-gated retirement：public
  `Destroy*` 立即逻辑失效 handle，物理销毁延迟到对应 frame slot fence 退休后；`WaitIdle()` /
  shutdown 路径会直接 flush 这些退役对象。
- 当前仍没有统一 Module registry、phase guard、scheduler-stage shutdown 规则或 descriptor/upload 级
  retirement；JobSystem 已由 Application 显式初始化和 shutdown。

## 计划目标

- 每个长期服务提供显式 `Init()` / `Shutdown()` 或等价 RAII owner，并在架构文档中声明 owner。
- 关闭流程按依赖逆序执行；上层服务必须先停止产生新工作，再释放其借用的下层服务。
- GPU 资源释放由 fence/timeline retirement 统一管理；`WaitIdle()` 只作为关闭、resize 或 v0 简化路径，
  不作为常规每帧释放策略。
- Engine context 会收敛为受阶段保护的 borrowed view：只在回调期间有效，不作为可缓存的服务 locator。

## 服务所有权矩阵

| 服务类别 | 当前 owner | 借用方 | 关闭规则 |
|---|---|---|---|
| Core 值类型与错误工具 | 调用方或静态无状态 API | 所有模块 | 无全局关闭要求 |
| JobSystem | `ApplicationRuntimeState` | Renderer CPU culling; future scheduler/resource consumers | Initialize before render path creation; `Shutdown()` after render path/culling systems are gone and before remaining services destruct |
| VFS / AssetRegistry / ResourceRegistry | `ApplicationRuntimeState` | Resource load path, render paths | 先停止资源加载和 render path，再销毁 registry |
| ECS / Scene / Camera runtime | `ApplicationRuntimeState` | Scene preview, systems | 先停止系统更新，再销毁 scene-facing 服务，最后销毁 `World` |
| RHI device | `Application::Impl` | GPU bridge, render paths, caches | 先停止提交，等待 GPU 完成，再释放借用 RHI 的对象，最后销毁 device |
| GPUResourceBridge | `ApplicationRuntimeState` | Render/upload/resource glue | RHI device 必须仍有效；GPU in-flight 引用必须已退休 |
| Render path | `Application::Impl` | Game loop | 先 `Shutdown()`，再 reset owner；不得在 shutdown 后继续使用 context |
| RHI backend-private objects | RHI backend registry | RHI handles | 只能通过 RHI API 销毁；外部不得持有后端原生指针 |
| Tool-only services | tool executable / CLI owner | importer, asset tools | 不进入 runtime shutdown contract |

## Shutdown 规则

1. 可失败释放必须发生在显式 `Shutdown()` / `Flush()` / `Unload()` 中并返回 `Result<T>` 或记录明确错误。
2. 析构函数必须 no-fail、no-throw；析构期间不能把错误作为控制流返回。不可恢复失败只能记录日志或断言。
3. 调用 `Shutdown()` 后，该服务发出的 borrowed 指针、references、spans、cached handles 和 frame-local
   视图全部失效。
4. Owner 析构前必须先停止新提交：系统不再 tick、资源加载不再入队、render path 不再 build frame graph。
5. GPU 资源不能因为 CPU owner 析构就立即假定安全。释放 buffer、texture、descriptor、upload chunk 或
   backend-private object 前，必须满足相关 fence/timeline 已退休，或在 v0 关闭路径执行 `WaitIdle()`。

## EngineContext 借用规则

- `EngineContext` 只表达当前回调期间的服务借用关系，不拥有任何字段。
- Render path 可以在一次 `Tick()`、`BuildFrameGraph()`、`OnFramebufferResized()` 或 `Shutdown()` 调用内使用
  context 指针；不得把 `EngineContext*` 或其中的服务指针保存进 persistent state。
- 允许保存 runtime handles 或 cached references 的模块，必须同时声明其 owner registry 生命周期和失效策略。
- `EngineContext` 中缺失的服务必须通过 `ValidateRenderDeviceContext()` / `ValidateRenderingContext()` 或等价
  显式检查报错；不得 silent fallback 到半初始化状态。

## 反捷径约束

- 非 owning 指针、引用、`span`、frame-local allocator 内存不得逃逸到持久对象、序列化格式或跨帧缓存。
- Runtime handle 只能指向当前 owner registry 内的槽位；不得代表资产、场景实体或 GPU 对象的持久身份。
- Tool/importer 临时服务不得被 runtime 模块反向依赖。
- 关闭顺序不能依赖“析构碰巧按成员顺序执行”作为 public contract；跨模块 owner 必须在文档或 API 中声明。

## 被依赖

- `identity-handles.md` - handle 与 ID 的生命周期边界。
- `03a-rendering-rhi.md` / `03b-gpu-resource-bridge.md` - GPU resource lifetime 和 backend-private 边界。
- `05-infrastructure/12-application.md` - 当前最外层 runtime owner。
