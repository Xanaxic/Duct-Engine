# Phase 2 Batch 24 — Scene Renderer PBR + Directional Light v1 Plan

> Created: 2026-05-25
> Review-hardened: 2026-05-25
> Baseline: Phase 2 Asset-to-Frame identity wiring closed (`bc87b59`); Asset-to-Frame v1 runtime path, Camera v0, MaterialResource v1, GpuTextureCache/GpuMaterialCache, and application-owned `ScenePreviewRenderPath` are present.
> Goal: first durable visible PBR lighting milestone, not a preview-only shortcut. The engine should render opaque mesh entities through the real Resource -> Scene -> SceneRenderer path using Cook-Torrance GGX, one `DirectionalLight`, normal mapping, metallic-roughness, and emissive contribution.

---

## Review Round Table

| Round | Focus | Findings | Revisions Applied |
|-------|-------|----------|-------------------|
| R1 | Initial draft | Directional light ownership drifted into `ScenePreviewRenderPath`; `FrameUniforms` layout test targeted a private `.cpp` type; visual acceptance relied on manual inspection; Batch number conflicted with existing Resource LoadPlan B14. | Renumbered to B24; moved lighting extraction/ABI ownership into `duct_scene_renderer`; made shader ABI structs public/internal headers shared by implementation and tests; added SPIR-V ABI validation and GPU visual smoke gates; clarified persistent component/reflection scope. |
| R2 | Industrial hardening | `DirectionalLight` persistence was still optional; `RenderLightingSystem` error behavior conflicted with `ecs::System::OnUpdate()` returning `void`; multi-light selection relied on unstated ECS iteration stability; normal-matrix strategy and SPIR-V tool availability were under-specified. | Made `DirectionalLight` reflection and SceneSerializer v3 support mandatory; added renderer lighting status diagnostics instead of `Result` returns; changed multi-light v1 behavior to deterministic disable + warning; fixed B24 normal matrix to shader-side inverse-transpose; added shader tool preflight and stop rule. |

---

## 0. Verdict

This batch is the right next Phase 2 direction, but only if it is implemented as a **Scene Renderer capability**, not as application preview wiring.

The CPU/resource side already carries PBR material data:

```text
AssetManifest
  -> LoadPlan
  -> LoadResourceNow
  -> Scene Entity (MeshRenderer + LocalToWorld)
  -> SceneRenderer::OnUpdate()
  -> GpuMeshCache / GpuMaterialCache / GpuTextureCache
  -> DrawCommand[]
  -> ScenePreviewRenderPath draw submission
```

The missing industrial-grade step is to formalize the renderer-facing lighting and shader ABI contracts so future IBL, shadows, point/spot lights, bindless tables, material variants, and editor previews can extend the same path without rewriting it.

---

## 1. Current Repo Facts

| Area | Current Reality |
|------|-----------------|
| Material CPU data | `MaterialResource` stores base color, metallic, roughness, normal scale, emissive, and albedo/normal/metallic-roughness/emissive texture refs. `.ductmaterial` v1 persists those fields and remains backward-compatible with v0. |
| Material GPU data | `GpuMaterialCache` uploads 48 bytes: `baseColorFactor`, `emissiveAndNormalScale`, and `metallicRoughnessPadding`. It writes descriptor set 1 bindings `[0]=UBO`, `[1]=albedo`, `[2]=normal`, `[3]=metallicRoughness`, `[4]=emissive`. |
| Texture fallback | `GpuTextureCache` provides role-specific fallbacks: white albedo, flat normal, default metallic-roughness, and black emissive. |
| Draw extraction | `SceneRenderer::OnUpdate()` reads `MeshRenderer` + `LocalToWorld`, resolves resources, uploads GPU entries, and produces `DrawCommand`s. It does not currently read light components. |
| Camera bridge | `RenderCameraSystem` converts `scene::SceneCameraView` into `scene_renderer::RenderViewData`, including `cameraPosition`. |
| Frame UBO | `FrameUniforms` is private to `engine/application/scene_preview_render_path.cpp` and currently contains only `viewProjection`. |
| Shader state | `scene.vert.glsl` reads position/normal/UV/tangent but only forwards UV. `scene.frag.glsl` samples albedo and multiplies by `baseColorFactor`; it ignores the remaining PBR material contract. |
| Scene components | `engine/scene/components/` has `Transform`, `Hierarchy`, `MeshRenderer`, `CameraView`, `Viewport`, and names/tags. No light component exists yet. Existing persistent scene components use reflection/serializer paths where appropriate. |
| Shader workflow | GLSL sources and SPIR-V binaries are committed under `shaders/scene_renderer/`. Manual `glslangValidator -V` compilation is documented. There is no build-time shader compiler target yet. |
| Testing | `ctest --preset debug-nmake -N` reports 127 tests; 7 GPU/window tests are disabled by default. Current tests can prove pipeline creation and data extraction, but not shader visual correctness by themselves. |

