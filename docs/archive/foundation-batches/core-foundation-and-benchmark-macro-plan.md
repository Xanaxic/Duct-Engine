# 宏观长线计划:Core 地基扩展 + 性能基准体系

> 文档性质:可执行实施计划(宏观主线),非架构文档。后续每个 Phase 落地前再各自展开为 batch 级 spec。
> 制定日期:2026-06-11
> 触发动机:仓库所有者判断 — core 的非数学承重件偏薄、性能基准几乎只覆盖 math。
> 目标:把 core 从"能渲染场景的早期地基"推进到工业级、可长线支撑上层(physics/scripting/editor/networking)的承重地基;同时建立机器可读、带回归门禁的性能基准体系。

---

## 0. 背景事实(2026-06-11 实测,非快照推断)

- core 共 12153 行,其中 **math 占 8514 行(70%)**;非数学承重件仅约 3600 行 —— 这是"薄"的真实位置。
- 已实测的承重柱状态:
  - `memory` 🟡 v0 — Default/Linear/Pool 三分配器,**`debugName` 被全部忽略,无 allocation domain/tag,无泄漏报告**(`allocator.h:12`、`default_allocator.cpp:49`)。
  - `reflection` 🟠 壳 — 能注册组件类型+属性元数据,但无字段读写、无 enum 反射、hints 存而不执行(`type_registry.h:74-112`)。
  - `type hash` 🟡 v0 — FNV-1a + 编译期解析 `__FUNCSIG__`,有 static_assert 自检(`reflection_registry.h:94-123`)。
  - `profiler` 🟢 — Tracy 封装,已接入 game_loop(此项无需动)。
- 性能基准现状:唯一框架是自研 `bench_utils.h`(chrono 谐波,GTest 集成,`tests/benchmark/math/bench_utils.h`);**只有 math 有基准**;baseline 是一次性 markdown 表(`docs/reference/benchmark/math-baseline.md`),**无机器可读输出、无回归门禁**;benchmark 编进 ctest 树(`tests/CMakeLists.txt:3`)。
- **实测纠正(2026-06-11,曾两次误判,已核对源文件)**:
  - benchmark target **已挂 `benchmark` label**(`tests/benchmark/math/CMakeLists.txt:4,10,...` 6 处全传 `LABELS benchmark`),且 `duct_add_gtest` 确实把 LABELS 写进 `gtest_discover_tests(PROPERTIES ...)`(`cmake/DuctTests.cmake:41,43-46`)。**真正的问题不是 label 没挂,而是没有任何 preset / CI / 本地默认流去消费这个 label。**(早先 plan 写"未挂任何有效 label"是错的 —— grep 到无消费方就武断下结论,与本仓库要求"走完调用图"相悖。)
  - **CI 从不跑 benchmark**:`.github/workflows/ci.yml` 只跑 `-L unit` 与 `-L integration -LE "gpu|window|vulkan"`(`ci.yml:84,87,118,121,152,155`),benchmark 不带这些 label,天然漏掉。
  - 但 **本地 `ctest --preset debug`(无 `-L` 过滤)会跑全部测试,含 benchmark** —— 本地全量跑会触发性能测试,慢。"从默认流隔离"对本地是真需求,对 CI 无意义。
  - **现成范本**:`gpu` label 已用 test-preset 的 `filter.include.label` 做白名单隔离(`CMakePresets.json:360`)。benchmark 应复用同一范式,无需发明新机制。
  - **环境错配**:CI 全在 `ubuntu-latest`(gcc/clang),而 baseline 记的是 Windows MSVC / Ryzen 7700。GitHub 共享 runner 性能抖动大、型号不固定,**在 CI 上跑绝对 ns 数字做门禁不可靠**。
  - **权威 gate contract 是 `docs/architecture/05-infrastructure/testing-gates.md`**(已存在,6297 字节,front-matter `id: testing-gates`,自述 ":22 This document is the gate contract";`28-testing.md` 把 exact gates / GPU-window opt-in / golden image / perf gate policy 都委托给它)。**不新建 `docs/engineering/testing-gates.md`**,否则会造出第二份 gate policy 与之漂移。(早先 plan 写"该文件不存在"是错的 —— 当时用了环境里不存在的 `fd` 命令,把 `command not found` 的空输出误读成"文件不存在";已用 `ls` 核实。教训:工具空输出先确认工具本身可用,再下事实结论。)
  - 该 contract 的 **§Performance Gates(:108-121)已把本计划 A 主线要落地的清单列为 planned**:fixed runner hardware、baseline artifacts、threshold policy per benchmark、noise handling、machine-readable collection、review workflow。A 主线 = 把这个 planned 章节做成 implemented。§Anti-Shortcut(:138)"Do not treat benchmark output as a performance gate without a baseline and threshold" 直接背书 A-P2 的 `--gate`。
  - reviewer 第 3 点属实:`:37-38` ASan/UBSan 与 TSan 是 **required CI gate,只跑 unit + non-GPU integration**,benchmark 不应进 sanitizer/TSan。
  - 约束 agent 默认验证行为的还有 `AGENTS.md` 的 "Build & Test Commands"(`AGENTS.md:92` "Run all tests" = `ctest --preset debug`),所以隔离 benchmark **必须同步改 AGENTS + CMakePresets + testing-gates.md 三处,光改本 plan 无效**。

## 0.1 决策(已与所有者对齐)

1. **Core 边界**:扩展能力面(不止修补) —— 修补现有承重件 + 补齐工业级 core 通常具备的基础设施层。
2. **Benchmark 程度**:完整体系 —— 机器可读 JSON 输出、baseline 快照管理、回归门禁(超阈报错)、从本地 ctest 分离。
3. **编排顺序**:**Benchmark 体系先行**。先装好"仪表表盘 + 门禁",再改"发动机"。每扩展一件 core 能力面,都能立即挂上基准防回归。
4. **门禁权威在本机**(2026-06-11 拍板):绝对性能门禁只在固定的本地基准机(Ryzen 7700 / MSVC)上跑,这台机是 baseline 权威源。**CI 不做绝对数字门禁**,只做"benchmark 能编能跑通 + 产出 JSON artifact 供看趋势",防止 benchmark 代码烂掉。

## 0.2 全局约束(两条主线都必须遵守)

- 遵守 `AGENTS.md` 非协商规则:`Result<T>` 错误处理、无静默 fallback、层依赖单向、组件纯数据、公共头自包含。
- 不做 shortcut 架构(规则 4):需要真概念就实现真地基或先报缺口,不用 magic constant/path hash 顶替。
- 新增公共 API 必配单元测试;**热路径 API 必配 benchmark**(本计划让这条从口号变成可执行门禁)。
- 改 `docs/architecture/**` front-matter 时走 archmap 流程(check/generate/check --generated/pytest/git diff --check)。
- **gate 契约的唯一事实源是 `docs/architecture/05-infrastructure/testing-gates.md`**;任何对默认/opt-in/perf gate 的改动都改它,不另起文档。
- 每个 batch 落地后用 `tools/run_with_watchdog.ps1` 包裹的 nmake 预设构建+ctest 验证后才算完成(A0 后默认用 `debug-nmake-no-benchmark`)。

