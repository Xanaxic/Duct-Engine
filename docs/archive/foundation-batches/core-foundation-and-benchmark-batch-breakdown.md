# Batch 拆分:Core 地基扩展 + 性能基准体系

> 文档性质:可执行 batch 级拆分,派生自 `core-foundation-and-benchmark-macro-plan.md`(宏观主线)。
> 制定日期:2026-06-12
> 用途:把宏观计划的 A/B 两条主线落成 ~18 个可追踪的 batch 单元(每个 batch = 一个聚焦 PR)。
> 每个 batch 标注:改动文件、验收标准、依赖关系。
> **本拆分不走捷径:依赖关系按硬/软区分,不跳过契约前置。**
>
> **本文件是总账(roadmap)。** 可立刻执行的 batch 各自展开为独立 execution spec
> (命名 `batch-<id>-<topic>-spec.md`,对齐仓库现有 `batch-1..4` 惯例),细到次级模型(Sonnet 4.6)
> 照着即可执行、每处带反捷径护栏。B8..B12 因 owner 明确要求已提前展开为 **doc-first execution spec**;
> 这不改变代码执行硬前置:实际落代码仍必须等各 spec 写明的 A2 / B1 等前置验收通过。未展开的下游 batch
> 继续等硬前置验收后再写细 spec,避免凭二手描述编造。
>
> **已展开为 execution spec:**
> - A0 → `batch-A0-benchmark-isolation-contract-spec.md`
> - A1 → `batch-A1-benchmark-json-aggregator-spec.md`
> - A2 → `batch-A2-baseline-gate-spec.md`
> - A3 → `batch-A3-ci-benchmark-health-spec.md`
> - B0 → `batch-B0-memory-lifetime-contract-spec.md`
> - B1 → `batch-B1-memory-allocation-domain-record-spec.md`
> - B2 → `batch-B2-scratch-arena-job-lifetime-spec.md`
> - B3 → `batch-B3-stable-type-id-reflection-metadata-spec.md`
> - B4 → `batch-B4-reflection-aware-serialization-schema-gate-spec.md`
> - B5 → `batch-B5-string-id-runtime-interning-spec.md`
> - B6 → `batch-B6-generational-pool-primitive-spec.md`
> - B7 → `batch-B7-core-backlog-ledger-spec.md`
> - B8 → `batch-B8-allocator-aware-containers-spec.md`
> - B9 → `batch-B9-core-time-spec.md`
> - B10 → `batch-B10-vfs-read-error-contract-spec.md`
> - B11 → `batch-B11-logging-failure-model-spec.md`
> - B12 → `batch-B12-config-snapshot-spec.md`

---

## 0. 落 batch 前的事实校正(2026-06-12 实测,纠正 macro plan 引用偏差)

宏观计划里有两处文件引用写偏了,batch spec 必须按以下实测事实写,否则会指向错文件:

1. **`reflection_registry.h` 在 `engine/serialization/`,不在 core。**
   macro plan B3a 写的 `reflection_registry.h:94-123` 实际是 serialization 模块的文件
   (`engine/serialization/reflection_registry.h`)。`DUCT_REFLECT_BEGIN_STABLE` 是该文件 `:119`
   的 *Future work* 注释,尚未落地。
2. **`StableTypeHash(std::string_view)` 已存在**,在 `engine/core/hash/stable_type_hash.h:16`
   (FNV-1a 64-bit)。serialization 的同名函数(`reflection_registry.h:133`)只是转发到 core 版本。
   所以 B3a **不是"从零造稳定哈希"**,而是"补显式稳定名声明 + 跨编译器一致性测试,让需持久化的
   类型不依赖 `__FUNCSIG__` 解析"。
3. **`JobContext::scratchAllocator` 字段确实预留**(`engine/jobs/job_types.h:19`),全程指向默认
   分配器(`engine/jobs/job_system.cpp:342` 赋值默认、`:851` 注入 context)。B2 对接属实。

reflection 属性元数据的注册器在 `engine/core/reflection/type_registry.h`(B3b 的改动点);
内存分配器在 `engine/core/memory/`(`allocator.h` / `default_allocator.{h,cpp}` /
`linear_allocator.*` / `pool_allocator.*`)。

4. **`Allocate(` 全仓库只有 11 个调用点(4 文件),`DUCT_NEW` 宏仅 1 处定义。**
   (2026-06-12 `rg "\.Allocate\(|->Allocate\("` 实测。)这是 B1 "用 desc 结构体改 virtual API +
   旧签名留 inline adapter = 旧调用点零改动" 可行性的硬证据 —— 迁移面极小,adapter 方案成立。
5. **`Allocator` 当前 virtual 接口只有 3 个纯虚函数**(`allocator.h:11-14`):
   `Allocate(size, alignment=16, debugName=nullptr)` / `Free(void*)` / `GetAllocatedSize(void*) const`。
   三个子类 `DefaultAllocator` / `LinearAllocator` / `PoolAllocator` 全 `final` override 这三个。
   B1 改 virtual 签名必须同步这三个子类(不能只改基类)。
6. **`Result<T>` API**(`engine/core/error/result.h`,实测):`Result<T>::Ok(value)` /
   `Result<T>::Err(code, msg)` / `IsOk()` / `IsErr()` / `Unwrap()`。**错误访问是两个独立 accessor**:
   `GetError()` 返回 `ErrorCode`(枚举),`GetMessage()` 返回 `std::string_view`(消息)。
   **没有 `GetError().message`** —— `GetError()` 返回的是枚举不是结构体。`ErrorInfo{ErrorCode code,
   std::string message}` 是内部存储,不经 `GetError()` 暴露。B0/B1/A1 spec 写日志/失败消息时用 `GetMessage()`。

---

## 主线 A:性能基准体系(先行;硬阻塞 B1+,不阻塞 B0)

