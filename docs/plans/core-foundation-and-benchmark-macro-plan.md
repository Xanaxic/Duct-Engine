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

## B-Phase 0:Core memory / lifetime 契约更新(先改 doc,reviewer P0-6)

**问题**:`02-core-foundation.md:101,103` 明确写了 domain / leak-OOM 的**触发前置条件**("only after code needs distinct domains" / "only where ownership and shutdown phases are explicit")。B-P1 设为最高优先合理,但必须先在架构文档里声明"触发条件已满足"并固化契约,否则实现违反自己的架构 doc。

**做什么**:更新 `02-core-foundation.md` 与 `foundation-lifetime.md`(走 archmap 全流程),定义:allocator owner 是谁、domain taxonomy(粗粒度类别清单)、`Shutdown()`/`ReportLeaks()` 时机、OOM policy、tool-domain vs runtime-domain 边界。**关键约束**:`foundation-lifetime.md:88-89` 已规定可失败释放只在显式 `Shutdown()`/`Flush()` 返回 `Result`,**析构必须 no-fail/no-throw** —— B-P1 的泄漏报告必须服从这条。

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
2. **debugName 生命周期**:明确 string 拷贝策略(`DefaultAllocator` 当前用 `unordered_map<void*, size_t>` 追踪;升级为 allocation record 时,debugName 要么要求 static 字符串、要么 intern 成 string-id(见 B-P5),**不得直接存悬空 `const char*`**)。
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
- **B-3a 稳定 type-id**:落地显式稳定名声明(`reflection_registry.h:94-123` 已规划 `DUCT_REFLECT_BEGIN_STABLE` 宏但未落地),需持久化的类型用硬编码稳定名而非依赖 `__FUNCSIG__` 解析。补跨编译器一致性测试。
- **B-3b Reflection metadata**(editor/runtime 用,**不碰持久格式**):`PropertyInfo` 字段读写 —— offset/size 的 typed get/set **只作 POD/standard-layout 快路径**;`std::string`/vector/`ResourceRef`/`SceneEntityId`/enum flags/custom validated property **必须走 accessor function 或 registered codec**。enum name↔value 注册。hints/constraints 执行。
- (序列化 schema 拆到 B-Phase 4,见下)
- 挂 benchmark:反射属性 get/set vs 直接字段访问的吞吐。

## B-Phase 4:Reflection-aware 序列化 pilot(reviewer P1-7,与 reflection 分层)

**问题**:原 plan 写"序列化逐步走向反射驱动",但 `identity-handles.md:80-87` 序列化边界规定:**长期持久格式只能保存 persistent IDs、纯数据字段、schema/format version**;runtime handle / borrowed pointer / cached handle / frame-local 地址**不得落盘**。直接让反射驱动序列化有把 runtime-only 字段误写进持久格式的风险。

**做什么**:把序列化与 reflection metadata **分层**,共享元数据但边界清晰:
1. **Serialization schema** 独立于 editor metadata:字段稳定名、字段 ID、schema version、rename/migration、**可持久化类型白名单**。
2. 反射驱动只作用于白名单内 POD 字段;`ResourceRef<T>` 只落 `assetId`(`identity-handles.md:84`),`EntityHandle` 不作持久引用(`:85-86`)。
3. 先做一个 pilot 类型验证"editor 与 serialization 共享 metadata 但 runtime-only 字段不落盘",再推广。
4. 挂 benchmark:反射驱动 marshal vs 手写 marshal 吞吐(确保无不可接受回归)。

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

## B-Phase 7:Core backlog 拆分计划(暂不做但已登记,reviewer P1-12)

**问题**:本 macro plan 聚焦 memory/reflection/string-id/handle/type-id,但 Core Foundation 还含 VFS / logging / config-CVar / time / diagnostics,且 `02-core-foundation.md` 已注明 VFS 是 owner-thread v0 无内部同步、Architecture Gap Audit P2 把 logging/VFS/path/time 列为后续 hardening。不登记会让人误以为 core 工业化已全覆盖。

**做什么**:在本 plan 登记"暂不做但已知"的 Core backlog,各自待另开 plan:
- **VFS**:canonical virtual path、case policy、symlink policy、mtime/hash policy。
- **Time split**:steady time / game time / simulation fixed step / frame delta。
- **Logging diagnostics**:async sink、ring buffer、category filter、crash/minidump 前置接口。
- **CVar/config snapshot**:worker read-only snapshot,避免热路径锁。
- **Allocator-aware containers / STL adapter**:memory domain(B-P1)落地后必然需要。

---

# 编排与依赖关系

```
时间线 →
A0 preset/AGENTS隔离契约 ─► A1 label证明+per-target JSON+聚合 ─► A2 baseline schema+gate/trend双模式 ─► A3 CI健康检查+artifact
                                                                      │
                                                                      ▼ (本机 --gate 就绪后,每个 B 阶段落地即挂基准)
B0 memory/lifetime契约更新 ─► B1 memory域+record+泄漏+OOM ─► B2 scratch/arena+job生命周期 ─► B3 type-id+reflection属性+enum ─► B4 reflection-aware序列化pilot ─► B5 string-id(非持久身份) ─► B6 generational pool(先audit) ─► B7 core backlog拆分
```

- **硬依赖**:
  - A1 的隔离生效依赖 A0 改了 AGENTS/preset(否则 agent 默认流仍跑 benchmark)。
  - B1+ 挂 benchmark 依赖 A2 `--gate` 就绪,所以 **B1+ 需 A0+A1+A2 先完成;B0(纯 doc 契约)不受此约束,可与主线 A 并行**(见上文 B 主线前置分档)。
  - 每个动 public 身份/生命周期的 B 阶段依赖其前置契约 doc:B1←B0;B4/B5/B6 ← `identity-handles.md` 既有边界(无需新建,但实现须服从)。
- **软依赖**:B1(domain)与 B5(string-id)在 debugName intern 上协调;B3(type-id)是 B4(序列化 schema)的前置;B2(scratch)对接 jobs 的 `scratchAllocator`。
- **顺序变更说明**(相对初版):type-id 从末尾 B-P6 提前到 B3(reviewer P1-8,身份要先立);reflection 拆成 metadata(B3)与序列化 schema(B4)两层(reviewer P1-7);新增 A0 契约前置(P0-2)、B0 契约前置(P0-6)、B7 backlog 登记(P1-12)。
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
