# Batch F（SP-BC Foundation）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.
>
> 类型：可执行实施计划（`plans/`，实现完成后移入 `archive/`）。
> 立档日期：2026-06-21。
> 上位 spec：`docs/plans/batch-sp-bc-environment-lighting-spec.md` §5.1（Batch F — Foundation: U1, U2a, U2b）。

**Goal:** 将 HDR 像素格式（`R16G16B16A16_SFloat`、`R16G16_SFloat`）端到端贯通 resource → RHI（backend-neutral contract）→ Vulkan runtime path，并在 Vulkan backend 中启用 `TextureCube` + multi-mip / multi-layer 的创建、**带 subresource（mip/face）的 buffer→texture 拷贝**与上传——全部由测试证明，渲染帧中尚不可见。**所有公共 RHI enum/desc/validation 改动必须同时记录 D3D12 当前行为与显式 unsupported gate**（见 §Backend Scope Matrix），不得把 Vulkan 私有能力泄漏成上层长期 API。

**Architecture:** 三层扩展，镜像现有 LDR/2D 路径，但拆成 **F0（backend-neutral contract）/ F1（Vulkan texture + copy subresource）/ F2（honest validation gates）** 三个子批（见 §批次结构）：(1) 公共 contract：`resource::TextureFormat` enum + `.ducttexture` v0 序列化 + `gpu_texture_cache` 格式映射 + `rhi::Format` enum + `TextureDesc`/`BufferTextureCopyRegion` 的 `Validate()` cube/mip/subresource 规则；(2) Vulkan runtime：`vk_texture.cpp` 的 cube/mip `VkImage`/`VkImageView` 创建 + `vk_device.cpp` `CopyBufferToTexture` 的 format/mip/layer 透传 + `GPUResourceBridge::UploadTexture2D` 的 rowPitch 按格式泛化；(3) 验证口径：诚实 non-readback gate（创建/上传/拷贝命令路径证明），不写 sample-back / 像素 delta（当前 public RHI 无 texture readback API）。不建新 wrapper、不走捷径——每层获得真实能力。不动 set 0/1 bind group、不动核心 BRDF、不动 scene pass 序列（守宏观路线图 §4 接缝契约）。

**Tech Stack:** C++20, Vulkan 1.3, GoogleTest, CMake（`duct_add_gtest`），PowerShell 构建 via `tools/with_msvc_env.ps1` + `tools/run_with_watchdog.ps1`。

**Conventions (AGENTS.md):** `duct::<module>` namespace，`PascalCase` 类型，`snake_case.h/.cpp` 文件，所有可失败操作 `Result<T>`（不用 bool/nullptr 判错，不用靜默 fallback），4 空格缩进，100 列上限。Conventional Commits，英文：`type(scope): subject`。

---

## Backend Scope Matrix（P1-1 修正）

> **背景**：`docs/architecture/01-core/03a-rendering-rhi.md` 明确要求公共 RHI contract **backend-neutral**，且 D3D12 已是 public backend（clear-present slice，adapter/presentation/`ResourceState`/DXIL 校验已接通，command/resource/draw path 显式返回 unsupported）。本批改动 public RHI enum/desc/validation，**必须**对每条公共改动声明 D3D12 当前行为，否则会把 Vulkan-only 假设污染成上层长期合约。

| 公共 RHI 改动 | Vulkan（本批落地） | D3D12（本批不实现，但必须显式声明） |
|------|------|------|
| `Format::R16G16_SFloat` 新增 | `ToVkFormat → VK_FORMAT_R16G16_SFLOAT` | 等价 `DXGI_FORMAT_R16G16_FLOAT`；本批不接 D3D12 format 映射，但 enum 是 backend-neutral，D3D12 parity batch 补 `ToDxgiFormat`。enum 新增不破坏 D3D12 clear-present（D3D12 不消费该 enum）。 |
| `TextureDesc` cube/mip/arrayLayers 校验 | `vk_texture.cpp` 真实创建 | `Validate()` 是 backend-neutral，对 D3D12 同样生效（纯 desc 校验，无 backend 调用）；D3D12 device 的 `CreateTexture` 仍返回显式 unsupported（command/resource path 未接），不回退、不破坏 clear-present。 |
| `BufferTextureCopyRegion` subresource/format 放宽 | `vk_device.cpp` `CopyBufferToTexture` 透传 mip/layer/format | `Validate()` backend-neutral；D3D12 copy path 仍显式 unsupported。本批不实现 D3D12 copy。 |
| `RHIFeatureProfile` | 不在本批新增 cube/HDR 能力宣称 | 不变；D3D12 profile 不宣称 bind group/resource path（保持现状）。 |

**D3D12 门槛（本批必须保证）**：
1. 公共 contract 改动后，D3D12 backend 仍能编译、`duct_test_vulkan_clear` 的 D3D12 对位（如有 `duct_test_d3d12_clear`）仍通过，clear-present slice 不回退。
2. D3D12 `CreateTexture`/`CopyBufferToTexture` 对 cube/HDR 输入返回**显式 unsupported `Result` 错误**，不静默成功、不崩溃。F0 增加一条 D3D12 unsupported-gate 单测断言此行为（见 Task F0-d）。
3. **后续 parity batch（不在本批）** 覆盖：D3D12 texture/cube/format 创建、DXIL/HLSL skybox+IBL shader、root signature set=2、resource state/copy path。本批只立 scope，不实现。

---

## 批次结构（F0 / F1 / F2，P1 修正后的拆分）

原计划把 F 当成一个扁平 9-task 流，混淆了「公共 backend-neutral contract」与「Vulkan-only runtime」，并把验证降级为假完成。重新拆为三个子批，每个子批独立可验证：

| 子批 | 范围 | Task | 独立验证（诚实口径） |
|------|------|------|------|
| **F0 — backend-neutral contract** | `rhi::Format` enum、`resource::TextureFormat` enum + `.ducttexture` 序列化、`gpu_texture_cache` 映射、`TextureDesc` cube/mip 校验、`BufferTextureCopyRegion` subresource/format 校验、D3D12 unsupported gate | Task 1, 3, 4, 5, 6, **F0-c（copy region 校验）**, **F0-d（D3D12 gate）** | 大部分非 GPU 单测：enum round-trip、`ToVkFormat` 真实映射、cache 真实映射（mock device）、`Validate()` 正负向、copy region mip/layer 正负向。**D3D12 unsupported gate 是 GPU/window-gated 集成测试**（Task 6c，`d3d12;gpu;window` label + `DUCT_ENABLE_GPU_TESTS` gate，需 D3D12 adapter），不在默认非 GPU CI 覆盖 |
| **F1 — Vulkan texture + copy subresource** | `vk_texture.cpp` cube/mip 创建、`vk_device.cpp` `CopyBufferToTexture` format/mip/layer 透传、mock device bpp 修正、`UploadTexture2D` rowPitch 泛化 | Task 2, 7, **F1-a（vk copy subresource）**, 8 | `ToVkFormat` 单测（非 GPU）+ mock copy region bpp/mip/layer 单测（非 GPU）+ Task 9 GPU 集成测试（创建 + 多 face/mip 上传，**命令路径证明**） |
| **F2 — honest validation gates** | 明确验收口径：创建/上传/拷贝成功 + 无 validation layer 报错，**不** sample-back、**不**像素 delta（无 readback API） | Task 9（口径修正） | GPU 测试断言：cube 创建 OK、6 face × N mip 上传 OK、validation layer 无报错。sample-back / readback 列为 future-line 显式 TODO，不冒充本批验收 |

**验证策略（F2，P1-3 修正）**：当前 public RHI **没有 texture readback API**。因此本批与后续 IBL 验收**不得**写「采样返回预期颜色」或「亮度 delta > 阈值」作为通过条件——那会是假完成。两个合法选项：
- **(选定) honest non-readback gate**：验收 = 创建成功 + 上传/拷贝命令成功提交 + validation layer 零报错 + 公共 desc/copy 校验正负向单测全绿。这证明「能力真实存在且命令路径打通」，不伪称「肉眼/像素验证」。
- (未选) 先建 readback/screenshot-capture foundation：成本更高，留作独立 batch；若未来 IBL 要做像素 delta 验收，必须先落这条地基。spec 的「亮度 delta vs 常数环境基线」验收在 readback foundation 落地前不可执行，已在 spec 同步修正。

---

## 文件结构

**新建：**
- `tests/unit/rendering_vulkan/test_vk_common_format.cpp` — 非 GPU 单测：`ToVkFormat(Format::R16G16_SFloat)` / `R16G16B16A16_SFloat` 真实映射断言（vk_common.h 是 header-only inline，无需 device）。
- `tests/unit/rendering/test_gpu_bridge_upload_validation.cpp`（或并入已有 `test_gpu_bridge_types.cpp`）— 非 GPU 单测：用 `MockRHIDevice` 构造 bridge，断言 `UploadTexture2D` 的 format-derived rowPitch/bpp 校验（RGBA8/RGBA16F/R16G16 + Undefined 报错 + rowPitch < width*bpp 报错）。
- `tests/integration/rendering/test_vulkan_cube_texture.cpp` — GPU 集成测试：cube+mip 创建、6 face × N mip 上传（**命令路径证明，非 sample-back**）（受 `DUCT_ENABLE_GPU_TESTS` 开关控制）。

