# Strict GPU Gate 可信度与产品 E2E 加固计划

> 记录日期：2026-07-24
>
> 文档性质：活跃 remediation 计划；完成或废弃后移入 `docs/archive/`
>
> 当前状态：**SGG-1--SGG-5 已完成本地实现与验证；SGG-5 等待最终 HEAD 的远程 run 绑定；
> SGG-6 延期**
>
> 关联台账：`docs/plans/editor-startup-multi-window-pr1-remediation-plan.md`
>
> 关联提交：`14da6df7`（SGG-1）、`30aa0dff`（SGG-2）、`945d0e8e`（SGG-3）、
> `a372bf4a`（SGG-4）、`a2b5b74`（SGG-5）

## 1. 目的与边界

PR #1 台账中的原 #7 只处理 strict GPU manifest 漏掉 startup handoff 与双 backend hidden
multi-target targets 的覆盖缺口。该项的 roster 与 classifier 修复已经提交，但新鲜 GitHub
self-hosted GPU run 仍是独立的远程验证要求。

在修复原 #7 时，进一步核实出本文件记录的 GPU gate 可信度、validation、failure evidence 与
Editor 产品 E2E 缺口。SGG-1--SGG-5 已按独立提交完成；SGG-6 仍是 Editor 重做后需要单独设计和
验收的产品层工作，不能被 foundation/lab 覆盖替代。

本文件负责：

- 固化问题、影响、真实边界与禁止采用的捷径；
- 将大改拆成可独立实现、验证和回滚的批次；
- 保存各项修复的边界、提交和验证证据；
- 明确本地实现、远程 CI 与 Editor 产品 E2E 是三个不同证据层级。

本文是 remediation 台账，不是代码存在性的替代证明。结论仍须由对应提交、测试输出与新鲜 CI
run 共同支持。

## 2. 当前可声明与不可声明的覆盖

当前本地 strict gate 可以声明：

> startup/Application、hidden multi-target foundation、双 backend rendering integration 与 lab
> contract 已进入 required target roster；环境缺失保留为结构化 skip 并被 strict 模式拒绝；required
> validation workload 必须证明设施实际激活、teardown 后报告 finalized 且 clean；失败证据按
> invocation、manifest target 和精确 CTest case 隔离。

当前不能声明：

- 正式 `duct_editor.exe` Workspace 产品 GPU E2E 已被 CI 覆盖；
- hidden multi-target foundation 测试等价于 Editor detached/multi-viewport 产品 E2E。
- 最终远程分支 HEAD 已通过 GitHub self-hosted GPU gate，直到 push 后的新鲜 run 被绑定。

### 2.1 本地最终验证快照（2026-07-24）

- `debug-vcpkg-gpu-assets` 重新配置后，manifest 声明的 24 个 required targets 已按最终 Vulkan/D3D12
  device 拆分源码重新生成；
- strict runner 完成 72/72 个精确 CTest cases，0 skip、0 failure，watchdog exit 0；当前 invocation
  evidence 为 `build/debug-vcpkg-gpu/gpu-rendering-artifacts/invocations/20260724T140303Z-76067f7a`；
- failure-evidence C++ helper 3/3，通过；`python -m pytest tools/tests tools/build_test/tests -q`
  为 184/184；
- ArchMap current/generated checks、ArchMap tests 9/9、include boundary、build graph audit、test topology、
  clang-format dry-run 与 `git diff --check` 均通过。

这些是当前 Windows 本机证据，不替代最终 HEAD 的 GitHub self-hosted runner 结果。

## 3. 问题总览

| ID | 问题 | 级别 | 当前状态 | 计划批次 |
|---|---|---:|---|---|
| SGG-1 | 旧 GPU helper 将环境缺失压平成返回 `0`，GTest XML 记录为真通过 | P1 | 已修复并本地验证 | `14da6df7` |
| SGG-2 | Vulkan 请求 validation 但 layer/messenger 缺失时只 warning 并继续 | P1 | 已修复并本地验证 | `30aa0dff` |
| SGG-3 | 多个 D3D12 manifest workload 关闭 validation，不能证明 validation-clean | P1 | 已修复并本地验证 | `945d0e8e` |
| SGG-4 | failure artifact 覆盖不完整，且当前检查可被旧文件或其他 target 文件满足 | P2 | 已修复并本地验证 | `a372bf4a` |
| SGG-5 | application GPU tests 与 shared rendering helpers 未正确路由 strict GPU gate | P1 | 已修复并本地验证；待最终远程 run | `a2b5b74` |
| SGG-6 | startup handoff 测试不是正式 Editor Workspace 产品 GPU E2E | 覆盖层级缺口 | 待规划（延期） | G7A、G7B；G7C 后置 |

