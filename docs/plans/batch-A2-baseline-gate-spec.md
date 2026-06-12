<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch A2 — Baseline 快照管理 + 本机相对回归门禁(双模式,显式 mismatch)

> 文档性质:可分发给次级模型(Sonnet 4.6)执行的任务计划(execution spec)。
> 创建日期:2026-06-12
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 A2)。
> 宏观依据:`core-foundation-and-benchmark-macro-plan.md` 主线 A-Phase 2。
> **前置条件:Batch A0 + A1 已验收通过。** A2 消费 A1 产出的 `benchmark-results.json`(聚合格式)与
> per-target JSON 里的 `environment` 块。**这是硬依赖** —— A2 的 compatibilityKey 直接从 A1 的
> `environment` 字段派生,baseline 比对的输入就是 A1 的聚合输出。
> 本批次目标:建立 baseline 快照管理 + **本机相对回归门禁**,双模式杜绝 silent fallback:
> `--gate`(找不到兼容 baseline 红灯)/ `--trend-only`(显式标 skipped)。门禁比的是**相对回归比例**,
> 不是绝对 ns。
>
> **本批次不碰 CI**(A3)、**不碰 C++**(A1 已产出 JSON;A2 纯 Python + baseline 数据文件)。

---

## 0. 范围

### 0.1 范围内

- 定义 **baseline JSON 格式**,按 `compatibilityKey` 分文件:`docs/reference/benchmark/baselines/<compatibilityKey>.json`。
- 把现有 `docs/reference/benchmark/math-baseline.md` 的数值**迁成结构化 baseline**(至少有明确数字的项;`TBD` 项不迁)。
- 新增 `tools/benchmark/compare_results.py`:
  - `--gate` 模式:找不到兼容 baseline → **非零退出 + 红灯**,提示需创建/刷新 baseline。
  - `--trend-only` 模式:无匹配 baseline → 退出 0,但在输出 JSON 里显式写
    `comparisonStatus: "skipped_no_matching_baseline"`。
  - 比对**相对回归比例**(`(measured - baseline) / baseline`),阈值可配置、可按 case 覆盖。
- 新增 `tools/benchmark/refresh_baseline.py`(或 `compare_results.py --refresh` 子命令):显式人工刷新,
  带 compatibilityKey 校验,防错机误刷。
- compatibilityKey / metadata **两层指纹**的定义与提取(见 §3)。
- Python 测试覆盖:gate 红灯、trend-only skipped、阈值 per-case 覆盖、refresh 校验。

### 0.2 范围外

- ❌ **不碰 CI**(`ci.yml` 是 A3)。
- ❌ **不碰任何 C++ / bench_*.cpp / bench_utils.h**(A1 已产出 JSON;A2 只读它)。
- ❌ 不改 A1 的 JSON schema。A1 schema v1(A1 §4.3)**已是 A2 的完整硬输入合同**:`environment` 含
      os/arch/compiler/buildConfig/simd/cpuFamily/cpuBrand 全部维度,A2 派生 compatibilityKey 所需字段一个不缺。
      A2 直接消费,**正常路径下无需回 A1**。仅当 A1 实际产出与其 §4.3 合同不符(即 A1 自身 bug)才回退 A1 修,
      **不在 A2 写"字段缺失就猜值"的兼容层**(那是 silent fallback 变种)。
- ❌ 不引第三方库(标准库 `json`/`pathlib`/`argparse` 足够;若需 schema 校验也用手写,不引 jsonschema)。
- ❌ 不在 CI 上做绝对数字门禁(那是被否决的方案,见 macro plan §0 环境错配)。
- ❌ 不自动刷新 baseline(刷新必须显式人工 + 校验,反 silent)。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— "Non-Negotiable Rules" 第 3 条(**无静默 fallback** —— 这是 A2 的灵魂)、第 4 条(无捷径)。
2. `docs/engineering/agent-coding-guidelines.md` §6(错误处理:禁 silent fallback、禁兜底)。
3. `core-foundation-and-benchmark-macro-plan.md` A-Phase 2 + §0(环境错配实测、`--gate` 背书来源
   `testing-gates.md:138` Anti-Shortcut)。