**修改：**
- `engine/rendering/rhi/rhi_types.h` — enum `Format` 增 `R16G16_SFloat`。
- `engine/rendering/vulkan/vk_common.h` — `ToVkFormat` 增 `R16G16_SFloat → VK_FORMAT_R16G16_SFLOAT` 分支。
- `engine/rendering/vulkan/vk_device.cpp` — format probe（约 44 行附近）增反向映射 `VK_FORMAT_R16G16_SFLOAT → Format::R16G16_SFloat`；**`CopyBufferToTexture`（约 1962/2057 行）放开 RGBA8-only 限制，按 format 派生 bpp，透传 `region.subresource.mipLevel`/`arrayLayer` 与 `bufferRowLength` 到 `VkBufferImageCopy`**（F1-a）。
- `engine/resource/resource_types/texture_resource.h` — enum `TextureFormat` 增 `R16G16B16A16_SFloat`、`R16G16_SFloat`。
- `engine/resource/resource_types/texture_resource.cpp` — 为两种新格式扩展 `GetTextureFormatValue` / `TextureFormatFromValue` / `GetTextureFormatBytesPerPixel`（分别 8 和 4 字节/像素）。
- `engine/rendering/scene_renderer/gpu_texture_cache.cpp` — 格式 switch（约 56-68 行）增两个新分支。
- `engine/rendering/rhi/rhi_resource_desc.h` — (1) 把 `TextureCube not yet implemented` 的 early-return 替换为真实校验（cube 要求 `width==height`、`arrayLayers==6`、`mipLevels>=1`、`depth==1`）；`Texture1D`/`Texture3D` 的 "not yet implemented" 不动。(2) **`Validate(BufferTextureCopyRegion)` 放开 `mipLevel != 0`/`arrayLayer != 0`/`bufferRowLength != 0`/`bufferImageHeight != 0` 的硬拒绝，改为真实范围/语义校验**（F0-c）；`bufferOffset` 对齐校验由「写死 4 字节 for RGBA8」改为格式无关的最小对齐或移交调用方按 bpp 校验。
- `engine/rendering/vulkan/vk_texture.h` — 增 `mipLevels_`、`arrayLayers_`、`dimension_` 字段 + accessors。
- `engine/rendering/vulkan/vk_texture.cpp` — 移除三处 "must be 1" 守卫；`dimension` 分派到 `VK_IMAGE_VIEW_TYPE_2D` vs `_CUBE`；cube 置 `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT` flag；`mipLevels`/`arrayLayers` 透传到 `VkImageCreateInfo` 和 `VkImageViewCreateInfo`。
- `engine/rendering/gpu_bridge/gpu_resource_bridge.h` / `.cpp` — `TextureUploadRequest` 增 `format` 字段；rowPitch 校验（约 144 行）从硬编码 `width*4` 泛化为按 format 派生 bytes-per-pixel。**本批只接受紧密打包**（`rowPitch == 0 || rowPitch == width*bpp`）；带 padding 的 `rowPitch > width*bpp` **显式拒绝**，因为 bridge 的 `BufferTextureCopyRegion` 当前**不填 `bufferRowLength`**（`gpu_resource_bridge.cpp:180` 只填 width/height/depth），接受 padding 会静默错行。padded rowPitch + `bufferRowLength` 透传是 future-line。
- `tests/shared/rendering/mock_rhi_device.h` — **`CopyBufferToTexture` 的 `copySize` 从写死 `* 4U`（RGBA8 bpp）改为按 dst texture `desc.format` 派生 bpp**（F1，否则 mock 对 RGBA16F copy 的 bounds 校验错误）。
- `tests/unit/rendering/test_rhi_resource_desc.cpp` — 将 `TextureCubeNotYetImplemented` 测试更新为 cube 合法校验（重命名为 `TextureCubeDescIsValid`）；增 mip/arrayLayer 校验测试；**增 `BufferTextureCopyRegion` mip/layer/rowLength 正负向校验测试**（F0-c）；**增 D3D12 unsupported-gate 断言**（F0-d，若 D3D12 device 可在非 GPU 下构造）。
- `tests/unit/resource/test_texture_resource.cpp`（或 `test_texture_resource_format.cpp`）— 增 HDR round-trip 测试。
- `tests/unit/rendering/test_gpu_texture_cache.cpp` — **改为用 `MockRHIDevice` 真实验证 cache 对 HDR 格式映射到非 Undefined RHI format 并成功 upload，而非仅断言 resource enum != Unknown**（P2-5）。
- `tests/unit/rendering_vulkan/CMakeLists.txt` — 注册 `duct_test_vk_common_format`。
- `tests/unit/rendering/CMakeLists.txt` — 注册新增 mock-based upload 校验测试。
- `tests/integration/rendering/CMakeLists.txt` — 注册 `duct_test_vulkan_cube_texture`（GPU-gated）。

**职责范围：** 每个被修改的文件保持其当前单一职责；只扩展现有 switch/校验逻辑，不新增抽象层（AGENTS.md #8：不建薄 wrapper）。

---

## Task 1: 在 RHI `Format` enum 中增 `R16G16_SFloat`

**Files:**
- 修改：`engine/rendering/rhi/rhi_types.h:16-24`
- 测试：`tests/unit/rendering/test_rhi_resource_desc.cpp`（已有测试 `HdrSceneColorTextureDescIsValid` 证明 `R16G16B16A16_SFloat` 已通过 Validate；我们为其增加一个 `R16G16_SFloat` 的同类测试）。

- [ ] **Step 1: 写失败的测试**

在 `tests/unit/rendering/test_rhi_resource_desc.cpp` 中（`HdrSceneColorTextureDescIsValid` 之后）添加：

```cpp
TEST(RhiResourceDesc, R16G16SFloatTextureDescIsValid) {
    const duct::rhi::TextureDesc desc{
        .width = 256,
        .height = 256,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = duct::rhi::Format::R16G16_SFloat,
        .dimension = duct::rhi::TextureDimension::Texture2D,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "brdf_lut",
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}
```

- [ ] **Step 2: 运行测试，确认失败**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_resource_desc
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_rhi_resource_desc --output-on-failure
```
Expected: FAIL——编译失败，`duct::rhi::Format::R16G16_SFloat` 未定义。

- [ ] **Step 3: 添加 enum 值**

在 `engine/rendering/rhi/rhi_types.h` 中，扩展 `Format` enum（在 `R16G16B16A16_SFloat` 之后）：

```cpp
enum class Format : std::uint32_t {
    Undefined = 0,
    B8G8R8A8_UNorm,
    R8G8B8A8_UNorm,
    B8G8R8A8_SRGB,
    R8G8B8A8_SRGB,
    R16G16B16A16_SFloat,
    R16G16_SFloat,
    D32_SFloat,
    D16_UNorm,
};
```

- [ ] **Step 4: 运行测试，确认通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_resource_desc
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_rhi_resource_desc --output-on-failure
```
Expected: PASS.

- [ ] **Step 5: Commit**

```powershell
git add engine/rendering/rhi/rhi_types.h tests/unit/rendering/test_rhi_resource_desc.cpp
git commit -m "feat(rhi): add R16G16_SFloat format enum for BRDF LUT"
```

---

## Task 2: 在 Vulkan backend 中映射 `R16G16_SFloat → VK_FORMAT_R16G16_SFLOAT`

> **F1。P2-5 修正**：原计划用 `R16G16SFloatEnumValueDistinct`（只断言 enum 互不相等）冒充验证——它根本不触及 `ToVkFormat`，是假红绿。`ToVkFormat` 是 `vk_common.h` 的 header-only `inline` 函数，不需要 `VkDevice`，可在非 GPU 单测中直接调用并断言真实映射。`tests/unit/rendering_vulkan/` 已有同类非 GPU vulkan 单测目标，新增一个即可。

**Files:**
- 修改：`engine/rendering/vulkan/vk_common.h:99-115`
- 修改：`engine/rendering/vulkan/vk_device.cpp:44-45`（反向 probe）
- 新建：`tests/unit/rendering_vulkan/test_vk_common_format.cpp`
- 修改：`tests/unit/rendering_vulkan/CMakeLists.txt`（注册 `duct_test_vk_common_format`）

- [ ] **Step 1: 写失败的测试（真实映射断言，非 GPU）**

新建 `tests/unit/rendering_vulkan/test_vk_common_format.cpp`：

```cpp
#include "engine/rendering/vulkan/vk_common.h"

#include <gtest/gtest.h>

#include <vulkan/vulkan.h>

TEST(VkCommonFormat, R16G16SFloatMapsToVkFormat) {
    EXPECT_EQ(duct::rhi::vulkan::ToVkFormat(duct::rhi::Format::R16G16_SFloat),
              VK_FORMAT_R16G16_SFLOAT);
}

TEST(VkCommonFormat, Rgba16fMapsToVkFormat) {
    EXPECT_EQ(duct::rhi::vulkan::ToVkFormat(duct::rhi::Format::R16G16B16A16_SFloat),
              VK_FORMAT_R16G16B16A16_SFLOAT);
}
```

> 注：确认 `ToVkFormat` 的实际命名空间/签名后微调（`duct::rhi::vulkan::ToVkFormat` 为占位，按 `vk_common.h` 实际声明对齐）。该测试链接 Vulkan headers，但**不创建 device**，因此在无 GPU 的 CI 上也能跑——这是真实行为测试。

- [ ] **Step 2: 运行测试，确认失败**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_vk_common_format
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_vk_common_format --output-on-failure
```
Expected: FAIL——`R16G16_SFloat` 在 `ToVkFormat` 中尚未映射（落到 default/`VK_FORMAT_UNDEFINED`）。

- [ ] **Step 3: 添加 Vulkan 格式映射**

在 `engine/rendering/vulkan/vk_common.h` 的 `ToVkFormat` 中（`R16G16B16A16_SFloat` 分支之后）扩展：

```cpp
    case Format::R16G16B16A16_SFloat:
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Format::R16G16_SFloat:
        return VK_FORMAT_R16G16_SFLOAT;
```

在 `engine/rendering/vulkan/vk_device.cpp`（约 44 行，swapchain 格式选择用的反向 probe）添加：

```cpp
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return Format::R16G16B16A16_SFloat;
    case VK_FORMAT_R16G16_SFLOAT:
        return Format::R16G16_SFloat;
```

- [ ] **Step 4: 运行测试，确认通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_vk_common_format
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_vk_common_format --output-on-failure
```
Expected: PASS（两个映射断言均通过——真实证明 `ToVkFormat` 对 HDR 格式正确）。

- [ ] **Step 5: Commit**

```powershell
git add engine/rendering/vulkan/vk_common.h engine/rendering/vulkan/vk_device.cpp tests/unit/rendering_vulkan/test_vk_common_format.cpp tests/unit/rendering_vulkan/CMakeLists.txt
git commit -m "feat(vulkan): map R16G16_SFloat to VK_FORMAT_R16G16_SFLOAT"
```

---

## Task 3: 在 `resource::TextureFormat` enum 中增 HDR 格式

**Files:**
- 修改：`engine/resource/resource_types/texture_resource.h:14-18`
- 测试：`tests/unit/resource/test_texture_resource.cpp`

