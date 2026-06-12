<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch A0 — Benchmark 默认流隔离契约(preset / AGENTS / testing-gates 三处同步)

> 文档性质:可分发给次级模型(Sonnet 4.6)执行的任务计划(execution spec)。
> 创建日期:2026-06-12
> 上游路线图:`docs/implementation/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 A0)。
> 宏观依据:`docs/implementation/core-foundation-and-benchmark-macro-plan.md` 主线 A-Phase 0。
> **前置条件:无。这是整条 A/B 路线的起点,唯一零依赖、可立刻执行的 batch。**
> 本批次目标:让 benchmark 从"默认本地全量测试流"里隔离出去 —— 但**只改契约/配置,不写任何 C++ 代码**。
> 终态:默认测试命令(AGENTS 文档 + 本地 NMake gate)不再触发 6 个 benchmark target;benchmark 变成
> 显式 opt-in;新增 4 个 CTest test preset;gate 契约文档(单一事实源)同步声明。
>
> **本批次不碰代码、不碰 benchmark 实现、不挂新 label。** label 已经挂好(见 §3.1 实测),A0 只解决
> "没有任何 preset/流去消费这个 label"。挂 label、写 JSON 是 A1 的事,本 spec 不展开。

---

## 0. 范围

### 0.1 范围内

- `CMakePresets.json`:
  - 新增 **1 个 configurePreset** `release-vcpkg-nmake`(release + 本地 vcpkg,benchmark 门禁入口需要;
    实测裸 `release` 无 vcpkg 配不起 GTest —— 见 §4.0)。binaryDir = `build/release-nmake`。
  - 新增 **1 个 buildPreset** `release-vcpkg-nmake`(实测:buildPreset 独立声明,不随 configurePreset
    自动出现;门禁链需 `cmake --build --preset release-vcpkg-nmake` —— 见 §4.0b)。
  - 新增 **4 个 testPreset**:
    - `debug-no-benchmark`、`debug-nmake-no-benchmark` —— 排除 benchmark label(默认验证用)。
    - `debug-benchmark`(→ `debug-vcpkg-nmake`)、`release-benchmark`(→ `release-vcpkg-nmake`)—— 只跑 benchmark label(opt-in)。

  **preset → binaryDir 映射(下游 A1/A2/A3 按此找 benchmark JSON 落点,勿猜)**:

  | preset(configure/build) | binaryDir | benchmark JSON 落点(A1 = `${CMAKE_BINARY_DIR}/benchmark-results`) |
  |---|---|---|
  | `debug-vcpkg-nmake`(debug-benchmark 用) | `build/debug-nmake` | `build/debug-nmake/benchmark-results/` |
  | `release-vcpkg-nmake`(release-benchmark 用) | `build/release-nmake` | `build/release-nmake/benchmark-results/` |
- `AGENTS.md` "Build & Test Commands" 段:把 "Run all tests" 与本地 NMake gate 命令换成 no-benchmark preset。
- `docs/architecture/05-infrastructure/testing-gates.md`(gate 契约的**唯一事实源**):§Current Local Gates
  写明默认本地 gate 用 no-benchmark preset、benchmark 是独立 opt-in gate;§Performance Gates 把相关条目
  从 planned 标注为"A 主线推进中"。走 archmap 全流程(若改了 front-matter)。

### 0.2 范围外

- ❌ **不写任何 C++ / Python 代码。** 不碰 `bench_utils.h`、不碰任何 `bench_*.cpp`、不新建 `tools/benchmark/`。
- ❌ **不碰 `cmake/DuctTests.cmake` 的 `duct_add_gtest`。** label 已生效(§3.1 先证明)。
- ❌ 不新建第二份 gate policy 文档。所有 gate 语义改动只进 `testing-gates.md`。
- ❌ 不改 `.github/workflows/ci.yml`(那是 A3)。
- ❌ 不改现有 6 个 benchmark 的 `LABELS benchmark`(已挂)。
- ❌ 不**删除/改动**现有 configurePreset/buildPreset。**唯一允许新增的是 §4.0 的 `release-vcpkg-nmake`
  configurePreset + §4.0b 的同名 buildPreset**(benchmark 门禁入口必需);除它们之外只加 testPreset,
  不碰其他 preset。

---

## 1. 执行协议

### 1.1 必读(开工前)

1. `AGENTS.md` —— 尤其 "Command Execution Rules"、"Build & Test Commands"、"Architecture Doc Changes (archmap)"。
2. `docs/implementation/core-foundation-and-benchmark-macro-plan.md` §0、§0.1、§0.2、A-Phase 0。
3. `docs/architecture/05-infrastructure/testing-gates.md` 全文(它是 gate 契约事实源;找 §Current Local Gates、§Performance Gates、§Anti-Shortcut)。
4. `CMakePresets.json` 现有 `testPresets` 数组(本 spec §4 给出锚点行号)与现有 `debug-gpu` test preset(白名单范式样板)。
5. 本文档。

### 1.2 完成后报告

- `ctest --preset debug -N -L benchmark` 的输出(证明 6 个 benchmark 被 label 选中)。
- `ctest --preset debug-nmake-no-benchmark -N` 与 `ctest --preset debug-nmake -N` 的 test 计数差(应恰好差 benchmark 数)。
- 4 个新 preset 各自 `-N`(列出但不执行)的结果。
- archmap 全流程命令输出(若改了 testing-gates front-matter)。
- 列出所有被改文件 + 一句话说明每处改动。
- 明确声明:本批次未写任何 C++/Python 代码、未碰 benchmark 实现、未碰 `duct_add_gtest`(只改
  CMakePresets/AGENTS/testing-gates 三个契约+配置文件,且新增的 `release-vcpkg-nmake` 是 preset 配置不是代码)。
- `cmake --preset release-vcpkg-nmake` 实际 configure 通过(GTest/vcpkg 能解析)的输出尾部。

---

## 2. 反捷径护栏(本批次专属,违反即判失败)

1. **不许用"跑得通就行"代替"证明 label 已生效"。** 第一步必须先跑 `-N -L benchmark`(§3.1),拿到
   6 个 benchmark 的列表再动手。若列表不是 6 个,**停下上报**,不要去改 `duct_add_gtest` 凑数 —— 那是
   超出 A0 范围的动作,需要单独评估。
2. **不许新建第二份 gate 文档。** macro plan §0 已明确权威 gate contract 是
   `docs/architecture/05-infrastructure/testing-gates.md`。任何"我建个 `docs/engineering/testing-gates.md`
   更方便"的念头都是制造文档漂移,禁止。
3. **不许只改 plan/spec 不改 AGENTS。** macro plan §0 实测结论:"隔离 benchmark 必须同步改
   AGENTS + CMakePresets + testing-gates.md 三处,光改 plan 无效"。三处缺一即未完成。
4. **不许把"排除"和"只跑"两种 filter 写反。** no-benchmark 用 `exclude`,benchmark-only 用 `include`。
   写完用 §3.2 的 `-N` 计数交叉验证,不靠肉眼。
5. **不许顺手改无关 preset / 格式化整个 JSON 文件。** 只新增 §4.0 configurePreset + §4.0b buildPreset +
   §4.2 的 4 个 testPreset 对象,不动其他条目、
   不重排、不重新缩进已有内容(AGENTS 非协商规则 1:最小改动)。
6. **不许 silent fallback。** 若某个现有 configurePreset 名字与 macro plan 假设不符(见 §4 实测的真实
   名字),按**实测的真实名字**写,不要硬凑一个不存在的 configurePreset 名 —— 那会让 preset 无法解析。

---

## 3. 前置证明步骤(必须先做,产出贴进报告)

### 3.1 证明 benchmark label 已生效(不是新建)

```bash
# 需先 configure 过 debug preset(已有 build/debug 则跳过 configure)
ctest --preset debug -N -L benchmark
```

预期:列出 6 个 benchmark(`duct_bench_mat4` / `vec3` / `simd` / `culling` / `bvh` / `noise`,各自
`gtest_discover_tests` 展开的 case)。**这一步证明 label 已挂好,A0 无需碰 `duct_add_gtest`。**
若列表为空或不足:停下上报,不要在 A0 内修 `duct_add_gtest`。

### 3.2 记录隔离前的基线计数(改完用于交叉验证)

> 本仓库本地 shell 是 PowerShell(AGENTS:命令按当前 shell 写)。`ctest -N` 末行形如 `Total Tests: N`。

```powershell
# PowerShell(本机默认)
ctest --preset debug -N | Select-Object -Last 1               # 全量 test 总数(含 benchmark)
ctest --preset debug -N -L benchmark | Select-Object -Last 1  # 仅 benchmark 数
```

```bash
# Bash(若在 Git-Bash/WSL 下)
ctest --preset debug -N | tail -1
ctest --preset debug -N -L benchmark | tail -1
```

记下两个数。A0 完成后,`debug-no-benchmark -N` 的总数应 = 全量总数 − benchmark 数。

---

## 4. CMakePresets.json 改动(实测锚点,照抄范式)

### 4.0 先补一个 release+vcpkg configure preset(实测缺口,必做)

**实测问题(2026-06-12)**:现有 `release` configurePreset(`CMakePresets.json:25-33`)是**裸 Ninja preset**:
只有 `CMAKE_BUILD_TYPE: Release` + `CMAKE_EXPORT_COMPILE_COMMANDS`,**无 `CMAKE_TOOLCHAIN_FILE`、无
VCPKG_INSTALLED_DIR**。而 benchmark target link `GTest::gtest_main`(`DuctTests.cmake:26`),GTest 由
vcpkg 提供。**所以 `release-benchmark` 若指向裸 `release`,本地基准机上 configure 会因找不到 GTest 失败**
—— 而总账 DoD(`core-foundation-and-benchmark-batch-breakdown.md` §每阶段验收第 4 点)把 `release-benchmark`
当本地性能门禁入口。门禁入口配不起 = 门禁不可复现。

**做什么**:新增一个 release + 本地 vcpkg + NMake 的 configure preset(与本地基准机一致,对齐
`debug-vcpkg-nmake` 的 vcpkg 接法)。建议名 `release-vcpkg-nmake`:

```json
{
  "name": "release-vcpkg-nmake",
  "displayName": "Release with local vcpkg using NMake (benchmark gate)",
  "description": "Local benchmark performance-gate preset. Release optimization + local vcpkg tree, NMake for stable output.",
  "generator": "NMake Makefiles",
  "binaryDir": "${sourceDir}/build/release-nmake",
  "cacheVariables": {
    "CMAKE_BUILD_TYPE": "Release",
    "CMAKE_EXPORT_COMPILE_COMMANDS": "ON",
    "CMAKE_TOOLCHAIN_FILE": "${sourceDir}/cmake/duct_vcpkg_toolchain.cmake",
    "VCPKG_INSTALLED_DIR": "${sourceDir}/build/debug/vcpkg_installed",
    "VCPKG_TARGET_TRIPLET": "x64-windows",
    "VCPKG_MANIFEST_INSTALL": "OFF",
    "CMAKE_CXX_COMPILER": "cl"
  }
}
```

> 字段照抄 `debug-vcpkg-nmake`(`CMakePresets.json:57-71`),仅 `CMAKE_BUILD_TYPE` 改 Release、`binaryDir`
> 改 `build/release-nmake`、displayName/description 改。**复用 `build/debug/vcpkg_installed`**(与
> debug-nmake 同一 vcpkg 树,Release/Debug 的 C++ 运行时由 vcpkg triplet 处理;若实测 Release 需独立 triplet
> 树,停下上报,不要硬塞)。
> `release-benchmark` testPreset(§4.2)的 `configurePreset` 指向这个 `release-vcpkg-nmake`,**不指向裸
> `release`**。

> **不要**为了省事让 `release-benchmark` 指向裸 `release` 然后"反正本地能跑就行" —— 实测它配不起 GTest,
> 这是 OVR-000 反捷径要防的"缺前置就凑合"。

### 4.0b 同步补 `release-vcpkg-nmake` 的 buildPreset(实测:buildPreset 不会自动存在)

**实测问题(2026-06-12)**:`buildPresets` 是 `CMakePresets.json` 里**独立声明的数组**(`:181`),
configurePreset 不会自动生成对应 buildPreset。本地基准机门禁要先 `cmake --build` 再 `ctest`
(总账 §每阶段验收第 4 点),所以必须有 canonical buildPreset,否则 `cmake --build --preset release-vcpkg-nmake`
会报 unknown preset。

**做什么**:在 `buildPresets` 数组(`:181`,照 `debug-vcpkg-nmake` buildPreset `:208-210` 范式)新增:

```json
{
  "name": "release-vcpkg-nmake",
  "configurePreset": "release-vcpkg-nmake",
  "configuration": "Release"
}
```

> 这样本地门禁链是:`cmake --preset release-vcpkg-nmake`(configure)→
> `cmake --build --preset release-vcpkg-nmake`(build)→ `ctest --preset release-benchmark`(test)。
> 三个 preset 名:configure 与 build 同名 `release-vcpkg-nmake`,test 叫 `release-benchmark`(指向该 configure)。

### 4.1 实测事实(2026-06-12,必须按真实名字写)

- `testPresets` 数组起始于约 `CMakePresets.json:272`(`"testPresets": [`)。
- 现有 test preset 与其 configurePreset 映射(实测):

  | testPreset name | configurePreset | configuration |
  |---|---|---|
  | `debug` | `debug` | Debug |
  | `debug-nmake` | `debug-vcpkg-nmake` | Debug |
  | `debug-gpu` | `debug-vcpkg-gpu` | Debug |
  | `release`(configurePreset 存在,见下) | `release` | — |

- **白名单范式样板** = 现有 `debug-gpu`(约 `CMakePresets.json:353-364`):

  ```json
  {
    "name": "debug-gpu",
    "configurePreset": "debug-vcpkg-gpu",
    "configuration": "Debug",
    "filter": {
      "include": {
        "label": "gpu"
      }
    },
    "output": {
      "outputOnFailure": true
    }
  }
  ```

- **release configurePreset 的真实名字**:开工时用 `rg -n '"name": "release"' CMakePresets.json`
  在 `configurePresets` 段确认(本 spec 假设其为 `release`;若实测不同,用实测名)。**不要凭假设写。**

### 4.2 新增 4 个 testPreset(追加到 `testPresets` 数组,放在 `debug-gpu` 之后或数组末尾)

> 字段写死,照 `debug-gpu` 范式。`exclude` vs `include` 是 no-benchmark 与 benchmark-only 的唯一区别。

```json
{
  "name": "debug-no-benchmark",
  "configurePreset": "debug",
  "configuration": "Debug",
  "filter": {
    "exclude": {
      "label": "benchmark"
    }
  },
  "output": {
    "outputOnFailure": true
  }
},
{
  "name": "debug-nmake-no-benchmark",
  "configurePreset": "debug-vcpkg-nmake",
  "configuration": "Debug",
  "filter": {
    "exclude": {
      "label": "benchmark"
    }
  },
  "output": {
    "outputOnFailure": true
  }
},
{
  "name": "debug-benchmark",
  "configurePreset": "debug-vcpkg-nmake",
  "configuration": "Debug",
  "filter": {
    "include": {
      "label": "benchmark"
    }
  },
  "output": {
    "outputOnFailure": true
  }
},
{
  "name": "release-benchmark",
  "configurePreset": "release-vcpkg-nmake",
  "configuration": "Release",
  "filter": {
    "include": {
      "label": "benchmark"
    }
  },
  "output": {
    "outputOnFailure": true
  }
}
```

> 注 1:`debug-no-benchmark` 复用 `debug`(Ninja)configurePreset 作为 AGENTS "Run all tests" 的对应;
> `debug-nmake-no-benchmark` 复用 `debug-vcpkg-nmake` 作为 Windows 本地 agent gate(AGENTS 推荐 NMake)。
> 注 2:`debug-benchmark` 用 NMake configure(本地基准跑,稳定输出);`release-benchmark` 用 §4.0 新建的
> `release-vcpkg-nmake`(门禁优先 Release,见 macro plan §每阶段验收第 4 点)。**不指向裸 `release`**(配不起 GTest)。
> 注 3:`filter.exclude.label` / `filter.include.label` 的值是**正则**,benchmark label 精确匹配即可,
> 不要写成 `.*benchmark.*` 这类宽匹配,避免误伤将来同名前缀的 label。

### 4.3 自检

- JSON 合法(逗号、括号);用 `python -c "import json;json.load(open('CMakePresets.json'))"` 验证。
- `cmake --list-presets configure` 列出新增的 `release-vcpkg-nmake`。
- `cmake --list-presets test` 列出 4 个新 testPreset 名字。
- 4 个新 testPreset 的 `configurePreset` 都能在 `configurePresets` 段找到(`debug` / `debug-vcpkg-nmake` /
  `release-vcpkg-nmake`),否则 CTest 报 unknown preset。
- **实际 configure `release-vcpkg-nmake` 一次**(watchdog 包裹),确认 vcpkg/GTest 能解析、不报找不到 GTest:
  `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake`。
  这是 release-benchmark 门禁可复现的前提,必须实测,不能只写不验。

---

## 5. AGENTS.md 改动

定位 "## Build & Test Commands" 段(约 `AGENTS.md:80-103`)。改动点:

1. **"Run all tests"** 注释下的命令:
   `.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure`
   → 换成 `--preset debug-no-benchmark`。
   并在注释里补一句:"benchmark 已从默认流隔离;跑 benchmark 用 `debug-benchmark` / `release-benchmark`
   preset(见 §Benchmark)"。
2. **Windows local agent verification** 块里的 ctest 行:
   `... ctest --preset debug-nmake --output-on-failure`
   → 换成 `--preset debug-nmake-no-benchmark`。
3. 在 "Build & Test Commands" 段末尾**新增一小段**说明 benchmark 是 opt-in:

   ```powershell
   # Benchmark (opt-in, excluded from default test flow)
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-benchmark --output-on-failure
   # Performance gate (local baseline machine, Release-preferred)
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure
   ```

> 不动 "Build Variants & Defines" 表、不动其他段。只改测试命令相关行 + 加 benchmark 小段。

---

## 6. testing-gates.md 改动(gate 契约事实源,最关键)

> 这是 gate policy 的唯一事实源(macro plan §0:`id: testing-gates`,自述 ":22 This document is the
> gate contract")。**所有默认/opt-in/perf gate 语义只在这里声明。**

1. **§Current Local Gates**(或等价"当前本地门禁"段):写明
   - 默认本地 gate = `debug-nmake-no-benchmark`(Windows agent)/ `debug-no-benchmark`(通用),**不含 benchmark**。
   - benchmark 是**独立 opt-in gate**(`debug-benchmark` / `release-benchmark`),类比现有 GPU opt-in 段的表述方式。
2. **§Performance Gates**(macro plan §0 指出该段 `:108-121` 把 perf gate 列为 planned):
   把"从默认流隔离 benchmark""4 个 benchmark preset"这两条从 planned 标为"A 主线推进中(A0 已落地隔离;
   JSON/baseline/gate 在 A1/A2)"。**不要把 A1/A2 才做的 JSON/baseline/--gate 标成已完成** —— A0 只做隔离。
3. **§Anti-Shortcut**(若存在 `:138` "Do not treat benchmark output as a performance gate without a
   baseline and threshold"):保持不变,A0 不引入任何 gate 判定逻辑,正好符合这条。

### 6.1 archmap 流程(仅当改了 front-matter 时)

若改动**只动 prose、不动 front-matter**(status/layer/deps/standards/targets),则**无需** archmap。
若动了 front-matter,按 AGENTS "Architecture Doc Changes" 全流程:

```bash
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
# 若 archmap 非 console script:python -m archmap.cli check 等
```

> 本批次预期只改 testing-gates.md 的 **prose**(门禁描述),通常不动 front-matter。先 `git diff` 确认
> 没碰 front-matter;若确实没碰,在报告里写明"未改 front-matter,故未跑 archmap generate"。

---

## 7. 验收清单(逐项打勾,贴进报告)

- [ ] §3.1 `ctest --preset debug -N -L benchmark` 列出 6 个 benchmark(label 已生效证明)。
- [ ] `cmake --list-presets configure` 列出 `release-vcpkg-nmake`;`cmake --preset release-vcpkg-nmake`
      configure 通过(GTest 能解析,不报找不到)。
- [ ] `cmake --list-presets build` 列出 `release-vcpkg-nmake` buildPreset;
      `cmake --build --preset release-vcpkg-nmake --target duct_bench_vec3`(单 target 即可)构建通过
      (证明 buildPreset 可解析、门禁链 build 步骤不会 unknown preset)。
- [ ] `cmake --list-presets test` 列出 `debug-no-benchmark` / `debug-nmake-no-benchmark` /
      `debug-benchmark` / `release-benchmark`。
- [ ] `ctest --preset debug-no-benchmark -N` 总数 = `debug -N` 总数 − benchmark 数(交叉验证 exclude 生效)。
- [ ] `ctest --preset debug-benchmark -N` 只列 benchmark(交叉验证 include 生效)。
- [ ] AGENTS.md "Run all tests" 与 NMake gate 已换成 no-benchmark preset;benchmark opt-in 小段已加。
- [ ] testing-gates.md §Current Local Gates / §Performance Gates 已同步;无第二份 gate 文档。
- [ ] `git diff` 确认:只动了 CMakePresets.json + AGENTS.md + testing-gates.md;CMakePresets.json 只新增
      1 个 configurePreset + 1 个 buildPreset + 4 个 testPreset、无无关重排;未碰任何 .cpp / .h / .py /
      `duct_add_gtest` / ci.yml。
- [ ] (若动 front-matter)archmap 全流程绿。

## 8. 完成定义(DoD)

1. 三处(CMakePresets + AGENTS + testing-gates)同步改完,缺一不算完成。
2. configure/build/test 三类 preset 各自可解析:`release-vcpkg-nmake`(configure+build)能 configure+build,
   4 个 testPreset 的 `-N` 行为符合 exclude/include 语义(交叉验证通过)。
3. 无新建第二份 gate 文档、无代码改动、无 `duct_add_gtest` 改动。
4. 报告含 §1.2 全部产出 + §7 清单。
5. 风险/后续:在报告末尾点明"A1 将基于这 4 个 preset 加 per-target JSON 输出与聚合器"。
