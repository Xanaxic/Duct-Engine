# Batch C1 — Descriptor Pool Growth and Diagnostics（可执行 spec）

> **执行前提：** 先读 `batch-c-rendering-infrastructure-roadmap-spec.md`。本批次只处理
> Vulkan backend 的 descriptor pool growth 与诊断，不做 bindless、shader reflection 或 frame pool reset。

## 目标

把当前单个固定 64 容量的 Vulkan descriptor pool 替换为 backend-private growable pool manager。
外部 RHI descriptor API 保持稳定：调用方仍通过 `RHIDevice::AllocateDescriptorSet()` /
`FreeDescriptorSet()` / `UpdateDescriptorSet()` 使用 `DescriptorSetHandle`。

## 非目标

- 不新增 `DescriptorType`。
- 不支持 descriptor array / `count > 1`。
- 不实现 bindless table、update-after-bind、partially-bound、frame descriptor pool reset。
- 不改变 `GpuMaterialCache`、tonemap pass、imgui backend 的 public 用法。
- 不引入 Resource/Scene/Editor 依赖。

## 当前 repo 事实

| 文件 | 当前事实 |
|---|---|
| `engine/rendering/vulkan/vk_descriptor.cpp` | `kMaxUniformBuffersV0`、`kMaxCombinedImageSamplersV0`、`kMaxDescriptorSetsV0` 均为 64；`VulkanDescriptorPool::Allocate()` 超限返回 `DescriptorPoolExhausted`。 |
| `engine/rendering/vulkan/vk_descriptor.h` | `VulkanDescriptorPool` 只保存一个 `VkDescriptorPool`，`Free()` 不知道 set 来自哪个 pool。 |
| `engine/rendering/vulkan/vk_device.cpp` | `VulkanDevice::AllocateDescriptorSet()` lazy-create `impl_->descriptorPool_`，`DescriptorSetEntry` 只保存 `VkDescriptorSet`。 |
| `engine/rendering/rhi/rhi_descriptor.h` | descriptor layout validation 已禁止 empty bindings、duplicate bindings、`count > 1`。 |
| `tests/unit/rendering_vulkan/` | 当前没有 descriptor pool manager 单测；需要新增 backend-private 逻辑测试。 |

## 架构决策

### 1. 新增 VulkanDescriptorPoolManager，稳定 RHI API，删除内部单池路径

新增 `engine/rendering/vulkan/vk_descriptor_pool_manager.h/.cpp`。它管理多个 Vulkan pool，
`VulkanDevice` 只向 manager 申请/释放 descriptor set，不直接操作单一 pool。
`RHIDevice` 的 descriptor set API 保持不变，是因为该 API 仍是正确抽象，不是为了保留 legacy
兼容层。

### 2. Pool growth 有上限、有诊断

pool 耗尽时可以创建新 pool，但不是无限 silent growth。manager 持有配置：

```cpp
struct VulkanDescriptorPoolBudget {
    std::uint32_t setsPerPool = 64;
    std::uint32_t uniformBuffersPerPool = 64;
    std::uint32_t combinedImageSamplersPerPool = 64;
    std::uint32_t maxPools = 8;
};
```

初始默认可以沿用 v0 单池容量，但到达单池容量后创建下一池；达到 `maxPools` 后返回
`DescriptorPoolExhausted`，错误消息包含 pools、setsPerPool、descriptor counts。

### 3. DescriptorSetEntry 必须知道 pool owner

`VulkanDevice::FreeDescriptorSet()` 需要把 set free 回其来源 pool。`DescriptorSetEntry` 增加
backend-private `descriptorPoolIndex` 或等价 owner token。stale handle 仍按 generation 规则无声 no-op。

### 4. 不把 growable pool 包装成 bindless

本批次只是显式 descriptor set 分配扩容。`03e-descriptor-bindless.md` 中的 global/frame/transient pool
和 bindless slot lifecycle 保持 planned，不在本批次声称完成。

