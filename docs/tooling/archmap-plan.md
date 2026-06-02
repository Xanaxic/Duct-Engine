# ArchMap — 架构地图工具 实施计划 (Implementation Plan)

> 本文件是一份**自包含**的实施计划，交给任意 AI 编码 agent（GPT/Claude/Cursor）即可独立执行，
> 无需额外对话上下文。执行者请从头读到尾，按「落地阶段」顺序推进，每阶段有明确验收标准。
>
> 语言约定：散文用中文，标识符/代码/CLI/schema 用英文（与本仓库既有 bilingual 文档风格一致）。

---

## 0. 一句话目标

把"架构文档"从**靠人/agent 自觉遵守的散文**，升级为**机器可校验的单一数据源 + 自动生成的地图 + CI 强制闸门**。

唯一事实源 = 每个模块文档顶部的 YAML front-matter。
`MAP.md`（人看的依赖地图）、`architecture.json`（agent 机读索引）、`module-registry.md`（依赖矩阵/初始化顺序）
全部是**生成产物**，禁止手写。

---

## 1. 要解决的真实病根（执行者必读，决定了设计取舍）

本项目此前发生过：架构规则（如"禁止用 path hash 充当稳定 AssetId"）**已写在指令文档里，agent 仍为赶进度违反了它**。

结论：**散文层面的禁令挡不住散文层面的违反。** 防止 agent 抄近路，靠的不是"把规则写得更狠"，
而是**在提交时用机器把违反行为拦下来**，并**逼迫任何"延后/妥协"变成一个可见的、进 code review 视野的显式声明**。

因此本工具的核心价值层是 **校验器（validator）+ 标准账本（standards ledger）**，而不是好看的图。
图（MAP.md / LikeC4）只是副产品。这个优先级不能颠倒。

---

## 2. 设计取舍记录（为什么是这套，不是别的）

执行者不要"优化"掉这些决定，它们是经过权衡的：

| 决定 | 选它的理由 | 拒绝的替代方案 |
|------|-----------|---------------|
| 事实源 = 各模块 doc 的 front-matter | 元数据贴在模块文档自身上，最不易漂移；校验器可直接拿它和真实 CMake 对账 | 拒绝"集中一个大 DSL/registry 手写文件"——会与代码漂移 |
| `MAP.md` 用 Mermaid | GitHub 原生渲染、Obsidian 也渲染、零工具链、纯文本 agent 能读 | LikeC4 留作**可选的第二阶段**生成目标，不作源头 |
| 校验器是核心，图是副产品 | 病根是"违规没人拦"，不是"图不好看" | 拒绝 Docmost 等 wiki——内容进数据库 = agent 读不到 = 违背核心诉求 |
| 标准账本 + front-matter 声明 | 逼迫"延后/妥协"变成显式可见的一行，进 review 视野 | 拒绝"把禁令写得更狠"——已证明无效 |
| 先做独立工具，再填文档 | 工具用 fixtures 开发，逻辑与具体内容解耦，可单测、可复用到别的仓库 | 拒绝"边写文档边写工具"——耦合、难测 |

---

## 3. 目标产物 & 仓库布局

工具本体（独立、可单测、与具体文档无关）：

```
tools/archmap/
├── archmap/
│   ├── __init__.py
│   ├── schema.py          # front-matter schema 定义 + 校验
│   ├── parser.py          # 扫描 docs 树，抽取 front-matter → 内存模型
│   ├── model.py           # ModuleNode / Graph 数据结构
│   ├── checks.py          # 所有校验规则（无环/层级/CMake 对账/defer ticket…）
│   ├── generate.py        # 生成 MAP.md / architecture.json / module-registry.md
│   ├── cmake_introspect.py# 解析 target_link_libraries 真实依赖
│   └── cli.py             # argparse 入口: check / generate / validate-fixtures
├── tests/
│   ├── fixtures/          # 自包含样例 docs 树（含正例+反例），不依赖 Duct 真实文档
│   │   ├── good/
│   │   └── bad/           # 每个子目录触发一种校验失败
│   └── test_*.py
├── pyproject.toml         # 声明为可安装包 archmap，entry_point: archmap=archmap.cli:main
└── README.md
```

