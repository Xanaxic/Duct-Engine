# Batch RF-11 — D3D12 Resource/Draw Parity Executable Spec

> Status: implemented through RF-11 Phase 10; retained for Phase 11 documentation/audit sync
> Depends on: RF-10
> Scope: D3D12 resource/draw/Forward parity slice implemented; remaining work is documentation sync
> Language: Chinese
> Handoff target: 可交给次级模型按阶段执行；每个阶段必须有代码、测试、验证证据

## 0. 执行者必读

RF-11 不是“让 D3D12 能清屏或跑一个特例”。RF-11 的目标是让 D3D12 在当前 Forward scene
slice 上成为真实 public RHI backend：资源、copy/readback、descriptor/root signature、PSO、
command list、indexed draw、FrameGraph barrier、Forward pipeline、device removed diagnostics 都走同一
RHI/FrameGraph/Shader contract。

执行本 spec 前，按顺序读：

1. `CLAUDE.md`
2. `AGENTS.md`
3. `docs/architecture/CODEBASE_REALITY.md`
4. `docs/architecture/01-core/03a-rendering-rhi.md`
5. `docs/architecture/01-core/03g-gpu-memory.md`
6. `docs/architecture/01-core/03h-frame-resources-sync.md`
7. `docs/architecture/01-core/03j-render-runtime.md`
8. `docs/architecture/01-core/03k-render-pipeline-forward.md`
9. `docs/engineering/agent-coding-guidelines.md`
10. `docs/engineering/project-coding-overrides.md`
11. `docs/README.md`
12. `docs/plans/rendering-industrial-foundation-plan.md`

如果实际代码与本 spec 不一致，以代码为当前事实；先修 spec 或停止询问，不要静默猜。

## 1. 目标

D3D12 在 RF-11 结束时必须能通过同一产品入口渲染当前 Forward scene contract：

```text
Application / Editor product frame owner
  -> RenderSetup / RenderFrameLifecycle
  -> RenderRuntimeInstance
  -> ForwardRenderPipelineInstance
  -> FrameGraph compile/execute
  -> RHI resource/command/bind/pipeline API
  -> duct_rhi_dispatch selects Backend::D3D12
  -> duct_rhi_d3d12 executes resource/copy/draw/submit/present/readback
```

必须闭合：

- D3D12 public resource creation/destruction/query path
- D3D12MA-backed committed and placed allocation path
- D3D12 upload/copy/readback for the RF-11 supported texture/buffer formats
- D3D12 bind group layout/group/update/bind path
- D3D12 root signature and PSO path integrated into public `RHIDevice`
- D3D12 command list recording lifecycle and `SubmitAndPresent`
- D3D12 texture/buffer/AS FrameGraph barrier execution or setup-time unsupported diagnostics
- Forward scene/skybox/tonemap shader packages with DXIL
- Forward transparent pass backfilled from RF-05 placeholder into real sorted alpha-blend execution
- Forward pipeline D3D12 path with no upper-layer backend special-case fallback
- Device removed/DRED diagnostics for submitted-frame lifetime hazards
- Meaningful CPU/GPU/real-content tests registered under exact RF-11 targets

## 2. 非目标

- 不实现完整 ray tracing renderer、SBT execution、RT dispatch、mesh shader、async compute parity。
- 不实现 full bindless product renderer。
- 不实现 sparse/tiled resources、virtual texture streaming、live defrag relocation。
- 不把 D3D12 私有类型、`ID3D12*`、D3D12MA object、descriptor heap handles 暴露到 public RHI、
  FrameGraph、Forward、render-runtime、application/editor。
- 不允许 Vulkan fallback、clear-present fallback、manual screenshot-only acceptance。
- 不允许为 D3D12 在 Forward 或 render-runtime 上层写 `if backend == D3D12` 的行为分叉来绕过 RHI。
- 不保留旧代码兼容层来迁就 RF-10 之前的临时命名、proof-only helper、`*Spirv` public 字段、
  broad unsupported tests 或旧 CTest target。方向正确时允许重构、改名、删除废旧文件。

## 3. 当前 repo 事实

已存在：

- Public RHI contract:
  - `engine/rendering/rhi/rhi_device.h`
  - `engine/rendering/rhi/rhi_command_list.h`
  - `engine/rendering/rhi/rhi_resource_desc.h`
  - `engine/rendering/rhi/rhi_shader.h`
  - `engine/rendering/rhi/rhi_bind_group.h`
  - `engine/rendering/rhi/rhi_pipeline.h`
- D3D12 backend:
  - `engine/rendering/d3d12/d3d12_device.h/.cpp`
  - `engine/rendering/d3d12/d3d12_gpu_allocator.h/.cpp`
  - `engine/rendering/d3d12/d3d12_descriptor_storage.h/.cpp`
  - `engine/rendering/d3d12/d3d12_root_signature.h/.cpp`
  - `engine/rendering/d3d12/d3d12_pipeline.h/.cpp`
  - `engine/rendering/d3d12/d3d12_shader.h/.cpp`
  - `engine/rendering/d3d12/d3d12_resource_state.h/.cpp`
  - `engine/rendering/d3d12/d3d12_frame_fence.h/.cpp`
  - `engine/rendering/d3d12/d3d12_device_lost.h/.cpp`
  - `engine/rendering/d3d12/d3d12_debug.h/.cpp`
- FrameGraph AS/buffer declaration shape:
  - `engine/rendering/frame_graph/frame_graph.h`
  - `engine/rendering/frame_graph/frame_graph_compile_plan.h/.cpp`
  - `FrameResourceState::AccelerationStructureBuild`
  - `FrameResourceState::AccelerationStructureRead`
  - `FrameResourceState::Scratch`
  - `FrameGraphCompilePlan::accelerationStructureBarriers`
- Forward/product path:
  - `engine/rendering/render_runtime/**`
  - `engine/rendering/pipelines/forward/**`
  - `engine/rendering/postprocess/tonemap_pass.h/.cpp`
  - `shaders/shader_packages.ductshader`

RF-11 Phase 11 当前事实：

- D3D12 public `RHIDevice` resource/copy/draw/readback path is implemented for the RF-11 supported
  buffer/texture/Forward slice and no longer uses broad unsupported gates for that path.
- D3D12 `RHIFeatureProfile` reports executed resource/draw capabilities for the current Forward
  requirements, including push constants, bind groups and combined image sampler support.
- `duct_test_d3d12_forward_shader_contract` is the CPU shader-package contract test;
  `duct_test_d3d12_forward_pipeline` is the GPU Forward parity target.
- `duct_test_d3d12` is not a CTest test name; it must not be used as RF-11 proof.
- `TonemapPassCreateDesc` uses backend-neutral shader bytecode views with explicit bytecode format.
- `ShaderModuleDesc::format` defaults to `Undefined`; D3D12 paths set DXIL explicitly.
- `shaders/shader_packages.ductshader` contains Forward scene/skybox/tonemap SPIR-V and D3D12 DXIL
  artifacts, and ShaderLibrary lookup selects by target backend/format.
