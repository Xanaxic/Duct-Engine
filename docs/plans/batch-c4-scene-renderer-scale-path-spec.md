# Batch C4 — Scene Renderer Scale Path（可执行方向 spec）

> **执行前必须重新核实：** C4 依赖 C1 的 descriptor capacity work。C2/C3 不一定要完全完成，
> 但如果执行时改动 draw submission、render target allocation 或 resource lifetime，必须先重读对应 C2/C3 spec。

## 目标

为 SceneRenderer 建立可渐进扩展的规模化路径：先增加 metrics 和 draw/material batching 接缝，再决定
instancing、GPU culling、LOD 的具体实现。C4 不追求一次性 GPU-driven renderer，而是避免当前逐实体路径
继续无边界增长。

## 非目标

- 不创建 Scene-owned `VisibilityState` 或 `SelectedLOD`。
- 不实现 GPU culling / mesh shader path。
- 不实现 full bindless material system。
- 不改 Resource 持久身份或 material asset format。
- 不把 renderer culling 状态写成持久 scene serialization 数据。

## 当前 repo 事实

| 文件 | 当前事实 |
|---|---|
| `engine/rendering/scene_renderer/scene_renderer.cpp` | 逐实体 `ForEachEntityWith<MeshRenderer, LocalToWorld>`，逐 submesh 生成 `DrawCommand`。 |
| `engine/rendering/scene_renderer/draw_command.h` | 当前 draw command 含 vertex/index buffer、model matrix、material descriptor set 和 material factors。 |
| `engine/rendering/scene_renderer/gpu_material_cache.cpp` | 每 material entry 创建 UBO 和 descriptor set；descriptor 容量依赖 C1。 |
| `engine/rendering/scene_renderer/culling_system.cpp` | CPU AABB culling 已有，写 renderer-owned transient `RenderVisibility` / `CullingFrameState`。 |
| `docs/architecture/01-core/03c-rendering-scene.md` | 明确 GPU-driven、LOD、VisibilityState 多为长期目标；当前 only renderer-owned transient culling state。 |

## 架构决策

### 1. 先 metrics；batching 必须被消费，否则不落地

新增 renderer scale metrics，先量化 draw command 数、visible entities、culled entities、material entries、
descriptor sets、fallback material use。没有 metrics 就直接做 GPU culling/instancing，容易优化错方向。
`DrawBatch` 不得作为未被渲染路径消费的旁路数据存在；如果 C4.0 只做 metrics，就不要新建 batch 文件。
如果新增 `DrawBatch`，同一批次必须让提交路径或至少 SceneRenderer public output 以 batch 为主。

### 2. Batching 是 renderer-owned，不污染 Scene

新增 `DrawBatch` 或等价结构，按 pipeline/material/mesh buffer/submesh key 聚合 draw work。这个 key 使用 runtime
RHI handles 和 resource handles，只在本帧有效，不进入 SceneSerializer 或 Resource persistent identity。

### 3. Instancing 是后续能力，不在第一刀强行实现

第一阶段可以把 draw commands 排序/分组，并保持最终 draw 行为不变。真正 instance buffer、`DrawIndexed`
instanceCount、per-instance data layout 可以作为 C4.1。

### 4. Culling 保持 renderer-owned transient

`RenderVisibility` 与 `CullingFrameState` 继续表达本帧 renderer culling 结果。不要把 future LOD 或 scene spatial tree
提前塞进 Scene module。

## 文件目标

| 动作 | 文件 |
|---|---|
| 创建 | `engine/rendering/scene_renderer/render_metrics.h/.cpp` |
| 可选创建 | `engine/rendering/scene_renderer/draw_batch.h/.cpp`（只有当同批次替换输出/消费路径时创建） |
| 修改 | `engine/rendering/scene_renderer/scene_renderer.h/.cpp` |
| 修改 | `engine/rendering/scene_renderer/CMakeLists.txt` |
| 修改 | `tests/unit/rendering/test_scene_renderer.cpp` |
| 可选修改 | `tests/unit/rendering/test_scene_renderer_visibility.cpp` |
| 修改 | `docs/architecture/01-core/03c-rendering-scene.md` |
| 修改 | `docs/architecture/IMPLEMENTATION_STATUS.md` |
| 修改 | `docs/architecture/CODEBASE_REALITY.md` |

## 第一阶段验收

- `SceneRenderer` exposes read-only frame metrics after `OnUpdate()`.
- Metrics distinguish skipped null mesh, missing optional material fallback, hard GPU/resource error, generated draw commands, visible/culled counts.
- Metrics-only stage does not create unused draw batching data.
- C4.0 tests cover metrics for visible entities, culled entities, generated draw commands, fallback material use, and hard GPU/resource errors.
- If draw batching is included in C4.1, `SceneRenderer` public output or render submission path uses the batch data as the primary path, and tests cover stable grouping by material descriptor set and mesh buffers.
- No persistent scene/component/serialization contract is added.

## 废代码清理要求

- 如果 `SceneRenderer::OnUpdate()` grows further, move grouping/metrics helpers into new files in same batch.
- Remove stale comments that describe renderer as already GPU-driven when touched sections only implement CPU draw command collection.
- 不保留“build batches but still execute commands individually”的旁路结构；这会制造废代码。

## 后续分批建议

| 子批次 | 内容 |
|---|---|
| C4.0 | Metrics only, no output behavior change. |
| C4.1 | Replace draw-command output/submission with draw batches, then add CPU instanced draw submission for identical mesh/material groups. |
| C4.2 | Material descriptor pressure reduction, coordinated with bindless/reflection roadmap. |
| C4.3 | GPU culling plan after FrameGraph barrier/allocator path is ready. |
| C4.4 | LOD/Scene-owned visibility only after Scene spatial ownership is designed. |

## 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_scene_renderer_unit duct_test_scene_renderer_visibility duct_test_gpu_material_cache
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_(scene_renderer_unit|scene_renderer_visibility|gpu_material_cache)"
python -m archmap.cli check
git diff --check
```

## 执行前 stop conditions

- If descriptor allocation has regressed below C1 bounded growable pools, do C1 repair first.
- If render path already changed to consume FrameGraph compile plan, revalidate draw submission and pass ownership.
- If proposed batching requires persistent material IDs, stop and design Resource/Material identity contract instead of using runtime handles as persistent keys.
