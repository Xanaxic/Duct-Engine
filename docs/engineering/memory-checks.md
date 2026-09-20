# Memory Checks

内存与生命周期观察的真实命令和判读规则。口径来源是
`docs/plans/memory-observation-plan.md`；这里不复制进度、风险表或第二份规则。

## 引擎采样（产品进程）

- 开关：启动前设 `DUCT_MEMORY_SAMPLING=1`（`1/true` 开，其余关）。输出目录默认
  `<CWD>/build/verification/memory-observation`，可设 `DUCT_MEMORY_SAMPLING_DIR` 覆盖。
- 产物：`samples.0.jsonl` / `samples.1.jsonl`（每段 ≤8 MiB 轮转）、`summary.json`
  （起止、PID、submitted/flushed/dropped、unavailable 字段列表）。
- 频率与上限：GPU 组 1 Hz（帧收尾后采样）、编辑器组 1 Hz；有界队列 600 条（含写出中的批次）。
  启用时在 Sampler 内启动单一写线程；Submit 只复制值、盖时间戳和入队，不执行文件操作或等待写盘。
  满队列丢新样本，写盘失败丢当前批次并计数；析构停止接收、排空、join，再写 summary。
  静止时 submitted = flushed + dropped + buffered；线程只读采样副本，不借用被观测对象。
- 读数口径：空字段 = 该 owner 本帧不可得（unavailable），不得当 0 读。
  `allocator.*` 当前产品无实例，保持 unavailable。
- residency 的权威指标为 `render::ResidencyMetrics`，`current` 是当前占用，`cumulative` 是累计计数。
  应用采样仍用 optional 读数表达不可得；已删除仅候选接口使用的 `residency.evictionRequests`，
  不输出空壳兼容字段。GPU Runtime 自己的压力请求诊断是另一合同，继续保留。

## 外部进程采样

```powershell
.\tools\memory\sample_process_memory.ps1 -ProcessId <pid> -IntervalSeconds 1
```

JSONL 每行 `type=sample/status/summary`；与引擎样本同用 UTC 毫秒，可直接按时间对齐。
监控进程与 Editor 分离，避免自我干扰。

## 两组场景与判据

- **固定工作集循环**（视口缩放来回、同实体移动+撤销）：命令栈/residency/GPU 账本应回落或平台化。
- **持续新增**（连续新建实体、新日志类别）：resident/loaded 随新增增长属预期；区分“新增资产”与
  “同资产重复放置”。两类负载不共用“应该相等”的判据。
- 持续出帧时 `gpu.allocationRetiring` 不可能为 0：基线为 `framesInFlight`（通常 2），交互峰值 ≤8，
  交互后回落、不跨帧累积；帧停止或关闭后才归零。`CollectRetired → 0` 由
  `duct_test_application_render_path_lifecycle` 锁定。

## 首轮基线（2026-09-17，工作区 35 分钟）

- private 292.5 → 294.6 MB（末 10 分钟斜率 0.006 MB/min），working set 平台，句柄/线程稳定。
- 命令栈 0→60→undo 60；registry loaded/引用 4/4；residency 21.3 MB 平台；staging/upload/readback 0；
  pressure 0；submitted 4159 / dropped 0。
- 完整证据：`build/verification/r15-wave/session-on/`。

## 采样开关开销对照（做法）

同一可丢弃项目、同一 exe/后端：on/off 各自 5 分钟——启动后 1 分钟基线 → 20 次缩放来回 →
同实体移动+撤销 10 次 → 1 分钟空闲 → 正常关闭。对照 `process.jsonl` 的 `cpuTotalMs` 斜率、
`privateBytes` 首尾差与斜率。采样关时引擎侧无 JSONL/summary（预期）。

## 采样开关开销（2026-09-18 对照）

同场景 on/off 稳态（末 3 分钟）：核占用 1.017 vs 1.001（约 +1.6% 单核）；启动段 0.860 vs 0.873（噪声内）；
private 轨迹一致（266–269 MB 平台），末 2 分钟斜率 ±0.006 MB/min。采样开销受控，未观察到内存轨迹偏差。

## 泄漏与原生资源门

- 第一方 CPU 泄漏：WSL/Linux clang ASan+LSan（headless）。sanitizer 运行会自动 export
  `SDL_VIDEODRIVER=dummy`，第三方 SDL3 X11 全局泄漏不在门内、也不加 suppression；无显示环境下
  4 个窗口类 unit 目标由脚本排除（C37）：

  ```powershell
  .\tools\run_wsl_linux_verification.ps1 -Sanitizer asan-ubsan
  ```

  脚本按阶段继续并汇总，configure/build 失败后依赖阶段报 SKIP，总退出非零。
- GPU/原生资源：RHI `CaptureResourceLeakReport` + 后端 validation/debug layer live-object；
  健康退出终态由 Application 的记录核对（`M2b` 合同）。
- Windows 无 LSan；需要深挖时按先例用 CRT checkpoint / UMDH / VMMap
  （`docs/plans/evidence/editor-memory-check/report.md`、`editor-memory-repair/report.md`）。

## 规则

- 没跑堆分析不写“全仓零泄漏”；不通过清缓存、截 Undo、丢日志或 WaitIdle 伪造平线。
- 撤销历史上限已由用户决定（默认 256 步，`0 = 无限`，见 `CommandStack`）；residency 缓存淘汰策略已在 `render_residency::Manager` 内实现（`ApplyMemoryPressure`），生产路径每帧读取 GPU Runtime 的公共预算 snapshot 并应用压力；1 Hz 采样只观测。其余缓冲区/历史上限仍属用户保留策略：只报现状与选项，不自动限额。