## 4. 详细问题记录

### SGG-1. 旧 GPU target 的环境缺失会被记录成真通过

- **严重级别**：P1
- **当前状态**：已修复并本地验证（`14da6df7`）
- **主要位置**：
  - `tests/integration/rendering/test_triangle_frame_graph.cpp`
  - `tests/integration/rendering/test_gpu_mesh_upload.cpp`
  - `tests/integration/rendering/test_textured_quad.cpp`
  - `tests/integration/rendering/test_textured_material_draw.cpp`
  - `tests/integration/rendering/test_scene_renderer.cpp`
  - `tests/integration/rendering/test_scene_renderer_e2e.cpp`
  - `tests/integration/rendering/test_gpu_real_model_e2e.cpp`
  - `tests/shared/rendering/gpu_test_helpers.h`
- **证据**：多个 `Run...()` helper 在缺少 display、Vulkan/GPU、presentation support 或真实模型
  资产时返回 `0`；外层 GTest 只执行 `EXPECT_EQ(Run...(), 0)`。因此 CTest 返回码为 0，XML 中
  `tests > 0`、`skipped = 0`、`failures = 0`。
- **影响**：strict runner 只能按结构化 CTest/GTest 结果判定，无法区分“真实执行成功”与“helper
  把环境缺失当成功”。required target 即使没有执行有效 GPU workload 也可能变绿。
- **修复方向**：
  - 测试层显式区分 `Pass`、`Skip`、`Fail`；已有 `GpuWindowSetupStatus::Ready/Skip/Fail`
    的路径必须保留语义并向上传递。
  - 环境或可选测试资产缺失转换成真正的 `GTEST_SKIP()`。
  - 初始化到一半失败、资源创建失败、渲染结果错误继续作为真实 failure。
  - 如需共用 outcome，只放在 `tests/shared/rendering/`，不得为测试 skip 语义污染生产 RHI API。
  - `test_gpu_real_model_e2e.cpp` 同时服务多个物理 target，修复时必须覆盖 Vulkan real-model、
    forward golden 与 D3D12 real-model 三条注册路径。
- **禁止捷径**：
  - 不允许让 runner 解析 stdout 中的 `[SKIP]` 文本；
  - 不允许把全部非零结果粗暴改成 skip；
  - 不允许放宽 `--strict-no-skips`。
- **完成标准**：探索性执行中前置条件缺失表现为结构化 skip；strict 模式确定性拒绝该 skip；真实
  GPU 环境下 workload 实际执行；功能错误仍为 failure。
- **实现与证据**：
  - shared helper 统一返回 `GpuTestOutcome::Passed/Skipped/Failed`，GTest 入口把前置条件缺失转换为
    `GTEST_SKIP()`，不再把缺环境压成返回 `0`；
  - runner 回归覆盖 required case 的结构化 skip，并在 `--strict-no-skips` 下 fail-closed；
  - 本机 strict manifest 全量执行时没有 skip、zero-test 或 false-pass。

### SGG-2. Vulkan validation 请求不是可验证的强合同

- **严重级别**：P1
- **当前状态**：已修复并本地验证（`30aa0dff`）
- **主要位置**：
  - `engine/rendering/rhi/rhi_config.h`
  - `engine/rendering/rhi/rhi_device.h`
  - `engine/rendering/rhi/rhi_gpu_diagnostics.h`
  - `engine/rendering/vulkan/vk_instance.cpp`
  - `engine/rendering/vulkan/vk_debug.cpp`
- **证据**：请求 validation 时，`VK_LAYER_KHRONOS_validation` 缼失只记录 warning；debug-utils
  extension 或 persistent debug messenger 的激活也没有形成 strict gate 可读取的结构化证明。
  当前 callback 主要写日志，没有有界 collector、激活状态、message counts、overflow 状态或 teardown
  后 finalized snapshot。
