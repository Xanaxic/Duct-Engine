# Batch C3 — GPU Allocation Boundary（可执行方向 spec）

> **执行前必须重新核实：** 本 spec 定义 GPU allocation boundary，不要求立即接入 VMA。
> 如果执行时决定接 VMA，必须先确认 vcpkg 依赖、Vulkan backend 初始化参数和测试策略。

## 目标

把 Vulkan buffer/texture 的 raw allocation 逻辑收口到 backend-private GPU allocator 边界。C3 完成后，
`VulkanBuffer` / `VulkanTexture` 不应各自散落 memory type 查找、allocate、bind、free 策略；
它们应通过统一 allocator 创建和释放 allocation，并记录基本 stats / debug metadata。

## 非目标

- 不实现 FrameGraph aliasing。
- 不实现 Resource 驱逐策略。
- 不把 VMA 类型暴露到 public RHI。
- 不把 allocator 变成 asset residency manager。
- 不用 `WaitIdle()` 作为常规销毁/复用策略。

## 当前 repo 事实

| 文件 | 当前事实 |
|---|---|
| `engine/rendering/vulkan/vk_buffer.h/.cpp` | `VulkanBuffer` 持有 `VkDeviceMemory`，注释说明 raw `vkAllocateMemory`。 |
| `engine/rendering/vulkan/vk_texture.h/.cpp` | `VulkanTexture` 持有 `VkDeviceMemory`，image/view/memory 生命周期在 wrapper 内部。 |
| `docs/architecture/01-core/03g-gpu-memory.md` | 已定义 DeviceLocal、Upload、Readback、TransientFrame、BackendPrivate allocation domains 和 VMA 长期目标。 |
| `docs/architecture/01-core/03h-frame-resources-sync.md` | 当前已有最小 deferred destruction queue，但 timeline model 仍是计划目标。 |

## 架构决策

### 1. Allocator 是 Vulkan backend-private

新增 `engine/rendering/vulkan/vk_gpu_allocator.h/.cpp`。public RHI 不暴露 allocator 类型，也不暴露 VMA。
`RHIDevice::CreateBuffer()` 和 `CreateTexture()` 签名不变。

### 2. 先抽边界，再决定 VMA

第一阶段 allocator 可以仍使用 raw Vulkan allocation，但必须集中实现：

- memory type selection；
- allocation domain；
- allocation size/statistics；
- debug name；
- allocation failure diagnostics；
- release path。

这样未来接 VMA 是替换 allocator internals，不是重写 buffer/texture wrappers。

### 3. Allocation metadata 是维护性要求

每个 allocation 至少记录：

- size；
- memory type index；
- domain；
- resource kind（buffer/texture）；
- debug name；
- creation serial 或 frame serial（如果可用）；
- mappable flag。

### 4. Retirement 与 deferred destroy 不在 C3 一口完成

C3 可以定义 `ReleaseAllocation()` 边界，但不应假装完整 GPU retirement 已完成。若当前资源 destroy 仍依赖
已有 deferred queue 或 shutdown `WaitIdle()`，文档必须如实说明。

## 文件目标

| 动作 | 文件 |
|---|---|
| 创建 | `engine/rendering/vulkan/vk_gpu_allocator.h` |
| 创建 | `engine/rendering/vulkan/vk_gpu_allocator.cpp` |
| 修改 | `engine/rendering/vulkan/vk_common.h` |
| 修改 | `engine/rendering/vulkan/vk_buffer.h/.cpp` |
| 修改 | `engine/rendering/vulkan/vk_texture.h/.cpp` |
| 修改 | `engine/rendering/vulkan/vk_device.cpp` |
| 修改 | `engine/rendering/vulkan/CMakeLists.txt` |
| 创建 | `tests/unit/rendering_vulkan/test_vulkan_gpu_allocator.cpp` |
| 修改 | `tests/unit/rendering_vulkan/CMakeLists.txt` |
| 修改 | `docs/architecture/01-core/03a-rendering-rhi.md` |
| 修改 | `docs/architecture/01-core/03g-gpu-memory.md` |
| 修改 | `docs/architecture/IMPLEMENTATION_STATUS.md` |
| 修改 | `docs/architecture/CODEBASE_REALITY.md` |

## 第一阶段验收

- Buffer/texture allocation goes through `VulkanGpuAllocator`.
- Raw allocation helper duplication is removed from buffer/texture implementation.
- Allocation failure messages include resource kind, size, memory usage/domain, and debug name if present.
- Allocator exposes stats usable by future debug UI: live allocation count, live bytes by domain.
- Tests cover domain mapping and stats without requiring a physical GPU where possible.

## 废代码清理要求

- Move or delete `FindMemoryType()` from `vk_common.h`; memory type selection must live in `vk_gpu_allocator.*`.
  `vk_buffer.cpp` and `vk_texture.cpp` must not call a shared non-allocator memory policy helper after C3.
- 删除 buffer/texture comments that say each wrapper owns raw allocation policy。
- allocator 外不留下 raw Vulkan allocation implementation。若第一阶段 allocator 内部仍使用 raw
  Vulkan calls，它必须是唯一实现路径，并集中在 allocator 内部。

## VMA 接入条件

只有满足以下条件时，执行者才可以在 C3 同批次接入 VMA：

1. vcpkg manifest 中 VMA dependency 已存在并能在 Windows/Linux CI 使用；
2. allocator header 不泄漏 VMA include 到 public RHI；
3. tests 能在无真实 GPU的环境覆盖 key mapping/stats；
4. VMA path replaces the raw allocator path; do not keep a compile/runtime raw fallback in the same backend.
   If VMA initialization fails at runtime, device creation returns `Err` with the original reason.
5. docs 更新 `03g-gpu-memory.md` 当前状态。

## 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_vulkan_gpu_allocator duct_test_gpu_bridge_types duct_test_gpu_mesh_upload
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_(vulkan_gpu_allocator|gpu_bridge_types|gpu_mesh_upload)"
python -m archmap.cli check
git diff --check
```

## 执行前 stop conditions

- 如果 C2 already introduced transient resource allocation, update this spec to coordinate allocator metadata.
- If VMA integration requires broad CMake/toolchain changes, split VMA into C3.5 instead of mixing it into boundary extraction.
- If resource destruction semantics require timeline retirement first, split retirement into a frame-resources batch before enabling reuse.
