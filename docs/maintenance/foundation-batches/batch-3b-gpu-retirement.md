# Batch 3b（Wave 3.5）— 最小 GPU retirement / 延迟销毁队列

> 类别 FIX｜范围 IG-025(最小版)｜依赖：Batch 3｜建议分支 `foundation/batch-3b-gpu-retirement`
> 目标：用**现有 per-frame fence**实现一个最小的 fence-gated 延迟销毁队列，使"常规运行期销毁 GPU 对象"先入队、等对应帧 fence signal 后再真正 destroy；直接 destroy 收紧到 shutdown/idle。**不需要 timeline 信号量。**
> 前置标准：S7（GPU 生命周期）。**这是 IG-061 真正 eviction 的前置**——没有它就不许做缓存淘汰。

---

## 现状（实测）
- `vk_device.cpp` 的销毁立即执行（dtor 触发 vkDestroy* + free memory）+ free-list + generation bump：
  - `DestroyBuffer:871-884`（立即 `:881`，`++generation:882`，free-list `:883`）
  - `DestroyTexture:1672-1688`（立即 `:1682`）
  - `DestroySampler:1798-1812`（立即 `:1808`）
- per-frame 同步：`vk_frame.h:15-21` `VulkanFrameData { commandPool, commandBuffer, imageAvailableSemaphore, inFlightFence }`。
- 帧循环 fence 点（`vk_device.cpp`）：`BeginFrame` 等待 `:506 vkWaitForFences(inFlightFence)`、重置 `:522`；`SubmitAndPresent` 提交并 signal `:735 vkQueueSubmit2(..., inFlightFence)`；`:757 AdvanceFrame`。
- `maxFramesInFlight_` 存于 `vk_device.cpp:258`。
- **无任何延迟销毁系统**（grep `retire/deferred/pendingDestroy/graveyard` 全空）。

**安全销毁时机**：`BeginFrame` 在 `:506` 等到帧 N 的 `inFlightFence` 后，帧 N 的 GPU 工作已完成——此处是"销毁帧 N 期间退役对象"的安全点。

---

## 改动清单

### 3b.1 退役队列数据结构
在 `VulkanDevice::Impl` 加一个按"帧槽"分桶的退役队列。一个对象在第 N 帧被请求销毁时，**记录当前 frame index + handle**，待该 frame slot 的 fence 下一次被等到（即该帧 GPU 工作确认完成）后执行真正销毁。

最小实现（环形 `maxFramesInFlight_` 个桶；桶里只存 raw index，因为 handle 在入队时已逻辑失效）：
```cpp
struct RetiredObject { enum class Kind { Buffer, Texture, Sampler } kind; std::uint32_t index; };
std::vector<std::vector<RetiredObject>> retirementBuckets_;  // size = maxFramesInFlight_
// slot 三态：Alive -> Retiring -> Free
```

### 3b.2 把"常规销毁"改为"立即逻辑失效 + 入队物理销毁"
> **修订（review P1）：handle 必须在 public `Destroy*` 返回时立即逻辑失效**，否则在 fence flush 前用旧 handle 仍能通过 `GetBuffer/GetTexture/GetSampler`（use-after-Destroy 逻辑 bug）。**区分两件事**：①逻辑失效（立即）②物理销毁 + index 复用（推迟到 fence）。

新增内部 `RetireBuffer/Texture/Sampler(handle)`，public `DestroyBuffer/Texture/Sampler(:871/:1672/:1798)` 默认语义改为调它，语义为：
- **立即**：`++entry.generation`（旧 handle 因 generation 不匹配，`Get*` 立刻拒绝）+ 置 slot 状态 `Retiring`（`inUse=true` 保持，**确保 index 不进 free-list、不被复用**）。把 raw `index` 推入当前 frame slot 桶。
- **推迟到 fence flush**：真正 `vkDestroy*` + free memory（抽成内部 `DestroyNow*`）+ 置 `Free` + 把 index 推入 free-list（此刻才允许复用）。
- `Get*` / 任何查找路径必须拒绝 `Retiring` slot（generation bump 已让旧 handle 失败；再加一个状态检查更稳，防御新 handle 在复用前误命中）。
- `DestroyNow*` 仅供：(a) retirement flush，(b) shutdown/idle 路径。

### 3b.3 flush 钩子
在 `BeginFrame` 的 `:506 vkWaitForFences` 成功之后、`:522 vkResetFences` 前后，flush **当前 frame slot 桶**：对桶内每个 index 调 `DestroyNow*`（此时该帧 GPU 已 idle，安全），置 `Free` + 还 free-list，然后清桶。这样物理对象至少存活 `maxFramesInFlight_` 帧，覆盖在飞命令；而 handle 从 `Destroy*` 那一刻起就已逻辑失效。

### 3b.4 shutdown / idle 直销保留
设备析构与显式 `WaitIdle()` 后的 teardown 仍可直接 `DestroyNow*`（按 S7 合法）。GPU 缓存 `DestroyAll`（Batch 3 保留的 shutdown 路径）继续用直销，但**必须在 `WaitIdle` 后**——确认调用点满足该 invariant；不满足的改走 retire。

### 3b.5（解锁后续）IG-061 bounded eviction
retirement 就位后，缓存的 per-entry eviction 才被允许：evict 时调 `Destroy*`(=入队 retire)，安全。**本 batch 不实现 eviction 本身**，只在文档注明"现在可以做了"，留给后续单独项。

---

## 锁定门禁
新建/扩展渲染 lifecycle 测试（GPU 预设，LABELS 含 `vulkan;gpu`，受 `DUCT_ENABLE_GPU_TESTS` 门控，模式见 `tests/integration/rendering/CMakeLists.txt:14-18`）：
- **逻辑失效契约测试**：`Destroy*(handle)` 后**立刻**用同一 handle 调 `Get*` → 必须失败/返回 invalid，**且此时物理对象尚未销毁**（fence 未到）。这把"逻辑失效立即、物理销毁推迟"两件事都锁住。
- **no-idle 销毁场景**：提交引用某 buffer/texture 的帧后立刻 `Destroy*`，继续跑若干帧；validation layer **零报错**、无 use-after-free（ASan + VVL）。
- 退役对象在 `maxFramesInFlight_` 帧后确实被物理销毁、index 才回到 free-list（计数验证）。

## 验收清单
- [ ] public `Destroy*` 返回即逻辑失效（`++generation` + `Retiring`）；旧 handle 的 `Get*` 立刻被拒。
- [ ] index 在 fence flush 物理销毁前**不进 free-list、不被复用**。
- [ ] 物理销毁在对应帧 fence 等到后执行；`DestroyNow*` 仅在 flush / shutdown / idle 路径（grep 确认）。
- [ ] Destroy-then-Get 契约测试 + no-idle 销毁集成测试 validation 零报错。
- [ ] 文档注明 IG-061 eviction 已解锁前置。

## 命令
```powershell
# 需 GPU 预设：
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu -L "vulkan" --output-on-failure
```

## 退出条件
retirement API 就位、no-idle 销毁零 validation 报错；IG-061 的 bounded eviction 可作为后续项实施。

## 不做
不引入 timeline 信号量（用 per-frame fence 即可）；不重构帧在飞机制；不在本 batch 做缓存 eviction（只解锁）。
