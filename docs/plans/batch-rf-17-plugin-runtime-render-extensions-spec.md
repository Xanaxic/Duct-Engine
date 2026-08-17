# Batch RF-17 — Plugin Runtime and Render Extensions Spec

> Status: **direction anchor — 实现已推迟（2026-08-17）**。方向保留有效，但在存在**第二个真实
> extension 消费者**之前不得开工实现。当前扩展点实例只有一个 pipeline（Forward）、一个 overlay
> （analytic grid）、一个 importer（glTF）、一个项目模板（empty-project）；此时写下 §6 的十一项
> 契约与十一态生命周期，只会得到一套单用户状态机。裁决与理由见
> [`extension-boundary-convergence-plan.md`](extension-boundary-convergence-plan.md) §5.2。
> 先按该计划 §6 只收口 scene component persistence（XB-1，见
> [`batch-xb-1-scene-component-persistence-spec.md`](batch-xb-1-scene-component-persistence-spec.md)），
> 不新建 `engine/plugin/**`，也不提前给 pane / transport 建单注册者表。动态加载按
> OVR-010 永久排除在 runtime 渲染路径之外，不是本 spec 的后续阶段。
> Depends on: RF-16
> Scope: engine plugin runtime and rendering extension registration through manifest/version/lifecycle
> Language: Chinese

## 1. 目标

建立 engine-level plugin runtime，并让 rendering extension 通过同一 manifest/version/lifecycle/registry 标准接入。Built-in rendering modules should register through the same model. Dynamic loading can be future, but static-linked plugins must already obey the final contract.

## 2. 非目标

- 不把 plugin 降级成 global callback list。
- 不要求第一批实现 untrusted dynamic loading sandbox。
- 不允许 plugin 直接改 render core private state。
- 不允许 active frame 中卸载或注册影响当前 frame 的 required extension。

## 3. 当前 repo 事实

- Current repo has no mature plugin runtime.
- RF-01 render registry should be plugin-aware enough that RF-17 extends rather than replaces it.
- Rendering extension points are pipeline, shading model, geometry backend, post pass, sky/GI provider, shader package, material schema.

## 4. Real entry path

```text
plugin manifest
  -> plugin discovery/static registration
  -> ABI/version/dependency validation
  -> lifecycle start
  -> extension domain registry
  -> render registry descriptors
  -> RenderSetup capability negotiation
  -> runtime instance creation
```

Hard invariants:

- Manifest/version/lifecycle are required even for static built-ins.
- Required plugin failure aborts setup visibly.
- No register-after-runtime-created unless explicit hot-reload capable.
- No unload while active frame.

## 5. File targets

- `engine/plugin/**`
- `engine/rendering/plugins/**`
- `engine/rendering/render_core/render_registry.*`
- `tools/plugin*`
- `docs/architecture/**plugin**`
- `tests/unit/plugin/**`
- `tests/unit/rendering/plugins/**`
- relevant architecture docs

## 6. Contracts to define

- `PluginManifest`
- `PluginId`
- `PluginAbiVersion`
- `PluginVersionRange`
- `PluginDependency`
- `PluginLifecycleState`
- `PluginRegistry`
- `ExtensionDomain`
- `RenderExtensionDescriptor`
- `PluginDiagnostics`
- `PluginValidationSuite`

`PluginManifest` must enumerate at minimum:

- `pluginId`
- `displayName`
- `pluginVersion`
- `engineAbiVersionRange`
- `dependencies`
- `providedDomains`
- `providedExtensions`
- `shaderPackages`
- `assetSchemas`
- `requiredRhiFeatures`
- `optionalRhiFeatures`
- `validationSuites`
- `staticLinked` / dynamic-loading capability flags
- lifecycle compatibility flags, including whether hot reload/register-after-runtime-created is supported

Required/optional RHI features must be represented in the manifest and fed into `RenderSetup` capability negotiation. Missing required feature aborts setup; missing optional feature may downgrade only with diagnostics.

`PluginLifecycleState` must cover the full chain:

```text
Discovered
  -> ManifestLoaded
  -> AbiValidated
  -> DependenciesResolved
  -> Registered
  -> Starting
  -> Active
  -> Stopping
  -> Stopped
  -> Unregistered
  -> Failed
```

No extension may become visible in render registries before ABI/dependency validation and lifecycle start complete. No unload/unregister may occur while an active frame can observe that extension.

Rendering adapters:

- pipeline
- shading model
- geometry backend
- post pass
- sky/GI provider
- shader package
- material schema
- asset import/cook extension

## 7. Implementation order

1. Define plugin manifest schema with all fields listed in §6.
2. Define ABI version and version range validator.
3. Add static-linked plugin registration.
4. Add lifecycle state machine with explicit transitions and invalid-transition diagnostics.
5. Add dependency resolver.
6. Add extension domain registry.
7. Feed required/optional RHI features into `RenderSetup` capability negotiation.
8. Adapt built-in rendering modules to register through the same path.
9. Add plugin diagnostics and validation suite runner.
10. Add dynamic loading placeholder that does not change extension contract.

## 8. Error handling

Fail visibly for:

- missing/incompatible manifest.
- ABI mismatch.
- dependency cycle/missing dependency.
- missing required RHI feature declared by a required plugin.
- required extension failed validation.
- extension visible before manifest/ABI/dependency/lifecycle validation completes.
- registration after runtime creation without hot-reload capability.
- unload requested during active frame.

## 9. Tests

Cover:

- manifest parse/validation.
- manifest field validation for engine ABI range, shader packages, asset schemas, required/optional RHI features, provided domains and validation suites.
- version range matching.
- dependency ordering and cycle rejection.
- lifecycle transition ordering and invalid transition rejection.
- static built-in plugin registration.
- render extension cannot bypass render registry.
- required plugin failure aborts setup.
- unload/register lifecycle guards.

Required targets:

```text
duct_test_plugin
duct_test_render_registry
duct_test_extension
duct_test_render_plugins
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_plugin
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_registry
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_extension
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_plugins
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_plugin$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_render_registry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_extension$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_render_plugins$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_plugin$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_registry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_extension$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_plugins$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Plugin runtime exists as engine-level contract.
- Built-in rendering modules use the same manifest/lifecycle registration model.
- Render plugin cannot bypass render registry.
- Dynamic loading can be added later without changing render extension contracts.
- Manifest fields for ABI, shader packages, asset schemas, RHI features, provided domains and validation suites are validated, not implied by code registration.
- Plugin lifecycle follows the full discovered -> active -> stopped/unregistered chain and blocks visibility/unload at invalid states.
- Failure is diagnostic and visible.

## 12. Stop conditions

- If plugin runtime is only a global callback list, RF-17 fails.
- If plugin lifecycle cannot prevent unload/register during active frame, stop and fix lifecycle.
- If rendering plugin can mutate render_core private state directly, repair extension registry boundary.
