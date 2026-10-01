# Editor 内存检查记录

检查日期：2026-09-08。结论：确认一个运行期 CPU 退休账本积压问题；本次未修复生产代码。未发现所测场景文档替换路径的持续存活分配增长，但不能据此宣布整个 Editor 无泄漏。

## 发现：GpuRuntime allocation ledger 持续保留 Retiring 记录

真实路径为 EditorRenderPath → Forward physicalization → TransientResourcePool → GpuRuntimeLedgerSink → GpuRuntime::TrackAllocation / ReleaseAllocation。不是只从任务管理器增长推断。

|本地时间|观察到的连续有效记录|Free|Live|Retiring|该数组的底层堆分配请求|
|---|---:|---:|---:|---:|---:|
|13:16:16|12366|5790|0|6576|约 1.8 MiB|
|13:19:34|15378|0|0|15378|1,893,627 bytes|
|13:21:42|21124|0|0|21124|2,840,339 bytes|

记录数是对当前堆块逐项验证 index/state 后读到的连续有效记录数，不是读取全部引擎 GPU 对象数量。最早两条记录的 progress=23927、submitted=11900，在三次观察中保持原样；末次后续记录已到 progress=45049、submitted=22461。缩放结束后的正常空场景帧仍持续新增待退休记录。

证据取得方式：对隔离 Editor 启用 Windows UST，用 UMDH 定位增长分配；匹配 PDB 将调用栈解析到 `GpuRuntime::TrackAllocation`；CDB 非侵入式查询确认 AllocationRecord 大小 104、state 偏移 0x48，随后只读 ReadProcessMemory 验证记录。二进制/PDB/地址均属于本次隔离进程，脚本中的地址布局与 BackTrace ID 不能套用到任意版本。

源码对应：

- `engine/rendering/gpu_runtime/gpu_runtime_memory.cpp:155`：TrackAllocation 复用 Free，否则向 allocations vector 追加。
- 同文件 `:197`：ReleaseAllocation 只标记 Retiring 并保存 token。
- `engine/rendering/gpu_runtime/gpu_runtime_retirement.cpp:130`：只有 CollectRetired 检查完成信号后将该记录变成 Free。
- `engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.cpp:13`：Release 转发到 ReleaseAllocation。
- `engine/rendering/render_transient_runtime/transient_resource_pool.cpp:316`：提交释放活跃 ledger records。
- `engine/rendering/pipelines/forward/forward_render_pipeline.cpp:1399`：Forward 提交进入 transient pool。
- 当前生产源码的 CollectRetired 调用只出现在 GPU runtime 同步退休 helper 与 Tonemap 清理路径，未接入正常逐帧服务。资源变更时的间接收集不能替代稳定帧的退休收集。

这是仍可达的 CPU 管理数据滞留，退出时可能随 owner 销毁；不能称为每帧漏一张 GPU 纹理。正常运行中数组会继续扩容，TrackAllocation 还要扫描越来越长的记录列表。ASan/普通截图通过不排除这种问题。本轮没有比较父版本来判定它的引入提交。

建议后续在 GPU runtime 的真实产品帧/退休服务边界接通已有 CollectRetired，并补稳定连续帧的账本上限测试；必须先验证完成 token，不能无条件清表、修改 generation 或每帧 WaitIdle。本次只诊断，没有实施这个修复。

## 实际执行的测试

