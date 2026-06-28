---
id: render-runtime
layer: 6
title: Render Runtime
status: v0
path: engine/rendering/render_runtime/
group: renderer
cmake_targets: [duct_render_runtime]
depends_on: [core, rendering-rhi, render-core, render-pipeline-forward, scene]
depends_on_planned: [gpu-memory, descriptor-bindless]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L6: Render Runtime

## 职责

`duct_render_runtime` is the engine-layer owner for product scene rendering composition. Its
production-facing class, `render_runtime::RenderRuntimeInstance`, assembles the current forward
scene runtime and drives it through the RF-01 `IRenderPipeline` / `RenderPipelineInstance` frame
contract. The runtime creates the concrete instance through `IRenderPipeline::CreateInstance()` and
stores only the neutral `RenderPipelineInstance`; forward-specific viewport and external-camera
controls are reached through a runtime-owned explicit control interface.

Application and editor code may adapt their `EngineContext` into `RenderRuntimeContext`, but they
do not own scene shader modules, bind group layouts, scene pipelines, skybox pass construction,
tonemap composition, or typed render residency records. Forward creates/borrows the residency owner
below the runtime composition boundary, while mesh/texture/material/environment record ownership
lives in `duct_render_residency`.

RF-06 material closure: render runtime only consumes material resources that have already passed the
current material schema and Forward pipeline capability validation. Legacy `.ductmaterial` schemas
must be migrated/cooked before runtime load; runtime composition does not provide dual-read legacy
compatibility or hidden material/texture fallback.

RF-08 shader closure: `RenderRuntimeCreateDesc` does not expose raw shader directory strings as the
renderer public contract. Application/editor may resolve a configured shader package root, but before
entering render runtime they must load it into `shader::ShaderLibrary` or an equivalent shader
package service. The create desc takes the shader library as a required non-null create-only borrow;
missing package/layout data remains an explicit creation error.

## 依赖

- `core`：`Result<T>`、错误码、日志、数学类型。
- `rendering-rhi`：RHI handles, backend profile and frame resource context.
- `render-core`：render setup identity, frame lifecycle snapshot/token and pipeline instance
  contexts.
- `render-pipeline-forward`：current Forward PBR / sky / tonemap scene pipeline implementation.
- Shader package service：runtime assembly consumes a caller-supplied loaded shader library/service,
  not a raw filesystem path. The direct CMake linkage stays with the application/editor entry and
  the concrete forward pipeline target that validate and consume the service.
- `scene`：external editor camera view and scene-facing context types.

## 模块划分

| 文件 | 职责 |
|---|---|
| `render_runtime_instance.h/.cpp` | RF-05 product scene runtime composition. Requires a loaded shader service by type, creates the forward pipeline instance through `IRenderPipeline::CreateInstance()`, forwards begin/extract/build/end calls, and exposes viewport texture/external camera controls needed by runtime/editor adapters. |

## 接口

`RenderRuntimeContext` is a borrowed per-call service view. Callers must construct it from their real
owner state each frame and must not persist pointers taken from it beyond the callback.

```text
Application / Editor adapter
  -> RenderSetup / RenderFrameLifecycle
  -> RenderRuntimeInstance::BeginFrame(RenderFrameSnapshot, FrameToken)
  -> RenderRuntimeInstance::Extract(RenderFrameSnapshot, FrameContext)
  -> RenderRuntimeInstance::BuildFrameGraph(RenderFrameSnapshot, FrameContext, RenderRuntimeFrameGraphContext)
  -> RenderRuntimeInstance::EndFrame(RenderFrameSerial, submitted)
```

`RenderRuntimeFrameGraphContext::frameResource` is optional for non-swapchain/editor paths but mandatory for
current-frame swapchain imports. When present, it must carry the RHI frame slot, frames-in-flight
count, and frame serial acquired by the real product frame owner.

## 设计决策

| 决策 | 理由 |
|---|---|
| Runtime composes the forward pipeline through RF-01 contracts | Product scene rendering now enters `RenderFrameLifecycle` and `RenderPipelineInstance` instead of an app-owned or migration-only preview owner. |
| Keep shader/layout/fixed-vertex/residency details below the pipeline boundary | The traditional Vulkan geometry backend now consumes `duct_render_residency::RenderResidencyManager` as the typed GPU residency owner; fixed-vertex draw details remain internal to `duct_render_pipeline_forward` until the RF-11 backend parity work and do not appear in the public forward contract. |
| Keep application/editor adapters thin | They translate context and lifecycle only. Rendering-domain failures propagate as `Result<T>` and are not hidden behind clear/sample fallbacks. |
| Product runtime does not bootstrap sample scene by default | A missing real scene/camera/environment is a product content or policy error, not a reason to create preview mesh/light/camera behind the caller's back. |
| Environment policy is explicit | Product default is `RequireActiveEnvironment`; editor/test paths may opt into `AllowNoEnvironment`, which binds inert set=2 ABI resources only under that declared policy and records the use through `ForwardPipelineFrameDiagnostics.allowedNoEnvironmentUseCount`. |
| D3D12 forward draw is explicitly unsupported until RF-11 | The runtime must return a visible error for non-Vulkan draw backends instead of falling back to another backend or a clear-only path. |
