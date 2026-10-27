---
id: render-assets
layer: 5
title: Render Assets
status: v0
group: renderer
cmake_targets: [duct_render_assets, duct_render_residency]
depends_on: [core, resource, job-system, rendering-rhi, gpu-runtime, gpu-upload, render-core]
depends_on_planned: [gpu-memory]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L5: Render Assets

## 职责

`duct_render_assets` owns renderer-facing asset schemas and policy validation that sit between
persistent `duct_resource` formats and runtime GPU residency. `duct_render_residency` is the RF-10
typed render residency owner above GPU runtime/upload and render assets. It owns mesh, texture,
material, and environment runtime residency records while `duct_render_assets` remains the
CPU/cook-facing policy layer. It is the home for material, geometry, texture, residency, and environment render
contracts that must not be hidden inside scene renderer GPU caches or pipeline-private shader path
logic.

RF-06 covered the material slice and RF-07 adds the geometry slice:

- StandardPBR texture slot color-space policy.
- StandardPBR explicit texture fallback resources for nullable texture slots.
- StandardPBR fallback material construction remains a caller-owned policy/test fixture helper; it
  is not a product policy for a missing `MeshRenderer` material slot.
- Mesh/geometry backend compatibility validation for the current Forward traditional StaticPBR path.
- Explicit rejection diagnostics for skinned, morph/deformer, and meshlet execution on backends that
  do not implement those paths yet.

## 依赖

- `duct_core` for `Result<T>` and error codes.
- `duct_resource` for persistent material and texture resource types.
- `duct_jobs` for caller-owned CPU environment convolution scheduling.
- `duct_rhi`, `duct_gpu_runtime`, and `duct_gpu_upload` for RF-10 typed residency ownership.

`duct_render_assets` itself stays CPU/cook-facing. `duct_render_residency` may depend on RHI,
GPU runtime, GPU upload, Resource, Render Core data contracts, and Render Assets, but must not depend on FrameGraph, scene
renderer, application, editor, ECS, Scene, or backend-private objects. GPU residency, descriptor
lifetime, upload tickets, and memory retirement remain RF-10 responsibilities and must not leak
into persistent render asset schemas.

## 模块划分

| Area | Files | Contract |
|------|-------|----------|
| Material policy | `engine/rendering/render_assets/material/standard_pbr_material.*` | StandardPBR schema policy, explicit nullable-texture fallback resources, current Forward capability validation. |
| Geometry policy | `engine/rendering/render_assets/geometry/geometry_asset.*` | Mesh schema validation and selected-backend compatibility checks for current geometry paths. |
| Typed residency owner | `engine/rendering/render_residency/render_residency_*` | Runtime mesh buffer, texture/sampler, material key/policy, environment cubemap/irradiance/prefilter/BRDF LUT, future BLAS/TLAS, compression, streaming mip, virtual/tiled texture, sparse binding, compaction, and defrag-facing residency record shapes; tracks resident bytes, failed uploads, device-lost invalidation, and shutdown destroy order. |

RF-07 geometry data stays CPU/cook-facing. RF-10 residency records build on the validated geometry
contract, but runtime GPU handles, bindless slots, descriptor allocations, and backend allocator
handles remain outside the persistent render asset contract.

## 接口

- `ExpectedStandardPBRTextureColorSpace()` maps material texture slots to declared color-space roles.
- `MakeStandardPBRFallbackTexture()` creates explicit policy fallback textures for caller-owned
  render paths.
- `MakeStandardPBRFallbackMaterial()` creates an explicit StandardPBR policy fixture material for
  tests/caller-owned policy entries. It must not be used as a silent replacement for missing or null
  scene material references.
- `ValidateGeometryBackendCompatibility()` checks `.ductmesh` geometry schema against the selected
  backend support profile.
- `ForwardTraditionalGeometrySupport()` describes the current Forward indexed StaticPBR path:
  static PBR streams are supported; skinning, morph/deformer execution, and meshlets are explicit
  unsupported diagnostics.
- `render_residency::Manager` owns typed mesh, texture, material, and environment residency records.
  Texture residency identity is resource handle + colorSpace. TexturePolicy stores only colorSpace;
  TextureRecord has no slot label. Callers derive colorSpace from the material slot before upload.
  The same ORM texture requested as metallic-roughness and occlusion uses Data and shares one record
  and upload. SRGB and Data requests remain distinct; RGBA8 GPU format follows the selected policy.
