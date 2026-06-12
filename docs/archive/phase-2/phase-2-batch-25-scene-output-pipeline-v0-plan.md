# Phase 2 Batch 25 - Scene Output Pipeline v0 Plan

> Created: 2026-05-25
> Baseline: Batch 24 landed opaque direct-light PBR v1 (`0e50844`) and shader validation gate (`2542f35`).
> Goal: replace the current direct-to-swapchain scene path with a real renderer output chain:
> `SceneRenderer -> SceneColor texture -> Tonemap graphics pass -> swapchain backbuffer`.

---

## 0. Verdict

Batch 25 should not start shadows, IBL, bloom, VFX, or Phase 3 systems yet.

The current highest-value engineering step is to establish a durable output pipeline. This is not
"paper pipeline" work: the accepted result must change the actual `rendering.mode = "scene"` frame
path so scene rendering writes to an RHI texture first, then a postprocess tonemap pass presents to
the backbuffer.

This batch deliberately uses a graphics full-screen tonemap pass, not compute. The current RHI has
graphics pipelines and `Draw()`, but no compute pipeline creation or `Dispatch()` command. A graphics
tonemap pass is a valid production route and keeps this batch focused on output ownership instead of
opening the compute-RHI surface.

---

## 1. Current Repo Facts

| Area | Current Reality |
|------|-----------------|
| Scene Renderer | `engine/application/scene_preview_render_path.cpp` builds the scene pass and calls `RHICommandList::BeginRendering()` against the implicit swapchain image. |
| Batch 24 output | `docs/architecture/01-core/03c-rendering-scene.md` states opaque direct-light PBR v1 is implemented, and explicitly defers HDR/tonemapping/post-processing. |
| RHI attachment API | `engine/rendering/rhi/rhi_rendering.h` has `RenderingInfo` with one color attachment, but no texture target. `vk_command_list.cpp` always uses the current swapchain image/view. |
| RHI formats | `engine/rendering/rhi/rhi_types.h` only exposes RGBA8 UNorm/SRGB formats. No `R16G16B16A16_SFloat` internal HDR format exists yet. |
| RHI textures | `CreateTexture()` exists and Vulkan textures support sampled, transfer, and color attachment usage. They are not usable as render targets through `BeginRendering()` yet, and the public `RHIDevice` API has no `GetTextureInfo()` equivalent to `GetBufferInfo()` yet. |
| Frame Graph | `FrameGraphBuilder::CreateTexture()` is documented as "declared, not allocated"; `FrameGraph::Execute()` only executes callbacks. It does not allocate transient textures or insert real resource transitions. |
| Postprocess | `engine/rendering/postprocess/tonemap_pass.cpp` adds a named `Tonemap` pass with an empty callback. `PostProcessImage` only stores a FrameGraph resource handle, dimensions, and format. |
| Shader validation | `shaders/CMakeLists.txt` defines `duct_validate_shaders`; CI configures with `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON` and runs unit tests including the shader gate. |
| Tests | Existing GPU/window tests are gated by `DUCT_ENABLE_GPU_TESTS`. Current scene tests prove no-crash/render-path execution, not pixel correctness. |

---

## 2. Architecture Decision

### 2.1 Target frame shape

```text
ScenePreviewRenderPath::Tick()
  updates ECS, camera, lighting, draw commands, frame UBO
  ensures persistent SceneColor texture matches swapchain extent

ScenePreviewRenderPath::BuildFrameGraph()
  Pass 1: SceneRender
    color target = SceneColor texture
    final state = ShaderRead

  Pass 2: Tonemap
    input = SceneColor texture
    color target = swapchain backbuffer
    final state = Present
```

### 2.2 Ownership

