# 0002 Render Frame Runtime Contract And Transaction

## Status

accepted

## Context

The product frame loop coordinates three independent state owners: the application render-path
adapter, the active RHI frame, and render-runtime transient physicalization. The former
`RenderOneFrame()` implementation encoded cleanup by repeating combinations of `AbortFrame()`,
`AbortRenderFrame()`, `AbortPreparedRenderFrameWithoutGpuWork()`, and
`AbortPhysicalizedFrame()` at each failure branch. The behavior was correct, but adding a phase or
resource owner required auditing every later branch.

Optional lifecycle and physicalization services were also discovered by `dynamic_cast` from
`IRenderPath` inside the frame loop. That made the actual product contract an implicit runtime
matrix: a path could provide lifecycle without physicalization and fail only after it built a graph
containing transient resources.

Application is still the real single-threaded product frame entry and owns RHI begin/submit/present.
The repository does not yet have a render-thread packet or immutable render-domain snapshot that
could move this orchestration below the application boundary without introducing reverse ownership
or allowing render code to borrow mutable application services across threads.

## Decision

`RenderPathFactory` returns a move-only `RenderPathRuntimeContract`, not a bare
`std::unique_ptr<IRenderPath>`. The contract owns the render path and selects exactly one closed
service profile:

- `ManagedImportedFrameServices`: lifecycle-managed product path whose compiled graph must remain
  imported-resource-only.
- `ManagedPhysicalizedFrameServices`: lifecycle-managed product path with transient
  physicalization, submission tracking, abort, and retirement services.
- `LabOrTestFrameServices`: explicit isolated lab/test profile; it is not a product fallback.

The profiles are a closed `std::variant`, not independent nullable pointers or capability bits.
Typed factories constrain managed profiles at compile time and preserve service reference lifetime
by owning the concrete render path. The frame loop consumes the selected profile with `std::visit`;
it performs no RTTI discovery. After compile, `FrameGraph::RequiresTransientPhysicalization()`
rejects an imported-only or lab/test profile before execution if the graph contains physical alias
allocations.

One move-only `RenderFrameTransaction` owns the per-frame orchestration. Its explicit phase is the
source of truth for cleanup. Unsubmitted cleanup is selected by one exhaustive phase-to-cleanup
table:

| Phase | Abort active RHI frame | Abort physicalized resources | Lifecycle cleanup |
|---|---:|---:|---|
| `Created` | No | No | None |
| `PathActive` | No | No | Early abort |
| `RhiActive`, `GraphCompiled` | Yes | No | Early abort |
| `ResourcesReady` | Yes | Yes when resources exist | Early abort |
| `SubmissionPrepared` | Yes | Yes when resources exist | Prepared/no-GPU-work abort |
| `SubmissionAttemptedNoGpuWork` | No | Yes when resources exist | Prepared/no-GPU-work abort |
| submitted or terminal phases | Illegal | Illegal | Illegal |

After RHI reports a submitted outcome, the transaction never routes through unsubmitted cleanup.
Tracked submissions bind real GPU progress to physicalized resources and retire through the
lifecycle. Untrackable submission or loss of submitted-resource tracking enters terminal
device-lost ownership; it never fabricates a completion token or releases resources as if they had
not reached the GPU.

Fallible cleanup is explicit and retains the original operation error as root while appending
cleanup failures as related errors in execution order. The transaction destructor is only a safety
net: a non-terminal destruction is a programming error, logs/asserts, and may abort only an active
RHI frame through its infallible emergency seam. It does not attempt fallible lifecycle or transient
resource cleanup.

Application remains the transaction owner until a future rendering boundary provides all of:

1. an immutable render-domain frame input or snapshot that contains no borrowed mutable
   `EngineContext`/Application state;
2. an explicit render-thread or render-runtime owner for RHI begin/submit/present and shutdown;
3. a queue handoff and completion contract for simulation, window/output changes, and device loss;
4. equivalent transaction-state and failure-evidence tests on the real product entry path.

The existence of `RenderPipelineInstance` alone is not sufficient evidence to move the
transaction. Concrete pipelines continue to own render-domain pool/ledger state while the
Application transaction only coordinates their neutral services.

## Consequences

Adding a frame phase requires updating one state transition and one cleanup table instead of every
later failure branch. Production render-path service combinations are visible and validated at
creation time, and an imported-only mismatch fails before `FrameGraph::Execute()`.

The application layer keeps deliberate short-term orchestration complexity. The transaction source
is larger than the old thin driver, but resource disposition is centralized and testable. New
production profiles require an explicit variant alternative and factory, which is intentional API
friction against capability-matrix drift.

Moving the transaction into render runtime later is an architectural migration with the four gates
above, not a file move or an RF phase-number promise.

## Related standards & modules

- standards: layer-discipline, result-error-handling
- modules: application, render-core, render-runtime, render-transient-runtime, frame-graph,
  rendering-rhi
