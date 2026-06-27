---
id: render-runtime
layer: 6
title: Render Runtime
status: v0
path: engine/rendering/render_runtime/
group: renderer
cmake_targets: [duct_render_runtime]
depends_on: [core, rendering-rhi, render-core, render-pipeline-forward, scene]
depends_on_planned: [gpu-memory, pipeline-cache, descriptor-bindless]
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
contract.

Application and editor code may adapt their `EngineContext` into `RenderRuntimeContext`, but they
do not own scene shader modules, bind group layouts, scene pipelines, skybox pass construction,
tonemap composition, or scene renderer GPU caches. Those details are contained below the runtime
composition boundary in `duct_render_pipeline_forward`.

RF-06 material closure: render runtime only consumes material resources that have already passed the
current material schema and Forward pipeline capability validation. Legacy `.ductmaterial` schemas
must be migrated/cooked before runtime load; runtime composition does not provide dual-read legacy
compatibility or hidden material/texture fallback.

## 依赖

- `core`：`Result<T>`、错误码、日志、数学类型。
- `rendering-rhi`：RHI handles, backend profile and frame resource context.
- `render-core`：render setup identity, frame lifecycle snapshot/token and pipeline instance
  contexts.
- `render-pipeline-forward`：current Forward PBR / sky / tonemap scene pipeline implementation.
- `scene`：external editor camera view and scene-facing context types.

## 模块划分

| 文件 | 职责 |
|---|---|
| `render_runtime_instance.h/.cpp` | RF-05 product scene runtime composition. Creates the forward pipeline instance, forwards begin/extract/build/end calls, and exposes viewport texture/external camera controls needed by runtime/editor adapters. |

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
| Keep shader/layout/fixed-vertex details below the pipeline boundary | RF-05 still uses the traditional Vulkan geometry backend until RF-07/RF-08/RF-10, but these details remain internal to `duct_render_pipeline_forward` and do not appear in the public forward contract. |
| Keep application/editor adapters thin | They translate context and lifecycle only. Rendering-domain failures propagate as `Result<T>` and are not hidden behind clear/sample fallbacks. |
| D3D12 forward draw is explicitly unsupported until RF-11 | The runtime must return a visible error for non-Vulkan draw backends instead of falling back to another backend or a clear-only path. |
