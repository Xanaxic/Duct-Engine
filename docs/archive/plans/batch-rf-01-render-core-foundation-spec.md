# Batch RF-01 — Render Core Foundation Spec

> Status: active executable spec
> Depends on: RF-00
> Scope: create `render_core` contract layer without migrating product paths yet
> Language: Chinese

## 1. 目标

建立 engine 层 `render_core`，定义 `RenderSetup`、`RenderFrameLifecycle`、output surface、pipeline contract、registry descriptor、capability negotiation、diagnostics 和 frame context 的核心类型。RF-01 只落 contract 和测试，不把 application scene path 迁过来。

完成后，RF-02 可以把真实 scene product path 接入这些 contract，而不用再临时发明生命周期或输出抽象。

## 2. 非目标

- 不创建最终 `render_runtime` composition target。
- 不迁移 `ScenePreviewRenderPath` 的 shader/pipeline/material/sky 执行细节。
- 不实现 Forward pipeline、PostChain、shader library、material schema、mesh schema。
- 不让 `render_core` 依赖 `application`、`editor-app`、`scene_renderer`、`postprocess`、`vulkan` 或 `d3d12` implementation。

## 3. 当前 repo 事实

- `duct_application` 当前依赖 `duct_rhi`、`duct_rhi_dispatch`、`duct_frame_graph`、`duct_gpu_bridge`、`duct_gpu_upload`、`duct_resource`、`duct_scene`、`duct_scene_renderer`、`duct_postprocess`。
- `docs/architecture/05-infrastructure/12-application.md` defines `Application` as current outer lifecycle owner and `app::IRenderPath` as app-level render path interface.
- `engine/rendering/rhi/**` has backend-neutral `RHIDevice`, config, adapter, resource, shader, pipeline, bind group, frame resource and device-lost contracts.
- `engine/rendering/frame_graph/**` has v0 compile plan and builder-only pass registration.
- No `engine/rendering/render_core/**` target exists before this batch.

## 4. Entry path and state machine

RF-01 creates types for this state machine; RF-02 wires it:

```text
Unconfigured
  -> Described
  -> Validating
  -> CapabilitiesNegotiated
  -> ResourcesCreated
  -> RuntimeReady
  -> ActiveFrame
  -> RuntimeReady
  -> ShuttingDown
  -> Destroyed
```

Frame lifecycle state machine:

```text
Idle
  -> FrameBeginning
  -> OutputsAcquired
  -> GraphBuilding
  -> Submitted
  -> Presenting
  -> Retiring
  -> Idle

Any active state -> Aborting -> Retiring -> Idle
Any state -> DeviceLost -> RecreateRequired or Destroyed
```

Hard invariants:

- A frame that reached `ActiveFrame` must end through submit/present or explicit abort, never both.
- Swapchain outputs cannot reuse stale extent after out-of-date/resize.
- Viewport texture extent latency must be explicit policy, not hidden app call order.
- Device-lost must be visible in diagnostics and prevent further draw submission.

## 5. File targets

Create:

- `engine/rendering/render_core/render_ids.h`
- `engine/rendering/render_core/render_setup.h`
- `engine/rendering/render_core/render_setup.cpp`
- `engine/rendering/render_core/render_pipeline.h`
- `engine/rendering/render_core/render_runtime_contract.h`
- `engine/rendering/render_core/render_registry.h`
- `engine/rendering/render_core/render_registry.cpp`
- `engine/rendering/render_core/render_capabilities.h`
- `engine/rendering/render_core/render_diagnostics.h`
- `engine/rendering/render_core/render_frame_lifecycle.h`
- `engine/rendering/render_core/render_frame_lifecycle.cpp`
- `engine/rendering/render_core/render_output_surface.h`
- `engine/rendering/render_core/frame_context.h`
- `engine/rendering/render_core/frame_context.cpp`
- `engine/rendering/render_core/CMakeLists.txt`

Update:

- `engine/rendering/CMakeLists.txt`
- `tools/check_include_boundaries.py` if a new layer boundary must be encoded
- `tests/unit/rendering/CMakeLists.txt` or a new registered `tests/unit/rendering/render_core/CMakeLists.txt`
- relevant architecture docs if target/front-matter changes

