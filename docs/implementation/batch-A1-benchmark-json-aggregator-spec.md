<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch A1 — Benchmark per-target JSON 输出 + 聚合器

> 文档性质:可分发给次级模型(Sonnet 4.6)执行的任务计划(execution spec)。
> 创建日期:2026-06-12
> 上游路线图:`docs/implementation/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 A1)。
> 宏观依据:`core-foundation-and-benchmark-macro-plan.md` 主线 A-Phase 1。
> **前置条件:Batch A0 已验收通过**(4 个 benchmark preset 存在;benchmark 已从默认流隔离)。
> 这是硬依赖:A1 的 JSON 输出落在 `build/<preset>/benchmark-results/`,靠 A0 的 preset 驱动。
> 本批次目标:让现有 6 个 benchmark 进程**各自产出机器可读 JSON**,再用一个 Python 聚合器合并成单个
> `benchmark-results.json`,供 A2(门禁)、A3(CI artifact)消费。
>
> **本批次不引入任何门禁/比对逻辑。** baseline、compatibilityKey、`--gate`/`--trend-only` 是 A2,本 spec
> 不展开。A1 只解决"能产出统一格式的结果文件",数值必须与现有 printf 一致。

---

## 0. 范围

### 0.1 范围内

- 扩展 `tests/benchmark/math/bench_utils.h`(保留现有 `Measure<BatchCount>` 谐波 + `BenchmarkSummary`):
  - 新增结构化结果类型 `BenchmarkCase` + 进程级收集器 `BenchmarkRecorder`。
  - 新增 JSON 写出函数:每个 benchmark **可执行进程**写自己的
    `build/<preset>/benchmark-results/<target>.json`。
  - JSON 头含 `schemaVersion`(整数,起始 `1`)+ 环境指纹占位字段(见 §4.3;A2 才填满匹配逻辑,A1 先写采集到的)。
- 改 6 个 `bench_*.cpp`:在保留现有 `PrintResult` 的同时,把每个 case 也喂给 recorder 并在进程退出前 flush JSON。
  (改动是**叠加**,不是替换 —— printf 保留作人读,JSON 作机读。)
- 新增 `tools/benchmark/collect_results.py`:扫描 `benchmark-results/<target>.json`,合并成单个
  `benchmark-results.json`(含顶层 `schemaVersion` + cases 数组)。
- 新增 `tools/benchmark/` 的最小 README 或模块 docstring 说明产物路径与 schema。

### 0.2 范围外

- ❌ **不做 baseline / 门禁 / 比对**(A2)。不写 `compare_results.py`、不碰阈值。
- ❌ 不改 CTest preset / `duct_add_gtest` 函数本体(A0 已建 preset)。**但允许且要求**在
      `tests/benchmark/math/CMakeLists.txt` 给每个 benchmark 的 `duct_add_gtest(...)` 调用追加
      `PROPERTIES ENVIRONMENT ...` 注入输出目录(见 §4.2 实测修正 —— 这是正规做法,不是改函数本体)。
- ❌ 不改 CI(A3)。
- ❌ **不改 benchmark 的测量算法**:`Measure<BatchCount>` 谐波、warmup、batch 数、`Consume` fence 全部不动。
      数值必须与现有 printf 逐位一致(§7 验收)。
- ❌ 不引入新第三方库(C++ 侧用标准库手写 JSON 或已有 serialization;Python 侧只用标准库 `json`/`pathlib`)。
- ❌ 不把 benchmark 结果写进 ctest 之外的全局状态、不写注册表/环境变量。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— "Code Conventions"、"Non-Negotiable Rules" 第 3 条(无静默 fallback)、第 8 条(无无谓 wrapper)。
2. `docs/engineering/agent-coding-guidelines.md` §4.2(C++20 取舍,尤其条 6 `std::as_bytes`、条 12 禁无语义 wrapper)。
3. `core-foundation-and-benchmark-macro-plan.md` A-Phase 1。
4. 现有代码:`tests/benchmark/math/bench_utils.h`(全文)、`tests/benchmark/math/bench_vec3.cpp`(范式样板)、
   其余 5 个 `bench_*.cpp`、`tests/benchmark/math/CMakeLists.txt`。
5. `tools/` 下现有 Python 工具结构(对齐风格;archmap 在 `tools/archmap/`)。
6. 本文档。

### 1.2 完成后报告

- `ctest --preset debug-benchmark`(A0 建的 preset)跑完后,`build/debug-nmake/benchmark-results/` 下
  的文件列表(应有 6 个 `<target>.json`)。
- 任选一个 JSON 的完整内容(展示 schema)。
- `python tools/benchmark/collect_results.py` 跑完后 `benchmark-results.json` 的内容。
- **数值一致性证明**:同一次运行,JSON 里某 case 的 `medianNsPerOp` 与 printf 输出的 median 一致(贴两行对照)。
- 被改/新增文件清单 + 每处一句话。
- 声明:未碰测量算法、未引入门禁逻辑、未引入第三方库。

---

## 2. 反捷索护栏(本批次专属)

1. **JSON 必须 per-target,不许写同一个文件。** 6 个 benchmark 是独立 GTest 进程,CTest 并行跑时写同名
   文件会互相覆盖(macro plan A-P1 明确)。每个进程写 `<target>.json`,文件名取自进程自身(见 §4.2)。
   **禁止**让 6 个进程追加写同一个 `benchmark-results.json` —— 那是 race + 数据丢失。聚合是聚合器(Python)
   离线做的事。
2. **不许改测量数值。** 任何对 `Measure` / batch 数 / warmup / iterations 的"顺手优化"都禁止。A1 是纯
   旁路采集:现有 `BenchmarkSummary` 已有 best/median/worst/checksum,recorder 直接复用这些字段,不重算。
3. **不许 silent fallback 写空 JSON。** 若 recorder 没收到任何 case(进程里忘了喂),`FlushJson` 返回
   **Err**,listener 用 `ADD_FAILURE()` 令进程非零退出(见 §4.4)。**禁止**写一个 `"cases": []` 的看似
   正常文件骗过下游;**禁止**只 `Log` 不 fail(日志会被 CTest 当正常输出,benchmark 仍 passed)。
4. **不许造无语义 wrapper。** JSON 写出若标准库够用(手写或 `std::ostringstream`),不要为它包一个
   "JsonWriter 框架"(guidelines §4.2 条 12)。也不要把 Python 端能做的聚合硬塞进 C++。
5. **环境指纹 A1 只采集、不匹配。** compatibilityKey 的匹配语义是 A2。A1 在 JSON 里留这些字段并填入能
   采集到的值(os/arch/compiler 宏),但**不写任何"找不到就跳过"的比对分支** —— 那会越界到 A2 且容易埋
   silent fallback。
6. **schemaVersion 必须有且为整数。** 缺了它 A2 的 baseline 解析会漂移(macro plan A-P1 明确)。起始值 `1`。
7. **最小改动。** 6 个 `bench_*.cpp` 每个只加"喂 recorder + 进程末 flush"两类调用,不重排、不改测试逻辑。

---

## 3. 设计:数据流(先看清再写)

```
每个 bench_*.cpp 进程:
  TEST(...) {
    auto summary = Measure<kBatches>(kIters, fn);   // 现有,不动
    PrintResult("float3 dot", summary);             // 现有,保留(人读)
    Recorder().Add({ name:"float3 dot", group:"vec3", summary, iterations:kIters });  // 新增(机读)
    ... 多个 case ...
  }
  // 进程退出前(见 §4.4 触发点):Recorder().FlushJson("<target>.json")
        │
        ▼  并行安全:每进程一个文件
  build/debug-nmake/benchmark-results/duct_bench_vec3.json
  build/debug-nmake/benchmark-results/duct_bench_mat4.json
  ... (6 个)
        │
        ▼  离线聚合(Python,ctest 之后手动/CI 调)
  python tools/benchmark/collect_results.py --input-dir build/debug-nmake/benchmark-results \
                                            --output build/debug-nmake/benchmark-results.json
        │
        ▼
  benchmark-results.json  { schemaVersion, generatedAt, environment, cases:[...] }