- [ ] **Step 1: 写失败的测试**

在 `tests/unit/resource/test_texture_resource.cpp` 中添加：

```cpp
TEST(TextureResource, R16G16B16A16SFloatBytesPerPixel) {
    std::vector<std::byte> pixels(32, std::byte{0x00}); // 2x2 * 8 = 32
    duct::resource::TextureResource tex(
        2, 2, duct::resource::TextureFormat::R16G16B16A16_SFloat, std::move(pixels));
    EXPECT_TRUE(tex.GetFormat() == duct::resource::TextureFormat::R16G16B16A16_SFloat);
    EXPECT_TRUE(tex.GetBytesPerPixel() == 8);
    EXPECT_TRUE(tex.GetByteSize() == 32);
}

TEST(TextureResource, R16G16SFloatBytesPerPixel) {
    std::vector<std::byte> pixels(16, std::byte{0x00}); // 2x2 * 4 = 16
    duct::resource::TextureResource tex(2, 2,
                                        duct::resource::TextureFormat::R16G16_SFloat,
                                        std::move(pixels));
    EXPECT_TRUE(tex.GetFormat() == duct::resource::TextureFormat::R16G16_SFloat);
    EXPECT_TRUE(tex.GetBytesPerPixel() == 4);
    EXPECT_TRUE(tex.GetByteSize() == 16);
}
```

- [ ] **Step 2: 运行测试，确认失败**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_texture_resource
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_texture_resource --output-on-failure
```
Expected: FAIL——编译失败，`R16G16B16A16_SFloat` / `R16G16_SFloat` 不是 `resource::TextureFormat` 的成员。

- [ ] **Step 3: 扩展 enum 及三个 helper**

在 `engine/resource/resource_types/texture_resource.h` 中：

```cpp
enum class TextureFormat : std::uint8_t {
    Unknown = 0,
    R8G8B8A8_UNorm,
    R8G8B8A8_SRGB,
    R16G16B16A16_SFloat,
    R16G16_SFloat,
};
```

在 `engine/resource/resource_types/texture_resource.cpp` 的匿名 namespace 中扩展三个 helper：

```cpp
[[nodiscard]] auto GetTextureFormatValue(duct::resource::TextureFormat format) noexcept
    -> std::uint32_t {
    switch (format) {
    case duct::resource::TextureFormat::R8G8B8A8_UNorm:
        return 0;
    case duct::resource::TextureFormat::R8G8B8A8_SRGB:
        return 1;
    case duct::resource::TextureFormat::R16G16B16A16_SFloat:
        return 2;
    case duct::resource::TextureFormat::R16G16_SFloat:
        return 3;
    case duct::resource::TextureFormat::Unknown:
        return std::numeric_limits<std::uint32_t>::max();
    }
    return std::numeric_limits<std::uint32_t>::max();
}

[[nodiscard]] auto TextureFormatFromValue(std::uint32_t value) noexcept
    -> duct::resource::TextureFormat {
    switch (value) {
    case 0:
        return duct::resource::TextureFormat::R8G8B8A8_UNorm;
    case 1:
        return duct::resource::TextureFormat::R8G8B8A8_SRGB;
    case 2:
        return duct::resource::TextureFormat::R16G16B16A16_SFloat;
    case 3:
        return duct::resource::TextureFormat::R16G16_SFloat;
    default:
        return duct::resource::TextureFormat::Unknown;
    }
}

[[nodiscard]] auto GetTextureFormatBytesPerPixel(duct::resource::TextureFormat format) noexcept
    -> std::uint32_t {
    switch (format) {
    case duct::resource::TextureFormat::R8G8B8A8_UNorm:
    case duct::resource::TextureFormat::R8G8B8A8_SRGB:
        return 4;
    case duct::resource::TextureFormat::R16G16B16A16_SFloat:
        return 8;
    case duct::resource::TextureFormat::R16G16_SFloat:
        return 4;
    case duct::resource::TextureFormat::Unknown:
        return 0;
    }
    return 0;
}
```

- [ ] **Step 4: 运行测试，确认通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_texture_resource
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_texture_resource --output-on-failure
```
Expected: PASS.

- [ ] **Step 5: Commit**

```powershell
git add engine/resource/resource_types/texture_resource.h engine/resource/resource_types/texture_resource.cpp tests/unit/resource/test_texture_resource.cpp
git commit -m "feat(resource): add R16G16B16A16_SFloat and R16G16_SFloat texture formats"
```

---

## Task 4: HDR `.ducttexture` round-trip（写入 → 读回）

**Files:**
- 测试：`tests/unit/resource/test_texture_resource_format.cpp`（已有文件含 VFS + round-trip harness）。

- [ ] **Step 1: 写失败的测试**

在 `tests/unit/resource/test_texture_resource_format.cpp` 中（紧邻已有 `MakeUnormTexture` helper）：

```cpp
auto MakeRgba16fTexture() -> duct::resource::TextureResource {
    // 2x2 RGBA16F = 2*2*8 = 32 bytes. Fill with a recognizable pattern:
    // each pixel = (R=1.0, G=0.5, B=0.25, A=1.0) as half-float bits.
    // half(1.0)=0x3C00, half(0.5)=0x3800, half(0.25)=0x3400, half(1.0)=0x3C00.
    std::vector<std::byte> pixels(32);
    const std::uint16_t px[4] = {0x3C00, 0x3800, 0x3400, 0x3C00};
    for (int i = 0; i < 4; ++i) {
        std::memcpy(pixels.data() + i * 8, px, 8);
    }
    return duct::resource::TextureResource(
        2, 2, duct::resource::TextureFormat::R16G16B16A16_SFloat, std::move(pixels));
}

TEST(TextureResourceFormat, Rgba16fRoundTrip) {
    auto tex = MakeRgba16fTexture();
    auto writeResult = duct::resource::WriteTextureToBytes(tex);
    ASSERT_TRUE(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(
            std::span<const std::byte>(bytes));
    ASSERT_TRUE(loadResult.IsOk());
    auto loaded = std::move(loadResult).Unwrap();

    EXPECT_TRUE(loaded.GetWidth() == 2);
    EXPECT_TRUE(loaded.GetHeight() == 2);
    EXPECT_TRUE(loaded.GetFormat() == duct::resource::TextureFormat::R16G16B16A16_SFloat);
    EXPECT_TRUE(loaded.GetBytesPerPixel() == 8);
    EXPECT_TRUE(loaded.GetByteSize() == 32);
    EXPECT_TRUE(std::memcmp(loaded.GetData().data(), tex.GetData().data(), 32) == 0);
}

TEST(TextureResourceFormat, R16G16SFloatRoundTrip) {
    // 2x2 R16G16 = 2*2*4 = 16 bytes.
    std::vector<std::byte> pixels(16, std::byte{0x42});
    duct::resource::TextureResource tex(2, 2,
                                        duct::resource::TextureFormat::R16G16_SFloat,
                                        std::move(pixels));
    auto writeResult = duct::resource::WriteTextureToBytes(tex);
    ASSERT_TRUE(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(
            std::span<const std::byte>(bytes));
    ASSERT_TRUE(loadResult.IsOk());
    auto loaded = std::move(loadResult).Unwrap();

    EXPECT_TRUE(loaded.GetFormat() == duct::resource::TextureFormat::R16G16_SFloat);
    EXPECT_TRUE(loaded.GetBytesPerPixel() == 4);
    EXPECT_TRUE(loaded.GetByteSize() == 16);
    EXPECT_TRUE(std::memcmp(loaded.GetData().data(), tex.GetData().data(), 16) == 0);
}
```

- [ ] **Step 2: 运行测试，确认失败**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_texture_resource_format
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_texture_resource_format --output-on-failure
```
Expected: FAIL——`WriteTextureToBytes` / `LoadFromBytes` 尚不识别新格式值（Task 3 落成后即可通过；如果 Task 3 已 commit，此测试可能直接 PASS。如果因 `memcpy` 找不到而编译失败，在测试文件顶部加 `#include <cstring>`）。

- [ ] **Step 3: 无需实现变更（Task 3 已完成后）**

`WriteTextureToBytes` 和 `LoadFromBytes` 已使用 `GetTextureFormatValue` / `TextureFormatFromValue` / `GetTextureFormatBytesPerPixel`——Task 3 的 helper 扩展已足够。如果因缺少 `#include <cstring>` 编译失败，在测试文件中补上。

- [ ] **Step 4: 运行测试，确认通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_texture_resource_format
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_texture_resource_format --output-on-failure
```
Expected: PASS.

- [ ] **Step 5: Commit**

```powershell
git add tests/unit/resource/test_texture_resource_format.cpp
git commit -m "test(resource): HDR .ducttexture round-trip for RGBA16F and R16G16"
```

---

## Task 5: 在 `gpu_texture_cache` 中映射 HDR 格式

> **F0。P2-5 修正**：原计划的 `MapsRgba16fFormat` 只断言 `resource::TextureFormat::R16G16B16A16_SFloat != Unknown`——它根本不调用 cache，不证明映射。`MockRHIDevice` 已支持 `CreateTexture` + `CopyBufferToTexture`（见 `tests/shared/rendering/mock_rhi_device.h`），可在非 GPU 单测中真实驱动 cache 的 upload 路径，断言 HDR `TextureResource` 被映射到非 `Undefined` 的 RHI format 并成功上传。

**Files:**
- 修改：`engine/rendering/scene_renderer/gpu_texture_cache.cpp:56-68`
- 测试：`tests/unit/rendering/test_gpu_texture_cache.cpp`（用 `MockRHIDevice` 真实验证）

- [ ] **Step 1: 写失败的测试（mock 驱动真实映射路径）**

在 `tests/unit/rendering/test_gpu_texture_cache.cpp` 中添加（按 cache 的实际公共 API 与已有 mock-based 测试对齐）：

```cpp
// 真实验证：cache 必须接受 RGBA16F TextureResource，映射到非 Undefined RHI format，
// 并通过 mock device 成功创建 + 上传。不再用 enum != Unknown 这种假断言。
TEST(GpuTextureCache, UploadsRgba16fViaMockDevice) {
    duct::test::MockRHIDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridgeResult.IsOk()) << bridgeResult.GetMessage();
    auto bridge = std::move(bridgeResult).Unwrap();
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);

    // 2x2 RGBA16F = 2*2*8 = 32 bytes。通过 resource 系统得到 typed handle
    // （复用已有 mock-based cache 测试的 handle 构造 helper）。
    auto handle = MakeTextureHandle(
        2, 2, duct::resource::TextureFormat::R16G16B16A16_SFloat); // per existing helper

    auto result = cache.GetOrUpload(handle); // 按真实 GetOrUpload 签名对齐
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    // 断言 mock 确实收到纹理创建 + copy 调用（mock 暴露 counter）。
    EXPECT_GE(device.GetTextureCreateCount(), 1u);
    EXPECT_GE(device.GetCopyToTexCount(), 1u);
}