被工具消费/生成的内容（落在 docs 里）：

```
docs/
├── standards/             # 标准账本（手写，唯一真相源之一）
│   ├── README.md          # 账本索引 + 标准编写模板
│   ├── stable-guid-identity.md
│   ├── result-error-handling.md
│   ├── versioned-persistent-format.md
│   ├── layer-discipline.md
│   └── components-pure-data.md
├── adr/
│   ├── README.md          # ADR 索引 + 模板（MADR 精简版）
│   └── 0001-example.md
└── architecture/
    ├── **/*.md            # 每个模块文档顶部加 front-matter（手写，唯一真相源之一）
    ├── MAP.md             # 【生成】Mermaid 依赖图 + 索引表，禁止手写
    └── architecture.json  # 【生成】agent 机读索引，禁止手写
```

> `module-registry.md` 与 `IMPLEMENTATION_STATUS.md` 的依赖矩阵/初始化顺序部分，最终改为**生成**。
> 迁移期可先并存，见阶段 5。

---

## 4. front-matter schema（核心契约，逐字段定义）

每个 `docs/architecture/**/*.md` 模块文档顶部加一段 YAML front-matter（`---` 包裹，文件第一行起）。
执行者按下表实现 `schema.py` 的校验逻辑。

```yaml
---
id: resource                    # [必填] 全局唯一小写 slug，模块标识，依赖图节点 id
layer: 4                        # [必填] 整数 0..12，对应 L0..L12 层级
title: Resource Management      # [必填] 人类可读标题
status: v0                      # [必填] 枚举: planned | v0 | v1 | stable
path: engine/resource/          # [选填] 源码目录（相对仓库根）；供 include-boundary 对账（Phase F）
group: runtime                  # [选填] 子系统分组（runtime/renderer/tools/world…），喂 LikeC4 的 system 分组；纯组织用，不参与校验
cmake_targets: [duct_resource]  # [选填] 对应的 CMake target 数组；纯文档模块省略。一个文档模块可拥有多个 target
doc: 02-systems/06-resource.md  # [自动] 相对 docs/architecture 的路径，由 parser 填，不手写
depends_on: [core, serialization]   # [必填] 硬依赖（编译/链接依赖）的模块 id 数组；可为空 []
depends_on_planned: []          # [选填] 已规划但 CMake 尚未链接的依赖；不参与 cmake-parity，图中画点线
peer_of: [post-processing]          # [选填] 同层松耦合/数据流关系（无编译依赖），id 数组
standards:                          # [必填] 对每条适用标准表态，三选一
  # key 必须严格等于 docs/standards/<key>.md 的文件 slug（一一对应，工具直接拼路径）
  stable-guid-identity: implements        #   implements        = 遵守
  result-error-handling: implements       #   defers#<ticket>   = 显式延后，必须挂 ticket
  versioned-persistent-format: implements #   n/a               = 不适用
  layer-discipline: implements
  async-loading: defers#issue-42
---
```

> **standards key ≡ 文件 slug**：front-matter 里的每个 standards key 必须与 `docs/standards/<key>.md` 的文件名（去 `.md`）逐字相同。
> 工具据此直接拼路径定位标准文件，无需映射表；agent 也能据 key 一眼找到标准。**禁止缩写**（不要 `stable-guid`，要 `stable-guid-identity`）。

### schema 字段校验规则（`schema.py`）

