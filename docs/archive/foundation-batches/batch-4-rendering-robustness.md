# Batch 4 — 交换链鲁棒性

> Wave 4｜类别 FIX/HARDEN｜范围 IG-064 / IG-065 / IG-066｜依赖：无（可与其它 batch 并行）｜建议分支 `foundation/batch-4-swapchain`
> 目标：修三处交换链正确性/健壮性问题。
> 前置标准：无新标准；遵循 S5（错误用 Result）。

---

## 现状（实测，`engine/rendering/vulkan/vk_swapchain.cpp`）
- `ChoosePresentMode():55-77`：优先模式命中即返回(`:64-66`)；否则回退 FIFO(`:69-72`)；**最后兜底 `:76 return VK_PRESENT_MODE_IMMEDIATE_KHR`**。
- `AcquireNextImage:379-397`：`:385 if (result==OUT_OF_DATE || result==SUBOPTIMAL)` → `:386 needsRecreation_=true` → `:389` 提前返回 Err。
- `Present:401-428`：`:416` 同样 `OUT_OF_DATE || SUBOPTIMAL` → `:417 needsRecreation_=true` → `:421` 返回 Err。
- 图像数：`:218-224` `imageCount = std::max(minImageCount, 3u)`，再 `min(maxImageCount)`；与 `maxFramesInFlight_` **无关联**。
- 重建消费：`Recreate():352-375`，`:370 needsRecreation_=false`；上层钩子 `vk_device.cpp:BeginFrame:487-525`（`:495 WaitIdle` → `:498 Recreate`；acquire 失败 `:512-517` 置 `framebufferResized_` 延后）。

---

## 改动清单

### 4.1 SUBOPTIMAL 不再当 OUT_OF_DATE（IG-064）
`SUBOPTIMAL_KHR` 表示交换链**仍可用于本帧**，只是非最优——应**照常 present 本帧**，把重建延到帧边界；只有 `OUT_OF_DATE` 才必须立即重建+跳帧。

- `Present:416-421`：拆分两种结果。
  - `VK_SUBOPTIMAL_KHR`：**视为成功 present**（`return Ok()`），但置一个"建议重建"软标记（可复用 `needsRecreation_`，让下一帧 `BeginFrame` 重建），**不**返回 Err、不跳帧。
  - `VK_ERROR_OUT_OF_DATE_KHR`：维持现状（置 `needsRecreation_` + Err）。
- `AcquireNextImage:385-389`：acquire 阶段 `SUBOPTIMAL` 时图像已成功获取——应**继续用该图像渲染本帧**（返回 Ok + image index），同时置软重建标记；只有 `OUT_OF_DATE` 返回 Err 触发重建。
- 上层 `BeginFrame`/present 调用点相应区分"软重建建议"（下一帧处理）与"硬 Err"（本帧中止重建）。

### 4.2 present 兜底落到 FIFO（IG-065）
Vulkan 规范只保证 `VK_PRESENT_MODE_FIFO_KHR` 必然可用；`IMMEDIATE` 不保证。`ChoosePresentMode:76` 的最后 `return VK_PRESENT_MODE_IMMEDIATE_KHR` 改为 `return VK_PRESENT_MODE_FIFO_KHR`。`IMMEDIATE`/`MAILBOX` 只在 `:64-66` 的"advertised 命中"分支用。（实际上 `:69-72` 已尝试 FIFO；把最终兜底也设为 FIFO 即可，IMMEDIATE 不应作 last resort。）

### 4.3 image count 与 frames-in-flight 对齐（IG-066）
`:218-224` 选定 imageCount 后，与 `maxFramesInFlight_` 显式对账：
- 文档/断言写明二者关系（per-image 资源 vs per-frame 资源）。
- 至少加 `DUCT_ASSERT`/校验：若平台返回的 imageCount 与 `maxFramesInFlight_` 组合会导致 per-image 信号量/ per-frame fence 配对越界，则明确处理（clamp 或报错），而非默默不一致。
- 确认 per-image `renderFinishedSemaphores_`（按 actualImageCount 分配）与 per-frame `inFlightFence`（按 maxFramesInFlight 分配）的索引来源正确、不会错配。

---

## 锁定门禁
- **单测**（无需 GPU，可纯逻辑）：把 `ChoosePresentMode` 的模式选择抽得可测，喂一个**不含 IMMEDIATE** 的 present-mode 列表 → 断言返回 `FIFO`（IG-065）。LABELS `"unit"`（可加 `contract`）。
- **GPU 集成测试**（`DUCT_ENABLE_GPU_TESTS`）：resize/SUBOPTIMAL 场景下不丢帧、validation 零报错（IG-064/066）。若 SUBOPTIMAL 难稳定触发，至少保证现有 GPU 出帧测试 + validation 零报错不回归，并用代码审查覆盖 SUBOPTIMAL 分支。

## 验收清单
- [ ] SUBOPTIMAL 在 acquire/present 都不再触发立即重建+跳帧；当帧照常用/present，重建延到下一帧。
- [ ] `ChoosePresentMode` 最终兜底为 FIFO；缺 IMMEDIATE 的列表单测选中 FIFO。
- [ ] imageCount 与 maxFramesInFlight 显式对账（断言/校验），同步原语索引无错配。
- [ ] GPU 预设集成测试出帧、validation 零报错（未回归）。

## 命令
```powershell
# 逻辑单测（无 GPU）：
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit --output-on-failure
# GPU 集成（需 GPU/显示）：
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu -L "vulkan" --output-on-failure
```

## 退出条件
SUBOPTIMAL 不误重建；present 兜底 FIFO；image count 与 frames-in-flight 对齐；GPU 测试零 validation 报错。

## 不做
不实现 frame graph 编译器/aliasing（IG-011/029）；不重构帧在飞机制；不上 bindless/描述符池增长（IG-012/045）。