```

---

## 4. C++ 侧实现细节(`bench_utils.h`)

### 4.1 新增类型(追加到 `namespace duct::bench`,不动现有 `BenchmarkSummary` / `Measure` / `Consume` / `PrintResult`)

```cpp
struct BenchmarkCase {
    std::string name;          // 如 "float3 dot"
    std::string group;         // 如 "vec3"(同一进程内可多组)
    double bestNsPerOp = 0.0;  // 直接来自 BenchmarkSummary,不重算
    double medianNsPerOp = 0.0;
    double worstNsPerOp = 0.0;
    double opsPerSec = 0.0;    // = median>0 ? 1e9/median : 0(与 PrintResult 同口径)
    long long iterations = 0;  // 该 case 的每 batch iteration 数(各 case 不同,实测)
    int batchCount = 0;        // 该 case 的采样批次数 = Measure<BatchCount> 模板参(各 case 不同)
    int warmupIterations = 0;  // = iterations>10 ? iterations/10 : 1(bench_utils.h:28,per-case 派生)
    double checksum = 0.0;     // 防优化 + 跨运行一致性弱校验
};
```

> **为何 batchCount/warmupIterations 在 case 级、不在进程级(实测 2026-06-12)**:
> - **`iterations` 在部分进程内不统一** —— `bench_simd` 同进程有 `kIterations=250000`(三角函数等)与
>   `simd points` 的 `1000`;`bench_bvh` 有 `Measure<8>(20)` 与 `Measure<8>(500)`;`bench_noise` 有
>   `kIterations=5000` 与 `kIterations/5`。(vec3/mat4/culling 进程内 iterations 统一,但跨 target 仍不同。)
> - **`BatchCount` 跨 target 不统一**(同一进程内统一):实测 vec3/mat4/simd 用 `Measure<kBatches>`(`kBatches=7`),
>   bvh/culling/noise 用 `Measure<8>`。即每个 .cpp 内只有一个 BatchCount,但 6 个 target 有 7/8 两种值。
> - **`warmupIterations` 由 `bench_utils.h:28` 按每个 case 的 iterations 派生**,故随 iterations 变。
>
> 综上:既然 iterations(部分进程内)与 BatchCount(跨 target)都无法用单一进程级值表达,**统一按 per-case
> 记录最简单且无歧义**,不必区分"哪些进程内统一"。所以**没有顶层 `run` 块**,字段进 `BenchmarkCase`。
> (那是上一版"6 bench 统一 BatchCount"错误假设的修正。)

> 注:`name`/`group` 用 `std::string`(进程内拥有,生命周期到 flush)。这是 benchmark 测量框架,不是热路径
> 组件,`std::string` 可接受(guidelines 不强制热路径以外用 string_view)。
> `batchCount`/`warmupIterations` 由 `Measure<BatchCount>` 内部产生 —— 见 §4.1b 如何把它们带出来。

### 4.1b 让 `Measure` 把 batchCount/warmupIterations 带出来(否则 case 拿不到)

实测 `BenchmarkSummary`(`bench_utils.h:11-16`)只含 best/median/worst/checksum,**不含 batchCount/warmup**。
`BatchCount` 是模板参、`warmupIterations` 是 `Measure` 内局部变量,调用方拿不到。两种合规做法(选一,报告说明):

- (a) 给 `BenchmarkSummary` 加 `int batchCount` + `int warmupIterations` 字段,`Measure<BatchCount>` 填入
  (`batchCount = BatchCount`,`warmupIterations` = 现有 `:28` 计算值)。调用方从 summary 读。**改动最小、最直接。**
- (b) 调用方在构造 `BenchmarkCase` 时显式重复传 `BatchCount` 和 iterations,自行按 `:28` 公式算 warmup。
  **不推荐**:公式重复 = 漂移风险(若 `Measure` 改 warmup 策略,case 值就错)。
- **优先 (a)**,单一事实源。不许让 case 的 warmupIterations 与 `Measure` 实际用的不一致(那是 silent 不一致)。

### 4.2 进程级 recorder + 输出路径决策

- recorder 用**进程内单例**(函数内 `static`,thread-safe-by-C++11-statics),提供:
  - `void Add(BenchmarkCase)`(由各 TEST 调用)。
  - `Result<void> FlushJson(std::string_view outputPath)`。**必须返回 `Result<void>`,不许返回 bool + log**
    (`result.h` 风格;flush 失败要能被 listener 转成进程非零退出 —— 见 §4.4。**日志 ≠ 测试失败**)。

- **输出目录如何拿到(实测修正,2026-06-12,推翻原方案 A)**:**"默认写 CWD" 的方案不成立。**
  实测 CTest 为每个 benchmark 生成的 `WORKING_DIRECTORY` 是 `build/<preset>/tests/benchmark/math`
  (证据:`build/debug-nmake/tests/benchmark/math/duct_bench_vec3[1]_tests.cmake:2` 的
  `WORKING_DIRECTORY D:/.../build/debug-nmake/tests/benchmark/math`),**不是** `build/<preset>/`。
  若进程默认写 CWD 下 `benchmark-results/`,文件会落到
  `build/<preset>/tests/benchmark/math/benchmark-results/`,而聚合器(§5)和 A3 CI 去
  `build/<preset>/benchmark-results/` 找 → 找不到 → 诱导 "找不到就跳过/手改路径" 的 silent fallback。
  **这条捷径被禁。**

- **唯一合规方案(必须改 CMake,显式注入输出目录)**:在 `tests/benchmark/math/CMakeLists.txt` 通过
  `duct_add_gtest` 已支持的 `PROPERTIES` 透传(`DuctTests.cmake:8,41,43-46` 把 PROPERTIES 传给
  `gtest_discover_tests`),给每个 benchmark 注入 `ENVIRONMENT`:

  ```cmake
  duct_add_gtest(duct_bench_vec3
      SOURCES bench_vec3.cpp
      LIBS duct_core
      LABELS benchmark
      PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${CMAKE_BINARY_DIR}/benchmark-results;DUCT_BENCH_TARGET=duct_bench_vec3"
  )
  ```

  - `${CMAKE_BINARY_DIR}` 在 NMake 下解析为 `.../build/debug-nmake`,Ninja 下 `.../build/debug` 等 ——
    **始终是 `build/<preset>` 根**,正是聚合器期望的落点(与 WORKING_DIRECTORY 无关,因为是绝对路径)。
  - **注意 CMake list 分隔符**:`ENVIRONMENT` 多个变量用 `;` 分隔,而 `;` 在 CMake 里是 list 分隔符。
    需要时用 `"VAR1=a\;VAR2=b"` 转义或写成两个 `set_property(... APPEND PROPERTY ENVIRONMENT ...)`。
    执行者实测哪种被 `gtest_discover_tests` 正确透传,在报告说明。
  - 进程启动读 `DUCT_BENCH_OUTPUT_DIR`,`std::filesystem::create_directories` 确保存在,写
    `<DUCT_BENCH_TARGET>.json`。
- **错误处理(反 silent)**:
  - `DUCT_BENCH_OUTPUT_DIR` 未设 → `FlushJson` 返回 **Err**,listener 令进程非零退出。**不许 fallback 到
    CWD**(已证实落错目录)。"忘了注入环境变量"必须立刻红灯,而不是悄悄写错地方。
  - `DUCT_BENCH_TARGET` 未设 → 回退 `argv[0]` basename;再拿不到 → `FlushJson` 返回 **Err**
    (**不静默用 "unknown.json"**,否则多进程都叫 unknown 会互覆盖)。
- **禁止**:依赖默认 CWD(已证实落错目录);用 `__FILE__` 拼路径写源码树(污染 repo);固定绝对路径;
  多进程写同名文件。

> 为何推翻原 spec 的"零 CMake 改动方案 A":实测 `WORKING_DIRECTORY` 证明默认 CWD 写错地方。与其让下游
> 聚合器猜目录(silent fallback 温床),不如在 CMake 用 `${CMAKE_BINARY_DIR}` 锚定绝对落点。这符合
> OVR-000(缺前置就补正规前置,不用临时约定顶替)与 A1 反捷径护栏 1。

### 4.3 JSON schema(进程产出的 per-target 文件 — A2 的硬输入合同)

> **本 schema v1 是 A2 派生 compatibilityKey 的硬输入合同。** A2 不得反向要求 A1 补字段。因此
> `environment` 必须一次性包含 A2 §3.1 compatibilityKey 所需的**全部**维度(os/arch/compiler/buildConfig/
> simd/cpuFamily/cpuBrand)。下面每个字段都给出真实采集来源 —— **没有 "unknown" 退路**(除 §4.3.1
> 列明的、A2 已接受的少数降级位)。

```json
{
  "schemaVersion": 1,
  "target": "duct_bench_vec3",
  "generatedAtUtc": "2026-06-12T10:30:00Z",
  "environment": {
    "os": "windows",
    "arch": "x64",
    "compiler": "msvc",
    "compilerVersionMacro": "1943",
    "buildConfig": "Debug",
    "simd": "SSE4_1",
    "cpuFamily": "amd-zen4",
    "cpuBrand": "AMD Ryzen 7 7700 8-Core Processor"
  },
  "cases": [
    {
      "name": "float3 dot",
      "group": "vec3",
      "bestNsPerOp": 44.91,
      "medianNsPerOp": 45.03,
      "worstNsPerOp": 46.10,
      "opsPerSec": 22207417.0,
      "iterations": 1000000,
      "batchCount": 7,
      "warmupIterations": 100000,
      "checksum": 1234567.654321
    }
  ]
}
```

- **`batchCount` / `warmupIterations` 是 per-case 字段**(见 §4.1 实测:进程内不统一),A2 metadata 的
  `sampleCount`/`warmupCount` 按 case 读取。**无顶层 `run` 块。**

- `environment` 字段采集来源(**全部必填,这是与 A2 的合同**):
  - `os`:`DUCT_PLATFORM_WINDOWS` / `DUCT_PLATFORM_LINUX`(AGENTS "Build Variants" 表)→ `"windows"`/`"linux"`。
  - `compiler`:`_MSC_VER` → `"msvc"` / `__clang__` → `"clang"` / `__GNUC__` → `"gcc"`。
  - `compilerVersionMacro`:`_MSC_VER` 值 / `__clang_major__.__clang_minor__` / `__GNUC__.__GNUC_MINOR__`。
  - `buildConfig`:`DUCT_DEBUG` → `"Debug"` / `DUCT_DEVELOPMENT` → `"RelWithDebInfo"` / `DUCT_RELEASE` → `"Release"`。
  - `arch`:`_M_X64` / `__x86_64__` → `"x64"`;`_M_ARM64` / `__aarch64__` → `"arm64"`。
  - `simd`:**必须用 `duct::math::simd::DetectBackend()` 的运行时结果**(实测存在:`engine/core/math/simd.h:98`
    `DetectBackend()` + `:18` `BackendName()`),映射为 `"Scalar"`/`"SSE4_1"`/`"AVX2"`/`"NEON"` 等稳定串。
    **不许写 "unknown"** —— DetectBackend 是运行时 cpuid,benchmark 进程一定能拿到。这正是 A2 §3.3 要求的
    真值,A1 一次填对,A2 无需回头。
  - `cpuBrand`:用 `__cpuid`(MSVC `<intrin.h>`)/ `__get_cpuid`(GCC/Clang `<cpuid.h>`)读 CPU brand string
    (leaf 0x80000002–0x80000004)。这是 A2 metadata + cpuFamily 推导的来源。
  - `cpuFamily`:由 cpuid family/model 或 brand string 推导一个**粗粒度稳定标识**(如 `amd-zen4` /
    `intel-raptorlake` / `x86-64-generic`)。**推导规则写在 `bench_utils.h` 注释里并保持稳定**(同一 CPU
    每次产出同值,否则 A2 baseline 文件名会漂移)。若无法精确识别微架构,**降级为 `x86-64-generic` /
    `arm64-generic`(按 arch)**,不是 "unknown" —— 这样 compatibilityKey 仍稳定可比(见 §4.3.1)。
- `generatedAtUtc`:`std::chrono::system_clock` + `std::format("{:%FT%TZ}")` 或等价;拿不到则**省略该字段**
  (它只进 metadata,不参与 compatibilityKey,可缺;**不要写假时间**)。
- JSON 写出:手写转义最小集合(`"` `\` 控制字符)或 `std::ostringstream`。数值足够精度(`%.6f` 或
  `std::setprecision`),保证回读不丢有效位。