- Residency metrics use `render::ResidencyMetrics` from `render_core/residency_metrics.h` directly in
  Manager, Forward diagnostics, and Runtime statistics. Recalculation replaces only `current`;
  `cumulative` survives recalculation. `appliedFrameIndex` is the pressure clock. The unused
  candidate-only pressure API and its eviction-request counter have been removed; actual eviction,
  pin/reference protection, upload completion, and device-loss invalidation remain Manager policies.
- Environment loader and residency admission both call `resource::ValidateEnvironmentCubeBlob`
  for per-format cube size/mip/block-layout validation. The two admission boundaries remain necessary because
  callers may construct an EnvironmentResource directly.
- Mesh residency consumes RF-07 geometry compatibility validation and preserves submesh metadata,
  bounds, RHI buffer handles, and resident byte metrics.
- Texture residency consumes persistent texture schema plus render-assets color-space policy and
  records texture/sampler handles, descriptor/bindless ownership shape, mip/layer readiness, resident
  bytes, and failed upload accounting.
-   Material residency keys include material identity plus selected texture residency handles/policy.
  Residency validates GPU representation layout (valid texture/sampler handles and
  color space vs `ExpectedStandardPBRTextureColorSpace`) and rejects representations it
  cannot back. Forward support policy (supported model, double-sided, pass/alpha capability) lives
  on the Forward material owner and is not applied here. StandardPBR nullable texture fallback
  remains caller/render-assets policy applied at GPU prepare; null, missing, corrupt, or unsupported
  materials remain hard errors on the extract or Forward prepare path that owns that check.
- Environment residency owns cubemap, irradiance, prefilter, BRDF LUT, params buffer, sampler, and
  bind group records. Inert environment records can only be requested by an explicit
  forward/runtime `AllowNoEnvironment` policy.
- RF-10.10 future residency seams are typed data contracts only: BLAS/TLAS residency records carry
  acceleration-structure memory domain, scratch allocation record, compaction/readback metadata,
  GPU virtual address field, and resident bytes; texture residency records carry compression
  profile/block layout metadata, streaming mip range, virtual/tiled residency handles, and sparse
  binding shape. They do not execute ray tracing, choose streaming policy, perform live sparse
  binding, or relocate backing blocks.
- `render_residency::Manager::Metrics()` exposes typed residency counters and resident bytes,
  including `evictionsPerformed` / `evictedBytes`.
- `render_residency::Manager::CapturePressureSignal()` consumes a normalized GPU budget snapshot and
  exposes pressure level, diagnostics, eviction-request status, and owner-visible residency
  candidates; the signal itself neither selects eviction victims nor destroys records (that is the
  `ApplyMemoryPressure` pass).
- `render_residency::Manager::ApplyMemoryPressure(snapshot, frameIndex)` is the owner-thread,
  frame-boundary bounded eviction pass: budget-signal-driven LRU over its records with hard pins
  (fallback/explicit textures, inert environment, shared BRDF LUTs, textures still referenced by
  live materials), minimum eviction age, Warning/Critical batch caps, and Material→Texture
  cascade; destruction uses the existing completed-token retirement path. The forward product
  pipeline invokes it from its per-frame entry on the render owner thread every frame, including
  Normal, to advance the last-use clock. Production budget wiring is still unwired, so the product
  path stays at Normal and performs no eviction yet, and eviction counts are not yet part of frame
  sampling; production budget wiring and transient budget truth are R15.4b.
- `render_residency::Manager::ReleaseUnloadedResources(resources)` runs on the owner thread at the
  frame boundary, before `ApplyMemoryPressure`. It compares `Registry::GetUnloadedCount()` and
  skips the scan when nothing was unloaded. Otherwise it drops material records whose CPU handle
  is invalid or that reference an unloaded texture, then invalid mesh records, then those texture
  records. Environments, explicit/fallback records, and the inert environment stay. Each dropped
  record increments `unloadedResourceReleases` and is destroyed through the existing delayed
  retirement path.
- `render_residency::ToString()` maps typed residency states to stable diagnostic names.

## 设计决策

