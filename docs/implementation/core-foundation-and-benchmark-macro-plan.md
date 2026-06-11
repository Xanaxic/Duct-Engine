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
- 性能基准现状:唯一框架是自研 `bench_utils.h`(chrono 谐波,GTest 集成,`tests/benchmark/math/bench_utils.h`);**只有 math 有基准**;baseline 是一次性 markdown 表(`docs/benchmark/math-baseline.md`),**无机器可读输出、无回归门禁**;benchmark 编进 ctest 树(`tests/CMakeLists.txt:3`)。
- **实测纠正(2026-06-11,曾误判)**:
  - benchmark target **未挂任何有效 label**(`tests/benchmark/math/CMakeLists.txt` 的 `LABELS benchmark` 无消费方,grep 无命中)。
  - **CI 从不跑 benchmark**:`.github/workflows/ci.yml` 只跑 `-L unit` 与 `-L integration -LE "gpu|window|vulkan"`(`ci.yml:84,87,118,121,152,155`),benchmark 不带这些 label,天然漏掉。
  - 但 **本地 `ctest --preset debug`(无 `-L` 过滤)会跑全部测试,含 benchmark** —— 本地全量跑会触发性能测试,慢。"从 ctest 分离"对本地是真需求,对 CI 无意义。
  - **现成范本**:`gpu` label 已用 test-preset 的 `filter.include.label` 做白名单隔离(`CMakePresets.json:360`)。benchmark 应复用同一范式,无需发明新机制。
  - **环境错配**:CI 全在 `ubuntu-latest`(gcc/clang),而 baseline 记的是 Windows MSVC / Ryzen 7700。GitHub 共享 runner 性能抖动大、型号不固定,**在 CI 上跑绝对 ns 数字做门禁不可靠**。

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
- 每个 batch 落地后用 `tools/run_with_watchdog.ps1` 包裹的 nmake 预设构建+ctest 验证后才算完成。

---

# 主线 A:性能基准体系(先行)

> 终态:任何承重子系统都能用统一谐波写基准,产出机器可读 JSON;在本地基准机上与同环境 baseline 自动比对,超过相对回归阈值时本地门禁红灯;CI 只保证 benchmark 能编能跑并存趋势 artifact。

## A-Phase 1:基准 harness 工业化 + 用 label 白名单从本地 ctest 隔离

**问题**:本地 `ctest --preset debug`(无 `-L` 过滤)会跑全部测试含 benchmark,慢且无意义;结果只 printf,无法机器消费。(注:CI 用 label 白名单,本来就跑不到 benchmark,故此问题只针对本地。)

**做什么**:
1. **复用现成 label 白名单范式,不发明新机制**。给所有 benchmark target 真正挂上 `benchmark` label(经 `duct_add_gtest` 的 `LABELS` 参数,`cmake/DuctTests.cmake:41` 已会写进 ctest 属性 —— 当前注释写了但需核实是否真生效)。本地全量跑改用 `ctest --preset debug -LE benchmark` 排除;跑基准用 `ctest --preset debug -L benchmark`。可选:加一个 `benchmark` test-preset 仿 `gpu` 的 `filter.include.label`(`CMakePresets.json:360` 范本)。
2. 扩展 `bench_utils.h`(保留现有 `Measure<BatchCount>` 谐波,best/median/worst/checksum 已是良好基础):
   - 新增结构化结果收集:`BenchmarkCase{ name, group, ns_per_op(best/median/worst), ops_per_sec, iterations, checksum }`。
   - 新增 JSON 输出器:跑完写 `build/<preset>/benchmark-results.json`,文件头含**环境指纹**(编译器+版本、预设、配置 Debug/Release、CPU 标识)。
3. 提供统一收集入口,把所有 `BenchmarkCase` 汇总落 JSON。

**产出/验收**:`ctest --preset debug -LE benchmark` 不跑性能测试;`-L benchmark` 能跑全部基准并产出带环境指纹的 `benchmark-results.json`;现有 6 个 math benchmark 迁到结构化输出且数值与旧 printf 一致。

## A-Phase 2:baseline 快照管理 + 本机相对回归门禁