> 终态:任何承重子系统都能用统一谐波写基准,每进程产机器可读 JSON 并聚合;本地基准机上与同
> compatibilityKey baseline 自动比对,超相对回归阈值红灯;CI 只保证 benchmark 能编能跑并存趋势 artifact。

### A0 — 契约三处同步改(先立约,再写码)

| 子项 | 改动 | 说明 |
|------|------|------|
| A0.1 | `CMakePresets.json` | (a) 新增 **1 个 configurePreset `release-vcpkg-nmake`**(release + 本地 vcpkg + NMake;binaryDir `build/release-nmake`)—— 实测裸 `release` 无 vcpkg 配不起 GTest,门禁入口必需。(b) 新增**同名 buildPreset**(buildPresets 独立声明,不随 configurePreset 自动出现;门禁链 `cmake --build` 需要)。(c) 加 **4 个 test preset**:`debug-no-benchmark` / `debug-nmake-no-benchmark`(`filter.exclude.label: "benchmark"`)、`debug-benchmark`(→`debug-vcpkg-nmake`)/ `release-benchmark`(→`release-vcpkg-nmake`)(`filter.include.label: "benchmark"`)。照抄现有 gpu 白名单范式(`CMakePresets.json:360`)。详见 `batch-A0` spec §4.0/§4.0b/§4.2。 |
| A0.2 | `AGENTS.md` "Build & Test Commands" | 把 "Run all tests" 和本地 NMake gate 换成排除 benchmark 的 preset。 |
| A0.3 | `docs/architecture/05-infrastructure/testing-gates.md` | 走 archmap 全流程。§Current Local Gates 写明默认 gate 用 no-benchmark preset、benchmark 是独立 opt-in(类比现有 GPU opt-in);§Performance Gates 标注 A 主线推进中。**不新建第二份 gate 文档。** |

- **验收**:默认测试命令(AGENTS + testing-gates)不再触发 benchmark;新增 1 configurePreset + 1 buildPreset + 4 testPreset 可用(`release-vcpkg-nmake` 能 configure+build);无第二份 gate policy 文档。
- **依赖**:无。**整条线的起点,唯一能立刻动手的 batch。**

### A1 — label 生效证明 + per-target JSON 输出 + 聚合器

| 子项 | 改动 | 说明 |
|------|------|------|
| A1.1 | (先证明) | `ctest --preset debug -N -L benchmark` 应列出 6 个 benchmark。生效则不碰 `cmake/DuctTests.cmake` 的 `duct_add_gtest`,只在 spec 记结果;未生效才去修。 |
| A1.2 | `tests/benchmark/math/bench_utils.h` | 保留现有谐波 `Measure<BatchCount>`(best/median/worst/checksum 已是好基础);加结构化结果 `BenchmarkCase{name, group, ns_per_op(best/median/worst), ops_per_sec, iterations, **batchCount, warmupIterations**, checksum}` —— `batchCount`/`warmupIterations` 是 **per-case**(实测各 case 不统一,无顶层 run 块;需给 `BenchmarkSummary` 加字段带出,见 `batch-A1` spec §4.1/§4.1b);**每个 benchmark 进程写自己的** `build/<preset>/benchmark-results/<target>.json`(并行写同一文件会互相覆盖,必须 per-target);JSON 头含 `schemaVersion` + 环境指纹。 |
| A1.3 | `tools/benchmark/collect_results.py`(新增) | 聚合 per-target JSON 成单个 `benchmark-results.json`,供门禁/artifact 消费。 |

- **验收**:`-N -L benchmark` 列全 6 个;`-L benchmark` 跑完每 target 出独立 JSON;聚合产统一文件(含 schemaVersion);数值与旧 printf 一致。
- **依赖**:A0。

### A2 — baseline 快照管理 + 本机相对回归门禁(显式 mismatch 策略)

| 子项 | 改动 | 说明 |
|------|------|------|
| A2.1 | `docs/reference/benchmark/baselines/<compatibilityKey>.json` | baseline 按 compatibilityKey 分文件;把 `math-baseline.md` 数值迁成结构化。指纹拆两层:`compatibilityKey`(os/compiler/config/cpu-family/arch/SIMD,决定能否比对)+ `metadata`(commit/dirty/full version/cpu brand/power/sample/warmup,只记录不匹配)。 |
| A2.2 | `tools/benchmark/compare_results.py`(新增,Python) | 双模式杜绝 silent fallback:`--gate` 找不到兼容 baseline **直接红灯**提示需创建/刷新;`--trend-only` 在 JSON 写 `comparisonStatus: "skipped_no_matching_baseline"`。比相对回归比例(非绝对值),阈值可配置可按 case 覆盖(Debug 宽、Release 收紧)。 |
| A2.3 | "刷新 baseline" 命令 | 显式人工动作,带 compatibilityKey 校验,防错机误刷。 |

- **验收**:本机 `--gate` 复现"故意写慢一个函数 → 红灯";换机 `--gate` 因无匹配 baseline 而**红灯并提示**(非静默放行);`--trend-only` 在 JSON 标 skipped;刷新显式带校验。
- **依赖**:A1。**B 全线挂 benchmark 的硬前置。**

### A3 — CI 只做 benchmark 健康检查 + 趋势 artifact(不做绝对门禁)

| 子项 | 改动 | 说明 |
|------|------|------|
| A3.1 | `.github/workflows/ci.yml` | 加独立 benchmark job(Linux,RelWithDebInfo/Release):(a) `ctest -L benchmark` 确保能编能跑通;(b) 聚合产 `benchmark-results.json` 上传 artifact;(c) `compare_results.py --trend-only`(Linux 无匹配 baseline → 标 skipped,不红灯)。**绝对数字不卡 CI;独立于 ASan/UBSan/TSan job,benchmark 不进 sanitizer。** |

