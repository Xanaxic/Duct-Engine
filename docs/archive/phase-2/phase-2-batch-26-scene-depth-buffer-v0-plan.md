# Phase 2 Batch 26 - Scene Depth Buffer v0 Plan

> Created: 2026-05-31
> Baseline: Batch 25 landed the scene output pipeline (`880b185`): scene renders to an HDR
> SceneColor texture, then a graphics tonemap pass presents to the swapchain. RHI gained
> texture color-attachment targeting, `GetTextureInfo()`, and per-submit texture layout tracking.
> Goal: add a depth buffer to the scene pass so opaque geometry is occluded correctly by depth,
> not by draw-submission order.

---

## 0. Verdict

Batch 26 should add **depth attachment support to the RHI render-target path plus a depth-tested
scene pipeline**, and nothing more. It must not start shadow maps, depth pre-pass, SSAO, reverse-Z,
or stencil.

This is a **correctness** batch, not a visual-feature batch. Today the scene pass has a single color
attachment and no depth ([rhi_rendering.h:52](../../../engine/rendering/rhi/rhi_rendering.h)),
and the scene pipeline is created with `pDepthStencilState = nullptr`
([vk_pipeline.cpp:251](../../../engine/rendering/vulkan/vk_pipeline.cpp)). With no depth test, any two
overlapping opaque triangles are resolved purely by the order they are drawn. The current preview
scene is a single triangle, so the visible result will not change in this batch — the value is that
the RHI render-target contract and the scene pipeline become correct **before** scenes gain
overlapping geometry, and that depth is the hard prerequisite for shadows, depth-aware
post-processing, and depth-driven culling.

This follows the exact extension shape Batch 25 established (strongly-typed render-target attachment
+ per-submit texture layout tracking). No shader changes are required: depth testing is
fixed-function and the scene vertex shader already emits `gl_Position`.

---

## 1. Current Repo Facts

| Area | Current Reality |
|------|-----------------|
| Color attachment | `RenderingInfo` has one `RenderingColorAttachment` and the comment `v0: single color attachment, no depth` (`engine/rendering/rhi/rhi_rendering.h`). |
| Depth usage flag | `TextureUsage::DepthStencilAttachment` already exists (`engine/rendering/rhi/rhi_resource_desc.h:83`) but no texture is ever created with it and no render path binds a depth target. |
| Compare op | `CompareOp` enum already exists for samplers (`engine/rendering/rhi/rhi_resource_desc.h:150`); it can be reused for depth compare. |
| Formats | `rhi::Format` exposes only color formats (BGRA/RGBA 8-bit + `R16G16B16A16_SFloat`); no depth format (`engine/rendering/rhi/rhi_types.h:16`). |
| Resource states | `ResourceState` has `ColorAttachment`, `ShaderRead`, `Present`, etc. but no depth-attachment state (`engine/rendering/rhi/rhi_resource_desc.h:179`). |
| Pipeline depth state | `GraphicsPipelineDesc` has `colorAttachmentFormat` but no depth fields; Vulkan sets `pDepthStencilState = nullptr` and only `colorAttachmentFormat` on `VkPipelineRenderingCreateInfo` (`engine/rendering/vulkan/vk_pipeline.cpp:189,251`). |
| BeginRendering | Records only a color attachment, transitions one active target, and the layout barrier is hardcoded to `VK_IMAGE_ASPECT_COLOR_BIT` (`engine/rendering/vulkan/vk_command_list.cpp:128,79`). |
| Texture aspect | `VulkanTexture` view creation hardcodes `aspectMask = VK_IMAGE_ASPECT_COLOR_BIT` and usage flags omit depth (`engine/rendering/vulkan/vk_texture.cpp:197,30`). |
| Layout tracking | Texture pending layouts are recorded on the command list and committed after a successful submit (`engine/rendering/vulkan/vk_command_list.h:89`; `engine/rendering/vulkan/vk_device.cpp:722`). |
| Scene path | `ScenePreviewRenderPath` owns the SceneColor texture and the `scene_color` graphics pass, which targets SceneColor with `finalState = ShaderRead` (`engine/application/scene_preview_render_path.cpp`). |
| Readback | No headless/readback path exists; Batch 25 explicitly deferred golden-image regression. Pixel-level occlusion verification is therefore still out of scope. |

---

## 2. Architecture Decision

### 2.1 Target frame shape

```text
ScenePreviewRenderPath::Tick()
  ... existing SceneColor / tonemap upkeep ...
  ensures persistent SceneDepth texture matches SceneColor extent

ScenePreviewRenderPath::BuildFrameGraph()
  Pass 1: scene_color
    color target = SceneColor texture   (finalState = ShaderRead, unchanged)
    depth target = SceneDepth texture   (clear depth = 1.0, store/discard, depth test + write)

  Pass 2: tonemap                       (unchanged — color only)
```