TEST(GpuTextureCache, RejectsUnknownFormat) {
    duct::test::MockRHIDevice device;
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(device);
    ASSERT_TRUE(bridgeResult.IsOk());
    auto bridge = std::move(bridgeResult).Unwrap();
    duct::scene_renderer::GpuTextureCache cache(device, *bridge);
    auto handle = MakeTextureHandle(2, 2, duct::resource::TextureFormat::Unknown);
    auto result = cache.GetOrUpload(handle);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("Unknown") != std::string::npos);
}
```

> 注：`GpuTextureCache` 真实构造是 `(rhi::RHIDevice&, gpu::GPUResourceBridge&)`，`GetOrUpload` 接受 `resource::ResourceHandle<resource::TextureResource>`（见 `gpu_texture_cache.h:41,49`）——按这个真实签名对齐，不是无参构造。mock 计数是 `GetTextureCreateCount()` / `GetCopyToTexCount()`（注意是 `Tex` 不是 `Texture`，见 `mock_rhi_device.h:520,528`）。若 handle 构造需走 resource registry，复用已有 cache 测试的 helper；仍须真实驱动一次 HDR 上传，不得退回 enum 断言。

- [ ] **Step 2: 运行测试，确认失败**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_texture_cache
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_gpu_texture_cache --output-on-failure
```
Expected: FAIL——cache 的格式 switch 对 `R16G16B16A16_SFloat` 落到 `Unknown` 分支报错。

- [ ] **Step 3: 扩展格式 switch**

在 `engine/rendering/scene_renderer/gpu_texture_cache.cpp` 中扩展 switch（约 56-68 行）：

```cpp
    switch (texture.GetFormat()) {
    case resource::TextureFormat::R8G8B8A8_UNorm:
        rhiFormat = rhi::Format::R8G8B8A8_UNorm;
        break;
    case resource::TextureFormat::R8G8B8A8_SRGB:
        rhiFormat = rhi::Format::R8G8B8A8_SRGB;
        break;
    case resource::TextureFormat::R16G16B16A16_SFloat:
        rhiFormat = rhi::Format::R16G16B16A16_SFloat;
        break;
    case resource::TextureFormat::R16G16_SFloat:
        rhiFormat = rhi::Format::R16G16_SFloat;
        break;
    case resource::TextureFormat::Unknown:
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            ErrorCode::InvalidData, "GpuTextureCache: unsupported TextureFormat::Unknown");
    }
```

- [ ] **Step 4: 运行测试，确认通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_texture_cache
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_gpu_texture_cache --output-on-failure
```
Expected: PASS.

- [ ] **Step 5: Commit**

```powershell
git add engine/rendering/scene_renderer/gpu_texture_cache.cpp tests/unit/rendering/test_gpu_texture_cache.cpp
git commit -m "feat(scene_renderer): map HDR texture formats in gpu_texture_cache"
```

---

## Task 6: 在 RHI `Validate` 中启用 `TextureCube` 校验

**Files:**
- 修改：`engine/rendering/rhi/rhi_resource_desc.h:263-268`
- 测试：`tests/unit/rendering/test_rhi_resource_desc.cpp:116-125`

- [ ] **Step 1: 写失败的测试（替换 "not yet implemented" 测试）**

在 `tests/unit/rendering/test_rhi_resource_desc.cpp` 中，替换 `TextureCubeNotYetImplemented`：

```cpp
TEST(RhiResourceDesc, TextureCubeDescIsValid) {
    const duct::rhi::TextureDesc desc{
        .width = 64,
        .height = 64,
        .depth = 1,
        .mipLevels = 6,
        .arrayLayers = 6,
        .format = duct::rhi::Format::R16G16B16A16_SFloat,
        .dimension = duct::rhi::TextureDimension::TextureCube,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "env_cubemap",
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, TextureCubeNonSquareFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 128;
    desc.arrayLayers = 6;
    desc.mipLevels = 1;
    desc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    desc.dimension = duct::rhi::TextureDimension::TextureCube;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("width == height") != std::string_view::npos);
}

TEST(RhiResourceDesc, TextureCubeWrongArrayLayersFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.arrayLayers = 1;
    desc.mipLevels = 1;
    desc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    desc.dimension = duct::rhi::TextureDimension::TextureCube;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("arrayLayers == 6") != std::string_view::npos);
}
```

- [ ] **Step 2: 运行测试，确认失败**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_resource_desc
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_rhi_resource_desc --output-on-failure
```
Expected: FAIL——`TextureCubeDescIsValid` 被 "TextureCube not yet implemented" 拒绝；两个负向测试以错误原因通过（同一消息）。

- [ ] **Step 3: 把 early-return 替换为真实校验**

在 `engine/rendering/rhi/rhi_resource_desc.h` 中，替换 `TextureCube` 块（约 263-268 行）：

```cpp
    if (desc.dimension == TextureDimension::TextureCube) {
        if (desc.width != desc.height) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TextureDesc: TextureCube requires width == height");
        }
        if (desc.arrayLayers != 6) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TextureDesc: TextureCube requires arrayLayers == 6");
        }
        if (desc.depth != 1) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "TextureDesc: TextureCube requires depth == 1");
        }
    }
```

