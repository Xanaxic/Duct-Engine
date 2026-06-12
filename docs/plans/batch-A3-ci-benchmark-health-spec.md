<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch A3 — CI benchmark 健康检查 + 趋势 artifact(不做绝对门禁)

> 文档性质:可分发给次级模型(Sonnet 4.6)执行的任务计划(execution spec)。
> 创建日期:2026-06-12
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 A3)。
> 宏观依据:`core-foundation-and-benchmark-macro-plan.md` 主线 A-Phase 3。
> **前置条件:Batch A0 + A1 + A2 已验收通过。** A3 在 CI 调 A1 的聚合器 + A2 的 `compare_results.py
> --trend-only`,并依赖 A2 的退出码契约(A2 §5.2)。**硬依赖。**
> 本批次目标:在 `ci.yml` 加一个 **Linux benchmark 健康检查 job**:(a) benchmark 能编能跑通(防腐烂);
> (b) 跑聚合器产 `benchmark-results.json` 上传 artifact 供看趋势;(c) `compare_results.py --trend-only`
> 运行(Linux key 无匹配 baseline → 标 skipped,不红灯)。**绝对性能数字绝不卡 CI。**
>
> **本批次不做绝对门禁**(被否决,见 macro plan §0:ubuntu 共享 runner 抖动大、与本地基准机环境不同)。
> **不碰 sanitizer job**(benchmark 不进 ASan/UBSan/TSan)。**不碰 C++ / baseline 数据。**

---

## 0. 范围

### 0.1 范围内

- `.github/workflows/ci.yml`:新增一个独立 job(暂名 `benchmark-health`)。
  - runs-on `ubuntu-latest`(与现有 Linux job 一致)。
  - 用 **Release 或 RelWithDebInfo** 预设构建 6 个 benchmark target(防腐烂的目的是验证 benchmark 能编能跑,
    不是测真实性能)。
  - 跑 `ctest -L benchmark`(benchmark-only)确保能跑通。
  - 跑 A1 聚合器产出 `benchmark-results.json`。
  - 跑 A2 `compare_results.py --trend-only` —— Linux compatibilityKey 无匹配 baseline → skipped,**退 0**。
  - 用 `actions/upload-artifact` 上传 `benchmark-results.json` + compare 报告供看趋势。
- **可能需要新增一个 Linux Release+vcpkg configure/build/test preset 三件套**(见 §3 实测缺口 —— 现有 `release` preset
  裸奔无 vcpkg 工具链,Linux 上配不起 benchmark 依赖)。这是本 batch 唯一可能碰 `CMakePresets.json` 的点,
  必须按 §3 处理,不许硬套不存在的 preset 组合。

### 0.2 范围外

- ❌ **不做绝对数字门禁。** benchmark 编译失败/崩溃 → 红灯;性能数字慢 → **不红灯**。
- ❌ **不碰 sanitizer/TSan job。** benchmark 不进 ASan/UBSan/TSan(`testing-gates.md:37-38` required gate
   只跑 unit + non-GPU integration;sanitizer 下性能数字无意义且极慢,macro plan A-P3)。
- ❌ 不碰现有 `build` / `asan-ubsan` / `tsan` / `archmap` job(不改它们的 step、label、preset)。
- ❌ 不碰 C++ / bench_*.cpp / bench_utils.h(A1)。
- ❌ 不碰 baseline 数据文件 / compare_results.py 逻辑(A2;A3 只调用它)。
- ❌ 不在 Windows runner 跑(无本地基准机,GitHub Windows runner 同样抖动;Linux 健康检查足够防腐烂)。
- ❌ 不引入新 GitHub Action 第三方依赖(只用官方 `actions/checkout`、`actions/setup-python`、
   `actions/upload-artifact`)。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— "Non-Negotiable Rules" 第 3 条(无静默 fallback)、"Architecture Doc Changes"(若动 preset 不涉 archmap,但若动架构 doc 才涉)。
2. `core-foundation-and-benchmark-macro-plan.md` A-Phase 3 + §0(为何 CI 不做绝对门禁、为何隔离 sanitizer)。
3. **A1 spec** §5(`collect_results.py` CLI、输入输出路径)。
4. **A2 spec** §5.1(`compare_results.py --trend-only` CLI)+ §5.2(退出码契约,A3 依赖它判 job 成败)。
5. 现有 `.github/workflows/ci.yml` 全文(尤其 `build` job 的 Linux 依赖安装 step `:59-67`、VCPKG_ROOT
   设置 `:69-72`、ctest label 用法 `:84,87`;`asan-ubsan`/`tsan` job 作为"不要动"的参照)。
