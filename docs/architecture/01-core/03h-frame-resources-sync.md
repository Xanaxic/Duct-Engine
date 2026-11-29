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
| Per-frame resources | Vulkan 每个 device frame slot 的 `DeviceFrameData` 只含 command pool、primary command buffer 与 submission fence；每个 presentation target 另按 device slot 持有 image-available semaphore、按 acquired native image 持有 render-finished semaphore。每个 D3D12 target 只拥有 DXGI swapchain、target RTV heap/backbuffers、extent/present mode 与 pending resize；device/queue/per-frame allocator/fence ring 仍由 device 与 frame executor 持有。target 不拥有第二套 command/fence ring，也不执行 queue wait/drain。 |
| Submit/present | `BeginPresentationBatch()` 为 ordered request set 建立一个 device frame。Active batch 使用一个 command list、一次 graphics submit 和一个 common progress；每个 acquired target 独立产生 `PresentedTarget`、`NotPresentedTarget` 或 `FailedPresentationTarget`。D3D12 的 common fence signal 排在本批所有 `Present` 之后，使 frame/resource/target completion 使用同一 post-present frontier；Vulkan 的 graphics progress 与 WSI completion 仍是两道独立 gate。outer `Err` 只表示确定未提交；提交后无法安全跟踪必须返回 terminal untrackable outcome。Vulkan `VK_SUBOPTIMAL_KHR` 是 Presented + deferred recreate；out-of-date/surface-lost 不冒充 Presented。D3D12 只有 `S_OK` 是 Presented。 |
| Timeline semaphore | feature profile 要求 Vulkan 1.3 timeline，但当前 frame lifecycle 仍以 fences/binary semaphores 为主。 |
| GPU progress seam | Public RHI 已暴露 backend-neutral `GpuProgressValue` 与 `GpuRetirementToken`。当前 Vulkan/D3D12 将其桥接到 frame-slot fence progress：值单调递增/前进，但粒度仍是 frame/fence，不是完整多队列 timeline semaphore retirement。`IssueCompletedRetirementToken()` 只可用于 device-idle、已同步等待的 copy 路径或 test fake；backend/mock 必须在 Active presentation batch 到 submit/abort 之间拒绝它，避免 CPU command recording 已引用资源但尚无 submit/fence progress 的 hazard。 |
| Presentation retirement | `PresentationRetirementTracker` 已接入 Vulkan/D3D12 target release，并同时承载 Vulkan retired swapchain generation：opaque retirement id 把 GPU completion 与 WSI/present completion 拆成两个 gate。never-present 可同步满足 WSI；pollable completion 必须匹配 opaque identity；fallback shared queue drain 只能由显式 `AllowPresentQueueDrain` safe point 满足。`PollOnly` 只报告 drain required，不阻塞、不伪造完成。queue 有固定 budget；backend 在 irreversible transition 前先 reserve，target/generation payload storage 也预分配到同一上限，ready resource 在 native destroy acknowledge 前不出队。Application shutdown 先 release primary，再在无 active batch 的 safe point service/验证 ticket，最后销毁 device/window。 |
| GPU Runtime ticket seam | `duct_gpu_runtime` 已实现 backend-neutral upload/readback ticket records：worker-safe staging/enqueue、render-owner-only submitted advancement、GPU progress retirement、illegal transition rejection、fixed-capacity logical staging ring allocation/retry diagnostics、direct-write last-use retired gate、RHI device-limit driven non-coherent flush/invalidate ranges、queue-family ownership-transfer fields，以及 readback mapping lease lifetime。它不提交 GPU copy command，也不实现 backend copy queue execution；当前物理 upload path 仍由 per-upload synchronous RHI staging buffer/copy/wait 承担。 |
| Transient copy | `CopyBuffer` / `CopyBufferToTexture` 使用 transient command buffer + transient fence，并同步等待完成。 |
| Frame pools | 当前已有基于 per-frame fence 的最小 deferred destruction queue（buffer / texture / sampler）；submit 失败且 fence 未交给 GPU 时会恢复 signaled fence，避免帧槽卡死；`duct_gpu_runtime` 拥有独立 upload staging ring accounting 合同；但仍没有 per-frame descriptor reset、dynamic UBO ring、physical persistent upload ring 或 backend-executed async copy queue。 |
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

