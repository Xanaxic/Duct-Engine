# Rendering 定向修复执行记录

合同：用户 2026-09-08 提供的 FIX-1～FIX-6 方案。审查基准 `c0ff5472b05588f49dc7c6152f26d782d4ffaa63`；实际起点 `8a3b8503a45874847c7e871a5740674613b0b589`。两者仅差 Geometry Lab 参考 HTML，无渲染源码差异。保留未跟踪的 geometry-modeling-experience-plan.md。

## 状态

FIX-1～FIX-6 的执行者闸已闭合：Windows CPU、Linux GCC/Clang、ASan/UBSan 已验证；亮屏严格 GPU 80/80、0 skip；维护者已于 2026-09-08 确认正式 Workspace 人工视觉。剩余仅为独立复核。没有使用重置卡；渲染修复已单独提交，Geometry Lab 不在本提交内。这是执行者验证，不是独立复核，也不是整体验收完成。

## FIX-1

真实路径：Forward transparent / Analytic Grid → FrameGraph DepthReadAttachment → RHI RenderingInfo → Vulkan dynamic rendering / D3D12 readonly DSV → Outline depth sampling。
只读保留合同为 Load + None，且 PSO 不得写入深度。Vulkan 1.3 的 NONE 不产生 store 访问；DontCare 可以丢弃先前 pass 的内容。规范来源：https://docs.vulkan.org/refpages/latest/refpages/source/VkAttachmentStoreOp.html 。D3D12 现有 readOnlyDsv 与无 store discard 的命令路径保留内容。

新增 discard 拒绝断言，在原实现下实际失败：FrameGraph.DepthReadAttachmentRejectsWriteLikeLoadStoreOps，discardResult.IsErr() 为 false；构建日志 20260908-042943-with_msvc_env。随后实施 RHI/FrameGraph/两后端/消费者修改，验证尚在进行。

定向编译 `duct_test_frame_graph duct_test_vulkan_command_list duct_render_pipeline_forward duct_rhi_d3d12 --parallel 2` 成功，日志 `20260908-043230-with_msvc_env`。CTest 正则 `duct_test_(frame_graph|vulkan_command_list)::` 匹配 98 条并全部通过（含新增 destructive-store 拒绝与 Vulkan NONE 映射）。GPU 两个已有 target 各增加一个组合 case，manifest 已按 target 收录；实际执行结果待追加。

## 后续批次固定边界

- FIX-2：Source fallback 自有引用，帧只借用；连续帧、切换/取消、失败与销毁配对；Scene 环境不误释放。
- FIX-3：clear/configure 同准入，CPU callback 与 GPU retirement 分开保证；活动事务 serial 与发布有效性分离，非法结束不修改帧，失败后合法 abort；Shutdown 入口安全。
- FIX-4：图 owner 来源/reset 有效期，正常 append 保持；跨图/Reset 反例；PostChain 禁止 copy/move。
- FIX-5：先测 CPU 分配/阶段耗时，再决定有限优化；明确当前 submit lead 支持边界。
- FIX-6：新用例、Windows CPU/GPU、GCC/Clang、include/archmap 和最终源码指纹；RA-0 不覆盖；人工状态以维护者真实确认核对，不能自动签。

## 已执行结果追加

- FIX-1：GPU 首轮组合用例对挡板覆盖范围的断言过宽（右侧上下边本来可见），修正为挡板中段 y=48..79，未改算法。`20260908-044224-with_msvc_env`：Vulkan/D3D12 原透明与新增 TransparentGridOutlinePreservesDepthClassification 共 4/4、零跳过，验证层启用。最终全闸与深度逐值证明仍待 FIX-6 汇总。
- FIX-2：旧实现连续 8 帧引用由外部 1 增至 9，Shutdown 后仍 9，回归测试实测失败；新增 Source lease 成功提交才替换旧 lease，失效句柄不错误释放其他 generation。`20260908-044611-with_msvc_env` runtime 37/37，覆盖连续帧、A/B/A/unset、失败替换、Scene 借用优先、Shutdown 外部引用保持。
- FIX-3：WrongEndSerialPreservesCurrentFrame 在旧实现实测失败；当前 runtime transaction serial 与输入发布分离，GraphBuilt 为提交准入，Forward 也校验结束 serial。clear/configure 返回 Result、拒绝活动帧，结构替换经既有 lifecycle drain；FrameGraph 保留 CPU callback owner 到 Reset。`20260908-045111-with_msvc_env` runtime+framegraph 105/105。后续追加的 GPU 退休顺序测试正在验证。
- Editor 终止入口直接调用 scene Shutdown，再释放外部 overlay 引用；不把 device-lost 终止错误地送入要求 Idle 的普通结构重配置入口。正常结构替换仍必须 drain，不能用终止路径绕过。

