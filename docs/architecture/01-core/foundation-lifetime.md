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

## Memory Domain & Leak/OOM Contract

> **Status: implemented across B1/B2 for core allocators.** `AllocationDomain`, `AllocationDesc`,
> allocation records, per-domain stats, and explicit `ReportLeaks()` are implemented by
> `DefaultAllocator`, `LinearAllocator`, `PoolAllocator`, and `ScratchAllocator`.

This section obeys `##Shutdown 规则` above without exception: any contract item that involves
failure or error information must route through an explicit `Shutdown()` / `ReportLeaks()` call
returning `Result<T>`, never through a destructor.

### §3.1 — Allocation Domain Taxonomy (强类型枚举,粗粒度)

Allocation domain is a strongly-typed enum with a narrow underlying type
(`std::uint8_t`). It is coarse-grained and finite — not an open string tag. The initial set:

| Domain | Meaning |
|---|---|
| `General` | Default; unclassified or genuinely cross-cutting long-lived allocations. |
| `Frame` | Per-frame transient data (matches `LinearAllocator` typical use). |
| `Resource` | Asset/resource data owned by the resource system. |
| `Tool` | Off-line tool-chain (importer / asset tools). Does **not** enter the runtime shutdown contract (aligns with service ownership matrix row "Tool-only services"). |
| `GpuAdjacent` | CPU-side staging data about to be uploaded to GPU. **Not** GPU device memory (that belongs to `03g-gpu-memory.md`). |

Default value: `General`.

**`General` allowed scope (anti-shortcut rule):** `General` is permitted only for:
(a) external / third-party / not-yet-migrated call boundaries, and
(b) allocations that are genuinely cross-cutting with no meaningful finer category.

`engine/**` call sites (11 in v0) must be explicitly audited in B1 and assigned to the most
specific domain. Using the legacy inline adapter (which defaults to `General`) is acceptable
during the migration window to achieve zero-diff compilation, but it is not a permanent license
to hide classifiable engine-owned allocations in `General`. Every engine-owned call site in B1
must either carry an explicit domain or include a comment justifying `General`.

Domain is used solely for **aggregated statistics and leak attribution**. It must not be
persisted, serialized, or treated as a stable identity (consistent with
`identity-handles.md §序列化边界` rule 3: record index and runtime metadata must not be
written to persistent formats).

### §3.2 — Allocator Owner & Lifetime

| Allocator | Owner | Shutdown / lifetime rule |
|---|---|---|
| `DefaultAllocator` singleton | `memory::GetDefaultAllocator()` returns a process-scoped singleton. Its owner is the process / top-level runtime entry point. | Explicit `Shutdown()` (or equivalent `ReportLeaks()` query) must be called before process exit to produce a leak report. The singleton itself must not be destroyed while any borrowed pointer to an allocation it issued is still live. |
| `LinearAllocator` (frame) | `memory::GetFrameAllocator()` returns a frame-scoped singleton. Owner is the game loop / `Application`. | `Reset()` is called once per frame after all frame-local consumers have finished. No allocations from this allocator may escape the frame boundary (consistent with `##生命周期词汇` term `frame-local`). |
| `ScratchAllocator` (job / short scope) | Constructed and owned by the subsystem that needs short-lived arena storage. The runtime `JobSystem` owns one scratch arena per worker slot. | Allocations are valid only inside an active `ScratchScope`; `JobSystem` wraps every job body and `ParallelFor` chunk with a scope and restores the pre-callback mark after the callback, including exception paths. Scratch memory must not escape the current job callback, chunk callback, or explicit nested scope. |
| `PoolAllocator` | Constructed and owned by the subsystem that needs fixed-block pools. | Owner's destructor or explicit `Shutdown()` handles cleanup; pool memory must not be accessed after the owning subsystem shuts down. |
| Tool-domain allocator | Tool executable / CLI entry point. | Tool allocations **do not enter the runtime shutdown contract**. The runtime's leak gate does not observe Tool-domain allocations made by out-of-process tool executables. |

Allocator-aware STL adapters (`StlAllocatorAdapter<T>` and the `DomainVector` /
`DomainUnorderedMap` factories) are borrowed views over an `Allocator`; they never own or extend
the allocator owner's lifetime. Containers using these adapters must be destroyed before the
allocator owner is destroyed. The adapter stores an allocator liveness token and must fail loudly if
allocation or deallocation is attempted after the owner is gone; it must not silently fall back to
`GetDefaultAllocator()` or to `AllocationDomain::General`.

Usable adapter construction requires an explicit `AllocationDomain` and static-lifetime debug
label. A default-constructed adapter exists only to satisfy standard allocator requirements and is
an invalid sentinel. It is not a usable allocation policy.

Direct standard-container swap propagates the adapter policy between containers so swapped storage
continues to be released through its original allocator owner. `SwapDomainContainers()` is reserved
for code that requires a loud failure when the two containers do not already share the same
allocator/domain/debug policy.

### §3.3 — Leak Reporting: ReportLeaks() / Shutdown() Shape

- The explicit `ReportLeaks()` method on `DefaultAllocator`, `LinearAllocator`,
  `PoolAllocator`, and `ScratchAllocator` returns `Result<AllocationReport>`.
- `AllocationReport` (defined in B1) contains: per-domain current bytes, peak bytes, allocation
  count; and a list of still-live allocation records for any domains that have unreleased
  allocations at query time.
- For `LinearAllocator`, `ReportLeaks()` reports outstanding frame-local allocations since the
  last `Reset()`; `Reset()` clears current/live records and preserves peak high-water stats.
- For `PoolAllocator`, `ReportLeaks()` reports currently allocated pool blocks with their
  requested size/domain/debug label.