- [ ] **Step 4: 运行测试，确认通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_resource_desc
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_rhi_resource_desc --output-on-failure
```
Expected: PASS（三个新测试全部通过）。

- [ ] **Step 5: Commit**

```powershell
git add engine/rendering/rhi/rhi_resource_desc.h tests/unit/rendering/test_rhi_resource_desc.cpp
git commit -m "feat(rhi): enable TextureCube validation with square + 6-layer rules"
```

---

## Task 6b（F0-c）: 放开 `BufferTextureCopyRegion` 的 subresource / format 校验

> **P1-2 修正（关键）**：spec §5.1.3 称「`TextureUploadRequest` 已有 `mipLevel`/`arrayLayer`，只缺调用方循环和 rowPitch」——**这是错的**。`rhi_resource_desc.h` 的 `Validate(BufferTextureCopyRegion)` 当前**硬拒绝** `mipLevel != 0`、`arrayLayer != 0`、`bufferRowLength != 0`、`bufferImageHeight != 0`，且 `bufferOffset` 对齐写死「4-byte for RGBA8」。不放开这条，任何 face/mip/HDR 上传在 RHI 校验层就被拒，cube 上传根本进不到 Vulkan。此 Task 是 F1（vk copy）与 U2b（上传循环）的**前置硬依赖**。

**Files:**
- 修改：`engine/rendering/rhi/rhi_resource_desc.h`（`Validate(BufferTextureCopyRegion)`，约 250-300 行）
- 测试：`tests/unit/rendering/test_rhi_resource_desc.cpp`

- [ ] **Step 1: 写失败的测试（正负向）**

在 `tests/unit/rendering/test_rhi_resource_desc.cpp` 中添加：

```cpp
TEST(RhiResourceDesc, CopyRegionWithMipAndArrayLayerIsValid) {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;       // tightly packed still allowed
    region.subresource.mipLevel = 2;  // previously rejected
    region.subresource.arrayLayer = 4; // previously rejected (cube face)
    region.width = 16;
    region.height = 16;
    region.depth = 1;
    const auto result = duct::rhi::Validate(region);
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(RhiResourceDesc, CopyRegionWithExplicitRowLengthIsValid) {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferRowLength = 64; // >= width, previously rejected outright
    region.width = 16;
    region.height = 16;
    region.depth = 1;
    const auto result = duct::rhi::Validate(region);
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(RhiResourceDesc, CopyRegionRowLengthSmallerThanWidthFails) {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferRowLength = 8; // < width -> invalid
    region.width = 16;
    region.height = 16;
    region.depth = 1;
    const auto result = duct::rhi::Validate(region);
    EXPECT_TRUE(result.IsErr());
}
```

- [ ] **Step 2: 运行测试，确认失败**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_resource_desc
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_rhi_resource_desc --output-on-failure
```
Expected: FAIL——`mipLevel != 0` / `arrayLayer != 0` / `bufferRowLength != 0` 被当前 early-return 拒绝。

- [ ] **Step 3: 替换硬拒绝为真实校验**

在 `engine/rendering/rhi/rhi_resource_desc.h` 的 `Validate(BufferTextureCopyRegion)` 中，**删除**以下四个 early-return（mipLevel/arrayLayer/bufferRowLength/bufferImageHeight 的 "not supported in v0"），替换为真实语义校验：

```cpp
    // mip/array subresource are now supported; only sanity-bound them.
    // (Upper texture-extent bounds are checked by the backend against the dst texture desc.)
    if (region.bufferRowLength != 0 && region.bufferRowLength < region.width) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BufferTextureCopyRegion: bufferRowLength must be 0 or >= width");
    }
    if (region.bufferImageHeight != 0 && region.bufferImageHeight < region.height) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BufferTextureCopyRegion: bufferImageHeight must be 0 or >= height");
    }
```

> `bufferOffset % 4` 的对齐校验：保留 4-byte 对齐（RGBA8=4B、RGBA16F=8B、R16G16=4B 均为 4 的倍数，对齐前提仍成立），但把错误信息中的 "for RGBA8" 去掉，改为格式无关描述。**`mipLevel`/`arrayLayer` 的上界**（< dst.mipLevels / < dst.arrayLayers）由 backend `CopyBufferToTexture` 对照 dst texture desc 校验（见 Task 7b/F1-a），不在此纯 region 校验里做（此处无 dst 信息）。

- [ ] **Step 4: 运行测试，确认通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi_resource_desc
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_rhi_resource_desc --output-on-failure
```
Expected: PASS（三个新测试通过；既有 region 测试如断言旧拒绝语义需同步更新）。

- [ ] **Step 5: Commit**

```powershell
git add engine/rendering/rhi/rhi_resource_desc.h tests/unit/rendering/test_rhi_resource_desc.cpp
git commit -m "feat(rhi): allow mip/array-layer and explicit row-length in buffer-texture copy region"
```

---

## Task 6c（F0-d）: D3D12 unsupported-gate 显式断言（backend scope 锚点）

> **P1-1 修正**：本批改动公共 RHI contract（cube/HDR/copy 校验）。必须有一条测试钉死「D3D12 backend 对 cube/HDR 输入返回**显式 unsupported 错误**，不静默成功、不崩溃、不回退 clear-present」，否则 backend-neutral 声明只是散文。这条测试是 D3D12 parity 后续 batch 的锚点。

**Files:**
- 测试：`tests/integration/rendering/test_d3d12_resource_unsupported.cpp`（复用既有 D3D12 clear harness 的 public device 创建路径；走 `d3d12;gpu;window` label + `DISABLED ${DUCT_GPU_TEST_DISABLED}` gate）
- 注册：`tests/integration/rendering/CMakeLists.txt`（仅 `DUCT_RHI_ENABLE_D3D12` 下）

- [ ] **Step 1: 写真实测试（复用 clear harness，断言显式 unsupported）**

> `test_d3d12_clear.cpp:90` 已证明 public D3D12 device 可通过 `CreateRHIDevice(config{D3D12}, window)` 创建；`d3d12_device.cpp:826` 的 `CreateTexture` / `CopyBufferToTexture` 返回显式 unsupported。本测试复用同一 harness，断言 cube/copy resource path 返回 `IsErr()` 且信息含 "unsupported"。**不保留 `GTEST_SKIP` 占位块**（仅 环境缺失时 skip）。

```cpp
// D3D12 backend must explicitly reject cube/HDR resource path this batch
// (parity is a follow-up batch). It must NOT silently succeed or crash.
TEST(D3D12BackendScope, CubeAndCopyResourcePathReturnUnsupported) {
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk());

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - D3D12 Resource Scope";
    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        (void)duct::log::Shutdown();
        GTEST_SKIP() << "Platform init failed (environment).";
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "D3D12 Resource Scope";
    windowDesc.width = 128;
    windowDesc.height = 128;
    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        (void)duct::log::Shutdown();
        GTEST_SKIP() << "Window creation failed (environment).";
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig config;
    config.preferredBackend = duct::rhi::Backend::D3D12;
    auto deviceResult = duct::rhi::CreateRHIDevice(config, window);
    if (deviceResult.IsErr()) {
        (void)duct::log::Shutdown();
        GTEST_SKIP() << "D3D12 device creation failed (no D3D12 adapter).";
    }
    auto device = std::move(deviceResult).Unwrap();
    ASSERT_EQ(device->GetBackend(), duct::rhi::Backend::D3D12);

    // CreateTexture(cube) 必须显式 unsupported，不静默成功/不崩溃。
    duct::rhi::TextureDesc cubeDesc;
    cubeDesc.width = 4;
    cubeDesc.height = 4;
    cubeDesc.arrayLayers = 6;
    cubeDesc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    cubeDesc.dimension = duct::rhi::TextureDimension::TextureCube;
    cubeDesc.usage =
        duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto texResult = device->CreateTexture(cubeDesc);
    ASSERT_TRUE(texResult.IsErr()) << "D3D12 must not silently succeed on cube create";
    EXPECT_NE(std::string(texResult.GetMessage()).find("unsupported"), std::string::npos)
        << "message: " << texResult.GetMessage();

    // CopyBufferToTexture 同样显式 unsupported。
    duct::rhi::BufferTextureCopyRegion region;
    region.width = 4;
    region.height = 4;
    region.depth = 1;
    auto copyResult = device->CopyBufferToTexture(
        duct::rhi::BufferHandle{}, duct::rhi::TextureHandle{}, region);
    ASSERT_TRUE(copyResult.IsErr());
    EXPECT_NE(std::string(copyResult.GetMessage()).find("unsupported"), std::string::npos)
        << "message: " << copyResult.GetMessage();

    device->WaitIdle();
    (void)duct::log::Shutdown();
}
```

- [ ] **Step 2-4: 运行并验证（含 clear-present 不回归）**

本批**不为 D3D12 实现 cube/HDR**——只确保 gate 显式。跑一次既有 `duct_test_d3d12_clear` 确认 clear-present 无回归。若 `CreateTexture`/`CopyBufferToTexture` 信息不含 "unsupported"，修 `d3d12_device.cpp` 的 `D3D12Unsupported`/`UnsupportedResult` 信息使其显式。

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_test_d3d12_resource_unsupported duct_test_d3d12_clear
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu -R "duct_test_d3d12" --output-on-failure
```
Expected: 有 D3D12 adapter 时 PASS（gate 显式 unsupported + clear 无回归）；无 adapter 时 SKIP。

- [ ] **Step 5: Commit**

```powershell
git add tests/integration/rendering/test_d3d12_resource_unsupported.cpp tests/integration/rendering/CMakeLists.txt
git commit -m "test(rhi): assert D3D12 backend explicitly gates cube/HDR resource path"
```

---

## Task 7: 在 `vk_texture.cpp` 中实现 cube + multi-mip / multi-layer 创建

**Files:**
- 修改：`engine/rendering/vulkan/vk_texture.h`（增字段 + accessors）
- 修改：`engine/rendering/vulkan/vk_texture.cpp:95-107,144-145,189,194-196`（移除守卫、分派 dimension、透传 mip/layer）

- [ ] **Step 1: 写失败的测试**

这是 GPU 集成测试，放在 Task 9。对 unit 级别的 `Validate` 路径，Task 6 已覆盖。此处不写独立 unit test，因为 `VulkanTexture::Create` 需要真实 `VkDevice`，项目无 Vulkan mock。Task 9 是验证。

- [ ] **Step 2: 运行测试，确认失败**

N/A——验证延后到 Task 9。

- [ ] **Step 3: 扩展 `VulkanTexture` 字段和 accessors**

在 `engine/rendering/vulkan/vk_texture.h` 中添加字段和 accessors：

```cpp
class VulkanTexture {
  public:
    // ...existing code...
    [[nodiscard]] std::uint32_t GetMipLevels() const noexcept { return mipLevels_; }
    [[nodiscard]] std::uint32_t GetArrayLayers() const noexcept { return arrayLayers_; }
    [[nodiscard]] TextureDimension GetDimension() const noexcept { return dimension_; }

  private:
    VulkanTexture(VkDevice device, VulkanGpuAllocator* allocator, VkImage image,
                  VulkanGpuAllocation allocation, VkImageView imageView, VkFormat format,
                  std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels,
                  std::uint32_t arrayLayers, TextureDimension dimension);

    void Destroy() noexcept;

    // ...existing fields...
    std::uint32_t mipLevels_ = 1;
    std::uint32_t arrayLayers_ = 1;
    TextureDimension dimension_ = TextureDimension::Texture2D;
};
```

同步更新已有私有构造签名和 move ctor/assignment，拷贝三个新字段。

- [ ] **Step 4: 移除 "must be 1" 守卫并分派 dimension**

在 `engine/rendering/vulkan/vk_texture.cpp` 的 `VulkanTexture::Create` 中：

替换 95-107 行的三处 "must be 1" 守卫为 dimension 分派：

```cpp
    // 2. Dimension support: 2D and Cube. 1D/3D remain unimplemented (RHI Validate rejects them).
    if (desc.dimension != TextureDimension::Texture2D &&
        desc.dimension != TextureDimension::TextureCube) {
        return Result<VulkanTexture>::Err(
            ErrorCode::InvalidData,
            "VulkanTexture: only Texture2D and TextureCube are supported");
    }
    if (desc.samples != 1) {
        return Result<VulkanTexture>::Err(ErrorCode::InvalidData,
                                          "VulkanTexture: samples must be 1");
    }
```

在 `VkImageCreateInfo` 块（约 130-140 行），透传 mip/layer 并加 cube flag：

```cpp
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = vkFormat;
    imageInfo.extent.width = desc.width;
    imageInfo.extent.height = desc.height;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = desc.mipLevels;
    imageInfo.arrayLayers = desc.arrayLayers;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = vkUsage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (desc.dimension == TextureDimension::TextureCube) {
        imageInfo.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }
```

在 `VkImageViewCreateInfo` 块（约 189-196 行），分派 view type 并透传 mip/layer：

```cpp
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image;
    viewInfo.viewType = (desc.dimension == TextureDimension::TextureCube)
                            ? VK_IMAGE_VIEW_TYPE_CUBE
                            : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = vkFormat;
    viewInfo.subresourceRange.aspectMask =
        IsDepthFormat(desc.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = desc.mipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = desc.arrayLayers;
```

更新 `Create` 末尾的私有构造调用，传入 `desc.mipLevels`、`desc.arrayLayers`、`desc.dimension`。

- [ ] **Step 5: 构建 Vulkan target 确认编译通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_rhi_vulkan
```
Expected: Build 成功。（完整 GPU 验证在 Task 9。）

- [ ] **Step 6: Commit**

```powershell
git add engine/rendering/vulkan/vk_texture.h engine/rendering/vulkan/vk_texture.cpp
git commit -m "feat(vulkan): enable TextureCube and multi-mip/array-layer image creation"
```

---

## Task 7b（F1-a）: `vk_device.cpp` `CopyBufferToTexture` 支持 format + mip/layer subresource

> **P1-2 修正（关键）**：`vk_device.cpp` 的 `CopyBufferToTexture`（约 1962-2075 行）当前：(1) 硬拒绝非 RGBA8 dst（`format != R8G8B8A8_UNorm && != R8G8B8A8_SRGB` → unsupported）；(2) `requiredSize` 写死 `width*height*4`；(3) `VkBufferImageCopy` 把 `mipLevel=0`、`baseArrayLayer=0`、`layerCount=1`、`bufferRowLength=0` 写死。不改这三处，cube face / mip / HDR 上传到不了 GPU。这是 cube 上传的**真实能力**，不是 wrapper。

**Files:**
- 修改：`engine/rendering/vulkan/vk_device.cpp`（`CopyBufferToTexture`）
- 修改：`tests/shared/rendering/mock_rhi_device.h`（`CopyBufferToTexture` 的 bpp 派生）
- 测试：`tests/unit/rendering/test_*`（mock-based copy region bpp/mip/layer 单测）

- [ ] **Step 1: 写失败的测试（mock 驱动 + bpp 派生）**

`MockRHIDevice::CopyBufferToTexture` 当前 `copySize = width*height*4`（写死 RGBA8 bpp，见 `mock_rhi_device.h`）。对 RGBA16F dst，bounds 校验会算错。先修 mock 按 dst `desc.format` 派生 bpp，再加单测：

```cpp
TEST(MockCopyBufferToTexture, Rgba16fCopySizeUsesEightBpp) {
    MockRHIDevice device;
    duct::rhi::TextureDesc dstDesc{};
    dstDesc.width = 4; dstDesc.height = 4; dstDesc.depth = 1;
    dstDesc.mipLevels = 1; dstDesc.arrayLayers = 6;
    dstDesc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    dstDesc.dimension = duct::rhi::TextureDimension::TextureCube;
    dstDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto tex = device.CreateTexture(dstDesc).Unwrap();

    // src buffer big enough for one 4x4 RGBA16F face = 128 bytes.
    // ...create TransferSrc buffer of 128 bytes...

    duct::rhi::BufferTextureCopyRegion region{};
    region.subresource.arrayLayer = 3; // a cube face
    region.width = 4; region.height = 4; region.depth = 1;
    auto result = device.CopyBufferToTexture(srcBuffer, tex, region);
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
}
```

- [ ] **Step 2: 运行测试，确认失败**

Expected: FAIL——mock 用 `*4` 算 copySize，对 128-byte RGBA16F face 判 bounds 错误（或上面 Task 6b 放开前，region 校验先拒）。

- [ ] **Step 3: 修 mock bpp + Vulkan copy 透传**

mock（`tests/shared/rendering/mock_rhi_device.h`）：把 `copySize` 的 `* 4U` 改为按 `textures_[dst.index].desc.format` 派生 bpp（RGBA8=4、RGBA16F=8、R16G16=4）。

Vulkan（`engine/rendering/vulkan/vk_device.cpp` `CopyBufferToTexture`）：
1. 删除/放宽 RGBA8-only 的 format 守卫——改为按 dst `desc.format` 派生 `bytesPerPixel`（RGBA8=4、RGBA16F=8、R16G16=4），不支持的 format 仍显式 `unsupported` 错误。
2. `requiredSize` 用派生 bpp：`width * height * bytesPerPixel`。
3. **校验 `region.subresource.mipLevel < dstEntry.desc.mipLevels` 且 `arrayLayer < dstEntry.desc.arrayLayers`**（这是 Task 6b 留给 backend 的上界校验），否则显式错误。
4. `VkBufferImageCopy` 透传：
   ```cpp
   copyRegion.bufferRowLength = region.bufferRowLength;     // 透传（0 = tightly packed）
   copyRegion.bufferImageHeight = region.bufferImageHeight;
   copyRegion.imageSubresource.mipLevel = region.subresource.mipLevel;
   copyRegion.imageSubresource.baseArrayLayer = region.subresource.arrayLayer;
   copyRegion.imageSubresource.layerCount = 1;
   ```
5. **barrier subresource range（钉死，不留"实现时确认"）**：`vk_sync.h:19` 的 `ImageSubresourceRange` helper **默认 `levelCount=1/layerCount=1`**（不是 `VK_REMAINING_*`），对多 mip/多 layer 纹理会漏 subresource。本批 copy barrier **必须显式传 `levelCount=dst.desc.mipLevels`、`layerCount=dst.desc.arrayLayers`**（覆盖 dst 全 subresource），保守做法：transition 整个 image 的 all mips/all layers `UNDEFINED→TRANSFER_DST`，copy 后 `TRANSFER_DST→SHADER_READ`。不依赖 helper 默认值。

- [ ] **Step 4: 运行测试，确认通过**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_rhi_vulkan
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R "duct_test_mock|duct_test_rhi" --output-on-failure
```
Expected: PASS（mock copy region 单测通过；Vulkan target 编译通过；真实 GPU 多 face/mip copy 在 Task 9 验证）。

- [ ] **Step 5: Commit**

```powershell
git add engine/rendering/vulkan/vk_device.cpp tests/shared/rendering/mock_rhi_device.h tests/unit/rendering/
git commit -m "feat(vulkan): support format-aware mip/array-layer buffer-to-texture copy"
```

---

## Task 8: 泛化 `UploadTexture2D` 的 rowPitch 校验（按格式）

> **F1。P2-5 修正**：原计划「删除该 unit test，依赖 Task 9 的 GPU 测试」——这把可在 CI 跑的格式/bpp 校验逻辑丢给只在有 GPU 时才跑的集成测试，是假红绿。`MockRHIDevice` 可注入 bridge，rowPitch/bpp 校验在 device 调用前执行（见 `gpu_resource_bridge.cpp:119-152` 顺序），因此 mock-driven 单测能完整覆盖正负向，不需 GPU。

**Files:**
- 修改：`engine/rendering/gpu_bridge/gpu_resource_bridge.h`（`TextureUploadRequest` 增 `format`）
- 修改：`engine/rendering/gpu_bridge/gpu_resource_bridge.cpp:144-152`
- 测试：`tests/unit/rendering/test_gpu_bridge_upload_validation.cpp`（新建，mock-based）或并入 `test_gpu_bridge_types.cpp`

- [ ] **Step 1: 写失败的测试（mock-based 正负向）**

```cpp
TEST(GpuBridgeUpload, Rgba16fTightlyPackedAccepted) {
    MockRHIDevice device;
    auto bridge = duct::gpu::GPUResourceBridge::Create(device).Unwrap();
    // ...create RGBA16F 2D texture via device, transfer-dst...
    std::vector<std::byte> pixels(2 * 2 * 8, std::byte{0});
    duct::gpu::TextureUploadRequest req;
    req.dst = tex; req.width = 2; req.height = 2;
    req.rowPitch = 0; // tightly packed
    req.format = duct::rhi::Format::R16G16B16A16_SFloat;
    req.data = std::span<const std::byte>(pixels);
    EXPECT_TRUE(bridge->UploadTexture2D(req).IsOk());
}

TEST(GpuBridgeUpload, UndefinedFormatRejected) {
    // ...same setup, req.format = Undefined...
    auto result = bridge->UploadTexture2D(req);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("Undefined") != std::string::npos);
}

TEST(GpuBridgeUpload, RowPitchSmallerThanWidthTimesBppRejected) {
    // ...req.format = R16G16B16A16_SFloat (bpp=8), width=2 -> need >=16, set rowPitch=8...
    auto result = bridge->UploadTexture2D(req);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetMessage().find("rowPitch") != std::string::npos);
}
```

> 这些断言完全在 mock 上跑，CI 友好。Task 9 的 GPU 测试是**额外**的真实硬件验证，不替代这里的逻辑覆盖。

- [ ] **Step 2: 运行测试，确认失败**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_bridge_upload_validation
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R duct_test_gpu_bridge_upload_validation --output-on-failure
```
Expected: 编译失败——`TextureUploadRequest` 上没有 `format` 字段（Step 3 前）。

- [ ] **Step 3: 在 `TextureUploadRequest` 上添加 `format` 字段，并泛化校验**

在 `engine/rendering/gpu_bridge/gpu_resource_bridge.h` 中，为 `TextureUploadRequest` 添加 `format` 字段：

```cpp
struct TextureUploadRequest {
    rhi::TextureHandle dst;
    std::uint32_t mipLevel = 0;
    std::uint32_t arrayLayer = 0;
    std::uint32_t offsetX = 0;
    std::uint32_t offsetY = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t rowPitch = 0; // 0 = tightly packed; padded rowPitch rejected this batch
    rhi::Format format = rhi::Format::Undefined; // source pixel format
    std::span<const std::byte> data;
};
```

在 `engine/rendering/gpu_bridge/gpu_resource_bridge.cpp` 中，替换 rowPitch 校验块（约 144-152 行）：

```cpp
    // --- Row pitch validation (format-derived bytes per pixel) ---
    if (request.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadTexture2D: format must not be Undefined");
    }
    std::uint32_t bytesPerPixel = 0;
    switch (request.format) {
    case rhi::Format::R8G8B8A8_UNorm:
    case rhi::Format::R8G8B8A8_SRGB:
    case rhi::Format::B8G8R8A8_UNorm:
    case rhi::Format::B8G8R8A8_SRGB:
    case rhi::Format::R16G16_SFloat:
        bytesPerPixel = 4;
        break;
    case rhi::Format::R16G16B16A16_SFloat:
        bytesPerPixel = 8;
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadTexture2D: unsupported format for upload");
    }
    const std::uint32_t expectedRowPitch = request.width * bytesPerPixel;
    // 本批只支持紧密打包：bridge 的 BufferTextureCopyRegion 不填 bufferRowLength
    // （只填 width/height/depth），接受 padding 的 rowPitch 会静默错行。
    // 带 padding 的 rowPitch + bufferRowLength 透传是 future-line。
    if (request.rowPitch != 0 && request.rowPitch != expectedRowPitch) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "UploadTexture2D: padded rowPitch not supported this batch (got " +
                std::to_string(request.rowPitch) + ", expected 0 or " +
                std::to_string(expectedRowPitch) +
                "); bufferRowLength plumbing is future-line");
    }
    const std::uint32_t rowPitch = expectedRowPitch;
    (void)rowPitch; // tightly packed; copy region derives extent from width/height