| 字段 | 规则 | 失败信息示例 |
|------|------|-------------|
| `id` | 必填；`^[a-z][a-z0-9-]*$`；全仓库唯一 | `duplicate id 'resource' in a.md and b.md` |
| `layer` | 必填；整数 0..12 | `layer must be int 0..12, got '4a'` |
| `title` | 必填；非空字符串 | — |
| `status` | 必填；∈ {planned,v0,v1,stable} | `status 'wip' not in enum` |
| `path` | 选填；存在的目录（相对仓库根，以 `/` 结尾） | `path 'engine/foo/' does not exist` |
| `group` | 选填；slug；纯组织/分组用，不参与任何校验 | — |
| `cmake_targets` | 选填；字符串数组；每项 `^[a-z][a-z0-9_]*$`；每个 CMake target 全仓库只能归属一个模块 | `cmake target 'duct_rhi' is declared by both a and b` |
| `depends_on` | 必填；字符串数组（可空）；每个值必须是已知 id | `depends_on 'foo' is not a known module id` |
| `depends_on_planned` | 选填；同上；不得与 `depends_on` 重叠 | `'x' in both depends_on and depends_on_planned` |
| `peer_of` | 选填；同上；不得与 `depends_on` 重叠 | `'x' in both depends_on and peer_of` |
| `standards` | 必填；key 必须等于 `docs/standards/<key>.md` 的文件 slug；value 匹配 `implements\|n/a\|defers#\S+` | `unknown standard 'foo'` / `standard 'x' value 'maybe' invalid` |

> **关键点**：`standards` 不允许沉默。一条标准要么 `implements`，要么 `n/a`，要么 `defers#ticket`。
> 没表态 = 校验失败。这是逼 agent 把"我要抄近路/延后"变成显式一行的机制。
> （哪些标准对哪些模块"适用"：默认所有 `docs/standards/` 下的标准都要表态；
> 若标准文件 front-matter 里声明了 `applies_to_layers: [2,3,4]`，则只有这些层的模块必须表态。）

---

## 5. 校验器规则（CORE — 这是整个工具的价值所在）

实现于 `checks.py`。每条规则返回 `list[Violation]`，`Violation` 含 `(rule_id, severity, module_id, message, fix_hint)`。
`severity` ∈ {error, warn}。任一 `error` → CLI 退出码非零 → CI 红。

| rule_id | severity | 规则 | 失败信息示例 | fix_hint |
|---------|----------|------|-------------|----------|
| `schema-valid` | error | 每个 front-matter 通过 §4 schema 校验 | `resource.md: layer must be int 0..12` | 修正字段 |
| `id-unique` | error | 所有 `id` 全局唯一 | `duplicate id 'camera'` | 改其中一个 id |
| `dep-resolves` | error | 每个 `depends_on`/`peer_of` 指向已知 id | `scene depends_on 'foo' (unknown)` | 检查拼写或补建模块 |
| `no-cycle` | error | `depends_on` 图无环（Tarjan/DFS 检测 SCC） | `cycle: ecs → serialization → ecs` | 打破环，引入接口或下沉共享类型 |
| `layer-not-reversed` | error | 对每条 `depends_on`：`dep.layer ≤ self.layer` | `rhi(L2) depends_on ecs(L3): reverse dependency` | 移除反向依赖 |
| `peer-same-layer` | warn | `peer_of` 双方 `layer` 建议相等（跨层"协作"先放行，避免 agent 为过 CI 把真实协作硬塞成 depends_on 或删掉） | `peer_of across layers: scene(L5)↔core(L1)` | 确认是否应为 depends_on，或接受跨层协作 |
| `cmake-target-exists` | error | `cmake_targets` 中每个 target 必须由 CMake 定义 | `resource declares cmake target 'duct_resource' but CMake does not define it` | 修正 cmake_targets 或补 CMake target |
| `cmake-target-unique` | error | 每个 CMake target 只能归属一个模块 | `cmake target 'duct_rhi' is declared by both rhi and renderer` | 保留唯一归属 |
| `cmake-parity-missing` | error | 有 `cmake_targets` 的模块：这些 target 的外部 `duct_*` 直接依赖，**必须**全部出现在 front-matter `depends_on` 里；同一模块内部 target 互链不算外部依赖 | `resource: CMake links 'serialization' but front-matter omits it` | 把缺的依赖补进 depends_on |
| `cmake-parity-extra` | warn | front-matter `depends_on` 声明了、但 CMake 当前没链接的依赖（可能是规划中或漂移） | `resource declares 'gpu_bridge' not yet linked in CMake` | 移到 depends_on_planned，或补 CMake 链接 |
| `standards-declared` | error | 每条适用标准都有表态（§4） | `resource: standard 'versioned-format' not declared` | 加 implements/n/a/defers#ticket |
| `defer-has-ticket` | error | 凡 `defers#X`，X 非空且匹配 ticket 格式（`issue-\d+` 或 URL） | `camera defers 'async-loading' without ticket` | 补 `defers#issue-NN` |
| `standard-exists` | error | `standards` 的每个 key 在 `docs/standards/` 有对应文件 | `unknown standard 'foo-bar'` | 建标准文件或改 key |
| `generated-fresh` | error | （CI 专用）内存渲染生成产物，与磁盘文件和 git status 对账；不写文件 | `MAP.md is stale — run: archmap generate` | 重新生成并提交 |
| `peer-symmetry` | warn | 若 A `peer_of` B，建议 B 也 `peer_of` A | `scene peers post-processing but not vice versa` | 补对称声明 |
| `orphan-module` | warn | 无人依赖且不依赖他人的孤儿（除 Application/入口） | `weather: no edges` | 确认是否真孤立 |