The tonemap pass is unaffected: it samples SceneColor and draws a full-screen triangle with no
depth. Only `scene_color` gains a depth attachment.

### 2.2 Ownership

| Object | Owner | Reason |
|--------|-------|--------|
| SceneDepth texture lifetime | `duct_application` scene render path | Same owner as SceneColor; the app owns path-specific output resources until a FrameGraph allocator exists. |
| Depth attachment in `RenderingInfo` | RHI public contract | Mirrors the existing strongly-typed color attachment target. |
| Depth-stencil pipeline state | RHI `GraphicsPipelineDesc` + Vulkan backend | Depth test/write/compare belong to the pipeline, not the render path. |
| Depth image layout transitions | RHI/Vulkan command list + device | Same per-submit layout-commit mechanism Batch 25 built for color textures. |

SceneDepth lives beside SceneColor in `ScenePreviewRenderPath::Impl`. Do not introduce a generic
render-target manager: two persistent textures owned by one path do not justify the abstraction.

### 2.3 Why this is not a shortcut

- It fixes a real correctness gap: draw-order occlusion becomes depth occlusion.
- It does not fake depth by sorting draws on the CPU; it uses a real GPU depth buffer and depth test.
- It does not leave the pipeline with `pDepthStencilState = nullptr` while claiming depth support.
- It introduces the minimum RHI concept later work needs: a render pass with both color and depth
  attachments, and pipelines that declare a depth format and depth state.
- It reuses the Batch 25 target-kind + per-submit layout-commit pattern rather than inventing a
  parallel mechanism.

---

## 3. Non-Goals

| Item | Deferred Reason |
|------|-----------------|
| Depth pre-pass (Z-prepass) | An optimization; needs a separate pass and pipeline. Not required for correct opaque depth. |
| Shadow maps | Needs depth-only render-to-texture from a light view, sampling, and PCF. Separate batch. |
| Sampling depth as a texture | B26 depth is attachment-only. `ShaderRead` of depth (for SSAO/fog/soft particles) is future work. |
| Stencil | No stencil aspect, no stencil ops. Depth-only formats are sufficient. |
| Reverse-Z / infinite far plane | A precision technique; changes clear value and compare op. Out of scope, but the design must not block it. |
| MSAA depth | Sample count stays 1; matches the current color path. |
| FrameGraph-managed depth allocation/aliasing | FrameGraph still does not allocate transient resources; app owns the depth texture explicitly. |
| Depth in triangle / textured_quad paths | Those remain color-only, direct-to-swapchain. Only the scene path gets depth. |
| Golden-image / pixel occlusion regression | No readback infrastructure yet (Batch 25 deferred it). Verification stays at descriptor/recording/smoke level. |

---

## 4. Public Contract Changes

### 4.1 RHI depth format support

Add a depth-capable format to `rhi::Format`:

```cpp
enum class Format : std::uint32_t {
    Undefined = 0,
    B8G8R8A8_UNorm,
    R8G8B8A8_UNorm,
    B8G8R8A8_SRGB,
    R8G8B8A8_SRGB,
    R16G16B16A16_SFloat,
    D32_SFloat,
};
```

Rules:

- `D32_SFloat` maps to `VK_FORMAT_D32_SFLOAT`. This format is **not** unconditionally guaranteed by
  the Vulkan spec for depth-stencil attachment: the spec only guarantees that *at least one* of
  `D32_SFLOAT` / `X8_D24_UNORM_PACK32` supports depth-attachment. It is universally supported on
  desktop GPUs in practice, but B26 must still **probe and fail loud**, not assume.
  - At device selection, query `vkGetPhysicalDeviceFormatProperties(VK_FORMAT_D32_SFLOAT)` and
    require `VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT` in `optimalTilingFeatures`. A device
    lacking it is skipped (same pattern as the existing dynamic-rendering / sync2 gate in
    `vk_physical_device.cpp`), and if no device qualifies, device creation returns a clear error.
  - Do **not** write "no probing required". Do **not** add a silent fallback to another format
    (a multi-format depth system that propagates the chosen format into the scene path is out of
    scope for B26 — `X8_D24_UNORM_PACK32` fallback is noted as future work only).
- A single depth-only format is enough for B26. Do not add `D24_UNorm_S8`, `D32_SFloat_S8`, or
  stencil formats; they pull in stencil semantics this batch does not implement.
- A backend-neutral classifier is required so validation can reject mismatched usage:
  `IsDepthFormat(Format)` (and, implicitly, color = not depth and not Undefined). Place it beside the
  format enum in `rhi_types.h` so both RHI validation and the Vulkan backend share one definition.