- Public RHI contains final `TransitionResources` barrier contract and AS state/handle shape.
- FrameGraph consumes `TransitionResources` for texture/backbuffer and backed buffer/scratch
  barriers; native AS storage/build ownership remains an explicit future gap with unsupported
  diagnostics instead of mapping to `Common`.

## 4. Hard invariants

- D3D12 is a first-class backend. Passing Vulkan tests does not prove D3D12 parity.
- Upper rendering modules see only backend-neutral RHI, FrameGraph, ShaderLibrary, RenderRuntime, and
  Forward contracts.
- Unsupported behavior must be setup-time or call-time `Result<T>` error with useful diagnostics.
- No silent fallback to Vulkan, default resource, default shader, default descriptor, or clear-only path.
- No legacy compatibility promise for old internal rendering test names, shader field names, or
  proof-only D3D12 helper classes.
- All fallible new APIs return `duct::Result<T>` / `Result<void>`.
- Public headers remain self-contained and contain no Windows/D3D12 headers.
- D3D12MA/VMA/native allocation objects stay backend-private.
- Every handle registry must reject stale generation and invalid index.
- Device removed/lost after submitted work poisons unsafe frame-slot lifetime and is observable.
- Routine lifetime correctness must use recorded fence/progress, not `WaitIdle()`.
- Tests must prove registration with `ctest -N` before execution.

## 5. Layer and ownership boundaries

Allowed dependencies:

```text
render-runtime / forward / postprocess
  -> rhi / frame_graph / shader_system / gpu_runtime
  -> rhi_dispatch
  -> rhi
  -> d3d12 backend implementation
```

Forbidden:

- `engine/rendering/pipelines/forward/**` including `engine/rendering/d3d12/**`
- `engine/rendering/postprocess/**` including D3D12 headers
- `engine/rendering/frame_graph/**` including D3D12 headers
- `engine/rendering/gpu_runtime/**` directly allocating D3D12 resources
- application/editor/runtime-app/editor-app directly handling D3D12 resource/draw details
- production code depending on `labs/**`

## 6. Public API contract for RF-11

### 6.1 Existing RHI APIs that D3D12 must implement

Implement these existing virtual methods on `D3D12Device` for RF-11 supported cases. Do not add a
parallel D3D12-specific public API.

```cpp
RHIDevice::BeginCommandList()
RHIDevice::CreateBuffer()
RHIDevice::DestroyBuffer()
RHIDevice::AllocateBackingBlock()
RHIDevice::ReleaseBackingBlock()
RHIDevice::CreatePlacedBuffer()
RHIDevice::CreatePlacedTexture()
RHIDevice::GetBufferInfo()
RHIDevice::WriteBuffer()
RHIDevice::CopyBuffer()
RHIDevice::CopyBufferToTexture()
RHIDevice::ReadBuffer()
RHIDevice::CopyTextureToBuffer()
RHIDevice::CreateShaderModule()
RHIDevice::DestroyShaderModule()
RHIDevice::CreatePipelineLayout()
RHIDevice::DestroyPipelineLayout()
RHIDevice::CreateGraphicsPipeline()
RHIDevice::DestroyGraphicsPipeline()
RHIDevice::CreateTexture()
RHIDevice::DestroyTexture()
RHIDevice::GetTextureInfo()
RHIDevice::CreateSampler()
RHIDevice::DestroySampler()
RHIDevice::CreateBindGroupLayout()
RHIDevice::DestroyBindGroupLayout()
RHIDevice::AllocateBindGroup()
RHIDevice::FreeBindGroup()
RHIDevice::UpdateBindGroup()
RHIDevice::SubmitAndPresent()
```

Implement these `RHICommandList` methods for D3D12:

```cpp
RHICommandList::Begin()
RHICommandList::End()
RHICommandList::BeginRendering()
RHICommandList::EndRendering()
RHICommandList::TransitionResources()
RHICommandList::SetPipeline()
RHICommandList::SetViewport()
RHICommandList::SetScissor()
RHICommandList::SetVertexBuffer()
RHICommandList::SetIndexBuffer()
RHICommandList::SetBindGroup()
RHICommandList::Draw()
RHICommandList::DrawIndexed()
RHICommandList::PushConstants()
```

### 6.2 Final public resource barrier and AS contract

FrameGraph buffer/AS barriers cannot be implemented through `TransitionTexture`. RF-11 must replace
the texture-only public barrier surface with a final batched resource barrier contract that covers
texture, buffer, and acceleration structure resources. Do not keep `TransitionTexture` as a long-term
public compatibility wrapper; migrate existing call sites in the same batch. A backend-private helper
is acceptable only if it is not part of public RHI.

Add to `engine/rendering/rhi/rhi_resource_desc.h`:

```cpp
enum class ResourceState : std::uint16_t {
    // existing values...
    AccelerationStructureBuild,
    AccelerationStructureRead,
    AccelerationStructureScratch,
};
```

Add to `engine/rendering/rhi/rhi_handles.h`:

```cpp
DUCT_RHI_HANDLE(AccelerationStructureHandle)
```

Add final AS resource shape to `engine/rendering/rhi/rhi_resource_desc.h` or a new self-contained public
`engine/rendering/rhi/rhi_ray_tracing.h` included by `rhi_device.h`:

```cpp
enum class AccelerationStructureKind : std::uint8_t {
    BottomLevel,
    TopLevel,
};

enum class AccelerationStructureBuildFlags : std::uint32_t {
    None = 0,
    AllowUpdate = 1 << 0,
    AllowCompaction = 1 << 1,
    PreferFastTrace = 1 << 2,
    PreferFastBuild = 1 << 3,
    MinimizeMemory = 1 << 4,
};

struct AccelerationStructureDesc {
    AccelerationStructureKind kind = AccelerationStructureKind::BottomLevel;
    std::uint64_t sizeBytes = 0;
    AccelerationStructureBuildFlags buildFlags = AccelerationStructureBuildFlags::None;
    GpuMemoryDomain memoryDomain = GpuMemoryDomain::AccelerationStructure;
    const char* debugName = nullptr;
};

struct AccelerationStructureInfo {
    AccelerationStructureKind kind = AccelerationStructureKind::BottomLevel;
    std::uint64_t sizeBytes = 0;
    AccelerationStructureBuildFlags buildFlags = AccelerationStructureBuildFlags::None;
    GpuMemoryDomain memoryDomain = GpuMemoryDomain::AccelerationStructure;
};
```

Add final barrier shape to `engine/rendering/rhi/rhi_rendering.h` or a new self-contained
`engine/rendering/rhi/rhi_barrier.h` included by `rhi_command_list.h`:

```cpp
struct TextureSubresourceRange {
    std::uint32_t baseMipLevel = 0;
    std::uint32_t mipLevelCount = 0;    // 0 = all remaining mips
    std::uint32_t baseArrayLayer = 0;
    std::uint32_t arrayLayerCount = 0;  // 0 = all remaining layers
};

enum class ResourceBarrierKind : std::uint8_t {
    Texture,
    Buffer,
    AccelerationStructure,
};

struct ResourceBarrierDesc {
    ResourceBarrierKind kind = ResourceBarrierKind::Texture;
    RenderingAttachmentTarget texture{};
    TextureSubresourceRange textureRange{};
    BufferHandle buffer{};
    AccelerationStructureHandle accelerationStructure{};
    ResourceState before = ResourceState::Undefined;
    ResourceState after = ResourceState::Undefined;
    const char* debugName = nullptr;
};
```