---

## 2. Non-Negotiable Guardrails

1. Lighting must be modeled as scene data and extracted by renderer-side code, not read ad hoc by `ScenePreviewRenderPath`.
2. Application code may upload frame data and submit draw commands, but it must not own lighting semantics.
3. `duct_scene_renderer` must not include `engine/application/**`, `engine/platform/**`, `engine/rendering/vulkan/**`, or `engine/camera/**`.
4. New shader ABI structs must be defined in a real shared C++ header, not duplicated in tests.
5. `DirectionalLight` is a formal scene component in this batch. It must have reflection and SceneSerializer save/load support before the batch is accepted.
6. No path hashes, runtime handles, magic IDs, hidden fallback behavior, or preview-only mappings may enter public contracts.
7. Shader changes must include both GLSL and regenerated SPIR-V binaries, plus an ABI validation step.
8. Visual acceptance must include an automated or semi-automated gate. Manual inspection can supplement, not replace, validation.

---

## 3. Target Architecture

### 3.1 Data Ownership

```text
duct_scene
  owns pure data components:
    Transform, LocalToWorld, MeshRenderer, DirectionalLight

duct_scene_renderer
  reads Scene/ECS/Resource data
  extracts DrawCommand[] and RenderLightingData
  owns renderer ABI structs used by shaders

duct_application
  owns ScenePreviewRenderPath orchestration
  uploads renderer frame ABI data
  binds descriptors and submits draw commands
```

### 3.2 New Renderer Contracts

Add renderer-owned ABI and lighting contracts:

- `engine/rendering/scene_renderer/scene_frame_uniforms.h`
- `engine/rendering/scene_renderer/render_lighting.h`
- `engine/rendering/scene_renderer/render_lighting_system.h`
- `engine/rendering/scene_renderer/render_lighting_system.cpp`

Suggested v1 shapes:

```cpp
namespace duct::scene_renderer {

struct alignas(16) SceneFrameUniforms {
    duct::math::float4x4 viewProjection = duct::math::float4x4::Identity();
    duct::math::float4 cameraPosition{};
    duct::math::float4 lightDirectionIntensity{};
    duct::math::float4 lightColorAmbient{};
};

static_assert(sizeof(SceneFrameUniforms) == 112);
static_assert(alignof(SceneFrameUniforms) == 16);

enum class RenderLightingStatus : std::uint8_t {
    NoLight,
    Valid,
    InvalidLightData,
    MultipleDirectionalLights,
};

struct RenderLightingData {
    bool hasDirectionalLight = false;
    RenderLightingStatus status = RenderLightingStatus::NoLight;
    std::uint32_t directionalLightCount = 0;
    duct::math::float3 directionTowardLight{0.0F, 1.0F, 0.0F};
    duct::math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 0.0F;
    float ambientStrength = 0.03F;
};

class RenderLightingSystem final : public duct::ecs::System {
public:
    explicit RenderLightingSystem(duct::ecs::World& world);
    void OnUpdate() override;

private:
    duct::ecs::World* world_ = nullptr;
};

[[nodiscard]] auto BuildSceneFrameUniforms(const RenderViewData& view,
                                           const RenderLightingData& lighting)
    -> SceneFrameUniforms;

} // namespace duct::scene_renderer
```