#### 4.3.1 允许的降级位(A2 已接受,不算 silent fallback)

只有一处允许降级:`cpuFamily` 在无法精确识别微架构时降级为 `<arch>-generic`。**这不是 fallback**,因为:
(a) 它仍是确定性的稳定值(同机同结果);(b) A2 用它作 compatibilityKey 维度,generic 机器之间仍可比;
(c) 它显式可见在 JSON 里,不是悄悄跳过。**os/arch/compiler/buildConfig/simd/cpuBrand 六项不允许任何降级
或 "unknown"** —— 它们都有确定的编译期宏或运行时 cpuid 来源。

### 4.4 flush 触发点(关键:GTest 进程何时写文件 + flush 失败如何变红灯)

- 用 GTest 的**全局事件监听器**在**所有 test 跑完后**单次 flush。优先
  `::testing::AddGlobalTestEnvironment(new BenchmarkFlushEnvironment)`,在其 `TearDown()` 调用
  `Recorder().FlushJson(...)`。这样无需给每个 target 写自定义 main(现有 target link `GTest::gtest_main`,
  `DuctTests.cmake:26`)。
- **flush 失败必须转成进程非零退出(反 silent 的核心)**:`FlushJson` 返回 `Result<void>`,在
  `TearDown()` 里若 `IsErr()`:
  - 调用 `ADD_FAILURE() << result.GetMessage();`(让 GTest 进程退出码非零 → CTest 判该 benchmark
    FAILED),**或** `GTEST_FAIL()`。**不许只 `Log(...)` 就返回** —— 日志会被 CTest 当正常输出忽略,
    benchmark 仍显示 passed,下游聚合器拿不到文件却以为一切正常 = silent fallback。
  - 触发 `FlushJson` 返回 Err 的情形(§4.2):`DUCT_BENCH_OUTPUT_DIR` 未设、目录创建失败、target 名无法
    确定、写文件 IO 失败、recorder 收到 0 个 case(空结果)。
