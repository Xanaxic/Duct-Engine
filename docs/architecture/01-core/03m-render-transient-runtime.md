---
id: render-transient-runtime
layer: 6
title: Render Transient Runtime
status: v0
path: engine/rendering/render_transient_runtime/
group: renderer
cmake_targets: [duct_render_transient_runtime]
depends_on: [core, rendering-rhi, render-core, gpu-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L6: Render Transient Runtime

## 职责

`duct_render_transient_runtime` is the reusable runtime bridge between the device-free FrameGraph
physicalization plan and real RHI placed resources. It owns no product render policy and no native
allocator object. A concrete render pipeline owns an instance of `TransientResourcePool`, calls
`Physicalize()` after `FrameGraph::Compile()`, passes the returned `FrameGraphPhysicalization` into
`FrameGraph::Execute()`, and then closes the frame through explicit submit or abort.

The module exists so application/editor frame drivers never own transient pool state and never talk
directly to GPU Runtime transient ledger records. Application can pass frame-resource context and
GPU retirement tokens through neutral hooks, but the concrete render pipeline remains the pool and
ledger owner.

## 依赖

- `rendering-rhi`：backing block、placed buffer/texture、requirements query 和 GPU retirement token。
- `frame_graph`：`FrameGraphPhysicalizationPlan`、resource handles、alias barriers 和 execution
  physicalization table。
- `gpu-runtime`：runtime-only transient ledger records and leak accounting.
- `render-core`：frame lifecycle retirement observation.

## 模块划分

| 文件 | 职责 |
|---|---|
| `transient_resource_pool.h/.cpp` | Per-frame-slot pool state machine and cached RHI backing/placed resources. |
| `frame_graph_physicalize.h/.cpp` | Transactional physicalization from plan to real RHI handles, with rollback on failure. |
| `gpu_runtime_ledger_sink.h/.cpp` | Narrow ledger sink that records transient allocations in `GpuRuntime` and binds them to retirement tokens. |

## 接口

```text
FrameGraph::Compile()
  -> frame_graph::BuildPhysicalizationPlan(device, compilePlan)
  -> render_transient_runtime::Physicalize(plan, pool, device, ledgerSink, frameResource)
  -> FrameGraph::Execute(device, commandList, physicalization)
  -> SubmitPhysicalizedFrame(frameResource, gpuToken)
     or AbortPhysicalizedFrame(frameResource, completedToken)
  -> RenderFrameLifecycle observes GPU retirement
  -> TransientResourcePool returns submitted entries to cached-retired state
```

`Physicalize()` is a local transaction: newly created backing/placed resources are destroyed on
failure, while reused cached entries are restored to the pool. Successful physicalization produces
the exact buffer/texture handles consumed by `FrameGraph::Execute()` and never stores hidden mutable
state inside the graph.

## 设计决策

| 决策 | 理由 |
|---|---|
| Keep compile device-free | `FrameGraph::Compile()` still produces deterministic lifetime/barrier/alias metadata without reading device limits or allocating GPU resources. |
| Pool is owned by the concrete pipeline | Pool reuse policy is tied to the pipeline's frame lifecycle and frame-resource count. Application only drives the neutral hook and must not own render-domain transient resources. |
| Reuse key includes full placed-resource signature | Reuse requires the same resource kind, memory usage, compatibility mask, placement alignment and canonical texture/buffer descriptor. Size-only reuse is forbidden. |
| Submit and abort are explicit states | Submitted entries require a valid GPU retirement token before reuse. Abort destroys only resources created for the unsubmitted transaction and preserves reused cached entries. |
| Unsupported domains fail visibly | Acceleration-structure and scratch physicalization still require a native AS/scratch owner. Until that lands, planner/runtime paths return explicit errors instead of substituting buffers or dropping barriers. |