| Object | Owner | Reason |
|--------|-------|--------|
| Scene draw extraction | `duct_scene_renderer` | Renderer stays reusable and ECS-read-only. |
| SceneColor texture lifetime | `duct_application` scene render path in B25 | FrameGraph does not allocate real textures yet; app owns the path-specific output resource. |
| Tonemap pipeline/shaders/descriptors | `duct_postprocess` | Postprocess remains L4 and independent from Scene/SceneRenderer. |
| Backbuffer acquisition/present | RHI/Application | Existing frame lifecycle remains unchanged. |

Do not add a generic `RenderOutputManager` unless implementation shows real duplication. One
application path can own one persistent output texture without creating a premature abstraction.

### 2.3 Why this is not a shortcut

- It removes the known direct-to-swapchain limitation from the real scene path.
- It does not claim FrameGraph transient allocation or memory aliasing exists.
- It does not leave a fake tonemap pass that returns success without recording GPU work.
- It introduces the minimum RHI concept required by later shadows, bloom, IBL, screenshot/readback,
  and golden-image tests: rendering into a non-swapchain texture.

---

## 3. Non-Goals

| Item | Deferred Reason |
|------|-----------------|
| Full FrameGraph allocator/aliasing | Too broad. B25 uses explicit persistent RHI textures and documents that FrameGraph resource allocation remains future work. |
| Compute postprocess | RHI has no compute pipeline or `Dispatch()` command yet. |
| Auto exposure | Needs luminance reduction/histogram and temporal state. |
| Bloom | Needs downsample chain and multiple postprocess temporaries after SceneColor exists. |
| TAA/SSR/DOF | Require depth, motion vectors, history textures, and more pass contracts. |
| Depth target | Important for real scene complexity, but not required to establish SceneColor -> Tonemap. |
| HDR display output | B25 is internal HDR SceneColor to SDR swapchain. Extended-color swapchain is future work. |
| Golden image regression | Current RHI lacks offscreen headless/readback infrastructure; B25 can unblock it but should not implement the whole system. |
| Editor controls | No postprocess UI, CVar editor, or material editor work in this batch. |

---

## 4. Public Contract Changes

### 4.1 RHI format support

Add an internal HDR-capable texture/render-target format to `rhi::Format`, using the project naming
style:

```cpp
enum class Format : std::uint32_t {
    Undefined = 0,
    B8G8R8A8_UNorm,
    R8G8B8A8_UNorm,
    B8G8R8A8_SRGB,
    R8G8B8A8_SRGB,
    R16G16B16A16_SFloat,
};
```

Required backend support:

- texture creation conversion to `VK_FORMAT_R16G16B16A16_SFLOAT`
- graphics pipeline color attachment format conversion
- texture sampling descriptor binding
- validation/unit coverage in `duct_test_rhi_types` and resource-desc tests

Do not add HDR swapchain negotiation in this batch.

### 4.2 RHI color attachment targeting

Extend `RenderingInfo` without changing the command-list function name:

```cpp
enum class RenderingAttachmentTargetKind : std::uint8_t {
    Swapchain,
    Texture,
};

struct RenderingAttachmentTarget {
    RenderingAttachmentTargetKind kind = RenderingAttachmentTargetKind::Swapchain;
    TextureHandle texture{};
};

struct RenderingColorAttachment {
    RenderingAttachmentTarget target{};
    Format format = Format::Undefined;
    ClearColor clearColor{};
    LoadOp loadOp = LoadOp::Clear;
    StoreOp storeOp = StoreOp::Store;
    // Backward-compatible default for existing swapchain callers only.
    ResourceState finalState = ResourceState::Present;
};
```

Rules:

- `Swapchain` target ignores `texture` and must end in `ResourceState::Present`.
- `Texture` target requires a valid `TextureHandle` whose `TextureDesc` includes
  `TextureUsage::ColorAttachment`.
- `Texture` target must not end in `ResourceState::Present`; `Present` is swapchain-only.
- A texture color target may end in `ResourceState::ShaderRead` so the tonemap pass can sample it.
- The RHI owns the current state of texture targets for this narrow render-target path. This is not
  a full public barrier API or FrameGraph barrier system.