## 2026-09-08 05:48 进度追加

- FIX-3：GPU waiter 拒绝退休时旧 overlay 存活、完成后才释放的 mock 顺序测试通过；FrameGraph 保留 callback owner 到 Reset。错误 End 保持健康输入、失败 Build 合法 abort、清理失败只结束一次且保留 related error 已覆盖。ASan 尚未执行，不用普通单测代替。
- FIX-4：graph scope token 由 builder 产生，Reset 更新、正常 append 保持、move 转移；typed binding 全链校验来源。PostChain 禁止 copy/move。外来图反例曾在旧实现实测失败。`20260908-050218-with_msvc_env` 191/191；后续 222 条中 1 条旧 ObjectMask fixture 缺 scope，已修正 fixture，不放宽生产校验。
- 最新 `20260908-054432-with_msvc_env` 193/193 包括 runtime、Forward/ObjectMask、framegraph、postprocess、grid/outline、culling、批次回收；render-core semantic 在该正则未匹配，不能将此轮计作其复测。完整 CPU 闸将包含它。
- FIX-1 新真实 GPU 深度探针使用已有 tonemap shader 编码并比较全图采样值；不声称 raw D32 位级读回。依次修正 fixture 的 imported ownership/output kind、采样 usage、presentation completion、D3D12 256-byte row alignment 和 optimized clear value。失败日志全部保留，未改 golden。
- `20260908-054450-with_msvc_env` Vulkan 3/3；`20260908-054615-with_msvc_env` D3D12 3/3，required validation 零警告/错误。Vulkan 结果在 probe 32→64 尺寸/clear metadata 的 fixture 调整前，最终 GPU 闸将复验最新内容。新增组合另比较隐藏 grid 前后图像，证明 grid 真实产生片元；可见/遮挡 outline 中段分类同时验证。
- FIX-5：同一新架构在优化前后、同输入 Debug MSVC CRT 分配测量。before on=`20260908-052833`，before off=`20260908-053243`；after on=`20260908-054632`，after off=`20260908-054659`，均为 watchdog with_msvc_env 日志，1/1。`053115` 使用旧可执行文件、实际 instrumentation=on，不算 off。
- 10,000/static：Capture allocations 10166→49、bytes 28255358→181127；独立 culling allocations 10019→9、bytes 833189→180431。无插桩 Capture mean_us 137846.235→127565.760，独立 culling 7488.765→2391.270，mock GPU prepare 95364.725→97354.900。Capture 内已包含 culling，不能叠加两个时间；Mock prepare 不是实际 GPU 耗时；该结果不是 FPS 结论。原始 CSV 的 max_new_live_bytes 表头误名，Windows 实际为包括既有块的 peak live bytes，scope banner 已说明，表头已纠正。
- 本对照基线是修复前的当前 Scene/View 架构，不是 edde 父版本；原父版本性能对照仍未闭合，不能将上述数据改名为父版本测量。
- `20260908-054741-with_msvc_env` 完整 Windows 增量构建进行中，parallel=2。此前 `050503` 全构建为执行者因继续修改而中止，不计通过；`052205` LNK1163 单个生成 .ilk 已隔离保留后增量重链成功，未清理源码或全缓存。
- archmap CMake walker 在既有排除目录前剪枝，避免扫描整个 build；对应新增工具测试 11/11。尚需最终 archmap/include 全闸。
- 工作期间发现无关 Geometry Lab HTML 与 tools/tests/geometry_lab 改动，保留，不属于本修复范围。