| Decision | Rationale |
|----------|-----------|
| Resource owns persistence, render-assets owns render policy | `.ductmat` schema validation belongs in `duct_resource`; pipeline capability and nullable-texture fallback policy belong in renderer-facing contracts. Missing material is a hard scene/render diagnostic, not a fallback policy. |
| Typed residency consumes explicit policy entries only | Texture/material residency does not define fallback semantics. It only uploads/reuses entries requested by a caller-owned policy key. |
| Geometry compatibility is not upload policy | `.ductmesh` stream/index/submesh/LOD validation belongs to `duct_resource`; selected backend support/rejection belongs here; render residency only uploads validated geometry and records the resulting typed buffer residency. |
| No backend handles in render assets | Render assets are stable CPU/cook contracts. RHI handles, descriptor slots, and residency records are runtime state owned by RF-10 systems. |
| Residency is a separate runtime target | Runtime residency can depend on GPU runtime/upload/resource/render-assets without pulling those dependencies into persistent render asset schemas. |
| Pressure signals are not policy | Render residency may report resident candidates and bytes under pressure; eviction of its own records is a bounded record-holder policy (`ApplyMemoryPressure`: LRU/pin/min-age/hysteresis/batch cap), while asset streaming, visibility, and load ownership remain upper-layer decisions. |
| Future seams are observable contracts | Unsupported acceleration structures, DeviceAddressable GPU virtual addresses, sparse/tiled binding, compression, and defrag relocation must be visible through setup diagnostics; render residency records name the future shape without adding fallback resources or pipeline-private policy. |

## CPU environment convolution and cube filtering

`environment/cube_radiance.h` defines linear HDR face order +X,-X,+Y,-Y,+Z,-Z and top-down
face coordinates. `PrepareCubePrefilter` validates the HDR input and allocates a generic
`CubeMipChain`, without probe/source identities or a persistent resource dependency.
`PrefilterCubeFace` fills one prepared face through 1x1; the caller schedules the six faces
on shared jobs and waits for all of them before publishing a complete RGBA16F GGX stage;
mip zero preserves captured radiance and roughness maps linearly across the complete mip range.
Direction sampling crosses cube seams. Each sample-count stage is recomputed from the original
unfiltered cube: the N-dependent Hammersley sequence is not treated as a refinement prefix.
Cancellation returns an error without a publishable partial stage. The function neither owns a
thread pool nor accesses resources/RHI; callers schedule faces within their shared jobs budget.

`ConvolveEnvironment` consumes owned linear `EquirectangularRadiance` and a caller-owned shared
JobSystem. Pixel-centred bilinear panorama sampling wraps longitude and clamps latitude; environment
mips use 2x2 box reduction. Irradiance uses cosine-weighted Hammersley integration with the pi
factor, not SH. GGX uses the same face filter with panorama radiance sampling and the existing
environment tangent basis; probe filtering keeps seamless cube sampling and its original basis.
The result is a complete FP16 `EnvironmentResourceDesc`, returned only after every job joins;
cancellation or any job failure returns no publishable environment. HDR file decoding and BC6H
encoding remain tooling responsibilities, not engine dependencies.

## Probe relocation from GPU statistics

`environment/irradiance_probe_relocation.*` defines `IrradianceProbeStatistics` and the CPU
movement rule for GPU-reduced distance statistics, including the farthest front hit. The bake owner
supplies geometric containment independently: a solid-interior point proposes escape toward the
nearest back hit. Air near a front hit proposes travel along the farthest free ray only when it
points away from that near surface. Travel stops before half the measured first-hit distance.
Accept the candidate only when its FP16-stored offset satisfies `length(offset / spacing) < 0.45`;
rejection retains the previous position and does not itself invalidate the probe.

`irradiance_probe_geometry.*` classifies the frozen OPAQUE triangles. Exact-position welding joins
shading seams, not real gaps. Components with balanced directed edges form closed oriented chains;
touching closed shells may share an edge. Positive winding means solid; inward cavity shells
subtract, and an inward room shell alone does not fill the room. Open sheets and MASK/BLEND
surfaces do not establish solid containment. Material double-sided shading is irrelevant. The bake
owner classifies the actual FP16-relocated capture position and supplies that validity to the GPU
metadata writer; a back-hit percentage alone cannot invalidate air.

`irradiance_volume_layout.*` packs complete volume sets into three row-partitioned atlases, retaining
each volume's v3 tile layout. The same deterministic ordering (actual cell volume, then stable
SceneEntityId) is used by author extraction, bake capture and runtime residency.

GI light/distance/sky integration and capture scanning belong to `LightingBakeGpuProcessor`, not
a second CPU oracle in render-assets. Cube direction conventions and the real HDR environment
importer's CPU GGX filtering remain here; `FilterCubeDirection` is private to `cube_prefilter.cpp`.
The shared octahedral pack/unpack body remains in `engine/core/math/octahedral.inc`.