目标模型：

- Binary semaphores 只用于 swapchain acquire/present 兼容路径。
- Timeline semaphore 是 GPU progress 的统一单调计数。
- 每次 submit 分配一个 signal value；frame slot、upload chunk、descriptor reset、deferred destroy 都记录该 value。
- CPU 只在需要复用资源或限制 frames-in-flight 时等待 timeline/fence。

当前两后端以实际提交的 Graphics progress 退休。压力驱逐取同一次已提交前沿，
不会申请一个假定已完成的 token，也不会阻塞队列；记录中的未提交材质表引用仍然 pin。
FrameGraph 只从本次取得的已退休槽回收失配的临时缓存，经既有 safe point 销毁，
退休通知本身不发出 RHI destroy。用于创建失败回滚的完成证明维持独立。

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

上传资源需要明确中间状态：

| 状态 | 含义 |
|------|------|
| Staged | CPU 数据已写入 upload chunk，但 copy command 未提交。 |
| Submitted | copy command 已提交并记录 timeline value。 |
| WaitingForGpuUpload | GPU copy 尚未 retired；资源不可作为 shader-readable resident resource。 |
| Resident | upload timeline retired，descriptor/bindless slot 可以指向最终资源。 |
| Failed | upload 或 barrier 失败；上层收到 `Result` 错误。 |

禁止在 upload 未 retired 时把资源标为 resident 或写入长期 bindless slot。
Direct-write 到 `DeviceLocalHostVisible` 资源只有在初始 upload 或目标 subrange 的 last-use progress 已 retired 时才能发布 `Resident`；未 retired 的 resident subrange 必须走 `StagingCopy` 或 per-frame/ring-buffered update 语义。非 coherent mapped upload/readback 必须按 `DeviceLimits::nonCoherentAtomSize` 计算 flush/invalidate range。

### 5. Barrier 与 Queue Ownership

- synchronization2 helper 可以保留为 backend-private；public docs/API 只描述 RHI resource states。
- Queue ownership transfer 字段已存在于 upload ticket contract；执行可保持 single-queue copy，直到 Frame Graph compiler 或 upload scheduler 统一产生 release/acquire 并由 backend 消费。
- 手写/local barrier 只能用于 v0 RHI helper 和测试路径；进入 Frame Graph 后应由 compiler 统一生成。

---

## 反捷径约束

- 不得让 command list、frame bind group、dynamic UBO slice 或 upload chunk 跨 frame 保存。
- 不得用 `WaitIdle()` 解决常规 frame-resource 复用、upload retirement 或 descriptor recycle。
- D3D12 submit/present 不得在每个 `SubmitAndPresent()` 末尾直接全队列 `WaitForGpu()`；常规复用只能等待当前 frame slot 的 recorded fence。
- 不得在 upload copy 尚未 retired 时更新 bindless slot 为可采样资源。
- 不得把当前 fence-based path 描述为完整 timeline model；timeline 是计划目标。
- 不得启用 async transfer/compute queue，直到 queue ownership、timeline waits 和 barrier generation 有统一模型。

---

## 被依赖

- `03b-gpu-runtime.md` — upload queue、descriptor allocator、pipeline destruction 都依赖 frame retirement。
- `03d-gpu-upload.md` — CPU resource 到 GPU buffer/texture 上传需要 `WaitingForGpuUpload` 与 retirement。
- `03c-rendering-scene.md` — scene renderer 的 per-frame constants、render targets 和 material bind groups 依赖本合约。
- `28-testing.md` / future `testing-gates.md` — GPU/window tests 需要验证 resize、abort frame、upload retirement 和 frame reuse。