- 完整构建 `054741` 在 Editor、`055044` 在 editor_bootstrap 再次出现相同 LNK1163 COMDAT 增量链接状态错误；Editor 本身第二次已重链成功。为避免逐个撞同一旧增量记录，核对绝对路径后将 build/debug-msvc-ninja 内 400 个 .ilk 原地改名保留为 .repair-quarantine-20260908-0555；不删除对象、库、源码或 CMake cache。`055333` 继续 79 个未完成步骤。运行时 DLL 扫描的 HvsiFileTrust.dll/PdmUtilities.dll warning 属此前已有宿主依赖诊断，单独保留。
- diff 复核纠正 D3D12 普通深度清除条件中过宽的文字替换：保持仅 LoadOp::Clear 调 ClearDepthStencilView。该恢复需要后续重编译验证，前面的 GPU 日志不冒充最终版本。
- 图来源校验追加到 Forward 物理化入口，使用已发布 SceneColor 的 scope，先于资源分配；外来图/Reset 不能经整数句柄路径绕过新 binding 合同。新增 runtime 反例仍待复验。
- archmap generate 与 check --generated 已分别完成，最后 standalone check --generated exit 0；include clean、pytest tools/archmap/tests 11/11。生成内容与 Git 清洁状态分别记录，当前源码工作树有意未提交。

- FIX-6 再检查确认 ForwardFrameTargetManager 持有并释放 viewportColor，因此同样禁止 copy/move；对应四项静态断言。Geometry/MaterialBindings/Environment/HdriSkyPass 已显式禁止，IndexedObjectMaskPass 的 deleted copy 与自定义析构已抑制隐式 move，无需修改借用数据类型。
- `060451-with_msvc_env` 最新 runtime、Forward（包括 FrameTargetManager 静态断言）、render-core semantic/lifecycle 112/112 通过。新增物理化 scope guard、Extracted 状态 clear/configure 拒绝已在此轮实际执行。
- `055333-with_msvc_env` 完成 79 步，exit 0；随后 `060148-with_msvc_env` 为 D3D12 条件恢复、物理化 guard 和 target owner 类型的最终增量构建，仍进行中。GPU probe 随后只追加图像/元数据证据输出，尚需重编译。

- 链接期间机器仍有约 16 GiB 可用内存，但 Editor 增量链接耗时明显高于完整重链。`060148` 活动 link 输出已识别并排除；其余 48 个 Editor .ilk 原地改名保留为 .repair-quarantine-20260908-0610，后续使用完整重链。未修改活动链接文件、源文件缓存或 Linux 缓存。
- 性能探针初版 Windows global-new 插桩不覆盖共享 Debug CRT 的完整分配路径，并触发 CRT 断言；最终 Windows 方案改用 _CrtSetAllocHook，同时运行关闭插桩的时间对照。初始失败与 getenv Werror 失败日志保留，不算成功采样。
- 最终 GPU depth probe 附加 expected/actual viewport PPM、adapter 与 comparison metadata；同一测试既检查 0.375 深度的 tonemap 编码，也检查两次只读 scope 前后字节一致。该 PPM 是采样编码，不是原始 D32 文件。
- 当前源码清单 `evidence/render-stack-repair/source-manifest.json`：2053 个构建/源码/测试/工具/shader/resource 输入，指纹 `c7c12fafad36feb93cfdffbf37f6311e6f2808556c41937b1c0498230aeaa644`。文档可在验证后继续更正，不计入代码指纹；无关 Geometry Lab 工具明确排除。最终还会重算检查未漂移。
- 工具事实：MSVC 19.50.35729.0、Windows CMake 4.3.2、Python 3.11.0、vcpkg 8cc2c328d01d27914329cfc097abace97310bf39。WSL 用户 dministrator，GCC 13.3.0、Clang 18.1.3、CMake 3.28.3；ext4 /dev/sdd，外置构建根 /home/dministrator/duct-verification。WSL 版本检查不是平台测试通过。

- `060148-with_msvc_env` 全量+benchmark 增量构建 116/116 完成，exit 0；`061737-with_msvc_env` 全量增量确认，仅 5 步（GPU fixture 证据输出）完成，exit 0。
- `061804-with_msvc_env` 完整 Windows CPU：4038 enabled passed，0 failed，0 skipped，82 disabled，CTest 290.61 秒，命令 exit 0。disabled 中包含新增 GPU 用例，不能计为 GPU passed。
- GPU `062326` 配置通过，保留 compile=2/link=1；24 个 manifest 目标的旧 .ilk 已原地保留改名。`062401` 构建全部 strict-gate target、资产 fetch、shader validation，进行中；未把 CPU 全量在 GPU 树再次重链。
- 父版本性能隔离工程第一次配置 `062147` 因 archived fallback toolchain 的 try_compile 未继承 VCPKG_INSTALLED_DIR 失败；显式传递 CMAKE_TRY_COMPILE_PLATFORM_VARIABLES 后 `062214` 配置成功。没有改父版本 engine 源码，也没有把本次失败算作性能结果。

## 2026-09-08 06:45 验证追加

