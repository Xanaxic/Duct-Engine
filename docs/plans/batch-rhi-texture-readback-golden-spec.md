# Batch RHI Texture Readback + Golden Validation

> 类型：可执行 spec（`plans/`，完成后移入 `archive/`）。
> 立档日期：2026-06-22。
> 执行窗口：下一批优先项（用户口径：2026-06-23）。
> 上位文档：`plans/rendering-evolution-macro-plan.md`。
> 当前真实实现基线：`architecture/CODEBASE_REALITY.md`。
> 修订：2026-06-22 评审折入 —— 同步语义钉进 header 合同注释（D4）、readback 行布局定为 v0
> tightly-packed（D6）、明确 layout snapshot/restore 边界（D5，既有 upload 路径不动）、声明
> depth/compressed readback 为后续缺口。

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
6. 同步 readback 语义（submit+wait，仅工具/验证路径，非逐帧热路径）必须写进 `rhi_device.h`
   方法注释，成为合同的一部分，而不是只写在本 plan。
7. golden 逐字节比对必须显式定义 readback buffer 的行布局（v0 锁 tightly-packed），不得依赖
   "碰巧紧凑就过"的隐式假设。

## 2. 非目标

- 不在本批实现 D3D12 texture/resource path parity；D3D12 只补新增 API 的显式 unsupported gate。
- 不新增截图 UI、不接 editor screenshot 按钮。
- 不做完整 image-diff 框架、阈值数据库或 CI artifact 上传；本批只建立 readback 公共能力和最小
  deterministic golden smoke。
- 不用 Vulkan 私有句柄从 scene renderer 旁路读取像素。
- 不把 GPU readback 失败降级为”跳过 golden 但测试成功”。
- 不做 depth/stencil readback、不做压缩格式（BC*）readback；它们的 aspect mask / 格式 / layout
  与 color 不同，本批显式不覆盖，标为已知后续缺口（见 §3、§6 docs）。
- 不实现 padded/row-pitch readback buffer 布局；v0 只支持 tightly-packed（见 D6）。

## 3. 当前代码事实

| 事实 | 证据 |
|------|------|
| Public RHI 有 `WriteBuffer`、`CopyBuffer`、`CopyBufferToTexture`，没有 `ReadBuffer` / `CopyTextureToBuffer`。 | `engine/rendering/rhi/rhi_device.h` |
| `MemoryUsage::GpuToCpu` 已存在，但没有 public CPU read API 使用它。 | `engine/rendering/rhi/rhi_resource_desc.h` |
| `TextureUsage::TransferSrc` 和 `BufferUsage::TransferDst` 已存在，足以表达 texture -> buffer copy 的资源意图。 | `engine/rendering/rhi/rhi_resource_desc.h` |
| Vulkan buffer backend 有 `VulkanBuffer::Map()` / `Unmap()`，但当前 public `RHIDevice` 只通过 `WriteBuffer` 暴露写入。 | `engine/rendering/vulkan/vk_buffer.h/.cpp`, `vk_device.cpp` |
| 现有 cube texture GPU test 只验证创建和上传成功，不能证明像素内容正确。 | `tests/integration/rendering/test_vulkan_cube_texture.cpp` |
| DamagedHelmet IBL e2e（提交 e739433）验证的是 IBL **资源装配**（prefilter mip 数、BRDF LUT 格式/尺寸、environment bind group、贴图常驻数），**仍无任何像素/字节级验证**——本批正是补这一缺口。 | `tests/integration/rendering/test_gpu_real_model_e2e.cpp` |
| BRDF LUT 是 `R16G16_SFloat`（256×256），是 §10 后续 golden 的具体目标之一，落在本批支持的格式集内。 | `resources/engine/brdf_lut.ducttexture.meta.json`，提交 e739433 |
| 默认 no-benchmark CTest 中 GPU tests disabled；真实 GPU gate 需要 `debug-gpu` preset。 | `CMakePresets.json`, `tests/integration/rendering/CMakeLists.txt` |
| CODEBASE_REALITY 已把 texture readback / screenshot golden 标为环境光照后续缺口。 | `docs/architecture/CODEBASE_REALITY.md` |
| 既有 `CopyBufferToTexture` v0 **硬编码**把 final layout 转回 `SHADER_READ_ONLY_OPTIMAL`，不 snapshot 真实 old layout。 | `engine/rendering/vulkan/vk_device.cpp`（barrier 2 + 末尾 `dstEntry.layout =` 赋值） |
| layout→stage/access helper（含 `*2` Sync2 变体）对当前已支持 layout 均可生成 mask。 | `engine/rendering/vulkan/vk_resource_state.cpp` |
| 设备有 per-texture layout tracking（`entry.layout` + `GetTextureLayout`/`SetTextureLayout`）。 | `engine/rendering/vulkan/vk_device.cpp` |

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

### D4. 同步语义是合同的一部分，钉在 header 注释上

