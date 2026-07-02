# Batch E8-1 — Editor-App Industrial Spine Spec

> Status: active implementation spec
> Parent plan: `docs/plans/e8-editor-product-spine-plan.md`
> Scope: application close veto, `EditorHost` removal, `EditorWorkbench` ownership seam,
> pending close guard, editor Escape routing, and dev-empty workspace build gate.

## Goal

Make `duct_editor` workspace ownership explicit without changing scene/render visuals in this batch.
`EditorRenderPath` remains an Application render-path adapter. `EditorWorkbench` becomes the
workspace product owner and is the only editor-side owner allowed to decide dirty close behavior.

## Non-Goals

- No empty-scene source model rewrite; Batch 2 owns document source and SaveAs.
- No native file/folder dialogs.
- No custom window chrome or platform hit-test API.
- No analytic GPU grid or render overlay seam.
- No final editor menu/toolbar/panel design changes.

## Current Repo Facts

- `engine/application/event_routing.*` already centralizes per-event routing and is covered by
  `tests/unit/application/test_event_routing.cpp`.
- `app::IRenderPath::HandleEvent` is the only event callback today; `Quit` and `WindowClose` request
  quit unconditionally.
- `editor-app/app/editor_host.*` owns editor services, document registry, project session,
  viewport camera, grid CPU overlay, commands, panels, tools, and event routing.
- `editor-app/app/editor_render_path.cpp` owns render runtime, ImGui backend, viewport texture
  registration, frame lifecycle, and a `std::unique_ptr<EditorHost>`.
- `tests/unit/editor_app/test_editor_host.cpp` is the current host lifecycle test target
  `duct_test_editor_host`.
- `editor-app/app/editor_bootstrap.*` already distinguishes `ProjectLauncher`, `Workspace`, and
  `DevEmptyWorkspace`, but `DevEmptyWorkspace` is not build-gated.

## Architecture Decision

Add an application-level close request callback:

```cpp
enum class CloseDecision : std::uint8_t { Proceed, Defer };

virtual auto IRenderPath::OnCloseRequested(EngineContext& engine)
    -> Result<CloseDecision>;
```

`RouteEventDecision` calls `OnCloseRequested` only for `Quit` and `WindowClose`.
`Proceed` requests quit. `Defer` keeps the app running. Callback errors are observable through a
decision flag and fail open to `Proceed` so a faulty render path cannot trap users in a window.
The game loop only consumes the decision; it never owns dirty document state.

Rename `EditorHost` to `EditorWorkbench` with no compatibility wrapper. The first migration is
behavior-preserving except for the new close callback and Escape consumption rules. Controller
files may only be introduced where they own real state or invariants; decorative pass-through
wrappers are not allowed.

## State Machine

Close guard state lives in `EditorWorkbench`:

```text
None
  -- dirty close requested --> AwaitingUserDecision{source, requestedAtFrame, error?}
  -- clean close requested --> Proceed

AwaitingUserDecision
  -- repeat close requested --> Defer
  -- Save succeeds          --> RequestQuit()
  -- Save fails             --> AwaitingUserDecision{error}
  -- Discard                --> RequestQuit()
  -- Cancel                 --> None
```

`EditorWorkbench` receives `EngineContext&` only during callbacks and frame methods. It must not
cache `EngineContext*`, `IApplicationControl*`, `Window*`, or other borrowed application services.

## File Targets

- `engine/application/render_path.h/.cpp`
  - Add `CloseDecision`.
  - Add default `IRenderPath::OnCloseRequested`.
- `engine/application/event_routing.h/.cpp`
  - Add close decision flags and route `Quit`/`WindowClose` through `OnCloseRequested`.
- `engine/application/game_loop.cpp`
  - Log close callback errors distinctly.
  - Continue to handle framebuffer resize outside dirty guard.
- `tests/unit/application/test_event_routing.cpp`
  - Replace unconditional close tests with proceed/defer/error coverage.
- `editor-app/app/editor_workbench.h/.cpp`
  - Rename `EditorHost` API and implementation to `EditorWorkbench`.
  - Add `PendingCloseState` and close decision methods.
  - Consume Escape even when no cancelable editor state is active.
- `editor-app/app/editor_render_path.h/.cpp`
  - Own `std::unique_ptr<EditorWorkbench>`.
  - Forward `OnCloseRequested` to the workbench.
  - Rename frame-scope helper and diagnostics.
- `editor-app/app/CMakeLists.txt`
  - Remove `editor_host.*`, add `editor_workbench.*`.
- `tests/unit/editor_app/test_editor_workbench.cpp`
  - Rename host tests.
  - Add pending close behavior tests.
- `tests/unit/editor_app/CMakeLists.txt`
  - Rename `duct_test_editor_host` to `duct_test_editor_workbench`.
- `editor-app/app/editor_bootstrap.h/.cpp`
  - Add build-mode gate for `--dev-empty-workspace`.
  - Release/product returns launcher plan with diagnostic instead of workspace mode.
- `tests/unit/editor_app/test_editor_bootstrap.cpp`
  - Cover dev-empty allowed in Debug/Development and rejected in Release.

## Public Contract Changes

- `app::IRenderPath` grows `OnCloseRequested`.
- `EventRouteDecision` exposes close decision observability:
  `closeRequested`, `closeDeferred`, and `closeRequestErrored`.
- `EditorWorkbench` replaces `EditorHost`; no alias, wrapper, or dual CMake source remains.

## Error Handling

- `OnCloseRequested` errors are logged by the game loop and become `requestQuit=true`.
- Workbench save failure during pending close stays pending and records a recoverable error.
- Missing required workbench services return `Result` errors; no silent fallback.
- `--project` plus `--dev-empty-workspace` remains `Err(InvalidData)`.

## Tests

Follow red-green cycles for behavior changes:

1. `duct_test_event_routing`
   - default close proceeds
   - close defer does not request quit
   - close callback error requests quit and records error
   - framebuffer resize never invokes close callback
2. `duct_test_editor_workbench`
   - initialize requires `SceneWorld`
   - services are owned and scene world is not cached after frame
   - layout load still disables ImGui ini
   - Escape is consumed
   - clean close proceeds
   - dirty close sets pending and defers
   - second close while pending is idempotent
   - cancel clears pending
   - discard requests quit
   - save failure keeps pending
   - save success requests quit
3. `duct_test_editor_bootstrap`
   - current config permits dev-empty workspace
   - Release/product gate returns launcher diagnostic

## Verification Commands

Targeted first:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_event_routing duct_test_editor_workbench duct_test_editor_bootstrap
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_event_routing|duct_test_editor_workbench|duct_test_editor_bootstrap"
```

Before the Batch 1 commit:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
python tools\check_include_boundaries.py
git diff --check
```

## Stop Conditions

- If Workbench needs to cache `EngineContext*` or application service pointers, stop and redesign.
- If close veto needs platform-specific session-ending semantics, keep those out of this batch.
- If a controller only forwards calls without owning invariants, do not add it.
- If `EditorHost` remains as a public symbol, CMake source, test target, or compatibility alias,
  the batch is not complete.