- GPU build `062401-with_msvc_env` 140 步成功，24 个 strict manifest target、真实资产与 shader validation 已构建。
- strict invocation `20260907T223218Z-a7cedb66`：80 cases，79 passed、1 failed、0 skipped。失败为现有 Vulkan `TransparentFollowerClearsAndMovesWithoutDesktopResidue` 在首个桌面背景取样得到黑色；独立复跑 `064103`、带只读窗口探针的 `064238` 同样失败。当前 input desktop=Default，坐标属于测试窗口，不能归因为锁屏或外部遮挡。该用例没有窗口事件泵，正在验证夹具消息处理前置，尚未声明根因或通过。
- 新增 Vulkan/D3D12 深度采样保留、拒绝写 PSO、Transparent/Grid/Outline 分类四条均在该 strict invocation 实际通过。两个深度编码 actual/expected PPM 同为 SHA-256 f7177d7b8c4aca56fe89e4d7009c33509b0d0815b192c71c9d8ef704b642504c。
- 四份旧基线图已经逐字节对应 RA-0：两后端透明 535bd4edda6237f7f07401afd0de6729581b4fc3f2a2f8faa3b584f8a06cadee，Helmet a6d99383481590fcb4afb5b97de232537b18ea0694cda6f88abed9f58e432109。新增组合两后端也字节相等（a81ea6b851a57040f61320bfba42d2063d4283f61f743d032047301fea412187）。RA-0 原文件未覆盖。
- GCC 使用 Ubuntu-24.04、外置 ext4、compile=2/link=1、保留 cache，`063331-run_wsl_linux_verification` 正在继续；不是先前全核/NTFS 输出路径。Clang/ASan 尚待本轮执行。

- 桌面夹具的 PollEvents 假设未获验证：`064736-with_msvc_env` D3D12 通过、Vulkan 仍黑底，原始断言未放宽；6 行诊断改动已完整撤回。重新逐文件核对原源码清单，差异为 []。GPU 测试 exe 需恢复构建后才用于最终验证。
- GCC `063331-run_wsl_linux_verification` exit 0：unit 3871 discovered，3844 passed、27 skipped、0 failed（137.40 秒）；non-GPU integration 26 passed、0 skipped/failed（2.86 秒）。27 条均是当前 X11/WSLg 缺少 Required ImGui multi-window capability 的既有平台跳过，已单独 -V 核实，不能算作通过。
- 当前 D: 为机械硬盘，WSL 在构建后保留了约 14.8 GiB 文件页缓存（程序只约 0.8 GiB），Windows 可用物理内存降至约 1.3 GiB。执行 sync + drop_caches=1 释放 OS 文件页缓存，WSL buff/cache 降至 236 MiB；没有删除源码、构建产物或 CMake cache，没有重启/迁移 WSL。
- 最终 include checker、archmap check/generate/check --generated、archmap pytest 11/11、git diff --check 通过。LF/CRLF warning 属 Git 转换提示，无 whitespace error；无关 Geometry Lab 文件保持原状。

## 2026-09-08 07:07 验证追加

- Clang `064802-run_wsl_linux_verification` exit 0：unit 3844 passed、27 WSLg multi-window capability skips、0 failed（70.72 秒），non-GPU integration 26/26（1.39 秒）；两编译器均完整构建与 shader/include/build graph 通过。之后追加的唯一 overlay 集成用例需单独补测，不冒充已在这两轮运行。
- 补充完整 Runtime→Forward→FrameGraph unique overlay 测试：交出唯一 shared_ptr、Build 后 Clear 拒绝、物理化并执行捕获裸 this 的 callback、合法 abort/clear 后 graph 继续保活、Reset 后恰好析构一次。Windows `065909` 构建成功，`070049` 新用例 1/1 通过。生产源码未再变更，仅多一条测试。
- GPU 两后端原始 desktop fixture 已恢复构建：`070158` 4/4 成功，没有留下 PollEvents 诊断改动。
- 桌面环境进一步证据：同坐标 WindowFromPoint 属测试自己的窗口；DXGI Desktop Duplication 在 12 秒中没有任何新桌面帧；RegisterPowerSettingNotification 报告 console_display_state=0（显示关闭），但会话 desktop 是 Default、未锁定。
- 临时 SetThreadExecutionState、PowerCreateRequest(DisplayRequired) 都未能保持显示开启。后者已用 powercfg /requests 确认进程请求实际登记；SC_MONITORPOWER 唤醒后通知为 0→1→0。临时请求在 finally 清理，没有改电源计划，也没有停止远程桌面软件或其他用户进程。显示关闭是已确认的环境缺口；Vulkan 黑底与其因果仍需在显示持续开启后复验，不能用推断把该 case 改成 passed。
- 相关失败日志：`070127`（原始 fixture + DXGI 只读探针）、`070345`、`070456`。严格闸保持 79/80 failed，新增四个 GPU case 和四份 RA-0 图一致的证据不受此状态改写。完整后续 GPU gate 未在显示关闭状态反复重跑。
- ASan 第一轮 `070332-wsl` 因本地辅助 shell 脚本 CRLF 导致 pipefail 选项错误，未进行编译/测试；仅将该 build/ 下脚本转 LF 后，`070503-wsl` 正在运行。没有将环境失败记成通过。