**做什么**:
1. 定义 baseline JSON 格式(提交进仓库,`docs/benchmark/baselines/<os>-<compiler>-<config>.json`),**按环境分文件**,文件头写环境指纹。把现有 `math-baseline.md` 的数值迁成结构化 baseline(Windows/MSVC/Debug 那份)。
2. 写比对工具(`tools/` 下,**用 Python** —— 与 archmap 工具链一致,`ci.yml` 已装 Python):读 `benchmark-results.json`,**只跟同指纹 baseline 比**;指纹不匹配则跳过门禁(只记录不红灯)。按 group/case 计算**相对回归比例**(非绝对值),超阈值退出码非零。阈值可配置、可按 case 覆盖:Debug 阈值宽(波动大,沿用 baseline 文档"Debug 只用于回归追踪"的立场),Release 收紧。
3. 提供"刷新 baseline"命令(显式人工动作,带环境指纹校验,防止在错误机器上误刷)。

**产出/验收**:在本地基准机能复现"故意写慢一个 math 函数 → 门禁红灯";换台机器跑指纹不匹配 → 门禁自动跳过而非误报;baseline 刷新显式且带环境校验。

## A-Phase 3:CI 只做 benchmark 健康检查 + 趋势 artifact(不做绝对门禁)

**问题**:CI 是 ubuntu 共享 runner,抖动大、与本地基准机环境不同,绝对数字门禁不可靠(见 §0 实测)。

**做什么**:在 `ci.yml` 加一个 benchmark job(Linux,RelWithDebInfo/Release 预设):(a) `ctest -L benchmark` 确保 benchmark **能编译能跑通**(防 benchmark 代码腐烂);(b) 上传 `benchmark-results.json` 为 artifact 供人工看趋势。**不调用 A-P2 的门禁脚本卡数字**(或调用时因 Linux 指纹无匹配 baseline 而自动跳过)。

**产出/验收**:PR 触发的 CI 能跑通 benchmark 并产出 artifact;benchmark 代码若编译失败/崩溃则 CI 红灯;但绝对性能数字不会让 CI 红灯。

---

# 主线 B:Core 地基扩展(benchmark 就绪后展开)

> 终态:core 的非数学承重件从 v0/壳提升到工业级,且补齐工业引擎 core 通常具备的基础设施层。每件能力面落地即挂 benchmark(依赖主线 A)。
> 排序原则:**先修补已存在的承重件(风险最高、上层已依赖),再扩展新能力面(风险递增)**。

## B-Phase 1:Memory — allocation domain / tag / 泄漏报告(修补,最高优先)

**问题**:三个分配器把 `debugName` 直接丢弃,无法按域追踪内存,资源量上去后泄漏无抓手。这是诊断里点名的承重缺口。

**做什么**:
1. 引入 **allocation domain/tag** 概念(枚举或 string-id;与 B-Phase 4 的 string-id 协调):`Allocate(size, align, domain, debugName)`,域是粗粒度类别(Render/Resource/Scene/Scratch/...)。
2. `DefaultAllocator` 按域聚合统计:每域的 current/peak/count,可枚举导出。
3. **泄漏报告**:Shutdown 时若某域仍有未释放分配,产出结构化报告(域、字节、count、debugName 列表),用 `Result`/日志暴露,不静默。
4. 保持现有 `DUCT_NEW`/`DUCT_DELETE` 宏 ABI 不破坏(域可有默认值,旧调用点平滑迁移)。
5. **挂 benchmark**(依赖 A):分配/释放吞吐、带域追踪 vs 不带的开销、多线程争用(DefaultAllocator 的 mutex 路径)。

**为何先做**:已有上层在用默认分配器;域追踪是后续所有内存敏感子系统(GPU、resource、physics)定位问题的前置。

## B-Phase 2:Scratch / Arena 分配器(修补缺口)

**问题**:只有 per-frame LinearAllocator,无独立 scratch/临时 arena;JobContext 已预留 `scratchAllocator` 字段但全用默认(`job_system.cpp:342, 851`)。

**做什么**:
1. 实现 scratch/arena 分配器(可嵌套 scope、RAII 回收),适配 per-worker 使用。
2. 接上 `JobContext::scratchAllocator`(让预留字段变成真能力)。
3. 挂 benchmark:scratch alloc/reset 吞吐 vs DefaultAllocator。

## B-Phase 3:Reflection — 从壳提到可用(修补)

**问题**:reflection 能注册但无字段读写、无 enum 反射、hints 不执行;序列化是手写 marshal 而非反射驱动(`type_registry.h:74-112`)。