### cmake-parity 的实现说明（`cmake_introspect.py`）

这是**防漂移的关键对账**，必须做对。**第一版采用"覆盖"语义而非"严格相等"**——避免聚合 target / interface target / 平台条件依赖 / test-only 依赖让初期一直报红：

1. 解析 `CMakeLists.txt`（递归）里的 `target_link_libraries(<target> ... <deps>)`。
   优先用正则抽取（够用且无需配置 CMake），匹配 `target_link_libraries\s*\(\s*(\w+)\s+(?:PUBLIC|PRIVATE|INTERFACE|\s)+([^)]*)\)`。
2. 过滤掉外部库（非 `duct_` 前缀，或不在已知 target 集合内的，如 `SDL3::SDL3`、`Vulkan::Vulkan`）。
3. 把剩余 `duct_*` 依赖映射回模块 `id`（通过 `cmake_targets` 字段反查）。同一模块拥有多个 target 时，模块内部 target 互链忽略，不要求声明成 self dependency。
4. 与该模块 front-matter 的 `depends_on`（同样映射到 target）做**双向**比较，分两条规则：
   - `cmake-parity-missing`（**error**）：CMake 有的真实 `duct_*` 直接依赖，front-matter 必须全部声明。漏 = 红。这是核心：防止 front-matter 隐瞒真实依赖。
   - `cmake-parity-extra`（**warn**）：front-matter 声明了但 CMake 没链接的，报警告——可能是 `depends_on_planned` 没归位，或真实漂移。
5. **传递依赖不算**：只比对直接依赖。
6. **planned 依赖豁免**：`depends_on_planned` 里的不参与 missing/extra 判定。
7. 提供 `--strict-cmake-parity` 开关：开启后 `cmake-parity-extra` 升级为 error（= 严格集合相等）。**真实文档全部补完、漂移清零后才开**（见阶段 D 验收）。

> 边界情况：v0 模块的"完整规划依赖"放 `depends_on_planned`，CMake 当前依赖放 `depends_on`。
> 这对应本仓库 module-registry 里 "v0 当前 / 完整规划" 的区分，图中 planned 画点线。

---

## 6. 生成器（`generate.py`）

### 6.1 `MAP.md`（Mermaid + 索引表）