```

**更新所有已有 `UploadTexture2D` 调用方**（先跨仓扫描，防漏）：

```powershell
rg "TextureUploadRequest" --type cpp
```

当前全部调用点（均须设 `format`，否则 `Undefined` 会被新校验显式拒绝）：
- `engine/rendering/scene_renderer/gpu_texture_cache.cpp`（约 88-95 行）：设 `uploadReq.format = rhiFormat;`（该变量已在上文计算好）。
- `engine/rendering/scene_renderer/gpu_texture_cache.cpp` fallback 路径（约 230-240 行）：设 `uploadReq.format = rhi::Format::R8G8B8A8_UNorm;`。
- `engine/application/textured_quad_render_path.cpp:126`：设 `uploadReq.format = rhi::Format::R8G8B8A8_UNorm;`（按该路径实际纹理格式对齐）。
- `tests/integration/rendering/test_textured_quad.cpp:454` 与 `:955`：设 `uploadReq.format = duct::rhi::Format::R8G8B8A8_UNorm;`。

扫描结果必须为零漏：任何未设 `format` 的调用点都会在运行期报 `format must not be Undefined`。

- [ ] **Step 4: 构建并运行新 mock 单测 + 已有 GPU bridge 测试，确认无回归**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_bridge_upload_validation
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark -R "duct_test_gpu_bridge" --output-on-failure
```
Expected: PASS（新 mock 单测正负向全绿；已有测试在新 `format` 字段默认 `Undefined` 时仍编译通过；已有调用方现已设置 `format`）。