- For `ScratchAllocator`, `ReportLeaks()` reports allocations still live in the active scratch
  scope. A clean job or chunk callback exits with an empty report because `ScratchScope` restores
  the pre-callback mark.
- A leak is defined as: any allocation that remains un-`Free`d when `ReportLeaks()` /
  `Shutdown()` is explicitly called.
- **Destructor constraint (obeys `##Shutdown 规则` rule 1–2):** The destructor of
  `DefaultAllocator` (and all allocator subclasses) must be no-fail and no-throw. If
  allocations are still live at destruction time, the destructor may emit a log message or
  fire a debug assertion, but it must not return a `Result`, must not throw, and must not
  attempt recoverable error handling. The recoverable path is exclusively through the explicit
  `ReportLeaks()` / `Shutdown()` call made before destruction.

### §3.4 — OOM Policy (decision: Fatal, fixed for core allocators)

**Decision: keep Fatal — OOM from a core allocator is non-recoverable.**

Rationale: `default_allocator.cpp` already calls `Fatal("DefaultAllocator", "Allocate failed")`
on allocation failure (confirmed v0 behavior). B1 **fixes this as the explicit contract** for
core allocators rather than leaving it implicit:

- `DefaultAllocator::Allocate` OOM → `Fatal`. This is not a silent fallback; it is an explicit,
  documented, non-recoverable termination consistent with AGENTS non-negotiable rule 3
  ("do not hide failures with silent fallback") — a `Fatal` is the opposite of silent.
- Callers that require recoverable allocation (e.g., a resource loading path that must handle
  OOM gracefully) must not use `DefaultAllocator` for that purpose; they must use a separate
  allocator with an explicitly recoverable contract (to be defined in a later phase).
- `LinearAllocator` capacity overflow likewise terminates with `Fatal` under v0 behavior and
  this is preserved as the B1 contract for the frame allocator. Overflow indicates a budget
  misconfiguration, not a transient runtime condition.
- `ScratchAllocator` capacity overflow also terminates with `Fatal`. There is no default-allocator
  fallback; scratch capacity is a per-owner budget and overflow means the budget or lifetime
  contract is wrong. In the current runtime, scratch allocations are reported under
  `AllocationDomain::Frame` because B1 did not define a separate Scratch domain.

### §3.5 — debugName Lifetime Constraint

**Decision: require static-lifetime strings at call sites; no dangling `const char*` in allocation records.**

The existing `Allocate(size, alignment, const char* debugName)` signature accepts a raw pointer
but the v0 allocators discard it (confirmed `default_allocator.cpp:49`). B1 introduces
`AllocationDesc::debugName` as `std::string_view` alongside the new struct-based virtual API.
The constraint is:

- **B1 must not store a `std::string_view` (or raw `const char*`) that refers to a
  stack-allocated or temporary string inside any allocation record.** The record would outlive
  the local string, producing a dangling reference.
- **Permitted in B1:** pass a string literal (static storage duration) or a compile-time
  constant (e.g., `#Type` in `DUCT_NEW`). These have static lifetime and are safe to
  reference in a record.
- **Deferred to B5:** The `debugName` may be interned into a string-id via the B5 string-id
  system, replacing the raw pointer with a stable intern handle. Until B5 lands, B1 stores only a
  non-owning diagnostic view and therefore relies on the documented call-site contract: callers
  must pass static-lifetime text such as string literals or compile-time constants.
- `debugName` is a debug/diagnostic label only. It must not be used as a persistent identity,
  serialized to disk, or confused with `AllocationDomain` (the strongly-typed enum). Domain
  is for classification and aggregation; debugName is free text for human-readable diagnostics.

### §3.6 — Cross-References

- `identity-handles.md §序列化边界` rule 3: runtime metadata (record index, handle, cached
  state) must not be written to persistent formats. `AllocationDomain` and `debugName` are
  runtime-only diagnostic fields and must not appear in any persistent or serialized format.
- `02-core-foundation.md §Memory Contract` summarizes this contract and points here for the
  full rules.
- `03g-gpu-memory.md` owns GPU device memory. `GpuAdjacent` domain covers only CPU-side
  staging buffers that are about to be transferred; it does not extend into GPU heap management.

## EngineContext 借用规则

- `EngineContext` 只表达当前回调期间的服务借用关系，不拥有任何字段。
- Render path 可以在一次 `Tick()`、`BuildFrameGraph()`、`OnFramebufferResized()` 或 `Shutdown()` 调用内使用
  context 指针；不得把 `EngineContext*` 或其中的服务指针保存进 persistent state。
- 允许保存 runtime handles 或 cached references 的模块，必须同时声明其 owner registry 生命周期和失效策略。
- `EngineContext` 中缺失的服务必须通过 `ValidateRenderDeviceContext()` / `ValidateRenderingContext()` 或等价
  显式检查报错；不得 silent fallback 到半初始化状态。

## 反捷径约束

- 非 owning 指针、引用、`span`、frame-local allocator 内存、scratch allocator 内存不得逃逸到持久对象、序列化格式、跨 job 状态或跨帧缓存。
- Runtime handle 只能指向当前 owner registry 内的槽位；不得代表资产、场景实体或 GPU 对象的持久身份。
- Tool/importer 临时服务不得被 runtime 模块反向依赖。
- 关闭顺序不能依赖“析构碰巧按成员顺序执行”作为 public contract；跨模块 owner 必须在文档或 API 中声明。

## 被依赖

- `identity-handles.md` - handle 与 ID 的生命周期边界。
- `03a-rendering-rhi.md` / `03b-gpu-resource-bridge.md` - GPU resource lifetime 和 backend-private 边界。
- `05-infrastructure/12-application.md` - 当前最外层 runtime owner。