|测试|结果|边界|
|---|---|---|
|隔离真实 Editor，Vulkan 空场景渲染及 3×20 次缩放|取得堆快照和上述账本积压证据|原有 Debug EXE；不是重建后的完整 Editor，也没有大模型/浮动窗口全矩阵|
|同一进程反复运行 8 条场景 Open/替换/失败回滚用例|5000 轮，共 40000 次通过，exit 0|每个 gtest 用例重建 ControllerHarness；不能替代同 owner 长期使用|
|新增同一个控制器的 1000 实体 ↔ 空场景循环|6 轮预热 + 50 轮测量；文档数始终 1，返回空场景实体数始终 0|真实 EditorSceneDocumentController / SceneWorld / SceneSerializer，未驱动 GPU 渲染|
|上述循环的 Debug CRT 存活堆检查|第 0/10/20/30/40/50 轮均为 48403 bytes、601 normal blocks|在相同空场景边界采样；不是全进程/GPU 内存总量|
|最终场景控制器完整测试目标|19/19 通过；新增用例约 5.22 秒|当前源码重建，构建日志 20260908-131154-with_msvc_env，运行日志 20260908-132203-duct_test_editor_scene_document_controller|
|fallback 引用、切换/unset、失败替换、Scene 借用|4 条×100 轮，共 400 次通过|既有 runtime/source 测试，日志 20260908-130911-duct_test_render_runtime|
|include 边界、git diff --check|通过|只改测试与本证据目录；未改渲染生产代码|

5 分钟进程采样中，Editor Private Bytes 起点 336.80 MiB，缩放峰值 497.14 MiB，终点 345.50 MiB。这条曲线本身不能证明无泄漏：堆容量和缓存掩盖了较慢的账本增长。GPU Process Memory 的 Dedicated Usage 在缩放期间约 122.82 MiB，回到缩放脚本记录的恢复窗口尺寸并空闲后约 103.26 MiB（启动时曾是最大化尺寸，前后并非等尺寸对照）；没有据此发现显存线性增长，但这不是 GPU 存活对象计数审计。

## 版本、工具和限制

- 源码起点 HEAD `2b4668a583f643378483b2599c3813239d013842`。生产退休路径从 `939552d1` 到该 HEAD 无差异。
- Editor probe 来自 06:03 构建的 `build/debug-msvc-ninja/editor-app/duct_editor.exe` 的副本，保留匹配 PDB；原有 scene controller 压力进程来自 06:10 测试 EXE 副本。二进制 SHA-256 在 summary.json；不冒充它们刚从当前 HEAD 全量重建。
- 新增控制器测试实际重新构建，通过完整 19 条目标。测试源哈希在 summary.json；未提交。
- 使用 UMDH / CDB / Windows Debug CRT / GPU Process Memory 计数器；未执行本轮 ASan、LSan、Release、Linux 或 D3D12 内存测试。UST 自身有内存开销，UMDH 只统计取得堆栈的分配，无法覆盖所有 VirtualAlloc/驱动/GPU 分配。
- 原先用户进程在采样前退出，没有获得有效原进程连续曲线。所有后续操作只针对独立复制的 probe 和临时项目。UST 仅为独立可执行文件名启用，启动后立即恢复标志为 0，未改变正式 duct_editor.exe 的启动标志。
- 首次隔离启动使用错误 shader 目录，转入 Project Manager，已排除；日志留在 build/verification/editor-memory-check/failed-startup。修正临时项目为真实 shader package 路径后才开始 Editor 数据采集。
- 缩放期间记录到一次 Workspace geometry request is invalid 的可恢复未提交帧，随后仍继续重建并提交；这是另一个功能诊断，不算内存泄漏证据，也没有修掉或隐藏日志。
- 临时项目没有默认场景文件，按现有产品合同创建未保存空场景。最终 WM_CLOSE 进入未保存确认，五秒后仅终止该可丢弃 probe，未声称完成有序 Shutdown 的泄漏检查。压力测试正常 exit 0。用户工作文件未改动，没有使用重置卡。

完整事实与原始快照见 [summary.json](summary.json)、[同一控制器测试 XML](scene-controller.xml)、[最后一次账本记录](editor-heap-8-records.json)、[增长调用栈摘录](ledger-growth-stack.txt)。本次清理前逐文件 SHA-256 核对并复制原始材料到忽略的 `build/verification/cleanup/editor-memory-check/`；正式目录保留报告、summary、测试 XML、末次账本记录和关键调用栈摘录。原始 EXE/PDB 的哈希保留在 summary，不表示它们已随本目录提交。