- Texture descriptor validation must reject a depth format used with any usage other than exactly
  `TextureUsage::DepthStencilAttachment` in B26. Do not allow `Sampled`, `TransferSrc`,
  `TransferDst`, `Storage`, or `ColorAttachment` on `D32_SFloat` yet; depth sampling/copying is a
  future public contract. Color formats must still reject `DepthStencilAttachment` usage.

> **CompareOp relocation (prerequisite for §4.4).** `CompareOp` currently lives in
> `rhi_resource_desc.h` (used by `SamplerDesc`). The depth pipeline state needs it too, but
> `rhi_pipeline.h` includes `rhi_types.h`, not `rhi_resource_desc.h`. To avoid either a new
> cross-header dependency on the resource-desc header or a duplicated enum, **move `CompareOp` into
> `rhi_types.h`** (a primitive enum with no resource-desc dependency) and let both `SamplerDesc` and
> `DepthStencilState` use it. This is a pure move, no value/ordering change. Correspondingly, hoist
> the file-static `ConvertCompareOp` in `vk_sampler.cpp` into `vk_common.h` so the sampler and the
> depth pipeline share one `CompareOp → VkCompareOp` converter instead of duplicating it.

### 4.2 RHI depth attachment in `RenderingInfo`

Add an optional depth attachment mirroring the color attachment's strongly-typed target. Depth
clears use a float, not `ClearColor`:

```cpp
struct RenderingDepthAttachment {
    RenderingAttachmentTarget target{};      // Texture only; Swapchain is invalid for depth
    Format format = Format::Undefined;
    float clearDepth = 1.0f;
    LoadOp loadOp = LoadOp::Clear;
    StoreOp storeOp = StoreOp::DontCare;      // scene depth is not consumed after the pass in B26
    ResourceState finalState = ResourceState::DepthAttachment;
};

struct RenderingInfo {
    RenderingColorAttachment colorAttachment{};
    bool hasDepth = false;
    RenderingDepthAttachment depthAttachment{};
    std::uint32_t renderWidth = 0;
    std::uint32_t renderHeight = 0;
};
```

Rules:

- `hasDepth = false` keeps the exact current behavior; all existing callers compile and behave
  unchanged. Remove the `v0: single color attachment, no depth` comment when depth lands.
- When `hasDepth = true`:
  - `depthAttachment.target.kind` must be `Texture`; `Swapchain` is rejected (the swapchain has no
    depth image).
  - the target `TextureHandle` must be valid and its `TextureDesc` must include
    `TextureUsage::DepthStencilAttachment`.
  - `format` must be a depth format (`IsDepthFormat`) and must equal the texture's format.
  - depth extent must be `>=` render extent (same rule as color).
  - `clearDepth` must be finite and in `[0.0, 1.0]` (reject NaN/inf/out-of-range, consistent with the
    fail-loud policy).
  - `finalState` must be **exactly** `ResourceState::DepthAttachment`. B26 never samples or copies
    depth, so `ShaderRead`, `CopySrc`, `CopyDst`, `Present`, `ColorAttachment`, and `Undefined` are
    all rejected. (When depth sampling lands in a future batch, a `DepthRead` state and the
    corresponding `ShaderRead`-equivalent transition will be added then — not now.)
- Add a new `ResourceState::DepthAttachment`; do **not** add `DepthRead` in B26 (depth is never
  sampled here). Only `DepthAttachment` is needed.

### 4.3 RHI resource state for depth

Extend `ResourceState`:

```cpp
enum class ResourceState : std::uint16_t {
    Undefined,
    CopySrc,
    CopyDst,
    VertexBuffer,
    IndexBuffer,
    ColorAttachment,
    Present,
    ShaderRead,
    DepthAttachment,
};
```

`ToVkImageLayout(DepthAttachment)` → `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL`, with
matching `PipelineStageForLayout2` / `AccessMaskForLayout2` entries
(`VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT`,
`VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | ..._WRITE_BIT`).

> **Why `DEPTH_STENCIL_ATTACHMENT_OPTIMAL`, not `DEPTH_ATTACHMENT_OPTIMAL`.** The separate
> depth-only layout `VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL` is gated behind the
> `separateDepthStencilLayouts` feature, which the device does **not** enable — the feature chain in
> `vk_device.cpp` enables only `dynamicRendering` + `synchronization2`. Using the depth-only layout
> would trip the validation layer. The combined `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL` is
> core (no feature required) and is the correct minimal choice for B26. The image view and barriers
> still use **only** `VK_IMAGE_ASPECT_DEPTH_BIT` (the format is depth-only; no stencil aspect exists),
> so this does not pull in any stencil semantics. Enabling `separateDepthStencilLayouts` to use the
> depth-only layout is noted as future work, not part of B26.

