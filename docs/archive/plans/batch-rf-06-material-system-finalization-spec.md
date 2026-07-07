# Batch RF-06 — Material System Finalization Spec

> Status: active executable spec
> Depends on: RF-05
> Scope: versioned material asset/schema/model contract and migration/cook boundary
> Language: Chinese

## 1. 目标

把当前固定 PBR material resource 升级为长期可扩展、版本化、可 cook、可迁移、可由 pipeline/shading model 验证的 material system。RF-06 结束后，material fallback、texture set、color-space、parameter layout、material model support 不再由 `scene_renderer::GpuMaterialCache` / `GpuTextureCache` 私自定义。

## 2. 非目标

- 不实现完整 node graph/material editor UI。
- 不实现 shader library finalization；RF-08 负责 shader package、reflection 和 pipeline cache。
- 不迁移 mesh schema；RF-07 负责 geometry。
- 不把 runtime 变成旧 material schema 双读兼容层；旧 schema 只能通过 migration/cook tool 显式升级。

## 3. 当前 repo 事实

- `engine/resource/resource_types/material_resource.*` 当前是固定 PBR material resource。
- `engine/rendering/scene_renderer/gpu_material_cache.*` and `gpu_texture_cache.*` currently participate in material/texture GPU binding.
- `tools/asset_importer/**` can output material/import artifacts for current glTF path.
- `tests/unit/resource/test_material_resource*.cpp`, `tests/unit/rendering/test_gpu_material_cache.cpp`, and integration rendering tests are current anchors.
- `docs/architecture/04-editor/20-material-editor.md` is planned, not implemented UI.

## 4. Real entry path

```text
source material / imported glTF material
  -> material migration/cook tool
  -> versioned MaterialAsset / MaterialResource
  -> RenderSetup + pipeline capability validation
  -> ForwardRenderPipeline shading model support
  -> GPU material/texture residency owner consumes validated schema
```

Hard invariants:

- Runtime only accepts current supported material schema version.
- Unsupported material model fails setup/render preparation visibly.
- Texture fallback policy is explicit material/shading policy, not hidden cache behavior.
- Runtime handles or bindless slots are not serialized material identity.

## 5. File targets

- `engine/resource/resource_types/material_resource.h`
- `engine/resource/resource_types/material_resource.cpp`
- `engine/rendering/render_assets/material/**`
- `engine/rendering/shader_system/**` only for minimal interfaces needed by material schema, not final RF-08 implementation
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/scene_renderer/gpu_material_cache.*`
- `engine/rendering/scene_renderer/gpu_texture_cache.*`
- `tools/asset_importer/**`
- new material migration/cook tool files under existing tool ownership
- `tests/unit/resource/**`
- `tests/unit/rendering/material/**` or current `tests/unit/rendering/**`
- `tests/integration/rendering/**`
- `docs/architecture/02-systems/06-resource.md`
- `docs/architecture/04-editor/20-material-editor.md`

## 6. Data contract

Define:

- `MaterialSchemaVersion`
- `MaterialModelId`
- `MaterialAsset`
- `MaterialParameterBlockSchema`
- `MaterialParameterBlock`
- `TextureSetSchema`
- `MaterialTextureSlot`
- `MaterialMigrationReport`
- `MaterialGraphAsset`
- `MaterialGraphSourceId`
- `MaterialGraphHash`
- `GeneratedShaderProvenance`
- built-in `StandardPBR` material model

`StandardPBR` must support:

- base color factor/texture
- normal texture and scale
- metallic-roughness texture/factors
- emissive texture/factor
- alpha mode and cutoff if currently supported or explicitly rejected
- double-sided flag if supported or explicitly rejected
- color-space policy for each texture semantic

Material graph source seam:

- `MaterialGraphAsset` is a source/project asset, not a runtime-only shader cache entry.
- It carries schema version, node ABI version, graph id, graph hash, exposed parameters and generated shader requirements.
- `ShaderVariantKey` inputs produced from material graphs must include graph hash and generated shader provenance so RF-08 cannot reuse stale shader/pipeline cache entries after graph edits.

## 7. Implementation order

1. Inventory current material fields and importer output.
2. Define versioned material data structures in `render_assets/material` and bridge to `Resource` format.
3. Add serializer/loader validation that rejects unsupported schema versions.
4. Add migration tool from current fixed PBR material to `MaterialSchemaVersion` current version.
5. Move fallback/color-space policy out of GPU caches and into material/shading schema.
6. Define `MaterialGraphAsset` source seam, graph hash and generated shader provenance fields without implementing full material editor UI.
7. Update Forward pipeline to validate material model support before rendering.
8. Update importer tests and material resource tests.
9. Update docs and stop using stale fixed-PBR language where public.

## 8. Error handling

Fail visibly for:

- unknown schema version
- unknown material model
- missing required parameter block
- texture semantic/type mismatch
- unsupported alpha/double-sided mode
- shader/pipeline missing support for selected material model

No silent default material in runtime product path. Editor/debug preview may choose explicit debug material only if diagnostics label it as debug substitution.

## 9. Tests

Cover:

- current schema round-trip.
- old schema migration tool output.
- unknown future schema rejected.
- missing required PBR field rejected.
- texture color-space semantic validation.
- forward pipeline rejects unsupported material model.
- GPU material cache consumes schema but does not define fallback policy.

Required targets:

```text
duct_test_material
duct_test_resource
duct_test_shader
duct_test_material_golden
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_material
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_resource
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_shader
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_material$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_resource$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_material$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_resource$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_material_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_material_golden$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Material schema is versioned and validated.
- Runtime rejects unsupported old/future schema unless explicitly migrated before load.
- Forward pipeline validates material model support.
- GPU material/texture caches no longer own material fallback or color-space semantics.
- Docs describe material editor as future UI over this schema, not a separate source of truth.
- Material graph source identity, graph hash and generated shader provenance are represented so RF-08 can key shader variants correctly.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If migration requires runtime dual-read compatibility, stop and move conversion to tool/cook path.
- If material model support depends on shader path strings instead of reflected/declared capability, stop and coordinate with RF-08.
- If fallback policy remains hidden in GPU cache, RF-06 is not complete.