- 顶部警告注释：`<!-- GENERATED by tools/archmap — DO NOT EDIT. Source: front-matter. Regenerate: archmap generate -->`
- 一张 `flowchart TB` Mermaid 图：
  - 每层一个 `subgraph L0..L12`，节点按层归组（表达上下树状）。
  - `depends_on` 画实线箭头 `A --> B`；`peer_of` 画虚线 `A -.-> B`；`depends_on_planned` 画点线并标 `(planned)`。
  - 节点文字 = `title`，节点 id = front-matter `id`。
  - 节点带链接（Mermaid `click` 指令）指向模块 doc，实现"图可点击下钻"。
  - 用 `classDef` 按 `status` 上色：planned=灰、v0=黄、v1=蓝、stable=绿。
- 图下方一张索引表：`| id | layer | title | status | target | doc链接 | depends_on |`，doc 链接用相对路径（GitHub + Obsidian 都可点）。
- **Obsidian 友好**：索引表的 doc 链接同时给一份 `[[wikilink]]` 形式（可配置开关 `--obsidian`）。

### 6.2 `architecture.json`（agent 机读索引）

```json
{
  "generated_by": "tools/archmap",
  "schema_version": 1,
  "modules": [
    {"id":"resource","layer":4,"title":"...","status":"v0","cmake_targets":["duct_resource"],
     "doc":"02-systems/06-resource.md","depends_on":["core","serialization"],
     "peer_of":["post-processing"],
     "standards":{"stable-guid":"implements","async-loading":"defers#issue-42"}}
  ],
  "edges": [{"from":"resource","to":"core","kind":"depends_on"}],
  "layers": {"0":["platform"],"1":["core"], "...": []},
  "violations_at_generation": []
}
```
agent 读这个文件即可回答："我要动 X，受影响的上下游是谁、它欠了哪些标准债"。

### 6.3 `module-registry.md`（生成，替代手写）

复刻本仓库现有 `05-infrastructure/module-registry.md` 的关键表格，但**全部从模型生成**：
模块清单表、直接依赖清单、`target_link_libraries` 树、初始化顺序（拓扑排序 `depends_on` 图）、关闭顺序（初始化逆序）。
顶部同样加 GENERATED 警告。

> 初始化顺序 = `depends_on` 图的拓扑排序（同层按 id 字典序稳定排序）。
> 校验器顺带验证："每个模块的所有依赖的初始化序号都小于它自己" —— 这是现有 registry §4 手工做的事，改为自动。

---

## 7. 标准账本（`docs/standards/`）

每条标准一个文件，自身也带 front-matter（供工具识别 slug 和适用范围），正文用固定模板。
先种 5 条（执行者按模板写，内容从本仓库 `CLAUDE.md` / `.github/copilot-instructions.md` / `IMPLEMENTATION_STATUS.md` 提炼）：

| slug | 标题 | 防的是什么坑 |
|------|------|-------------|
| `stable-guid-identity` | 持久身份必须用稳定 GUID | 禁止 path hash/runtime handle 充当 AssetId（本项目踩过） |
| `result-error-handling` | 统一 Result<T> 错误处理 | 禁 bool/nullptr 信号错误、禁 silent fallback |
| `versioned-persistent-format` | 持久格式必须带版本+校验 | 二进制/磁盘格式必须 format version + CRC，拒绝无版本裸写 |
| `layer-discipline` | 严格单向层级依赖 | 禁反向依赖、禁同层硬耦合 |
| `components-pure-data` | ECS 组件是纯数据 | 组件里禁止塞逻辑 |

### 标准文件模板（`docs/standards/README.md` 里也放一份）

```markdown
---
standard: stable-guid-identity        # slug，与 front-matter standards key 对应
title: 持久身份必须用稳定 GUID
severity: blocking                    # blocking | recommended
applies_to_layers: [3,4,5,6]          # 省略 = 所有层都需表态
---

## 规则（What）
一句话不可妥协的规则。

## 为什么不可妥协（Why）
违反它的长期后果（数据不可迁移/跨机器损坏/重写代价）。引用 ADR 若有。

## 如何判定遵守（How to verify）
具体可检查的判据 —— 人 review 时看什么，未来能否机器检测。

## 可接受的延后（Acceptable defer）
什么情况下允许 `defers#ticket`、以及延后期间必须保证的底线。
什么情况下绝不允许延后（即使赶进度）。