## 文件目标

| 动作 | 文件 |
|---|---|
| 创建 | `engine/rendering/vulkan/vk_descriptor_pool_manager.h` |
| 创建 | `engine/rendering/vulkan/vk_descriptor_pool_manager.cpp` |
| 修改 | `engine/rendering/vulkan/vk_descriptor.h` |
| 修改 | `engine/rendering/vulkan/vk_descriptor.cpp` |
| 修改 | `engine/rendering/vulkan/vk_device.cpp` |
| 修改 | `engine/rendering/vulkan/CMakeLists.txt` |
| 创建 | `tests/unit/rendering_vulkan/test_vulkan_descriptor_pool_manager.cpp` |
| 修改 | `tests/unit/rendering_vulkan/CMakeLists.txt` |
| 修改 | `docs/architecture/01-core/03a-rendering-rhi.md` |
| 修改 | `docs/architecture/01-core/03e-descriptor-bindless.md` |
| 修改 | `docs/architecture/IMPLEMENTATION_STATUS.md` |
| 修改 | `docs/architecture/CODEBASE_REALITY.md` |

## 实施步骤

### Task 1 — 后端 pool manager 单测先行

新增 `tests/unit/rendering_vulkan/test_vulkan_descriptor_pool_manager.cpp`。测试不创建真实 Vulkan device。
manager 必须支持注入 backend-private fake Vulkan allocation shim，测试用 fake 返回
`VK_SUCCESS` / `VK_ERROR_OUT_OF_POOL_MEMORY` / `VK_ERROR_FRAGMENTED_POOL` 来覆盖增长和耗尽路径。
不要把 fake shim 暴露到 public RHI；它只服务 `engine/rendering/vulkan/` 内部可测试性。

先覆盖：

- 默认 budget 与 v0 容量一致；
- `maxPools == 0` 被拒绝；
- 每 pool descriptor count 为 0 被拒绝；
- 诊断字符串包含 pool count 和 per-pool 预算。
- fake allocator 第一个 pool 耗尽时创建第二个 pool 并成功分配；
- fake allocator 达到 `maxPools` 后返回 `DescriptorPoolExhausted`。
- descriptor set allocated from pool N is freed back to pool N; fake shim must record the pool
  handle/index passed to free and fail the test if ownership is lost.

如果需要访问 internal helper，可把 helper 设计成不依赖 `VkDevice` 的纯函数，例如
`ValidateDescriptorPoolBudget()` 与 `FormatDescriptorPoolBudget()`.