`RenderLightingSystem` writes `RenderLightingData` as an ECS singleton. It must keep the existing ECS `void OnUpdate()` shape and must not invent a `Result`-returning system API in this batch. Error-like conditions are surfaced through `RenderLightingStatus`, `directionalLightCount`, and warnings. `ScenePreviewRenderPath` should call it before uploading `SceneFrameUniforms`, the same way it calls `RenderCameraSystem`.

`BuildSceneFrameUniforms` must encode disabled directional lighting by writing `lightDirectionIntensity.w = 0.0F` whenever `hasDirectionalLight == false`. The shader ABI does not get a separate `hasLight` flag in B24.

---

## 4. Architecture Decisions

### 4.1 Directional Light Component

Add `DirectionalLight` as a formal `duct_scene` component:

```cpp
namespace duct::scene {

struct DirectionalLight {
    duct::math::float3 directionTowardLight{0.0F, 1.0F, 0.0F};
    duct::math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 1.0F;
    float ambientStrength = 0.03F;

    DUCT_REFLECT()
};

} // namespace duct::scene
```

Rules:

- Direction is world-space direction from the shaded point toward the light source.
- `RenderLightingSystem` must normalize valid direction vectors.
- Degenerate or non-finite direction vectors are invalid: write `RenderLightingStatus::InvalidLightData`, set `hasDirectionalLight=false`, set directional intensity to `0.0F`, and emit a warning. Do not substitute an arbitrary fake light direction.
- Negative or non-finite color, intensity, and ambient values are invalid input. Finite negative channels may be clamped to `0.0F` only if the system also records `RenderLightingStatus::InvalidLightData` and emits a warning; non-finite values must disable directional contribution for that frame.
- v1 supports at most one active `DirectionalLight`. Multiple lights must write `RenderLightingStatus::MultipleDirectionalLights`, set `hasDirectionalLight=false`, set `directionalLightCount` to the observed count, and emit a warning. Do not select "the first" ECS iteration result because `World::ForEachEntityWith` does not define a stable ordering contract.
- Because this is a formal scene component, add reflection coverage and SceneSerializer support in this batch. B24 must bump the scene format version and keep old scene versions loading without lights.

### 4.2 Frame Uniform ABI

`SceneFrameUniforms` belongs to `duct_scene_renderer`, not `ScenePreviewRenderPath`.

GLSL layout:

```glsl
layout(set = 0, binding = 0) uniform SceneFrameUniforms {
    mat4 viewProjection;          // offset 0
    vec4 cameraPosition;          // offset 64, xyz camera position
    vec4 lightDirectionIntensity; // offset 80, xyz directionTowardLight, w intensity
    vec4 lightColorAmbient;       // offset 96, xyz linear color, w ambient strength
} frame;
```

C++ tests must include `scene_frame_uniforms.h` and validate the real type:

- `sizeof(SceneFrameUniforms) == 112`
- `alignof(SceneFrameUniforms) == 16`
- offsets: `0`, `64`, `80`, `96`

### 4.3 Material UBO ABI

Do not change C++ material layout in this batch. Update GLSL to match current `GpuMaterialCache` data:

```glsl
layout(set = 1, binding = 0) uniform MaterialUniforms {
    vec4 baseColorFactor;
    vec4 emissiveAndNormalScale;
    vec4 metallicRoughnessPadding;
} material;
```

Shader names should match C++ names to avoid future drift.

### 4.4 Normal Matrix

Do not assume uniform scale. Scene `Transform` supports `float3 scale`, and imported assets can bake non-uniform transforms.

For B24, compute the inverse-transpose normal matrix in the vertex shader from `pc.model`. This keeps the existing per-draw ABI stable while still handling non-uniform scale correctly for the first PBR milestone.

