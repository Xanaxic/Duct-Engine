# Batch RF-16 — Meshlet, Mesh Shader, and Virtual Geometry Readiness Spec

> **Status**：active executable spec
> **Depends on**：RF-15
> **Architecture authority**：
> [`ADR-0003`](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md) and
> [`Render Stack Architecture Convergence Plan`](render-stack-architecture-convergence-plan.md)
> **Scope**：meshlet cook/schema、Mesh Shader geometry technique、hybrid routing integration、
> pass participation、cluster streaming metadata、virtual geometry readiness、debug/gates。
> **Language**：Chinese

## 1. 目标

把 meshlet、Mesh Shader 和 cluster streaming metadata 接入 RF-15 建立的 hybrid geometry
domain，作为第三条真实 geometry technique和versioned cook payload，而不是未来重写 Renderer。

RF-16 结束后：

- meshlet/cluster数据是确定性、版本化、可验证的 mesh cook artifact；
- `MeshShaderGeometryTechnique`通过与Traditional/GPU-driven indexed相同的Geometry routing和
  pass-participation contract进入官方pipeline；
- 同一帧可同时包含Mesh Shader、GPU-driven indexed、Traditional、skinned/terrain等显式routes；
- selected Mesh Shader route缺capability或payload时，只有`ResolvedRenderStack`已声明的fallback
  可以生效；
- depth、shadow、velocity、object/selection mask等所需variants/coverage被显式声明；
- virtual geometry page/cluster identity与runtime residency state分域；
- current editor overlay indexed draw seam不扩展来“支持”Mesh Shader；
- Traditional path保持独立、可验证且不被meshlet-specific结构污染。

本批次只做virtual geometry readiness，不交付完整Nanite-like virtualized geometry renderer。

## 2. 非目标

- 不实现完整virtual geometry streaming renderer。
- 不强制所有asset或GPU使用Mesh Shader。
- 不把Mesh Shader做成独立whole renderer/pipeline。
- 不把meshlet字段塞进所有traditional hot-path结构。
- 不让fallback变成silent。
- 不用runtime handles作为persistent cluster/page identity。
- 不让SceneRenderer产生Mesh Shader dispatch commands。
- 不让Editor selection outline读取Mesh Shader private buffers或新增parallel replay path。
- 不启动通用plugin runtime或冻结第三方geometry ABI。
- 不声称D3D12/Vulkan feature parity，除非两边真实命令、shader和GPU gate均通过。

## 3. 当前仓库事实

- RF-07/Resource应提供可扩展mesh schema与geometry compatibility validation。
- RF-12应提供deterministic mesh cook/pack identity。
- RF-15应提供GeometryTechnique、hybrid routing、GPU Scene、HZB和pass participation。
- current Traditional backend使用fixed vertex/index buffers。
- current selection overlay公开的是indexed renderer-ready draws，不能代表Mesh Shader contract。
- RHI的Mesh Shader、indirect、descriptor、push constant等真实capabilities必须从当前代码复核。
- `gpu-feature-profile`或历史计划中的文字不构成实现证据。

## 4. Real entry path

```text
mesh source + cook settings
  -> deterministic meshlet builder
  -> MeshAsset optional meshlet/cluster blocks
  -> pack/runtime load
  -> render residency meshlet/cluster records
  -> GeometryRouter
  -> MeshShaderGeometryTechnique
  -> FrameGraph/RHI mesh dispatch
  -> depth/opaque/shadow/velocity/object-mask participation
```

Hard invariants:

- Meshlet data属于asset schema/cook output。
- Mesh Shader属于geometry technique。
- route按item/batch解析。
- Traditional/GPU-driven indexed不依赖meshlet payload。
- selected technique的capabilities、material model、view purpose、pass participation和payload在
  graph build前验证。
- persistent `VirtualGeometryPageId` / `ClusterId`稳定且版本化。
- runtime residency slot、GPU address、descriptor/dispatch handle不持久化。
- fallback由resolved stack预先决定。
- all GPU work进入FrameGraph。
- object mask/shadow/depth等通过geometry domain request，不由feature重放backend private draws。

## 5. File targets