- No Vulkan handles or image views leak into the public RHI API.
- Validate dimensions and formats before recording. Zero extent is an error.

If this shape conflicts with existing code during implementation, choose an equivalent strongly
typed target contract. Do not use magic invalid handles to mean "swapchain" in public API.

### 4.3 RHI texture metadata query

Add a public texture-info query beside the existing buffer-info query so render-target validation
does not depend on Vulkan-private accessors:

```cpp
struct TextureInfo {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t depth = 0;
    std::uint32_t mipLevels = 0;
    std::uint32_t arrayLayers = 0;
    Format format = Format::Undefined;
    TextureDimension dimension = TextureDimension::Texture2D;
    TextureUsage usage = TextureUsage::None;
    std::uint32_t samples = 1;
};

[[nodiscard]] virtual auto GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> = 0;
```

Rules:

- `CreateTexture()` must retain enough descriptor metadata to answer `GetTextureInfo()` after
  backend resource creation.
- Invalid or destroyed handles return `ErrorCode::InvalidData` or the project's closest existing
  handle-validation error.
- `BeginRendering()` texture-target validation must use this metadata contract or an equivalent
  backend-neutral helper; it must not rely on public Vulkan handles or unchecked private casts.
- Texture current state can be backend-internal state and does not need to be exposed by
  `GetTextureInfo()` in B25.

### 4.4 Postprocess texture contract

Replace the current virtual-only `PostProcessImage` with a texture-backed contract:

```cpp
struct PostProcessImage {
    rhi::TextureHandle texture{};
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
};
```

`resource` remains optional metadata for FrameGraph declarations. Real execution must use the RHI
texture handle. Do not let a valid FrameGraph handle with an invalid RHI texture pass validation for
an executable postprocess pass.

### 4.5 Tonemap resource creation boundary

`duct_postprocess` may own RHI tonemap resources, but it must not own filesystem layout decisions.
Use an explicit creation contract:

```cpp
struct TonemapPassCreateDesc {
    std::span<const std::byte> vertexShaderSpirv;
    std::span<const std::byte> fragmentShaderSpirv;
    rhi::Format outputFormat = rhi::Format::Undefined;
};
```

Rules:

- `ScenePreviewRenderPath` or an application-level helper loads `shaders/postprocess/*.spv` from the
  configured shader directory.
- `duct_postprocess` creates shader modules from SPIR-V byte spans or from explicitly supplied
  shader handles. It must not hardcode paths, read `DUCT_SHADER_DIR`, or depend on application
  filesystem conventions.
- Ownership must be explicit: if postprocess creates shader modules, its destroy helper destroys
  those modules; if application-created shader handles are supplied instead, the owner/destroyer is
  stated in the API and tests.

---

## 5. Implementation Tasks

### B25.T0 Required pre-read

Before coding, read:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/01-core/03a-rendering-rhi.md`
5. `docs/architecture/01-core/03c-rendering-scene.md`
6. `docs/architecture/02-systems/16-post-processing.md`
7. `docs/architecture/05-infrastructure/15-build-system.md`
8. `docs/architecture/05-infrastructure/28-testing.md`
9. `engine/application/scene_preview_render_path.cpp`
10. `engine/rendering/rhi/rhi_rendering.h`
11. `engine/rendering/vulkan/vk_command_list.cpp`
12. `engine/rendering/postprocess/tonemap_pass.*`

### B25.T1 Add targetable offscreen color attachments to RHI

Files:

- `engine/rendering/rhi/rhi_types.h`
- `engine/rendering/rhi/rhi_rendering.h`
- `engine/rendering/rhi/rhi_resource_desc.h`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/vulkan/vk_common.h`
- `engine/rendering/vulkan/vk_texture.h`
- `engine/rendering/vulkan/vk_texture.cpp`
- `engine/rendering/vulkan/vk_device.h`
- `engine/rendering/vulkan/vk_command_list.h`
- `engine/rendering/vulkan/vk_command_list.cpp`
- `engine/rendering/vulkan/vk_device.cpp`
- `tests/shared/rendering/mock_rhi_device.h`
- `tests/unit/rendering/test_rhi_types.cpp`
- `tests/unit/rendering/test_rhi_resource_desc.cpp`
- `tests/unit/rendering/test_rhi_descriptors.cpp` or a new focused test

