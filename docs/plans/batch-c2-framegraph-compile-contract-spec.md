# Batch C2 — FrameGraph Compile Contract（可执行方向 spec）

> **执行前必须重新核实：** C1 完成后再执行本 spec。当前文件定义 C2 的边界与验收，
> 不是逐行实现脚本。执行者必须基于当时 `engine/rendering/frame_graph/` 和 tests 重新展开任务。

## 目标

把 FrameGraph 从“pass list + 顺序执行”推进到“可检查的 compile plan”。C2 完成后，FrameGraph
仍可以顺序执行，但必须能在 `Compile()` 阶段明确描述 pass 顺序、resource producer/consumer、access states、
attachment 关系和诊断信息。

## 非目标

- 不自动创建真实 transient textures。
- 不做 resource aliasing。
- 不生成 Vulkan barrier。
- 不做 dead-pass culling 作为默认行为。
- 不改变 render path 的外部组合方式。

## 当前 repo 事实

| 文件 | 当前事实 |
|---|---|
| `engine/rendering/frame_graph/frame_graph.h/.cpp` | `FrameGraphBuilder` 有 `CreateTexture`、`ImportBackbuffer`、`Read`、`Write`、`SetColorAttachment`；`Compile()` 只校验名称、callback 和 invalid color attachment。 |
| `tests/unit/rendering/test_frame_graph.cpp` | 已覆盖 basic compile/execute、builder mutation generation、invalid color attachment。 |
| `docs/architecture/01-core/03a-rendering-rhi.md` | 明确完整 DAG hazard model、自动 barrier 和 queue ownership 仍未完成。 |
| `docs/architecture/01-core/03h-frame-resources-sync.md` | 规定 future barrier/timeline/queue ownership 必须统一建模，不能靠 local barrier 扩散。 |

## 架构决策

### 1. CompilePlan 是显式数据结构

新增 `FrameGraphCompilePlan`，作为 `Compile()` 产物。它不持有 Vulkan 对象，只包含 backend-neutral 数据：

- pass index、name、type；
- declared reads/writes；
- attachment refs；
- resource records；
- first writer / last reader；
- validation diagnostics。

`FrameGraph::Compile()` 保持 `Result<void>`，负责构建并存储 plan。新增：

```cpp
[[nodiscard]] auto GetCompilePlan() const
    -> Result<std::reference_wrapper<const FrameGraphCompilePlan>>;
```

未成功 compile、compile 后 graph mutation、或 plan 缺失时，`GetCompilePlan()` 返回 `Err(InvalidData)`。
`Execute()` 必须通过 stored compile plan 遍历 passes，不再遍历 legacy storage。

### 2. 保留顺序执行语义，不保留双 public path

C2 不改变 pass execution order。执行顺序仍是 declaration order，但 `Execute()` 应基于 compile plan 的 pass list。
当前 `AddPass(PassDesc)` 与 builder declarations 并存，这是需要清理的 v0 分裂，不应长期兼容。

### 3. 删除 AddPass legacy path，迁移调用方

当前 `AddPass(PassDesc)` 调用点数量可控，主要在 application render paths、editor render path、
postprocess pass、integration rendering tests 和 FrameGraph unit tests 中。C2 应迁移这些调用点到单一
标准入口，然后删除 `PassDesc` / `FrameGraph::AddPass()` / `passes_` legacy storage。不要留下
“先归一，后面再删”的中间层。

标准入口固定为：

```cpp
auto& builder = graph.GetBuilder();
auto beginPass = builder.BeginPass("pass_name", PassType::Graphics, executeCallback);
if (beginPass.IsErr()) {
    return beginPass;
}
auto readResult = builder.Read(resource, state);
if (readResult.IsErr()) {
    return readResult;
}
auto writeResult = builder.Write(resource, state);
if (writeResult.IsErr()) {
    return writeResult;
}
auto attachmentResult = builder.SetColorAttachment(resource, loadOp, storeOp);
if (attachmentResult.IsErr()) {
    return attachmentResult;
}
```

`BeginPass()` 应改为 `Result<void>` 或等价 explicit-error API，至少拒绝 empty name 和 null callback。
`Read()` / `Write()` / `SetColorAttachment()` 同样返回 `Result<void>`。调用方不能忽略这些结果。

### 4. Builder mutation 不允许 silent no-op