## 0.3 全核硬化决策 + Core 硬化规约(2026-06-13 owner 拍板)

**决策(显式范围解冻,不隐藏)**:owner 判定 core 整体偏弱(不止数学件薄),决定**全核硬化**。把原 `B-Phase 7`
中被降级为"暂不做记账"的五根柱子 —— **容器 / 时间 / VFS / 日志 / 配置** —— 提升为一等公民阶段
(`B-Phase 8..12`)。这是相对"preserve & harden 冻结基线"的一次**显式范围解冻**,记于此处供追溯。
界限:**硬化既有弱柱属 harden,不新增上层功能**;networking 等真·逆金字塔项仍留在瘦身后的 backlog ledger。

> 评级依据(2026-06-13 逐根读源码核实,非快照推断):容器 ❌ 缺;时间 🟡 fixed-step 累加器
> 已在 `engine/application/fixed_step_accumulator.h`,但 core 无公共 time contract,`engine/platform/timer.h`
> 仍是唯一物理 frame ticker(delta/平滑/total/framecount);VFS 🟡 v0(mount/优先级/防穿越/规范化/
> owner-thread 有,但 read error 会 silent fallback,且缺 case/symlink/mtime/写策略);日志 🟡(已有
> category/per-level/file-line/sink[Console,File]/Flush,但 file sink 失败会 throw,缺 Result failure
> model、async sink/ring buffer/crash 接口);配置 🟡(已有 typed `CVar<T>`/registry/flags/TOML,但 registry
> 无锁且返回 live 引用,缺 worker 只读快照)。修正了早先草表把日志/配置低估为"基础"、把 fixed-step
> 误判为不存在的偏差。

**Core 硬化规约(全核硬化跨切规约,所有 B 阶段强制)**:任何 core 柱子在**写代码前**必须满足两条:

1. **显式声明概念轴** —— 即这根柱子里"必须分清、不能混"的对立维度。先在该柱的契约 doc 写明,再落代码。
   这是 owner 所说"工业化规范化"的本体:弱不在缺代码,而在没把概念轴显式立出来(反射 static/dynamic 是首例)。
2. **满足统一工业级 DoD**:概念轴声明 → 契约 doc(动 `architecture/**` front-matter 走 archmap)→ 公共 API 单测
   → 热路径 benchmark 入对应 compatibilityKey baseline(复用 A 主线设施,不重造框架)。

| 柱子 | 必须显式声明的概念轴 | 所在阶段 |
|---|---|---|
| 反射 Reflection | **静态(编译期:名字提取 / 类型推导 / 稳定哈希)vs 动态(运行期:注册表 / 属性元数据 / 字段访问)** | B3 |
| 内存 Memory | persistent / frame / tool / gpu-adjacent 域 | B1 |
| 类型身份 type-id | 持久稳定名 vs 编译期 `__FUNCSIG__` 解析名 | B3a |
| String-id | 持久身份 vs 运行期查找(禁止当 AssetId / SceneEntityId) | B5 |
| 句柄池 Handle pool | 底层 primitive vs owner-registry 查询 | B6 |
| 时间 Time | steady(物理时钟源) / game(暂停缩放) / fixed-step / frame-delta | B9 |
| VFS | not-found fallback vs read/open error、case / symlink / mtime / 写边界策略 | B10 |
| 日志 Logging | Result failure model vs exception、同步 vs async sink、sink 生命周期、crash 接口边界 | B11 |
| 配置 Config | owner-thread 可变 registry vs worker 只读快照 | B12 |
| 容器 Containers | allocator-aware vs 默认分配、allocator lifetime、域归属 | B8 |

**回溯适用**:本规约对**已在抓的** B1 / B3 同样生效 —— B3 这一轮必须把反射 static/dynamic 两轴拆明白
(并清掉 `14-serialization.md` 里 `duct::reflect` 幽灵 namespace 与落地代码 `duct::core` / `duct::serial` 的漂移),
不得再含糊带过。

## 0.4 B 阶段代码目录组织规约(防止 core 再堆大文件)

**强约束**:B8..B12 落代码时,不得把新概念继续堆进 `core.cpp` / `core.h` / `memory.h` / `log.cpp` /
`cvar.h` / `vfs.cpp` 这类门面或既有大文件。每个 core 柱子必须有清晰 owner 目录、清晰 public/private
文件边界、独立单测 target 和独立 benchmark target。

| 阶段 | owner 目录 | 允许新增/拆出的文件形状 | 禁止 |
|---|---|---|---|
| B8 containers | `engine/core/memory/` | `allocator_adapter.h`(template/alias/factory),必要时 `allocator_adapter.cpp` 放非模板 helper;B1 若新增 `allocation_desc.h`/`allocation_report.h` 可被 adapter 复用 | 把 STL adapter 塞进 `memory.h` 或 `allocator.h`;新造平行容器库 |
| B9 time | `engine/core/time/`(新增) | `time_types.h`, `fixed_step_accumulator.{h,cpp}`, `game_clock.{h,cpp}`,必要时 `time_state.h`;可有很薄的 `time.h` umbrella | 在 `engine/application/` 留第二套 accumulator;把 game-time 概念放进 `platform::Timer` |
| B10 VFS | `engine/core/io/` | `vfs.{h,cpp}` 保持 facade/编排;若加入 case/symlink/path policy,拆 `vfs_types.h`, `vfs_path.{h,cpp}`, `vfs_read_options.h` | 把 case/symlink/read-policy 全堆进 `vfs.cpp`;把 read error 压成 `FileNotFound` |
| B11 logging | `engine/core/log/` | `log.{h,cpp}` 保持 facade;同步 sink 留 `log_sinks.*`;async/ring/queue 拆 `async_log_sink.*`, `log_ring_buffer.*`, `log_queue.*` | 在 `log.cpp` 里混入 async 线程、ring buffer、queue、sink open failure policy |
| B12 config | `engine/core/config/` | live registry 仍归 `cvar.*`;snapshot 拆 `cvar_snapshot.{h,cpp}`;若 registry API 明显膨胀,再拆 `cvar_registry.{h,cpp}` | 把 worker snapshot、memory-ordering、owning string copy 继续塞进 `cvar.h` |

**CMake / test / benchmark 组织**:
- 每新增 core 文件必须同步 `engine/core/CMakeLists.txt` 的 target source list 与 `source_group(TREE ...)`;
  不允许只靠 IDE 自动发现。