### 4.4 RHI pipeline depth state

Extend `GraphicsPipelineDesc` with a depth-stencil block, defaulted off for backward compatibility:

```cpp
struct DepthStencilState {
    bool depthTestEnable = false;
    bool depthWriteEnable = false;
    CompareOp depthCompareOp = CompareOp::Less;
    Format depthAttachmentFormat = Format::Undefined;
};

struct GraphicsPipelineDesc {
    ShaderHandle vertexShader{};
    ShaderHandle fragmentShader{};
    PipelineHandle pipelineLayout{};
    Format colorAttachmentFormat = Format::Undefined;
    PrimitiveTopology topology = PrimitiveTopology::TriangleList;
    std::span<const VertexBufferLayoutDesc> vertexBuffers{};
    DepthStencilState depthStencil{};
    const char* debugName = nullptr;
};
```

Rules:

- Default `DepthStencilState{}` = depth-incompatible/off + `depthAttachmentFormat = Undefined`.
  Existing triangle / textured-quad / tonemap / current scene pipelines keep working with no change
  to their descriptors until the scene path opts in.
- Define the terms precisely:
  - `depthAttachmentFormat != Undefined` means the graphics pipeline is **compatible with a depth
    attachment**.
  - `depthTestEnable` / `depthWriteEnable` only control fixed-function behavior; they do not imply a
    format on their own.
- `Validate(GraphicsPipelineDesc)` rules:
  - if `depthTestEnable` or `depthWriteEnable` is true, `depthAttachmentFormat` must be a depth
    format.
  - if `depthAttachmentFormat != Undefined`, it must be a depth format (reject a color format in the
    depth slot).
  - `depthWriteEnable = true` with `depthTestEnable = false` is allowed (valid Vulkan), but document
    that B26's scene pipeline enables both.
- Vulkan backend: when `depthAttachmentFormat != Undefined`, build a real
  `VkPipelineDepthStencilStateCreateInfo` and set
  `VkPipelineRenderingCreateInfo.depthAttachmentFormat` to the converted depth format. When
  `depthAttachmentFormat == Undefined` and both depth booleans are false, keep
  `pDepthStencilState = nullptr` and `depthAttachmentFormat = VK_FORMAT_UNDEFINED`. Stencil stays
  disabled.

### 4.5 Vulkan texture depth support

`VulkanTexture::Create` must handle depth textures:

- usage flag mapping adds `TextureUsage::DepthStencilAttachment` →
  `VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT`.
- the image view `aspectMask` must be `VK_IMAGE_ASPECT_DEPTH_BIT` for depth formats instead of the
  hardcoded `VK_IMAGE_ASPECT_COLOR_BIT`. Derive the aspect from the format via the shared
  `IsDepthFormat` classifier.
- the command-list layout barrier in `RecordImageTransition` must use the depth aspect for depth
  targets. The current helper hardcodes `ImageSubresourceRange(VK_IMAGE_ASPECT_COLOR_BIT)`; the
  depth target path must pass `VK_IMAGE_ASPECT_DEPTH_BIT`.

No Vulkan handles leak into the public RHI surface; depth follows the same backend-neutral contract
as color.

---

## 5. Implementation Tasks

### B26.T0 Required pre-read