- **验收**:PR 触发能跑通 benchmark 并产 artifact;编译失败/崩溃 → 红灯;性能数字不让 CI 红灯;sanitizer/TSan job 不含 benchmark。
- **依赖**:A1(聚合器)、A2(compare 脚本)。

---

## 主线 B:Core 地基扩展

> 终态:core 非数学承重件从 v0/壳提升到工业级,补齐工业引擎 core 通常具备的基础设施层。
> 每件能力面落地即挂 benchmark(依赖主线 A)。排序:先立架构契约,再修补承重件,后扩展新能力面。
>
> **前置分两档**:
> - **B0(纯 doc 契约)无代码前置,可与 A 主线并行立即开始** —— 它只写契约、不写代码、不挂 benchmark。
> - **B1+(写代码 + 挂 benchmark)硬依赖 A0+A1+A2 完成** —— 因为每个承重件落地都要用 A2 的
>   `--gate` + `release-benchmark` 防回归(本文件 DoD 第 4 点),无 benchmark gate 则 B1+ 的"落地即挂
>   benchmark"无从验收。
> 即:**先做 B0 立约 + A0→A1→A2 铺基准设施,两者就绪后再开 B1+。**
>
> **B1+ benchmark CMake 拓扑规则(所有单 spec 强制复述):**凡新增 `tests/benchmark/<root>/<leaf>/`
> 的 batch,必须同步 top-level `tests/benchmark/CMakeLists.txt`、必要的中间层 `CMakeLists.txt` 和
> leaf `CMakeLists.txt`。leaf 目录必须本地定义 `_BENCH_OUT_DIR
> "${CMAKE_BINARY_DIR}/benchmark-results"` 并在 target 后 `unset(_BENCH_OUT_DIR)`;不能依赖
> `tests/benchmark/math/` 的局部变量或兄弟目录状态。B1 若是第一个 core benchmark,它负责创建
> `tests/benchmark/core/CMakeLists.txt` 和 `tests/benchmark/core/memory/CMakeLists.txt`;B4 负责
> `tests/benchmark/serialization/CMakeLists.txt` 链。

### B0 — Core memory / lifetime 契约**核对**(非重写;契约多已存在)

> **2026-06-13 实测:B0 契约已大量落地,不是从零写。** `foundation-lifetime.md:96-210` 已有完整
> "Memory Domain & Leak/OOM Contract"(§3.3 ReportLeaks/Shutdown 形状、§3.4 OOM=Fatal 决策、domain taxonomy、
> debugName 不落盘);`02-core-foundation.md:105-127` 已有 "Memory Contract" 节 + "Planned Work" 标注
> "Trigger condition met"。B0 = **核对 + 标注差距**,**禁止 subagent 重写已存在的合同文档**。

| 改动 | 说明 |
|------|------|
| `02-core-foundation.md` + `foundation-lifetime.md`(核对,非重写) | 三件事:(a) **核对**现有契约(上述行号)与 B1 实现意图一致;(b) **标注三态** —— 哪些契约**已完成**(domain taxonomy/OOM/leak 形状已写)、哪些只是**待补齐**措辞、哪些仍是 **B1 代码前置**(契约已写但代码未落,如 `AllocationDesc`/`ReportLeaks()` 仍 planned);(c) 仅在发现真实矛盾/缺口时改 front-matter,走 archmap。**关键约束**:`foundation-lifetime.md:88-89` 析构必须 no-fail/no-throw —— B1 泄漏报告须服从。 |

- **依赖**:无(B 主线起点)。`02-core-foundation.md:101,103` 的 domain/leak 触发前置条件已声明"已满足",B0 只须确认无漂移。

### B1 — Memory:allocation domain + record + 泄漏报告 + OOM policy(拆 5 子 batch)

> 直接改 `Allocate` 签名会触碰所有 allocator 子类 + 所有调用点 + virtual ABI。用 desc 结构体 + inline adapter 平滑迁移。
>
> **⚠️ overload hiding 风险(2026-06-12 实测,必须正面处理)**:派生类(`DefaultAllocator`/`LinearAllocator`/
> `PoolAllocator`)一旦声明新的 `Allocate(const AllocationDesc&)` override,**会隐藏从基类继承的旧
> `Allocate(size, align, debugName)` 重载**(C++ name hiding)。而实测调用点里有大量**派生类对象直接调用**旧
> 签名:`defaultAllocator.Allocate(64, ..., "default")`、`poolAllocator.Allocate(32, ...)`、
> `linearAllocator.Allocate(128, 16, ...)`(`tests/unit/core/test_allocator.cpp:11,22,29,39,40,46`、
> `test_allocator_overflow.cpp:57,66,67`)。**"旧调用点零改动" 不会自动成立** —— 除非每个派生类显式
> `using Allocator::Allocate;`(把基类重载引入派生类作用域)或自己提供 forwarding 重载。B1.1 必须把这条
> 写死,否则 `make` 会在这些 concrete 调用点编译失败,诱导执行者去逐个改调用点(违反零改动承诺)。
>
> **⚠️ 同名无关函数(勿误改)**:`engine/rendering/vulkan/vk_device.cpp:2189` 的
> `descriptorPool_.Allocate(vkLayout)` 是 **Vulkan descriptor pool 的 Allocate**,与 memory allocator
> 完全无关。B1 不得碰它,grep 替换时必须排除。