- 单测仍放 `tests/unit/core/`,但按概念拆 target/source,例如 `test_memory_allocator_adapter.cpp`,
  `test_time.cpp`, `test_vfs_read_errors.cpp`, `test_log_failure_model.cpp`, `test_cvar_snapshot.cpp`;
  不继续无边界扩充现有 `test_vfs.cpp` / `test_log.cpp` / `test_cvar_simple.cpp`。
- benchmark 不放进 `tests/benchmark/math/`。新增 `tests/benchmark/core/` 及子目录
  (`memory/`, `time/`, `io/`, `log/`, `config/`)或等价清晰层级,每个 target 命名为
  `duct_bench_core_<pillar>_<case>`,复用 A 主线 per-target JSON 环境变量范式。
- benchmark CMake 链必须显式维护,不能假设 `math` 目录里的局部变量或 target 自动可见:
  - 新增 `tests/benchmark/core/<pillar>/` 时,同步 `tests/benchmark/CMakeLists.txt`
    的 `add_subdirectory(core)` 和 `tests/benchmark/core/CMakeLists.txt` 的 leaf
    `add_subdirectory(<pillar>)`。
  - 新增非 core benchmark(如 serialization)时,同步 `tests/benchmark/CMakeLists.txt`
    的对应 `add_subdirectory(<module>)`。
  - 每个 leaf `CMakeLists.txt` 必须自己设置 `_BENCH_OUT_DIR
    "${CMAKE_BINARY_DIR}/benchmark-results"` 并在 target 后 `unset(_BENCH_OUT_DIR)`;
    不允许依赖兄弟目录变量。

---

# 主线 A:性能基准体系(先行)

> 终态:任何承重子系统都能用统一谐波写基准,每个 benchmark 进程产出自己的机器可读 JSON 并聚合;在本地基准机上与同 compatibility-key 的 baseline 自动比对,超过相对回归阈值时本地门禁红灯;CI 只保证 benchmark 能编能跑并存趋势 artifact。

## A-Phase 0:preset / AGENTS / testing-gates 契约更新(先立约,再写码)

**问题**(reviewer P0-2):约束 agent 默认验证行为的是 `AGENTS.md` 的 "Run all tests" 命令和**已存在的权威 gate contract** `docs/architecture/05-infrastructure/testing-gates.md`。若只在本 plan 写排除 benchmark,后续 agent 仍按 AGENTS / testing-gates 跑全量,benchmark 照旧混进默认流。该 contract 的 §Performance Gates 已把 perf gate 列为 planned —— A 主线正是把它转 implemented。

**做什么**(三处同步改,不新建第二份 gate 文档):
1. **CMakePresets.json 新增 4 个 test preset**,字段写死(仿现有 `gpu` 白名单 `CMakePresets.json:360`,agent 照抄即可):
   - `debug-no-benchmark` / `debug-nmake-no-benchmark`(默认验证用,排除 benchmark):
     ```json
     "filter": { "exclude": { "label": "benchmark" } }
     ```
   - `debug-benchmark` / `release-benchmark`(只跑 benchmark):
     ```json
     "filter": { "include": { "label": "benchmark" } }
     ```
2. **改 `AGENTS.md` "Build & Test Commands"**:把 "Run all tests" 和本地 NMake gate 换成排除 benchmark 的 preset(`debug-no-benchmark` / `debug-nmake-no-benchmark`)。
3. **更新 `docs/architecture/05-infrastructure/testing-gates.md`**(走 archmap;它是 gate contract 的事实源):在 §Current Local Gates 写明默认本地 gate 用 no-benchmark preset、benchmark 是独立 opt-in gate(类比现有 GPU opt-in 段);§Performance Gates 从 planned 推进时同步该章节。

**产出/验收**:`AGENTS.md` + `testing-gates.md` 默认测试命令不再触发 benchmark;4 个新 preset 可用;无第二份 gate policy 文档。

## A-Phase 1:label 生效证明 + per-target JSON 输出 + 聚合器

**做什么**:
1. **第一步是证明而非新建**(reviewer P0-1):先跑 `ctest --preset debug -N -L benchmark` 证明 6 个 benchmark 已能被 label 选中(label 已挂,见 §0)。**若已生效则无需碰 `duct_add_gtest`**;只有证明未生效才去修。核心工作量在 A-P0 的 preset / 默认流隔离,不在挂 label。
2. 扩展 `bench_utils.h`(保留现有 `Measure<BatchCount>` 谐波,best/median/worst/checksum 已是良好基础):
   - 新增结构化结果收集:`BenchmarkCase{ name, group, ns_per_op(best/median/worst), ops_per_sec, iterations, batchCount, warmupIterations, checksum }`。`batchCount`/`warmupIterations` 是 **per-case**(实测各 case 的 iterations/BatchCount 不统一 —— iterations 在部分进程内不同、BatchCount 跨 target 为 7/8;无顶层 run 块,需给 `BenchmarkSummary` 加字段带出,详见 `batch-A1` spec §4.1/§4.1b)。
   - **每个 benchmark executable 写自己的 JSON**(reviewer P0-4):`build/<preset>/benchmark-results/<target>.json`。当前 6 个 benchmark 是独立 GTest 进程,CTest 并行跑时若写同一文件会互相覆盖,故必须 per-target。
   - JSON 头含 `schemaVersion`(防后续工具升级时 baseline 解析漂移)+ 环境指纹(见 A-P2 拆分)。
3. 新增聚合器 `tools/benchmark/collect_results.py`:把 `benchmark-results/<target>.json` 聚合成单个 `benchmark-results.json`,供门禁/artifact 消费。

**产出/验收**:`-N -L benchmark` 列出全部 6 个 benchmark;`-L benchmark` 跑完每个 target 产出独立 JSON;聚合器产出统一 `benchmark-results.json`(含 schemaVersion);数值与旧 printf 一致。

## A-Phase 2:baseline 快照管理 + 本机相对回归门禁(显式 mismatch 策略)

**做什么**:
1. baseline JSON 按 **compatibilityKey 分文件**(`docs/reference/benchmark/baselines/<compatibilityKey>.json`)。把现有 `math-baseline.md` 数值迁成结构化 baseline。**指纹拆两层**(reviewer P0-3):
   - `compatibilityKey`:os / compiler / config(Debug/Release)/ cpu-family / arch / SIMD feature set —— 决定能否比对。
   - `metadata`:commit、dirty flag、compiler full version、CPU brand string、power profile、sample count、warmup count —— 只记录,不参与匹配。
2. 比对工具(`tools/benchmark/`,**用 Python**,与 archmap 一致)**双模式,杜绝 silent fallback**(reviewer P0-3,呼应 AGENTS"禁止静默 fallback"):
   - `--gate`:找不到兼容 baseline **直接红灯**,提示"需创建/刷新 baseline"。**不静默跳过。**
   - `--trend-only`:允许跳过对比,但 JSON 里显式写 `comparisonStatus: "skipped_no_matching_baseline"`。
   - 比的是**相对回归比例**(非绝对值)。阈值可配置、可按 case 覆盖:Debug 宽(沿用 baseline 文档"Debug 只用于回归追踪"),Release 收紧。