- **空结果也要红灯**:若 `Recorder` 一个 case 都没收到(进程里忘了 `Record(...)`),`FlushJson` 返回 Err
  而不是写 `"cases": []` 的看似正常文件(对应 §2 护栏 3)。
- **必须进程级单次 flush**,不是 per-TEST(多 TEST 会重复写/覆盖)。

### 4.5 6 个 bench_*.cpp 的改动模式(以 bench_vec3.cpp 为样板)

每个 case 现有形态:
```cpp
duct::bench::PrintResult("float3 dot", duct::bench::Measure<kBatches>(kIters, [&](int n){...}));
```
改成(保留 printf,叠加 recorder):
```cpp
const auto dotSummary = duct::bench::Measure<kBatches>(kIters, [&](int n){...});
duct::bench::PrintResult("float3 dot", dotSummary);
duct::bench::Record("float3 dot", "vec3", dotSummary, kIters);  // 新增 helper,内部构造 BenchmarkCase 入单例
```
> `Record(name, group, summary, iterations)` 在 `bench_utils.h` 提供,内部算 `opsPerSec` 与现有
> `PrintResult` 同口径(`median>0 ? 1e9/median : 0`),保证 JSON 与 printf 同源。

---

## 5. Python 聚合器(`tools/benchmark/collect_results.py`)

