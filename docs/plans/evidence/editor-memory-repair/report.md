# Editor 内存增长修复与定向复测

日期：2026-09-08。源码起点 `2b4668a583f643378483b2599c3813239d013842`，修复在未提交工作树；没有 commit、merge 或使用额度重置卡。

## 已修复的问题

真实产品帧入口没有定期调用 `GpuRuntime::CollectRetired()`。Transient physicalization 每帧登记 allocation，释放仅将其设为 Retiring；没有 collection 就不能返回 Free，CPU 记账 vector 因而持续增长。这是已证实的 CPU 元数据保留问题，不是每帧泄漏整张 GPU 纹理的结论。

修复位于 `engine/application/product_render_frame_driver.cpp`：Application 所有的 GPU runtime 在每次产品帧事务开始前进行一次非阻塞 collection。只有已完成 GPU progress 的资源可释放，pending 记录保留；设备丢失时沿用 shutdown 政策。即使后续 Tick 失败，此前完成的退休仍得到服务。没有新增 WaitIdle 或第二套生命周期 owner。

精简失败证据保留在相邻 `editor-memory-check/`，原始材料清理前已核对哈希并复制到忽略的 `build/verification/cleanup/editor-memory-check/`，未覆盖。新增回归先在未修生产路径下观察到槽位不能复用；多帧 fixture 随后补齐自己的 GPU 完成和帧槽推进。中间测试失败与一次强类型 serial 编译错误均保留在完整日志中，未当成额外产品缺陷。

## 真实 Editor 复测

使用每日 MSVC Debug 构建的 Editor 副本、匹配 PDB、Vulkan、可丢弃的空场景项目。UMDH 仅为专用 probe 名称启用用户栈采集，启动后即恢复该名称的 gflags；未改变正式 Editor 标记。

执行 60 次窗口缩放，分三组各 20 次，每组回到脚本记录的恢复窗口尺寸；随后空闲采样三次、间隔 30 秒。启动最大化尺寸与恢复尺寸并不相同，因此不把整体内存前后差当作等尺寸 GPU 比较。

|证据|修复前|修复后|
|---|---|---|
|`TrackAllocation` 数组|已观察到 21,124 条连续有效记录均为 Retiring；底层块 2,840,339 字节|7 次堆快照始终为同地址的 468 字节块|
|槽位复用|最旧退休进度长期不变，数组继续扩张|4 个槽；两次只读检查 generation 从 5259/2562 增至 6385/3449，数组未扩容|
|空闲进程采样|不能据 Private Bytes 单独排除泄漏|三次 Private Bytes 为 358,481,920 / 358,486,016 / 358,518,784 字节，句柄 479/477/477|

只读记录检查的 104 字节结构和 state 偏移由当前 PDB 验证，小分配 CRT 前缀为 48 字节，连续索引亦经校验。它不是暂停全部线程的原子快照；槽位数量/复用结论同时由稳定堆块和单元测试支撑。

最后两次空闲 UMDH 快照净增 62,392 requested bytes，变化栈位于 Windows loader/thread 与 Vulkan loader 路径，系统 DLL 仅有导出符号。没有足够证据将其归为另一个 Duct 泄漏，也没有据此宣称全进程零增长。此区间未出现 Duct allocation ledger 增长。

probe 已关闭请求后终止：空场景是未保存文档，因此没有把本次采样当作完整有序退出的内存验收。资源 Shutdown 的销毁配对由定向测试验证。真实 Editor D3D12、Linux、ASan、完整 CPU suite、strict GPU gate 和人工视觉验收本次未运行。

## 其他生命周期检查

共 160 项相关测试通过，0 failure、0 skip，逐套 XML 及版本指纹见 [summary.json](summary.json)。

|范围|用例数|可支持的结论|
|---|---:|---|
|Application 产品帧|44|新增 1,000 帧槽位复用、pending 保留、Tick 失败前 collection；既有失败/取消/提交路径通过|
|GPU runtime|31|现有 descriptor、buffer、ticket、sampler 与退休测试通过|
|资源驻留|19|新增两份 mesh 交替请求 1,000 次仍为同四个 buffer、resident mesh 数为 2，Shutdown 销毁且 mirror 数归零|
|日志投影|4|新增 10,000 条真实日志增量同步，32 条上限持续成立；不代表无限种 category 也有预算|
|场景文档|19|已有本任务压力测试复跑：同 controller 在 1,000 实体/空场景间替换，文档和实体释放断言成立；CRT 测量见 XML|
|撤销栈|12|现有执行、撤销、重做、合并与失败合同通过；并非新加完整堆泄漏审计|
|浮动窗口 backend|31|现有平台窗口/模拟 RHI 生命周期、退休、错误路径通过；不替代真实 GPU 浮动交换链压力测试|

仍需区分三类有意保留/政策风险：

- 撤销栈保存用户操作历史，没有固定内存预算；盲目截断会改变用户可撤销范围。
- Residency 重复请求同一资源会复用，但不断加载不同资源会扩大缓存；当前压力信号提供淘汰候选，不等于已经自动淘汰。
- 日志条目有上限，channel 名称表按不同 category 保留。当前固定类别不能据此判泄漏；动态生成无限类别需要另定预算。

这些是后续预算与使用策略问题，本次没有擅自实现 LRU、砍历史或关闭功能。也不将本次定向修复视为此前全部 Rendering 修复批次或 RA-7 人工验收完成。

## 复核入口

- [源码快照差异](source.patch)、[测试与源码/二进制指纹](summary.json)。每日 Editor 构建成功；部署步骤报告 `HvsiFileTrust.dll;PdmUtilities.dll` 依赖警告，实际 Vulkan probe 正常运行。
- include boundary checker、`git diff --check` 通过；架构文档仅更新已有入口职责说明，未改 front-matter、依赖或 CMake target。
- 完整命令日志、UMDH 原始堆、脚本在 `build/verification/editor-memory-repair/`。提交版证据只保留 XML、摘要、关键差异与结构验证，避免复制所有大日志。
- 本次没有独立审查或维护者人工签核。测试证明列出的路径，不保证其他未知工作流没有内存问题。
