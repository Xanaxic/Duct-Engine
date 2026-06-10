# Plan — ECS Scheduler (Sequential) + Multi-stream ECB (Batch 4)

## Goal
Land the pre-approved [batch-4-ecs-scheduler-sequential-spec.md] : turn the 5 hand-called
systems into a scheduler-orchestrated, access-declared, deterministic stage DAG that runs
**sequentially** (no parallelism, no `duct_jobs` dependency). Upgrade ECB to multi-stream POD
command streams with `Playback() -> Result<void>` (no silent error swallowing).

User decisions (this session):
- ECB: **full POD rewrite** (not the minimal correctness-only path).
- Migration: **all 5 systems** migrate to scheduler registration + `DeclareAccess()`.

## Verified facts
- No scheduler exists. 5 systems run via hand-written `OnUpdate()` in 2 files.
- `ECB::Playback()` returns void, swallows `Result` (ecb.cpp:33). Spec mandates the fix.
- `ComponentTraits` has only bool flags, no type-id. Type-ids are newly defined.
- `duct_ecs` does NOT link `duct_jobs` today — must stay that way (spec §0.2).

## CRITICAL design constraint: frame-identical + SceneViewport timing
Current `Tick()` order (must reproduce exactly):
```
render path sets SceneViewport  ← framebuffer aspect ratio (only known at render time)
  → cameraSystem        (reads SceneViewport, LocalToWorld → writes SceneCameraView)
  → renderCameraSystem  (reads SceneCameraView → writes RenderViewData)
  → renderLightingSystem(reads DirectionalLight → writes RenderLightingData)
  → cullingSystem.Run() + sceneRenderer.OnUpdate()  ← Result-returning, GPU work, NOT plain Systems
```
`cameraSystem` depends on `SceneViewport`, set from the framebuffer aspect ratio at render time.
⇒ The scheduler that runs these systems MUST run **inside the render path's Tick()** at the point
where SceneViewport is set — NOT in the game loop before render. Otherwise output is not
frame-identical.

`cullingSystem` and `sceneRenderer` are NOT plain `ecs::System`s (one has `Run()`, the other
`OnUpdate() -> Result` + GPU work). They are render-internal and stay as direct calls in Tick()
AFTER the scheduler run. "All 5 systems" = the 5 actual `ecs::System` subclasses:
computeWorldTransforms, cameraSystem, renderCameraSystem, renderLightingSystem... (4 in scene
preview) — plus confirm any others. sceneRenderer/cullingSystem are explicitly out (not Systems).

### Stage assignment (frame-identical mapping)
- `PostUpdate`: computeWorldTransforms (transform propagation)
- `PreRender`: cameraSystem → renderCameraSystem → renderLightingSystem (render-data extraction)

computeWorldTransforms currently runs in the game loop (moved there last session). To keep ONE
scheduler and frame-identical order, it moves into the scheduler's PostUpdate stage, and the
whole scheduler runs at the top of the render path Tick() right after SceneViewport is set.
The game-loop direct call to computeWorldTransforms is removed (replaced by scheduler.Execute()).

> If a non-rendering (headless) path needs transforms without a render path, that's a follow-up;
> today only scene preview consumes these systems. Note this in the doc, do not build for it now.

## Tasks
1. **Type identity** — `engine/ecs/scheduler_type_id.h`: `ComponentTypeId`/`ResourceTypeId`/`SystemId`
   via no-RTTI static token (`template<class T> const void* RuntimeTypeToken()` → monotonic id).
   No `typeid`, no `hash_code`, no `StableTypeHash<T>`. Runtime-only, not persisted.
2. **System access metadata** — add `SystemAccess` struct + `virtual SystemAccess DeclareAccess() const`
   to `ecs::System`. Provide `reads<T>()`/`writes<T>()` helpers. Pure virtual ⇒ existing systems must
   declare (compile-time enforced).
3. **Scheduler** — `engine/ecs/scheduler.{h,cpp}` in `duct_ecs`. `RegisterSystem(stage, System*)`,
   `Build() -> Result<void>` (unique ids, before/after edges, R/W + W/W conflict edges, cycle
   detection with path, deterministic topo buckets, sync-bucket insertion), `Execute() -> Result<void>`
   (sequential bucket-by-bucket; ECB playback at sync points; propagate Err). NO ParallelFor.
4. **Multi-stream ECB (POD rewrite)** — replace `std::function` queue with POD command records +
   type-erased data blocks, logical stream dimension (Batch 4 uses owner stream 0 only),
   deterministic merge by (stream index asc, in-stream order). `Playback() -> Result<void>`,
   diagnostics locate entity/component/source, aggregate multiple failures deterministically.
   Preserve recording API (Create/Destroy/Add<T>/Remove<T>).
5. **Migrate systems** — each implements `DeclareAccess()` (record real R/W conflicts found).
   Replace direct `OnUpdate()` calls with `scheduler.Execute()` inside render path Tick(); check Result.
   Frame-identical behavior required.
6. **Tests** — DAG (uniqueness, before/after, conflict edges, cycle path, deterministic buckets);
   ECB (multi-stream deterministic merge, recording compat, Playback failure returns Err + locatable
   diagnostics); scheduler+ECB integration (sync-point playback failure stops stage); regression
   (existing ecs/scene/camera tests green, scene preview frame-identical).
7. **Docs** — ecs-scheduler.md status→partial (sequential subset; parallel = Batch 5),
   ecs-command-buffer.md (multi-stream, owner stream 0), threading-model.md (ECS sequential, parallel OFF),
   04-ecs.md (System shape change, still no duct_jobs).

## Verification (per spec §6, adapted to working invocation)
- Build: `with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake` (watchdog wrapper is broken
  this session — call with_msvc_env directly, see memory duct-build-and-test).
- Test: `... ctest --preset debug-nmake -R 'ecs|scene|scheduler|camera' --output-on-failure`
- `rg -n "ParallelFor|JobSystem" engine/ecs/scheduler.cpp` → must be empty.
- Confirm `duct_ecs` CMake gains no `duct_jobs` link.
- Full unit suite green (baseline: 1015 tests).

## Sequencing note
This is large (7 tasks). I'll land it in dependency order 1→2→3→4→5→6, building after each
compilable milestone, and stop-and-report if any spec §1.3 trip-wire fires (e.g. a system's real
R/W can't be expressed, or an unresolvable DAG cycle).
