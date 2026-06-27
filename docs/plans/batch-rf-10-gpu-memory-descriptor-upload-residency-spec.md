# Batch RF-10 — GPU Memory, Descriptor, Upload, Residency Spec

> Status: active executable spec
> Depends on: RF-09
> Scope: allocator, descriptor model, staging ring, retirement, residency ownership
> Language: Chinese

## 1. 目标

建立长期 GPU resource foundation：backend-neutral memory allocation policy、Vulkan allocator boundary、D3D12 heap/resource policy、descriptor pools/tables, staging ring, asynchronous upload readiness, fence/timeline retirement, resource residency records, memory pressure diagnostics, and ownership migration out of `scene_renderer` caches.

## 2. 非目标

- 不实现 full streaming world or asset hot reload UI。
- 不实现 GPU-driven rendering；RF-15 consumes this foundation.
- 不实现 D3D12 full draw parity; RF-11 finishes backend command/resource/draw parity using this layer.
- 不让 Resource layer decide GPU eviction policy alone.

## 3. 当前 repo 事实

- `engine/rendering/gpu_bridge/**` owns v0 GPU resource bridge.
- `engine/rendering/gpu_upload/**` owns CPU resource upload glue.
- Vulkan backend has `VulkanGpuAllocator` but still raw Vulkan allocation internally.
- D3D12 backend has bounded descriptor storage proof and frame fence pieces.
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

## 7. Implementation order

1. Define common allocation/residency/upload/retirement contracts.
2. Migrate Vulkan allocator boundary to production-grade allocator policy, preferably VMA or equivalent backend-private wrapper.
3. Define D3D12 heap/resource allocation policy compatible with RF-11.
4. Add descriptor model separation:
   - global/static
   - per-frame/transient
   - bindless/runtime table if introduced
5. Implement staging ring and upload ticket lifecycle.
6. Add fence/timeline retirement for buffers, textures, descriptors, staging chunks.
7. Move mesh/material/texture/environment residency ownership out of scene renderer caches.
8. Update scene/pipeline code to consume residency handles, not own lifetime policy.
9. Add memory pressure and upload failure diagnostics.

## 8. Error handling

Fail visibly for:

- allocation budget exceeded
- unsupported memory domain
- upload row pitch/format mismatch
- descriptor heap/table exhaustion
- retirement hazard
- residency record used before ready
- GPU resource evicted while still required by active frame

No silent substitution of default textures/buffers/descriptors.

## 9. Tests

Cover:

- allocation/free and live stats.
- descriptor allocation/free/generation.
- retirement waits until fence.
- staging ring wraparound and in-flight protection.
- upload failure does not publish ready residency.
- scene renderer no longer owns final residency containers.
- Vulkan GPU allocator unit tests continue.
- D3D12 descriptor/fence tests continue.

Suggested targets:

```text
duct_test_gpu_resource
duct_test_gpu_bridge_types
duct_test_gpu_bridge_upload_validation
duct_test_vulkan_gpu_allocator
duct_test_d3d12_frame_fence
duct_test_d3d12_descriptor_pipeline
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_bridge_types
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_bridge_upload_validation
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_vulkan_gpu_allocator
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_d3d12_frame_fence
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_d3d12_descriptor_pipeline
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "duct_test_(gpu|vulkan_gpu_allocator|d3d12_frame_fence|d3d12_descriptor_pipeline)"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "duct_test_(gpu_mesh_upload|scene_renderer|gpu_real_model_e2e)"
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
- Upload failures and memory pressure produce diagnostics.
- Later GPU-driven/meshlet/streaming work has a stable residency foundation.

## 12. Stop conditions

- If `scene_renderer` still owns GPU residency cache/descriptor lifetime/fence retirement at the end, do not proceed to RF-14/RF-15.
- If descriptor exhaustion silently binds default descriptors, stop and fix error policy.
- If allocator policy is Vulkan-only in shared interfaces, stop and add backend-neutral model.