3. "刷新 baseline"命令:显式人工动作,带 compatibilityKey 校验,防错机误刷。

**产出/验收**:本地基准机 `--gate` 能复现"故意写慢一个函数 → 红灯";换台机器 `--gate` 因无匹配 baseline 而**红灯并提示**(不是静默放行);`--trend-only` 在 JSON 标注 skipped 状态;刷新显式且带校验。

## A-Phase 3:CI 只做 benchmark 健康检查 + 趋势 artifact(不做绝对门禁)

**问题**:CI 是 ubuntu 共享 runner,抖动大、与本地基准机环境不同,绝对数字门禁不可靠(见 §0 实测)。

**做什么**:在 `ci.yml` 加 benchmark job(Linux,RelWithDebInfo/Release 预设):(a) `ctest -L benchmark` 确保 benchmark **能编译能跑通**(防腐烂);(b) 跑聚合器产出 `benchmark-results.json` 上传为 artifact 供看趋势;(c) 比对脚本以 `--trend-only` 运行(Linux compatibilityKey 无匹配 baseline → 标注 skipped,不红灯)。**绝对数字不卡 CI。**

**与 sanitizer 隔离**(reviewer P0-3):benchmark health job **独立于 ASan/UBSan 与 TSan job**;sanitizer/TSan 仍只跑 unit + non-GPU integration(`testing-gates.md:37-38` required gate 现状),**不进 benchmark** —— sanitizer 下性能数字无意义且可能极慢。benchmark job 只用 Release/RelWithDebInfo,目的仅验证 benchmark 可编译、可运行、可产出 JSON。

**产出/验收**:PR 触发 CI 能跑通 benchmark 并产出 artifact;benchmark 编译失败/崩溃 → CI 红灯;绝对性能数字不让 CI 红灯;sanitizer/TSan job 不含 benchmark。

---

# 主线 B:Core 地基扩展(B0 可并行;B1+ 待 benchmark 就绪)

> 终态:core 的非数学承重件从 v0/壳提升到工业级,且补齐工业引擎 core 通常具备的基础设施层。每件能力面落地即挂 benchmark(依赖主线 A)。
>
> **前置分档**:B0(纯 doc 契约)无代码前置,可与主线 A 并行立即开始;B1+(写代码 + 挂 benchmark)硬依赖 A0+A1+A2(需 A2 的 `--gate` 防回归)。详见 `core-foundation-and-benchmark-batch-breakdown.md` 主线 B 前置说明。
> 排序原则:**先立架构契约,再修补承重件,后扩展新能力面**。每个动 public 身份/生命周期边界的阶段,前置一个 architecture-doc 契约更新,避免实现先跑、契约后补。

## B-Phase 0:Core memory / lifetime 契约**核对**(非重写;契约多已存在,reviewer P0-6)

**问题(2026-06-13 实测纠正)**:B0 此前写成"更新/定义契约",但实测**契约已大量落地** —— `foundation-lifetime.md:96-210`
已有完整 "Memory Domain & Leak/OOM Contract"(§3.3 ReportLeaks/Shutdown 形状、§3.4 OOM=Fatal、domain taxonomy、
debugName 不落盘),`02-core-foundation.md:105-127` 已有 "Memory Contract" 节并标注 "Trigger condition met"。
若把 B0 当"从零写契约"派给 subagent,会**重写已存在的合同**,制造漂移。

**做什么**(核对,非重写):
1. **核对**现有契约(上述行号)与 B1 实现意图一致,不冲突。
2. **标注三态**:哪些契约**已完成**(domain taxonomy / OOM=Fatal / leak 形状已写)、哪些只是**待补齐**措辞、
   哪些仍是 **B1 代码前置**(契约已写但代码未落 —— `AllocationDesc` / `ReportLeaks()` 仍 planned)。
3. 仅在发现真实矛盾/缺口时改 front-matter,走 archmap 全流程。**禁止重写已存在的合同文档。**

**关键约束**:`foundation-lifetime.md:88-89` 析构必须 no-fail/no-throw —— B-P1 的泄漏报告必须服从这条。

## B-Phase 1:Memory — allocation domain + allocation record + 泄漏报告 + OOM policy(reviewer P0-5)

**问题**:三分配器丢弃 `debugName`,无域追踪,泄漏无抓手。但直接把 `Allocate` 签名改成 `Allocate(size, align, domain, debugName)` 会触碰**所有 allocator 子类 + 所有调用点 + virtual ABI**,原 plan 只提了 `DUCT_NEW` 宏迁移,遗漏了 virtual ABI、旧 API 兼容层、debugName 生命周期、Free 时元数据回收、OOM policy。

**做什么**:
1. **用 desc 结构体改 virtual API,旧签名做 inline adapter**(避免逐个调用点爆改):
   ```cpp
   struct AllocationDesc {
       std::size_t size;
       std::size_t alignment = 16;
       AllocationDomain domain = AllocationDomain::General;
       std::string_view debugName;
   };
   class Allocator {
   public:
       virtual void* Allocate(const AllocationDesc& desc) = 0;
       virtual void Free(void* pointer) = 0;
       virtual Result<AllocationReport> ReportLeaks() const = 0;
   };
   ```
   旧 `Allocate(size, alignment, debugName)` 保留为 inline adapter,内部构造 `AllocationDesc`,domain 默认 `General` —— 旧调用点**迁移期**零改动平滑编译。**但 `General` 不是长期归宿**:engine-owned 调用点(`engine/**`,实测仅 11 处)在落地时必须显式 audit 归类到具体 domain,`General` 只允许用于外部/未迁移边界或确无需细分的真正通用分配(见 `batch-B0` spec §3.1、breakdown B1.1)。不允许靠"不传即 General"把本该分类的分配永久藏进 General 桶。
   - 子类同步:`Allocate(const AllocationDesc&)` 改 virtual 后,`DefaultAllocator`/`LinearAllocator`/`PoolAllocator` 三个 `final` 子类都要 override;旧三参 `Allocate` 作为**基类非虚 inline adapter** 转调新 virtual,各子类需 `using Allocator::Allocate;` 暴露基类重载,避免 name hiding(见 breakdown B1 事实校正第 5 条)。
2. **debugName 生命周期**:明确 string 拷贝策略(`DefaultAllocator` 当前用 `unordered_map<void*, size_t>` 追踪;升级为 allocation record 时,`AllocationDesc::debugName` 使用 `std::string_view`,debugName 要么要求 static 字符串、要么 intern 成 string-id(见 B-P5),**不得直接存悬空 `std::string_view` 或 `const char*`**)。
3. `DefaultAllocator` 按域聚合:每域 current/peak/count,可枚举导出;Free 时回收 record。
4. **泄漏报告走显式 Shutdown,不走析构**:`ReportLeaks()` / 显式 `Shutdown()` 返回 `Result<AllocationReport>`;析构只做 no-throw 的日志/断言(服从 `foundation-lifetime.md:89`)。
5. **OOM policy**:显式定义(返回 `Result` 还是 `Fatal`?当前 `DefaultAllocator::Allocate` 是 `Fatal`,需在契约里固化或改为可选 policy)。
6. **挂 benchmark**(依赖 A):分配/释放吞吐、带域 record vs 不带的开销、多线程争用(mutex 路径)。