- **影响**：配置和测试名称可能暗示 validation 已启用，但 host 实际可以无 validation 执行并变绿。
- **修复方向**：
  - 将 validation 从单一 bool 收敛为明确策略：`Disabled`、`Optional`、`Required`（最终命名在 G2
    实施前依当前代码规范确认）。
  - `Required` 模式必须 fail-closed：validation layer、debug-utils 与 persistent messenger 任一必要
    条件缺失都使创建失败。
  - 建立 backend-neutral、只读 validation diagnostics report，至少包含请求策略、实际激活设施、
    warning/error/corruption/dropped 数量、有界消息、overflow 与 finalized 状态。
  - collector 生命周期覆盖 instance/device 创建、正常 workload、资源销毁与 teardown。
  - `enableDebugLabels` 与 validation 保持独立；validation 状态不进入 `RHIFeatureProfile`，因为它是
    诊断运行态而不是物理 GPU capability。
- **禁止捷径**：
  - 不能仅检查配置中的 `enableValidation=true`；
  - 不能用“certification target 通过”替代每个 validation-required workload 自己的报告；
  - 未实现并验证 GPU-assisted validation 前，文档不得声称它已覆盖。
- **完成标准**：Required 请求与实际 activation 一致；缺必要设施必失败；strict gate 能读取 teardown
  后的结构化报告并拒绝不完整、溢出或非 clean 状态。
- **实现与证据**：
  - `RHIValidationPolicy::Disabled/Optional/Required` 替代 bool，`Required` 对 Vulkan validation
    layer、debug-utils 与 persistent debug messenger fail-closed；
  - `RHIDevice::GetValidationDiagnostics()` 返回可跨 device teardown 保留的只读 handle，报告记录
    active facilities、warning/error/corruption/dropped、bounded messages、overflow 与 finalized；
  - required test guard 在 teardown 后拒绝未 finalized、设施不完整、overflow、dropped 或非 clean
    报告；Vulkan validation 单元测试和 strict GPU workload 已通过。

### SGG-3. D3D12 manifest workload 未形成 validation-clean 证据

- **严重级别**：P1
- **当前状态**：已修复并本地验证（`945d0e8e`）
- **主要位置**：
  - `tests/integration/application/test_application_startup_handoff_gpu.cpp`
  - `tests/integration/rendering/test_d3d12_clear.cpp`
  - `tests/integration/rendering/test_d3d12_resource_draw_integration.cpp`
  - `tests/integration/rendering/test_d3d12_frame_graph_barriers.cpp`
  - `tests/integration/rendering/test_gpu_real_model_e2e.cpp`
  - `engine/rendering/d3d12/d3d12_debug.cpp`
- **证据**：多个 manifest-required D3D12 workload 显式或实际以 validation disabled 运行。现有 backend
  能启用 debug layer 并配置 `ID3D12InfoQueue`，但 GPU-based validation 不可用时只 warning，InfoQueue
  未形成正常 workload 完成后的持久 structured snapshot，DXGI teardown cleanliness 和 dropped messages
  也未成为 gate 合同。
- **影响**：这些测试可以证明功能路径执行，但不能作为 D3D12 validation-clean 证据。
- **修复方向**：
  - 复用 SGG-2 的 backend-neutral report，并记录 debug layer、InfoQueue、按政策要求的 GPU-based
    validation，以及确实声明覆盖时的 DXGI diagnostics。
  - D3D12 validation policy 是进程全局合同；adapter enumeration 与 device creation 必须使用一致策略。
  - strict workloads 使用共享 test-only required policy，不能继续散落手写 bool。
  - workload 完成后等待 GPU idle、释放 workload 资源、读取 InfoQueue、完成 device teardown，并在需要时
    检查 DXGI live objects，最后输出 finalized report。
- **禁止捷径**：
  - 同一测试进程不得混用冲突的 D3D12 validation policy；需要不同策略时拆 executable。
  - GPU-based validation 若只是 optional，不得对外宣称 required/fully covered。
  - 不添加宽泛 message allowlist；任何例外必须有编号、原因和回归依据。
