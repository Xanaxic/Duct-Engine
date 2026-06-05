<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch 3 — asset_importer 用 ParallelFor（首个离线真实消费者）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-05
> 上游路线图：`docs/implementation/job-system-scheduler-foundation-plan.md`（本 spec 是其 Batch 3）。
> **前置条件：Batch 1（`duct_jobs v0`）已验收通过。** 不依赖 Batch 2（工具进程自持 JobSystem）。
> 本批次目标：把 `duct_jobs` 接到一个**真实、离线、低风险**的负载上——`asset_importer` 的批处理——
> 用 `ParallelFor` 并行化，并以**顺序版 vs 并行版逐位对拍**证明正确性。这是 `duct_jobs` 的第一个真实调用者。

---

## 0. 为什么选 asset_importer

它是当前仓库里最安全的首个并行点：离线工具进程、不碰 Vulkan、不碰 ECS mutable world、
输入输出确定、结果可逐位对拍。`tools/asset_importer` 已有 `assimp_mesh_import`、`gltf_preflight`、
`texture_decode`、`material_asset_output`、`mesh_import` 等可批处理单元。

## 1. 范围

### 1.1 范围内

- `tools/asset_importer`（或 `duct_asset_importer_core`）链接 `duct_jobs`。
- 选一个**已存在的批处理循环**（多 mesh / 多 submesh / 多 texture），用 `ParallelFor` 并行化。
- CLI flag 或 env/CVar 控制 `--single-thread` vs 并行，默认并行。
- 顺序版与并行版结果逐位一致的对拍测试。

### 1.2 范围外

- ❌ 不改 `duct_jobs` 的 API（如发现 API 不够用，停下升级回 Batch 1）。
- ❌ 不并行化有隐藏共享可变状态的步骤（先只挑天然 data-parallel 的）。
- ❌ 不接 runtime/ECS/render。
- ❌ 不引入新第三方库。

---

## 2. 执行协议

### 2.1 必读

1. `AGENTS.md`
2. `docs/implementation/batch-1-duct-jobs-v0-spec.md`（`JobSystem`/`ParallelFor` API）
3. 现有代码：`tools/asset_importer/CMakeLists.txt`、`mesh_import.{h,cpp}`、`assimp_mesh_import.{h,cpp}`、
   `texture_decode.{h,cpp}`、`main.cpp`
4. 本文档

### 2.2 完成后报告：同 Batch 1 §1.2，外加"并行版与顺序版对拍结果"。

### 2.3 必须停止升级

- `duct_jobs` API 不满足需求 → 停，回 Batch 1 升级，不在工具里 hack。
- 选中的批处理步骤有隐藏共享可变状态（如共享 cache、全局计数器无同步）→ 停，换一个更干净的步骤或上报。
- 并行版与顺序版结果不一致且无法定位 → 停。

---

## 3. 关键事实（已核实）

- `duct_asset_importer_core` 是 static lib，`PUBLIC duct_core duct_resource duct_asset_database`，
  `PRIVATE assimp::assimp` + stb。`asset_importer` 可执行链接它。
- 工具是独立进程，**自持一个 `jobs::JobSystem` 实例**（在 `main.cpp` 里 Initialize/Shutdown），
  与 Application 的实例无关——所以本批次不依赖 Batch 2。
- ⚠️ **importer 当前是单输入**：`main.cpp`（约 line 457–534）每次只接受一个 `--input`/`--output`，
  调用一次 `ImportMesh(inputPath)`。**所以"多文件/多 mesh"并行点在调用层不存在**——真正可并行的是
  **单文件内部**的 submesh / 多 texture。
- ⚠️ sidecar/material 输出（`material_asset_output.cpp`）**混合了 texture decode + `AssetDatabase` 变更
  + `push_back` 累积**（约 line 247+）。这是**共享可变状态**，不能整段丢进 `ParallelFor`。

## 3.1 强制的两阶段形状（不是"随便挑个循环"）

因为可并行段与串行段交织，本批次**必须**按下面三段式改造，不得把含 DB 写/`push_back` 的循环直接并行：

