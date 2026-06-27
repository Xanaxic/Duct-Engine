# Batch RF-17 — Plugin Runtime and Render Extensions Spec

> Status: active executable spec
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

1. Define plugin manifest schema.
2. Define ABI version and version range validator.
3. Add static-linked plugin registration.
4. Add lifecycle state machine.
5. Add dependency resolver.
6. Add extension domain registry.
7. Adapt built-in rendering modules to register through the same path.
8. Add plugin diagnostics and validation suite runner.
9. Add dynamic loading placeholder that does not change extension contract.

## 8. Error handling

Fail visibly for:

- missing/incompatible manifest.
- ABI mismatch.
- dependency cycle/missing dependency.
- required extension failed validation.
- registration after runtime creation without hot-reload capability.
- unload requested during active frame.

## 9. Tests

Cover:

- manifest parse/validation.
- version range matching.
- dependency ordering and cycle rejection.
- static built-in plugin registration.
- render extension cannot bypass render registry.
- required plugin failure aborts setup.
- unload/register lifecycle guards.

Suggested targets:

```text
duct_test_plugin
duct_test_render_registry
duct_test_extension
duct_test_render_plugins
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_plugin
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_render_registry
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "duct_test_(plugin|render_registry|extension|render_plugins)"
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
- Failure is diagnostic and visible.

## 12. Stop conditions

- If plugin runtime is only a global callback list, RF-17 fails.
- If plugin lifecycle cannot prevent unload/register during active frame, stop and fix lifecycle.
- If rendering plugin can mutate render_core private state directly, repair extension registry boundary.