### 5.1 行为

```bash
python tools/benchmark/collect_results.py \
    --input-dir build/debug-nmake/benchmark-results \
    --output    build/debug-nmake/benchmark-results.json
```

- 扫描 `--input-dir` 下所有 `*.json`(每个是一个 target 产物)。
- 校验每个文件有 `schemaVersion`;**版本不被支持 → 显式报错退出非零**(不静默跳过)。
- 合并成单个对象:

  ```json
  {
    "schemaVersion": 1,
    "generatedAtUtc": "...",
    "environment": { ... },
    "cases": [ /* 所有 target 的 cases 平铺,每个 case 带 "target" 字段标明来源,
                  并原样保留 per-case 的 batchCount / warmupIterations / iterations(不丢弃) */ ]
  }
  ```

- **聚合器原样保留每个 case 的全部字段**(含 `batchCount`/`warmupIterations`/`iterations`),只追加 `target`
  来源标记。**不得在聚合时丢弃 case 级 metadata** —— A2 §3.2 要按 case 读 `sampleCount`/`warmupCount`。

- `environment`:若各 per-target 文件的 environment 一致 → 取其一;**不一致 → 报错退出**(说明跑在混合
  环境,聚合无意义)。这是显式失败,不是 fallback。
- 找不到任何输入文件 → 退出非零 + 明确信息("no benchmark result files found in <dir>"),不写空 output。