**为何先做**:上层已在用默认分配器;域追踪是后续所有内存敏感子系统(GPU、resource、physics)定位问题的前置。

## B-Phase 2:Scratch / Arena 分配器 + job 生命周期契约(reviewer P1-11)

**问题**:只有 per-frame LinearAllocator,无独立 scratch arena;`JobContext::scratchAllocator` 字段预留但全用默认(`job_system.cpp:342,851`)。JobSystem contract 已规定 job body 不得让 frame-local/transient 指针逃逸超过 counter 生命周期。

**做什么**:
1. 实现 scratch/arena 分配器(可嵌套 scope、RAII 回收),适配 per-worker。
2. 接上 `JobContext::scratchAllocator`,让预留字段变成真能力。
3. **补 job 生命周期契约**(写进 job-system 文档):scratch 内存生命周期 = 当前 job callback / job batch,**默认不得跨 job 保存**;nested scope 只能在同 worker / same job 内释放;workerIndex 复用时必须 reset/check high-water;debug 模式 poison 已释放 scratch。
4. 挂 benchmark:**nested scope、large transient、worker contention、reset cost**(不只 alloc/reset 吞吐)。

## B-Phase 3:Type-id 稳定名 + Reflection 属性访问 + enum 元数据(reviewer P1-8 提前 type-id)

**问题**:reflection 能注册但无字段读写、无 enum 反射;type hash 跨编译器加固原在 B-P6 收尾。但反射属性路径、序列化 schema、editor inspector **都需要稳定类型名**,先立 type identity 才能避免二次迁移。故把 type-id 提前到这里。

**做什么(按 3a→3b→3c 子序)**:
- **B-3a 稳定 type-id**:落地显式稳定名声明(`reflection_registry.h:94-123` 已规划 `DUCT_REFLECT_BEGIN_STABLE` 宏但未落地),需持久化的类型用硬编码稳定名而非依赖 `__FUNCSIG__` 解析。补跨编译器一致性测试。**另补两项防护**:(a) **type-hash collision 检测** —— 注册期两个不同类型产生相同 `StableTypeHash` 必须报错(`14-serialization.md:98` 已要求,落地它);(b) **stored type-name cross-check** —— 反序列化校验文件存的 type-name 与本地注册名一致,不只比 hash(防碰撞静默读错类型)。
- **B-3b Reflection metadata**(editor/runtime 用,**不碰持久格式**):`PropertyInfo` 字段读写 —— offset/size 的 typed get/set **只作 POD/standard-layout 快路径**;`std::string`/vector/`ResourceRef`/`SceneEntityId`/enum flags/custom validated property **必须走 accessor function 或 registered codec**。enum name↔value 注册。hints/constraints 执行。
- (序列化 schema 拆到 B-Phase 4,见下)
- 挂 benchmark:反射属性 get/set vs 直接字段访问的吞吐。

## B-Phase 4:Reflection-aware 序列化 pilot(reviewer P1-7,与 reflection 分层)

**问题**:原 plan 写"序列化逐步走向反射驱动",但 `identity-handles.md:80-87` 序列化边界规定:**长期持久格式只能保存 persistent IDs、纯数据字段、schema/format version**;runtime handle / borrowed pointer / cached handle / frame-local 地址**不得落盘**。**且 2026-06-13 实测发现实锤违规**:当前 binary serializer 已能持久化 runtime handle —— `binary_writer.cpp:276-279` 把 `EntityHandle` 打包成 u64 写盘,`binary_reader.cpp:421-428` 读回拆 index/generation;`PropertyType::EntityHandle` 有完整 codec 却无 gate 拦截。直接违反 `identity-handles.md:85-86` 与 AGENTS 规则 4。

**做什么**:把序列化与 reflection metadata **分层**,共享元数据但边界清晰,并把"runtime handle 不落盘"落成**机器强制 gate**:
1. **Serialization schema** 独立于 editor metadata:字段稳定名、字段 ID、schema version、rename/migration、**可持久化类型白名单**。
2. **persistent schema gate(非口号)**:persistent schema **默认禁止 `EntityHandle` / 任何 runtime handle / cached handle 落盘**,只有显式标记的 transient/test-only schema 才放行;gate 在 schema 注册/marshal 入口拦截,非靠人工记得不写。`ResourceRef<T>` 只落 `assetId`(`identity-handles.md:84`)。
3. **负向测试**:确保持久格式无法意外写入 runtime handle —— 给 persistent schema 喂含 `EntityHandle` 的类型 → 必须 static_assert 或注册期返 `Err`,不得静默打包成 u64。
4. 先做一个 pilot 类型验证"editor 与 serialization 共享 metadata 但 runtime-only 字段不落盘",再推广。
5. 挂 benchmark:反射驱动 marshal vs 手写 marshal 吞吐(确保无不可接受回归)。

## B-Phase 5:String-id(显式声明"非持久身份",reviewer P1-9)

**问题**:string-id 用于 domain/tag、资源名、事件名。但 `identity-handles.md:91` 禁止 path hash / filename hash / VFS path / runtime handle 变成稳定身份。string-id **是 runtime lookup / debug symbol,不是 AssetId / SceneEntityId / persistent reference**,必须写死这条边界。

**做什么**:实现 string-id,契约明确:
- **hash 位宽**:64-bit 起步,debug 下保留原文反查。
- **collision policy**:debug assert + explicit error;release 至少能检测 intern table collision(不静默)。
- **lifetime**:global / per-registry / frame-local intern table 三者分开。
- **threading**:owner-thread / mutex / immutable snapshot 三选一明确声明,不让 worker 随便 intern。
- **serialization**:落盘存原 string 或 stable GUID,**string-id 只做缓存字段**。
- 挂 benchmark:intern / 比较 / 反查吞吐。

## B-Phase 6:Generational pool primitive(先做 handle audit,reviewer P1-10)

**问题**:不同 handle 已有不同 invalid 值与 owner registry —— `EntityHandle`/`ResourceHandle<T>` 用 `{index,generation}` 空值 `{0,0}`,RHI handle invalid index 是 `0xFFFFFFFF`(`identity-handles.md:49-53,68-73`)。`:76` 强调 runtime handle 只能经 owner registry 查询,调用方不得拆字段推断布局。做成"统一一切的薄 wrapper"会违反这条。