6. `docs/architecture/05-infrastructure/testing-gates.md`(A0 已更新的 gate 契约;A3 不改它,但 CI 行为要与之一致)。
7. 本文档。

### 1.2 完成后报告

- 新 job 的完整 YAML(贴)。
- 实测:本地或 CI 上跑通 benchmark 在 Release/RelWithDebInfo 预设下的构建 + `ctest -L benchmark` 输出。
- `compare_results.py --trend-only` 在 Linux(无匹配 baseline)下退 0 + 报告标 `skipped_no_matching_baseline`
  的证明(贴)。
- artifact 上传 step 配置。
- §3 preset 缺口的处理结论(新增了哪个 preset / 或为何复用现有)。
- 被改文件清单。声明:未碰 sanitizer job、未做绝对门禁、未碰 C++ / baseline 逻辑。

---

## 2. 反捷径护栏(本批次专属)

1. **绝对数字绝不卡 CI。** job 的红/绿只取决于:benchmark 能否编译、能否跑通(`ctest -L benchmark` 退出码)、
   聚合器能否产出合法 JSON。性能慢**不让 job 红**。任何"在 CI 比对绝对 ns 并 fail"的逻辑都违反 macro
   plan §0 的拍板(ubuntu runner 抖动不可靠),严禁。
2. **`--trend-only`,不是 `--gate`。** A3 在 CI 必须用 `--trend-only`(A2 §5.1)。用 `--gate` 会因 Linux
   无匹配 baseline 而红灯,把"趋势记录"误变成"门禁",违反本 batch 目的。
3. **benchmark 不进 sanitizer。** 不许往 `asan-ubsan`/`tsan` job 加 benchmark step、不许给 benchmark job
   开 sanitizer flag。它们是正交的(护栏来源:macro plan A-P3、`testing-gates.md:37-38`)。
4. **不改现有 job。** 最小改动(AGENTS 规则 1):只**新增**一个 job,不动 `build`/`asan-ubsan`/`tsan`/
   `archmap` 的任何 step。benchmark 健康检查是独立 job,不塞进 `build` matrix。
5. **preset 缺口要正面补,不许硬套。** 若 §3 证实 Linux 无可用 Release+vcpkg benchmark preset,**必须**
   按 §3 补一个正规 preset(带 vcpkg 工具链 + Linux condition),不许:在 ci.yml 里手写裸 cmake 命令绕过
   preset 体系、或硬引一个配不起依赖的 `release` preset 然后让 job 神秘失败。这正是 OVR-000 反捷径要防的
   "缺前置就凑合"。
6. **artifact 上传失败处理要显式。** 若没有结果文件,upload step 不应静默成功;用 `if-no-files-found: error`
   (upload-artifact v4 支持)让缺产物变红灯,不 silent。
7. **不 silent fallback 在 compare 调用上。** `--trend-only` 退 0 是预期(skipped),但若 results 文件
   损坏/缺失导致 compare 报错(A2 §5.2 非零),job 应红 —— 那是真问题,不能 `|| true` 吞掉。

---

## 3. 实测缺口:Linux 无 Release+vcpkg benchmark preset(必须先决策)

**2026-06-12 实测(CMakePresets.json):**

- 所有 Linux configure preset(`linux-gcc-vcpkg-env` / `linux-clang-vcpkg-env` / `linux-clang-asan-ubsan` /
  `linux-clang-tsan`)都是 **Debug**(继承 `debug-vcpkg-env`,带 vcpkg 工具链 + Linux condition)。
- `release` configure preset(`CMakePresets.json:25-33`)是**裸的**:`CMAKE_BUILD_TYPE: Release`,**无
  `CMAKE_TOOLCHAIN_FILE`、无 VCPKG_INSTALLED_DIR、无 Linux condition**。
- benchmark target link `duct_core` + `duct_test_shared` + `GTest::gtest_main`(`DuctTests.cmake:23-27`;
  `tests/benchmark/math/CMakeLists.txt`)→ **需要 vcpkg 提供 GTest**。