### 5.2 约束

- 只用 Python 标准库(`json` / `pathlib` / `argparse` / `sys`)。无第三方依赖。
- 对齐 `tools/archmap/` 的代码风格(若有 type hint / docstring 习惯,跟随)。
- 退出码:成功 0;任何校验失败非零(供 A3 CI 判定)。
- **不做比对/门禁**(A2 的 `compare_results.py` 才做)。聚合器只合并 + 结构校验。

### 5.3 最小测试

- 在 `tools/benchmark/`(或 `tools/benchmark/tests/`)加一个 Python 测试:喂 2 个假 per-target JSON →
  断言聚合输出 cases 数 = 两者之和、schemaVersion 透传、environment 一致时取一份、不一致时抛错。
- 跑法写进报告(如 `python -m pytest tools/benchmark/tests` 或 `python tools/benchmark/tests/test_collect.py`)。

---

## 6. 构建与验证(watchdog 包裹)

```powershell
# 1. 构建 benchmark target(NMake,watchdog)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_bench_vec3

# 2. 跑 benchmark-only preset(A0 建)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-benchmark --output-on-failure

# 3. 聚合
python tools/benchmark/collect_results.py --input-dir build/debug-nmake/benchmark-results --output build/debug-nmake/benchmark-results.json

# 4. 默认流仍不受影响(回归)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```

