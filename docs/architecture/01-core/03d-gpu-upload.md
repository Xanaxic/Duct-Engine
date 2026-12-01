---
id: gpu-upload
layer: 4
title: GPU Upload
status: v0
path: engine/rendering/gpu_upload/
group: renderer
cmake_targets: [duct_gpu_upload]
depends_on: [core, rendering-rhi, gpu-runtime, resource]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# GPU Upload

GPU Upload owns the CPU-resource to GPU upload-request glue used by the renderer. It does not own
GPU lifecycle, descriptor, ticket, visibility, or retirement execution; those contracts live in
`duct_gpu_runtime`.

RF-07 mesh upload consumes `MeshResource` only after the versioned resource schema has been
validated by `duct_resource`. It reads explicit vertex stream bytes, index layout, submesh ranges,
and bounds from the resource schema; it does not define the `.ductmesh` schema, guess a vertex
stride, choose fallback formats, evaluate selected pipeline/backend capability, or own GPU
residency/retirement policy.

The broader GPU resource lifecycle design remains in
[`03b-gpu-runtime.md`](03b-gpu-runtime.md). This node exists so
ArchMap can model the current `duct_gpu_upload` target without forcing the lower
L2 GPU Runtime module to depend on the L4 Resource module.

RF-10.6 boundary: core upload/readback lifecycle semantics now live in `duct_gpu_runtime`
(`gpu_runtime::UploadTicket`, `gpu_runtime::ReadbackTicket`, staging ring records, direct-write retired gate,
non-coherent visibility ranges, row/slice layout validation, and queue-family ownership-transfer
fields). `duct_gpu_upload` may use those contracts when converting CPU resources, but it must not
hide cross-pass barrier policy or publish resources without a completed upload contract. A final
copy and its first reader may share a Forward FrameGraph; residency publishes that generation
only after the corresponding submission succeeds.

Forward schedules mesh and sampled PBR texture replacements in bounded buffer spans and block
rows. The source is the selected immutable CPU resource version; only the admitted spans are
copied into the frame batch. Mesh, texture and lightmap atlas/rectangle uploads share a default
8 MiB incremental footprint allowance, including copy pitch and placement alignment. The last
complete generation remains selected until a full replacement can be bound; a canceled frame
does not consume the source cursor. Explicit startup and offline uploads still use the named
blocking entry points.