**做什么**:
1. 给 `PropertyInfo` 补字段读写访问(基于 offset/size 的 typed get/set,或函数指针),让运行时能按属性读写组件。
2. enum 反射注册(name↔value)。
3. 让序列化逐步走向反射驱动(至少新类型可声明式注册而非手写 reader/writer),与 `serialization` 模块协调。
4. 与 type hash 加固协调(见 B-Phase 6)。
5. 挂 benchmark:反射驱动 marshal vs 手写 marshal 的吞吐对比(确保反射不带来不可接受的回归)。

## B-Phase 4:String-id / 稳定字符串(扩展能力面)

**问题**:工业引擎 core 普遍需要 interned string-id(快速比较、稳定哈希、调试可还原),当前缺失;domain/tag、资源名、事件名都会用到。

**做什么**:实现 string-id(哈希+interning 表,debug 下可反查原文),与 core/hash 协调(复用 FNV/已有 hash)。挂 benchmark:intern/比较/反查吞吐。

## B-Phase 5:Handle pool(扩展能力面)

**问题**:JobSystem 已自带 generation-slot 句柄(`job_system.cpp:296` Slot),但是私有实现;resource/scene/ecs 各自造句柄。工业 core 应有可复用的 generational handle pool。

**做什么**:抽出通用 generational handle pool(index+generation,stale 检测),供多模块复用。**注意**:这是重构敏感项,需先确认各模块句柄语义可统一,不可统一则只提供组件不强制迁移(遵守规则 1 最小改动)。挂 benchmark:acquire/release/resolve 吞吐。

## B-Phase 6:Type-id 跨编译器加固(扩展能力面/收尾)

**问题**:type hash 依赖编译期解析编译器签名字符串,虽有 static_assert 自检,但长期持久化资产格式需要更强保证(`reflection_registry.h:94-123` 已规划 `DUCT_REFLECT_BEGIN_STABLE` 宏但未落地)。

**做什么**:落地显式稳定名声明机制(让需持久化的类型用硬编码稳定名而非依赖签名解析),与 reflection(B-Phase 3)统一。补跨编译器一致性测试。

---

# 编排与依赖关系

```
时间线 →
A-P1 harness+label隔离 ──► A-P2 baseline+本机门禁 ──► A-P3 CI健康检查(可选)
                              │
                              ▼ (本机门禁就绪后,每个 B 阶段落地即挂基准)
B-P1 memory域/泄漏 ─► B-P2 scratch/arena ─► B-P3 reflection ─► B-P4 string-id ─► B-P5 handle pool ─► B-P6 type-id加固
```

- **硬依赖**:B 全线挂 benchmark 依赖 A-P2 门禁就绪。所以 A-P1+A-P2 必须先完成。
- **软依赖**:B-P1(domain)与 B-P4(string-id)在 tag 表示上协调;B-P3(reflection)与 B-P6(type-id)在类型稳定名上协调;B-P2(scratch)与 jobs 的 `scratchAllocator` 字段对接。
- **network 地基**:本计划**不含**。它在金字塔更上层(L12 幽灵),且 memory 域、handle pool、string-id 这些 core 件是它的前置。待 B 主线推进后另开计划。

# 非目标

- 不重写 math 库(已有独立的 `math-library-maturity-plan.md`)。
- 不动 profiler(🟢 已工业级)。
- 不接 ECS Scheduler↔JobSystem(独立工作,见记忆 `ecs-jobs-wiring-pump-gap`);本计划只在 B-P2 对接 scratchAllocator 字段。
- 不搭 networking(前置未齐,逆金字塔)。
- 不为 GPU 内存做 VMA(属渲染层 plan,见 `docs/architecture/01-core/03g-gpu-memory.md`)。

# 每阶段统一验收清单

每个 Phase 落地为 batch spec 后,完成定义为:
1. 公共 API 配单元测试,热路径 API 配 benchmark 并入对应环境的 baseline。
2. `tools/run_with_watchdog.ps1` 包裹的 nmake 预设:configure + build + `ctest -LE benchmark` 全绿。
3. 涉及架构 front-matter 的走 archmap 全流程。
4. 在本地基准机跑 `ctest -L benchmark` + A-P2 门禁脚本,对新增基准项无意外相对回归。
5. 文档更新:受影响模块的架构文档 + 本计划进度勾选。