## 修复与行为证据对应

| 事项 | 当前 owner 修正 | 可复核测试入口 |
|---|---|---|
| F01 | FrameGraph 只允许 Load+None，Vulkan NONE、D3D12 readonly DSV 不 discard；Draw/SetPipeline 拒绝写深度 | FrameGraph.DepthReadAttachmentRejectsWriteLikeLoadStoreOps；VulkanCommandList.ReadOnlyDepthRejectsDiscardAndMapsNoStore；两后端 ReadOnlyDepthPreservesSampledValuesAndRejectsWritingPipeline / TransparentGridOutlinePreservesDepthClassification |
| F02 | Clear/Configure 同一 Ready 准入；FrameGraph 持有 callback owner；替换前 lifecycle drain，未绑定且 GPU pending 拒绝 | RecordedOverlaySurvivesRejectedClearAndExecutesWithUniqueOwnership；OverlayReplacementRetiresGpuWorkBeforeReleasingOwnership；FrameGraph.ExecutionOwnerKeepsRecordedCallbackAliveUntilReset |
| F03 | Source 自有 fallback lease，成功 capture 才替换；Scene environment 借用不释放 | FallbackReferenceRemainsStableAndShutdownReleasesOnlyItsLease；SceneSourceLeaseTest 的 SwitchAndUnset / FailedReplacement / SceneEnvironmentBorrow 用例 |
| F04 | builder scope token，Reset 更新、move 转移、append 保持；binding 与 Forward physicalize 先检查来源 | render-core semantic 的 foreign graph/reset/append/move 用例；runtime overlay physicalization 反例与 persistent output 保持 |
| F05 | transaction serial 与 publication 分离；非法 End 不变更；合法失败 abort；Shutdown Result 入口可诊断 | WrongEndSerialPreservesCurrentFrame；FailedBuildClearsObjectMaskRequest；ResultEntrypointsAfterShutdownRejectSafely；CleanupErrorClosesTransactionOnceAndRetainsRelatedFailure |
| F06 | PostChain 和 FrameTargetManager 禁止 copy/move；保留显式退休/Shutdown | 两类 owner 的四项 static_assert；既有 postprocess/Forward 资源生命周期测试 |
| F07/W01 | 连续可见性记录与私有存储回收；只支持 cpuSubmitLead=1 | RecycledBatchStorageDoesNotMutateFrozenCopies；culling generation/order 用例；lead policy 测试；performance/measurements.json |
| F08 | 原日志追加更正；最终源码 manifest 与每次验证分开绑定；2026-09-08 维护者确认正式 Workspace 人工视觉 | verification-summary.json、source-manifest.json、final-source-manifest.json；维护者已确认 / 独立复核仍开放 |

上述测试入口是定位指引，实际次数和结果以相应日志/摘要为准。ASan 不能代替 GPU 退休验证，Mock GPU prepare 时间不能代替硬件 GPU 时间。此次执行者自行复核，不宣称独立审查。

- `070503-wsl` ASan+UBSan 构建 190/190 成功，FrameGraph 66 + Runtime 42 = 108/108，0 failed/skipped，6.73 秒。包含新增唯一 overlay 回调、fallback lease、失败 abort、错误 serial。Duct 代码使用 -fsanitize=address,undefined 与 -fno-sanitize-recover=all；第三方 vcpkg 包使用缓存，未宣称第三方库完整插桩，也未宣称对旧版本运行过 ASan UAF 复现。
- 最终源码清单 `final-source-manifest.json` 指纹 ecab6dcd6645001bd4bd270f81074dc450a43a20739083a5a5384915e021cfc4；相较前一清单仅 tests/unit/rendering/test_render_runtime.cpp 的唯一 overlay 用例。`070705-with_msvc_env` 全量 CPU 正在复验这份最终测试集。
- 父版本隔离源码检查：945 个 engine 文件与 git archive(edde63b8) 全部字节一致；只调整独立性能 harness 与依赖的 tests/shared fixture，未修改父版本 engine。`071023-with_msvc_env` 仅构建父版本 benchmark target，进行中。