- **完成标准**：manifest 标为 D3D12 validation-required 的每个 case 都证明实际 activation、finalized
  diagnostics、零 warning/error/corruption/dropped，并且 policy 在首次 native probe 前已锁定。
- **实现与证据**：
  - D3D12 policy 在 adapter/native probe 前锁定；冲突的进程内切换显式失败；
  - required workload 统一使用共享 guard，实际要求 debug layer、InfoQueue 与 DXGI diagnostics，
    teardown 后收集并检查 finalized report；
  - GPU-based validation 的激活状态会记录，但当前不把它冒充 required baseline，也不宣称已完成
    GPU-assisted validation 覆盖；
  - D3D12 strict workloads 在本机真实 D3D12 adapter 上以 required policy 通过。

### SGG-4. failure artifact 合同归属过宽且生产能力不足

- **严重级别**：P2
- **当前状态**：已修复并本地验证（`a372bf4a`）
- **主要位置**：
  - `tools/ci/rendering_gpu_gate_manifest.json`
  - `tools/ci/run_gpu_rendering_gate.py`
  - `tools/tests/test_ci_gpu_rendering_gate.py`
  - `.github/workflows/ci.yml`
- **证据**：当前只有部分 target 声明 `artifactsOnFailure`；runner 只检查共享 artifact 根下
  `actual/`、`diff/`、`metadata/` 是否存在任意文件。目录未按 invocation、target 和精确 CTest case
  隔离，旧文件或另一测试产生的文件理论上可以满足当前失败 case。部分 golden target 主要做内存断言，
  尚未生产 manifest 名称暗示的完整 actual/diff/metadata。
- **影响**：通常不会把失败 job 变绿，但会让“失败证据完整且属于当前 case”的判断失真。
- **修复方向**：分两期完成：
  1. G3 先修证据完整性：唯一 invocation 目录、精确 case 子目录、不可变 test identity、XML/artifact
     freshness、malformed XML、cross-target contamination 回归测试，以及 runner 自有 metadata。
  2. G6 再实现真实 artifact producers：actual、baseline identity、diff/heatmap、frame-graph dump、
     validation logs、backend/adapter/driver metadata，以及可用时的 DRED/device-loss data。
- **证据分层**：
  - 测试尚未启动、缺 XML、zero tests、strict skip 或 crash：要求 runner stdout 与 runner metadata；
  - 已进入 capture/golden 阶段的失败：按 manifest 的具体 evidence contract 要求 test-produced artifacts；
  - runner 自己写的 metadata 不能冒充 visual actual/diff。
- **禁止捷径**：
  - 不允许继续扫描共享根目录的“任意文件”；
  - 不允许用清空共享目录替代精确 case attribution；
  - 不允许给所有测试统一要求没有语义的截图或 diff。
- **完成标准**：每份必需证据能绑定 invocation、manifest target 与完整 CTest case；旧文件、其他 target
  和同 target 的其他 case 均无法满足当前合同；各类测试按自身语义生产明确的 failure evidence。
- **实现与证据**：
  - manifest 升级为 schema v2，显式声明 `buildDirectory` 以及按 target 定义的
    `failureEvidence.producer/readyStage/requiredFiles`；
  - runner 从该 build tree 的 `CMakeCache.txt` 解析精确 CTest executable，并为每次
    invocation/target/case 建立唯一目录，验证 XML 与证据 freshness；
  - runner-owned metadata 与 test-produced evidence 分层；producer identity、stage、必需非空文件、
    malformed/zero/skip XML 和 cross-case/cross-target contamination 均 fail-closed；
  - failure-evidence C++ helper 3 个测试通过，Python gate/tooling 测试全量通过，strict manifest
    全量执行通过。

### SGG-5. GPU path classifier 路由缺口

- **严重级别**：P1
- **当前状态**：已修复并本地验证；等待最终 HEAD 的新鲜远程 run
- **修复内容**：`tools/ci/classify_changed_paths.py` 已覆盖：
  - `tests/integration/application/**`
  - `tests/shared/rendering/**`
- **回归测试**：`tools/tests/test_ci_gpu_gate_classification.py` 已锁定上述路径要求 GPU gate。
- **修复提交**：`a2b5b74`
- **本地证据**：classifier 回归包含在 tooling Python 全量测试中；最终源码的 strict manifest
  本地执行覆盖 application 与 shared rendering 路由影响面。