| 子 batch | 改动 | 说明 |
|------|------|------|
| B1.1 | `engine/core/memory/allocator.h` + 三个子类头 | `AllocationDesc{size, alignment=16, domain=General, debugName=std::string_view{}}` 改 virtual API:`virtual void* Allocate(const AllocationDesc&)` / `Free(void*)` / `Result<AllocationReport> ReportLeaks() const`。旧 `Allocate(size,align,const char* debugName)` 保留为基类 **非虚 inline adapter**,内部构造 desc 并转换为 `std::string_view`。**每个派生类必须 `using Allocator::Allocate;`**(或提供 forwarding 重载)消除 overload hiding —— 否则派生类对象上的旧签名调用编译失败。这是"旧调用点零改动"成立的必要条件,不是可选。 |
| B1.2 | `engine/core/memory/default_allocator.{h,cpp}` | 按域聚合:每域 current/peak/count,可枚举导出;Free 时回收 record(当前用 `unordered_map<void*,size_t>` 追踪,升级为 allocation record)。 |
| B1.3 | (B1.2 内) | debugName 生命周期:新 `AllocationDesc::debugName` 为 `std::string_view`;B1 只允许 static 字符串/编译期常量、后续可 intern 成 string-id(软依赖 B5),**不得存悬空 `std::string_view` 或 `const char*`**。 |
| B1.4 | (B1.1/B1.2 内) | 泄漏报告走显式 Shutdown 不走析构:`ReportLeaks()`/`Shutdown()` 返 `Result<AllocationReport>`;析构只 no-throw 日志/断言(服从 `foundation-lifetime.md:89`)。OOM policy 显式定义(当前 `DefaultAllocator::Allocate` 是 `Fatal`,契约里固化或改可选 policy)。 |
| B1.5 | `tests/benchmark/` + `tests/unit/core/test_allocator.cpp` | 挂 benchmark:分配/释放吞吐、带域 record vs 不带的开销、多线程争用(mutex 路径)。**新增测试覆盖两种调用形态**:经基类引用 `Allocator&` 调 desc 版、经派生类对象调旧版(锁定 overload visibility 不回退)。 |

- **domain audit(B1 必做,不许靠默认 General 藏分类缺口)**:只有 11 个调用点,逐个判定它该属哪个 domain
  (frame-local / persistent / tool / gpu-adjacent / general),把判定结果记进 B0 契约的 domain taxonomy。
  **禁止**全部默认 General 草草了事 —— 那等于没做域追踪。adapter 的 `General` 默认只为"尚未迁移的第三方/
  外部调用点"兜底,项目自有调用点应显式给 domain。
- **验收**:`make` 全绿(尤其 `test_allocator.cpp` 的 concrete 调用点零改动仍编译通过,证明 overload
  visibility 处理对);域聚合可导出;11 个调用点完成 domain audit(非全 General);泄漏走显式 Shutdown 返
  Result;OOM policy 显式;benchmark 入对应 baseline 无意外回归;`vk_device.cpp:2189` 未被误改。
- **依赖**:B0(契约)、A2(benchmark gate)。**上层已在用默认分配器,域追踪是后续所有内存敏感子系统的前置,B 主线最高优先。**

### B2 — Scratch / Arena 分配器 + job 生命周期契约

| 子项 | 改动 | 说明 |
|------|------|------|
| B2.1 | `engine/core/memory/`(新增 scratch/arena) | 可嵌套 scope、RAII 回收,适配 per-worker。 |
| B2.2 | `engine/jobs/job_system.cpp`(`:342`,`:851`) | 接上 `JobContext::scratchAllocator`(`job_types.h:19` 预留字段),让预留变真能力。 |
| B2.3 | `docs/architecture/01-core/job-system.md` | 补 job 生命周期契约:scratch 生命周期 = 当前 job callback/batch,**默认不得跨 job 保存**;nested scope 只在同 worker/same job 内释放;workerIndex 复用须 reset/check high-water;debug 模式 poison 已释放 scratch。 |
| B2.4 | `tests/benchmark/` | 挂 benchmark:nested scope、large transient、worker contention、reset cost(不只 alloc/reset 吞吐)。 |

- **依赖**:B1(域),软依赖 jobs。

### B3 — 稳定 type-id + Reflection 属性访问 + enum 元数据

> 反射属性路径、序列化 schema、editor inspector 都需稳定类型名,先立 type identity 才能避免二次迁移。

| 子 batch | 改动 | 说明 |
|------|------|------|
| B3a 稳定 type-id | `engine/serialization/reflection_registry.h`(`:119` Future work) | 落地显式稳定名声明(`DUCT_REFLECT_BEGIN_STABLE(Type, "duct::x::Y")` 宏变体),需持久化的类型用硬编码稳定名而非依赖 `__FUNCSIG__` 解析。补跨编译器一致性测试。**另补两项防护**:(a) **type-hash collision 检测** —— 注册期发现两个不同类型产生相同 `StableTypeHash` 必须报错(`14-serialization.md:98` 已要求 StaticAssert/启动致命错误,落地它);(b) **stored type-name cross-check** —— 反序列化时校验文件存的 type-name 与本地注册名一致,不只比 hash(防 hash 碰撞静默读错类型)。(注:`StableTypeHash` 已存在于 `engine/core/hash/stable_type_hash.h:16`,本子 batch 是补显式声明 + 一致性测试 + 碰撞/名校验,非从零造哈希。) |
| B3b Reflection metadata | `engine/core/reflection/type_registry.h` | editor/runtime 用,**不碰持久格式**。`PropertyInfo` 字段读写:offset/size 的 typed get/set **只作 POD/standard-layout 快路径**;`std::string`/vector/`ResourceRef`/`SceneEntityId`/enum flags/custom validated property **必须走 accessor function 或 registered codec**。enum name↔value 注册。hints/constraints 执行。 |
| B3c | `tests/benchmark/` | 挂 benchmark:反射属性 get/set vs 直接字段访问吞吐。 |

- **依赖**:B0(身份契约前置)、A2。序列化 schema 拆到 B4。

### B4 — Reflection-aware 序列化 pilot(与 reflection 分层 + persistent schema gate)

