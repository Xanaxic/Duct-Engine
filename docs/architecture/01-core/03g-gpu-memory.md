---
id: gpu-memory
layer: 2
title: GPU Memory
status: planned
group: renderer
cmake_targets: []
depends_on: [core, rendering-rhi, gpu-feature-profile]
depends_on_planned: [gpu-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L2: GPU Memory

## 职责

定义 GPU allocation domain、成熟 backend allocator 迁移目标、显存预算、OOM/pressure 策略、资源销毁延迟与 Frame Graph aliasing 的前置边界。

本文档只覆盖 GPU memory ownership，不覆盖 CPU allocator、资产流式策略或场景可见性策略。

## 依赖

- `03a-rendering-rhi.md` — 提供 buffer/texture 创建、memory usage hint 和 resource state。
- `03b-gpu-runtime.md` — 未来承载 GPU memory tracker 与上层驱逐信号。
- `gpu-feature-profile.md` — 提供 memory budget extension、heap 分类和 Tier 预算约束。

---

## 当前状态

| 范围 | 当前事实 |
|------|----------|
| Buffer memory | Vulkan buffer wrapper 通过 backend-private `vulkan::GpuAllocator` 申请/释放 VMA-backed allocation；`MemoryUsage` 映射到 DeviceLocal / DeviceLocalHostVisible / Upload / Readback domain。 |
| Texture memory | Vulkan texture wrapper 通过 `vulkan::GpuAllocator` 申请/释放 VMA-backed DeviceLocal allocation，并由 allocator 统一 bind。 |
| VMA | Vulkan production buffer/texture allocation 已接入 backend-private VMA wrapper；VMA header、target 与 allocation object 不进入 public RHI、`duct_gpu_runtime` 或更高层。 |
| D3D12MA | D3D12 backend 已拥有 backend-private `d3d12::GpuAllocator` wrapper，并在 D3D12 device setup 后初始化 D3D12MA allocator。wrapper 记录 debug name、size、domain、resource kind、creation serial、budget class、UMA/GPU upload/direct-write capability、GPU virtual-address setup capability、budget sampling 和 residency-risk diagnostics。D3D12MA headers/targets 只属于 `duct_rhi_d3d12` private implementation，不进入 public RHI、GPU Runtime、Vulkan 或更高层。 |
| Backing/placed seam | Public RHI 已定义 backend-neutral backing block、placed buffer/texture seam 与 `GetPlacedBufferRequirements` / `GetPlacedTextureRequirements` preflight query，并保留 RHI 作为唯一 native allocator owner；上层只能请求 RHI requirements、backing block 和 placed resource，不能直接持有或分配 native allocator object。Vulkan production backend 已通过 VMA backing allocation + aliasing buffer/image 支持该 seam，并用 Vulkan buffer/image memory requirements 返回 public `PlacedResourceRequirements`；D3D12 已通过 D3D12MA allocator setup/metadata 边界接通 public backing/placed buffer/texture path，并用 D3D12 allocation info 返回 requirements。`memoryCompatibilityMask` 是 backend-specific compatibility key：Vulkan 当前等于 native `memoryTypeBits`，D3D12 使用 domain/resource-family 私有 mask；上层必须 round-trip 并精确校验，不能解释为跨 backend heap index。两端都用 explicit validation 拒绝 incompatible backing/resource kind、alignment、size 或 memory compatibility contract。 |
| GPU Runtime ledger | `duct_gpu_runtime` 已定义 runtime-only allocation domain/usage/resource-kind vocabulary、generation-safe `GpuAllocationHandle`、`GpuAllocationDesc`、deterministic `GpuRuntimeLedgerSnapshot` 和 split `GpuRuntimeLeakReport`。该 ledger 只统计 runtime-controlled records（pool allocations、descriptor allocations、bindless slots、upload/readback tickets、staging/readback occupancy、transient suballocations），不 mirror 每个 committed RHI buffer/texture（只以 `committedRhiResourceMirrorCount` 与 `committedRhiMirrorBytes` 汇总镜像数与估算字节，单独成项，不与 runtime allocation 字节相加）。读数按 live/retiring、count/capacity/bytes 分项：allocation 计数区分 live 与 retiring；staging 分开标注 CPU 元数据记录数、容器容量与这些范围的 in-flight 逻辑字节，两类口径不能相加。 |
| Future allocation seams | Public RHI/GPU Runtime 已命名 RF-10.10 future seams：acceleration-structure 与 scratch memory domains/resource kinds、DeviceAddressable usage + buffer-device-address/GPU virtual-address capability、texture compression profile/block layout metadata、sparse/tiled binding 作为独立 allocation strategy、以及 defrag relocation record（backing block relocation + descriptor rebind required）。这些是 setup-time observable contracts；RT execution、live sparse binding、virtual texture streaming 和 live defrag execution 仍未实现。 |
| Budget/pressure diagnostics | Public RHI 拥有 backend-neutral `GpuMemoryBudgetSnapshot`、heap budget、pressure level 和 diagnostic record 类型。`Device::CaptureMemoryBudget()` 已把 Vulkan VMA heap budgets 与 D3D12MA `GetBudget` local/non-local sample 映射为 finalized public snapshot（`FinalizeBudgetSnapshot`/`EvaluateGpuMemoryPressure` 语义）；缺失能力或扩展返回 unsupported diagnostic 且 pressure 保持 Normal，不伪造零 budget。`duct_gpu_runtime` 可消费 deterministic fake budget provider，在无真实 GPU 时测试 pressure levels，并产出 memory budget、descriptor pool、upload staging ring pressure diagnostics；`duct_render_residency` 将 budget pressure 转成 owner-visible eviction request signal 和 candidate list，并在 residency 内实现有界淘汰策略（`ApplyMemoryPressure`，帧边界、budget 信号驱动、pin/滞回/批量）；forward 产品管线已在每帧入口（含 Normal）调用该 pass 以推进 last-use 时钟，但生产预算 provider 仍未接线，pressure 恒 Normal，产品路径暂不淘汰，淘汰计数也未进 frame sampling；生产 provider 接线与 transient budget 接真值属 R15.4b。 |
| RHI leak diagnostics | `Device::CaptureResourceLeakReport()` 分开报告 committed buffer/texture resource ledger 与 backing block ledger；记录 owner、handle kind、debug name、bytes、handle generation 和 late-destroy 标志。GPU Runtime 的 pool/descriptor/ticket/transient ledger 与 RHI committed/backing ledger 是两个独立报告，不能互相 mirror。 |
| Backend allocator diagnostics | `vulkan::GpuAllocator` 记录 live allocation count、live bytes、按 domain 聚合的 live bytes、budget class、VMA heap budget/usage 采样、非首选 heap placement diagnostic 和 pressure escalation；当 `VK_EXT_memory_budget` 可用时通过 VMA 采样 heap budget/usage，缺失时返回显式 unsupported diagnostic，不伪造 zero budget。`d3d12::GpuAllocator` 记录 D3D12MA metadata/budget capability、live allocation ledger 与 residency-risk placement diagnostics，并由 public D3D12 resource/backing/placed path 消费。两端 private sample 经 `Device::CaptureMemoryBudget()` 映射到公共 snapshot，backend-private budget 形状保持独立。 |
| Owner/reset contract | `vulkan::GpuAllocator::Reset()` 在存在 live allocations 时返回错误并保留 release path；对 valid allocation 的 `Release()` 若 allocator 已无 device，会记录错误并触发 debug assert，不会静默丢弃 token。 |
| Transient/aliasing | RF-11.2 已把 FrameGraph transient texture/buffer physicalization 接到 RHI placed-resource seam：`BuildPhysicalizationPlan` 查询真实 requirements，`duct_render_transient_runtime` 通过 concrete pipeline-owned `TransientResourcePool` 创建/复用 backing block 与 placed resources，并用 GPU Runtime ledger 绑定 submit/abort/retirement。AS/scratch native backing、packed transient budget/suballocation、async queue ownership 和 product debug UI 仍未完成。 |
| Upload staging | `duct_gpu_runtime` 已拥有 RF-10.6 固定容量 logical staging ring 合同：alignment、in-flight bytes、retire records、ring-full retry diagnostics、direct-write last-use retired gate、non-coherent flush/invalidate range 计算、padded rowPitch copy execution 和 resident ticket consume contract。当前物理上传仍是每次 upload 创建 RHI staging buffer、写入、同步 submit+wait 后释放；persistent mapped physical staging chunks / suballocation / flush-range reuse 仍未实现。logical ring 记录在同步完成证明或 retired GPU progress 后于完成/失败边界回收，不保留无范围的历史记录；未完成或未证完成的范围保持占用。 |

---

## 计划合约

### 1. Allocation Domains

| Domain | 用途 | Owner | 回收时机 |
|--------|------|-------|----------|
| DeviceLocal | 长生命周期 GPU-only buffer/texture | RHI / GPU Runtime registry | 显式销毁后延迟到 GPU retired。 |
| Upload | CPU-to-GPU logical staging ring accounting; physical persistent chunks deferred | GPU Runtime | ticket progress retired 后释放 logical occupancy；当前物理 RHI staging buffer 每次 upload 同步释放。 |
| Readback | GPU-to-CPU readback buffers | RHI / GPU Runtime | caller consumed + GPU retired 后复用。 |
| TransientFrame | Frame Graph 临时 render targets/buffers | Frame Graph compiler + GPU allocator | 单帧生命周期，retired 后可 alias/reuse。 |
| BackendPrivate | swapchain、backend scratch、driver-required objects | Vulkan/D3D12 backend | backend shutdown 或 swapchain rebuild。 |
| AccelerationStructure | BLAS/TLAS storage | RHI backend allocation owner + render residency record owner | 显式销毁后延迟到 GPU retired；compaction metadata 只记录可观测状态。 |
| AccelerationStructureScratch | AS build/update scratch buffer | RHI backend allocation owner + AS build owner | build/update work retired 后复用或释放。 |

### 2. Mature Backend Allocator 迁移目标

VMA 和 D3D12MA 是 backend-private allocator dependency，不进入 RHI public API。

- Public RHI 继续使用 `BufferDesc`、`TextureDesc`、`MemoryUsage` 等 backend-neutral 类型。
- Public RHI backing/placed APIs 只能使用 `BackingBlockHandle`、`PlacedResourceRequirements`、domain、coherency、budget class、alignment、offset 和 resource desc 等 backend-neutral values。
- FrameGraph/transient allocator 必须通过 `Device::GetPlacedBufferRequirements` /
  `GetPlacedTextureRequirements` 查询 size、alignment、mapping coherency 与 backend-specific
  memory compatibility，再创建 backing block 和 placed resource；不能读取 VMA/D3D12MA 私有对象，
  也不能从尺寸、domain 或全局 limits 猜测。
- Vulkan backend 将 `MemoryUsage` 和 domain 映射到 VMA usage、allocation flags 和 memory priority。
- D3D12 backend 将 `MemoryUsage` 和 domain 映射到 D3D12MA allocation desc、heap properties、resource flags 和 residency/debug metadata。
- 每个 allocation 必须记录 debug name、size、domain、heap type、resource handle、creation frame。
- Dedicated allocation 只用于 backend 判断为必要或显著收益的资源；默认走 pool/suballocation。
- Vulkan production path 必须通过 VMA-backed backend wrapper；raw `vkAllocateMemory` / `vkFreeMemory` allocation policy 只能存在于测试夹具、显式迁移代码或 third-party allocator 内部。
- D3D12 RF-complete production path 必须通过 D3D12MA-backed backend wrapper；手写 D3D12 heap/suballocation manager 只能存在于当前迁移实现或测试夹具，不能作为最终 allocator。
- 如果 VMA 或 D3D12MA 因 license/build/platform blocker 无法使用，必须先更新计划并获得维护者批准同级成熟替代方案；不得由执行者静默改成自研 allocator。

### 3. Budget 与 Pressure

GPU memory tracker 每帧或按节流周期采样 heap budget，并用
`rhi::GpuMemoryBudgetSnapshot` 表达 deterministic 或 backend-provided sample：

| Pressure | 条件 | 行为 |
|----------|------|------|
| Normal | 低于 warning threshold | 只记录 stats。 |
| Warning | 接近预算 | 发出协作式 eviction signal；上层可降低 mip/LOD。 |
| Critical | 接近硬预算或 allocation 失败风险高 | 发出 critical signal；Frame Graph transient budget 可收缩。 |
| OutOfBudget | allocation 失败或 usage 超过 budget | 创建 API 返回 `Result` 错误；不得创建占位资源。 |

L2 只发出 memory pressure/diagnostic/eviction-request signal，不选择也不执行资产卸载；
记录持有者 `render_residency::Manager` 在自身记录范围内执行有界淘汰策略
（`ApplyMemoryPressure`：帧边界、budget 信号驱动 LRU、pin/最短年龄/滞回/批量上限、
Material→Texture 级联，R15.4a）；forward 产品管线在每帧入口（含 Normal）调用该 pass，
Normal 下只推进 last-use 时钟、不淘汰。生产 budget provider 尚未接线，pressure 恒 Normal，
产品路径暂不淘汰，淘汰计数未进 frame sampling；资产 streaming 与可见性策略仍由
Resource/Scene/renderer 上层决定。生产预算接线与 transient budget 接真值属 R15.4b。
Descriptor pool、upload staging ring 和 backend non-preferred/residency-risk placement 都必须作为
diagnostic 可观测，不能作为静默成功隐藏。

Setup-time unsupported diagnostics 也属于 pressure/diagnostic surface：buffer-device-address/GPU
virtual-address、acceleration structure、texture compression、sparse/tiled binding 和 defrag
relocation capability 缺失必须在 `GpuRuntime::CaptureSetupDiagnostics()` 或等价 backend setup
诊断中可见，不能通过默认资源、placed-resource fallback 或静默禁用隐藏。

### 4. Destroy 与 GPU Retirement

GPU resource CPU-side destroy 不得立即释放仍可能被 GPU 使用的 memory。

- 每个待释放 allocation 记录 retire fence/timeline value。
- GPU retired 后，allocator 才能释放或复用 memory。
- Staging ring logical occupancy 复用同样必须等对应 `GpuRetirementToken` retired；ring full 默认返回包含
  capacity、in-flight bytes、requested bytes 和 retry progress 的诊断，不允许 worker thread
  等 GPU retirement，也不允许静默增长。范围获得完成证明（同步 copy 或 retired progress）后在完成/失败
  边界回收对应记录，历史记录不随累计上传次数增长；当前物理 staging buffer 是同步 per-upload fallback；真正
  persistent mapped chunk reuse 仍是后续 RF-10.x 工作。
- swapchain resize、texture reload、bindless slot recycle 都必须走相同退休规则。
- `WaitIdle()` 可作为 shutdown 或少数 resize/debug 路径的强同步手段，不能作为常规资源生命周期策略。

### 5. Frame Graph Aliasing 前置条件

RF-11.2 texture/buffer physical aliasing 已满足并启用以下基础条件：

- transient resource lifetime analysis。
- resource hazard/barrier model。
- allocator 支持 alignment、heap compatibility、aliasing metadata。
- pass 编译结果能证明 aliased resources 生命周期不重叠。
- alias transition 产生明确 barrier，并由 sync contract 验证。

后续 packed transient allocator、budget 收缩、AS/scratch physicalization、queue ownership transfer
和多队列 timeline 精度仍必须继续沿用这些前置条件，不能用 size-only pool key、magic heap
选择或默认资源替代。

---

## 反捷径约束

- 不得在没有 budget/tracking 的情况下继续把 raw allocation 扩展成长期资源管理方案。
- 不得把 raw `vkAllocateMemory` / `vkFreeMemory` 路径包装成 Vulkan production allocator 完成态；Vulkan 最终 production allocator 必须是 VMA-backed。
- 不得把手写 D3D12 heap/suballocation manager 包装成 D3D12 production allocator 完成态；D3D12 最终 production allocator 必须是 D3D12MA-backed 或维护者明确批准的同级成熟 allocator。
- 不得让 VMA/D3D12MA handle、header 或 backend allocation object 泄漏到 public RHI、FrameGraph、render asset、scene renderer、application/editor/runtime-facing contract。
- 不得让 GPU runtime、render residency、GPU upload 或 render assets 绕过 RHI 直接分配/绑定 native memory；backing block/placed resource 只能由 RHI backend 拥有和实现。
- 不得在资源 destroy 时直接释放 GPU memory，除非已证明 GPU 不可能再访问。
- 不得在仍有 live allocation 时 reset allocator，或在 allocator device 已失效后把 valid allocation 静默标记为 released。
- 不得让 L2 allocator 直接卸载资产或理解 `AssetId`；驱逐只能通过信号交给上层。
- 不得把 sparse/tiled binding 表达成 placed-resource variant；它是独立 future allocation strategy，
  当前只允许 shape 与 setup-time unsupported diagnostics。
- 不得使用 `DeviceAddressable` usage，除非 backend feature profile 明确报告
  buffer-device-address/GPU virtual-address capability。
- 不得把 acceleration-structure residency 简化为普通 buffer cache；BLAS/TLAS、scratch、
  compaction/readback metadata 必须在 typed residency record 中可区分。
- 不得执行 backing-block defrag relocation，除非 descriptor rebind 和 handle generation 更新有
  显式 relocation record 与 backend support。
- 不得启用 Frame Graph aliasing，直到 hazard model、lifetime analysis 和 allocator metadata 同时存在。
- 不得用 `WaitIdle()` 作为常规 streaming/upload/destruction 的同步方案。

---

## 被依赖

- `03b-gpu-runtime.md` — 上传、descriptor、bindless、pipeline cache 都依赖统一 retirement 与 budget。
- `03h-frame-resources-sync.md` — frame resources 的复用条件依赖本 memory retirement 规则。
- `03c-rendering-scene.md` — render target、GBuffer、shadow atlas、streamed mesh/texture memory 依赖本合约。
- `06-resource.md` — 上层资源 streaming/eviction 监听 memory pressure，但不反向进入 L2。
