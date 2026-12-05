---
id: frame-resources-sync
layer: 2
title: Frame Resources And Sync
status: planned
group: renderer
cmake_targets: []
depends_on: [core, rendering-rhi, gpu-feature-profile]
depends_on_planned: [descriptor-bindless, gpu-memory, gpu-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L2: Frame Resources And Sync

## 职责

定义 frame-in-flight 资源、command pool/buffer 复用、descriptor reset、upload chunk retirement、fence/timeline
同步和 RHI v3 presentation-batch 生命周期。

本文档关注 GPU/CPU 同步边界，不定义具体渲染 pass 或场景调度。

## 依赖

- `03a-rendering-rhi.md` — 提供 presentation target/batch、command list 与 synchronization2 backend。
- `03e-descriptor-bindless.md` — frame descriptor pool reset 与 bindless slot recycle 需要 retirement。
- `03g-gpu-memory.md` — frame-local memory 与 delayed destroy 依赖统一 GPU retirement。
- `gpu-feature-profile.md` — Vulkan 1.3 timeline semaphore/synchronization2 为目标同步模型。

---

## 当前状态

| 范围 | 当前事实 |
|------|----------|
| Frames in flight | Vulkan 的 device-global frame ring 由 `VulkanFrameExecutor` 创建并唯一推进；初次 device 创建仍把请求数 clamp 到 primary swapchain 实际 image count，但 swapchain recreation 冻结已协商的 device slot 数，不再重建或重置 device ring。D3D12 同样由 `D3D12FrameExecutor` 持有并推进 device-level allocator/fence slots；backend-private presentation target 不拥有第二套 device frame cursor。 |
| Per-frame resources | Vulkan 每个 device frame slot 的 `DeviceFrameData` 只含 command pool 与 primary command buffer；frame executor 在复用 slot 前结清其 Graphics 点及实际提交的附加批次。每个 presentation target 另按 device slot 持有 image-available semaphore、按 acquired native image 持有 render-finished semaphore。每个 D3D12 target 只拥有 DXGI swapchain、target RTV heap/backbuffers、extent/present mode 与 pending resize；device/queue/per-frame allocator/fence ring 仍由 device 与 frame executor 持有。target 不拥有第二套 command/fence ring，也不执行 queue wait/drain。 |
| Submit/present | `BeginPresentationBatch()` 为 ordered request set 建立一个 device frame。纯 Graphics 帧使用原有 command list 与一次呈现提交；混合帧先录完各批，再按 DAG 提交，只有最终 Graphics 列表提交呈现；每个 acquired target 独立产生 `PresentedTarget`、`NotPresentedTarget` 或 `FailedPresentationTarget`。D3D12 的 common fence signal 排在本批所有 `Present` 之后，使 frame/resource/target completion 使用同一 post-present frontier；Vulkan 的 graphics progress 与 WSI completion 仍是两道独立 gate。outer `Err` 只表示确定未提交；提交后无法安全跟踪必须返回 terminal untrackable outcome。Vulkan `VK_SUBOPTIMAL_KHR` 是 Presented + deferred recreate；out-of-date/surface-lost 不冒充 Presented。D3D12 只有 `S_OK` 是 Presented。 |
| Queue timelines | 每条实际工作通道有自己的 Vulkan timeline semaphore 或 D3D12 fence。Vulkan 以独立队列族为准；D3D12 硬件设备使用 DIRECT / COMPUTE / COPY。没有独立通道或强制单队列时，逻辑类别映射到同一个 Graphics 通道和值序列。WSI 仍使用各目标原有的二值同步。 |
| GPU progress seam | `QueuePoint` 是特定设备代际、实际通道上的提交回执；`GpuRetirementToken` 保留所有用到的通道前沿。旧 `GpuProgressValue` 只表示 Graphics。空前沿表示没有 GPU 使用，不能证明已录制对象可销毁。`IssueCompletedRetirementToken()` 只用于已经完成的安全点，活动录制与未退休提交都不能伪造完成证明。 |
| Presentation retirement | `PresentationRetirementTracker` 已接入 Vulkan/D3D12 target release，并同时承载 Vulkan retired swapchain generation：opaque retirement id 把 GPU completion 与 WSI/present completion 拆成两个 gate。never-present 可同步满足 WSI；pollable completion 必须匹配 opaque identity；fallback shared queue drain 只能由显式 `AllowPresentQueueDrain` safe point 满足。`PollOnly` 只报告 drain required，不阻塞、不伪造完成。queue 有固定 budget；backend 在 irreversible transition 前先 reserve，target/generation payload storage 也预分配到同一上限，ready resource 在 native destroy acknowledge 前不出队。Application shutdown 先 release primary，再在无 active batch 的 safe point service/验证 ticket，最后销毁 device/window。 |
| GPU Runtime upload and readback | The render owner allocates and writes staging spans in the persistent ring. Forward declares imported ring slices, destinations and real consuming reads. A single reservation is read by one actual queue. Copy progress is settled at its own submission; an interrupted frame retains submitted slices and candidate progress but does not publish an incomplete image. Imported-only graphs settle once. Readback leases and non-coherent flush/invalidate rules remain separate. |
| Transient copy | `CopyBuffer` / `CopyBufferToTexture` 使用 transient command buffer + transient fence，并同步等待完成。 |
| Frame pools | Graphics frame slot 保留已有 WSI 周期；独立通道的命令池凭各自回执复用。运行时暂存环、读回、索引材质版本与延迟销毁等待各自记录的整个前沿。Transient slot 等待 Graphics 交还及该次提交的其他通道完成。没有辅助工作时不创建空提交，也不操作辅助 query pool。 |
| D3D12 command submit slice | 当前 public D3D12 backend 使用 per-frame command allocator/fence slot 与 N 个 backend-private target owner 执行 command-list recording、barrier、render pass、bind/draw、one-submit/multi-present。`maxFramesInFlight = 0` 归一为 1，超过 D3D12 flip-model 上限 8 时返回显式 `InvalidData`。`SubmitAndPresent()` 在 `ExecuteCommandLists()` 与本批所有 native `Present` 之后 signal 并记录当前 slot fence；该 post-present common progress 同时驱动 submitted resource last-use 与 target resize readiness。signal 或任何提交后 tracking 失败说明 GPU/WSI work 已发生但 lifetime 无法安全追踪，sticky device lost 并返回 terminal untrackable outcome。target-local Present status 不影响同批其他 target；pending resize 在 target progress 未完成时只返回该 target `NotReady`，不会等待 device。下一次 batch 复用该 slot 时才等待。HRESULT/Win32 failure 保留 native domain/value；重入、无 active batch 的 submit、foreign/stale batch、非 executable/current-frame command list 统一为 `InvalidState`。显式 `WaitIdle()`、teardown 与获批 retirement drain safe point 保留全队列 flush；正常 resize 不再 flush。 |

---

## FrameResourceContext v3 公共合约

`FrameResourceContext` 是 RHI 公共接口暴露的帧资源值，定义于 `engine/rendering/rhi/rhi_presentation.h`。

```
struct FrameResourceContext {
    std::uint32_t frameSlot      = 0;  // 当前 frames-in-flight 环形索引 [0, framesInFlight)
    std::uint32_t framesInFlight = 0;  // 总 frame slot 数（设备创建时协商）
    std::uint64_t frameSerial    = 0;  // 单调递增帧计数，每次 Active batch 成功建立后自增
};
```

**生命周期合约：**

| 状态 | `GetFrameResourceContext()` 结果 |
|------|----------------------------------|
| `PresentationBatchActive` 建立后 | `Result<FrameResourceContext>::Ok(...)`，且与 Active outcome 内的值相同 |
| `SubmitAndPresent()` 之后 | `Result<FrameResourceContext>::Err(...)` |
| `AbortPresentationBatch()` 之后 | `Result<FrameResourceContext>::Err(...)` |
| Inactive / 没有 live batch 时 | `Result<FrameResourceContext>::Err(...)` |

**设计约束：**

- `FrameResourceContext` 只含 plain values，**不含任何 Vulkan 类型**，不泄漏 `VkDevice`、`VkCommandBuffer` 等 backend 内部句柄。
- 上层消费方（如 imgui_backend）使用 `frameSlot` 索引其自管理的 per-slot 资源（缓冲区、bind group 等），无需读取 backend 私有状态。
- `frameSerial` 单调递增，从 1 开始，只标识成功建立的 RHI Active batch；`frameSlot` 是 slot 轮转的唯一
  authority，调用方不得用 serial 取模推导 slot。
- backend 不得因 `GetFrameResourceContext()` 产生额外同步原语或 GPU wait。
- product `FrameLifecycle` serial 记录每次 product-frame attempt，包含最终进入
  `PresentationBatchInactive` 的 attempt；RHI serial 只记录 Active batch，因此两者可合法分叉。Application
  以 lifecycle serial 为上层 identity，并由 `RhiFrameRetirementWaiter` 显式映射到真实 RHI context；绑定时
  仍要求 frame slot 与 frames-in-flight 完全一致。

**frame-slot 所有权规则：**

- frame slot（`currentFrameSlot_`）由 backend 独占管理；上层只能通过 `FrameResourceContext::frameSlot` 读取其当前值。
- 上层必须在收到 `PresentationBatchActive` 后、在 `SubmitAndPresent()`/`AbortPresentationBatch()` 之前查询上下文；查询返回的 `FrameResourceContext` 在此 batch 内保持稳定。
- 每个已返回的 Active batch 在提交或中止后均推进一个 backend frame slot；Inactive batch 不推进。
  中止只丢弃本次未提交录制，不把该 slot 伪报为 GPU 已提交或已完成。
- 上层不得把 `frameSlot` 用于跨帧的跨帧资源推进逻辑（slot 轮转由 backend 在 `AdvanceFrameSlot()` 中执行）。

**不适用情形：**

- `FrameResourceContext` 不提供 barrier 信息、render-finished semaphore 或 image index；这些仍属 backend 内部细节。
- 不得用于 transient resource allocation 生命周期（transient 资源由 Frame Graph 管理，不依赖 frame slot 索引）。

---

## 计划合约

### 1. Frame Slot 内容

每个 frame-in-flight slot 至少拥有：

| 资源 | 生命周期 | 复用条件 |
|------|----------|----------|
| Command pool/buffers | frame slot 常驻 | 对应 frame retired 后 reset。 |
| Dynamic uniform/storage ring slices | frame-local | 对应 frame timeline value retired 后复用。 |
| Frame bind group pool / descriptor storage | frame-local | 对应 frame retired 后 reset pool。 |
| Upload chunks used by frame | frame-local or streaming-local | copy queue/graphics queue timeline retired 后复用。 |
| Deferred destruction queue | 跨帧 | destroy retire value reached 后释放。 |
| Debug labels/timestamp queries | frame-local | query results consumed + retired 后 reset。 |

Frame-local 指针、bind group、mapped slice 和 command list 都不能跨 frame slot 保存。

### 2. Fence 与 Timeline 模型

同一设备代际内，合并前沿时逐通道取最大值；只有每个所需值都已达到，资源才可回收。
Standalone 列表提交只接受已经提交的 QueuePoint 依赖，异队列等待由 GPU 执行；同一实际通道依靠自身顺序，不等待自己的 timeline。
跨列表录制依赖用 `ExpectBatchEntryStates` 声明。`SubmitQueueBatch` 按执行顺序校验：同批前序列表
已建立的终态优先，否则读取已提交状态。两后端均在原生提交成功后发布终态；校验拒绝或原生提交失败
不改变已提交的资源状态记录。
提交后无法生成可信回执时，返回终止结果并禁止资源复用。设备丢失不是“全部完成”。

没有独立批次时，FrameGraph 走原 Graphics 列表；有独立批次时按实际通道录制并提交编译后的依赖，
最后由 Graphics 呈现。辅助批已提交而呈现中止时，仅按真实提交前缀结算。压力驱逐与回滚分别使用已提交前沿
和已完成证明，不把二者混用。

GPU 时间戳池与实际通道绑定。只有记录 resolve 的可追踪提交可以产生读回结果；即使 Graphics 中止，已提交
的 Copy query range 也必须等该 Copy 点退休。Vulkan Copy 有效位非零且开启 host query reset 时才计时，
在提交前从主机复位；D3D12 Copy 需要专用时间戳 heap 能力。计时不支持时不改队列路由。

Profiler 原 Graphics 帧耗时和未归属耗时只统计呈现列表。辅助批按通道报告耗时；所有参与批次校准后才报告
覆盖时间并集、以及扣除校准不确定度后可确认的重叠。设置 `DUCT_GPU_TIMING_CSV` 时原 CSV 不变，
实际多队列帧另写同名路径后缀 `.queues.csv`，未测量字段留空。

### 3. Frame 生命周期

1. `BeginPresentationBatch(requests)` 先验证 ordered unique target set 与 primary pacing invariant。
2. backend 轮询/recreate target-local WSI state并 acquire 每个 request。
3. 没有任何 target acquired 时返回 `PresentationBatchInactive`；不创建 command frame，也不需要 abort。
   上层取消本次 lifecycle attempt，但不推进其 resource-slot cursor；attempt serial 保持单调且允许与
   RHI Active-batch serial 分叉。
4. 至少一个 target acquired 时等待并 reset 唯一 device frame slot，返回 `PresentationBatchActive`。
5. caller 使用 Active outcome 的 `FrameResourceContext` 与 acquired target facts 构建/录制 FrameGraph。
6. 录制失败必须恰好一次 `AbortPresentationBatch(std::move(batch))`，恢复 frame slot/target sync owner。
7. `SubmitAndPresent()` 一次 submit 并按 request/acquire 顺序产生 target-local present facts；所有
   acquired targets 必须恰好各有一个 outcome。D3D12 在所有 `Present` 后 signal common progress；
   Vulkan 保持 graphics progress 与 WSI completion 两道证据。
8. common progress 驱动 frame-local resource/deferred destruction retirement；target release 另等待 WSI
   completion，不能把 GPU-complete 与 presentation-complete 压成一个 bool。
9. device frame index 只由 frame executor 推进；presentation target 不拥有第二套 cursor。

当前 fence-based RHI v3 status 策略：

- Vulkan acquire/present 返回 `VK_SUBOPTIMAL_KHR` 时，当前 target 可进入 Presented，同时标记下个 batch
  recreate；acquire out-of-date/not-ready/timeout/surface-lost 进入 typed unavailable/failed fact，不创建虚假
  acquired image。
- submit 已成功后 Vulkan present 的 out-of-date/surface-lost 进入 `NotPresentedTarget`；per-swapchain
  `pResults` 是 target-local authority，overall aggregate 只作 batch/native-call诊断，不能覆盖每个 target。
- `vkQueueSubmit2` 在 fence 交给 GPU 前失败时，backend 必须把该 frame slot 的 in-flight
  fence 恢复为 signaled 状态，并显式返回/记录原始 submit 错误。
- D3D12 command submit 在 `ExecuteCommandLists()` 成功返回后依次处理每个 target 的 native Present
  结果，再向创建 swapchain 时使用的同一 direct queue signal common fence。这样 fence completion
  才能作为 `ResizeBuffers` 释放旧 backbuffer 的合法 frontier；呈现失败仍不能丢弃 GPU work 已提交
  这一事实。只有 `S_OK` 更新该 target 的 back-buffer index 并成为 Presented；
  occluded/still-drawing/unknown success/failure 分开。
- 如果 D3D12 `ExecuteCommandLists()` 已成功但 frame fence signal 失败，backend 必须把 device
  标记为 lost；此时 command allocator 复用安全性无法证明，不允许继续走普通 recover 路径。任何其他
  提交后 tracking/outcome invariant failure 也必须转为 terminal untrackable，不得返回普通 pre-submit Err。

### 4. Upload 与 WaitingForGpuUpload

上传票据、逻辑驻留和物理回收回答三个不同的问题：

| 边界 | 保证 |
|------|------|
| 准备 | 普通帧把获准的条带写入 staging ring；每份 reservation 只有一个实际读取队列。未完成的候选不替换当前图。 |
| GPU 首读 | 最后一条 copy 和完整候选的首读可在同一张图，靠 barrier 与必要的跨队列 wait 排序，不要求 CPU 等 copy 退休。 |
| 持久发布 | 收到对应 native submit 回执后才推进持久游标或发布完整版本。若只有 Copy 提交，保留它的进度与占用；未提交段回滚，半成品不发布。 |
| 物理回收 | 票据等待 GPU 完成，环段按读取它的提交点回收；旧图及其 descriptor 版本按各自最后使用前沿退休。 |

显式冷预载、离线或工具上传可在活动帧之外走同步批次，以实际完成证明发布。
Direct-write 到 `DeviceLocalHostVisible` 资源只有在初始 upload 或目标 subrange 的 last-use progress 已 retired 时才能发布 `Resident`；未 retired 的 resident subrange 必须走 `StagingCopy` 或 per-frame/ring-buffered update 语义。非 coherent mapped upload/readback 必须按 `DeviceLimits::nonCoherentAtomSize` 计算 flush/invalidate range。

### 5. Barrier 与 Queue Ownership

- synchronization2 helper 可以保留为 backend-private；public docs/API 只描述 RHI resource states。
- 跨队列 usage 由 FrameGraph 生成 release/acquire 和首次读者等待；跨帧导入消费生产者的真实回执。同队列折叠时不发空的等待或交接。
- Forward 光簇可把主机 staging 拷贝和光簇构建录进同一条独立 Compute 列表。Graphics 在实际首读前等待：有 Froxel 时在注入前，否则在首个读取光簇的着色 pass 前。最后一次 Graphics 读取提交后，持久光簇表才能凭该回执交回 Compute。`uniforms`、staging、光簇表和计时范围按已提交前缀退休，不跟随后续未提交列表回滚。
- 光簇默认仍在 Graphics：当前分桶实测未证明异步路径能降低整帧耗时。独立 Compute 路由仅供显式校准且需要实际局部灯和可并行的阴影/深度工作；无局部灯时不派发光簇工作。
- 手写/local barrier 只能用于 v0 RHI helper 和测试路径；进入 Frame Graph 后应由 compiler 统一生成。

---

## 反捷径约束

- 不得让 command list、frame bind group、dynamic UBO slice 或 upload chunk 跨 frame 保存。
- 不得用 `WaitIdle()` 解决常规 frame-resource 复用、upload retirement 或 descriptor recycle。
- D3D12 submit/present 不得在每个 `SubmitAndPresent()` 末尾直接全队列 `WaitForGpu()`；常规复用只能等待当前 frame slot 的 recorded fence。
- 不得把候选上传请求当作已发布资源，也不得改写仍被旧帧引用的物理描述符版本。允许有依赖的同图首读，不等于允许提前回收。
- 按现有真实 QueuePoint/frontier 表述已兑现的生命周期与计时，不能将其扩写为尚未接入的异步消费者或任意资源类别的完整支持。
- 异步通道仅用于声明了读写、交接和退休责任的产品工作；无独立队列时保留完整的 Graphics 折叠路径。

---

## 被依赖

- `03b-gpu-runtime.md` — upload queue、descriptor allocator、pipeline destruction 都依赖 frame retirement。
- `03d-gpu-upload.md` — CPU resource 到 GPU buffer/texture 上传需要 `WaitingForGpuUpload` 与 retirement。
- `03c-rendering-scene.md` — scene renderer 的 per-frame constants、render targets 和 material bind groups 依赖本合约。
- `28-testing.md` / future `testing-gates.md` — GPU/window tests 需要验证 resize、abort frame、upload retirement 和 frame reuse。
