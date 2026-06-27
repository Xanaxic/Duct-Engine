# Batch RF-10 — GPU Memory, Descriptor, Upload, Residency Spec

> Status: active executable spec
> Depends on: RF-09
> Scope: allocator, descriptor model, staging ring, retirement, residency ownership
> Language: Chinese

## 1. 目标

建立长期 GPU resource foundation：backend-neutral memory allocation policy、backend-private mature allocator integration, descriptor pools/tables, staging ring, asynchronous upload readiness, fence/timeline retirement, resource residency records, memory pressure diagnostics, and ownership migration out of `scene_renderer` caches.

最终 RF 完成态必须使用成熟 backend allocator：Vulkan 使用 Vulkan Memory Allocator (VMA)，D3D12 使用 D3D12 Memory Allocator (D3D12MA) 或经维护者明确批准的同级成熟 allocator。raw `vkAllocateMemory` / `vkFreeMemory` 路径和手写 D3D12 heap/suballocation manager 只能作为当前事实或迁移期内部实现，不能作为 production allocator 完成态。

## 2. 非目标

- 不实现 full streaming world or asset hot reload UI。
- 不实现 GPU-driven rendering；RF-15 consumes this foundation.
- 不实现 D3D12 full draw parity; RF-11 finishes backend command/resource/draw parity using this layer.
- 不让 Resource layer decide GPU eviction policy alone.

## 3. 当前 repo 事实

- `engine/rendering/gpu_bridge/**` owns v0 GPU resource bridge.
- `engine/rendering/gpu_upload/**` owns CPU resource upload glue.
- Vulkan backend has `VulkanGpuAllocator` but still raw Vulkan allocation internally; this is migration-state only, not the RF-complete allocator design.
- D3D12 backend has bounded descriptor storage proof and frame fence pieces, but no production D3D12MA-backed GPU memory allocator yet.
- `scene_renderer` currently owns `GpuMeshCache`, `GpuTextureCache`, `GpuMaterialCache`, `GpuEnvironmentCache`.

## 4. Real entry path

```text
ResourceRegistry / RenderAssets
  -> GPU upload request
  -> staging ring / upload queue
  -> GPU residency manager
  -> descriptor/resource lifetime tracked by frame fences
  -> pipeline consumes residency handles through declared contracts
```

Hard invariants:

- GPU destruction waits for fence/timeline retirement or explicit shutdown `WaitIdle`.
- Backend allocator ownership is hidden behind backend-private wrappers; public RHI/resource contracts stay backend-neutral and never expose VMA or D3D12MA handles.
- Mature allocator dependencies are required production dependencies for final RF completion; self-rolled allocators are not acceptable substitutes.
- Descriptor lifetime is tied to frame/resource lifetime.
- Residency records are typed runtime records, not persistent asset identity.
- Resource layer can request/observe residency; it cannot silently evict/replace render assets.

## 5. File targets

- `engine/rendering/rhi/**`
- `engine/rendering/vulkan/**`
- `engine/rendering/d3d12/**`
- `engine/rendering/gpu_bridge/**`
- `engine/rendering/gpu_upload/**`
- `engine/rendering/render_assets/**`
- `engine/rendering/scene_renderer/gpu_mesh_cache.*`
- `engine/rendering/scene_renderer/gpu_texture_cache.*`
- `engine/rendering/scene_renderer/gpu_material_cache.*`
- `engine/rendering/scene_renderer/gpu_environment_cache.*`
- tests under `tests/unit/rendering/**`
- GPU integration tests under `tests/integration/rendering/**`
- architecture docs: `03b`, `03d`, `03g`, `03h`

## 6. Contracts to define

- `GpuAllocationDesc`
- `GpuAllocationHandle`
- `GpuMemoryBudgetSnapshot`
- `GpuResidencyRecord`
- `GpuResidencyState`
- `GpuUploadRequest`
- `GpuUploadTicket`
- `GpuRetirementFence`
- `DescriptorAllocation`
- `DescriptorLifetime`
- `BindlessSlot` if introduced, explicitly non-persistent
- `GpuResourceDiagnostics`
- `AccelerationStructureMemoryDomain`
- `AccelerationStructureScratchAllocation`
- `BlasResidencyRecord`
- `TlasResidencyRecord`
- `AccelerationStructureCompactionMetadata`
- `AccelerationStructureReadbackMetadata`
- `TextureCompressionProfile`
- `TextureStreamingResidencyPolicy`
- `VirtualTextureResidencyHandle`

## 7. Implementation order

