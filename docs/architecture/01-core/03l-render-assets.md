---
id: render-assets
layer: 5
title: Render Assets
status: v0
group: renderer
cmake_targets: [duct_render_assets]
depends_on: [core, resource]
depends_on_planned: [rendering-rhi, gpu-resource-bridge, gpu-memory]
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
persistent `duct_resource` formats and runtime GPU residency. It is the home for material, geometry,
texture, and environment render contracts that must not be hidden inside scene renderer GPU caches
or pipeline-private shader path logic.

RF-06 covered the material slice and RF-07 adds the geometry slice:

- StandardPBR texture slot color-space policy.
- StandardPBR explicit texture fallback resources for nullable texture slots.
- StandardPBR fallback material construction remains a caller-owned policy/test fixture helper; it
  is not a product policy for missing or null `MeshRenderer::materialRef`.
- Forward pipeline material capability validation for the current opaque, single-sided path.
- Mesh/geometry backend compatibility validation for the current Forward traditional StaticPBR path.
- Explicit rejection diagnostics for skinned, morph/deformer, and meshlet execution on backends that
  do not implement those paths yet.

## 依赖

- `duct_core` for `Result<T>` and error codes.
- `duct_resource` for persistent material and texture resource types.

It does not depend on RHI, FrameGraph, scene renderer, application, editor, or backend-private
objects. GPU residency, descriptor lifetime, upload tickets, and memory retirement remain RF-10
responsibilities and must not be added here as runtime state.

## 模块划分

| Area | Files | Contract |
|------|-------|----------|
| Material policy | `engine/rendering/render_assets/material/standard_pbr_material.*` | StandardPBR schema policy, explicit nullable-texture fallback resources, current Forward capability validation. |
| Geometry policy | `engine/rendering/render_assets/geometry/geometry_asset.*` | Mesh schema validation and selected-backend compatibility checks for current geometry paths. |

RF-07 geometry data stays CPU/cook-facing. Future RF-10 residency-facing descriptors may build on
the validated geometry contract, but runtime GPU handles, bindless slots, descriptor allocations,
and backend allocator handles remain outside the persistent render asset contract.

## 接口

- `ExpectedStandardPBRTextureColorSpace()` maps material texture slots to declared color-space roles.
- `MakeStandardPBRFallbackTexture()` creates explicit policy fallback textures for caller-owned
  render paths.
- `MakeStandardPBRFallbackMaterial()` creates an explicit StandardPBR policy fixture material for
  tests/caller-owned policy entries. It must not be used as a silent replacement for missing or null
  scene material references.
- `ValidateForwardStandardPBRMaterial()` checks the current Forward pipeline capability profile.
- `ValidateGeometryBackendCompatibility()` checks `.ductmesh` geometry schema against the selected
  backend support profile.
- `ForwardTraditionalGeometrySupport()` describes the current Forward indexed StaticPBR path:
  static PBR streams are supported; skinning, morph/deformer execution, and meshlets are explicit
  unsupported diagnostics.

## 设计决策

| Decision | Rationale |
|----------|-----------|
| Resource owns persistence, render-assets owns render policy | `.ductmaterial` schema validation belongs in `duct_resource`; pipeline capability and nullable-texture fallback policy belong in renderer-facing contracts. Missing material is a hard scene/render diagnostic, not a fallback policy. |
| GPU caches consume explicit policy entries only | `GpuTextureCache` and `GpuMaterialCache` no longer define fallback semantics. They only upload/reuse entries requested by a caller-owned policy key. |
| Geometry compatibility is not upload policy | `.ductmesh` stream/index/submesh/LOD validation belongs to `duct_resource`; selected backend support/rejection belongs here; `GpuMeshCache` only caches uploaded buffers. |
| No backend handles in render assets | Render assets are stable CPU/cook contracts. RHI handles, descriptor slots, and residency records are runtime state owned by RF-10 systems. |