## 6. Public contracts to define

Define stable IDs as explicit types, not raw strings:

- `RenderPipelineId`
- `RenderOutputId`
- `RenderSurfaceId`
- `RenderViewportId`
- `RenderFrameSerial`
- `RenderFrameSlot`
- `FrameToken`
- `OwnerThreadToken`
- `RenderRegistryEntryId` if needed

Define descriptors:

- `RenderSetupDesc`
- `RenderOutputSetDesc`
- `RenderOutputDesc`
- `RenderFrameKind`
- `RenderFrameParticipant`
- `RenderFrameSnapshot`
- `FramePacingPolicy`
- `FramesInFlightConfig`
- `FrameBackPressurePolicy`
- `OwnerThreadAccessPolicy`
- `RenderFrameBeginDesc`
- `RenderFrameAbortReason`
- `RenderOutputKind`
- `RenderViewDesc`
- `RenderViewArrayDesc`
- `RenderCapabilityRequest`
- `RenderCapabilityReport`
- `RenderDiagnostics`
- `RenderFrameDiagnostics`
- `RenderRegistryDescriptor`

`RenderFrameKind` must cover at least:

- `Scene`
- `UiOnly`
- `SceneWithUiComposite`
- `OffscreenCapture`

`SceneWithUiComposite` must explicitly model:

- `UiLayoutPhase`
- `SceneViewportPhase`
- `UiDrawPhase`

Do not collapse ImGui layout and draw into one opaque pass; RF-02 depends on the layout phase resolving viewport texture extent before scene render-to-texture.

Main-to-render handoff must be explicit from RF-01:

- `RenderFrameSnapshot` carries the immutable per-frame camera/view, visible scene snapshot handle, render settings, time/interpolation alpha, output set and debug flags consumed by render extraction/build.
- `FrameToken` is minted by `RenderFrameLifecycle` at begin/acquire time and is the only product-path way to access frame slot, frame serial and per-output frame resource identity.
- `FrameToken` is valid only from begin/acquire through submit or abort; retaining it across frames or using it after abort/retire must fail.
- `OwnerThreadAccessPolicy` / `OwnerThreadToken` define current single-thread ownership as one valid execution strategy while leaving room for a future render thread. Render code must not read mutable app/editor/scene state outside the snapshot.
- `FramesInFlightConfig` and `FrameBackPressurePolicy` define max frames in flight, CPU submit lead, frame slot reuse and GPU fence retirement. Infinite CPU queueing and unsafe frame-resource reuse are invalid states.
- `FramePacingPolicy` describes present pacing / frame latency / interpolation input ownership without letting app/editor query raw RHI frame-resource context directly.

`RenderOutputSetDesc` / viewport output policy must distinguish:

- `SameFrameLayoutResolved`: this frame's UI layout extent drives this frame's scene viewport texture.
- `OneFrameLatencyViewport`: editor viewport texture only, requires a previously valid nonzero extent and pending-resize diagnostics; never valid for swapchain/runtime/offscreen stale extent.

`RenderOutputKind` must include at least `Swapchain`, `ViewportTexture`, `Offscreen`, `Capture` and `XRViewArray`. RF-01 does not implement XR rendering, but the output/view contract must already reserve:

- view count
- per-view camera/view/projection descriptors
- multiview capability negotiation fields
- validation that non-XR paths cannot accidentally treat an XR view array as a single swapchain/viewport output

`RenderRegistryDescriptor` must be plugin-aware from RF-01: it carries descriptor version, extension domain, declaring module/plugin id, capability requirements and lifecycle compatibility. RF-17 may extend this contract, but must not need to replace the registry shape.

Define pipeline contract:

- `IRenderPipeline`
- `RenderPipelineInstance`
- `RenderPipelineCreateContext`
- `RenderExtractContext`
- `RenderGraphBuildContext`
- `RenderFrameBeginContext`
- `RenderFrameEndContext`

All fallible creation/validation functions return `duct::Result<T>` or `Result<void>`.

## 7. Dependency constraints

`duct_render_core` may depend on:

- `duct_core`
- `duct_rhi`
- `duct_frame_graph` only for public frame graph handles/context where unavoidable

`duct_render_core` must not depend on:

- `duct_application`
- `duct_editor_app`
- `duct_scene`
- `duct_scene_renderer`
- `duct_postprocess`
- `duct_gpu_upload`
- `duct_rhi_vulkan`
- `duct_rhi_d3d12`

## 8. Tests

Add unit coverage for:

- invalid `RenderSetupDesc` rejects missing pipeline id, missing output set, invalid extent, invalid format, impossible resize policy.
- capability negotiation distinguishes required vs optional features and records downgrade diagnostics.
- lifecycle rejects submit without begin, present without submit, double submit, double abort, submit-after-abort, build graph before outputs acquired.
- device-lost state blocks new frame and records diagnostics.
- registry rejects duplicate ids and incompatible descriptor versions.
- registry records declaring module/plugin identity and rejects incompatible plugin-aware descriptors.
- `FrameContext` rejects undeclared resource access.
- editor composite frame ordering is `UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase`.
- viewport extent policy accepts `SameFrameLayoutResolved` and rejects invalid `OneFrameLatencyViewport` use for swapchain/runtime/offscreen output.
- `XRViewArray` output descriptors validate view count, per-view camera descriptors and multiview capability negotiation without enabling XR execution.
- `FrameToken` exposes frame slot/serial/resource identity only while lifecycle is active and rejects use after submit, abort or retire.
- `RenderFrameSnapshot` is immutable after handoff; render extraction/build cannot read mutable app/editor state through side channels.
- frames-in-flight back-pressure rejects unsafe slot reuse before GPU fence retirement.
- owner-thread access policy rejects frame lifecycle mutation from the wrong owner token.

Suggested target:

```text
duct_test_render_core
```

### 8.1 Implementation order

1. Create `duct_render_core` target and add it to `engine/rendering/CMakeLists.txt`.
2. Add stable id and descriptor headers first, with self-contained public includes.
3. Add `RenderSetup` validation and diagnostics without touching application wiring.
4. Add `RenderFrameLifecycle` state machine and tests before adding pipeline abstractions that consume it.
5. Add `IRenderPipeline` / `RenderPipelineInstance` interfaces.
6. Add `RenderFrameSnapshot`, `FrameToken`, `FramePacingPolicy`, owner-thread access and frames-in-flight back-pressure contracts before RF-02 consumes them.
7. Add render registry descriptors and duplicate/version validation.
8. Add `FrameContext` placeholders needed by RF-03.
9. Add tests and architecture docs/front-matter updates.

### 8.2 Error handling

- All validation and creation APIs return `duct::Result<T>` / `Result<void>`.
- Invalid lifecycle transitions return explicit errors with current state, requested transition, and frame serial/slot where available.
- Invalid or expired `FrameToken` use returns explicit lifecycle errors; it never silently returns a default frame resource context.
- Owner-thread violations and frames-in-flight back-pressure failures are visible diagnostics.
- Capability downgrade is recorded in diagnostics; required capability miss fails setup.
- Registry duplicates and descriptor version mismatches fail visibly.
- No API silently creates default output, default pipeline, default backend, or default feature profile.

## 9. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_render_core
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_render_core$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_core$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 10. Acceptance criteria

- `duct_render_core` exists as a real CMake target and builds.
- Public headers are self-contained and use `duct::render` namespace.
- `render_core` owns contract types only; no scene renderer, shader path, material schema, or app loop details leak in.
- Lifecycle invalid states are tested.
- Main-to-render handoff is represented by immutable `RenderFrameSnapshot`, valid-lifetime `FrameToken`, owner-thread access policy and frames-in-flight back-pressure tests.
- Output/view contract includes `XRViewArray` seam with view count, per-view camera descriptors and capability negotiation fields, even though XR execution remains future work.
- Capability negotiation produces explicit diagnostics, not silent fallback.
- Architecture docs and generated archmap outputs are in sync if target metadata changes.

## 11. Stop conditions

- If `render_core` needs to include `application` or `editor-app`, stop and redesign the boundary.
- If lifecycle cannot express editor composite frame without side-channel state, stop and refine `RenderOutputSet` / UI phase policy.
- If capability negotiation needs Vulkan-only types in public descriptors, stop and repair RHI abstraction first.