4. **A1 产出物**:`batch-A1-benchmark-json-aggregator-spec.md` §4.3(per-target JSON schema)+ §5.1
   (聚合 `benchmark-results.json` 格式)。A2 的输入契约就是这两个。
5. `docs/reference/benchmark/math-baseline.md`(全文,迁移源)。
6. `tools/archmap/`(Python 风格样板:`from __future__ import annotations`、type hints、`argparse` CLI、
   `pyproject.toml` 打包、`tests/` 用 pytest)。
7. 现有 SIMD 检测:`engine/core/math/simd.h:98` `DetectBackend()` + `:18` `BackendName()`(A1 已用它**强制
   填** `environment.simd` 真值,A2 **直接读,不补采**;见 §3.3)。
8. 本文档。

### 1.2 完成后报告

- **故意回归演示**:手改一个 case 的 measured 值变慢超阈 → `--gate` 红灯输出(贴)。
- **mismatch 演示**:用一个不存在的 compatibilityKey 跑 `--gate` → 红灯提示"需创建/刷新 baseline"(贴);
  同输入跑 `--trend-only` → 退 0 + JSON 标 `skipped_no_matching_baseline`(贴)。
- **per-case 阈值覆盖**演示:某 case 设宽阈值、全局严阈值,验证 case 覆盖生效。
- refresh 演示:`refresh` 在 compatibilityKey 不匹配当前机器时拒绝(贴拒绝信息)。
- 迁移后的 baseline 文件路径 + 内容片段。
- Python 测试通过输出。
- 被改/新增文件清单。声明:未碰 C++ / CI / A1 schema。

---

## 2. 反捷径护栏(本批次专属,违反即判失败)

1. **silent fallback = 直接失败。** 这是 A2 存在的全部理由(macro plan A-P2、AGENTS 第 3 条)。
   - `--gate` 找不到兼容 baseline:**绝不**"那就跳过比对当通过"。必须红灯。
   - **绝不**"找不到精确匹配就用最接近的 baseline 凑合"。compatibilityKey 不匹配 = 不可比 = 显式处理。
   - `--trend-only` 跳过时,**必须**在输出写 `comparisonStatus: "skipped_no_matching_baseline"`,不能
     悄悄退 0 不留痕迹。
2. **比相对比例,不比绝对 ns。** baseline 的绝对数字只在同 compatibilityKey 下有意义。门禁判定
   `(measured - baseline)/baseline > threshold`。**禁止**把绝对 ns 阈值硬编码进比对逻辑。
3. **compatibilityKey 决定可比性,metadata 不参与匹配。** 两层必须分清(§3)。把 commit/cpu-brand 这种
   metadata 混进 compatibilityKey 会导致每次提交都 mismatch → baseline 形同虚设。
4. **refresh 必须显式 + 校验,绝不自动。** 任何"gate 失败了就自动更新 baseline 让它过"的逻辑都是把
   门禁阉割成橡皮图章,严禁。refresh 是独立人工命令,且要校验"当前机器的 compatibilityKey == 要刷新的
   baseline 的 key",防在错机器上刷脏。
5. **不私自兼容 A1 schema 缺陷。** 若 A1 的 JSON 少了 A2 需要的字段(如 environment 不全),**停下回 A1 补**,
   不在 A2 写"字段不存在就猜一个"的兼容层 —— 那是 silent fallback 的变种。