Do not add CPU-side normal-matrix fields to `DrawCommand` or push constants in this batch. If shader-side inverse-transpose proves incompatible with the existing pipeline or GLSL toolchain, stop and split a dedicated per-draw ABI batch instead of falling back to `mat3(pc.model)`.

### 4.5 Normal Map Convention

Use glTF/OpenGL tangent-space convention by default: green channel is +Y. If DirectX normal maps are added later, flipping belongs in importer/material metadata, not hardcoded shader heuristics.

### 4.6 Metallic-Roughness Texture Convention

Use glTF ORM packing:

- R: occlusion, reserved in v1
- G: roughness
- B: metallic

Shader computes:

```glsl
roughness = clamp(mr.g * material.metallicRoughnessPadding.y, minRoughness, 1.0);
metallic = clamp(mr.b * material.metallicRoughnessPadding.x, 0.0, 1.0);
```

### 4.7 Output Color And Tonemapping

Current rendering writes directly to the swapchain color attachment, which usually uses an sRGB format. This batch must avoid pretending a full HDR pipeline exists.

For B24:

- Fragment shader should output display-ready linear color to the current swapchain path and rely on Vulkan sRGB attachment conversion where applicable.
- Do not claim HDR tonemapping is implemented.
- Emissive means self-illumination contribution, not bloom/glow.
- ACES/filmic tonemapping, bloom, HDR render targets, and exposure remain a later postprocess batch.

---

## 5. Write Scope

Primary implementation files:

- `engine/scene/components/light.h` (new)
- `engine/scene/components/light.cpp` (new)
- `engine/scene/CMakeLists.txt`
- `engine/scene/scene_serializer.cpp`
- `engine/rendering/scene_renderer/scene_frame_uniforms.h` (new)
- `engine/rendering/scene_renderer/render_lighting.h` (new)
- `engine/rendering/scene_renderer/render_lighting_system.h` (new)
- `engine/rendering/scene_renderer/render_lighting_system.cpp` (new)
- `engine/rendering/scene_renderer/CMakeLists.txt`
- `engine/application/scene_preview_render_path.cpp`
- `shaders/scene_renderer/scene.vert.glsl`
- `shaders/scene_renderer/scene.frag.glsl`
- `shaders/scene_renderer/scene.vert.spv`
- `shaders/scene_renderer/scene.frag.spv`
- `shaders/scene_renderer/README.md`

Test files:

- `tests/unit/scene/test_directional_light_component.cpp` (new)
- `tests/unit/scene/test_scene_serializer.cpp`
- `tests/unit/scene/CMakeLists.txt`
- `tests/unit/rendering/test_scene_frame_uniforms.cpp` (new)
- `tests/unit/rendering/test_render_lighting_system.cpp` (new)
- `tests/unit/rendering/CMakeLists.txt`
- `tests/integration/rendering/test_scene_renderer_e2e.cpp`
- `tests/integration/rendering/test_scene_renderer.cpp`
- Optional if GPU readback is added: `tests/integration/rendering/test_scene_renderer_pbr_pixels.cpp`

Docs:

- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/02-systems/05-scene-world.md`
- `docs/architecture/05-infrastructure/module-registry.md`

Do not modify Resource identity, importer manifest schema, bindless systems, postprocess, physics, animation, audio, editor, or material editor in this batch.

---

## 6. Implementation Tasks

### B24.T1 Pre-Read

Read:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/01-core/03c-rendering-scene.md`
5. `docs/architecture/02-systems/05-scene-world.md`
6. `docs/architecture/02-systems/06-resource.md`
7. `docs/architecture/02-systems/24-camera.md`
8. `docs/architecture/05-infrastructure/28-testing.md`
9. `tools/check_include_boundaries.py`
10. `engine/scene/scene_serializer.cpp`
11. `engine/ecs/system.h`
12. `engine/ecs/world.h`

### B24.T2 Add `DirectionalLight`