当前 `FrameGraphBuilder::Read()`、`Write()`、`SetColorAttachment()` 在没有 active pass 时直接 return。
C2 必须把这些 API 改成 `Result<void>` 或等价显式错误模型；没有 active pass、invalid resource、
invalid attachment、或 invalid state 时返回 `Err(InvalidData)`。调用方和测试必须检查返回值，不能让
resource access declarations 被静默丢弃。

## 文件目标

| 动作 | 文件 |
|---|---|
| 创建 | `engine/rendering/frame_graph/frame_graph_compile_plan.h` |
| 创建 | `engine/rendering/frame_graph/frame_graph_compile_plan.cpp` |
| 可选创建 | `engine/rendering/frame_graph/frame_graph_resource_registry.h/.cpp` |
| 修改 | `engine/rendering/frame_graph/frame_graph.h` |
| 修改 | `engine/rendering/frame_graph/frame_graph.cpp` |
| 修改 | `engine/rendering/frame_graph/CMakeLists.txt` |
| 修改 | `engine/application/triangle_render_path.cpp` |
| 修改 | `engine/application/textured_quad_render_path.cpp` |
| 修改 | `engine/application/scene_preview_render_path.cpp` |
| 修改 | `editor-app/app/editor_render_path.cpp` |
| 修改 | `engine/rendering/postprocess/tonemap_pass.cpp` |
| 修改 | `tests/unit/rendering/test_frame_graph.cpp` |
| 修改 | `tests/integration/rendering/test_triangle_frame_graph.cpp` |
| 修改 | `tests/integration/rendering/test_textured_quad.cpp` |
| 修改 | `docs/architecture/01-core/03a-rendering-rhi.md` |
| 修改 | `docs/architecture/IMPLEMENTATION_STATUS.md` |
| 修改 | `docs/architecture/CODEBASE_REALITY.md` |

## 第一阶段验收

- `Compile()` 生成可查询 compile plan。
- `GetCompilePlan()` 在 compile 成功后返回 stored plan；未 compile 或 mutation 后返回 explicit error。
- `FrameGraph::AddPass()`、`PassDesc` 和 `passes_` legacy storage 被删除，调用方迁移到唯一标准入口。
- `FrameGraphBuilder::BeginPass()`、`Read()`、`Write()`、`SetColorAttachment()` 不再 silent no-op；无 active pass、empty pass name 或 null callback 时返回错误并有单测。
- 读写无效 resource handle 报错，并包含 pass name、resource handle、access kind。
- 未导入 backbuffer 却引用 backbuffer handle `0` 报错。
- transient texture desc 的 width/height/format 必须校验。
- 同一 pass 对同一 resource 声明冲突 access 时 fail-fast。
- compile 后 mutation 仍要求 recompile。
- `Execute()` 错误仍带 pass name。

## 废代码清理要求

- 新增 compile plan 后，`Compile()` 不得继续保留 legacy 和 builder 两套重复 validation。
- `frame_graph.cpp` 不应继续无限膨胀；compile-plan validation 应迁移到新文件。
- 删除 builder mutation 的 silent-return 代码路径；不能把“调用方顺序错误”吞掉。
- 删除“resource declared but not yet allocated”一类已经过期或含糊的注释，改成“C2 only validates declarations; allocation remains future C3/C2.5 work”。
- 删除 `PassDesc (kept simple for v0 AddPass compatibility)` 这类兼容措辞。

## 后续桥接

C2 只为后续能力铺路：

| 后续能力 | 依赖 C2 产物 |
|---|---|
| 自动 barrier | 需要 pass/resource access sequence 和 first/last use。 |
| transient allocation | 需要 resource lifetime records。 |
| aliasing | 需要 non-overlap lifetime proof 和 GPU allocator metadata。 |
| pass culling | 需要 imported outputs、side-effect pass 标记和 output reachability。 |

## 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_application duct_editor_app duct_test_frame_graph duct_test_postprocess duct_test_triangle_frame_graph duct_test_textured_quad
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_(frame_graph|postprocess|triangle_frame_graph|textured_quad)"
python -m archmap.cli check
git diff --check
```

## 执行前 stop conditions

- 如果 render paths 已经开始依赖 builder texture allocation side effects，先更新本 spec。
- 如果 C1 引入了 descriptor/frame resource owner changes that affect pass execution, 先把 C2 的 ExecuteContext
  边界重新核实。
- 如果计划引入 barrier generation，同步拆出 C2.5；不要把 barrier 写进 C2 第一阶段。
