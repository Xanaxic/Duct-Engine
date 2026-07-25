# Batch RF-14 — Lighting, Shadows, GI, Sky Spec

> Status: active executable spec
> Depends on: RF-13
> Scope: lighting data model, shadow provider, IBL/environment, GI/sky provider contracts
> Language: Chinese

## 1. 目标

把 current direct-light + environment v0 提升为 provider-based lighting foundation：standard light data model, light extraction, GPU light buffers, shadow provider, IBL/environment provider, sky provider, GI seam, debug views, and capability negotiation. RF-14 结束后，environment selection、skybox draw、IBL descriptor residency 不能再由 `scene_renderer` private cache/system 作为最终 owner。

## 2. 非目标

- 不实现完整 production global illumination solution。
- 不实现 ray tracing shadows/GI unless as explicit future provider seam.
- 不让 `scene_renderer` own environment/sky residency final policy.
- 不把 missing environment silently replaced by default sky.

## 3. 当前 repo 事实

- `engine/rendering/scene_renderer/render_lighting.*` and `render_environment.*` exist.
- `GpuEnvironmentCache` and `RenderEnvironmentSystem` currently participate in sky/IBL.
- Resource/Scene has `.ductenv` and `EnvironmentComponent`.
- `test_gpu_real_model_e2e` covers skybox/IBL candidate validation.
- RF-10 must have moved GPU residency ownership to the proper layer.

## 4. Real entry path

```text
Scene components / project render settings / cooked environment assets
  -> lighting/environment extraction
  -> provider capability validation
  -> GPU residency handles from RF-10
  -> Forward pipeline lighting/shadow/GI/sky passes
  -> PostChain final output
```

Hard invariants:

- Pipeline owns frame composition; providers declare capabilities and resources.
- Required environment/sky/GI fails visibly when missing or unsupported.
- Optional provider downgrade is capability-negotiated and diagnosed.
- Environment assets are project/cook assets, not built-in path-only magic.

## 5. File targets

- `engine/rendering/lighting/**`
- `engine/rendering/shadows/**`
- `engine/rendering/gi/**`
- `engine/rendering/sky/**`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/scene_renderer/**`
- `engine/rendering/scene_renderer/render_environment.*`
- `engine/rendering/scene_renderer/render_environment_system.*`
- `engine/rendering/scene_renderer/gpu_environment_cache.*`
- `shaders/**`
- `tests/unit/rendering/lighting/**` or current rendering tests
- `tests/integration/rendering/**`
- relevant architecture docs

## 6. Contracts to define

- `LightDataModel`
- `DirectionalLightData`
- `PointLightData`
- `SpotLightData`
- `GpuLightBufferLayout`
- `ShadowProvider`
- `ShadowMapAtlasDesc`
- `SkyProvider`
- `EnvironmentProvider`
- `GIProvider`
- `IBLResourceSet`
- `LightingDiagnostics`
- `DebugLightingView`

## 7. Implementation order

1. Define light data model and scene extraction contract.
2. Define GPU light buffer layout and validation.
3. Move environment/sky provider ownership out of scene renderer private system/cache.
4. Connect cooked environment assets from RF-12 to provider input.
5. Add shadow provider foundation and atlas contract.
6. Add GI provider seam with explicit unsupported/disabled state.
7. Update forward pipeline composition.
8. Add debug views and diagnostics.
9. Update DamagedHelmet/real-content environment tests.

## 8. Error handling

Fail visibly for:

- multiple active environment when policy allows one.
- required environment missing.
- unsupported shadow/GI/sky provider.
- environment asset schema mismatch.
- provider tries to consume missing GPU residency handle.

No hidden default sky/environment in product path.

## 9. Tests

Cover:

- light extraction for supported light types.
- invalid/multiple environment diagnostics.
- provider capability negotiation.
- environment/IBL resource binding through residency handle.
- shadow provider atlas validation.
- GI unsupported state is explicit.
- real-content environment output remains valid.

Required targets:

```text
duct_test_lighting
duct_test_shadow
duct_test_gi
duct_test_sky
duct_test_scene_renderer
duct_test_gpu_real_model_e2e
duct_test_lighting_golden
duct_test_shadow_golden
duct_test_sky_golden
duct_test_forward_pipeline
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_lighting
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_shadow
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_gi
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_sky
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_scene_renderer
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_lighting$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_shadow$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_gi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_sky$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_lighting$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shadow$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_sky$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_lighting_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_shadow_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_sky_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_forward_pipeline$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_lighting_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_shadow_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_sky_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_pipeline$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Lighting/shadow/GI/sky are provider contracts accepted by pipeline.
- Environment/sky/IBL final ownership no longer lives in scene renderer private cache/system.
- Required missing provider/asset fails visibly.
- Optional downgrade is explicit in diagnostics.
- Real-content environment/IBL path still passes.
- Lighting, shadow and sky golden tests are independent required targets rather than hidden behind the real-model smoke test.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If environment selection or IBL descriptor residency remains scene_renderer-private, RF-14 cannot close.
- If missing sky/environment silently binds a default, stop and fix error policy.
- If provider contract requires backend-private objects in public API, repair abstraction.
