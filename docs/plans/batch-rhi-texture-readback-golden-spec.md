# Batch RHI Texture Readback + Golden Validation

> 类型：可执行 spec（`plans/`，完成后移入 `archive/`）。
> 立档日期：2026-06-22。
> 执行窗口：下一批优先项（用户口径：2026-06-23）。
> 上位文档：`plans/rendering-evolution-macro-plan.md`。
> 当前真实实现基线：`architecture/CODEBASE_REALITY.md`。

---

## 1. 目标

补齐 **RHI 公开 texture-to-buffer/readback 合同**，让后续环境光照、skybox、IBL、材质
渲染可以用机器可复现的 GPU readback/golden 验收，而不是只靠“命令路径成功”“肉眼截图”
或 backend-private Vulkan 临时代码。

本批的完成标准是：

1. public `duct_rhi` 暴露 buffer read 和 texture-to-buffer copy 合同。
2. Vulkan backend 通过 public RHI API 完成 deterministic texture readback。
3. D3D12 clear-present slice 对新增合同返回显式 unsupported 错误，不 silent fallback。
4. GPU integration 有至少一条真实 readback smoke：上传确定像素 -> GPU texture ->
   copy texture to readback buffer -> CPU 比对字节。
5. 至少一条 minimal golden/readback rendering smoke 建立在 public RHI 之上，为后续
   environment lighting golden 打地基。

## 2. 非目标

- 不在本批实现 D3D12 texture/resource path parity；D3D12 只补新增 API 的显式 unsupported gate。
- 不新增截图 UI、不接 editor screenshot 按钮。
- 不做完整 image-diff 框架、阈值数据库或 CI artifact 上传；本批只建立 readback 公共能力和最小
  deterministic golden smoke。
- 不用 Vulkan 私有句柄从 scene renderer 旁路读取像素。
- 不把 GPU readback 失败降级为“跳过 golden 但测试成功”。

## 3. 当前代码事实

| 事实 | 证据 |
|------|------|
| Public RHI 有 `WriteBuffer`、`CopyBuffer`、`CopyBufferToTexture`，没有 `ReadBuffer` / `CopyTextureToBuffer`。 | `engine/rendering/rhi/rhi_device.h` |
| `MemoryUsage::GpuToCpu` 已存在，但没有 public CPU read API 使用它。 | `engine/rendering/rhi/rhi_resource_desc.h` |
| `TextureUsage::TransferSrc` 和 `BufferUsage::TransferDst` 已存在，足以表达 texture -> buffer copy 的资源意图。 | `engine/rendering/rhi/rhi_resource_desc.h` |
| Vulkan buffer backend 有 `VulkanBuffer::Map()` / `Unmap()`，但当前 public `RHIDevice` 只通过 `WriteBuffer` 暴露写入。 | `engine/rendering/vulkan/vk_buffer.h/.cpp`, `vk_device.cpp` |
| 现有 cube texture GPU test 只验证创建和上传成功，不能证明像素内容正确。 | `tests/integration/rendering/test_vulkan_cube_texture.cpp` |
| 默认 no-benchmark CTest 中 GPU tests disabled；真实 GPU gate 需要 `debug-gpu` preset。 | `CMakePresets.json`, `tests/integration/rendering/CMakeLists.txt` |
| CODEBASE_REALITY 已把 texture readback / screenshot golden 标为环境光照后续缺口。 | `docs/architecture/CODEBASE_REALITY.md` |

## 4. 架构决策

### D1. Readback 是 RHI 公共合同，不是 scene-renderer 工具函数

新增能力必须落在 `duct_rhi` / backend 实现上。`scene_renderer`、`application`、测试都只能通过
public `RHIDevice` API 消费。理由：

- golden 验收需要覆盖后处理、scene renderer、environment lighting 等多个上层路径；
- 直接在 Vulkan test 里拿 `VkImage`/`VkBuffer` 会绕过 RHI，后续 D3D12/FrameGraph 无法复用；
- RHI 已经有 `MemoryUsage::GpuToCpu` 和 transfer usage flags，缺的是 public 操作合同。