**做什么**:**先 handle audit,再只提供底层 primitive,不强制迁移 public handle 类型**:
1. audit:哪些模块只需 `GenerationalPool<T>` 复用、哪些必须保留自定义 encoding、generation wrap 怎么处理、stale handle 诊断怎么暴露、debug name/owner domain/leak report 如何接 memory domain。
2. 线程安全由 owner registry 保证,**pool 默认不自称 thread-safe**。
3. 交付物标成"底层 generational pool primitive",ECS/RHI/resource 的 public handle 类型**不强制迁移**(遵守 AGENTS 规则 1 最小改动)。
4. 挂 benchmark:acquire/release/resolve 吞吐。

## B-Phase 7:Core backlog 拆分登记(瘦身后,仍真延后)

**问题**:全核硬化(§0.3)把原 B7 的 VFS / time / logging / config / containers 五项**提升为 B8..B12 正式阶段**,
故本节瘦身,只留真·逆金字塔、前置未齐的项,避免被误读为"core 还有大片没盖"。

**做什么**:登记仍延后、各待另开 plan 的项:
- **Networking 地基**:前置(memory 域 / handle pool / string-id)须先在 B 主线落地,逆金字塔,另开计划。
- **Crash/minidump 完整管线**:B11 只交付日志侧的 crash 接口 hook,完整 minidump 采集/符号化另开。
- **Diagnostics 深度**(trace 导出、远程 telemetry):profiler 已工业级,深度诊断非本轮。

(原五项去向见 §0.3 表:容器→B8、时间→B9、VFS→B10、日志→B11、配置→B12。)

## B-Phase 8:Allocator-aware 容器 / STL adapter(reviewer P1-12 提升)

**问题**:`std` 容器走全局 `new`,无法接 B1 的 allocation domain,内存敏感子系统(GPU/resource/physics)
无法把容器分配归域。这是 B1 域追踪落地后**必然需要**的配套件 —— 否则域追踪只覆盖手写 `Allocate`、漏掉容器。

**做什么**:
1. 提供 `duct::memory` 的 allocator adapter(满足 C++ `Allocator` 具名要求),把 `Allocator&` 桥进 `std::vector`/
   `std::unordered_map` 等;分配带 `AllocationDomain`,与 B1 record 打通。
2. **adapter lifetime 明确化**:adapter 持有 allocator 的**借用指针/引用**,不拥有 allocator;任何使用该
   adapter 的容器不得比 allocator owner 活得久。若容器需要跨 owner 生命周期,必须在该子系统建立自己的
   owner-owned allocator,不能默认退回 `GetDefaultAllocator()` 掩盖问题。
3. **禁止 silent General fallback**:domain-aware 容器必须由显式 factory/构造参数传入 `AllocationDomain`
   与 debug label;不得让默认构造悄悄落到 `General`。若低层 allocator traits 因标准要求需要默认构造,
   默认态只能是 debug 下不可用/断言态,不能可用地分配。
4. **C++ allocator 语义写成 contract**:定义 equality(同 allocator owner + 同 domain/debug policy 才相等),
   copy/move/swap propagation 策略,`select_on_container_copy_construction`,rebind 行为,以及 unequal allocator
   容器 swap/move 的允许/禁止边界。deallocate 必须由同一 adapter 语义释放,不得跨域释放。
5. **size/alignment 与 debugName 规则**:adapter 以 `n * sizeof(T)` 做 overflow-checked 字节数,alignment 用
   `alignof(T)`;debug label 以 `std::string_view` 传入并服从 B1 静态生命周期规则,不能保存临时字符串。
6. **不造平行容器库**(服从 AGENTS 规则 8:不为标准库加薄包):只提供 adapter + 少量带域别名/工厂
   (`DomainVector<T>` 等),不重写容器语义;不引入自研 vector/map。
7. 挂单测 + benchmark:adapter vs 默认分配的分配/释放开销、带域 record 的额外成本;单测必须覆盖
   `vector`/`unordered_map` 的 rebind、copy、move、swap、clear/destructor、unequal allocator 负向路径,
   以及 allocator owner 关闭后的误用检测。

**概念轴(§0.3)**:allocator-aware vs 默认分配、allocator lifetime、域归属。
**依赖**:**硬依赖 B1**(domain + record 是 adapter 的前提)、A2(benchmark gate)。

## B-Phase 9:Time — core `duct::time`(上收 app 层 fixed-step,补 steady / game / delta)

**问题(2026-06-13 实测纠正,此前表述有误)**:并非"core 没有时间"。fixed-step 累加器**已存在** ——
`engine/application/fixed_step_accumulator.h` 的 `duct::app::FixedStepAccumulator`(纯逻辑、无 engine 依赖、
已可单测,头注释明示 intentionally pure / no time source),且 `game_loop.cpp:89` 已在用
(`simAccumulator.Advance(frameDelta)`)。物理计时是 `engine/platform/timer.h` 的 `Timer`(delta/平滑/total/
framecount)。**真实问题是:fixed-step 在 application 层、未成为 core 公共 time contract;steady / game-time 两轴缺位。**

**做什么**(owner 2026-06-13 拍板:**core 立 `duct::time`,上收既有累加器而非从零造**):
1. **上收**:把 `FixedStepAccumulator` 的 fixed-step 语义提为 core `duct::time` contract;**补** game-time(pause/scale)
   + frame-delta 派生。保持"纯逻辑、不依赖 platform、可单测"(沿用现有 accumulator 的设计美德,不丢失)。
2. **application 层降为注入+编排**:`game_loop.cpp:89` 不再自持 fixed-step 数学,转调 core `duct::time`;
   迁移保持行为等价(回归测试锁定)。现有 `FixedStepAccumulator` 单测随之迁到 core。迁移完成后不得留下
   `duct::app` 与 `duct::time` 两套并行 accumulator;旧 application 文件要么删除/移动,要么只保留必要的
   include 迁移痕迹,不能形成兼容 shim。
3. **platform `Timer` 保留为底层 steady-clock 物理时钟源**,不持 game/fixed-step 概念。
4. 走 archmap:`02-core-foundation.md` 公共面新增 time;分层文档标明 fixed-step/game 概念在 core、物理时钟源在
   platform、application 只注入编排。
5. 挂 benchmark:fixed-step 推进、game-time scale、大量小步进开销。

**概念轴(§0.3)**:steady(物理,platform)/ game(可 pause/scale,core)/ fixed-step(core)/ frame-delta(派生)。
**依赖**:独立(不依赖 B1);软依赖 game-loop 注入、A2。**真·分层边界变更 + 既有代码上收,doc 先行走 archmap,迁移保行为等价。**

## B-Phase 10:VFS 硬化(read error contract 优先;case / symlink / mtime / 写边界)

