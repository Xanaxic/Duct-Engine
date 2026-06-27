---
id: render-pipeline-forward
layer: 6
title: Forward Render Pipeline
status: v0
path: engine/rendering/pipelines/forward/
group: renderer
cmake_targets: [duct_render_pipeline_forward]
depends_on: [core, platform, rendering-rhi, render-core, scene-renderer, render-assets, post-processing, scene, camera, gpu-resource-bridge, gpu-upload, ecs, job-system, resource]
depends_on_planned: [gpu-memory, pipeline-cache, descriptor-bindless]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L6: Forward Render Pipeline

## 职责

`duct_render_pipeline_forward` owns the current product Forward PBR scene pipeline. It implements
the RF-01 `IRenderPipeline` / `RenderPipelineInstance` frame contract and consumes
`SceneRenderer::GetRenderItemBatch()` / `GetVisibilitySet()` as the public scene extraction input.

The module still contains a `TraditionalGeometryBackend` bridge for the existing Vulkan shader,
manual bind group layout, fixed vertex format and indexed draw path. That bridge is internal to the
forward pipeline and is not a public pipeline contract. It exists only until RF-07/RF-08/RF-10 move
mesh/material/shader binding to final render-asset and pipeline-cache contracts.

RF-06 material capability boundary: the current Forward pipeline explicitly supports only the
current `StandardPBR` material schema. `render_assets/material` owns the StandardPBR color-space,
explicit fallback resource, and Forward capability validation policy. Material validation happens
before GPU material upload; unknown schema/model, alpha mask/blend, double-sided rendering, or
mismatched texture slot policy fail visibly. Optional null texture slots use the StandardPBR explicit
fallback policy, but non-null missing/corrupt material or texture references are hard errors rather
than cache-owned fallback.

## 依赖

- `render-core`：pipeline id, instance lifecycle contexts, frame context and render frame snapshot.
- `scene-renderer`：`RenderItemBatch` / `VisibilitySet` extraction. The migration draw-command
  accessor remains for legacy tests/metrics, not as this pipeline's input.
- `post-processing`：tonemap pass creation and execution.
- `rendering-rhi` / `frame_graph`：resources, backend profile, frame graph import/pass recording and
  command submission contracts.
- `platform`：current traditional backend still needs borrowed window/swapchain extent access for
  swapchain output.
- `gpu-resource-bridge` / `gpu-upload` / `resource`：current GPU mesh/material/texture/environment
  residency path used by the traditional backend.
- `ecs` / `job-system` / `scene` / `camera`：render-time extraction scheduling and camera source
  selection.

## 模块划分

| 文件 | 职责 |
|---|---|
| `forward_render_pipeline.h` | Public forward pipeline id and `IRenderPipeline` implementation. It does not expose shader paths, descriptor layouts, fixed vertex strides or backend descriptor-set assumptions. |
| `forward_render_pipeline_internal.h/.cpp` | Runtime-only assembly of `ForwardRenderPipelineInstance` and validation of backend support/resources. |
| `traditional_geometry_backend.h/.cpp` | Internal RF-05 bridge for the existing Vulkan Forward PBR / sky / tonemap execution path. |

## 接口

```text
RenderRuntimeInstance
  -> ForwardRenderPipelineInstance::BeginFrame()
  -> ForwardRenderPipelineInstance::Extract()
       -> SceneRenderer::OnUpdate()
       -> RenderItemBatch / VisibilitySet
       -> TraditionalGeometryBackend internal draw conversion
  -> ForwardRenderPipelineInstance::BuildGraph()
       -> scene opaque / sky / tonemap / final output slots
  -> ForwardRenderPipelineInstance::EndFrame()
```

The public forward contract is the pipeline id plus the neutral `RenderPipelineInstance` lifecycle.
The runtime-only assembly header carries the temporary shader directory required by the internal
traditional backend. Product application/editor code must not include that internal header.

## 设计决策

| 决策 | 理由 |
|---|---|
| Consume `RenderItemBatch` instead of public `DrawCommand` | RF-05 moves product rendering onto the RF-04 scene extraction contract; draw commands remain a backend-local migration result. |
| Keep the traditional backend internal | Current PBR/IBL/tonemap code can keep running while RF-07/RF-08/RF-10 replace mesh, material and shader binding contracts. |
| Reject unsupported draw backends explicitly | D3D12 remains clear-present only until RF-11; forward draw must return an explicit unsupported error. |
| Declare material model support explicitly | RF-06 prevents shader path strings or GPU cache defaults from becoming the material model support contract; the pipeline supports current StandardPBR only until later RF batches add more models. |
