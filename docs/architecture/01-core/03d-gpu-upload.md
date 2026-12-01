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
rows. Only the admitted spans are copied into the frame batch. Mesh, texture and lightmap
atlas/rectangle uploads share a default
8 MiB incremental footprint allowance, including copy pitch and placement alignment. The last
complete generation remains selected until a full replacement can be bound; a canceled frame
does not consume the source cursor. Explicit full-resource and offline uploads still use the
named blocking entry points.

When Runtime or Editor opens a scene, a published PBR texture is leased by artifact instead of
being loaded as a full CPU `TextureResource`. Application workers read the DTEX layout and rows
from one open file per request. The reader admits two jobs and reserves their row buffers against
a shared 16 MiB limit before issuing reads. A normal row band is at most 2 MiB; a larger legal
row is read alone and still counts against the 16 MiB limit. The app drains its reader before
retiring GPU resources, without stopping the shared job system.

For eligible files, Forward allocates a 2D image from the first existing mip at or below 128
pixels on both axes through the end of the file. Residency keeps the original layout and mip
numbers, maps that first source mip to physical mip zero, and publishes only after all tail
copies are submitted. A cold view reports `Loading` while its first-draw mesh or texture
dependencies remain pending. It keeps submitting graphics frames to advance the same upload
budget, even when those dependencies exceed the total ring capacity.

After activation, visible Forward materials request finer source mips from the unjittered
view's output extent and conservative UV projection. Mesh ingestion caches metres per UV
for each submesh and supported UV set; a view only reads those summaries. Primary views
merge their requests before admitting work. Thumbnails, shadow-only casters and ordinary
reflection captures cannot raise quality. Authored reflection bakes use the full material
textures held by their frozen inputs.

Residency keeps the tail and at most one candidate per file generation and texture policy.
Three submitted observations beyond the 0.25-mip upgrade margin allow finer mips; a
coarser choice needs 60 observations beyond its 0.5-mip margin. Returning to the tail
needs no allocation. The two-candidate, 128 MiB cap includes canceled images whose
submissions have not retired.

Candidates upload just the missing rows with the ordinary 8 MiB frame budget left after
scene work. Already-resident mips copy on the graphics queue with a separate 8 MiB limit.
Copies restore the old image to shader read even if the frame has no draw for it. The next
frame publishes a submitted complete candidate into the existing indexed texture slot
before taking a descriptor version. Older descriptor versions continue holding their images
until their last graphics use retires.