Before coding, read:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/01-core/03a-rendering-rhi.md`
5. `docs/architecture/01-core/03c-rendering-scene.md`
6. `docs/architecture/IMPLEMENTATION_STATUS.md`
7. `engine/rendering/rhi/rhi_rendering.h`
8. `engine/rendering/rhi/rhi_pipeline.h`
9. `engine/rendering/vulkan/vk_command_list.cpp`
10. `engine/rendering/vulkan/vk_pipeline.cpp`
11. `engine/rendering/vulkan/vk_texture.cpp`
12. `engine/application/scene_preview_render_path.cpp`
13. `docs/implementation/phase-2-batch-25-scene-output-pipeline-v0-plan.md` (the pattern this batch follows)

### B26.T1 Add depth format, depth resource state, and CompareOp move to RHI core

Files:

- `engine/rendering/rhi/rhi_types.h`
- `engine/rendering/rhi/rhi_resource_desc.h`
- `engine/rendering/vulkan/vk_common.h`
- `engine/rendering/vulkan/vk_sampler.cpp`
- `engine/rendering/vulkan/vk_physical_device.cpp`
- `engine/rendering/vulkan/vk_physical_device.h` (only if `PhysicalDeviceInfo` needs a `supportsDepthFormat` flag)
- `tests/unit/rendering/test_rhi_types.cpp`
- `tests/unit/rendering/test_rhi_resource_desc.cpp`

Requirements:

- Add `Format::D32_SFloat` and a `constexpr IsDepthFormat(Format)` classifier in `rhi_types.h`.
- **Move `CompareOp` from `rhi_resource_desc.h` to `rhi_types.h`** (pure move, no enumerator/order
  change) so both `SamplerDesc` and the new `DepthStencilState` can use it without `rhi_pipeline.h`
  depending on the resource-desc header. Confirm `SamplerDesc` and any existing users still compile.
- **Hoist `ConvertCompareOp`** from the file-static in `vk_sampler.cpp` into `vk_common.h` as a shared
  `CompareOp → VkCompareOp` converter; update the sampler to call it. No behavior change.
- Add `ResourceState::DepthAttachment`.
- Extend `ToVkFormat` (`D32_SFloat` → `VK_FORMAT_D32_SFLOAT`), `ToVkImageLayout`
  (`DepthAttachment` → `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL` — **not** the
  feature-gated depth-only layout, see §4.3), and the `PipelineStageForLayout2` /
  `AccessMaskForLayout2` helpers with depth-attachment stage/access masks.
- **Probe depth format support at device selection** (`vk_physical_device.cpp`, in the same loop that
  gates dynamic rendering / sync2): call `vkGetPhysicalDeviceFormatProperties` for
  `VK_FORMAT_D32_SFLOAT` and require `VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT` in
  `optimalTilingFeatures`. Devices without it are skipped with a debug log; if no device qualifies,
  surface a clear device-creation error. Do **not** add a silent fallback format.
- Extend `Validate(TextureDesc)`: depth format requires usage to be exactly
  `TextureUsage::DepthStencilAttachment` for B26 and rejects `Sampled`, `TransferSrc`,
  `TransferDst`, `Storage`, and `ColorAttachment`; color format rejects `DepthStencilAttachment`.
  Keep existing messages style.

### B26.T2 Add depth attachment to RenderingInfo and the Vulkan command list

Files:

- `engine/rendering/rhi/rhi_rendering.h`
- `engine/rendering/vulkan/vk_command_list.h`
- `engine/rendering/vulkan/vk_command_list.cpp`
- `tests/unit/rendering/test_rhi_descriptors.cpp`
- `tests/unit/rendering_vulkan/test_vulkan_command_list.cpp`

Requirements:

- Add `RenderingDepthAttachment` and `RenderingInfo::hasDepth` / `depthAttachment`. Remove the
  `no depth` comment.
- Extend `ValidateRenderingInfo` for the depth path: texture-only target, valid handle,
  `DepthStencilAttachment` usage, depth format matching, extent check, `clearDepth` finite and in
  `[0,1]`, and `finalState` must be exactly `DepthAttachment` (reject `ShaderRead`, `CopySrc`,
  `CopyDst`, `Present`, `ColorAttachment`, `Undefined`). Color-only behavior is unchanged when
  `hasDepth` is false.
- Extract the depth-path decision logic into **pure `detail` helpers** so it is unit-testable without
  a live device (see B26.T6): e.g. `detail::ValidateDepthAttachment(info, textureInfo)`,
  `detail::DepthAspectForFormat(format)`, and the active-target bookkeeping. `BeginRendering` itself
  (which calls `vkCmdBeginRendering`) is exercised only by GPU integration smoke.
- In `BeginRendering`, when `hasDepth`:
  - resolve the depth texture's current layout via the same pending-layout-then-device-layout lookup
    used for color.
  - transition it to `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL` (see §4.3 — the depth-only
    layout is feature-gated and must not be used) using a **depth-aspect** barrier.
  - populate `VkRenderingInfo.pDepthAttachment` with a `VkRenderingAttachmentInfo` whose `clearValue`
    uses `depthStencil.depth = clearDepth`.
  - track the active depth target (image + final layout) alongside the active color target.
- In `EndRendering`, transition the depth target to its `finalState` (depth aspect) and record its
  pending layout for the same post-submit commit path color uses. The active-target bookkeeping must
  handle both attachments without assuming a single active image.
- `RecordImageTransition` must accept an aspect mask (or gain a depth-specific sibling) instead of
  hardcoding `VK_IMAGE_ASPECT_COLOR_BIT`.
- Existing single-color callers must remain byte-for-byte behaviorally identical.

### B26.T3 Add depth-stencil state to the graphics pipeline

Files:

- `engine/rendering/rhi/rhi_pipeline.h`
- `engine/rendering/vulkan/vk_pipeline.h`
- `engine/rendering/vulkan/vk_pipeline.cpp`
- `engine/rendering/vulkan/vk_device.cpp`
- `tests/unit/rendering/test_rhi_shader_pipeline.cpp`

Requirements:

- Add `DepthStencilState` and `GraphicsPipelineDesc::depthStencil` (defaulted off). `DepthStencilState`
  uses the relocated `CompareOp` from `rhi_types.h` (B26.T1), so `rhi_pipeline.h` needs no dependency
  on `rhi_resource_desc.h`.
- Extend `Validate(GraphicsPipelineDesc)` per §4.4 (depth test/write enabled requires a depth
  format; any non-`Undefined` depth slot rejects color formats).
- **Thread depth state through the full backend chain — do not stop at `vk_pipeline.cpp`:**
  - `vk_pipeline.h`: add depth fields to `VulkanGraphicsPipeline::CreateInfo` (e.g.
    `bool depthTestEnable`, `bool depthWriteEnable`, `VkCompareOp depthCompareOp`,
    `VkFormat depthAttachmentFormat`), defaulted to the current depth-off values. Update the
    `v0: ... no depth` comment on the class.
  - `vk_device.cpp` (`CreateGraphicsPipeline`, around the `CreateInfo` population): translate
    `desc.depthStencil` into the new `CreateInfo` fields, using the shared `ConvertCompareOp`
    (hoisted to `vk_common.h` in B26.T1) and `ToVkFormat` for the depth format.
  - `vk_pipeline.cpp` (`VulkanGraphicsPipeline::Create`): when
    `depthAttachmentFormat != VK_FORMAT_UNDEFINED`, build a real
    `VkPipelineDepthStencilStateCreateInfo` (`depthTestEnable`, `depthWriteEnable`,
    `depthCompareOp`, stencil disabled, no depth bounds) and set
    `VkPipelineRenderingCreateInfo.depthAttachmentFormat`. When the format is undefined and both
    depth booleans are false, keep `pDepthStencilState = nullptr` and
    `depthAttachmentFormat = VK_FORMAT_UNDEFINED`.
- A pipeline created with default (depth-off) desc must produce the same Vulkan state as today
  (regression guard: the existing scene/triangle/quad pipelines are created with no descriptor edits).

### B26.T4 Add depth aspect support to VulkanTexture

Files:

- `engine/rendering/vulkan/vk_texture.cpp`

Requirements:

- Map `TextureUsage::DepthStencilAttachment` → `VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT`.
- Add `TextureUsage::DepthStencilAttachment` to `VulkanTexture::Create`'s supported-usage mask;
  the current implementation rejects any usage bits outside the explicit whitelist before it calls
  the usage converter.
- Choose the image-view `aspectMask` from the format (`VK_IMAGE_ASPECT_DEPTH_BIT` for depth formats,
  else color) via the shared `IsDepthFormat` classifier.
- No change to color texture creation behavior.

### B26.T5 Own SceneDepth and bind it in the scene pass

Files:

- `engine/application/scene_preview_render_path.cpp`

Requirements:

- Add a persistent `sceneDepth` `TextureHandle` + width/height to `Impl`, mirroring SceneColor.
- Add `EnsureSceneDepth` / `DestroySceneDepth` mirroring the SceneColor helpers:
  - descriptor: SceneColor extent, `Format::D32_SFloat`, `TextureUsage::DepthStencilAttachment`.
  - recreate only on extent change; `WaitIdle()` before destroying an in-flight depth texture.
  - zero extent returns a clear error, never a 0x0 texture.
- Call `EnsureSceneDepth` next to `EnsureSceneColor` in `Create` and `Tick`.
- Destroy SceneDepth in `DestroyImpl` after `WaitIdle`, alongside SceneColor.
- Build the scene pipeline with `depthStencil = { depthTestEnable = true, depthWriteEnable = true,
  depthCompareOp = CompareOp::Less, depthAttachmentFormat = Format::D32_SFloat }`.
- In the `scene_color` pass, set `hasDepth = true` and the depth attachment (target = SceneDepth,
  `clearDepth = 1.0`, `loadOp = Clear`, `storeOp = DontCare`, `finalState = DepthAttachment`).
- The tonemap pass and SceneColor handling are untouched.

### B26.T6 Tests and validation

Required unit tests:

- RHI types / desc:
  - `IsDepthFormat(D32_SFloat)` true; false for all color formats and `Undefined`.
  - `TextureDesc` with depth format + `ColorAttachment` usage fails; color format +
    `DepthStencilAttachment` fails; depth format + exactly `DepthStencilAttachment` passes.
  - `TextureDesc` with depth format + `Sampled`, `TransferSrc`, `TransferDst`, or `Storage` usage
    fails in B26, because depth sampling/copying is explicitly deferred.
  - mixed depth usages such as `DepthStencilAttachment | Sampled` fail; the only valid B26 depth
    usage is exactly `DepthStencilAttachment`.
- Rendering descriptors:
  - `RenderingDepthAttachment` defaults to texture-target-neutral data with
    `format = Undefined`, `clearDepth = 1.0`, `loadOp = Clear`, `storeOp = DontCare`, and
    `finalState = DepthAttachment`.
  - default `RenderingInfo` has `hasDepth = false` and preserves the existing color-only defaults in
    `tests/unit/rendering/test_rhi_descriptors.cpp`.
- Pipeline:
  - default desc (depth off) validates and reports no depth format.
  - `depthTestEnable = true` with `depthAttachmentFormat = Undefined` (or a color format) fails.
  - valid depth-compatible desc with depth test + write enabled passes.
- Vulkan command-list **pure detail helpers** (no live device — this is the testable seam, since
  real `BeginRendering` calls `vkCmdBeginRendering` on a live `VkCommandBuffer` and cannot be unit
  tested without a GPU; the existing `test_vulkan_command_list.cpp` only covers the pure
  `FindLatestPendingTextureLayout` helper for exactly this reason):
  - `detail::ValidateDepthAttachment` (or equivalently the depth branch of `ValidateRenderingInfo`
    refactored to take a plain `TextureInfo`): swapchain depth target fails; missing
    `DepthStencilAttachment` usage fails; depth format mismatch fails; extent overflow fails;
    `clearDepth` NaN/inf/out-of-`[0,1]` fails; `finalState` other than `DepthAttachment` fails;
    a fully valid depth attachment passes.
  - `detail::DepthAspectForFormat` (or the shared aspect selector): depth format → depth aspect,
    color format → color aspect.
  - color-only `RenderingInfo` (`hasDepth = false`) still passes the existing validation path
    unchanged.
  - the pending-layout commit logic, extended to assert a depth handle's final layout is recorded
    for post-submit commit (reuse and extend the Batch 25 `FindLatestPendingTextureLayout`
    assertions).

Required integration checks (GPU-gated, smoke level — pixel occlusion remains out of scope):

- `duct_test_scene_renderer_integration` still creates the path and renders frames with the depth
  attachment present.
- A GPU/window smoke run exercises real `BeginRendering`/`EndRendering` with a color+depth
  `RenderingInfo` (the part not unit-testable): both attachments are recorded, the depth image is
  transitioned on the depth aspect, and there are **no validation-layer errors** (this is where the
  `DEPTH_STENCIL_ATTACHMENT_OPTIMAL` layout choice and the D32 device probe are actually exercised).
- Do not add test-only public getters just to inspect render-path internals. Treat the GPU smoke's
  real execution plus validation-layer silence as coverage for the backend recording path; cover
  depth descriptor and pipeline-state declarations through RHI/unit helper tests.

Required commands (Windows NMake first; GPU presets where hardware/display allow):

```powershell
python tools/check_include_boundaries.py --root .
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
```

Windows compiler portability when local LLVM/clang-cl is available:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-clangcl --output-on-failure
```