- 结论:A0 新建的 `release-benchmark` test preset 指向 **Windows 专用**的 `release-vcpkg-nmake`(NMake +
  本地 vcpkg + `CMAKE_CXX_COMPILER: cl`)。它**Windows-only 靠 generator(NMake)+ compiler(cl)+ triplet
  (x64-windows)而非 `condition` 字段**(与现有 `debug-vcpkg-nmake` 一致,后者也无 condition)—— 在 Linux CI
  上 `cl` 不存在、NMake 不可用,跑不了。Linux CI 需要自己的 Release+vcpkg preset(见决策 A)。**不要在 Linux CI 复用
  `release-vcpkg-nmake`(它是 Windows/cl 专用),也不要指向裸 `release`(无 vcpkg)。**

**决策(spec 要求执行者据此处理,二选一,优先 A):**

- **方案 A(推荐):新增 Linux Release+vcpkg configure/build/test preset(三件套,缺 buildPreset 会 unknown)。**
  - 新增 **configurePreset**(暂名 `linux-clang-release-vcpkg-env`):`inherits: linux-clang-vcpkg-env`
    (拿到 vcpkg 工具链 + Linux condition),但覆盖 `CMAKE_BUILD_TYPE: RelWithDebInfo`(或 Release)、
    独立 `binaryDir`(如 `build/linux-clang-release`)。
  - 新增 **buildPreset**(同名 `linux-clang-release-vcpkg-env`,`configurePreset` 指向上面,
    `configuration: RelWithDebInfo`)。**实测:`buildPresets` 是独立数组(`CMakePresets.json:181`),
    不随 configurePreset 自动生成;§4 YAML 跑 `cmake --build --preset linux-clang-release-vcpkg-env`,
    缺 buildPreset 会报 unknown preset。** 与 A0 给 `release-vcpkg-nmake` 补 buildPreset 同理。
  - 新增 **test preset**(暂名 `linux-clang-release-benchmark`):`configurePreset` 指向 configure preset,
    `filter.include.label: benchmark`(复用 A0 的 benchmark-only 范式)。
    注意带 Linux condition(照 `linux-clang` test preset 范式 `CMakePresets.json:318-330`)。
  - 这是正规补法:CI benchmark job 用这套 preset。**configure / build / test 三个都要建,缺一不可。**
  - **注意 RelWithDebInfo vs Release**:macro plan A-P3 说 "RelWithDebInfo/Release 预设"皆可。RelWithDebInfo
    保留符号便于 CI 上崩溃定位,且更接近本地 development 语义。**优先 RelWithDebInfo**;configure/build/test
    三处 `configuration` 要一致;在报告说明选择。
- **方案 B(仅当 A 受阻):复用现有 Linux Debug preset 跑 benchmark 健康检查。**
  - 即用 `linux-clang-vcpkg-env` + `linux-clang` test preset + `-L benchmark`。
  - 代价:Debug 下 benchmark 慢得多(CI 时间),且与 macro plan "CI 用 Release/RelWithDebInfo" 不符。
  - 仅作为 A 因 vcpkg/CI 限制无法落地时的退路,**且必须在报告说明为何 A 不行**。不要默认走 B 图省事。

> 无论 A/B,**都不许**在 ci.yml 里写裸 `cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=...`
> 绕过 preset 体系(护栏 5)。preset 是本仓库的统一入口。

---

## 4. ci.yml 新 job(基于现有 build job 的 Linux 套路)

> 复用现有 `build` job 的 Linux 依赖安装(`:59-67`)与 VCPKG_ROOT 设置(`:69-72`)套路。Python 用
> `actions/setup-python`(archmap job `:16-18` 已有范式)。

骨架(执行者按 §3 决策填 preset 名;以下用方案 A 的暂名):

