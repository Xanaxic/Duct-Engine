---
id: frame-resources-sync
layer: 2
title: Frame Resources And Sync
status: planned
group: renderer
cmake_targets: []
depends_on: [core, rendering-rhi, gpu-feature-profile]
depends_on_planned: [descriptor-bindless, gpu-memory, gpu-resource-bridge]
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
同步和 swapchain frame 生命周期。

本文档关注 GPU/CPU 同步边界，不定义具体渲染 pass 或场景调度。

## 依赖

- `03a-rendering-rhi.md` — 提供 frame begin/submit/present、command list 与 synchronization2 backend。
- `03e-descriptor-bindless.md` — frame descriptor pool reset 与 bindless slot recycle 需要 retirement。
- `03g-gpu-memory.md` — frame-local memory 与 delayed destroy 依赖统一 GPU retirement。
- `gpu-feature-profile.md` — Vulkan 1.3 timeline semaphore/synchronization2 为目标同步模型。

---

## 当前状态

| 范围 | 当前事实 |
|------|----------|
| Frames in flight | swapchain 创建 per-frame `VulkanFrameData`；默认请求 `maxFramesInFlight = 2`，实际 frame slot 数会 clamp 到 swapchain 实际 image count，避免 frame slot 数超过 backbuffer 数。 |
| Per-frame resources | 每个 frame slot 有 command pool、primary command buffer、image-available semaphore、in-flight fence；每个 swapchain image 另有独立的 render-finished semaphore。frame slot 只按 frame index 取 fence/command pool，render-finished semaphore 只按 acquired image index 取用。 |
| Submit/present | 当前使用 fence 等待 frame slot，binary semaphores 做 acquire/present，同步提交使用 synchronization2；`VK_SUBOPTIMAL_KHR` 允许当前帧继续并在下一帧边界重建 swapchain，`VK_ERROR_OUT_OF_DATE_KHR` 请求重建。 |
| Timeline semaphore | feature profile 要求 Vulkan 1.3 timeline，但当前 frame lifecycle 仍以 fences/binary semaphores 为主。 |
| Transient copy | `CopyBuffer` / `CopyBufferToTexture` 使用 transient command buffer + transient fence，并同步等待完成。 |
| Frame pools | 当前已有基于 per-frame fence 的最小 deferred destruction queue（buffer / texture / sampler）；submit 失败且 fence 未交给 GPU 时会恢复 signaled fence，避免帧槽卡死；但仍没有 per-frame descriptor reset、dynamic UBO ring 或 upload chunk ring。 |

---

## 计划合约

### 1. Frame Slot 内容

每个 frame-in-flight slot 至少拥有：

| 资源 | 生命周期 | 复用条件 |
|------|----------|----------|
| Command pool/buffers | frame slot 常驻 | 对应 frame retired 后 reset。 |
| Dynamic uniform/storage ring slices | frame-local | 对应 frame timeline value retired 后复用。 |
| Frame descriptor pool | frame-local | 对应 frame retired 后 reset pool。 |
| Upload chunks used by frame | frame-local or streaming-local | copy queue/graphics queue timeline retired 后复用。 |
| Deferred destruction queue | 跨帧 | destroy retire value reached 后释放。 |
| Debug labels/timestamp queries | frame-local | query results consumed + retired 后 reset。 |

Frame-local 指针、descriptor set、mapped slice 和 command list 都不能跨 frame slot 保存。

### 2. Fence 与 Timeline 模型

目标模型：

- Binary semaphores 只用于 swapchain acquire/present 兼容路径。
- Timeline semaphore 是 GPU progress 的统一单调计数。
- 每次 submit 分配一个 signal value；frame slot、upload chunk、descriptor reset、deferred destroy 都记录该 value。
- CPU 只在需要复用资源或限制 frames-in-flight 时等待 timeline/fence。

当前 fence-based path 可以保留为 v0；最小 deferred destruction 已经可用，并解锁后续 cache eviction
实现，但所有新资源生命周期文档仍应以 timeline retirement 为长期目标。

### 3. Frame 生命周期

1. `BeginFrame()` 等待当前 frame slot retired。
2. reset command pool、frame descriptor pool、dynamic allocation cursors。
3. acquire swapchain image。
4. record frame graph / passes。
5. flush pending uploads and barriers required by this frame。
6. submit command buffers and signal timeline value。
7. present swapchain image。
8. enqueue deferred destruction and frame-local retirement records。
9. advance frame index。

如果 `BeginFrame()` 成功但 frame 无法 submit，调用方必须 abort/recover frame slot，避免 fence/timeline 状态丢失。

当前 fence-based v0 的 swapchain 结果策略：

- acquire/present 返回 `VK_SUBOPTIMAL_KHR` 时，当前 frame 仍可继续；backend 只记录
  swapchain 需要在下一次 `BeginFrame()` 的 frame boundary 重建。
- acquire 返回 `VK_ERROR_OUT_OF_DATE_KHR` 时，当前 frame 不开始，保留已 signaled 的 frame
  fence，并请求下一次 `BeginFrame()` 重建。
- submit 已成功后 present 返回 `VK_ERROR_OUT_OF_DATE_KHR` 时，该 frame 已经交给 GPU，backend
  必须清理当前 command list 并推进 frame slot / swapchain frame，再把错误返回给上层。
- `vkQueueSubmit2` 在 fence 交给 GPU 前失败时，backend 必须把该 frame slot 的 in-flight
  fence 恢复为 signaled 状态，并显式返回/记录原始 submit 错误。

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

### 5. Barrier 与 Queue Ownership

- synchronization2 helper 可以保留为 backend-private；public docs/API 只描述 RHI resource states。
- Queue ownership transfer 必须由 future Frame Graph compiler 或 upload scheduler 显式产生 release/acquire。
- 手写/local barrier 只能用于 v0 RHI helper 和测试路径；进入 Frame Graph 后应由 compiler 统一生成。

---

## 反捷径约束

- 不得让 command list、frame descriptor set、dynamic UBO slice 或 upload chunk 跨 frame 保存。
- 不得用 `WaitIdle()` 解决常规 frame-resource 复用、upload retirement 或 descriptor recycle。
- 不得在 upload copy 尚未 retired 时更新 bindless slot 为可采样资源。
- 不得把当前 fence-based path 描述为完整 timeline model；timeline 是计划目标。
- 不得启用 async transfer/compute queue，直到 queue ownership、timeline waits 和 barrier generation 有统一模型。

---

## 被依赖

- `03b-gpu-resource-bridge.md` — upload queue、descriptor allocator、pipeline destruction 都依赖 frame retirement。
- `03d-gpu-upload.md` — CPU resource 到 GPU buffer/texture 上传需要 `WaitingForGpuUpload` 与 retirement。
- `03c-rendering-scene.md` — scene renderer 的 per-frame constants、render targets 和 material descriptors 依赖本合约。
- `28-testing.md` / future `testing-gates.md` — GPU/window tests 需要验证 resize、abort frame、upload retirement 和 frame reuse。