GPU checks when hardware/display are available:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure
```

If `debug-vcpkg-gpu` is blocked by a generator-mismatched existing `build/debug` tree, do not reset
or delete build output as part of this batch. Use the independent clang-cl GPU preset if local LLVM
is available, or report the exact blocker:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-clangcl-gpu --output-on-failure
```

Linux portability:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

If GPU checks are not run, the implementer must state the reason and provide the non-GPU evidence.
No shader recompilation is expected; if any `.glsl` changes, run `duct_validate_shaders`.

### B26.T7 Documentation sync

Files:

- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/IMPLEMENTATION_STATUS.md`
- `README.md` only if current-state claims change

Required doc updates:

- RHI current state: render targets support an optional depth attachment; pipelines carry
  depth-stencil state; `D32_SFloat` exists.
- Scene Renderer current state: the scene pass renders with depth test + write into a
  `D32_SFloat` SceneDepth texture owned by the application render path.
- Status matrix: note depth attachment as 🟡 v0 and keep the deferred list explicit (depth pre-pass,
  shadow maps, depth sampling, stencil, reverse-Z, MSAA depth, FrameGraph-managed depth).

---

## 6. Acceptance Criteria

1. The scene `scene_color` pass renders with a real depth attachment; the scene pipeline enables
   depth test + depth write with `CompareOp::Less`.
2. A persistent `D32_SFloat` SceneDepth RHI texture is created, resized with SceneColor, and
   destroyed with explicit ownership in the application render path.
3. `RenderingInfo` carries an optional, strongly-typed depth attachment; `hasDepth = false` is
   byte-for-byte behaviorally identical to the pre-B26 color-only path.
4. `GraphicsPipelineDesc` carries depth-stencil state defaulted off; existing color-only pipelines
   compile and behave unchanged without descriptor edits.
5. RHI exposes a depth format (`D32_SFloat`), a depth resource state (`DepthAttachment`), and a
   backend-neutral `IsDepthFormat` classifier; no Vulkan types leak into the public RHI surface.
6. Depth image layout transitions use the depth aspect and the same per-submit layout-commit path
   color textures use.
7. Validation rejects: depth target on swapchain, depth target missing exact
   `DepthStencilAttachment` usage, depth target with any final state other than `DepthAttachment`,
   non-finite or out-of-range `clearDepth`, depth test/write enabled pipeline without a depth
   format, and depth/color format-usage mismatches.
8. Triangle and textured-quad paths remain color-only and unaffected; the tonemap pass remains
   color-only.
9. Unit tests cover depth format classification, depth descriptor validation, depth pipeline
   validation, and command-list pure helper seams for depth validation/aspect selection/pending
   layout bookkeeping; GPU smoke covers the real `vkCmdBeginRendering` color+depth recording path.
10. Include boundary check passes without weakening rules.
11. Full Windows NMake configure/build/CTest passes.
12. GPU/window smoke tests pass where available or are explicitly reported as not run, with no
    validation-layer errors.
13. Windows clang-cl verification passes when local LLVM is available, or the exact local LLVM
    blocker is reported.
14. Linux GCC/Clang verification passes or blockers are reported with exact failure evidence.
15. Architecture docs and the implementation status matrix reflect depth attachment support and keep
    the deferred list explicit.

---

## 7. Stop Conditions

Stop and revise the plan instead of coding through if any of these occur:

1. Depth attachment support requires exposing Vulkan handles or aspect masks in the public RHI API.
2. The depth image cannot be transitioned through the existing `BeginRendering`/`EndRendering` +
   per-submit commit mechanism without a broader barrier redesign.
3. Tracking two active render targets (color + depth) in the command list cannot be done without
   restructuring frame lifetime beyond this batch.
4. `D32_SFloat` support cannot be probed cleanly through the existing physical-device selection path,
   or the combined `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL` layout still triggers
   validation errors for the depth-only `D32_SFloat` attachment.
5. Adding the depth attachment field to `RenderingInfo` or `GraphicsPipelineDesc` breaks existing
   callers in a way that needs more than a defaulted-off field.
6. SceneDepth resize/destruction cannot be made safe with the existing `WaitIdle`-then-recreate
   policy used for SceneColor.
7. Depth verification is found to require readback/golden-image infrastructure to be meaningful at
   all (it should not — descriptor/recording/smoke coverage is sufficient for B26).
8. Implementation drifts into depth pre-pass, shadow maps, depth sampling, stencil, reverse-Z, or
   MSAA before the basic color+depth scene pass is accepted.
9. Include-boundary rules would need to be weakened.

---

## 8. Suggested Commit Slicing

| Commit | Scope |
|--------|-------|
| `feat(rhi): add depth format, state, and pipeline depth-stencil` | `Format::D32_SFloat`, `IsDepthFormat`, `ResourceState::DepthAttachment`, format/layout conversions, `DepthStencilState` in `GraphicsPipelineDesc`, descriptor/pipeline validation, RHI unit tests. |
| `feat(rhi): render to a depth attachment in the vulkan backend` | `RenderingInfo` depth attachment, command-list begin/end depth transitions with depth aspect, Vulkan texture depth aspect/usage, pipeline depth state, command-list unit tests. |
| `feat(application): render scene pass with depth test` | SceneDepth ownership/lifecycle, depth-enabled scene pipeline, depth attachment in `scene_color`, GPU smoke updates, docs sync. |

Keep commits semantic. Do not mix unrelated cleanup or formatting.

---

## 9. Review Checklist

Reviewers should explicitly check:

- Does the scene pipeline actually enable depth test + write, and does the pass bind a real depth
  image (not `nullptr` depth state with a claimed feature)?
- Is `hasDepth = false` provably identical to the old color-only path?
- Are depth image transitions on the depth aspect, not the hardcoded color aspect?
- Does depth layout commit only after a successful submit, reusing the color mechanism?
- Are RHI public APIs still backend-neutral (no Vulkan format/layout/aspect leakage)?
- Is `IsDepthFormat` a single shared definition used by both RHI validation and the backend, not
  duplicated?
- Does validation reject every invalid depth combination listed in §4 and §6.7?
- Is SceneDepth owned, resized, and destroyed with the same safety pattern as SceneColor?
- Do triangle/textured-quad/tonemap paths remain untouched?
- Did docs update actual current state, and stay honest that pixel-occlusion regression is still
  deferred for lack of readback?
- Did the implementation avoid drifting into shadows, pre-pass, depth sampling, stencil, or reverse-Z?