Replace texture-only transition usage in `RHICommandList` with:

```cpp
virtual auto TransitionResources(std::span<const ResourceBarrierDesc> barriers) -> Result<void> = 0;
```

Add virtual methods to `RHIDevice`:

```cpp
[[nodiscard]] virtual auto CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> = 0;
virtual void DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept = 0;
[[nodiscard]] virtual auto GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
    -> Result<AccelerationStructureInfo> = 0;
```

Rules:

- Vulkan may return explicit unsupported for AS creation/execution in RF-11 unless Vulkan RT parity is
  intentionally included. It must still compile and expose the same public API.
- Mock/test devices must implement the new virtuals.
- D3D12 must implement setup-time unsupported diagnostics when DXR is unavailable.
- If `supportsAccelerationStructures == false`, attempts to create/use AS must fail visibly, not map
  to ordinary buffer or `ResourceState::Common`.
- Do not serialize these runtime handles; they are live RHI handles only.
- `TransitionResources` validates every barrier before recording any backend barrier. If one barrier
  is invalid, the call fails without partially recording a batch.
- Texture, buffer, and AS state validation is resource-kind aware. Texture-only states on buffers,
  buffer-only states on textures, or AS states on non-AS resources return `Result` errors.
- `RenderingInfo::transitionPolicy` may remain as the pass-level policy knob, but its implementation
  must call the final barrier contract, not a texture-only public API.

Migration cleanup required in this phase:

- Remove `RHICommandList::TransitionTexture` from the public interface after all callers are migrated,
  or move equivalent logic to backend-private helpers only.
- Delete compatibility shims that only forward `TransitionTexture` to `TransitionResources`.
- Update tests/mocks instead of keeping both public APIs.

### 6.3 D3D12 feature profile after RF-11

`D3D12Device::GetFeatureProfile()` must report executed capability, not proof-only optimism.

Minimum Forward parity values:

- `backend = Backend::D3D12`
- `maxPushConstantBytes >= 64`
- `maxBindGroups >= 3`
- `supportsCombinedImageSampler = true` when D3D12 split SRV + sampler tables are implemented
- `supportsSeparateTextureSampler = false` unless public RHI gains separate texture/sampler binding types
- `supportsMemoryBudget = true` only if D3D12MA budget sampling/diagnostics are wired
- `supportsAccelerationStructures` comes from actual DXR/device capability and implementation readiness
- `limits.bufferCopyOffsetAlignment`, `limits.bufferCopyRowPitchAlignment`, placed-resource alignment,
  and backing-block alignment must be filled from real D3D12 requirements

Forward setup must fail if these values do not satisfy the current Forward contracts.

### 6.4 Shader bytecode contract

Rules:

- Add `ShaderBytecodeFormat::Undefined` to `engine/rendering/rhi/rhi_shader.h`, change
  `ShaderModuleDesc::format` default to `Undefined`, and make `Validate(const ShaderModuleDesc&)`
  reject `Undefined`.
- `ShaderModuleDesc::format` must be set explicitly on every shader creation path.
- D3D12 accepts only `ShaderBytecodeFormat::Dxil`.
- Vulkan accepts only `ShaderBytecodeFormat::Spirv`.
- `ShaderLibrary` lookup remains by `Backend`, `ShaderId`, variant, stage, entry point, and bytecode
  format.
- `shaders/shader_packages.ductshader` must include D3D12 DXIL entries for:
  - `scene_renderer.forward` / `standard_pbr` / vertex
  - `scene_renderer.forward` / `standard_pbr` / fragment
  - `scene_renderer.skybox` / `default` / vertex
  - `scene_renderer.skybox` / `default` / fragment
  - `postprocess.tonemap` / `default` / vertex
  - `postprocess.tonemap` / `default` / fragment
- Tonemap must stop carrying `*Spirv` fields. Replace with backend-neutral data such as:

```cpp
struct ShaderBytecodeView {
    rhi::ShaderBytecodeFormat format = rhi::ShaderBytecodeFormat::Undefined;
    rhi::ShaderStage stage = rhi::ShaderStage::Vertex;
    std::span<const std::byte> bytecode{};
    const char* entryPoint = "main";
    const char* debugName = nullptr;
};

struct TonemapPassCreateDesc {
    ShaderBytecodeView vertexShader{};
    ShaderBytecodeView fragmentShader{};
    // existing fields remain backend-neutral
};
```

Equivalent local naming is acceptable only if it is backend-neutral and carries bytecode format.

### 6.5 Descriptor/root signature contract

Public binding model remains:

- `BindingType::UniformBuffer`
- `BindingType::CombinedImageSampler`
- `BindGroupLayoutEntry::count == 1`
- `PipelineLayoutDesc::bindGroupLayouts`
- `PipelineLayoutDesc::pushConstantRanges`

D3D12 mapping:

- Uniform buffer -> CBV descriptor table
- Texture portion of combined image sampler -> SRV descriptor table
- Sampler portion of combined image sampler -> SAMPLER descriptor table
- Push constants -> root constants when range fits root budget
- Oversized push constants -> setup-time error

`SetBindGroup(groupIndex, pipelineLayout, bindGroup)` must:

- validate pipeline layout handle and generation
- validate group index is in range
- validate bind group layout matches the pipeline layout slot
- bind all D3D12 descriptor tables described by the `D3D12RootSignaturePlan`
- not assume Vulkan descriptor set numbering beyond public group index semantics

Descriptor lifetime:

- persistent bind groups own descriptor allocation records
- `FreeBindGroup` retires descriptors against GPU progress/fence when they may still be referenced
- descriptor storage `ReleaseCompleted(completedFence)` is called at safe frame boundaries
- stale descriptor generations fail
- descriptor heap exhaustion returns `DescriptorPoolExhausted` or `InvalidData` with heap type,
  capacity, high-water mark, and requested binding context

## 7. Code quality and implementation rules

### 7.1 C++ style

- Namespace remains `duct::rhi::d3d12` for backend-private D3D12 code.
- Public RHI remains `duct::rhi`.
- File names are `snake_case.h/.cpp`.
- Types/functions use `PascalCase`; private state uses `camelCase_`.
- New public headers are self-contained.
- New D3D12 private files may include Windows/D3D12 headers only inside `engine/rendering/d3d12/**`.
- Use `Microsoft::WRL::ComPtr` or existing RAII wrappers for COM objects.
- Use `std::span`, `std::as_bytes`, explicit integer widths, and existing `Result<T>`.
- Do not add thin wrappers around standard library or existing project APIs.

### 7.2 Error handling

Every failed D3D12 call must preserve operation context:

```text
D3D12Device::<Operation>: <native call> failed: HRESULT=..., reason=...
```

Device removed/lost classification:

- `DXGI_ERROR_DEVICE_REMOVED`, `DXGI_ERROR_DEVICE_RESET`, equivalent DRED/device-removed cases ->
  record device lost and poison unsafe frame lifetime.
- Ordinary validation/state errors -> `InvalidData` or specific existing project error.
- If GPU work was submitted and fence signal/progress tracking fails, mark device lost; allocator or
  command allocator reuse safety can no longer be proven.

No `bool`/`nullptr` error signaling for fallible operations.

### 7.3 Resource lifetime

- Destroy of live GPU resources must be delayed until the recorded GPU progress is retired.
- Do not free/reuse command allocator, descriptor, buffer, texture, sampler, pipeline, AS, or backing
  block while a submitted command list may reference it.
- `WaitIdle()` is allowed for shutdown, resize teardown, or targeted diagnostic paths only.
- `AbortFrame()` must recover a frame after `BeginFrame()` if no submit happens.

### 7.4 Native object ownership

Backend-private records should be explicit and generation-checked. Recommended records:

```text
D3D12BufferRecord
  BufferDesc
  ID3D12Resource
  D3D12MA allocation object or D3D12GpuAllocator token
  current ResourceState
  bytes
  generation
  debugName

D3D12TextureRecord
  TextureDesc / TextureInfo
  ID3D12Resource
  RTV/DSV/SRV descriptor records as needed
  current ResourceState per subresource or whole-resource v0 state
  generation
  debugName

D3D12SamplerRecord
  SamplerDesc
  descriptor allocation
  generation

D3D12BindGroupLayoutRecord
  BindGroupLayoutDesc copy
  generation

D3D12BindGroupRecord
  layout handle + generation
  logical writes
  view descriptor allocations
  sampler descriptor allocations
  generation

D3D12PipelineLayoutRecord
  PipelineLayoutDesc copy
  D3D12RootSignature
  D3D12RootSignaturePlan
  generation

D3D12GraphicsPipelineRecord
  GraphicsPipelineDesc metadata
  ID3D12PipelineState
  pipeline layout handle + generation
  generation
```

Use equivalent names only if ownership, generation, and destroy/retire behavior are equally explicit.

### 7.5 Obsolete code and compatibility cleanup

RF-11 does not preserve old rendering compatibility surfaces. When a proof-only or unsupported-era
artifact becomes obsolete, delete it or graduate it into the production owner in the same phase.

Required cleanup:

- Rename/delete the old CPU `duct_test_d3d12_forward_pipeline` target name. Do not leave an alias.
- Replace `tests/integration/rendering/test_d3d12_resource_unsupported.cpp` with scoped negative
  tests plus parity tests. Do not keep a broad "D3D12 resource unsupported" gate after resource/draw
  parity lands.
- Remove `TonemapPassCreateDesc::*Spirv` fields; do not keep compatibility fields beside
  backend-neutral shader bytecode.
- Remove public `RHICommandList::TransitionTexture`; migrate callers to `TransitionResources`.
- Graduate or delete `D3D12GraphicsPipelineProof`. A proof-only class must not coexist with the
  production public `CreateGraphicsPipeline` implementation unless it is renamed/re-scoped as a test
  fixture outside production code.
- Delete D3D12 backend helper files that only exist to prove isolated construction once their logic
  is owned by production records. If a helper remains, its name and comments must describe a
  production invariant, not "proof", "temporary", or "until RF-11".
- Keep clear-present tests only as backend smoke tests. They must not appear in RF-11 parity
  acceptance, and they must not drive product renderer behavior.

Forbidden cleanup shortcuts:

- Do not leave forwarding aliases "for old tests".
- Do not keep old fields marked deprecated in public headers unless an existing persisted format or
  product API truly requires migration. This batch has no such persisted rendering API requirement.
- Do not create compatibility branches in Forward/render-runtime to support old D3D12 proof behavior.

## 8. Detailed implementation phases

Each phase below is a required checkpoint. Do not continue to the next phase if the phase tests or
completion criteria fail.

### Phase 0 — Repo audit and target normalization

Files:

- `tests/unit/rendering/CMakeLists.txt`
- `tests/unit/rendering/test_d3d12_forward_shader_contract.cpp`
- `docs/plans/rendering-industrial-foundation-plan.md`
- this spec

Tasks:

1. Rename current CPU target:
   - from `duct_test_d3d12_forward_pipeline`
   - to `duct_test_d3d12_forward_shader_contract`
2. Rename source file if useful:
   - from `test_d3d12_forward_pipeline.cpp`
   - to `test_d3d12_forward_shader_contract.cpp`
3. Preserve labels:
   - `unit;shader;d3d12;forward`
4. Reserve `duct_test_d3d12_forward_pipeline` for RF-11 GPU integration.
5. Update all plan/spec references.
6. Run registration proof:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_d3d12_forward_shader_contract
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_d3d12_forward_shader_contract::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_d3d12_forward_shader_contract::"
```

Completion criteria:

- No CTest gate uses `^duct_test_d3d12$`.
- No CPU shader-package test keeps the `duct_test_d3d12_forward_pipeline` target name.

Stop if:

- `debug-gpu` still has no way to discover future D3D12 GPU tests by `gpu` + `d3d12` labels.

### Phase 1 — Public RHI/FrameGraph contract closure

This phase is backend-neutral contract work, not D3D12 implementation work. It is allowed and
preferred to land it as an independent RF-11a/pre-RF-11 change if review or rollback risk grows:
public barrier batching, AS states/handles/descriptors, FrameGraph state mapping, and mock/Vulkan
compile compatibility must be independently verifiable before D3D12 resource/draw phases depend on
them. A later D3D12 failure must not force reverting the public `TransitionResources` /
acceleration-structure contract if Phase 1 passed its own gates.

Files:

- `engine/rendering/rhi/rhi_handles.h`
- `engine/rendering/rhi/rhi_resource_desc.h`
- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/frame_graph/frame_graph_compile_plan.h/.cpp`
- `engine/rendering/frame_graph/frame_graph.h/.cpp`
- `engine/rendering/vulkan/**`
- `engine/rendering/d3d12/**`
- tests under `tests/unit/rendering/**`

Tasks:

1. Add AS states and AS handle/public descriptors from §6.2.
2. Add final `TransitionResources(std::span<const ResourceBarrierDesc>)` to `RHICommandList`.
3. Add AS create/destroy/info virtuals to `RHIDevice`.
4. Update all concrete devices/mocks to compile:
   - Vulkan may return explicit unsupported for AS creation/barrier in RF-11.
   - D3D12 initially may return explicit unsupported until later phases wire support.
   - test mocks must expose deterministic behavior for unit tests.
5. Update `ToFrameResourceState` / `ToRhiResourceState` so AS FrameGraph states no longer collapse to
   `ResourceState::Common`.
6. Update FrameGraph execution:
   - texture resource -> `TransitionResources` with `ResourceBarrierKind::Texture`
   - buffer resource -> `TransitionResources` with `ResourceBarrierKind::Buffer`
   - acceleration structure resource -> `TransitionResources` with
     `ResourceBarrierKind::AccelerationStructure` or explicit setup-time unsupported diagnostic if
     not backed/supported
   - scratch -> buffer or AS scratch state path; no silent skip