- **剩余事项**：最终 push 后必须绑定包含该修复的 HEAD 新鲜 GitHub run；不再重复
  打开代码修复范围。

### SGG-6. 完整 Editor 产品 GPU E2E 尚未闭合

- **级别**：产品覆盖层级缺口（不与 SGG-1--SGG-3 的 strict correctness 混为同一修复）
- **当前状态**：待规划（延期）
- **主要位置**：
  - `editor-app/main.cpp`
  - `editor-app/app/bootstrap/editor_bootstrap.cpp`
  - `editor-app/app/bootstrap/editor_app.cpp`
  - `editor-app/app/render/editor_render_path.cpp`
  - `editor-app/app/render/editor_product_ui_backend.cpp`
  - `tests/integration/application/test_application_startup_handoff_gpu.cpp`
  - `tools/ui_visual/capture_project_manager_visual_preview.ps1`
- **证据**：startup handoff GPU test 走真实 `Application` startup/handoff，但使用测试专用 render path，
  没有启动真实 `duct_editor.exe`、进入正式 `EditorRenderPath`、加载 Workspace 并证明可见的 post-Present
  产品输出。产品 multi-viewport policy 当前明确 disabled。
- **首期修复方向**：
  - 构造 hermetic project fixture，并隔离用户配置、layout、recent-project 与缓存；
  - 真实启动 `duct_editor.exe --project <fixture>`，每个 backend 独立进程与配置；
  - 增加 dev/test-only finite-run protocol，以“Workspace ready + 成功 post-ready primary Present + capture
    完成”为退出条件，而不是 sleep、tick 数或窗口出现；
  - 正常 `RequestQuit()` 并验证 orderly shutdown；watchdog 强杀只能算失败兜底；
  - 同时保留 engine-side readback 和 confirmed-Present 后的 visible client-area capture；
  - 使用 backend-specific baseline/tolerance，并复用 G3/G6 的 case artifacts 与 G4/G5 的 validation
    report；
  - CI 明确要求 interactive Windows desktop/session。
- **后置范围**：detached/multi-viewport Editor 产品 E2E（G7C）必须等产品真正启用该能力后再实施；
  hidden multi-target foundation test 不能冒充产品层覆盖。
- **完成标准**：Vulkan/D3D12 各自通过真实 Editor Workspace 启动、正式 render path、有限个成功
  Present、可见输出验证、clean validation report 与正常退出。

## 5. 批次拆分与依赖

### G1：旧 GPU false-pass 归一化

- **状态**：已完成（`14da6df7`）
- **规模**：中等
- **解决**：SGG-1
- **依赖**：无
- **范围**：仅测试源、shared test helper 与 runner strict-skip 回归。
- **不包含**：生产 RHI API、validation、artifact schema、Editor 产品 E2E。

### G2：Backend-neutral validation foundation

- **状态**：已完成（`30aa0dff`、`945d0e8e`）
- **规模**：大，独立批次
- **解决**：SGG-2/SGG-3 的共同基础
- **范围**：validation policy、RHI diagnostics type、`RHIDevice` read-only report、API version、Vulkan
  collector、D3D12 collector、mock 与 backend unit tests。
- **不包含**：全部 manifest workload 迁移和 CI certification policy。

### G3：Per-invocation/per-case evidence isolation

- **状态**：已完成（`a372bf4a`）
- **规模**：中等
- **解决**：SGG-4 的归属与新鲜度问题
- **依赖**：无；可与 G2 并行
- **范围**：runner invocation/case 目录、identity、XML freshness、malformed XML、runner metadata 与 Python
  contamination regression。
- **不包含**：真实 visual/golden artifact producer。

### G4：Vulkan validation certification 与 strict runner contract

- **状态**：已完成（`30aa0dff`、`a372bf4a`）
- **规模**：中到大
- **解决**：SGG-2 的 operational closure，并为 SGG-3 提供 runner contract
- **依赖**：G2、G3
- **范围**：独立 certification executable、manifest validation policy/schema、machine-readable finalized
  report、runner enforcement，以及 Vulkan validation-required workload 接入。

### G5：Strict D3D12 workload migration