- Add `engine/scene/components/light.h`.
- Add `engine/scene/components/light.cpp` with reflection registration matching existing scene component patterns.
- Add SceneSerializer support:
  - bump scene serializer version from v2 to v3 if the repo is still at v2 when implementation starts
  - add `kFlagHasDirectionalLight`
  - register `DirectionalLight` reflection idempotently during save/load
  - write/read one light record per serialized entity using the same entity record order as the existing transform and mesh sections
  - keep old scene versions loading without lights
  - reject malformed v3 data with `Result` errors instead of silently defaulting corrupted light sections
- Add unit tests for defaults, reflection registration, serialization roundtrip, v2 scene compatibility, and malformed v3 light-section handling.

### B24.T3 Add Renderer Lighting Extraction

- Add `RenderLightingData` and `RenderLightingSystem`.
- Query `DirectionalLight` from ECS in renderer-side code.
- Keep `RenderLightingSystem::OnUpdate()` as `void`; do not change the ECS `System` interface for this batch.
- Normalize valid directions and validate lighting fields.
- Write a `RenderLightingData` singleton every frame, including `RenderLightingStatus` and `directionalLightCount`.
- Do not make `ScenePreviewRenderPath` query `DirectionalLight` directly.
- Add tests for:
  - no light -> `NoLight`, `hasDirectionalLight=false`, deterministic defaults
  - one valid light -> `Valid`, copied and normalized data
  - negative finite fields -> warning, clamped values, `InvalidLightData`
  - non-finite fields -> warning, directional contribution disabled, `InvalidLightData`
  - degenerate direction -> warning, directional contribution disabled, `InvalidLightData`
  - multiple lights -> warning, `MultipleDirectionalLights`, `hasDirectionalLight=false`, no "first entity" selection

### B24.T4 Move Frame ABI To Shared Header

- Add `scene_frame_uniforms.h` under `engine/rendering/scene_renderer/`.
- Replace private `FrameUniforms` in `scene_preview_render_path.cpp` with `scene_renderer::SceneFrameUniforms`.
- Add `BuildSceneFrameUniforms(RenderViewData, RenderLightingData)`.
- Add unit tests against the real header for size, alignment, and offsets.
- Add unit tests proving disabled lighting writes `lightDirectionIntensity.w == 0.0F` and valid lighting writes normalized direction, intensity, color, and ambient into the expected lanes.

### B24.T5 Update Scene Preview Orchestration

In `ScenePreviewRenderPath`:

- Own a `std::unique_ptr<scene_renderer::RenderLightingSystem>`.
- Run systems in this order:
  1. `ComputeWorldTransforms`
  2. `CameraSystem`
  3. `RenderCameraSystem`
  4. `RenderLightingSystem`
  5. `SceneRenderer`
  6. build/upload `SceneFrameUniforms`
- Bootstrap one preview `DirectionalLight` entity for sample scene only. This is sample data, not renderer ownership.
- Continue to destroy resources in dependency-safe order.

### B24.T6 Update Shader ABI

Vertex shader:

- Use `SceneFrameUniforms`.
- Emit world position, world normal, UV, and tangent basis.
- Compute `normalMatrix = transpose(inverse(mat3(pc.model)))` or equivalent GLSL expression and use it for normal/tangent basis transforms.
- Do not change `DrawCommand`, push constants, or pipeline layout only to carry a CPU-side normal matrix in B24.

Fragment shader:

- Use `SceneFrameUniforms`.
- Use the full `MaterialUniforms`.
- Bind samplers 1 through 4.
- Implement GGX direct lighting:
  - normal mapping
  - albedo sample and factor
  - metallic/roughness sample and factors
  - Schlick Fresnel
  - Smith geometry term
  - Trowbridge-Reitz normal distribution
  - directional light contribution
  - ambient approximation
  - emissive self-illumination
- Clamp roughness to a small non-zero minimum.
- Avoid NaN by guarding divisions with epsilon.

### B24.T7 Recompile And Validate SPIR-V

First verify the required shader tools are available:

```powershell
Get-Command glslangValidator
Get-Command spirv-val
Get-Command spirv-dis
```