## 反面教材（Anti-patterns）
具体的"抄近路"长什么样，照着这个抓。
```

---

## 8. ADR（`docs/adr/`）

- 用 MADR 精简格式。文件名 `NNNN-kebab-title.md`，4 位序号。
- `README.md` 是 ADR 索引（可由工具未来生成；首版手写）。
- 模板字段：`Status`(proposed/accepted/superseded) / `Context` / `Decision` / `Consequences` / `Related standards & modules`。
- **分工**：ADR 记**一次性决策的 why**（"为什么选 Vulkan 1.3 不要 1.2"）；标准账本记**持续不变式**（"任何持久格式必须带 version"）。模块 front-matter 引用 standards，ADR 被 standards/模块 doc 反向引用。

---

## 9. CLI（`cli.py`）

```
archmap check                 # 跑全部 error 级校验；有 error → exit 1。warn 打印但 exit 0
archmap check --strict        # warn 也当 error
archmap generate              # 重生成 MAP.md / architecture.json / module-registry.md
archmap generate --obsidian   # 额外输出 wikilink 形式
archmap check --generated     # 仅校验 generated-fresh；无副作用，不写文件；检查磁盘内容和 git status
archmap validate-fixtures     # 在临时目录动态生成 good/bad fixtures，验证工具自身（开发用）
archmap --docs <path>         # 指定 docs 根，默认 ./docs；让工具可复用到别的仓库
```

- 配置文件 `tools/archmap/archmap.toml`（可选）：声明 docs 路径、CMake 根、外部库白名单前缀、层数上限。
- 退出码：0=干净，1=有 error 违规，2=工具内部错误（区分"文档有问题"和"工具崩了"）。
- 输出：人类可读表格 + `--json` 机器可读。违规信息必须含 `module/file:rule_id` 和 fix_hint。

---

## 10. 测试策略（工具必须自测，否则它自己就是漂移源）

测试动态创建**自包含的样例 docs 树**，与 Duct 真实文档解耦，并且不把几十个 fixture 文档文件提交进仓库：

- good fixture：在 pytest/tmp 或 CLI 临时目录里创建一棵合法的小型架构（5-6 个模块 + 2-3 条标准 + 假 CMakeLists），`check` 必须全绿。
- bad fixtures：每种失败规则动态创建一个小目录，测试断言对应 `rule_id` 被报出：
  - `cycle`（A↔B 环）、`reverse-layer`（L2 依赖 L3）、`cmake-missing`（CMake 有依赖但 front-matter 漏声明）、
    `undeclared-standard`（漏表态）、`defer-no-ticket`（defer 不挂 ticket）、`dup-id`、`missing-cmake-target`、`unknown-dep`。
  - `peer-same-layer` 等 warn 级动态创建 warn fixture，单测断言"报警告但 exit 0"。
- 单测覆盖：schema 每条规则、parser 抽取、cmake_introspect 正则、拓扑排序、Mermaid/JSON 生成快照（golden file）。
- `pytest`，CI 必跑。`validate-fixtures` 子命令本身也跑一遍 good/bad 作为端到端冒烟。

---

## 11. CI 接线

新增 CI job（GitHub Actions 或本仓库现有 CI 体系）。**顺序很关键：先证明工具自己没坏，再用工具判文档**，否则工具 bug 会被误判成架构违规：
```yaml
archmap:
  - pip install -e tools/archmap
  - pytest tools/archmap/tests       # 1. 先验工具本身（含 validate-fixtures 端到端冒烟）
  - archmap check --strict            # 2. 工具可信后，再校验真实文档: schema/无环/层级/cmake-parity/standards/defer-ticket
  - archmap generate                  # 3. 重生成
  - git diff --exit-code docs/architecture/MAP.md docs/architecture/architecture.json \
      docs/architecture/05-infrastructure/module-registry.md  # 4. 漂移 → 红
