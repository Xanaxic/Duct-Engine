# Batch 拆分:Core 地基扩展 + 性能基准体系

> 文档性质:可执行 batch 级拆分,派生自 `core-foundation-and-benchmark-macro-plan.md`(宏观主线)。
> 制定日期:2026-06-12
> 用途:把宏观计划的 A/B 两条主线落成 ~18 个可追踪的 batch 单元(每个 batch = 一个聚焦 PR)。
> 每个 batch 标注:改动文件、验收标准、依赖关系。
> **本拆分不走捷径:依赖关系按硬/软区分,不跳过契约前置。**
>
> **本文件是总账(roadmap)。** 可立刻执行的 batch 各自展开为独立 execution spec
> (命名 `batch-<id>-<topic>-spec.md`,对齐仓库现有 `batch-1..4` 惯例),细到次级模型(Sonnet 4.6)
> 照着即可执行、每处带反捷径护栏。下游 batch 待其硬前置验收通过后再展开 —— 不提前为未验证的
> 下游写细节(避免凭二手描述编造,违反 AGENTS "走完调用图")。
>
> **已展开为 execution spec:**
> - A0 → `batch-A0-benchmark-isolation-contract-spec.md`
> - A1 → `batch-A1-benchmark-json-aggregator-spec.md`
> - A2 → `batch-A2-baseline-gate-spec.md`
> - A3 → `batch-A3-ci-benchmark-health-spec.md`
> - B0 → `batch-B0-memory-lifetime-contract-spec.md`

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

### B0 — Core memory / lifetime 契约更新(先改 doc)

| 改动 | 说明 |
|------|------|
| `docs/architecture/01-core/02-core-foundation.md` + `foundation-lifetime.md` | 走 archmap 全流程。定义:allocator owner 是谁、domain taxonomy(粗粒度类别清单)、`Shutdown()`/`ReportLeaks()` 时机、OOM policy、tool-domain vs runtime-domain 边界。**关键约束**:`foundation-lifetime.md:88-89` 已规定可失败释放只在显式 `Shutdown()`/`Flush()` 返 `Result`,**析构必须 no-fail/no-throw** —— B1 泄漏报告须服从。 |

- **依赖**:无(B 主线起点)。`02-core-foundation.md:101,103` 的 domain/leak 触发前置条件须在此声明"已满足"。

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
| B1.1 | `engine/core/memory/allocator.h` + 三个子类头 | `AllocationDesc{size, alignment=16, domain=General, debugName}` 改 virtual API:`virtual void* Allocate(const AllocationDesc&)` / `Free(void*)` / `Result<AllocationReport> ReportLeaks() const`。旧 `Allocate(size,align,debugName)` 保留为基类 **非虚 inline adapter**,内部构造 desc。**每个派生类必须 `using Allocator::Allocate;`**(或提供 forwarding 重载)消除 overload hiding —— 否则派生类对象上的旧签名调用编译失败。这是"旧调用点零改动"成立的必要条件,不是可选。 |
| B1.2 | `engine/core/memory/default_allocator.{h,cpp}` | 按域聚合:每域 current/peak/count,可枚举导出;Free 时回收 record(当前用 `unordered_map<void*,size_t>` 追踪,升级为 allocation record)。 |
| B1.3 | (B1.2 内) | debugName 生命周期:要么要求 static 字符串、要么 intern 成 string-id(软依赖 B5),**不得存悬空 `const char*`**。 |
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
| B3a 稳定 type-id | `engine/serialization/reflection_registry.h`(`:119` Future work) | 落地显式稳定名声明(`DUCT_REFLECT_BEGIN_STABLE(Type, "duct::x::Y")` 宏变体),需持久化的类型用硬编码稳定名而非依赖 `__FUNCSIG__` 解析。补跨编译器一致性测试。(注:`StableTypeHash` 已存在于 `engine/core/hash/stable_type_hash.h:16`,本子 batch 是补显式声明 + 一致性测试,非从零造哈希。) |
| B3b Reflection metadata | `engine/core/reflection/type_registry.h` | editor/runtime 用,**不碰持久格式**。`PropertyInfo` 字段读写:offset/size 的 typed get/set **只作 POD/standard-layout 快路径**;`std::string`/vector/`ResourceRef`/`SceneEntityId`/enum flags/custom validated property **必须走 accessor function 或 registered codec**。enum name↔value 注册。hints/constraints 执行。 |
| B3c | `tests/benchmark/` | 挂 benchmark:反射属性 get/set vs 直接字段访问吞吐。 |

- **依赖**:B0(身份契约前置)、A2。序列化 schema 拆到 B4。

### B4 — Reflection-aware 序列化 pilot(与 reflection 分层)

> `identity-handles.md:80-87` 序列化边界:长期持久格式只能存 persistent IDs、纯数据字段、schema/format version;runtime handle/borrowed pointer/cached handle/frame-local 地址不得落盘。

| 子项 | 改动 | 说明 |
|------|------|------|
| B4.1 | `engine/serialization/` | Serialization schema 独立于 editor metadata:字段稳定名、字段 ID、schema version、rename/migration、**可持久化类型白名单**。 |
| B4.2 | (B4.1 内) | 反射驱动只作用白名单内 POD 字段;`ResourceRef<T>` 只落 `assetId`(`identity-handles.md:84`),`EntityHandle` 不作持久引用(`:85-86`)。 |
| B4.3 | pilot 类型 | 先做一个 pilot 验证"editor 与 serialization 共享 metadata 但 runtime-only 字段不落盘",再推广。 |
| B4.4 | `tests/benchmark/` | 挂 benchmark:反射驱动 marshal vs 手写 marshal 吞吐。 |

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

### B7 — Core backlog 拆分登记(暂不做,仅记账)

无代码改动。在本拆分登记"暂不做但已知"的 Core backlog,各待另开 plan:
- **VFS**:canonical virtual path、case policy、symlink policy、mtime/hash policy。
- **Time split**:steady time / game time / simulation fixed step / frame delta。
- **Logging diagnostics**:async sink、ring buffer、category filter、crash/minidump 前置接口。
- **CVar/config snapshot**:worker read-only snapshot,避免热路径锁。
- **Allocator-aware containers / STL adapter**:memory domain(B1)落地后必然需要。

---

## 依赖图(关键路径)

```
A0 ─► A1 ─► A2 ─┬─► A3
                │
                └─► (本机 --gate 就绪后,每个 B 阶段落地即挂基准)
                     B0 ─► B1 ─┬─► B2
                               ├─► B3 ─► B4
                               ├⇄─ B5         (debugName intern 软协调)
                               └─► B6
                                    B7 (记账,无代码)
```

- **硬依赖**:
  - A0→A1→A2 必须先全绿,B 全线才能挂 benchmark(A1 隔离生效依赖 A0 改了 AGENTS/preset;B 挂 benchmark 依赖 A2 `--gate`)。
  - B0 先于 B1;B3 先于 B4;B1 先于 B2/B6。
  - 动 public 身份/生命周期的 B 阶段依赖其前置契约 doc:B1←B0;B4/B5/B6 ← `identity-handles.md` 既有边界(无需新建,实现须服从)。
- **软依赖**:B1(domain)与 B5(string-id)在 debugName intern 上协调;B3(type-id)是 B4(序列化 schema)前置;B2(scratch)对接 jobs 的 `scratchAllocator`。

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