- [ ] **Step 5: Commit**

```powershell
git add engine/rendering/gpu_bridge/gpu_resource_bridge.h engine/rendering/gpu_bridge/gpu_resource_bridge.cpp engine/rendering/scene_renderer/gpu_texture_cache.cpp engine/application/textured_quad_render_path.cpp tests/integration/rendering/test_textured_quad.cpp tests/unit/rendering/test_gpu_bridge_upload_validation.cpp tests/unit/rendering/CMakeLists.txt
git commit -m "feat(gpu_bridge): format-aware row-pitch validation for texture upload"
```

---

## Task 9: GPU 集成测试——cube + multi-mip 创建、**6 face × N mip** 上传（命令路径证明，非 sample-back）

**Files:**
- 新建：`tests/integration/rendering/test_vulkan_cube_texture.cpp`
- 修改：`tests/integration/rendering/CMakeLists.txt`

- [ ] **Step 1: 写失败的测试**

新建 `tests/integration/rendering/test_vulkan_cube_texture.cpp`。结构镜像 `test_gpu_mesh_upload.cpp`（platform + window + `CreateRHIDevice` + skip-on-no-GPU）。测试内容：
1. 创建 8×8 RGBA16F cube，**`mipLevels = 3`**（不是 1），arrayLayers=6。
2. 上传**全部 `6 × mipLevels = 18` subresource**，每个 (face, mip) 用不同颜色；mip n 的边长 = `max(1, 8 >> n)`。
3. **验证口径（F2 honest gate，P1-3）**：因当前 public RHI **无 texture readback API**，验证 (a) `CreateTexture` 对 multi-mip cube 成功，(b) `UploadTexture2D` 对全部 18 个 subresource（含 `mipLevel > 0` 与 `arrayLayer > 0`）成功（命令路径打通，证明 mip/layer copy subresource path），(c) 开启 validation layer 后无报错。**不创建 sampler 采样、不做 sample-back、不做像素比对**——那需要 readback foundation（future-line 显式 TODO）。这叫诚实：证明创建 + 多 mip/多 face 上传命令路径，不伪称像素验证。
4. **`mipLevels >= 3` 是硬要求，不是可选**：mip=1 不能证明 `mipLevel` copy path，与 F 目标（multi-mip / 6 face × N mip）不一致。

```cpp
// Integration test: Vulkan TextureCube + multi-mip + RGBA16F creation and upload.
// Requires a Vulkan-capable GPU. Skips gracefully if none is available.
//
// Return semantics:
//   0 + SKIP: environment missing (no GPU, no display)
//   0 + OK:   cube created + 6 faces × 3 mips (18 subresources) uploaded without validation errors
//   1 + FAIL: engine logic failure

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string_view>
#include <vector>

namespace {

void PrintResultError(std::string_view label, const duct::Result<void>& result) {
    std::printf("[FAIL] %s: %s\n", label.data(), result.GetMessage().c_str());
}

} // namespace

TEST(VulkanCubeTexture, CreateAndUploadSixFacesThreeMips) {
    // ── Platform + window + device (skip on no GPU) ─────────────────
    // Platform::Create 需要 PlatformInitDesc（无无参重载，见 platform.h:38），
    // 镜像 test_gpu_mesh_upload.cpp / test_d3d12_clear.cpp 的构造方式。
    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Vulkan Cube Texture";
    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        std::printf("[SKIP] Platform::Create failed.\n");
        GTEST_SKIP();
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Vulkan Cube Texture Test";
    windowDesc.width = 128;
    windowDesc.height = 128;
    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        std::printf("[SKIP] CreateWindow failed.\n");
        GTEST_SKIP();
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    rhiConfig.maxFramesInFlight = 2;
    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        std::printf("[SKIP] CreateRHIDevice failed (no Vulkan runtime/GPU/driver).\n");
        GTEST_SKIP();
    }
    auto device = std::move(deviceResult).Unwrap();
    ASSERT_EQ(device->GetBackend(), duct::rhi::Backend::Vulkan);

    // ── Create an 8x8 RGBA16F cube, mipLevels=3, arrayLayers=6 ─────
    duct::rhi::TextureDesc cubeDesc;
    cubeDesc.width = 8;
    cubeDesc.height = 8;
    cubeDesc.depth = 1;
    cubeDesc.mipLevels = 3;
    cubeDesc.arrayLayers = 6;
    cubeDesc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    cubeDesc.dimension = duct::rhi::TextureDimension::TextureCube;
    cubeDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    cubeDesc.debugName = "test_cube_rgba16f_mip3";

    auto cubeResult = device->CreateTexture(cubeDesc);
    ASSERT_TRUE(cubeResult.IsOk()) << "CreateTexture(cube) failed";
    auto cubeHandle = std::move(cubeResult).Unwrap();

    // ── Upload all 6 faces × 3 mips (18 subresources) ──────────────
    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(*device);
    ASSERT_TRUE(bridgeResult.IsOk());
    auto bridge = std::move(bridgeResult).Unwrap();

    constexpr std::uint32_t kMipLevels = 3;
    for (std::uint32_t face = 0; face < 6; ++face) {
        for (std::uint32_t mip = 0; mip < kMipLevels; ++mip) {
            const std::uint32_t extent = std::max(1u, 8u >> mip); // 8, 4, 2
            const std::size_t texels = static_cast<std::size_t>(extent) * extent;
            std::vector<std::byte> pixels(texels * 8); // RGBA16F = 8 bytes/texel
            std::uint16_t r = static_cast<std::uint16_t>(
                0x3C00 + (face * kMipLevels + mip) * 0x80);
            std::uint16_t px[4] = {r, 0x3800, 0x3400, 0x3C00};
            for (std::size_t i = 0; i < texels; ++i) {
                std::memcpy(pixels.data() + i * 8, px, 8);
            }
            duct::gpu::TextureUploadRequest req;
            req.dst = cubeHandle;
            req.mipLevel = mip;
            req.arrayLayer = face;
            req.width = extent;
            req.height = extent;
            req.format = duct::rhi::Format::R16G16B16A16_SFloat;
            req.data = std::span<const std::byte>(pixels);
            auto uploadResult = bridge->UploadTexture2D(req);
            ASSERT_TRUE(uploadResult.IsOk())
                << "UploadTexture2D failed for face " << face << " mip " << mip << ": "
                << uploadResult.GetMessage();
        }
    }

    device->WaitIdle();
    device->DestroyTexture(cubeHandle);
    (void)duct::log::Shutdown();
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
```

- [ ] **Step 2: 在 CMake 中注册测试，运行确认失败（或 skip）**

在 `tests/integration/rendering/CMakeLists.txt` 中（`duct_test_gpu_mesh_upload_integration` 之后）添加：

```cmake
duct_add_gtest(duct_test_vulkan_cube_texture
    SOURCES test_vulkan_cube_texture.cpp
    LIBS
        duct_core
        duct_platform
        SDL3::SDL3
        duct_rhi
        duct_rhi_dispatch
        duct_gpu_bridge
    LABELS "integration;vulkan;gpu;window"
    PROPERTIES
        DISABLED ${DUCT_GPU_TEST_DISABLED}
)
```

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_test_vulkan_cube_texture
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu -R duct_test_vulkan_cube_texture --output-on-failure
```
Expected: 在有 Vulkan + GPU 的机器上 PASS（前置所有 task 已落地）。无 GPU CI 上 SKIP。如果 FAIL，故障点在 cube 创建或上传——通过 validation layer 输出调试。

- [ ] **Step 3: 无需实现变更（测试本身就是验证）**

如果测试失败，故障点在 Task 7 或 Task 8——回到对应 task 修复。

- [ ] **Step 4: 运行完整 GPU 测试套件，确认无回归**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu -L gpu --output-on-failure
```
Expected: 所有 GPU 测试 PASS 或 SKIP；与 baseline 相比无新失败。

> **GPU 测试必须走 `debug-vcpkg-gpu` 配置 + `debug-gpu` 测试 preset**：GPU 测试受 `DUCT_ENABLE_GPU_TESTS` 控制（`tests/integration/rendering/CMakeLists.txt:3`），只有 `debug-vcpkg-gpu` 置 ON、`debug-gpu` 才 include `gpu` label（`CMakePresets.json:398`）。用 `debug-nmake-no-benchmark -L gpu` 会被 DISABLED gate 吞掉，测不到。

- [ ] **Step 5: Commit**

```powershell
git add tests/integration/rendering/test_vulkan_cube_texture.cpp tests/integration/rendering/CMakeLists.txt
git commit -m "test(vulkan): cube + RGBA16F creation and 6-face upload integration test"
```

---

## Task 10: 完整回归——默认测试流 + GPU 测试流

**Files:** 无（仅验证）。

- [ ] **Step 1: 运行默认（非 GPU）测试流**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```
Expected: 所有非 GPU unit + integration 测试 PASS。format enum 新增、`Validate` 变更、`UploadTexture2D` 签名变更均无回归。

- [ ] **Step 2: 运行GPU 测试流（如有 GPU）**

Run:
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu -L gpu --output-on-failure
```
Expected: 所有 GPU 测试 PASS 或 SKIP。`duct_test_vulkan_cube_texture` PASS（证明 F batch 完成）。

- [ ] **Step 3: Commit 最终修复（如有）**

如果 Step 1-2 需要修复，以 `fix(...)` 消息 commit。否则不 commit。