验证红灯：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_vulkan_descriptor_pool_manager
```

预期：target 或符号不存在导致失败。

### Task 2 — 创建 manager 类型并接入 CMake

实现：

- `VulkanDescriptorPoolBudget`
- `ValidateDescriptorPoolBudget()`
- `VulkanDescriptorPoolManager`
- `VulkanDescriptorPoolManager::Create(VkDevice, VulkanDescriptorPoolBudget)`
- backend-private fake/test injection seam for `vkCreateDescriptorPool`,
  `vkAllocateDescriptorSets`, `vkFreeDescriptorSets`, and `vkDestroyDescriptorPool`
- `Allocate(VkDescriptorSetLayout) -> Result<VulkanDescriptorSetAllocation>`
- `Free(VulkanDescriptorSetAllocation) noexcept`
- `PoolCount()`, `Budget()`

`VulkanDescriptorSetAllocation` 至少包含：

```cpp
struct VulkanDescriptorSetAllocation {
    VkDescriptorSet set = VK_NULL_HANDLE;
    std::uint32_t poolIndex = 0;
};
```

`Allocate()` 策略：

1. 尝试已有 pools；
2. 遇到 `VK_ERROR_OUT_OF_POOL_MEMORY` 或 `VK_ERROR_FRAGMENTED_POOL` 时尝试下一 pool；
3. 如果所有已有 pools 失败且未达 `maxPools`，创建新 pool 后重试；
4. 达到 `maxPools` 后返回 `ErrorCode::DescriptorPoolExhausted`。

### Task 3 — 迁移 VulkanDevice descriptor set owner

修改 `VulkanDevice::Impl` 的 descriptor pool 成员：

- 从单个 `VulkanDescriptorPool descriptorPool_`
- 改为 `VulkanDescriptorPoolManager descriptorPoolManager_`

修改 `DescriptorSetEntry`：

- 保存 `VkDescriptorSet vkSet`
- 保存 `std::uint32_t descriptorPoolIndex`
- 保留 `generation` 与 `inUse`

`AllocateDescriptorSet()`：

- lazy-create manager；
- 从 manager 分配 `VulkanDescriptorSetAllocation`；
- 把 set 和 poolIndex 写入 descriptor set registry。

`FreeDescriptorSet()`：

- 校验 handle generation；
- 用 entry 中的 poolIndex 调 manager free；
- 清空 entry 并 bump generation。

### Task 4 — 删除 v0 固定池误导

清理：

- 删除或迁移 `kMaxUniformBuffersV0` / `kMaxCombinedImageSamplersV0` / `kMaxDescriptorSetsV0` 注释；
- 不保留“planned replace with growable”旧注释；
- error message 从 `"Descriptor pool exhausted"` 升级为包含预算和 pool count 的具体消息。

必须运行：

```powershell
rg -n "kMaxUniformBuffersV0|kMaxCombinedImageSamplersV0|kMaxDescriptorSetsV0|fixed descriptor pool|single-pool" engine docs tests
```

旧注释只允许在 archive 或明确历史说明中出现，不能留在当前 architecture reality 里。

### Task 5 — 文档同步

更新：

- `03a-rendering-rhi.md`：当前 descriptor v0 从 fixed single pool 改为 bounded growable explicit-set pool；仍未完成 bindless/frame reset/reflection layout。
- `03e-descriptor-bindless.md`：当前状态从“单 fixed pool”改为“backend growable explicit-set pools；仍无 global/frame/transient/bindless”。
- `CODEBASE_REALITY.md`：rendering/vulkan known simplification 改成“descriptor pools grow with bounded diagnostics；仍无 bindless/frame reset”。
- `IMPLEMENTATION_STATUS.md`：descriptor management 状态改成 C1 后事实。

如果修改 front-matter 或 generated arch outputs，按 archmap 流程执行；普通正文修改只需 `archmap check` 做 sanity。

## 废代码清理要求

本批次必须删除被 growable manager 替代的单池 v0 代码路径。允许保留一个 private `VulkanDescriptorPool`
RAII building block 作为 manager 内部实现细节，但不允许 `VulkanDevice` 继续直接持有它作为唯一 pool，
也不允许保留“old single-pool allocation”分支。

## 验收标准

- 单元测试覆盖 budget validation、pool growth bookkeeping、exhaustion diagnostics。
- 单元测试覆盖 multi-pool owner-token free path：从第二个 pool 分配的 descriptor set 必须 free 回第二个 pool。
- `VulkanDevice::AllocateDescriptorSet()` 外部签名不变。
- descriptor set stale handle 行为不退化。
- 单池容量耗尽不再立即失败；达到 `maxPools` 才返回 `DescriptorPoolExhausted`。
- 文档不再把 descriptor 管理描述成固定 64 单池。

## 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_vulkan_descriptor_pool_manager duct_test_rhi_descriptors duct_test_gpu_material_cache duct_test_postprocess
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_(vulkan_descriptor_pool_manager|rhi_descriptors|gpu_material_cache|postprocess)"
python -m archmap.cli check
git diff --check
```

## Commit slicing

1. `test(rendering): cover descriptor pool budget diagnostics`
2. `refactor(vulkan): add growable descriptor pool manager`
3. `docs(rendering): update descriptor pool scaling contract`