## 最终交付状态（2026-09-08）

- F01～F06 已实施并增加行为回归；F07 已完成当前架构优化前后、原父版本和最终版本的同输入测量。详细边界与数据见 [性能报告](../../plans/evidence/render-stack-repair/performance/measurement-report.md)。不将 Debug CPU 数据宣称为 FPS 或 Release 性能预算。
- Windows 最终完整 CPU：4039 passed / 0 failed / 0 skipped / 82 disabled。GCC、Clang 完整 Linux 各 3844 unit passed / 27 平台能力 skipped，非 GPU integration 各 26 passed；最后新增 runtime 用例后两编译器各补跑 42/42。ASan/UBSan 108/108。Linux opt-in benchmark 编译通过，未用该次编译声称 Linux 性能测量。
- GPU strict：80 passed / 0 failed / 0 skipped（亮屏复测 invocation `20260908T030131Z-11f478e7`）。新增 4 条两后端深度与组合用例均通过。4 份既有产品图像与 RA-0 字节一致，未覆盖 RA-0。先前 79/80 为 display-off 环境失败，保留为历史记录，不是当前结果。
- 正式 Workspace 人工视觉：维护者 2026-09-08 确认「没问题。」。二进制为 CPU 树 `build/debug-msvc-ninja/editor-app/duct_editor.exe`（PID 18448）。无关 Platform WARN `Discarded targeted SDL event nativeId=10 status=retired` 不计入视觉失败。
- 最终源码指纹 `ecab6dcd6645001bd4bd270f81074dc450a43a20739083a5a5384915e021cfc4`，对应 2053 个输入文件。完整 CPU、最终 runtime 补测与 sanitizer 指向 final-source-manifest；先前 GPU/完整 Linux 指向 source-manifest，两者仅差最后新增的一条 runtime 测试，生产源码相同。
- 最终本地复核包：`build/verification/render-stack-repair-final-20260908/`。保留 base HEAD、源码快照、修改 patch、新增文件与事实日志；未纳入无关 Geometry Lab 改动。文档在源码冻结后更新，摘要明确各闸对应的源码 manifest。
- RA-7 与本次修复不得标为全部验收完成。执行者闸已闭合；待办仅为用户安排的独立复核。渲染修复已单独提交，不含 Geometry Lab、PPM 或 zip 证据；未使用任何重置卡。

## 2026-09-08 亮屏 GPU 复测与维护者人工视觉

双屏开启后复跑未改断言的严格 GPU 闸：

- 命令：`python tools/ci/run_gpu_rendering_gate.py --preset debug-gpu --manifest tools/ci/rendering_gpu_gate_manifest.json --strict-no-skips`
- watchdog：`build/watchdog-logs/20260908-110121-python.out.log`，elapsed ~04:22
- invocation：`20260908T030131Z-11f478e7`，`startedAtUtc` 2026-09-08T03:01:31.716Z，`completedAtUtc` 2026-09-08T03:05:44.093Z
- 结果：80/80 passed，0 failed，0 skipped，`strictNoSkips=true`，status `passed`
- Vulkan 与 D3D12 `TransparentFollowerClearsAndMovesWithoutDesktopResidue` 均通过
- 产品哈希未变：transparency `535bd4edda6237f7f07401afd0de6729581b4fc3f2a2f8faa3b584f8a06cadee`，Helmet `a6d99383481590fcb4afb5b97de232537b18ea0694cda6f88abed9f58e432109`，combo `a81ea6b851a57040f61320bfba42d2063d4283f61f743d032047301fea412187`，depth `f7177d7b8c4aca56fe89e4d7009c33509b0d0815b192c71c9d8ef704b642504c`
- 先前 invocation `20260907T223218Z-a7cedb66` 的 79/80 与 `console_display_state=0` 保留为环境失败历史，不改写为当前结果

维护者在正式 Workspace 对修复后 CPU 树 Editor 人工确认通过。GPU 树 Editor 不是本次视觉对象。本轮未改生产源码、未提交、未宣称整体验收完成。