```
任一步失败 → PR 红。这才是"机器把抄近路拦下来"的闸门，不是文档里的劝告。

---

## 12. 接入 agent 工作流（让工具真正改变 agent 行为）

在 `.github/copilot-instructions.md` 与 `CLAUDE.md` 的 mandatory-read 流程里加一环：

> 实现任何模块前：
> 1. 读 `docs/architecture/MAP.md`（或 `architecture.json`）定位目标模块及其上下游。
> 2. 读目标模块 doc 的 front-matter `standards`，逐条点开 `docs/standards/<slug>.md` 读规则。
> 3. 实现计划里**必须**列出：target module / affected modules（上下游）/ 适用 standards / 本次是否产生任何 `defers#ticket`。
> 4. 若要延后某标准 → 必须先建 ticket，再在 front-matter 写 `defers#issue-NN`，**不得沉默执行**。
> 5. 改了依赖或层级 → 跑 `archmap generate` 并提交，否则 CI `generated-fresh` 会红。

> 设计意图：agent 想抄近路时，工具链强制它把"我要延后/妥协这条标准"写成一行**进 diff、进 review 视野**的显式声明。
> 这正是修复"agent 没告诉我就为短期目标违反标准"的机制 —— 把隐性妥协变成显性、可拦截的声明。

### Stop Conditions（直接写进 `CLAUDE.md` / `.github/copilot-instructions.md`）

把以下硬条件写进 agent 指令文件。命中任一条 → **停止写代码，先更新架构文档/建 ticket，再继续**：

```md
## Stop Conditions — 命中即停，先修文档再写代码

遇到以下情况，停止实现，先处理架构文档：

- `archmap check` 失败
- 目标模块没有 front-matter
- 任务引入了一个 front-matter 未声明的新依赖
- 任务引入了一个没有模块文档的新模块
- 任务要延后某条标准，但还没有对应 ticket
- 实现需要违反一条 blocking 级标准
```

> 这条比"劝告"硬：它给 agent 一个明确的"何时该掉头去修文档，而不是硬写下去"的判据。配合 §11 的 CI 闸门形成双保险——agent 自觉停（软）+ CI 拦截（硬）。

---

## 13. 落地阶段（按此顺序执行，每阶段独立验收）

### 阶段 A — 工具骨架 + 单模块闭环（先证明价值）
1. 建 `tools/archmap/` 包结构、`pyproject.toml`、CLI argparse 骨架。
2. 实现 `schema.py` + `parser.py` + `model.py`。
3. 实现 `checks.py` 中：`schema-valid` / `id-unique` / `dep-resolves` / `no-cycle` / `layer-not-reversed`。
4. 实现 `generate.py` 的 `MAP.md`（Mermaid + 索引表）+ `architecture.json`。
5. 建动态 fixture 生成器 + good/bad 单测，不提交 fixture 文档文件树。
6. **验收**：`archmap validate-fixtures` 全绿；good fixture 生成的 `MAP.md` 人工看一眼图正确、可点击。

### 阶段 B — 强制层（标准账本 + CMake 对账 + defer 闸门）
1. 写 `docs/standards/` 的 README + 5 条标准（模板见 §7）。
2. 实现 `cmake_introspect.py` + `checks.py` 的 `cmake-parity-missing` / `cmake-parity-extra` / `standards-declared` / `defer-has-ticket` / `standard-exists`。
3. 补动态 bad fixture 场景：`cmake-missing` / `undeclared-standard` / `defer-no-ticket` + 单测。
4. **验收**：故意在 fixture 里制造一次"path hash 充当 AssetId 且 `stable-guid-identity` 不表态" → `archmap check` 报红。