7. Keep queue sync unsupported until async queue contract exists; error must stay explicit.

Required tests:

- `duct_test_rhi_resource_desc::` for new validation.
- `duct_test_rhi_indexed_draw::` or new `duct_test_rhi_barriers::` for transition argument validation.
- `duct_test_frame_graph::` for buffer and AS barriers mapping to non-`Common` states.
- D3D12 unit test for `ToD3D12BufferState` / AS state mapping.

Completion criteria:

- Public RHI compiles on Windows with Vulkan and D3D12 enabled.
- No FrameGraph AS state maps to `ResourceState::Common`.
- FrameGraph execution returns explicit error for unsupported AS backend path.
- Public `RHICommandList::TransitionTexture` has been removed or made backend-private; public
  callers use `TransitionResources`.
- Phase 1 can be merged, tested, and rolled back independently from D3D12 resource/draw
  implementation phases.

Stop if:

- Adding AS virtuals causes upper modules to include D3D12 headers.
- AS state is represented by magic buffer usage or debug-name convention.
- Keeping `TransitionTexture` public is proposed as compatibility instead of migrating call sites.

### Phase 2 — D3D12 backend records and feature profile

Files:

- `engine/rendering/d3d12/d3d12_device.h/.cpp`
- new allowed backend-private files:
  - `engine/rendering/d3d12/d3d12_resource.h/.cpp`
  - `engine/rendering/d3d12/d3d12_command_list.h/.cpp`
  - or equivalent scoped D3D12-private files
- `engine/rendering/d3d12/CMakeLists.txt`
- `tests/unit/rendering/test_d3d12_device_lost_debug.cpp`
- new D3D12 unit tests as needed

Tasks:

1. Introduce explicit backend-private registries for buffers, textures, samplers, bind group layouts,
   bind groups, pipeline layouts, graphics pipelines, and AS records.
2. Each registry record stores generation and destroyed/retired state.
3. Add safe lookup helpers that return `Result<Record&>` with context-specific errors.
4. Update feature profile only when corresponding implementation exists:
   - keep clear-present values until resource/draw path is wired
   - after phases 3-8, set RF-11 values from §6.3
5. Capture D3D12 adapter/device capabilities:
   - resource binding tier
   - root signature version
   - DXR capability
   - memory budget support through D3D12MA or fallback diagnostic
   - copy row pitch alignment
   - placed resource alignment

Required tests:

- feature profile starts clear-present before implementation
- feature profile advertises RF-11 values only after implementation
- unsupported required feature produces setup-time error
- stale/invalid handle lookup returns `Result` error

Completion criteria:

- No public resource method returns broad unsupported because “registry missing”.
- Feature profile values match implemented behavior.

Stop if:

- A profile bit is set before a test proves the path works.

### Phase 3 — D3D12MA resource allocation and public resource API

Files:

- `engine/rendering/d3d12/d3d12_gpu_allocator.h/.cpp`
- `engine/rendering/d3d12/d3d12_device.cpp`
- `engine/rendering/d3d12/d3d12_resource_state.cpp`
- `engine/rendering/rhi/rhi_resource_desc.h`
- `tests/unit/rendering/test_d3d12_gpu_allocator.cpp`
- new `tests/unit/rendering/test_d3d12_resource_draw.cpp`

Tasks:

1. Extend `D3D12GpuAllocator` if needed, but keep D3D12MA private.
2. Implement `CreateBuffer`:
   - validate `BufferDesc`
   - map `BufferUsage` to D3D12 resource flags/states
   - map `MemoryUsage` to D3D12MA allocation strategy
   - create `ID3D12Resource`
   - record allocation ledger
   - set debug name when enabled
3. Implement `DestroyBuffer`:
   - stale handles ignored or logged consistently with existing backend style
   - live GPU-use resources are deferred until retired
4. Implement `GetBufferInfo`.
5. Implement `CreateTexture`:
   - support RF-11 formats used by Forward/golden:
     - `R8G8B8A8_UNorm` / equivalent current enum name
     - `B8G8R8A8_UNorm` if swapchain/readback path needs it
     - `R16G16B16A16_SFloat`
     - `R16G16_SFloat`
     - preferred depth format if Forward depth path requires it
   - support `Texture2D` and `TextureCube`
   - reject `Texture1D`, `Texture3D`, compressed/tiled unsupported paths explicitly
6. Implement `DestroyTexture` and `GetTextureInfo`.
7. Implement `CreateSampler` / `DestroySampler`.
8. Implement `AllocateBackingBlock`, `ReleaseBackingBlock`, `CreatePlacedBuffer`,
   `CreatePlacedTexture` on the same D3D12MA ownership boundary.
9. Implement leak report entries for committed and backing resources if current RHI leak report
   supports it.

Required tests:

- create/destroy buffer
- invalid buffer desc fails
- CPU-visible upload/readback memory usage is mapped correctly
- create/destroy texture 2D
- create/destroy texture cube
- invalid texture dimension/format/usage fails
- D3D12MA allocator receives committed/backing/placed resource requests
- placed resource validation rejects incompatible backing block
- no raw heap/suballocator path accepted as production

Completion criteria:

- D3D12 public resource APIs no longer return broad unsupported for RF-11 supported resources.
- Allocation path is D3D12MA-backed.

Stop if:

- Implementation uses raw `ID3D12Heap` ownership or a hand-written heap manager for production path.

### Phase 4 — Upload, copy, readback

Files:

- `engine/rendering/d3d12/d3d12_device.cpp`
- `engine/rendering/d3d12/d3d12_command_list.h/.cpp`
- `engine/rendering/rhi/rhi_resource_desc.h`
- `tests/unit/rendering/test_d3d12_resource_draw.cpp`
- `tests/integration/rendering/**`

Tasks:

1. Implement `WriteBuffer`:
   - only CPU-visible buffers
   - validate offset/range
   - respect non-coherent flush rules if applicable
2. Implement `CopyBuffer`:
   - validate usages and ranges
   - record copy command
   - use synchronous submit+wait only for v0 helper path, not frame lifecycle path
3. Implement `CopyBufferToTexture`:
   - validate `BufferTextureCopyRegion`
   - compute D3D12 footprints
   - enforce D3D12 row pitch alignment
   - support tightly packed RF-11 path
   - return explicit error for unsupported padded/depth/compressed paths unless implemented
4. Implement `CopyTextureToBuffer`.
5. Implement `ReadBuffer`.
6. Preserve resource states across copy/readback.
7. Do not use `WaitIdle()` as routine copy lifetime. If a helper path waits, it must wait on the
   copy/queue fence it submitted.

Required tests:

- buffer write/read round trip
- buffer-to-buffer copy
- upload texture then read back
- texture-to-buffer readback for supported color formats
- row pitch mismatch returns explicit error
- missing transfer usage returns explicit error
- device-lost during copy reports device lost

Completion criteria:

- D3D12 can perform deterministic readback for RF-11 golden tests.