**问题(2026-06-13 实测)**:`engine/core/io/vfs.h` 🟡 v0 —— mount / 优先级 / 防穿越 / 规范化 / owner-thread 有,
但缺工业级 FS 策略。**且头号问题是 silent fallback(实锤 `vfs.cpp:276-292` / `:347-363`)**:`ReadText`/`ReadBinary`
在高优先级 mount **打开失败 / size<0 / 读失败时一律 `continue` 跳下一个 mount**,最终统一报 `FileNotFound`。
后果:权限错误 / 文件损坏 / partial read 被掩盖,或静默读了低优先级 mount 的同名文件 —— 直接违反 AGENTS 规则 3。

**做什么**:
1. **read error contract(最高优先,排在 case/symlink 之前)**:fallback **仅允许用于"该 mount 下文件不存在"**;
   open 失败(权限/被占)、读失败、partial read、size<0 **必须立即返回显式 `Err`,不得 `continue` 掩盖**。
   ErrorCode 使用现有 `PermissionDenied`/`FileCorrupted`/`InvalidData`/`InvalidPath` 等表达真实根因,
   不得统一压成 `FileNotFound`。若要保留"继续试低优先级 mount",必须是**显式 policy 参数**(默认不静默跨越)。
2. **负向测试**:高优先级 mount 放打不开/损坏的文件 → 必须返回该错误,不得被低优先级同名好文件掩盖;真不存在才 fallback。
3. canonical virtual path + 显式 case policy(跨 Windows/Linux 一致,不靠底层 FS 默认)。
4. symlink policy:解析时显式跟随/拒绝,纳入防穿越(symlink 不得逃出 mount root)。
5. mtime/hash 失效探测钩子(供 resource 热重载;只定接口契约,不实现热重载)。
6. 写边界:引入写 API 则显式声明可写 mount + 原子写策略;否则契约固化"VFS 只读"。
7. 挂 benchmark:Resolve 吞吐(多 mount 优先级链)、规范化开销。

**概念轴(§0.3)**:**read 失败语义(not-found vs error,fallback 显式 policy)**、case / symlink / mtime / 写边界策略。
**依赖**:独立、A2。线程安全沿用 v0 owner-thread(本轮不升级内部同步,除非 audit 证明必需)。

## B-Phase 11:Logging 硬化(failure model 前置;再 async / ring / crash)

**问题(2026-06-13 实测)**:`engine/core/log/{log,log_sinks}.h` 已有 category + per-category level +
location-aware(file/line)+ sink 抽象(Console/File)+ Flush。弱点不在基础设施,在**错误模型**与并发/崩溃路径:
**`FileSink` 打不开文件直接 `throw std::runtime_error`(实锤 `log_sinks.cpp:76`)—— 异常穿过 core API,违反
core 的 Result/no-exception 风格**;`Init`/`Shutdown`/`AddSink` 全 `void` 无法表达失败;所有 sink 同步写、无 ring
buffer、无 crash 时的 flush/dump 接口。

**做什么**:
1. **failure model(前置,先于 async)**:(a) sink 创建失败用 `Result` 表达,**消除 `log_sinks.cpp:76` 的 throw**,
   禁止异常穿过 core API;(b) 默认 file sink 打不开时 `Init()` 返回 `Err`,由 Application/工具入口决定是否
   `Fatal` 或显式降级到 console-only;core logging 自身不得静默禁用 file sink;(c) `AddSink` 等返 `Result`。
2. **async sink**:后台线程消费,热路径只入队;**满队禁 silent drop —— 至少维护 lost-count + 显式 drop policy**
   (丢弃 vs 阻塞);有序性保证声明。
3. **ring buffer**:固定容量内存环形缓冲,供 crash 时 dump 最近 N 条。
4. **crash 路径**:**不能只依赖异步线程** —— 须有同步、低分配的 emergency flush 路径(崩溃时异步线程可能已死);
   完整 minidump 管线留 B7 ledger。
5. **sink 生命周期**:async sink 启停对齐 `Init()`/`Shutdown()`;Shutdown 必须 drain 队列。
6. 挂 benchmark + failure-path 测试:同步 vs async 入队开销、ring buffer 写吞吐、sink 打不开返 Result 而非 throw。

**概念轴(§0.3)**:**错误模型(Result vs 异常,失败策略显式)**、同步 vs async sink、sink 生命周期、crash 同步 emergency 路径。
**依赖**:软依赖 threading-model(async sink 线程归属);crash hook 与 B7 minidump ledger 对接点。

## B-Phase 12:Config 硬化(thread-safety:owner-only mutation + worker 只读快照)

**问题(2026-06-13 实测纠正,此前把问题说轻了)**:`engine/core/config/cvar.h` 已有 typed `CVar<T>` + registry +
flags + TOML。真正问题**不是"`std::map` 慢"** —— grep 确认 `CVarRegistry` **完全没有锁**(无 mutex/atomic)。实际风险:
(a) **worker 线程读 CVar = data race**(registry 与 `CVar::value_` 无同步);(b) `Get()` 返回 **live `CVarBase&` 引用**,
而 `CVar` 析构即 `Unregister`(`cvar.h:109`)—— 引用可能悬挂;(c) mutation / publish / snapshot 边界未定义。

**做什么**:
1. **owner-only mutation**:CVar registry 只允许 owner thread 修改/注册/注销;worker 不得直接触碰 registry 或 live 引用。
2. **immutable snapshot**:worker 只能读主线程发布的不可变快照(值拷贝,非 live 引用),无锁;消除 data race 与悬挂引用。
3. **发布时机 + memory ordering**:显式声明 snapshot 在哪个 frame boundary 发布,worker 在 job 期间看到一致快照;
   发布/读取使用清晰的 acquire-release 或 owner-thread handoff contract,不靠"读起来没事"。
4. **value 类型**:明确快照支持哪些 value 类型(现有 int/float/bool/string/float4),非平凡类型的拷贝策略;
   snapshot 内字符串必须 owning copy,不得保存 `std::string_view` 指向 live CVar。
5. **mutability 规则**:`RequiresRestart` / runtime-mutable 规则;标 RequiresRestart 的改动不进当前快照(符合现有语义)。
6. 挂 benchmark + 并发测试:快照读 vs registry 读吞吐、发布开销、worker 只读快照无 race。

**概念轴(§0.3)**:owner-thread 可变 registry vs worker 只读 immutable snapshot;live 引用 vs 值快照。
**依赖**:软依赖 threading-model(快照可见性);软依赖 jobs(worker 读取方)。

---

# 编排与依赖关系

```
时间线 / DAG →
A0 preset/AGENTS隔离契约 ─► A1 label证明+per-target JSON+聚合 ─► A2 baseline schema+gate/trend双模式 ─┬─► A3 CI健康检查+artifact
                                                                                                      │
                                                                                                      ▼
                                                                                       B1+ 代码落地时必须挂 benchmark gate

B0 memory/lifetime契约核对 ─► B1 memory域+record+泄漏+OOM ─┬─► B2 scratch/arena+job生命周期
                                                            ├─► B6 generational pool primitive
                                                            └─► B8 allocator-aware adapter

B3 type-id+reflection属性+enum ─► B4 reflection-aware序列化pilot
B5 string-id(非持久身份) ⇄ B1/B8 debugName intern 软协调

B9  time duct::time      (doc-first;代码迁移依赖 A2 gate,软依赖 game-loop 注入)
B10 VFS read-error harden(doc-first;代码落地依赖 A2 gate)
B11 logging failure model(doc-first;async/ring 软依赖 threading-model)
B12 config snapshot      (doc-first;worker 读快照软依赖 threading/jobs)
B7  backlog ledger       (记账,无代码)
```