### D2. API 采用同步 v0，错误显式返回

与当前 `CopyBuffer` / `CopyBufferToTexture` 一致，本批 `CopyTextureToBuffer` 先做 immediate
synchronous copy（submit + wait）。异步 readback、frame-delayed readback ring、staging reuse 是
后续优化，不进入本批。

失败必须返回 `Result<T>` / `Result<void>`：

- invalid/stale handle -> `Err(InvalidData, "...")`
- missing `TransferSrc` / `TransferDst` usage -> `Err(InvalidData, "...")`
- empty read span -> `Err(InvalidData, "...")`
- readback buffer 非 `MemoryUsage::GpuToCpu` -> `Err(InvalidData, "...")`
- unsupported backend path -> `Err(InvalidData, "... unsupported ...")`
- device lost -> `Err(DeviceLost, "...")`

### D3. 先验证字节正确，再做渲染 golden

本批分两层验收：

1. **Texture readback smoke**：上传确定的 RGBA8 / RGBA16F / cube face+mip 数据并逐字节读回。
2. **Minimal rendering golden smoke**：渲染一个确定输出到 offscreen texture 的最小 pass，
   readback 中心/小区域像素，锁定“渲染结果可由机器读取”。

后续 environment lighting golden（skybox、prefilter roughness sweep、BRDF LUT material output）
依赖这两层，不在本批冒进。

## 5. Public Contract 预期形态

### 5.1 `RHIDevice`

目标接口（最终命名以实现审阅为准，但语义不可降级）：

```cpp
[[nodiscard]] virtual auto ReadBuffer(BufferHandle handle, std::uint64_t offset,
                                      std::span<std::byte> dst) -> Result<void> = 0;

[[nodiscard]] virtual auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                               const BufferTextureCopyRegion& region)
    -> Result<void> = 0;
```

说明：

- `ReadBuffer` 只允许 CPU-visible readback buffer；本批要求 `MemoryUsage::GpuToCpu`。
- `CopyTextureToBuffer` 复用 `BufferTextureCopyRegion`，因为该结构已经描述 buffer layout +
  texture subresource/region；需更新注释为双向 buffer/texture copy region。
- `CopyTextureToBuffer` 的 texture 必须带 `TextureUsage::TransferSrc`；buffer 必须带
  `BufferUsage::TransferDst`。
- 不新增 `void* MapBuffer()` public API；先用 span 读出，避免把 mapping lifetime 暴露给上层。

### 5.2 Vulkan backend

实现目标：

- `ReadBuffer` 复用 backend-private `VulkanBuffer::Map()` / `Unmap()`，执行范围校验后复制到
  caller span。
- `CopyTextureToBuffer` 使用 `vkCmdCopyImageToBuffer`。
- `CopyTextureToBuffer` v0 必须 snapshot source texture 当前 layout；若当前 layout 是
  `UNDEFINED` 则显式返回错误；copy 前 transition `oldLayout -> TRANSFER_SRC_OPTIMAL`，copy 后
  transition `TRANSFER_SRC_OPTIMAL -> oldLayout`，并保持 tracking layout 为原状态。不得固定转回
  `SHADER_READ_ONLY_OPTIMAL` 冒充恢复。若现有 helper 无法为某个已支持 old layout 生成正确
  stage/access mask，先补 helper 或停下来报告，不能写默认 stage/access。
- 支持 RGBA8、RGBA16F、R16G16F 当前已支持格式；不支持的格式返回显式错误。

### 5.3 D3D12 backend

当前 D3D12 是 clear-present slice，没有 public texture/resource path。本批只做：

- 新增 override，返回显式 unsupported 错误。
- 扩展 `duct_test_d3d12_resource_unsupported` 覆盖 `ReadBuffer` / `CopyTextureToBuffer`。
- 不 fallback 到 Vulkan，不跳过。

## 6. 文件目标