Requirements:

- Add `Format::R16G16B16A16_SFloat` and Vulkan conversion coverage.
- Add `TextureInfo` and `RHIDevice::GetTextureInfo()`; implement it in Vulkan and test/mocks.
- Store the original texture metadata needed for `GetTextureInfo()` and render-target validation.
- Add narrow internal texture current-state tracking for render-target textures, initialized to
  `ResourceState::Undefined` when a texture is created.
- Make `BeginRendering()` select either the current swapchain image/view or a valid
  `TextureHandle` image/view.
- Add explicit transition behavior for:
  - swapchain: `Undefined -> ColorAttachment -> Present`
  - texture target: internally tracked current state -> `ColorAttachment` -> requested `finalState`
- `EndRendering()` must transition the active rendering target recorded by `BeginRendering()`. It
  must not always transition the current swapchain image.
- Record pending texture final states on the command list and commit them only after
  `vkQueueSubmit` succeeds in `SubmitAndPresent()`. If `vkQueueSubmit` fails, do not advance texture
  state. If present fails after a successful submit, texture states still commit because the command
  buffer was submitted.
- Reject texture-target `finalState = Present`; `Present` remains swapchain-only.
- Keep the API backend-neutral.
- Keep existing triangle/textured-quad/scene direct callers compiling by using default
  `Swapchain` target.
- Add validation for invalid texture handles, unsupported usage, undefined format, and zero extent.

Do not add generic barrier APIs unless the texture-target path cannot be implemented correctly
through `BeginRendering()`/`EndRendering()` attachment state.

### B25.T2 Add SceneColor resource ownership in application scene path

Files:

- `engine/application/scene_preview_render_path.cpp`
- `engine/application/scene_preview_render_path.h` only if a public test hook is unavoidable
- optional internal helper header under `engine/application/` only if it removes real duplication

Requirements:

- Add app-owned persistent SceneColor texture state to `ScenePreviewRenderPath::Impl`.
- SceneColor descriptor:
  - width/height = current swapchain extent
  - format = `rhi::Format::R16G16B16A16_SFloat`
  - usage includes `TextureUsage::ColorAttachment | TextureUsage::Sampled`
  - include `TextureUsage::TransferSrc` only if a test/readback path in this batch genuinely uses it
- Recreate SceneColor only when extent or format changes.
- Do not track SceneColor layout state in `ScenePreviewRenderPath`; the current game loop submits
  outside the render path, so texture state commit belongs in the RHI command-list/device layer.
- On resize, avoid destroying an in-flight texture. The conservative acceptable policy is:
  - mark dirty on resize
  - call `RHIDevice::WaitIdle()` before destroying/recreating the old SceneColor
  - document the future optimization path
- Zero extent should return a clear `Result` error or skip through existing minimized-window flow;
  it must not create a 0x0 texture.
- Destroy SceneColor before RHI device shutdown and after GPU idle, following the existing shutdown
  safety pattern.

### B25.T3 Render scene pass into SceneColor

Files:

- `engine/application/scene_preview_render_path.cpp`
- `tests/integration/rendering/test_scene_renderer.cpp`

Requirements:

- Build the scene graphics pipeline with `colorAttachmentFormat = sceneColorFormat`.
- In `BuildFrameGraph()`, rename the scene pass to a clear name such as `scene_color`.
- Begin the scene pass using texture target = SceneColor and `finalState = ShaderRead`; let RHI use
  its internally tracked current texture state as the transition source.
- Do not set texture-target `finalState = Present` to reuse the swapchain default.
- Keep all existing draw command behavior: set pipeline, viewport/scissor, frame descriptor set,
  material descriptor set, push constants, indexed draw.