If any command is missing, stop and install/fix the shader toolchain before regenerating SPIR-V. Do not commit stale `.spv` binaries or skip ABI validation.

Run from `shaders/scene_renderer`:

```powershell
glslangValidator -V scene.vert.glsl -o scene.vert.spv
glslangValidator -V scene.frag.glsl -o scene.frag.spv
spirv-val scene.vert.spv
spirv-val scene.frag.spv
spirv-dis scene.vert.spv -o scene.vert.spvasm
spirv-dis scene.frag.spv -o scene.frag.spvasm
```

The `.spvasm` files are temporary inspection output and should not be committed unless the repo already tracks disassembly artifacts. Use them to verify:

- set 0 binding 0 exists in both shaders where expected
- set 1 bindings 0 through 4 exist in fragment shader
- vertex output locations match fragment input locations
- push constant range still matches pipeline layout

Commit updated `.glsl`, `.spv`, and README only.

### B24.T8 Add Verification Tests

Required:

- `duct_test_directional_light_component`
- `duct_test_scene_serializer`
- `duct_test_scene_frame_uniforms`
- `duct_test_render_lighting_system`
- update `duct_test_scene_renderer_unit` or `duct_test_scene_renderer_e2e` to verify renderer lighting data, not only draw material fields
- keep `duct_test_asset_to_frame_e2e` passing

GPU/window:

- Run `duct_test_scene_renderer_integration` and `duct_test_scene_renderer_e2e` under GPU-enabled preset when available.
- If RHI readback is not available, document that pixel validation is blocked by missing readback and keep a Vulkan validation + shader ABI gate.
- If a minimal readback path is feasible without broadening architecture, add a small golden-pixel smoke test with programmatic textures:
  - white albedo + flat normal
  - roughness/metallic variants produce different specular response
  - emissive contributes color without bloom claims

### B24.T9 Docs Sync

Update docs to say:

- Scene Renderer now implements opaque direct-light PBR v1.
- Deferred: IBL, shadows, point/spot light arrays, clustered/tiled lighting, HDR render target, tonemap shader, bloom, alpha, bindless, shader variants.
- `DirectionalLight` is a reflected and serialized scene component in SceneSerializer v3; older scene versions load without lights.
- `ScenePreviewRenderPath` is still application orchestration only.

---

## 7. Test And Validation Commands

Minimum local commands:

```powershell
python tools/check_include_boundaries.py --root .
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
```

Targeted checks during development:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure -R "duct_test_directional_light_component|duct_test_scene_serializer|duct_test_scene_frame_uniforms|duct_test_render_lighting_system|duct_test_scene_renderer_unit|duct_test_asset_to_frame_e2e"
```

Shader checks:

```powershell
Get-Command glslangValidator
Get-Command spirv-val
Get-Command spirv-dis
cd shaders/scene_renderer
glslangValidator -V scene.vert.glsl -o scene.vert.spv
glslangValidator -V scene.frag.glsl -o scene.frag.spv
spirv-val scene.vert.spv
spirv-val scene.frag.spv
spirv-dis scene.vert.spv -o scene.vert.spvasm
spirv-dis scene.frag.spv -o scene.frag.spvasm
```

GPU/window checks, when GPU test preset is available:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure -R "duct_test_scene_renderer_integration|duct_test_scene_renderer_e2e|duct_test_textured_material_draw"
```

If GPU/window tests remain disabled locally, the implementer must state that explicitly and provide the non-GPU evidence plus shader ABI validation output.

---

## 8. Acceptance Criteria