> `identity-handles.md:80-87` 序列化边界:长期持久格式只能存 persistent IDs、纯数据字段、schema/format version;runtime handle/borrowed pointer/cached handle/frame-local 地址不得落盘。
>
> **⚠️ 实锤违规(2026-06-13):当前 binary serializer 已能持久化 runtime handle**。`binary_writer.cpp:276-279`
> 把 `EntityHandle` 打包成 u64 写盘,`binary_reader.cpp:421-428` 读回拆 index/generation。`PropertyType::EntityHandle`
> 有完整 codec 却**无任何 gate 拦它进持久格式** —— 直接违反 `identity-handles.md:85-86`(runtime handle 不作持久引用)
> 与 AGENTS 规则 4。B4 必须把"EntityHandle 不持久化"从口号落成**机器强制的 schema gate**。

| 子项 | 改动 | 说明 |
|------|------|------|
| B4.1 | `engine/serialization/` | Serialization schema 独立于 editor metadata:字段稳定名、字段 ID、schema version、rename/migration、**可持久化类型白名单**。 |
| B4.2 **persistent schema gate** | `engine/serialization/binary_writer.cpp` + schema 定义 | **persistent schema 默认禁止 `EntityHandle` / 任何 runtime handle / cached handle 落盘**;只有显式标记的 transient/test-only schema 才放行。`ResourceRef<T>` 只落 `assetId`(`identity-handles.md:84`)。gate 在 schema 注册/marshal 入口拦截,**非靠人工记得不写**。 |
| B4.3 负向测试 | `tests/unit/serialization/` | **确保持久格式无法意外写入 runtime handle**:给 persistent schema 喂含 `EntityHandle` 的类型 → 必须编译期 static_assert 或注册期返 `Err`,不得静默打包成 u64。 |
| B4.4 | pilot 类型 | 先做一个 pilot 验证"editor 与 serialization 共享 metadata 但 runtime-only 字段不落盘",再推广。 |
| B4.5 | `tests/benchmark/` | 挂 benchmark:反射驱动 marshal vs 手写 marshal 吞吐。 |

- **概念轴**:persistent schema(白名单 POD/persistent ID)vs editor/runtime metadata(可含 runtime handle)。
- **依赖**:B3(type-id 是 schema 前置)。

### B5 — String-id(显式声明"非持久身份")

> `identity-handles.md:91` 禁止 path hash/filename hash/VFS path/runtime handle 变稳定身份。
> string-id 是 runtime lookup/debug symbol,**不是 AssetId/SceneEntityId/persistent reference**。

| 子项 | 说明 |
|------|------|
| B5.1 | hash 位宽:64-bit 起步,debug 下保留原文反查。 |
| B5.2 | collision policy:debug assert + explicit error;release 至少能检测 intern table collision(不静默)。 |
| B5.3 | lifetime:global / per-registry / frame-local intern table 三者分开。 |
| B5.4 | threading:owner-thread / mutex / immutable snapshot 三选一明确声明,不让 worker 随便 intern。 |
| B5.5 | serialization:落盘存原 string 或 stable GUID,**string-id 只做缓存字段**。 |
| B5.6 | 挂 benchmark:intern / 比较 / 反查吞吐。 |

- **依赖**:与 B1 在 debugName intern 上协调(软依赖)。

### B6 — Generational pool primitive(先做 handle audit)

> 不同 handle 已有不同 invalid 值与 owner registry(`EntityHandle`/`ResourceHandle<T>` 用 `{index,generation}` 空值 `{0,0}`,RHI handle invalid index `0xFFFFFFFF`,见 `identity-handles.md:49-53,68-73`)。
> `:76` 强调 runtime handle 只能经 owner registry 查询,调用方不得拆字段推断布局。做"统一一切的薄 wrapper"会违反这条。

| 子项 | 说明 |
|------|------|
| B6.1 audit | 哪些模块只需 `GenerationalPool<T>` 复用、哪些必须保留自定义 encoding、generation wrap 怎么处理、stale handle 诊断怎么暴露、debug name/owner domain/leak report 如何接 memory domain。 |
| B6.2 | 线程安全由 owner registry 保证,**pool 默认不自称 thread-safe**。 |
| B6.3 | 交付物标"底层 generational pool primitive",ECS/RHI/resource 的 public handle 类型**不强制迁移**(遵守 AGENTS 规则 1 最小改动)。 |
| B6.4 | 挂 benchmark:acquire/release/resolve 吞吐。 |

- **依赖**:B1(leak report 接 memory domain)。

### B7 — Core backlog 拆分登记(瘦身后,仍真延后)

> 全核硬化(macro plan §0.3,2026-06-13 owner 拍板)把原 B7 的 VFS/time/logging/config/containers 五项
> **提升为 B8..B12 正式 batch**。本节瘦身,只留真·逆金字塔、前置未齐项。

无代码改动。登记仍延后、各待另开 plan 的项:
- **Networking 地基**:前置(memory 域 / handle pool / string-id)须先落地,逆金字塔,另开计划。
- **完整 crash/minidump 管线**:B11 只交付日志侧 crash hook;完整采集/符号化另开。
- **深度 diagnostics**:trace 导出 / 远程 telemetry,非本轮。

(原五项去向:容器→B8、时间→B9、VFS→B10、日志→B11、配置→B12,见下。)

---

## 主线 B 全核硬化扩展(§0.3,2026-06-13 解冻;B8..B12)

> 五个 batch 均服从 Core 硬化规约(macro §0.3):**写代码前先声明概念轴 + 立契约 doc**,落地即挂 benchmark。
> B8..B12 的**代码落地**硬依赖 A0+A1+A2(benchmark gate);doc/spec 可先行,但不得在 A2 前声称完成实现阶段。
>
> **目录规约**:执行前先读 macro plan §0.4。B8..B12 不得把新概念堆进既有大文件;每个 batch 必须同步
> `engine/core/CMakeLists.txt`、`tests/unit/core/CMakeLists.txt`、`tests/benchmark/**/CMakeLists.txt`。