- Do not present or transition the swapchain from the scene pass.
- Existing `TriangleRenderPath` and `TexturedQuadRenderPath` remain direct-to-swapchain for now.

### B25.T4 Replace placeholder tonemap with real graphics pass

Files:

- `engine/rendering/postprocess/postprocess_types.h`
- `engine/rendering/postprocess/tonemap_pass.h`
- `engine/rendering/postprocess/tonemap_pass.cpp`
- `engine/rendering/postprocess/CMakeLists.txt`
- `engine/rendering/rhi/rhi_shader.h` only for existing `ShaderModuleDesc` shape reference
- `tests/unit/rendering/test_postprocess.cpp`
- optional `tests/unit/rendering/test_tonemap_pass.cpp`

Required design:

- `duct_postprocess` owns a reusable tonemap pass resource object. Suggested shape:

```cpp
struct TonemapPassResources {
    rhi::ShaderHandle vertexShader{};
    rhi::ShaderHandle fragmentShader{};
    rhi::DescriptorLayoutHandle descriptorLayout{};
    rhi::DescriptorSetHandle descriptorSet{};
    rhi::SamplerHandle sceneColorSampler{};
    rhi::PipelineHandle pipelineLayout{};
    rhi::PipelineHandle pipeline{};
    rhi::Format outputFormat = rhi::Format::Undefined;
};
```

- Provide explicit create/destroy helpers or a small RAII class. The chosen shape must make
  resource ownership and destruction order obvious.
- Resource creation takes `TonemapPassCreateDesc` SPIR-V byte spans or an equivalently explicit
  shader-handle ownership contract. `duct_postprocess` must not read shader files or know shader
  directories.
- Tonemap input must be a valid texture-backed `PostProcessImage`.
- Tonemap output in B25 is the swapchain backbuffer. Do not require an intermediate LDR texture.
- The pass records real GPU commands:
  - update descriptor for the current SceneColor texture when the input texture changes
  - `BeginRendering()` to swapchain
  - bind tonemap pipeline
  - set viewport/scissor
  - bind descriptor set
  - draw full-screen triangle
  - `EndRendering()`
- Delete the current empty callback behavior. A tonemap pass that does not issue draw commands is a
  failure.

### B25.T5 Add postprocess tonemap shaders

Files:

- `shaders/postprocess/tonemap.vert.glsl` (new)
- `shaders/postprocess/tonemap.frag.glsl` (new)
- `shaders/postprocess/tonemap.vert.spv` (new)
- `shaders/postprocess/tonemap.frag.spv` (new)
- optional `shaders/postprocess/README.md`
- `tools/validate_shaders.py` only if the current scanner misses the new directory

Shader requirements:

- Full-screen triangle vertex shader generated from `gl_VertexIndex`; no vertex buffer.
- Fragment shader samples SceneColor and applies:
  - exposure multiplier, default `1.0`
  - ACES fitted curve or Reinhard curve
  - clamp/saturate to `[0, 1]`
- Use descriptor set/binding names documented in the README.
- Do not implement bloom, auto exposure, color grading, vignette, film grain, or dithering.
- Regenerate `.spv` and ensure `duct_validate_shaders` validates the new shader pair.

### B25.T6 Integrate postprocess into ScenePreviewRenderPath

Files:

- `engine/application/scene_preview_render_path.cpp`
- `engine/application/CMakeLists.txt`
- `tests/integration/rendering/CMakeLists.txt`
- `tests/integration/rendering/test_scene_renderer.cpp`

Requirements:

- Link `duct_application` against `duct_postprocess`.
- Load `shaders/postprocess/tonemap.*.spv` in `ScenePreviewRenderPath` or an application-level
  shader-loading helper using the configured shader directory, then pass SPIR-V bytes or explicit
  shader handles into `duct_postprocess`.
- Create/destroy tonemap resources in `ScenePreviewRenderPath`; destruction order must be explicit
  and must release descriptor/pipeline/sampler/shader resources before RHI device shutdown.