`ReadBuffer` / `CopyTextureToBuffer` v0 是 immediate submit+wait，会 stall GPU。这对 golden /
工具 / 离线验证完全可接受，但**禁止用在逐帧渲染热路径**（直方图、遮挡回读、每帧 GPU→CPU 同步）。

该约束必须写进 `rhi_device.h` 的方法注释，与 `CopyBuffer` / `CopyBufferToTexture` 的
"v0: immediate synchronous copy" 注释风格一致，例如：

```
// v0: synchronous submit+wait. Tooling / validation / offline path only — NOT for per-frame
// readback. Async / frame-delayed readback ring is a future optimization.
```

理由：约束放在合同上，未来有人想拿它做逐帧回读时，第一眼就看到边界，而不是去翻 plan 才发现。

### D5. 只让新 readback 路径做真实 layout snapshot/restore；既有 upload 路径不动

§3 已记录：既有 `CopyBufferToTexture` 硬编码把 final layout 转回 `SHADER_READ_ONLY_OPTIMAL`。
本批的纪律要求只约束**新增**的 `CopyTextureToBuffer`：它必须 snapshot 真实 old layout、copy 后
还原、tracking layout 保持原状（见 §5.2）。

**不顺手重写既有 upload 路径的硬编码**。理由：

- upload 语义下 "传完即 shader-readable" 站得住，强行改它属于无关重构（违反 AGENTS.md #1 最小改动）；
- 把它记成一笔已知债（见下），需要时单开批次清，不扩宽本切片。

已知债（记录，不在本批修）：`CopyBufferToTexture` final layout 应改为 snapshot/restore，与
`CopyTextureToBuffer` 对齐；触发信号 = 出现"upload 后需要保持非 shader-read layout"的真实需求。

### D6. Readback buffer 行布局 v0 = tightly-packed，显式而非默认

golden 逐字节比对**不得依赖隐式紧凑假设**。本批 readback buffer 锁定 tightly-packed
（`bufferRowLength == 0` 语义，行 stride == width × bytesPerPixel），并：

- 在测试里按 `width × bytesPerPixel` 显式计算行 stride 和总字节，不写魔数；
- 在 `CopyTextureToBuffer` 注释和测试注释里写明 "v0 tightly-packed, no row padding"；
- padded / row-pitch readback（D3D12 强制 256-byte row pitch、Vulkan `bufferRowLength` padding）
  是后续工作，与 gpu-resource-bridge 的 padded rowPitch 缺口一起推进。

理由：不显式锁布局，golden 会"换个尺寸/格式就 flaky"——测试本身变成不可靠 oracle。

## 5. Public Contract 预期形态

### 5.1 `RHIDevice`

目标接口（最终命名以实现审阅为准，但语义不可降级）：

```cpp
// v0: synchronous submit+wait readback. Tooling / validation / offline path only —
// NOT for per-frame readback (see D4). Async readback ring is a future optimization.
[[nodiscard]] virtual auto ReadBuffer(BufferHandle handle, std::uint64_t offset,
                                      std::span<std::byte> dst) -> Result<void> = 0;

// v0: synchronous submit+wait. Tooling / validation path only — NOT per-frame (see D4).
// Tightly-packed only — no row padding in v0 (see D6).
[[nodiscard]] virtual auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                               const BufferTextureCopyRegion& region)
    -> Result<void> = 0;
```

说明：

- 上面的同步语义注释是合同的一部分（D4），实现时必须照搬到 `rhi_device.h`，不可省略。
- `ReadBuffer` 只允许 CPU-visible readback buffer；本批要求 `MemoryUsage::GpuToCpu`。
- `CopyTextureToBuffer` 复用 `BufferTextureCopyRegion`，因为该结构已经描述 buffer layout +
  texture subresource/region；需更新注释为双向 buffer/texture copy region，并注明 v0 tightly-packed（D6）。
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
- 该 snapshot/restore 纪律**只约束新增的 `CopyTextureToBuffer`**；既有 `CopyBufferToTexture` 的
  硬编码 final layout 不在本批改动范围（见 D5 已知债）。
- v0 只支持 tightly-packed copy region（无 row padding，见 D6）；padded rowPitch 是后续工作。
- 支持 RGBA8、RGBA16F、R16G16F 当前已支持格式；不支持的格式（含 depth/stencil、压缩格式）返回
  显式错误，不静默跳过。简写对应 RHI 枚举真名：RGBA8 = `R8G8B8A8_UNorm`/`R8G8B8A8_SRGB`，
  RGBA16F = `R16G16B16A16_SFloat`，R16G16F = `R16G16_SFloat`（即 BRDF LUT 的格式）。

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
- `docs/architecture/CODEBASE_REALITY.md`（把 depth/stencil readback、压缩格式 readback、padded
  row-pitch readback 显式标为已知后续缺口；把 readback/golden 从"缺口"更新为已落地 v0）
- 如新增测试入口或 workflow，更新 `README.md` 或相关 docs。

## 7. 实施顺序