### B8 — Allocator-aware 容器 / STL adapter

| 子项 | 改动 | 说明 |
|------|------|------|
| B8.1 | `engine/core/memory/allocator_adapter.h`(+必要时 `.cpp`) | 满足 C++ `Allocator` 具名要求的 adapter,把 `Allocator&` 桥进 `std::vector`/`std::unordered_map`;分配带 `AllocationDomain`,与 B1 record 打通。template/alias/factory 放头文件;非模板 helper 才进 `.cpp`。 |
| B8.2 lifetime contract | (B8.1 内) | adapter 只**借用** allocator,不拥有 allocator;使用该 adapter 的容器不得比 allocator owner 活得久。跨 owner 生命周期必须建 owner-owned allocator,不得静默退回 `GetDefaultAllocator()`。 |
| B8.3 no silent General | (B8.1 内) | domain-aware 容器必须显式传 `AllocationDomain` + debug label;默认构造不得可用地分配到 `General`。若 traits 需要默认态,默认态只能 debug 断言/不可用,不能作为 fallback。 |
| B8.4 allocator semantics | (B8.1 内) | 写清 equality(同 allocator owner + 同 domain/debug policy)、copy/move/swap propagation、`select_on_container_copy_construction`、rebind、unequal allocator swap/move 的允许/禁止边界。 |
| B8.5 size/alignment/debugName | (B8.1 内) | `n * sizeof(T)` 必须 overflow-check;alignment 用 `alignof(T)`;debug label 以 `std::string_view` 传入并服从 B1 静态生命周期规则,不得保存临时字符串。 |
| B8.6 scope control | (B8.1 内) | **不造平行容器库**(AGENTS 规则 8):只提供 adapter + 少量带域别名/工厂(`DomainVector<T>`),不重写容器语义,不引入自研 vector/map。 |
| B8.7 tests/benchmark | `tests/unit/core/test_memory_allocator_adapter.cpp` + `tests/benchmark/core/memory/` | 单测覆盖 `vector`/`unordered_map` 的 rebind、copy、move、swap、clear/destructor、unequal allocator 负向路径、allocator owner 关闭后误用检测;benchmark 覆盖 adapter vs 默认分配、带域 record 额外成本。 |

- **概念轴**:allocator-aware vs 默认分配、allocator lifetime、域归属。
- **依赖**:**硬依赖 B1**(domain+record 是前提)、A2。

### B9 — Time:core `duct::time`(上收 app 层 fixed-step,补 steady / game / delta)