- Recreate the tonemap pipeline if the swapchain format changes.
- Do not recreate the tonemap pipeline just because SceneColor is resized; update the descriptor set
  for the new SceneColor texture before the next tonemap draw.
- Build pass order:
  1. `scene_color`
  2. `tonemap`
- The integration test should fail if graph execution cannot execute both passes.
- Keep renderer semantics out of `duct_postprocess`; the postprocess module only sees input image,
  output target, and exposure/viewport data.

### B25.T7 Tests and validation

Required unit tests:

- RHI format enum and conversion-facing validation:
  - `R16G16B16A16_SFloat` exists and is accepted by texture descriptors.
  - undefined render target format fails.
  - `GetTextureInfo()` returns width/height/format/usage for a valid texture.
  - `GetTextureInfo()` fails for invalid or destroyed texture handles.
  - texture target without valid handle fails validation.
  - texture target without `ColorAttachment` usage fails.
  - texture target with `finalState = Present` fails validation.
  - texture target records transitions from internal texture state instead of hardcoding swapchain
    transitions.
  - a newly created texture records `Undefined -> ColorAttachment -> ShaderRead` for the first
    submitted scene pass, then `ShaderRead -> ColorAttachment -> ShaderRead` for the next submitted
    scene pass.
  - texture state advances after submit success, not after mere command recording.
- Postprocess:
  - default `PostProcessImage` has invalid texture/resource and zero extent.
  - texture-backed input validates.
  - invalid input texture fails.
  - zero dimensions fail.
  - unsupported output extent fails.
  - pass execution records at least `BeginRendering`, `SetPipeline`, descriptor bind, `Draw(3)`,
    and `EndRendering` in a mock command list.
  - pass resource creation uses supplied SPIR-V bytes or supplied shader handles; unit tests must not
    depend on filesystem shader paths.
  - empty placeholder behavior is gone.

Required integration checks:

- Existing `duct_test_scene_renderer_integration` still creates the scene path and renders frames.
- Add or update a GPU/window integration test to verify the path contains both scene and tonemap
  passes. This can be a no-crash smoke test; pixel comparison remains out of scope.
- Existing triangle and textured quad GPU tests must still pass when GPU tests are enabled.

Required shader checks:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_validate_shaders
```

Required local full checks:

```powershell
python tools/check_include_boundaries.py --root .
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
```

GPU checks when hardware/display are available:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure
```

Linux portability:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

If GPU checks are not run, the implementer must state the reason and provide the non-GPU evidence.

### B25.T8 Documentation sync

Files:

- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/02-systems/16-post-processing.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/05-infrastructure/15-build-system.md` only if shader/build workflow changes
- `docs/architecture/05-infrastructure/28-testing.md` only if test registration strategy changes
- `README.md` only if public run instructions or current-state claims are changed

Required doc updates:

- RHI current state includes texture color attachments and `R16G16B16A16_SFloat`.
- Scene Renderer current state says scene mode renders to SceneColor before tonemap.
- Postprocess current state says Tonemap v0 is a real graphics pass, not the full postprocess stack.
- Module registry updates direct dependencies:
  - `duct_application` now links `duct_postprocess`
  - `duct_postprocess` current direct dependencies match CMake reality
- Deferred list remains explicit: FrameGraph allocator, depth target, bloom, TAA, IBL, shadows,
  HDR display output, golden images.

---

## 6. Acceptance Criteria

1. `rendering.mode = "scene"` no longer renders the scene pass directly to the swapchain.
2. A real SceneColor RHI texture is created, resized, sampled, and destroyed with explicit ownership.
3. `RHICommandList::BeginRendering()` can target either swapchain or a texture without exposing Vulkan types.
4. SceneColor uses an internal HDR-capable format (`R16G16B16A16_SFloat`) unless implementation hits a documented stop condition.
5. Public RHI exposes backend-neutral texture metadata sufficient to validate render-target format,
   extent, and usage.
6. RHI tracks texture current state across submitted frames so the second and later SceneColor frames
   do not reuse the first-frame `Undefined` transition.
7. `duct_postprocess` no longer contains an empty tonemap placeholder callback.
8. Tonemap is a real graphics pass that draws a full-screen triangle into the backbuffer.
9. Tonemap shader loading is owned by application-level code or an explicit loader contract; the
   postprocess module does not hardcode shader paths.
10. The scene path FrameGraph contains both scene-color and tonemap passes in order.
11. Existing direct swapchain paths (`triangle`, `textured_quad`) continue to work.
12. Shader source and committed SPIR-V are synchronized by `duct_validate_shaders`.
13. Unit tests cover invalid descriptors, texture metadata, texture state transitions, resource
    lifetime validation, and pass command recording.
14. GPU/window smoke tests pass where available or are explicitly reported as not run.
15. Include boundary check passes without weakening rules.
16. Full Windows NMake configure/build/CTest passes.
17. Linux GCC/Clang verification passes or blockers are reported with exact failure evidence.
18. Architecture docs and module registry match actual CMake and code dependencies.

---

## 7. Stop Conditions

Stop and revise the plan instead of coding through if any of these occur:

1. Offscreen color attachment support requires exposing Vulkan handles in public RHI APIs.
2. Texture render-target validation cannot be expressed through backend-neutral metadata such as
   `TextureInfo`.
3. Texture final-state commit cannot be scoped to successful queue submission without a broader
   frame-lifetime redesign.
4. The RHI cannot transition a texture render target to shader-read state without a broader barrier
   design than B25 can safely include.
5. Adding `R16G16B16A16_SFloat` breaks texture, pipeline, or descriptor contracts in a way that
   requires a large format-system rewrite.
6. A real tonemap pass requires compute pipeline/dispatch work; split compute RHI into a separate
   plan instead of faking it.
7. SceneColor resize/destruction cannot be made safe without a broader frame-lifetime/fence model.
8. `duct_validate_shaders` cannot validate the new shader pair and the toolchain issue cannot be
   fixed locally.
9. Tonemap resource creation cannot remain independent of application shader paths without a broader
   shader asset/loading design.
10. Include-boundary rules would need to be weakened.
11. Implementation drifts into bloom, shadows, IBL, depth prepass, editor UI, or golden-image
   infrastructure before the B25 output chain is accepted.

---

## 8. Suggested Commit Slicing

| Commit | Scope |
|--------|-------|
| `feat(rhi): support texture color attachments` | RHI format/attachment targeting, texture metadata query, Vulkan implementation, RHI unit tests. |
| `feat(postprocess): add graphics tonemap pass` | Postprocess contract, tonemap resources/pass, shader ownership boundary, shaders, shader validation tests. |
| `feat(application): route scene rendering through scene color` | ScenePreview integration, CMake links, GPU smoke updates, docs sync. |

Keep commits semantic. Do not mix unrelated cleanup or formatting.

---

## 9. Review Checklist

Reviewers should explicitly check:

- Is any pass still a success-returning placeholder?
- Does SceneColor have real RHI texture ownership and cleanup?
- Does the scene path still accidentally render to swapchain before tonemap?
- Are RHI public APIs backend-neutral?
- Are texture state transitions explicit enough to avoid validation errors?
- Can texture-target validation query usage/format/extent without Vulkan-private public APIs?
- Does RHI texture state advance only after submit success, with `Undefined` used only for newly
  created textures?
- Does `duct_postprocess` remain independent from Scene/SceneRenderer/Application?
- Does `duct_postprocess` avoid shader path and filesystem ownership?
- Did docs update actual target dependencies, not aspirational dependencies?
- Did shader validation catch all changed/new `.glsl` and `.spv` files?
- Are GPU tests gated, not accidentally enabled by default?
- Did the implementation avoid broad FrameGraph allocator or compute-RHI scope creep?