- `engine/rendering/render_assets/geometry/**`
- `engine/resource/resource_types/mesh_resource.*`
- mesh import/cook tool files
- `engine/rendering/geometry/**`
- `engine/rendering/geometry_backends/meshlet/**`
- `engine/rendering/geometry_backends/mesh_shader/**`
- `engine/rendering/geometry_backends/gpu_driven/**` integration only
- `engine/rendering/render_residency/**`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/frame_graph/**`
- `engine/rendering/rhi/**` only for real cross-backend capability
- `shaders/meshlet/**`
- `tests/unit/rendering/meshlet/**`
- `tests/unit/rendering/geometry/**`
- `tests/integration/rendering/**`
- relevant docs

Do not create placeholder libraries without current product consumption。

## 6. Contracts to define

### 6.1 Cook/schema

- `Meshlet`
- `MeshletVertexRange`
- `MeshletPrimitiveRange`
- `MeshletBounds`
- `ClusterCone`
- `ClusterLod`
- `MeshletCookSettings`
- `MeshletCookVersion`
- `MeshletPayloadHeader`
- `MeshletPayloadValidation`
- `ClusterStreamingMetadata`
- `VirtualGeometryPageId`
- `VirtualGeometryClusterId`
- `VirtualGeometrySchemaVersion`

Cook identity must include:

```text
source mesh hash
mesh schema version
meshlet builder/tool version
meshlet limits/settings
platform profile when output differs
cluster/streaming schema version
validation hash
```

Meshlet builder output must be deterministic for identical inputs。

### 6.2 Runtime residency

- `ResidentMeshletPayload`
- `MeshletBufferLayout`
- `ClusterMetadataBufferLayout`
- `VirtualGeometryResidencyState`
- `MeshletResidencyDiagnostics`

Persistent ids are distinct from:

- GPU buffer offsets；
- descriptor indices；
- residency slots；
- frame-local visible-cluster lists；
- dispatch arguments。

### 6.3 Mesh Shader technique

- `MeshShaderGeometryTechnique`
- `MeshShaderTechniqueDescriptor`
- `MeshShaderCapabilityRequirements`
- `MeshShaderDispatchLayout`
- `MeshShaderMaterialCompatibility`
- `MeshShaderDebugView`
- `MeshShaderMetrics`

Descriptor must integrate with RF-15:

```text
GeometryTechniqueId
supported item/material/view purposes
required meshlet payload version
required RHI capabilities
pass participation
produced coverage/semantics
shader package/version
allowed fallback policy
```

### 6.4 Pass participation

Minimum required for a route considered product-capable:

- Depth
- Opaque
- ObjectMask

Shadow and Velocity must be either:

- implemented and tested；or
- declared unsupported such that a stack/material requiring them is rejected。

AlphaTest、Transparent、Skinned、Terrain等不得被文档含糊地标成“支持”而没有对应shader/data path。

### 6.5 Hybrid routing

Examples:

```text
static mesh + valid meshlets + compatible material + capable GPU:
  MeshShader

static mesh + no meshlets + stack declares fallback:
  GpuDrivenIndexed or TraditionalIndexed

skinned mesh:
  named skinned technique; never accidentally routed through static mesh shader

editor/debug immediate mesh:
  explicit editor/debug route
```

Route diagnostics must state why a preferred technique was not selected。

## 7. Virtual geometry readiness boundary

This batch may add:

- stable page/cluster ids；
- cluster bounds/LOD/cone metadata；
- page dependency graph；
- residency state enum；
- debug visualization；
- cook validation；
- future streaming budget fields。

This batch must not add fake implementations for:

- demand paging；
- hierarchical cluster traversal；
- fine-grained GPU feedback；
- page compaction；
- crack-free LOD；
- visibility-buffer shading；
- full virtualized material/geometry system。

Placeholders are allowed only as versioned data fields with a current validation/debug consumer. Empty classes,
unused registries or claims of “Nanite readiness” without executable evidence are rejected。

## 8. Implementation order

1. Revalidate Vulkan/D3D12/RHI Mesh Shader capability facts。
2. Implement deterministic meshlet builder in tool/cook path。
3. Validate vertex/primitive ranges、bounds、cones and limits。
4. Extend MeshAsset with optional versioned meshlet/cluster blocks。
5. Add cook/pack/runtime load and residency records。
6. Define Mesh Shader technique descriptor behind RF-15 geometry contract。
7. Add backend-neutral capability negotiation and resolved route。
8. Implement Vulkan Mesh Shader product path。
9. Implement D3D12 Mesh Shader product path or mark the technique unavailable on D3D12 until real parity
   is delivered；do not route D3D12 through Vulkan assumptions。
10. Add Depth、Opaque and ObjectMask variants。
11. Add Shadow/Velocity variants or exact stack compatibility rejection。
12. Prove mixed MeshShader + GPU-driven indexed + Traditional scene。
13. Migrate selection/object-mask consumption to geometry coverage semantics。
14. Add cluster/meshlet metrics and debug views。
15. Add only validated virtual geometry metadata with current tests/debug consumer。
16. Update cook keys、architecture docs and GPU gates。

## 9. Error handling

Fail visibly for:

- invalid meshlet ranges/bounds/cones；
- selected Mesh Shader technique unsupported by RHI/backend；
- selected route missing compatible meshlet payload；
- payload/tool/schema version mismatch；
- material model or pass purpose incompatible；
- dispatch dimensions/limits invalid；
- residency buffer/cluster references out of range；
- persistent page/cluster identity collision；
- runtime handle serialized into asset/cook record；
- fallback absent from resolved stack；
- route requires Shadow/Velocity/ObjectMask variant that does not exist；
- Vulkan/D3D12 shader interface mismatch；
- virtual geometry metadata references missing page/cluster。

No implicit route switch、no generated dummy meshlets at runtime、no traditional payload contamination。

## 10. Tests

Cover:

- deterministic meshlet builder；
- invalid range/bounds/cone rejection；
- meshlet cook-key invalidation；
- optional meshlet block round trip；
- persistent vs runtime identity separation；
- technique descriptor/capability validation；
- material/view/pass compatibility；
- explicit fallback；
- Depth/Opaque/ObjectMask variants；
- missing Shadow/Velocity compatibility rejection；
- mixed geometry routing；
- selection/object mask includes Mesh Shader entities；
- Vulkan real GPU Mesh Shader path；
- D3D12 real path or explicit unavailable capability；
- cluster metadata validation；
- debug view declarations；
- real-content meshlet E2E。

Required targets:

```text
duct_test_meshlet
duct_test_meshlet_cook
duct_test_mesh_shader
duct_test_geometry_routing
duct_test_object_mask
duct_test_virtual_geometry_metadata
duct_test_mesh_shader_real_model_e2e
duct_test_mixed_geometry_e2e
```

A test that only validates a feature flag or compiles a shader does not prove the product Mesh Shader route。

## 11. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_meshlet
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_meshlet_cook
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_geometry_routing
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_(meshlet|meshlet_cook|mesh_shader|geometry_routing|object_mask|virtual_geometry_metadata)$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 12. Acceptance criteria

- Meshlet data is deterministic/versioned cook output。
- Mesh Shader is a real geometry technique built on the RF-15 contract。
- Traditional、GPU-driven indexed and Mesh Shader coexist。
- routing and fallback are explicit and diagnosable。
- Depth/Opaque/ObjectMask product variants are real。
- required missing Shadow/Velocity/material support rejects stack compatibility。
- object/selection mask does not depend on indexed editor replay。
- persistent cluster/page identity is clean。
- virtual geometry scope remains readiness, not false full implementation。
- Vulkan/D3D12 support claims match real GPU gates。

## 13. Stop conditions

- Mesh Shader becomes a whole renderer or global frame switch。
- SceneRenderer emits mesh dispatch commands。
- Traditional structs gain mandatory meshlet fields。
- runtime generates/cooks meshlets silently。
- persistent files store GPU offsets/descriptors/residency slots。
- selection outline gets a MeshShader-specific private-buffer branch。
- unsupported pass variants are ignored。
- D3D12 is marked supported from documentation only。
- unused virtual geometry placeholder classes/registries are added。
- FrameGraph cannot represent mesh/indirect hazards and work continues。