```yaml
  benchmark-health:
    name: Benchmark health (Linux, RelWithDebInfo)
    runs-on: ubuntu-latest

    steps:
      - uses: actions/checkout@v4

      - uses: actions/setup-python@v5
        with:
          python-version: "3.11"

      - name: Install dependencies (Linux)
        run: |
          sudo apt-get update
          sudo apt-get install -y \
            ninja-build gcc g++ clang glslang-tools spirv-tools \
            libvulkan-dev \
            libx11-dev libxrandr-dev libwayland-dev libxkbcommon-dev \
            libxcursor-dev libxft-dev libxfixes-dev libxi-dev libxinerama-dev \
            libxss-dev libxtst-dev libegl1-mesa-dev libgl-dev

      - name: Set VCPKG_ROOT
        shell: bash
        run: echo "VCPKG_ROOT=/usr/local/share/vcpkg" >> "$GITHUB_ENV"

      - name: Configure (Release + vcpkg)
        run: cmake --preset linux-clang-release-vcpkg-env -DDUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON

      - name: Build benchmark targets
        run: cmake --build --preset linux-clang-release-vcpkg-env
        # 若只想构建 benchmark target,可逐个 --target duct_bench_*;但全量 build 也可,benchmark 是其中一部分

      - name: Run benchmarks (health check, label-filtered)
        run: ctest --preset linux-clang-release-benchmark --output-on-failure

      - name: Aggregate benchmark results
        run: |
          python tools/benchmark/collect_results.py \
            --input-dir build/linux-clang-release/benchmark-results \
            --output    build/linux-clang-release/benchmark-results.json

      - name: Compare (trend-only, never gates CI)
        run: |
          python tools/benchmark/compare_results.py --trend-only \
            --results      build/linux-clang-release/benchmark-results.json \
            --baseline-dir docs/reference/benchmark/baselines \
            --output       build/linux-clang-release/compare-report.json

      - name: Upload benchmark trend artifact
        uses: actions/upload-artifact@v4
        with:
          name: benchmark-results-linux
          path: |
            build/linux-clang-release/benchmark-results.json
            build/linux-clang-release/compare-report.json
          if-no-files-found: error
```

> 路径 `build/linux-clang-release/...` 必须与 §3 新 configure preset 的 `binaryDir` 一致 —— 执行者要
> 保证 preset 的 binaryDir、A1 benchmark 进程写 JSON 的落点(A1 §4.2 输出目录决策)、聚合器 `--input-dir`
> 三者对齐。**这是最容易出错的点**:A1 的 benchmark 进程靠 `DUCT_BENCH_OUTPUT_DIR` 或 CWD 决定落点;CI 上
> ctest 的工作目录是构建树,需确认 JSON 真落到 `--input-dir` 指的地方。在报告里贴出 `ls build/.../benchmark-results/`
> 证明。

---

## 5. 验收清单

- [ ] §3 preset 缺口已正面处理(新增 Linux Release+vcpkg configure+build+test **三件套**,或说明为何复用 Debug);
      `cmake --list-presets build` 含新 buildPreset;未在 ci.yml 裸 cmake 绕过 preset。
- [ ] 新 `benchmark-health` job 独立存在;`build`/`asan-ubsan`/`tsan`/`archmap` 四个现有 job **逐字未改**。
- [ ] benchmark 在 Release/RelWithDebInfo 下能编能跑;`ctest -L benchmark` 跑通 6 个 target。
- [ ] benchmark **不在** sanitizer/TSan job 里(grep 确认 asan-ubsan/tsan job 无 benchmark step)。
- [ ] CI 用 `--trend-only`(非 `--gate`);Linux 无匹配 baseline → 报告 `skipped_no_matching_baseline` + job 退 0(绿)。
- [ ] benchmark 性能慢**不让 job 红**;只有编译失败/崩溃/聚合器报错才红(贴一次正常绿 + 解释红的触发条件)。
- [ ] artifact 上传 `benchmark-results.json` + compare 报告;`if-no-files-found: error` 防 silent。
- [ ] JSON 落点 = 聚合器 `--input-dir`(贴 `ls` 证明三处路径对齐)。
- [ ] 只用官方 actions,无第三方 Action。
- [ ] `git diff`:只动 `ci.yml`(+ 可能 `CMakePresets.json` 新增 preset);未碰 C++ / baseline / compare 逻辑 / sanitizer job。

## 6. 完成定义(DoD)

1. CI benchmark 健康检查 job 跑通:能编、能跑、产 artifact;绝对数字不卡 CI。
2. 与 sanitizer 隔离;与现有 job 隔离(只新增不改旧)。
3. preset 缺口正规补齐(无裸 cmake 绕过)。
4. trend-only + 显式 skipped,无 silent fallback,无 `|| true` 吞错。
5. 三处路径(binaryDir / JSON 落点 / 聚合 input-dir)对齐并有证明。
6. 报告含 §1.2 全部产出 + §5 清单。
7. 收尾:A 主线(A0–A3)全部落地 → benchmark 体系就绪。B 主线每个 batch 落地即可在本地基准机用
   `--gate` + `release-benchmark` 防回归(batch-breakdown DoD 第 4 条)。此时可开始展开 B1+(B0 契约已就绪)。