---

## 7. 验收清单

- [ ] 6 个 `bench_*.cpp` 跑完后,`benchmark-results/` 下恰好 6 个 `<target>.json`,文件名 = target 名。
- [ ] **输出落点正确**:JSON 实际落在 `build/<preset>/benchmark-results/`(= `${CMAKE_BINARY_DIR}/benchmark-results`),
      **不是** `build/<preset>/tests/benchmark/math/...`。贴 `ls build/debug-nmake/benchmark-results/` 证明。
- [ ] 每个 JSON 有 `schemaVersion: 1` + 完整 `environment`(os/arch/compiler/buildConfig/simd/cpuFamily/cpuBrand
      全填,simd 非 "unknown")+ 非空 `cases`。
- [ ] **每个 case 带 `batchCount` / `warmupIterations` / `iterations`**(per-case,无顶层 `run` 块);
      抽查 `bench_simd` 的 `simd points`(iterations=1000)与 `simd m4*m4`(iterations=250000)两 case 的
      值确实不同(证明 per-case 正确、未被错误统一)。`warmupIterations` == `Measure` 实际用值(§4.1b 单一事实源)。
- [ ] **flush 失败转红灯**:故意不注入 `DUCT_BENCH_OUTPUT_DIR` 跑一次 → 该 benchmark CTest 显示 **FAILED**
      (不是 passed + 静默)。贴输出。
- [ ] **数值一致性**:同一运行,某 case 的 `medianNsPerOp` == printf 的 median(贴对照行)。
- [ ] 并行验证:`ctest --preset debug-benchmark -j6` 跑完仍是 6 个完整文件(无互相覆盖)。
- [ ] 聚合器产出单个 `benchmark-results.json`,cases 数 = 6 个文件 cases 之和。
- [ ] 聚合器 mixed-environment / 空目录 / 坏 schemaVersion 三种情况均**显式非零退出**(贴一次错误输出)。
- [ ] Python 测试通过。
- [ ] 默认流 `debug-nmake-no-benchmark` 仍不含 benchmark(A0 隔离未被破坏)。
- [ ] `git diff`:动了 `bench_utils.h` + 6 个 `bench_*.cpp` + `tests/benchmark/math/CMakeLists.txt`
      (注入 ENVIRONMENT)+ 新增 `tools/benchmark/*`;未碰测量算法、未碰 `duct_add_gtest` 函数本体、未引第三方库。

## 8. 完成定义(DoD)

1. per-target JSON 落地、并行安全、数值与 printf 同源。
2. 聚合器合并 + 结构校验 + 显式失败(无 silent fallback)。
3. schemaVersion 就位(A2 baseline 解析前置)。
4. 未越界到 A2(无门禁/baseline/比对)、未碰测量算法。
5. 报告含 §1.2 全部产出 + §7 清单。
6. 后续提示:A2 将基于 `environment` 拆 compatibilityKey + 写 `compare_results.py --gate/--trend-only`。