6. **阈值默认值要有依据,不拍脑袋。** Debug 宽、Release 严(macro plan A-P2:baseline 文档已注明"Debug
   只用于回归追踪")。默认阈值在 spec 评审时定(建议 Debug 25%、Release 10% 作起点),写进配置且可 per-case
   覆盖,但**不许**为了让现有噪声数据过关而把阈值设到形同虚设(如 500%)。
7. **TBD 项不迁、不造数。** `math-baseline.md` 里标 `TBD` 的项(如 `Length(float3)`、`Decompose`)**不要**
   迁进 baseline JSON,更不能填一个编造的数字。只迁有真实测量值的项。

---

## 3. 两层指纹(核心设计)

### 3.1 compatibilityKey(决定能否比对)

由以下维度组成,**只含影响绝对性能可比性的因子**:

- `os`:windows / linux
- `compiler`:msvc / clang / gcc
- `buildConfig`:Debug / RelWithDebInfo / Release
- `cpuFamily`:粗粒度(如 `amd-zen4` / `x86-64-generic`)—— 见 §3.3 来源
- `arch`:x64 / arm64
- `simd`:`DetectBackend()` 的结果(Scalar / SSE4_1 / AVX2 / NEON)

**compatibilityKey 的字符串形式**:把上述按固定顺序拼成稳定字符串,如
`windows-msvc-Debug-amd-zen4-x64-SSE4_1`。这个字符串就是 baseline 文件名:
`docs/reference/benchmark/baselines/windows-msvc-Debug-amd-zen4-x64-SSE4_1.json`。

> 顺序与分隔符固定,不能依赖 dict 遍历顺序(Python dict 有序但要显式按固定 key 列表拼,防将来字段增减乱序)。

### 3.2 metadata(只记录,不参与匹配)

- `commit`(git HEAD)、`dirty`(working tree 是否干净)
- `compilerFullVersion`(如 MSVC 19.43.34808)
- `cpuBrandString`(如 "AMD Ryzen 7 7700 8-Core Processor")
- `powerProfile`(可选,拿不到则省)
- `sampleCount` / `warmupCount`:**按 case 读 A1 的 `case.batchCount` / `case.warmupIterations`**(A1 §4.1
  实测:各 case 的 batchCount/iterations 不统一,故是 **per-case 字段,无顶层 `run` 块**)。baseline 的每个
  case 记自己的 sampleCount/warmupCount(或在 metadata 汇总为"各 case 值"备查)。A2 **不自己推算** —— 这些值
  由 benchmark 框架产生。**A1 的 case 缺这两个字段 = A1 违反合同,回退 A1,不在 A2 编造默认值。**
- `generatedAtUtc`

> metadata 进 baseline 文件和结果文件,供人审计"这组数字什么时候、什么机器、什么 commit 产生的",但
> **绝不参与 compatibilityKey 匹配** —— 否则换 commit 就 mismatch。

### 3.3 维度来源(全部来自 A1 environment,A2 不补采)

A1 schema v1(§4.3)已把 compatibilityKey 所需维度全部产出,A2 **只读不采**(A2 是 Python,不跑 C++,
也不该跑):

- `simd`:直接读 A1 `environment.simd`(A1 已强制用运行时 `DetectBackend()` 填真值,非 "unknown")。
- `cpuFamily`:直接读 A1 `environment.cpuFamily`(A1 已用 cpuid 推导粗粒度稳定标识;无法精确识别时 A1 已
  降级为 `<arch>-generic`,仍稳定可比 —— A1 §4.3.1)。
- `os` / `arch` / `compiler` / `buildConfig`:直接读 A1 environment。
- **A2 不在 Python 侧用 `platform.processor()` / `/proc/cpuinfo` 补采** —— 那可能与 benchmark 进程不同机,
  且 A1 已在数据产生处采好,最可信。若 A1 某字段确实缺失(A1 自身违反 §4.3),那是 A1 的 bug,回退 A1 修,
  A2 不写补采兼容层(护栏 5)。

> 与初版的差异:初版让 A2 "simd 是 unknown 就回 A1"、"cpuFamily 可能 A2 自己采" —— 这把 A1 schema 变成
> 软合同,违反"A1 是 A2 硬输入"。现已在 A1 §4.3 把这些维度定为必填合同,A2 这里纯消费。

---

## 4. baseline JSON 格式

```json
{
  "schemaVersion": 1,
  "compatibilityKey": "windows-msvc-Debug-amd-zen4-x64-SSE4_1",
  "metadata": {
    "commit": "a534da8",
    "dirty": false,
    "compilerFullVersion": "MSVC 19.43.34808",
    "cpuBrandString": "AMD Ryzen 7 7700 8-Core Processor",
    "generatedAtUtc": "2026-06-12T10:30:00Z"
  },
  "cases": {
    "vec3/float3 dot":   { "medianNsPerOp": 45.03, "sampleCount": 7, "warmupCount": 100000 },
    "vec3/float3 cross": { "medianNsPerOp": 51.47, "sampleCount": 7, "warmupCount": 100000 },
    "mat4/mat4*mat4":    { "medianNsPerOp": 62.64, "sampleCount": 7, "warmupCount": 25000 }
  },
  "thresholds": {
    "default": 0.25,
    "perCase": {
      "mat4/mat4 inv": 0.40
    }
  }
}
```

> case key 用 **canonical name(代码 `PrintResult` 原文,见 §4.1 表)**:是 `mat4/mat4*mat4`、`mat4/mat4 inv`,
> **不是** `mat4/mat4 * mat4`、`mat4/mat4 Inverse`(那是 md 人读行名,会 join 不上)。`sampleCount`/`warmupCount`
> per-case(§3.2),不同 case 可不同 —— 故不放进顶层 metadata。

- case key = `"<group>/<name>"`(与 A1 JSON 的 group+name 对齐;A2 比对时按此 key join)。
- `thresholds.default` = 相对回归阈值(0.25 = 允许慢 25%);`perCase` 覆盖个别噪声大的项。
- baseline 只存 `medianNsPerOp`(门禁基准量;best/worst 仅趋势参考,不进门禁判定 —— median 最稳)。

### 4.1 迁移 math-baseline.md → baseline JSON(**canonical mapping 钉死,禁止猜**)

**实测问题(2026-06-12)**:`math-baseline.md` 的行名是**人读描述**,与代码 `PrintResult(...)` 的真实 label
**不一致**。若执行者按 md 行名直接造 case key,会与 A1 实际产出的 `<group>/<name>` 对不上 → join 失败 →
"测了但没比"(silent regression escape)。必须按下表钉死映射(case key = `<group>/<name>`,name = 代码里
`PrintResult` 第一参数原文,group = target 去掉 `duct_bench_` 前缀)。

**A1 实际产出的真实 case name(2026-06-12 实测各 `bench_*.cpp` 的 `PrintResult` 字符串)→ baseline 迁移源:**

| target → group | 代码真实 name(A1 输出) | math-baseline.md 对应行 | 迁移数字(ns) |
|---|---|---|---|
| vec3 | `float3 dot` | `Dot(float3, float3)` | 45.03 |
| vec3 | `float3 cross` | `Cross(float3, float3)` | 51.47 |
| vec3 | `float3 norm` | `Normalize(float3)` | 51.75 |
| vec3 | `float3 lerp` | `Lerp(float3, float3, t)` | 45.72 |
| mat4 | `mat4*mat4` | `mat4 * mat4` | 62.64 |
| mat4 | `mat4*vec4` | `mat4 * vec4` | 19.28 |
| mat4 | `mat4 det` | `mat4 Determinant` | 131.08 |
| mat4 | `mat4 inv` | `mat4 Inverse` | 467.00 |
| simd | `simd m4*m4` | `simd::Multiply(mat4, mat4)` SSE4.1 列 | 78.32 |
| simd | `scalar m4*m4` | `simd::Multiply(mat4, mat4)` Scalar 列 | 62.68 |
| simd | `simd m4*v4` | `simd::Multiply(mat4, vec4)` SSE4.1 列 | 43.68 |
| simd | `scalar m4*v4` | `simd::Multiply(mat4, vec4)` Scalar 列 | 19.20 |
| simd | `simd points` | `simd::TransformPoints` SSE4.1 列 | 154107.00 |
| simd | `scalar points` | `simd::TransformPoints` Scalar 列 | 145387.70 |
| culling | `CullAABBs 10K` | `CullAABBs` | 525773.00 |
| culling | `CullSpheres 10K` | `CullSpheres` | 418201.00 |
| bvh | `BVH Build 1K` | `BVH Build` | 2313315.00 |
| bvh | `BVH RayQuery` | `BVH Ray Query` | 1864.00 |
| bvh | `BVH FrustumQuery` | `BVH Frustum Query` | 265607.20 |
| noise | `PerlinNoise2D` | `PerlinNoise2D` | 41.32 |
| noise | `SimplexNoise2D` | `SimplexNoise2D` | 70.22 |
| noise | `WorleyNoise2D` | `WorleyNoise2D` | 512.54 |
| noise | `FBM2D (6oct)` | `FBM2D (6 octaves)`(**name 不同名,以代码原文为准**) | 572.40 |
| noise | `RidgedNoise2D` | `RidgedNoise2D (6 octaves)` | 583.20 |
| noise | `RidgedNoise3D` | `RidgedNoise3D (6 octaves)` | 886.70 |
| noise | `DomainWarp2D` | `DomainWarp2D` | 373.90 |
| noise | `DomainWarp3D` | `DomainWarp3D` | 621.20 |
| simd | `fast sin` | `FastSin`(Fast 列) | 44.50 |
| simd | `std sin` | `Sin`(Precise 列) | 17.22 |
| simd | `fast cos` | `FastCos` | 39.48 |
| simd | `std cos` | `Cos` | 17.20 |
| simd | `fast tan` | `FastTan` | 59.32 |
| simd | `std tan` | `Tan` | 14.56 |
| simd | `fast atan` | `FastAtan` | 20.10 |
| simd | `std atan` | `Atan` | 35.44 |
| simd | `fast atan2` | `FastAtan2` | 21.54 |
| simd | `std atan2` | `Atan2` | 39.37 |
| simd | `fast asin` | `FastAsin` | 39.21 |
| simd | `std asin` | `Asin` | 37.22 |
| simd | `fast acos` | `FastAcos` | 40.38 |
| simd | `std acos` | `Acos` | 32.51 |
| simd | `fast invsqrt` | `FastInvSqrt` | 19.10 |
| simd | `std invsqrt` | `InvSqrt` | 19.92 |
| simd | `fast sqrt` | `FastSqrt` | 21.52 |
| simd | `std sqrt` | `Sqrt` | 16.14 |
| simd | `fast normalize` | `FastNormalize(float3)` | 41.91 |
| simd | `std normalize` | `Normalize(float3)`(Precise 列;注意与 vec3 group 的 `float3 norm` 是不同 case) | 38.22 |

> **关键:case key = `<group>/<代码 name 原文>`**,即 `noise/FBM2D (6oct)`,**不是** `noise/FBM2D (6 octaves)`。
> md 的 `(6 octaves)` 只是人读注解,代码 `PrintResult` 只写了 `FBM2D (6oct)`。同理 `RidgedNoise2D` 代码无
> `(6 octaves)` 后缀。**迁移脚本必须用代码原文 name 当 key,md 行只用来取数字。**

> **fast/std 标量近似路径已逐条列入上表(20 项,均 group=`simd`,来自 `bench_simd.cpp`)。** name 用代码原文
> (`fast sin` 不是 `FastSin`);数字取 md "Fast Math 近似路径"表的 Fast 列(fast*)与 Precise 列(std*)。
> **注意**:`simd/std normalize`(38.22,Precise 列)与 `vec3/float3 norm`(51.75,vec3 表)是**两个不同 case**
> (不同 group、不同测量上下文),不要合并。
> **校验方法(必做)**:迁移后,先跑一次 `debug-benchmark` 产出 A1 JSON,用脚本列出 measured case key 全集,
> 与 baseline case key 全集做**集合 diff**;**任何一边有、另一边没有的 key 都要在报告列出并解释**
> (要么补迁、要么确认该 case 无 baseline)。不允许"差几个就差几个"。

- compatibilityKey 用 baseline 文档记录的环境:`windows-msvc-Debug-amd-zen4-x64-<simd>`。
  - **注意**:math-baseline 的数字是 Debug/NMake(`debug-vcpkg-nmake`),buildConfig=Debug。但 A2 门禁优先
    Release(A0 `release-benchmark`)→ **Release 跑出的 measured 用 Debug baseline 比会全面 mismatch**。
    **迁移的 Debug baseline 的 compatibilityKey buildConfig=Debug,只能被 Debug 运行匹配**;Release 门禁需要
    **在本地基准机首次跑 Release benchmark 后用 `refresh_baseline.py` 生成 Release baseline**(§6)。
    迁移的 Debug baseline 用于 `debug-benchmark` 的趋势/回归追踪。**这点写进报告,别让人拿 Debug baseline 当
    Release 门禁源。**
  - simd 维度:scalar path 的数字归 SSE4_1 机器的 Scalar-path case(同机不同 path,simd 维度记机器能力
    `SSE4_1`,case 名区分 path)。compatibilityKey 描述机器能力,不是单个 case 走没走 SIMD。
- `math-baseline.md` **保留**(人读历史 + 更新记录);baseline JSON 是机读门禁源。两者并存,不删 md。

### 4.2 unmatched case 策略(`--gate` 下红灯,反"测了没比")

- `--gate` 模式下,measured 与 baseline 做 case key join 后:
  - **measured 有、baseline 无**:该 case 无回归基准 = 未受保护。`--gate` **红灯**(列出 "no baseline for
    case X"),提示需 refresh 或确认排除。**不许静默放行**(否则新 case 永远不进门禁 = 测了没比)。
  - **baseline 有、measured 无**:baseline 引用了一个没跑的 case = baseline 过期或 case 被删。`--gate`
    **红灯**(列出 "baseline case X not measured")。
  - 允许 baseline 用显式 `"optional": true` 标注某 case 可缺(如平台特有),但**默认不可缺**。
- `--trend-only` 下 unmatched 不红灯,但在报告 `unmatchedCases` 数组列出(可见,不静默)。

---

## 5. compare_results.py 行为

### 5.1 CLI

```bash
# 门禁(本地基准机) —— 路径 = release-vcpkg-nmake 的 binaryDir build/release-nmake(见 A0 §0.1 映射表)
python tools/benchmark/compare_results.py --gate \
    --results  build/release-nmake/benchmark-results.json \
    --baseline-dir docs/reference/benchmark/baselines \
    [--output compare-report.json]

# 趋势(CI / 非基准机)
python tools/benchmark/compare_results.py --trend-only \
    --results  build/.../benchmark-results.json \
    --baseline-dir docs/reference/benchmark/baselines \
    --output compare-report.json
```

- 从 `--results`(A1 聚合输出)读 cases + environment。
- 由 environment 派生 compatibilityKey(§3.1)。
- 在 `--baseline-dir` 找 `<compatibilityKey>.json`。
  - **命中**:逐 case 比 `(measured.median - baseline.median)/baseline.median` 与阈值(per-case 优先,
    否则 default)。任一 case 超阈:`--gate` 模式非零退出 + 列出超阈 case;`--trend-only` 仍退 0 但报告标注。
  - **未命中**:`--gate` 非零退出 + "no compatible baseline for key <key>; create/refresh required";
    `--trend-only` 退 0 + 报告 `comparisonStatus: "skipped_no_matching_baseline"`。
- **必须恰好二选一**:`--gate` XOR `--trend-only`,两者都没给 → 参数错误退出(不默认 trend-only,避免误以为门禁开着其实没开)。

### 5.2 退出码契约(供 A3 CI 用)

- 0:比对通过(gate)或趋势记录完成(trend-only,含 skipped)。
- 非 0:gate 模式下超阈 / 无匹配 baseline / results 文件损坏 / 参数错误。

### 5.3 报告输出(`--output`)

```json
{
  "compatibilityKey": "...",
  "mode": "gate",
  "comparisonStatus": "compared",      // 或 "skipped_no_matching_baseline"
  "regressions": [
    { "case": "mat4/mat4 inv", "baseline": 467.0, "measured": 690.0, "ratio": 0.477, "threshold": 0.40, "exceeded": true }
  ],
  "passed": false
}
```

## 6. refresh_baseline.py 行为

```bash
python tools/benchmark/refresh_baseline.py \
    --results build/release-nmake/benchmark-results.json \
    --baseline-dir docs/reference/benchmark/baselines \
    --confirm
```

- 由 results 的 environment 派生 compatibilityKey,写/覆盖 `<key>.json`。
- **校验**:若已存在同 key baseline 且 metadata 显示不同机器(cpuBrandString 不符)→ 默认拒绝,需额外
  `--force` 并打印警告(防误刷)。
- **必须 `--confirm`**:无 confirm 只 dry-run 打印将写什么,不落盘(防手滑)。
- 不自动从 gate 调用(护栏 4)。

## 7. tools/benchmark 打包

- 若 A1 已建 `tools/benchmark/` 含 `collect_results.py`,A2 在同目录加 `compare_results.py` +
  `refresh_baseline.py` + 共享模块(如 `fingerprint.py` 放 compatibilityKey 派生 + baseline 读写)。
- 测试放 `tools/benchmark/tests/`,pytest 风格对齐 archmap。
- 共享逻辑(compatibilityKey 拼接、baseline 加载)抽到一个模块,三个脚本复用,**但不过度抽象**
  (guidelines §4.2 条 12:不造无语义 wrapper)。

## 8. 验收清单

- [ ] baseline JSON 格式落地;按 §4.1 **canonical mapping 表**迁移(case name = 代码 `PrintResult` 原文,
      非 md 行名);TBD 项未迁、未造数。
- [ ] **case key 集合 diff 已跑**:measured(A1 JSON)与 baseline 的 case key 全集 diff 贴进报告,无意外缺漏。
- [ ] **unmatched case 红灯**(§4.2):measured 有/baseline 无 → `--gate` 红灯;baseline 有/measured 无 →
      红灯。`--trend-only` 下列入 `unmatchedCases` 不静默。
- [ ] `--gate` 故意回归 → 红灯 + 列出超阈 case + 非零退出。
- [ ] `--gate` 无匹配 baseline(整个 compatibilityKey)→ 红灯 + "create/refresh required" + 非零退出。
- [ ] **Debug baseline 不被当 Release 门禁源**:报告说明迁移的是 Debug baseline(趋势用),Release 门禁
      baseline 由本地基准机 refresh 生成。
- [ ] `--trend-only` 无匹配 → 退 0 + 报告 `skipped_no_matching_baseline`。
- [ ] per-case 阈值覆盖 default,验证生效。
- [ ] `--gate` 与 `--trend-only` 都不给 → 参数错误退出(不默认任何一个)。
- [ ] refresh 无 `--confirm` 只 dry-run;跨机 key 不符默认拒绝。
- [ ] compatibilityKey 不含 commit/cpu-brand(metadata 不污染匹配);换 commit 同机仍命中同 baseline。
- [ ] `sampleCount`/`warmupCount` 按 case 读自 A1 的 `case.batchCount`/`case.warmupIterations`(无顶层 run 块),A2 未自行推算。
- [ ] 比的是相对比例,代码里无绝对 ns 硬编码阈值。
- [ ] Python 测试覆盖上述路径(含 unmatched 红灯),pytest 绿。
- [ ] `git diff`:只动 `tools/benchmark/*` + 新增 `docs/reference/benchmark/baselines/*`;未碰 C++ / CI / A1 schema /
      `math-baseline.md` 删除。

## 9. 完成定义(DoD)

1. 双模式门禁就位,silent fallback 在 gate/refresh/mismatch 三处全部堵死(护栏 1、4)。
2. 两层指纹分清,compatibilityKey 稳定可复现。
3. baseline 迁移忠实(无造数、无删 md)。
4. 未越界(无 CI、无 C++、无 A1 schema 私改)。
5. 报告含 §1.2 全部演示 + §8 清单。
6. 后续提示:A3 将在 CI 用 `--trend-only` 跑本脚本产 artifact(Linux key 无匹配 → skipped,不红灯);
   B 主线每个 batch 落地即在本地基准机用 `--gate` + `release-benchmark` 防回归(batch-breakdown DoD 第 4 条)。