Stop if:

- Readback only works by reading swapchain or screenshot outside RHI.

### Phase 5 — DXIL shader packages and tonemap bytecode neutrality

Files:

- `shaders/shader_packages.ductshader`
- `shaders/**`
- `engine/rendering/shader_system/**`
- `engine/rendering/postprocess/tonemap_pass.h/.cpp`
- `engine/rendering/pipelines/forward/traditional_geometry_backend.cpp`
- `tests/unit/rendering/test_shader_system.cpp`
- `tests/unit/rendering/test_d3d12_forward_shader_contract.cpp`
- `tests/unit/rendering/test_postprocess.cpp`

Tasks:

1. Add checked-in DXIL artifacts and manifest entries for scene forward, skybox, and tonemap.
2. Ensure package lookup by `Backend::D3D12` returns DXIL artifacts.
3. Make tonemap pass creation consume backend-neutral shader bytecode with explicit format.
4. Add `ShaderBytecodeFormat::Undefined`; change `ShaderModuleDesc` default to `Undefined`.
5. Remove `vertexShaderSpirv` / `fragmentShaderSpirv` field names from public postprocess contract.
6. Update all tests and production callers to set `ShaderModuleDesc::format` explicitly.
7. Add negative tests:
   - D3D12 rejects SPIR-V package
   - Vulkan rejects DXIL package
   - `ShaderModuleDesc` with `Undefined` format is rejected
   - tonemap creation fails on missing bytecode format or wrong backend bytecode

Required tests:

- `duct_test_shader::`
- `duct_test_d3d12_forward_shader_contract::`
- `duct_test_postprocess::`
- D3D12 shader/reflection unit tests

Completion criteria:

- No D3D12 shader creation relies on `ShaderModuleDesc` default SPIR-V.
- Tonemap is backend-neutral.

Stop if:

- D3D12 path uses SPIR-V field names, fallback packages, or fake bytecode.

### Phase 6 — Descriptor, root signature, pipeline layout, PSO

Files:

- `engine/rendering/d3d12/d3d12_descriptor_storage.h/.cpp`
- `engine/rendering/d3d12/d3d12_root_signature.h/.cpp`
- `engine/rendering/d3d12/d3d12_pipeline.h/.cpp`
- `engine/rendering/d3d12/d3d12_device.cpp`
- `engine/rendering/rhi/rhi_bind_group.h`
- `engine/rendering/rhi/rhi_pipeline.h`
- `tests/unit/rendering/test_d3d12_descriptor_pipeline.cpp`
- new resource/draw tests

Tasks:

1. Implement public `CreateBindGroupLayout`.
2. Implement public `AllocateBindGroup`.
3. Implement public `UpdateBindGroup`:
   - validate bind group handle
   - validate binding exists in layout
   - validate binding type
   - validate buffer/texture/sampler handles
   - write CBV/SRV/SAMPLER descriptors
4. Implement `FreeBindGroup` with fence retirement.
5. Implement public `CreatePipelineLayout`:
   - build `D3D12RootSignature`
   - store `D3D12RootSignaturePlan`
   - validate reflected shader resource stages where available
6. Implement public `CreateGraphicsPipeline`:
   - validate shader handles are DXIL
   - validate pipeline layout/root signature compatibility
   - map vertex input, blend, depth, topology, render target format
   - create real `ID3D12PipelineState`
7. Implement destroy methods for shader/pipeline layout/graphics pipeline with safe retirement.
8. Graduate `D3D12GraphicsPipelineProof` into production pipeline ownership or delete it. Do not
   keep proof-only production code after public `CreateGraphicsPipeline` is wired.

Required tests:

- bind group layout validation
- update bind group writes CBV/SRV/SAMPLER descriptors
- stale bind group rejected
- root signature plan maps group/binding correctly
- combined image sampler splits into SRV + sampler
- push constants root budget validation
- graphics PSO creation from DXIL fixture
- mismatched shader reflection/layout fails

Completion criteria:

- Public D3D12 bind/pipeline APIs are wired into `D3D12Device`.
- No production class/file still presents the graphics pipeline path as proof-only.

Stop if:

- `SetBindGroup` needs hardcoded Forward-specific root parameter indices.
- A proof-only helper is kept solely to avoid refactoring production D3D12 pipeline records.

### Phase 7 — D3D12 command list and submit/present

Files:

- `engine/rendering/d3d12/d3d12_command_list.h/.cpp`
- `engine/rendering/d3d12/d3d12_device.cpp`
- `engine/rendering/d3d12/d3d12_frame_fence.h/.cpp`
- `engine/rendering/d3d12/d3d12_device_lost.h/.cpp`
- `tests/unit/rendering/test_d3d12_frame_fence.cpp`
- new `tests/unit/rendering/test_d3d12_resource_draw.cpp`
- GPU integration tests

Tasks:

1. Implement `D3D12CommandList final : public RHICommandList`.
2. State machine:

```text
Initial
  -> Recording via Begin()
  -> InRendering via BeginRendering()
  -> Recording via EndRendering()
  -> Executable via End()
  -> Submitted via RHIDevice::SubmitAndPresent()
```

3. Reject illegal order:
   - draw before begin
   - draw outside rendering pass
   - end rendering without begin rendering
   - begin twice
   - submit non-executable command list
4. Implement `BeginRendering`:
   - support one color attachment and optional depth attachment
   - map load/store ops
   - set RTV/DSV
   - clear when requested
   - honor `RenderingTransitionPolicy::External`
5. Implement `EndRendering`.
6. Implement `TransitionResources`:
   - use `D3D12_RESOURCE_BARRIER`
   - use UAV barrier where required for AS build/update
   - validate old/new states and resource kind
7. Implement `SetPipeline`.
8. Implement viewport/scissor.
9. Implement vertex/index buffer binding.
10. Implement `SetBindGroup`.
11. Implement `PushConstants` as root constants.
12. Implement `Draw` and `DrawIndexed`.
13. Implement `SubmitAndPresent` for recorded command list:
    - close command list
    - execute on graphics queue
    - signal frame fence/progress
    - present
    - advance/recover frame slot correctly
    - mark device lost if submitted work cannot be tracked

Required tests:

- command list state machine unit tests
- invalid draw ordering fails
- indexed draw smoke with WARP or GPU integration
- submit invalid command list fails
- device removed path preserves submitted-frame safety

Completion criteria:

- D3D12 can record and submit a non-clear draw command through public RHI.

Stop if:

- Command allocator reset depends on whole-device idle in normal frame loop.

### Phase 8 — FrameGraph D3D12 barrier execution

Files:

- `engine/rendering/frame_graph/frame_graph.cpp`
- `engine/rendering/frame_graph/frame_graph_compile_plan.cpp`
- `engine/rendering/d3d12/d3d12_resource_state.cpp`
- `tests/unit/rendering/test_frame_graph.cpp`
- new `tests/integration/rendering/test_d3d12_frame_graph_barriers.cpp`

Tasks:

1. Ensure FrameGraph barrier execution dispatches by `FrameGraphResourceKind`.
2. Texture barriers use `TransitionResources`.
3. Buffer barriers use `TransitionResources`.
4. AS barriers use `TransitionResources`.
5. Scratch barriers use AS scratch state or explicit unsupported diagnostic.
6. Existing unsupported queue sync behavior stays explicit until async queue work.
7. Add debug dump entries for D3D12 barrier failures.

Required tests:

- unit compile plan emits texture/barrier/AS plans
- execution fails explicitly for unbacked resources
- D3D12 GPU/integration target proves texture and buffer barriers execute
- AS unsupported path fails during setup/execution with diagnostic, not `Common`

Completion criteria:

- `duct_test_d3d12_frame_graph_barriers` is registered and passes.

Stop if:

- Any AS/scratch path maps to `Common` or silently skips.

### Phase 8.5 — Forward transparency backfill, Vulkan-first

This phase is backend-neutral Forward work, not D3D12 implementation work. It is allowed and
preferred to land as an independent RF-11b change after Phase 1 and before Phase 9. The purpose is to
turn the RF-05 transparent placeholder into a real, already-green Forward feature on Vulkan first, so
Phase 9 only proves D3D12 parity against an existing contract instead of debugging transparency and
first D3D12 draw at the same time.

Files:

- `engine/rendering/pipelines/forward/**`
- `engine/rendering/render_core/**`
- `engine/rendering/frame_graph/**`
- `engine/rendering/rhi/**`
- `tests/unit/rendering/test_forward_pipeline.cpp`
- new/updated `tests/integration/rendering/test_forward_transparency.cpp`

Tasks:

1. Implement backend-neutral transparent pass construction in `ForwardRenderPipeline`.
2. Separate opaque, alpha-test, and transparent queues.
3. Keep alpha-test depth write enabled; transparent reads depth and disables depth write by default.
4. Define transparent sort key with depth policy and deterministic stable tie-breaker.
5. Express blend/depth state through backend-neutral RHI pipeline state.
6. Add `duct_test_forward_transparency` with Vulkan/default backend coverage first:
   - overlapping transparent objects
   - deterministic sorting
   - blend/depth state validation
   - image/readback/golden artifact, not manual inspection
7. Keep WBOIT/depth peeling as future technique seams only; sorted alpha blend is the RF-11 baseline.

Completion criteria:

- `duct_test_forward_transparency` is registered under `debug-gpu` and passes with a Vulkan/default
  backend path before D3D12 Forward parity is attempted.
- No upper-layer backend branch is introduced for transparency.
- Phase 9 can consume the same transparent pass contract for D3D12 without changing queue/sort/blend
  semantics.

Stop if:

- The transparent pass requires D3D12-specific work before it can pass on Vulkan/default backend.
- The test can only be judged by manual screenshot inspection.
- Transparent sorting/blend policy is hidden in shader constants instead of pipeline/RHI state.

### Phase 9 — Forward pipeline D3D12 integration

Files:

- `engine/rendering/pipelines/forward/forward_render_pipeline.cpp`
- `engine/rendering/pipelines/forward/traditional_geometry_backend.h/.cpp`
- `engine/rendering/postprocess/tonemap_pass.h/.cpp`
- `engine/rendering/render_runtime/**`
- `tests/unit/rendering/test_forward_pipeline.cpp`
- new `tests/integration/rendering/test_d3d12_forward_pipeline.cpp`

Tasks:

1. Keep `TraditionalGeometryBackend` internal; do not expose it through render-runtime.
2. Remove non-Vulkan backend gate only after phases 3-8 pass.
3. Ensure Forward setup validates D3D12 feature profile:
   - push constants >= 64 bytes
   - bind groups >= required layout count
   - combined image sampler logical support
   - required formats
   - required shader packages
4. Ensure scene forward, skybox, and tonemap select D3D12 DXIL packages by backend.
5. Ensure Forward RHI calls stay backend-neutral.
6. Ensure missing environment/material/texture policy remains explicit and unchanged.
7. Ensure D3D12 path reuses importer -> `.ductmesh` -> render residency -> `RenderItemBatch` path.
8. Consume the Phase 8.5 transparent pass contract and prove D3D12 executes the same queue/sort/blend
   semantics. If Phase 8.5 is not already green, stop before D3D12 Forward integration.

Required tests:

- Forward setup fails if D3D12 feature profile is incomplete.
- Forward setup fails if DXIL package is missing.
- Forward D3D12 GPU target renders deterministic scene.
- `duct_test_forward_transparency` also passes the D3D12 path, proving sorted alpha blend,
  depth/blend state, and deterministic overlap ordering through the product forward path.
- No upper module includes D3D12 private headers.

Completion criteria:

- `duct_test_d3d12_forward_pipeline` is a GPU target with labels:
  - `integration`
  - `gpu`
  - `d3d12`
  - `window`
  - `forward`

Stop if:

- Forward pipeline uses a D3D12-specific branch to bypass RHI contracts.
- Phase 9 is being used to debug the first transparent implementation instead of consuming the
  already-green Phase 8.5 Vulkan/default implementation.

### Phase 10 — Real model, golden, and diagnostics

Files:

- `tests/integration/rendering/**`
- `tests/data/d3d12/**`
- existing real model sample fetch/cook path
- D3D12 diagnostic files under `engine/rendering/d3d12/**`

Tasks:

1. Create `duct_test_d3d12_resource_draw`.
2. Create `duct_test_d3d12_forward_pipeline`.
3. Create `duct_test_d3d12_real_model_e2e`.
4. Create `duct_test_d3d12_frame_graph_barriers`.
5. Create `duct_test_d3d12_ray_tracing_unsupported_or_smoke`.
6. Create or move `duct_test_forward_transparency` into RF-11 scope as the Forward transparent pass
   backfill gate.
7. Delete or replace `test_d3d12_resource_unsupported.cpp` as a broad gate. Keep only scoped
   negative tests for optional unsupported features.
8. Add golden artifacts or deterministic readback artifacts.
9. Add per-backend threshold config:
   - output dimensions
   - max absolute channel difference
   - mean absolute difference
   - allowed percentage of pixels above threshold
   - artifact output path for failures
10. Add DRED/device-removed artifact seam:
   - backend
   - adapter/device id
   - frame serial
   - command list state
   - last submitted/completed progress
   - DRED availability
   - FrameGraph debug dump path if relevant

Required labels:

- GPU targets: `gpu`
- D3D12 targets: `d3d12`
- windowed targets: `window`
- real model target: `real-content`
- golden target: `golden` if image/readback comparison is used

Completion criteria:

- Smoke-only rendering is not accepted.
- Tests produce actionable artifact paths on failure.
- RF-11 owns the transparent pass backfill; RF-19 must not need archived RF-05 text to prove transparent rendering.

Stop if:

- The only validation is manual screenshot inspection.

### Phase 11 — Documentation and architecture sync

Files:

- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03g-gpu-memory.md`
- `docs/architecture/01-core/03h-frame-resources-sync.md`
- `docs/architecture/01-core/03j-render-runtime.md`
- `docs/architecture/01-core/03k-render-pipeline-forward.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `docs/plans/rendering-industrial-foundation-plan.md`
- this spec
- stale plan files, after active references are removed and without keeping active references to
  archive paths