1. `DirectionalLight` exists as a properly scoped `duct_scene` component with reflection and tests.
2. SceneSerializer v3 persists `DirectionalLight`; old scene versions still load without lights; new scene light data roundtrips.
3. `RenderLightingSystem` lives under `duct_scene_renderer`, reads ECS scene light data, and writes deterministic `RenderLightingData` with status diagnostics.
4. `ScenePreviewRenderPath` no longer owns lighting semantics; it only runs renderer systems and uploads renderer ABI data.
5. `SceneFrameUniforms` is a real shared header used by implementation and tests.
6. C++ shader ABI layout tests pass against the real types.
7. GLSL and SPIR-V agree with descriptor set/binding/location contracts.
8. PBR shader consumes albedo, normal, metallic-roughness, emissive, camera position, and directional light data.
9. Non-uniform scale does not produce invalid normals because the vertex shader uses inverse-transpose normal transformation and does not use plain `mat3(model)`.
10. `test_scene_renderer_e2e` or adjacent tests verify renderer lighting extraction, material parameters, and descriptor validity.
11. GPU/window render tests pass where available, or the plan output clearly documents why only non-GPU gates ran.
12. `python tools/check_include_boundaries.py --root .` passes.
13. Full NMake configure/build/CTest passes.
14. Docs and shader README are synchronized with the shipped capability boundary.

---

## 9. Non-Goals

| Item | Why Not |
|------|---------|
| IBL | Requires cubemap import, irradiance/prefilter generation, BRDF LUT, and likely postprocess/HDR decisions. |
| Shadows | Requires depth-only passes, shadow map allocation, cascade strategy, and sampler compare policy. |
| Point/spot/multiple lights | Requires light arrays/buffers and eventually culling. |
| Clustered/tiled lighting | Scale feature, not needed for first direct-light PBR milestone. |
| Bindless migration | Existing descriptor set contract is enough for B24 correctness. |
| Shader variants | Single-path correctness first; variants belong after ABI and visual behavior are stable. |
| HDR render target and tonemap shader | Current postprocess target is only a skeleton. Do not claim HDR until render target and tonemap are real. |
| Bloom/glow | Emissive contributes color only in this batch. Bloom is postprocess. |
| Alpha blend/cutoff/double-sided materials | Opaque-only path remains the B24 scope. |
| Importer manifest schema expansion for normal/MR/emissive dependencies | Use programmatic test resources for this batch unless a separate schema batch is approved. |
| Runtime material hot reload | Future editor/runtime workflow. |

---

## 10. Risk Register

| Risk | Probability | Impact | Mitigation |
|------|-------------|--------|------------|
| Lighting extraction remains app-owned | Medium | High | Require `RenderLightingSystem` in `duct_scene_renderer`; prohibit `ScenePreviewRenderPath` from querying light components directly. |
| Shader ABI drift between C++ and GLSL | Medium | High | Shared C++ ABI header, `static_assert`, offset tests, `spirv-val`, and `spirv-dis` inspection. |
| GPU visual correctness remains unproven | Medium | High | Add shader ABI gate and GPU smoke; add readback/golden-pixel only if it can be done without broad RHI rewrite. |
| Non-uniform scale breaks normal mapping | Medium | Medium | Use inverse-transpose normal matrix; add a non-uniform scale test. |
| SceneSerializer v3 light migration expands scope | Medium | High | Make reflection, version bump, roundtrip, old-version compatibility, and malformed-data tests mandatory in B24.T2. |
| Metallic materials look flat without IBL | Certain | Medium | Document v1 limitation; ambient is only a placeholder, not physical environment lighting. |
| Manual SPIR-V workflow causes stale binaries | Medium | High | Require recompilation commands and validation in acceptance; update shader README. |

---

## 11. Stop Conditions

Stop and revise the plan instead of coding through if any of these are true:

1. Implementing `DirectionalLight` properly requires a broader SceneSerializer migration than this batch can safely absorb.
2. The current RHI cannot support any meaningful shader ABI or GPU smoke validation, and the only available proof would be manual screenshots.
3. The shader requires descriptor/pipeline layout changes that conflict with existing material cache contracts.
4. The implementation needs importer manifest schema expansion for normal/MR/emissive to satisfy acceptance.
5. Include-boundary rules would need to be weakened.
6. `glslangValidator`, `spirv-val`, or `spirv-dis` is unavailable and cannot be fixed locally.

If a stop condition triggers, split the work into a foundation batch and a visual PBR batch rather than hiding the gap behind preview-only logic.