### 阶段 C — 生成 module-registry + CI 闸门
1. `generate.py` 增产 `module-registry.md`（含拓扑排序的初始化/关闭顺序）。
2. 实现 `generated-fresh` 校验；接入 CI job（§11）。
3. **验收**：CI 在 PR 上能因"改 front-matter 没重生成"而变红。

### 阶段 D — 填回 Duct 真实文档（工具就绪后才做）
1. 给 `docs/architecture/**/*.md` 逐个补 front-matter（数据来源：现有 `module-registry.md` 的依赖矩阵 + 各 doc「依赖」章节）。
   可并行：每个模块独立，互不影响。
2. 跑 `archmap check`，按报错修正 front-matter 与 CMake 的不一致（这一步会自然暴露现存的真实漂移）。把"规划中、CMake 未链接"的依赖归到 `depends_on_planned`，消除 `cmake-parity-extra` 警告。
3. 把现有手写 `module-registry.md` 替换为生成版；`IMPLEMENTATION_STATUS.md` 的 status 字段与 front-matter `status` 对齐。
4. 更新 mandatory-read 流程（§12）+ 写入 Stop Conditions。
5. **验收**：删掉任意一处 front-matter 依赖 → CI 因 `cmake-parity-missing` 报红；整棵 docs 树 `archmap check` 全绿。漂移清零后开 `--strict-cmake-parity`，再确认仍全绿。

### 阶段 E（可选）— LikeC4 交互图
1. `generate.py` 增产 `engine.likec4`（同一份模型 → C4 DSL，用 `group` 字段做 system 分组）。
2. 仅当需要"交互式下钻/多视图"时启用；不替代 `MAP.md`。

### 阶段 F（可选，后期）— public/private 依赖 + include boundary checker
1. `depends_on` 升级为可区分可见性的形式（向后兼容：数组形式仍合法，等价于全 public）：
   ```yaml
   depends_on:
     public: [core]          # 出现在本模块 public header 里的依赖
     private: [serialization] # 仅实现用，不泄漏到 public header
   ```
2. `cmake-parity` 对账升级：`PUBLIC↔public` / `PRIVATE↔private` / `INTERFACE↔interface`。
3. 用 front-matter 的 `path` 字段做 **include boundary 校验**：扫描 `path` 下的 public header，
   检测是否 `#include` 了未在 `depends_on.public` 声明的模块头——这是引擎后期最易爆的 public 依赖泄漏
   （Renderer public header 暴露 Asset 类型 → Editor 依赖 Renderer → Asset/Renderer/Editor 缠死）。
   这一步把本仓库现有的"include boundary checker"正式纳入 archmap 统一治理。
4. **验收**：fixture 里造一个"private 依赖类型出现在 public header" → 报红。

> Phase F 第一版不做，避免工具过重。等真实文档稳定、A–D 跑顺后再上。

---

## 14. 给执行者的硬约束（别跑偏）

- **不要**让 LikeC4/Mermaid 成为手写事实源 —— 它们是生成产物，源头永远是 front-matter。
- **不要**引入 Docmost 或任何把内容存进数据库的 wiki —— agent 必须能从 git 文件读到一切。
- **不要**把校验器做成"只警告不拦截" —— error 级必须 exit 非零、必须进 CI 红线，否则等于没做。
- **不要**为了让 fixture 过而放宽规则 —— 反例 fixture 的存在就是为了证明规则真的会拦。
- **保持工具与具体文档解耦** —— 所有逻辑用 fixtures 测试，`--docs <path>` 可指向任意仓库。
- 技术栈：Python 3.10+，依赖尽量少（`PyYAML` 必需；Mermaid/JSON 纯字符串拼接，不需额外库）。
- 先做 A→B→C 证明工具，**最后**才做 D 填真实文档。不要一上来就改 Duct 的 39 个文档。