---

## Self-Review

**0. GPT review（P1×4 / P2×2）修正映射：**
- **P1-1（backend 中立性污染）** → 新增 §Backend Scope Matrix + Task 6c（F0-d D3D12 unsupported-gate 断言）。公共 RHI 改动逐条声明 D3D12 当前行为与后续 parity batch。
- **P1-2（上传路径计划不成立）** → 新增 Task 6b（F0-c：放开 `BufferTextureCopyRegion` 的 mip/layer/rowLength 硬拒绝）+ Task 7b（F1-a：`vk_device.cpp` `CopyBufferToTexture` format/mip/layer 透传 + mock bpp 修正）。删除「字段已齐只缺循环」的错误前提。
- **P1-3（验证口径假完成）** → §批次结构 F2 + Task 9 口径修正：honest non-readback gate（创建/上传命令路径证明），不写 sample-back / 像素 delta；readback foundation 列为显式 future-line。
- **P2-5（假红绿测试）** → Task 2（真实 `ToVkFormat` 单测）、Task 5（mock-driven cache 映射）、Task 8（mock-driven rowPitch/bpp，不删测试）、Task 7b（mock copy region bpp/mip/layer）。
- （P1-4 set=2 / P2-6 BRDF LUT 身份属 B/C batch，在 environment spec 修正，不在本 F plan。）

**0b. 第二轮 review（P1×3 / P2×3）修正映射：**
- **P1（rowPitch padding 静默错行）** → Task 8 本批只接受紧密打包（`rowPitch == 0 || == width*bpp`）；padded rowPitch 显式拒绝（bridge 不填 `bufferRowLength`，`gpu_resource_bridge.cpp:180` 只填 extent）。padded + `bufferRowLength` 透传列为 future-line。
- **P1（D3D12 gate 是假锡点）** → Task 6c 重写为真实集成测试，复用 `test_d3d12_clear.cpp:90` 的 public D3D12 device harness，断言 `CreateTexture(cube)` / `CopyBufferToTexture` 返回 err 且含 "unsupported"；去除 `GTEST_SKIP` 占位块（仅环境缺失 skip）。
- **P1（Task 9 未强制 multi-mip）** → GPU 测试改为 `mipLevels >= 3`、上传全部 `6 × mipLevels = 18` subresource（含 `mipLevel>0`/`arrayLayer>0`），真正证明 mip/layer copy path。
- **P2（GPU 流被 disabled gate 吞掉）** → GPU 流统一改为 `cmake --preset debug-vcpkg-gpu` / `cmake --build --preset debug-vcpkg-gpu --target ...` / `ctest --preset debug-gpu ...`（`DUCT_ENABLE_GPU_TESTS` 只在 GPU preset 置 ON）。
- **P2（`TextureUploadRequest::format` 漏调用点）** → Task 8 加全仓 `rg "TextureUploadRequest"` 扫描，补齐 `textured_quad_render_path.cpp:126`、`test_textured_quad.cpp:454,955` 两处调用点。
- **P2（Task 5 伪代码/错误 API）** → 改为真实 `duct::scene_renderer::GpuTextureCache cache(device, *bridge)` + `GetOrUpload(handle)`，计数用 `GetTextureCreateCount()`/`GetCopyToTexCount()`（`mock_rhi_device.h:520,528`）。

**0c. 第三轮 review（P1×2 / P2×4）修正映射：**
- **P1（Task 9 代码块残留 4x4/mip=1/6 faces）** → 代码块同步成 8×8 + `mipLevels=3` + 双循环 `for face × for mip` 上传 18 subresource，TEST 名改 `CreateAndUploadSixFacesThreeMips`，注释同步。
- **P1（BRDF LUT manifest 扩展名）** → spec D2 runtime 注册走 `AssetRegistry::RegisterAsset` 直注册（runtime direct registration；tool/dev `.ductmanifest` optional only，不进 runtime 链路），守 `06d:37`/`06c:78` runtime/tool 边界（详见第四轮 P1 修正）。
- **P2（BRDF LUT manifest kind 未钉死）** → spec D2 新增 neutral kind `ManifestAssetKind::BuiltinTexture`，不拿 `AlbedoTexture` 顶，补 `asset_manifest_kinds.cpp` 三处映射。
- **P2（Vulkan barrier range 写"实现时确认"）** → Task 7b 钉死：`vk_sync.h:19` helper 默认 `levelCount=1/layerCount=1`，copy barrier 必须显式传 `levelCount=dst.mipLevels`/`layerCount=dst.arrayLayers`。
- **P2（FrameGraph 条件 pass 说法不符 API）** → spec §5.2.4 改"render path 根据 `hasEnvironment` 决定是否调用 `BeginPass`"（`frame_graph.h:74` 无 first-class conditional pass）。
- **P2（F0 表格 D3D12 gate 归类错）** → F0 表格改准：D3D12 gate 是 GPU/window-gated 集成测试，不在默认非 GPU CI 覆盖。

**0d. 第四轮 review（P1×1 / P2×2 / P3×1）修正映射：**
- **P1（BRDF LUT runtime 装载会拉 tool-side JSON loader 进 runtime）** → spec D2 runtime 注册改走 `AssetRegistry::RegisterAsset(kBrdfLutAssetId, "/engine/brdf_lut.ducttexture", ResourceTraits<TextureResource>::GetTypeHash())`（`asset_registry.h:19`），不走 `.ductmanifest` JSON 装载；`duct_application` 不新增对 `duct_asset_manifest_io`/nlohmann-json 依赖（守 `06d:37`/`06c:78` runtime/tool 边界）。`/engine` VFS mount 保留；`.ductmanifest` 仅 tool/dev 侧描述。
- **P2（ManifestAssetKind 扩展 blast radius 被低估）** → spec §5.2.1 新增 blast radius 表：`IsTextureKind`/JSON roundtrip/`asset_database.cpp:204`/manifest 测试/load-plan/importer 全部显式 case 或显式拒绝，不靠 default 兜底。
- **P2（Task 9 代码 `Platform::Create()` 无参重载不存在）** → 改 `PlatformInitDesc platformDesc; platformDesc.appName=...; Platform::Create(platformDesc)`（`platform.h:38`），镜像 `test_gpu_mesh_upload.cpp`/`test_d3d12_clear.cpp`；补 `<span>`/`<cstddef>`/`<string_view>` 显式 include。
- **P3（spec 两处"实现时确认/决策点"旧口径）** → §5.1.2 layout transition 改定论（Create 后 `UNDEFINED`，`CopyBufferToTexture` 负责全 subresource range transition）；§5.1.3 mip chain 改定论（离线 bake，运行时只上传，缺 mip 显式报错）。

**1. Spec 覆盖（§5.1 Batch F: U1, U2a, U2b）→ F0/F1/F2：**
- U1（HDR 像素格式，F0）：Task 1-5 覆盖 `R16G16_SFloat`（RHI）、`R16G16B16A16_SFloat` + `R16G16_SFloat`（resource）、`.ducttexture` round-trip（Task 4）、`gpu_texture_cache` 映射（Task 5，mock-driven 真实验证）。✅
- U2a（cube+mip 创建，F0+F1）：Task 6（RHI `TextureDesc` `Validate`）、Task 6b（`BufferTextureCopyRegion` `Validate`）、Task 7（`vk_texture.cpp` cube/mip/layer）。✅
- U2b（上传路径多 face/mip，F1）：Task 7b（`CopyBufferToTexture` 透传）、Task 8（格式感知 rowPitch）、Task 9（6 face × N mip 上传命令路径证明）。✅
- F 批验证（§5.1.4）：HDR round-trip（Task 4）、cube+mip 创建/上传 GPU 测试（Task 9，honest gate）、copy region 校验（Task 6b/7b mock 单测）、`gpu_texture_cache` HDR 格式（Task 5 mock 真实验证）。✅

**2. Placeholder 扫描：** 无 "TBD"、无代码的 "add error handling"。Task 6c 已是真实集成测试（复用 D3D12 clear harness 断言显式 unsupported），仅环境缺失时 skip，无 `GTEST_SKIP` 假锡点。Task 7 Step 1 显式声明 unit 验证延后到 Task 9（`VulkanTexture::Create` 需真实 `VkDevice`），已文档化。

**3. 类型一致性：**
- `Format::R16G16_SFloat`——Task 1、2、5、8、9 中一致使用。
- `TextureFormat::R16G16B16A16_SFloat` / `R16G16_SFloat`——Task 3、4、5 中一致使用。
- `TextureUploadRequest::format`——Task 8 新增，Task 9 使用。字段名一致。
- `BufferTextureCopyRegion::subresource.{mipLevel,arrayLayer}` / `bufferRowLength`——Task 6b（校验）、Task 7b（透传）一致。
- `TextureDimension::TextureCube`——Task 6、7、9 中一致使用。
- `bytesPerPixel` 值：RGBA16F=8, R16G16=4, RGBA8=4——Task 3、4、7b、8、mock 中一致。

**4. Spec §5.1.3 mip chain 策略 (a)——离线 bake：** 不在 F batch（bake 工具属 B/C）。F batch 只证明运行时能*接收* mip chain；bake 工具后续生成。无缺口。

**5. Spec §7 约束（零捷径）：**
- 无路径哈希身份：F batch 不涉及（`EnvironmentResource` 属 B batch）。
- 无静默 fallback：Task 8 对 `Undefined`/未支持格式返回显式 `InvalidData`；Task 7b 对超界 mip/layer、未支持 format 显式报错；D3D12 显式 unsupported gate（Task 6c）。✅
- 所有可失败操作 `Result<T>`：全覆盖。✅
- 无薄 wrapper：能力扩展（cube 创建、copy subresource）是真实 backend 能力，非 wrapper（AGENTS.md #8）。✅
- backend-neutral contract：公共 RHI 改动经 Backend Scope Matrix 审视，不泄漏 Vulkan 私有概念。✅

---

## 执行交接

计划已保存到 `docs/plans/batch-sp-bc-foundation-implementation-plan.md`。两种执行方式：

**1. Subagent-Driven（推荐）** —— 每 task 派发新 subagent，task 间 review，快速迭代。

**2. Inline Execution** —— 本会话内执行，批量 + checkpoint review。

选哪种？