### RHI contract

- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_resource_desc.h`
- `tests/shared/rendering/mock_rhi_device.h`

### Vulkan backend

- `engine/rendering/vulkan/vk_device.h`
- `engine/rendering/vulkan/vk_device.cpp`
- `engine/rendering/vulkan/vk_buffer.h/.cpp`（仅在需要补只读 map helper 时修改）
- `engine/rendering/vulkan/vk_resource_state.*`（如状态映射/transition helper 缺 CopySrc 路径）

### D3D12 explicit unsupported

- `engine/rendering/d3d12/d3d12_device.*`
- `tests/integration/rendering/test_d3d12_resource_unsupported.cpp`

### Tests

- 新增 `tests/integration/rendering/test_vulkan_texture_readback.cpp`
- 视实现需要新增或扩展 `tests/unit/rendering/test_mock_rhi_texture_copy.cpp`
- 更新 `tests/integration/rendering/CMakeLists.txt`

### Docs

- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/CODEBASE_REALITY.md`
- 如新增测试入口或 workflow，更新 `README.md` 或相关 docs。

## 7. 实施顺序

1. 写 RED tests：
   - `test_vulkan_texture_readback.cpp` 编译期先要求 `ReadBuffer` / `CopyTextureToBuffer` 存在；
   - D3D12 unsupported test 先要求新增 API override。
2. 扩展 public RHI contract：
   - 增 `ReadBuffer` / `CopyTextureToBuffer`；
   - 更新 mock/fake devices，不能用空成功实现。
3. 实现 Vulkan `ReadBuffer`：
   - 校验 handle、range、memory usage、dst span；
   - map/copy/unmap；失败返回原错误信息。
4. 实现 Vulkan `CopyTextureToBuffer`：
   - 校验 texture/buffer usage、region bounds、byte size；
   - record `vkCmdCopyImageToBuffer`；
   - submit/wait 与 `CopyBufferToTexture` 的错误/device-lost 处理保持一致。
5. 接 D3D12 explicit unsupported overrides，并扩展 existing unsupported GPU test。
6. 实现 deterministic readback integration：
   - RGBA8 2D texture exact bytes；
   - RGBA16F 2D texture exact bytes；
   - cube texture face/mip exact bytes（可复用现有 cube upload fixture）。
7. 实现 minimal rendering golden smoke：
   - 用 public FrameGraph/RHI 渲染确定颜色到 offscreen transfer-src texture；
   - readback 小区域像素；
   - 比较固定字节或小阈值（阈值必须写明，不能魔数散落）。
8. 更新 docs，跑验证链。

## 8. Stop Conditions

遇到以下情况必须停下来报告，不得自行兜底：

- 当前 RHI layout/state tracking 无法在 `CopyTextureToBuffer` 后定义明确 final state。
- Vulkan backend 需要暴露 `VkImage` / `VkBuffer` 到 public test 才能完成。
- D3D12 新 API 无法以显式 unsupported 接入 public pure virtual。
- golden smoke 只能靠窗口截图或手工肉眼验证。
- 需要引入大型外部图像 diff 框架才能完成本批最小目标。

## 9. 验收测试

定向验证：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_test_vulkan_texture_readback duct_test_d3d12_resource_unsupported duct_validate_shaders
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure -R "duct_test_vulkan_texture_readback|duct_test_d3d12_resource_unsupported"
```

收尾验证：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure -L gpu
git diff --check
```

若修改 architecture front-matter、CMake ownership 或 architecture-visible target：

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
python -m pytest tools\archmap\tests -q
```

## 10. 完成后下一步

本批完成后，立即写/执行 environment golden 子批：

- skybox readback：验证背景不是 equirect 2D 贴图平铺，而是 cubemap 采样结果；
- prefilter roughness sweep：不同 roughness/mip 输出有可测差异；
- BRDF LUT + material：固定材质/环境下中心像素落在稳定阈值内；
- default engine environment + DamagedHelmet：作为后续视觉 regression smoke。