Tasks:

1. Update architecture docs for any public API additions.
2. Update front matter if CMake targets or dependencies change.
3. Update CODEBASE_REALITY after implementation is real.
4. Do not hand-edit generated archmap outputs.
5. Run archmap gates if architecture front matter or architecture-visible targets change.
6. Sync stale plan cleanup with docs governance:
   - the legacy technique-seams plan is superseded/absorbed by the RF macro plan.
   - the pre-RF11 hardening plan is implemented/pre-RF11 hardening history.
   - Once no active plan/spec requires them as live references, move both stale plans into the
     rendering-infrastructure archive and update active docs so they do not reference archive paths
     as required execution inputs.

Required verification:

```powershell
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

If `archmap` is unavailable as a console script, use `python -m archmap.cli ...`.

## 9. Test target contract

### 9.1 Required CPU/non-GPU targets

```text
duct_test_rhi
duct_test_shader
duct_test_d3d12_forward_shader_contract
```

Notes:

- `duct_test_rhi` is a CMake aggregate target. Verify it with `cmake --build --target duct_test_rhi`.
- GTest discovered tests use `^target::`.
- Do not use `ctest -R "^duct_test_rhi$"` or `ctest -R "^duct_test_d3d12$"`.

### 9.2 Required GPU/real-content targets

```text
duct_test_d3d12_resource_draw
duct_test_forward_transparency
duct_test_d3d12_forward_pipeline
duct_test_d3d12_real_model_e2e
duct_test_d3d12_frame_graph_barriers
duct_test_d3d12_ray_tracing_unsupported_or_smoke
```

All must be registered through CMake and visible to `debug-gpu`.

### 9.3 CTest registration rules

- `duct_add_gtest` target:
  - registration proof: `ctest -N -R "^target::"`
  - execution: `ctest ... --no-tests=error -R "^target::"`
- `duct_add_runtime_test` target:
  - registration proof: `ctest -N -R "^target$"`
  - execution: `ctest ... --no-tests=error -R "^target$"`
- CMake aggregate target:
  - build proof: `cmake --build --target target`
  - no CTest regex unless an actual CTest with that name exists

## 10. Verification commands

CPU/non-GPU:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_shader::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_d3d12_forward_shader_contract::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -L d3d12
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_d3d12_forward_shader_contract::"
```

GPU/real-content:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_forward_transparency::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_resource_draw::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_forward_pipeline::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_real_model_e2e::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_frame_graph_barriers::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_ray_tracing_unsupported_or_smoke::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_transparency::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_resource_draw::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_forward_pipeline::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_real_model_e2e::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_frame_graph_barriers::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_ray_tracing_unsupported_or_smoke::"
```

Architecture/format:

```powershell
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

RF-11 is complete only when all are true:

- `Backend::D3D12` selected through `duct_rhi_dispatch` renders the current Forward scene contract.
- No upper renderer module contains D3D12-private includes or backend-specific draw branches.
- D3D12 public resource/copy/readback/draw APIs no longer return broad unsupported for RF-11
  supported path.
- D3D12 production resource allocation uses D3D12MA-backed backend-private allocator.
- Public backing/placed resource APIs are implemented or fail only for scoped unsupported cases with
  tests.
- D3D12 feature profile reports real resource/draw capabilities.
- Scene forward, skybox, and tonemap use DXIL packages under D3D12.
- Tonemap API is backend-neutral.
- D3D12 descriptor/root signature/bind group path uses reflected layout and generation-safe handles.
- D3D12 command list state machine rejects illegal calls.
- `SubmitAndPresent` records progress/fence before exposing resource reuse.
- FrameGraph D3D12 execution handles texture and buffer barriers.
- AS declarations have public RHI/backend contract and do not map to `Common`.
- Public barriers use the final batched `TransitionResources` contract; no public texture-only
  compatibility barrier remains.
- DXR unsupported path is setup-time diagnostic, not absent API.
- Device removed/DRED diagnostics are structured and visible.
- Obsolete RF-10 proof/unsupported artifacts are deleted or graduated:
  - old CPU `duct_test_d3d12_forward_pipeline` name is gone
  - `TonemapPassCreateDesc::*Spirv` fields are gone
  - broad `test_d3d12_resource_unsupported.cpp` gate is gone
  - `D3D12GraphicsPipelineProof` is gone or renamed/re-scoped as production code/test fixture
- All required targets in §9 are registered and pass.
- `git diff --check` passes.

## 12. Stop conditions

Stop and report immediately if any condition appears:

- D3D12 parity requires changing Forward/render-runtime/application public behavior to D3D12-specific
  assumptions.
- The implementation needs raw `ID3D12Heap` production ownership or a hand-written heap manager.
- The implementation needs Vulkan fallback or clear-only fallback.
- Shader package tooling cannot produce real DXIL artifacts.
- Tonemap cannot be made backend-neutral without changing public postprocess contract; update this
  spec and architecture docs first.
- AS public contract cannot be closed without a larger RT foundation; split a prerequisite spec
  instead of mapping AS to `Common`.
- Final public barrier contract cannot replace texture-only barriers in one batch; split a
  prerequisite barrier-contract cleanup spec instead of keeping compatibility wrappers.
- GPU tests cannot be registered under `debug-gpu` because of CMake/preset structure; fix test
  registration first.
- Any phase depends on manual screenshot inspection as the only evidence.
- A proposed implementation keeps old target names, `*Spirv` public fields, broad unsupported tests,
  or proof-only production helpers for compatibility.

## 13. Required PR slicing

RF-11 must be executed as 14 independently merged/gated slices. Do not turn RF-11 into a mega-PR.
Phase 0 and Phase 1 must land as separate PRs before any D3D12 resource/draw implementation. The
transparent backfill slice must land Vulkan/default-green before D3D12 Forward integration starts.

1. `test(rendering): rename d3d12 forward shader contract target`
2. `feat(rhi): add final resource barrier and acceleration-structure contract`
3. `feat(rendering): backfill forward transparency on vulkan`
4. `feat(d3d12): add resource registries and feature profile gates`
5. `feat(d3d12): implement d3d12ma buffer texture and placed resources`
6. `feat(d3d12): implement copy upload and readback`
7. `feat(rendering): make tonemap bytecode backend neutral`
8. `feat(shader): add d3d12 dxil shader packages`
9. `feat(d3d12): wire descriptors root signatures and graphics pipelines`
10. `feat(d3d12): implement command list draw and submit`
11. `feat(frame_graph): execute d3d12 buffer and as barriers`
12. `feat(rendering): enable forward pipeline on d3d12`
13. `test(rendering): add d3d12 forward gates and remove proof artifacts`
14. `docs(rendering): update architecture for rf11 d3d12 parity`

Each slice must have its own targeted build/CTest evidence before the next slice starts. Do not squash
unrelated phases while still debugging, and do not merge slice 12 until slice 3's
`duct_test_forward_transparency` is already passing on the Vulkan/default path.