> **2026-06-13 实测纠正(此前表述有误)**:fixed-step 累加器**已存在** —— `engine/application/fixed_step_accumulator.h`
> 的 `duct::app::FixedStepAccumulator`(纯逻辑、无 engine 依赖、已可单测,头注释明示"intentionally pure, no time
> source"),且 `game_loop.cpp:89` 已在用(`simAccumulator.Advance(frameDelta)`)。物理计时是
> `engine/platform/timer.h` 的 `Timer`(delta/平滑/total/framecount)。
> **真实问题不是"core 没有时间",而是:fixed-step 在 application 层、不是 core 公共 time contract;steady/game-time
> 两轴缺位。** 故 B9 = **上收 + 补轴**,不是从零造。

| 子项 | 改动 | 说明 |
|------|------|------|
| B9.1 | `engine/core/time/`(新增) | **上收** `duct::app::FixedStepAccumulator` 的 fixed-step 语义为 core `duct::time` contract;**补** game-time(pause/scale)+ frame-delta 派生。建议文件:`time_types.h`, `fixed_step_accumulator.{h,cpp}`, `game_clock.{h,cpp}`,必要时 `time_state.h`;只允许很薄的 `time.h` umbrella。 |
| B9.2 | `engine/application/fixed_step_accumulator.*` + `game_loop.cpp:89` | application 层改为**注入+编排** core `duct::time`:不再自持 fixed-step 数学,转调 core;`game_loop` 注入 platform `Timer` 的物理 dt。迁移须保持 `game_loop.cpp:89` 行为等价(回归测试锁定)。迁移后不得留下 `duct::app` 与 `duct::time` 两套并行 accumulator;旧 application 文件删除/移动,不做兼容 shim。 |
| B9.3 | `engine/platform/timer.h` | `Timer` 保留为底层 **steady-clock 物理时钟源**,不持 game/fixed-step 概念。 |
| B9.4 | `docs/architecture/01-core/02-core-foundation.md` + 分层文档 | 走 archmap:core 公共面新增 time;标明 fixed-step/game 概念在 core、物理时钟源在 platform、application 只注入编排。 |
| B9.5 | `tests/unit/core/test_time.cpp` + `tests/benchmark/core/time/` | fixed-step 推进、game-time scale、大量小步进开销;现有 `FixedStepAccumulator` 单测随上收迁到 core。 |

- **概念轴**:steady(物理,platform)/ game(可 pause/scale,core)/ fixed-step(core 累加器)/ frame-delta(派生)。
- **依赖**:独立(不依赖 B1);软依赖 game-loop 注入、A2。**真·分层边界变更 + 既有代码上收,doc 先行走 archmap,迁移保行为等价。**

### B10 — VFS 硬化(read error contract 优先;case / symlink / mtime / 写边界)

> 2026-06-13 实测:`engine/core/io/vfs.h` 🟡 v0 —— mount/优先级/防穿越/规范化/owner-thread 有,缺工业级 FS 策略。
>
> **⚠️ 最高优先:silent fallback 违规(实锤 `vfs.cpp:276-292` / `:347-363`)**。当前 `ReadText`/`ReadBinary`
> 在高优先级 mount **打开失败(`!is_open()`)、size<0、读取失败(`!stream && !eof`)时一律 `continue` 跳下一个
> mount**,最终统一报 `FileNotFound`。**后果:权限错误 / 文件损坏 / partial read 被掩盖,或静默读了低优先级 mount
> 的同名文件。** 直接违反 AGENTS 规则 3"禁止静默 fallback"。这是 B10 的头号交付,排在 case/symlink 之前。

| 子项 | 改动 | 说明 |
|------|------|------|
| B10.1 **read error contract** | `engine/core/io/vfs.cpp` `ReadText`/`ReadBinary` | **fallback 仅允许用于"该 mount 下文件不存在"**;open 失败(权限/被占)、读失败、partial read、size<0 **必须立即返回显式 `Err`(对应 `PermissionDenied`/`FileCorrupted`/`InvalidData`/`InvalidPath` 等真实 `ErrorCode`),不得 `continue` 掩盖或统一压成 `FileNotFound`**。若未来要保留"继续试低优先级 mount",必须是**显式 policy 参数**(如 `ReadOptions{fallbackOnError:false}`),默认不静默跨越。 |
| B10.2 负向测试 | `tests/unit/core/test_vfs_read_errors.cpp` | 锁定:高优先级 mount 放一个**打不开/损坏**的文件 → 必须返回该错误,**不得**被低优先级 mount 的同名好文件掩盖;文件真不存在才 fallback 到低优先级。 |
| B10.3 | `engine/core/io/vfs_types.h` / `vfs_read_options.h` | read fallback policy、case policy、symlink policy 等类型先放独立小头,不把 enum/options 塞满 `vfs.h`。 |
| B10.4 | `engine/core/io/vfs_path.{h,cpp}`(若需要) | canonical virtual path + 显式 case policy(跨 Windows/Linux 一致,不靠底层 FS 默认);symlink policy:解析时显式跟随/拒绝,纳入防穿越(symlink 不得逃出 mount root)。 |
| B10.5 | (B10.3 内) | mtime/hash 失效探测钩子(供 resource 热重载;只定接口契约,不实现热重载)。 |
| B10.6 | (B10.3 内) | 写边界:引入写 API 则显式声明可写 mount + 原子写策略;否则契约固化"VFS 只读"。 |
| B10.7 | `tests/benchmark/core/io/` | Resolve 吞吐(多 mount 优先级链)、规范化开销。 |

- **概念轴**:**read 失败语义(not-found vs error,fallback 显式 policy)**、case / symlink / mtime / 写边界策略。
- **依赖**:独立、A2。线程安全沿用 v0 owner-thread(本轮不升级内部同步,除非 audit 证明必需)。

### B11 — Logging 硬化(failure model 前置;再 async / ring / crash)

> 2026-06-13 实测:`log.h`/`log_sinks.h` 已有 category/per-level/file-line/sink[Console,File]/Flush;弱在**错误模型**与并发/崩溃路径。
>
> **⚠️ 前置:failure model 必须先修(实锤 `log_sinks.cpp:76`)**。`FileSink` 打不开文件直接
> `throw std::runtime_error` —— **异常穿过 core API,违反 core 的 Result/no-exception 风格**;且 `log.h` 的
> `Init`/`Shutdown`/`AddSink` 全 `void`,无法表达失败。async/ring/crash 必须建在修好的错误模型之上,否则在烂地基上加并发。

| 子项 | 改动 | 说明 |
|------|------|------|
| B11.1 **failure model(前置)** | `engine/core/log/{log,log_sinks}.{h,cpp}` | (a) sink 创建失败用 `Result` 表达,**禁止异常穿过 core API**(消除 `log_sinks.cpp:76` 的 throw);(b) 默认 file sink 打不开时 `Init()` 返回 `Err`,由 Application/工具入口决定 `Fatal` 或显式降级到 console-only;core logging 自身不得静默禁用 file sink;(c) `AddSink` 等返 `Result`。 |
| B11.2 async sink | `engine/core/log/async_log_sink.{h,cpp}` + 必要时 `log_queue.{h,cpp}` | 后台线程消费,热路径只入队;**满队禁 silent drop —— 至少维护 lost-count + 显式 drop policy(丢弃 vs 阻塞)**;有序性保证声明。不得把 async 线程/队列塞进 `log.cpp`。 |
| B11.3 ring buffer | `engine/core/log/log_ring_buffer.{h,cpp}` | 固定容量内存环形缓冲,供 crash 时 dump 最近 N 条;与 async 队列关系明确。 |
| B11.4 crash 路径 | (B11.1 内) | crash hook:**不能只依赖异步线程** —— 须有同步、低分配的 emergency flush 路径(崩溃时异步线程可能已死)。完整 minidump 管线留 B7 ledger。 |
| B11.5 sink 生命周期 | (B11.1 内) | async sink 启停对齐 `Init()`/`Shutdown()`;Shutdown 必须 drain 队列。 |
| B11.6 | `tests/unit/core/test_log_failure_model.cpp` + `tests/benchmark/core/log/` | 同步 vs async 入队开销、ring buffer 写吞吐;failure-path 测试(sink 打不开返 Result 而非 throw)。 |

- **概念轴**:**错误模型(Result vs 异常,失败策略显式)**、同步 vs async sink、sink 生命周期、crash 同步 emergency 路径。
- **依赖**:软依赖 threading-model(async 线程归属)、A2;crash hook 对接 B7 minidump ledger。

### B12 — Config 硬化(thread-safety:owner-only mutation + worker 只读快照)

> **2026-06-13 实测纠正(此前把问题说轻了)**:`cvar.h` 已有 typed `CVar<T>`/registry/flags/TOML。
> 真正问题**不是"`std::map` 慢"** —— grep 确认 `CVarRegistry` **完全没有锁**(无 mutex/atomic)。实际风险:
> (a) **worker 线程读 CVar = data race**(registry 与 `CVar::value_` 无同步);(b) `Get()` 返回 **live `CVarBase&`
> 引用**,而 `CVar` 析构即 `Unregister`(`cvar.h:109`)—— 引用可能悬挂;(c) mutation / publish / snapshot 边界未定义。

| 子项 | 改动 | 说明 |
|------|------|------|
| B12.1 owner-only mutation | `engine/core/config/cvar.h` | 明确 **CVar registry 只允许 owner thread 修改/注册/注销**;worker 不得直接触碰 registry 或 live `CVarBase&`。 |
| B12.2 immutable snapshot | `engine/core/config/cvar_snapshot.{h,cpp}` | worker **只能读主线程发布的不可变快照**(值拷贝,非 live 引用),无锁;消除 data race 与悬挂引用。不得把 snapshot 类型/发布逻辑继续塞进 `cvar.h`。 |
| B12.3 发布时机 + memory ordering | (B12.1 内) | 显式声明 snapshot 在哪个 **frame boundary 发布**,worker 在 job 期间看到一致快照;发布/读取使用清晰 acquire-release 或 owner-thread handoff contract。 |
| B12.4 value 类型 | (B12.1 内) | 明确快照**支持哪些 value 类型**(现有 int/float/bool/string/float4),非平凡类型的拷贝策略;字符串必须 owning copy,不得保存指向 live CVar 的 `std::string_view`。 |
| B12.5 mutability 规则 | (B12.1 内) | `RequiresRestart` / runtime-mutable 规则:标 RequiresRestart 的改动不进当前快照(符合现有 flag 语义)。 |
| B12.6 | `tests/unit/core/test_cvar_snapshot.cpp` + `tests/benchmark/core/config/` | 快照读 vs registry 读吞吐、发布开销;并发测试(worker 只读快照无 race)。 |

- **概念轴**:owner-thread 可变 registry vs worker 只读 immutable snapshot;live 引用 vs 值快照。
- **依赖**:软依赖 threading-model(快照可见性)、jobs(worker 读取方)、A2。

---

## 依赖图(关键路径)

```
A0 ─► A1 ─► A2 ─┬─► A3
                │
                └─► (本机 --gate 就绪后,B1+ 代码落地即挂基准)

B0 ─► B1 ─┬─► B2
          ├─► B6
          └─► B8

B3 ─► B4
B5 ⇄ B1/B8      (debugName intern 软协调)

B9  doc-first;代码迁移依赖 A2,软依赖 game-loop 注入
B10 doc-first;代码落地依赖 A2
B11 doc-first;async/ring 软依赖 threading-model
B12 doc-first;worker snapshot 软依赖 threading/jobs
B7  记账,无代码
```

- **硬依赖**:
  - A0→A1→A2 必须先全绿,B 全线才能挂 benchmark(A1 隔离生效依赖 A0 改了 AGENTS/preset;B 挂 benchmark 依赖 A2 `--gate`)。
  - B0 先于 B1;B3 先于 B4;B1 先于 B2/B6/B8。
  - 动 public 身份/生命周期的 B 阶段依赖其前置契约 doc:B1←B0;B4/B5/B6 ← `identity-handles.md` 既有边界(无需新建,实现须服从)。
  - B8..B12 的代码实现均需 A2 benchmark gate 就绪;B9/B10/B11/B12 可先完成 doc/spec,不得在 A2 前声称代码阶段完成。
- **软依赖**:B1(domain)与 B5(string-id)/B8(adapter debug label)在 debugName intern 上协调;B3(type-id)是 B4(序列化 schema)前置;B2(scratch)对接 jobs 的 `scratchAllocator`;B9 软依赖 game-loop 注入物理 dt;B11/B12 软依赖 threading-model;B12 软依赖 jobs(worker 读取方)。

## 非目标(沿用 macro plan)

- 不重写 math 库(见 `math-library-maturity-plan.md`)。
- 不动 profiler(已工业级)。
- 不接 ECS Scheduler↔JobSystem(独立工作);本拆分只在 B2 对接 scratchAllocator 字段。
- 不搭 networking(前置未齐)。
- 不为 GPU 内存做 VMA(见 `docs/architecture/01-core/03g-gpu-memory.md`)。

> **Benchmark 覆盖面边界 + 未来扩展契约**:当前 benchmark 只覆盖 core math;非 core 实心模块
> (vulkan/resource/serialization 等)现阶段有意不补,但**将来展开这些模块的功能 plan 时,plan 作者
> 必须主动把该模块热路径 benchmark 列为交付物**(复用现有通用设施,不重新发明)。权威登记见
> `core-foundation-and-benchmark-macro-plan.md` §"Benchmark 覆盖面:当前边界与未来扩展契约"。

## 每个 batch 的统一完成定义(DoD)

1. 公共 API 配单元测试,热路径 API 配 benchmark 并入对应 compatibilityKey baseline。
2. `tools/run_with_watchdog.ps1` 包裹的 nmake 预设:configure + build + `ctest --preset debug-nmake-no-benchmark` 全绿(A0 后;A0 前仍用现命令)。
3. 涉及架构 front-matter 的走 archmap 全流程(check/generate/check --generated/pytest/git diff --check)。
4. 本地基准机跑门禁 preset + 比对脚本(门禁优先 Release/RelWithDebInfo,Debug 数字只当趋势):
   ```powershell
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure
   python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
   python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
   ```
   (CLI 形式以 A2 spec §5.1 为准:`--gate --results <file> --baseline-dir <dir>`,**不是**位置参数。)
5. 文档更新:受影响模块架构文档 + macro plan 与本拆分的进度勾选。
