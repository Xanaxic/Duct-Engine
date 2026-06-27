---
id: render-runtime
layer: 6
title: Render Runtime
status: v0
path: engine/rendering/render_runtime/
group: renderer
cmake_targets: [duct_render_runtime]
depends_on: [core, platform, rendering-rhi, gpu-resource-bridge, gpu-upload, ecs, job-system, resource, scene, camera, scene-renderer, post-processing]
depends_on_planned: [render-core, gpu-memory, pipeline-cache, descriptor-bindless]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L6: Render Runtime

## 职责

`duct_render_runtime` is the engine-layer owner for current migration rendering composition. It is
not the final pipeline runtime yet. Its current production-facing class,
`render_runtime::MigrationScenePreview`, owns the legacy scene preview shader/pipeline/sky/tonemap
and GPU cache implementation that used to live in `duct_application`.

Application and editor code may adapt their `EngineContext` into `SceneRuntimeContext`, but they do
not own scene shader modules, bind group layouts, scene pipelines, skybox pass construction, tonemap
composition, or scene renderer GPU caches. Those details stay in this module until RF-05 replaces
the migration owner with the final `IRenderPipeline` / `RenderPipelineInstance` runtime path.

## 依赖

- `core`：`Result<T>`、错误码、日志、数学类型。
- `platform`：current migration path still needs borrowed window size/swapchain context.
- `rendering-rhi`：RHI handles, command recording, swapchain import metadata, FrameGraph.
- `gpu-resource-bridge` / `gpu-upload`：current GPU upload and bridge path for scene assets.
- `ecs` / `job-system` / `scene` / `camera`：render-time ECS scheduling and camera extraction.
- `resource`：VFS, asset registry, resource registry, mesh/material/texture/environment resources.
- `scene-renderer`：scene extraction, migration draw conversion, GPU scene caches.
- `post-processing`：tonemap pass composition.

## 模块划分

| 文件 | 职责 |
|---|---|
| `migration_scene_preview.h/.cpp` | RF-02/RF-04 migration scene preview owner. Builds scene/sky/tonemap passes, owns current shader/pipeline/cache state, and exposes viewport texture/external camera controls needed by the editor adapter. |

## 接口

`SceneRuntimeContext` is a borrowed per-call service view. Callers must construct it from their real
owner state each frame and must not persist pointers taken from it beyond the callback.

```text
Application / Editor adapter
  -> SceneRuntimeContext
  -> MigrationScenePreview::Tick()
  -> MigrationScenePreview::BuildFrameGraph(SceneFrameGraphContext)
  -> MigrationScenePreview::Shutdown()
```

`SceneFrameGraphContext::frameResource` is optional for non-swapchain/editor paths but mandatory for
current-frame swapchain imports. When present, it must carry the RHI frame slot, frames-in-flight
count, and frame serial acquired by the real product frame owner.

## 设计决策

| 决策 | 理由 |
|---|---|
| Move scene preview implementation out of `duct_application` | Application remains the product lifecycle/adapter owner, not the renderer-domain owner for shaders, pipelines, sky, tonemap, or GPU caches. |
| Keep the module named migration | The implementation is a bridge from current scene renderer draw commands to RF-05 final pipeline runtime; public architecture must not treat it as the finished renderer API. |
| Keep application/editor adapters thin | They translate context and lifecycle only. Rendering-domain failures propagate as `Result<T>` and are not hidden behind clear/sample fallbacks. |
| Move the product frame driver in RF-05 | RF-02 still drives `RHIDevice::BeginFrame()`/FrameGraph/submit/present from the application facade. The final render-runtime composition must own that frame driver with `RenderPipelineInstance`, not leave submit/present ownership in `duct_application`. |