```
阶段 A（串行）pre-resolve：
  - 枚举工作项（submesh / texture URI），分配稳定 index，
  - 解析路径、做 AssetId/ArtifactId 分配等任何"需要确定性顺序"的事，
  - 预分配按 index 寻址的输出槽（std::vector<Out>，resize 到 count）。

阶段 B（并行）ParallelFor(count)：
  - 每个 [begin,end) 只做纯计算：texture decode / 顶点-法线-切线处理 / 序列化到字节，
  - 结果**只写自己 index 对应的槽**，不 push_back、不碰 AssetDatabase、不写共享日志，
  - 错误写进该 index 的本地 Result/错误标志（槽里带 status）。

阶段 C（串行）merge：
  - 按 index 顺序把阶段 B 的输出落盘 / 写 manifest / 改 AssetDatabase，
  - 汇总各槽错误（任一失败 → 整体 Result::Err，确定性顺序报告）。
```

- assimp importer 对象若非线程安全，阶段 B **每分片用独立 importer 实例**（不确定就独立构造，安全优先）。
- 这样可并行的只有阶段 B，且它**结构上无共享可变状态**——这是能逐位对拍的前提。

---

## 4. 任务分解

### Task 1 — 链接 duct_jobs

- `tools/asset_importer/CMakeLists.txt`：给 `duct_asset_importer_core` 或可执行 target
  加 `duct_jobs`（放 PUBLIC 还是 PRIVATE 取决于 ParallelFor 调用在 core lib 还是 main.cpp；
  优先放调用所在的 target，能 PRIVATE 就 PRIVATE）。
- 验证：编译通过。

### Task 2 — 在 main.cpp 拥有 JobSystem

- `main.cpp` 启动时 `jobs::JobSystem js; js.Initialize({})`；退出前 `js.Shutdown()` 并检查 Result。
- 加 CLI flag：`--single-thread`（或 `--jobs=1`）→ `Initialize({.singleThread=true})`。默认并行。
- 验证：两种模式都能正常启停。

### Task 3 — 按 §3.1 两阶段形状改造（A 串行 → B 并行 → C 串行）

**不要**找"一个循环直接并行"。按 §3.1 的 A/B/C 三段实现。阶段 B（唯一并行段）选一个
**单文件内天然 data-parallel** 的纯计算，优先级：

1. **per-submesh 顶点/法线/切线处理**：单 mesh 内多 submesh 独立 → `ParallelFor(count=submeshCount, ...)`。
2. **texture decode 批**：一个 material 引用的多张贴图解码独立 → `ParallelFor(count=textureCount, ...)`。

（注：importer 是单输入，**没有**"多文件/多 mesh"这一层，别往那找。见 §3。）

阶段 B 的硬规则：

- 每个 `[begin,end)` 分片只做纯计算，**只写自己 index 对应的、阶段 A 预分配好的输出槽**，
  不 `push_back`、不碰 `AssetDatabase`、不写共享日志。
- 错误写进该 index 槽的本地 status/`Result`，阶段 C 串行汇总。
- assimp / stb 的对象若非线程安全，**每分片独立构造**（不确定就独立，安全优先）。

> ⚠️ 这是唯一有技术判断的任务。验收标准：**阶段 B 输出可按 index 独立写、无共享可变状态、
> 第三方对象线程安全或每分片独立化。** 任一不满足就换阶段 B 的对象，或把它移回阶段 A/C。

验证：见 §5。

### Task 4 — 对拍测试

- 加一个测试（`duct_add_gtest`，`LABELS unit` 或放 importer 自己的测试目录）：
  对同一组输入，分别用 `singleThread=true` 和并行跑同一批处理，**逐位比较输出**（mesh 顶点/索引/
  texture 字节）必须完全一致。
- 若没有可复用的小型测试资产，用 `tests/data/` 现有资产或构造最小确定性输入。

验证：对拍测试绿；重复 10 次稳定。

---

## 5. 验收标准（DoD）

- [ ] asset_importer 链接 `duct_jobs` 并编译通过。
- [ ] 选定批处理点用 `ParallelFor` 并行，输出按 index 写入、无共享可变状态。
- [ ] `--single-thread` 与并行模式输出**逐位一致**。
- [ ] 对拍测试绿，重复稳定。
- [ ] 多核机器上并行版用时明显短于顺序版（log 打印两者耗时，非硬性数值，但应可见加速）。
- [ ] Linux/WSL 验证通过。

## 6. 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R 'importer|jobs' --output-on-failure
# 手动对拍：跑一次默认（并行）、一次 --single-thread，diff 输出产物
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

## 7. 完成后

这是 `duct_jobs` 的第一个真实负载验证。绿了说明底座在真实工作下正确——
为 Batch 4（ECS scheduler 并行）建立信心。本批次**不**触发 ECS/render 改动，archmap 通常无需改
（除非 importer 的架构 front-matter 记录了依赖变化，那时按 §AGENTS archmap 段同步）。