1. Define common allocation/residency/upload/retirement contracts.
2. Migrate Vulkan allocator boundary to a VMA-backed backend-private wrapper. Any non-VMA alternative requires an explicit blocker record and maintainer approval before implementation.
3. Define D3D12 heap/resource allocation policy on D3D12MA, or an explicitly approved same-class allocator if D3D12MA has a concrete license/build/platform blocker.
4. Add descriptor model separation:
   - global/static
   - per-frame/transient
   - bindless/runtime table if introduced
5. Implement staging ring and upload ticket lifecycle.
6. Add fence/timeline retirement for buffers, textures, descriptors, staging chunks.
7. Add acceleration-structure memory/residency and scratch allocation/retirement seams for RF-11/DXR and Vulkan RT, including BLAS/TLAS residency records plus compaction/readback metadata.
8. Define texture compression, streaming and virtual-texture residency seams without implementing full streaming world.
9. Move mesh/material/texture/environment residency ownership out of scene renderer caches and update CMake ownership so GPU cache source files are no longer compiled as `duct_scene_renderer` policy.
10. Update scene/pipeline code to consume residency handles, not own lifetime policy.
11. Add memory pressure and upload failure diagnostics.

## 8. Error handling

Fail visibly for:

- allocation budget exceeded
- unsupported memory domain
- upload row pitch/format mismatch
- descriptor heap/table exhaustion
- retirement hazard
- residency record used before ready
- GPU resource evicted while still required by active frame
- acceleration-structure scratch/resource retirement before GPU completion
- streamed/virtual texture tile requested without residency readiness

No silent substitution of default textures/buffers/descriptors.

## 9. Tests

Cover:

- allocation/free and live stats.
- descriptor allocation/free/generation.
- retirement waits until fence.
- staging ring wraparound and in-flight protection.
- upload failure does not publish ready residency.
- scene renderer no longer owns final residency containers.
- GPU cache source files have migrated out of the `duct_scene_renderer` target into the residency/upload owner targets.
- acceleration-structure memory/scratch/residency uses explicit RHI seams or setup-time unsupported diagnostics, including BLAS/TLAS residency and compaction/readback metadata.
- texture compression, streaming and virtual texture readiness are explicit residency/cook seams.
- Vulkan GPU allocator unit tests continue.
- D3D12 descriptor/fence tests continue.
- Vulkan production allocation tests prove the production path is VMA-backed; raw Vulkan allocation remains only in isolated migration tests or inside third-party allocator implementation.
- D3D12 production allocation tests prove the production path is D3D12MA-backed or uses the explicitly approved same-class allocator.

Required targets:

```text
duct_test_gpu_upload
duct_test_descriptor
duct_test_gpu_memory
duct_test_rhi
duct_test_texture_upload
duct_test_gpu_real_model_e2e
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_upload
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_descriptor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_memory
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_descriptor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_gpu_memory$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_descriptor$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_memory$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_texture_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_d3d12_clear$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_texture_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_d3d12_clear$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- GPU allocation, descriptor, upload, residency, and retirement contracts are explicit.
- Scene renderer caches no longer define final GPU lifetime/residency policy.
- Vulkan and D3D12 backend needs are represented without leaking private objects upward.
- Vulkan production GPU allocations go through VMA via a backend-private wrapper; no RF-complete production path owns raw `vkAllocateMemory` / `vkFreeMemory` allocation policy.
- D3D12 production GPU allocations go through D3D12MA or an explicitly approved same-class allocator; no RF-complete production path owns a hand-written heap/suballocation allocator.
- VMA/D3D12MA handles and headers do not appear in public RHI, render core, FrameGraph, render asset, scene renderer, application, editor, or runtime-facing contracts.
- Upload failures and memory pressure produce diagnostics.
- Later GPU-driven/meshlet/streaming work has a stable residency foundation.
- `duct_scene_renderer` no longer compiles final GPU cache policy sources; mesh/material/texture/environment residency source ownership has moved to the GPU residency/upload owner targets.
- Acceleration-structure memory/scratch/residency, BLAS/TLAS residency, compaction/readback metadata, texture compression, streaming and virtual texture seams are represented explicitly.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If `scene_renderer` still owns GPU residency cache/descriptor lifetime/fence retirement at the end, do not proceed to RF-14/RF-15.
- If descriptor exhaustion silently binds default descriptors, stop and fix error policy.
- If allocator policy is Vulkan-only in shared interfaces, stop and add backend-neutral model.
- If VMA cannot be integrated for Vulkan, stop and record the concrete dependency/license/build/platform blocker; do not fall back to a self-rolled Vulkan allocator.
- If D3D12MA cannot be integrated for D3D12, stop and record the concrete dependency/license/build/platform blocker; do not fall back to a self-rolled D3D12 heap/suballocation allocator.
- If a public/shared contract must mention VMA, D3D12MA, `VkDeviceMemory`, `ID3D12Heap`, or backend allocation handles, stop and redesign the backend-private boundary.