- **状态**：已完成（`945d0e8e`）
- **规模**：大，独立批次
- **解决**：SGG-3 剩余范围
- **依赖**：G2、G3、G4 中已经稳定的 report/runner contract
- **范围**：逐一迁移 manifest D3D12 workloads、进程全局 policy、InfoQueue/DXGI finalization 与回归证据。

### G6：完整 failure artifact producers

- **状态**：已完成当前 manifest 的 typed producer 合同（`a372bf4a`）；新增 capture/golden
  workload 必须逐项声明自己的 producer，不存在无语义的全局 artifact 要求
- **规模**：大，独立批次
- **解决**：SGG-4 的实际 evidence production
- **依赖**：G3；validation artifacts 依赖 G4/G5
- **范围**：按测试类型生产 actual/baseline/diff、frame graph、validation、adapter/driver 与设备故障证据。

### G7A：Editor 产品自动化 seam

- **规模**：大，独立批次
- **解决**：SGG-6 的可测试性前置
- **范围**：fixture/state isolation、backend selection、post-Present finite-run protocol、orderly quit。

### G7B：双 backend 单窗口 Workspace 产品 E2E

- **规模**：大，独立批次
- **解决**：SGG-6 的首个产品闭环
- **依赖**：G3、G4、G5、G6、G7A
- **范围**：真实 `duct_editor.exe`、正式 `EditorRenderPath`、visible capture、backend baseline、validation
  与 shutdown evidence。

### G7C：Detached/multi-viewport Editor 产品 E2E

- **规模**：未来批次
- **启动条件**：产品 multi-viewport capability 正式启用并有明确产品合同后。
- **当前状态**：后置，不纳入前述批次的完成定义。

## 6. 推荐执行顺序

```text
G1
├─ G2 ─┐
└─ G3 ─┴─> G4 -> G5 -> G6 -> G7A -> G7B
                                      └-> G7C（产品能力启用后）
```

说明：

- G1 是边界最清晰、可先独立关闭的 P1。
- G2 与 G3 可以并行，但 G4 需要两者都稳定。
- G5 不与 foundation 混在一起，避免一次同时修改 RHI contract、backend 实现和大量 integration tests。
- G6 在 attribution 已正确后再扩展 producer，避免产生“有文件但无法证明属于当前 case”的假完整性。
- G7 是产品级工程，不阻塞前面的 strict validation 可信度修复，也不能反过来替代它们。

## 7. 跨批次硬不变量

1. **Structured result only**：runner 只消费明确的 CTest/GTest/XML/JSON 合同，不猜 stdout 文本。
2. **Requested is not active**：配置请求 validation 不能作为实际激活证明。
3. **Per-workload proof**：一个 certification target 不能替其他 workload 宣称 validation-clean。
4. **Finalized after teardown**：validation clean 结论必须覆盖资源销毁和要求的 backend teardown 阶段。
5. **No dropped evidence**：collector overflow/dropped messages 在 strict 模式下属于证据不完整，必须失败。
6. **Exact evidence ownership**：artifact 必须绑定本 invocation、target 和精确 CTest case。
7. **Foundation is not product E2E**：Application startup handoff、lab、hidden target 与真实 Editor Workspace
   产品 E2E 分层声明。
8. **No green-by-relaxation**：不得通过移除 manifest target、关闭 validation、放宽 strict-no-skips、禁用
   case 或扩大 allowlist 取得绿色。

## 8. 后续实施检查清单

开始 SGG-6 或新增 strict workload 前必须：

1. 重新读取当前代码、CMake registrations、manifest、runner 与 CI workflow，验证本文证据仍然成立。
2. 将目标批次状态改为 `修复中`，其余批次保持不动。
3. 明确真实入口、owner、状态机、失败行为和机器可验证的完成条件。
4. 若批次涉及长期 RHI/public contract，先确认策略选择；不能从旧聊天记录静默推导新合同。
5. 只提交该批范围；相邻发现继续新增编号，不顺手扩张。
6. 本地 checker 只能证明静态/CPU 合同；真实 GPU、validation 与产品 E2E 结论必须绑定对应
   backend、host 条件和新鲜 CI evidence。
7. 完成全部批次或明确废弃计划后，将本文移入 `docs/archive/`。