- **硬依赖**:
  - A1 的隔离生效依赖 A0 改了 AGENTS/preset(否则 agent 默认流仍跑 benchmark)。
  - B1+ 挂 benchmark 依赖 A2 `--gate` 就绪,所以 **B1+ 需 A0+A1+A2 先完成;B0(纯 doc 契约)不受此约束,可与主线 A 并行**(见上文 B 主线前置分档)。
  - 每个动 public 身份/生命周期的 B 阶段依赖其前置契约 doc:B1←B0;B4/B5/B6 ← `identity-handles.md` 既有边界(无需新建,但实现须服从)。
  - **全核硬化(§0.3)**:B8 硬依赖 B1(域+record 是 adapter 前提);B8..B12 的代码落地全挂 A2 benchmark gate。B9/B10/B11/B12 可先写 doc/spec,但不能在 A2 前声称完成代码阶段。
- **软依赖**:B1(domain)与 B5(string-id)/B8(adapter debug label)在 debugName intern 上协调;B3(type-id)是 B4(序列化 schema)的前置;B2(scratch)对接 jobs 的 `scratchAllocator`。B9 软依赖 game-loop 注入物理 dt;B11/B12 软依赖 threading-model;B12 软依赖 jobs(worker 读取方)。
- **顺序变更说明**(相对初版):type-id 从末尾 B-P6 提前到 B3(reviewer P1-8,身份要先立);reflection 拆成 metadata(B3)与序列化 schema(B4)两层(reviewer P1-7);新增 A0 契约前置(P0-2)、B0 契约前置(P0-6)、B7 backlog 登记(P1-12);**全核硬化(§0.3,2026-06-13)把原 B7 五项提为 B8..B12 正式阶段。**
- **network 地基**:本计划**不含**。它在金字塔更上层(L12 幽灵),且 memory 域、handle pool、string-id 这些 core 件是它的前置。待 B 主线推进后另开计划。

# 非目标

- 不重写 math 库(已有独立的 `math-library-maturity-plan.md`)。
- 不动 profiler(🟢 已工业级)。
- 不接 ECS Scheduler↔JobSystem(独立工作,见记忆 `ecs-jobs-wiring-pump-gap`);本计划只在 B-P2 对接 scratchAllocator 字段。
- 不搭 networking(前置未齐,逆金字塔)。
- 不为 GPU 内存做 VMA(属渲染层 plan,见 `docs/architecture/01-core/03g-gpu-memory.md`)。

# Benchmark 覆盖面:当前边界与未来扩展契约(写 plan 的 agent 必读)

> 本段是 benchmark 覆盖面的**权威登记**。任何后续展开 vulkan / resource / serialization 等
> **非 core 实心模块**功能的 plan,作者(含次级 agent)**必须**先读本段并据此主动纳入 benchmark,
> **不需要仓库所有者临场提醒**。

**当前覆盖(2026-06-12 实测)**:6 个 benchmark 全部在 `tests/benchmark/math/`、全部 `LIBS duct_core`,
只覆盖 core 的 **math 子系统**(vec3/mat4/simd/noise/bvh/culling —— 其中 bvh/culling 测的是 core 内的
几何/剔除数学原语,**不是** `scene_renderer` 的 ECS 剔除路径)。core 非数学件与 math 以外所有模块当前
**无性能测试**。

**这是有意的两类"暂时没有",不要混淆**:
1. **core 非数学件(memory/reflection/string-id/handle…)** —— "还没轮到"。B 主线每扩展一件 core 能力面
   **当场挂 benchmark**(见各 B 阶段"挂 benchmark"条 + §每阶段统一验收清单第 1 点)。属计划内,会陆续补齐。
2. **上层/旁侧实心模块(rhi/vulkan/scene_renderer/resource/serialization/postprocess/gpu_upload…)** ——
   现阶段**有意不补**。理由:引擎处"地基扎实、上层未盖"的早期形状(见 `CODEBASE_REALITY.md`),且 owner
   当前阶段是"preserve & harden、冻结范围"(见记忆 `project-phase-preserve-and-harden`)。**现在不主动铺。**

**未来扩展契约(关键 —— 这是本段存在的理由)**:当某个**非 core 实心模块的功能 plan 被展开**时
(例如:给 vulkan 做 staging ring / pipeline cache、给 resource 做异步加载 / 热重载、给 serialization 做
反射驱动 marshal 或 v1→v2 迁移 reader),该 plan **必须**把该模块的**热路径 benchmark** 列为交付物之一,
复用 A 主线已建好的通用设施(`tests/benchmark/<module>/`、`bench_utils.h`、per-target JSON、
compatibilityKey baseline、`--gate`/`--trend-only` 门禁),**无需重新发明基准框架**。已知值得测的热路径(非穷举):
- **serialization**:二进制读/写吞吐、反射驱动 marshal vs 手写 marshal(B-Phase 4 已要求,见上)、CRC-32。
- **resource**:资产加载吞吐、AssetRegistry/ResourceRegistry 查询。
- **rendering/vulkan**:GPU 上传吞吐(当前同步 submit+wait,无 staging ring)、descriptor 分配。
- **rendering/scene_renderer**:ECS 驱动 draw command 收集、CPU AABB 视锥剔除(与 core 的 culling 数学基准区分)。

这条契约不立即触发任何实现;它只保证**"该有 benchmark 时,plan 作者主动知道要有",而不是事后被提醒补**。
若展开此类 plan 时省略了 benchmark 交付物,即视为遗漏本契约。

# 每阶段统一验收清单

每个 Phase 落地为 batch spec 后,完成定义为:
1. 公共 API 配单元测试,热路径 API 配 benchmark 并入对应 compatibilityKey 的 baseline。
2. `tools/run_with_watchdog.ps1` 包裹的 nmake 预设:configure + build + `ctest --preset debug-nmake-no-benchmark` 全绿(A0 后;A0 前仍用现命令)。
3. 涉及架构 front-matter 的走 archmap 全流程。
4. 在本地基准机跑真正的门禁 preset + 比对脚本(**门禁优先 Release/RelWithDebInfo,Debug 数字只当趋势参考**):
   ```powershell
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure
   python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
   python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
   ```
   对新增基准项无意外相对回归。(CLI 形式以 `batch-A2` spec §5.1 为准:`--gate --results <file> --baseline-dir <dir>`。)
5. 文档更新:受影响模块的架构文档 + 本计划进度勾选。