1. 写 RED tests：
   - `test_vulkan_texture_readback.cpp` 编译期先要求 `ReadBuffer` / `CopyTextureToBuffer` 存在；
   - D3D12 unsupported test 先要求新增 API override。
2. 扩展 public RHI contract：
   - 增 `ReadBuffer` / `CopyTextureToBuffer`；
   - 同步语义注释（D4）必须随接口一起进 `rhi_device.h`；
   - 更新 mock/fake devices，不能用空成功实现。
3. 实现 Vulkan `ReadBuffer`：
   - 校验 handle、range、memory usage、dst span；
   - map/copy/unmap；失败返回原错误信息。
4. 实现 Vulkan `CopyTextureToBuffer`：
   - 校验 texture/buffer usage、region bounds、byte size；
   - v0 tightly-packed（D6），按 `width × bytesPerPixel` 算 stride，不引入 row padding；
   - 按 D5 做真实 layout snapshot/restore，既有 upload 路径不动；
   - record `vkCmdCopyImageToBuffer`；
   - submit/wait 与 `CopyBufferToTexture` 的错误/device-lost 处理保持一致。
5. 接 D3D12 explicit unsupported overrides，并扩展 existing unsupported GPU test。
6. 实现 deterministic readback integration（逐字节比对必须按 D6 显式算 tightly-packed stride/总字节，不写魔数）：
   - RGBA8 2D texture exact bytes；
   - RGBA16F 2D texture exact bytes；
   - cube texture face/mip exact bytes（可复用现有 cube upload fixture）。
7. 实现 minimal rendering golden smoke：
   - 用 public FrameGraph/RHI 渲染确定颜色到 offscreen transfer-src texture；
   - readback 小区域像素（按 D6 tightly-packed 取像素偏移）；
   - 比较固定字节或小阈值（阈值必须以具名常量写明，不能魔数散落）。
8. 更新 docs（含 CODEBASE_REALITY 把 depth/compressed/padded readback 标为已知后续缺口），跑验证链。

## 8. Stop Conditions

遇到以下情况必须停下来报告，不得自行兜底：

- 当前 RHI layout/state tracking 无法在 `CopyTextureToBuffer` 后定义明确 final state。
- Vulkan backend 需要暴露 `VkImage` / `VkBuffer` 到 public test 才能完成。
- D3D12 新 API 无法以显式 unsupported 接入 public pure virtual。
- golden smoke 只能靠窗口截图或手工肉眼验证。
- 需要引入大型外部图像 diff 框架才能完成本批最小目标。
- 目标格式/尺寸在当前 backend 上无法做到 tightly-packed readback（即被迫引入 row padding 才能
  正确读回）——此时停下报告，不要在 golden 里塞隐式 stride 假设把测试做成 flaky oracle。
- 既有 `CopyBufferToTexture` 的硬编码 layout 行为阻挡了 `CopyTextureToBuffer` 的正确实现——
  停下报告，不要顺手重写 upload 路径（那是 D5 记录的独立债）。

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

## 10. Environment golden 子批（已执行）

本批已把 environment golden 子批折入既有 `test_gpu_real_model_e2e`，没有新起测试入口。该测试继续使用
DamagedHelmet 真实导入链路（glTF → importer sidecars → ResourceRegistry → SceneRenderer），并新增
public RHI offscreen readback 作为机器 oracle：

- 创建 `R8G8B8A8_UNorm` offscreen color target（`ColorAttachment | TransferSrc`）和 readback buffer；
- 复用真实 scene/skybox shader、environment bind group、BRDF LUT、默认 engine environment 和
  DamagedHelmet 材质贴图；
- capture pass 结束时显式把 offscreen color final state 设为 `CopySrc`，随后用
  `CopyTextureToBuffer` + `ReadBuffer` 读取 tightly-packed 像素；
- offscreen capture frame 仍通过 public frame lifecycle 提交，并在同一 command list 尾部写一个
  swapchain clear-to-present pass，避免只渲 offscreen 时 presentation image 停留在 undefined layout。

覆盖的判据：

- skybox readback：采样边缘背景像素，要求 cubemap 输出具有可测空间变化且 alpha 不透明；
- BRDF LUT + material：对比材质 IBL 开/关两张 capture，要求 DamagedHelmet 中心区域出现稳定像素差；
- prefilter roughness sweep：用同四张材质贴图但不同 roughness factor 的测试 bind group 渲染两张
  capture，要求中心区域输出变化，覆盖 shader 中 `roughness * maxPrefilterLod` 的 prefilter LOD 路径；
- default engine environment + DamagedHelmet：同一测试保持 3 帧 swapchain presentation，作为视觉
  regression smoke。

实测 GPU oracle（RTX 2060，本地 `debug-vcpkg-gpu`）：`skyboxRange=574`、
`centerVsSkybox=343.19`、`iblDelta(avg=64.373,max=748)`、
`roughnessDelta(avg=18.397,max=609)`。
