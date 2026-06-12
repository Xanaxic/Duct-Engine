<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B0 — Core memory / lifetime 契约更新(先改 doc,后实现)

> 文档性质:可分发给次级模型(Sonnet 4.6)执行的任务计划(execution spec)。
> 创建日期:2026-06-12
> 上游路线图:`docs/implementation/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B0)。
> 宏观依据:`core-foundation-and-benchmark-macro-plan.md` 主线 B-Phase 0。
> **前置条件:无代码前置。** 但 B1(memory 实现)硬依赖本批次产出的契约。**B0 必须先于 B1。**
> 本批次目标:在架构文档里**声明** allocation domain / leak / OOM 契约 —— allocator owner、domain
> taxonomy、`Shutdown()`/`ReportLeaks()` 时机、OOM policy、tool-domain vs runtime-domain 边界。
>
> **本批次只改文档,不写任何 C++ 代码。** 这是有意的:`02-core-foundation.md:101,103` 明确写了 domain /
> leak-OOM 的**触发前置条件**("only after code needs distinct domains" / "only where ownership and
> shutdown phases are explicit")。B1 实现前必须先在架构 doc 里声明"触发条件已满足"并固化契约,否则
> 实现会违反自己的架构 doc(reviewer P0-6)。

---

## 0. 范围

### 0.1 范围内(只动文档)

- `docs/architecture/01-core/02-core-foundation.md`:
  - 把 §Planned Work 里 `:101` "Add allocator domain policy only after code needs distinct domains" 和
    `:103` "Add leak/OOM reporting only where ownership and shutdown phases are explicit" 这两条,从
    "planned 触发条件"推进为"触发条件已满足 → 进入 B1 实现",并指向新契约段。
  - 在 §当前 v0 或新增 §Memory Contract 段,声明 domain taxonomy、allocator owner、leak/OOM policy 摘要,
    详细规则放 `foundation-lifetime.md`(避免 02 总入口变臃肿,符合 `:112` "Lifetime is split out")。
- `docs/architecture/01-core/foundation-lifetime.md`:
  - 新增 §Memory Domain & Leak/OOM Contract 段,定义完整规则(domain 清单、Shutdown/ReportLeaks 时机、
    OOM policy、debugName 生命周期约束、tool vs runtime domain)。
  - 服从既有 §Shutdown 规则 `:88-89`:可失败释放只在显式 `Shutdown()`/`Flush()`/`Unload()` 返 `Result`;
    **析构必须 no-fail、no-throw**。新契约里的 `ReportLeaks()` 必须服从这条。
- archmap 全流程(若动 front-matter)。

### 0.2 范围外

- ❌ **不写任何 C++ 代码。** 不碰 `allocator.h`、`default_allocator.*`、`linear_allocator.*`、
      `pool_allocator.*`、`memory.h`。那是 B1。
- ❌ 不改 `AllocationDesc` / virtual 签名 / `DUCT_NEW`(B1)。
- ❌ 不定义 string-id intern(B5;B0 只声明 debugName 生命周期**约束**,不实现 intern 机制)。
- ❌ 不碰 GPU memory(`03g-gpu-memory.md` 自有 plan)。
- ❌ 不定义 scratch/arena 契约(B2)。
- ❌ 不新建第三份 memory 文档;契约进 02 + foundation-lifetime,两份既有文件。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— "Architecture Doc Changes (archmap)"、"Non-Negotiable Rules" 第 3 条(无静默 fallback)。
2. `docs/architecture/01-core/02-core-foundation.md` 全文(尤其 front-matter、§当前 v0 表、§Planned Work `:99-103`、§设计决策 `:112`)。
3. `docs/architecture/01-core/foundation-lifetime.md` 全文(尤其 §Shutdown 规则 `:84-95`,B0 新契约必须服从)。
4. `docs/architecture/01-core/identity-handles.md` §序列化边界 `:80-95`(debugName 若 intern 成 id,不得越界成持久身份)。
5. 现有实现(只读,确认契约与代码不打架):`engine/core/memory/allocator.h`、`default_allocator.{h,cpp}`、
   `linear_allocator.h`、`pool_allocator.h`、`memory.h`。
6. `core-foundation-and-benchmark-macro-plan.md` B-Phase 0 + B-Phase 1(B0 是 B1 的契约前置,要知道 B1 要落什么)。
7. 本文档。

### 1.2 完成后报告

- 被改文件清单(应只有 2 个 .md,+ 若 front-matter 改了则有 archmap 生成物)。
- 两份 doc 新增/修改段落的 diff 摘要。
- archmap 全流程命令输出(若动 front-matter);若未动 front-matter,明确说明并贴 `git diff` 证明。
- 一致性声明:新契约与现有 `allocator.h` 三纯虚 + 三子类**不矛盾**(B0 是"声明 B1 要做什么",不是描述现状;
  要在 doc 里明确标 status 为 planned/target,不能把未实现的说成 implemented)。
- 声明:未写任何 C++ 代码。

---

## 2. 反捷径护栏(本批次专属)

1. **不许把未实现说成已实现。** B0 是契约声明,实现在 B1。doc 里 domain/leak/OOM 必须明确标
   "target / planned for B1",不能写成 "Core 已支持 allocation domain"。否则
   `CODEBASE_REALITY.md` 的"文档画的比代码多"陷阱重演(违反 AGENTS 开头警告"Do not trust phase claims
   as implemented contract")。
2. **不许绕过既有 Shutdown 规则。** `foundation-lifetime.md:88-89` 已规定析构 no-fail/no-throw。B0 写
   `ReportLeaks()` 契约时**必须**让它走显式 Shutdown/查询路径,不能定义成"析构时抛错/返 Result"。
   若发现想定义的契约与 `:88-89` 冲突,**停下上报**,不要偷偷改 `:88-89` 来迁就。
3. **domain taxonomy 要粗粒度、可枚举,不许开放式字符串。** macro plan B-P1 要 enum-like domain
   (General / Frame / Tool / GPU-adjacent / Resource 等粗类),不是任意 string tag。debugName 才是自由
   文本。契约里要把"domain(强类型枚举,少量固定类别)"和"debugName(自由文本,调试用)"分清,别混成
   一个开放 string —— 那是把身份语义稀释成捷径(OVR-000 反捷径)。
4. **debugName 生命周期必须在契约里写死,不留给 B1 临场决定。** 选项:要求 static 字符串 / 或 intern 成
   string-id(B5)。B0 必须明确声明"B1 不得直接存悬空 `const char*`"(macro plan B-P1.2)。这是契约决策,
   不是实现细节。
5. **不许新建第三份文档。** macro plan §0.2:gate/契约单一事实源原则。memory 契约进 02 +
   foundation-lifetime,不另起 `memory-contract.md`。
6. **front-matter 动了就必须走完 archmap 全流程**,不许只 `archmap generate` 不 `check --generated`。
   宁可不动 front-matter(纯加 prose 段),若必须动(如 standards 增项),全流程一个不落。

---

## 3. 契约内容(B0 必须在 doc 里定义清楚的条目)

> 以下是 doc 必须覆盖的**决策点清单**。每条都要给出明确结论(不是"待定"),因为 B1 要照着实现。

### 3.1 Allocation domain taxonomy(强类型,粗粒度)

- 定义一个固定的 domain 枚举类别清单。建议起始集合(可在 spec 评审时增减,但必须有限且强类型):
  - `General` —— 默认,未分类的长生命周期分配。
  - `Frame` —— per-frame transient(对应 LinearAllocator 用途)。
  - `Resource` —— 资源系统持有的资产数据。
  - `Tool` —— 离线工具链(importer/asset tools),**不进 runtime shutdown contract**(对齐
    `foundation-lifetime.md` "Tool-only services" 行)。
  - `GpuAdjacent` —— CPU 侧、即将上传 GPU 的暂存(注意:**不是** GPU 显存,那归 `03g-gpu-memory.md`)。
- 明确:domain 是**强类型 enum**(窄底层类型,如 `std::uint8_t`),默认值 `General`。
- **`General` 的允许范围(写进契约,防"默认 General 藏分类")**:`General` 只允许用于
  (a) 外部/第三方/未迁移的调用边界,(b) 明确无需细分的真正通用分配。**engine-owned 调用点(`engine/**`)
  在 B1 必须显式审计归类到具体 domain**(B1 的 domain audit,总账 B1.1) —— 不允许 engine 代码靠"不传 =
  General"把本该分类的分配藏进 General 桶。inline adapter 保留旧签名是为**迁移期零改动编译**,不是为
  "永久不分类"开后门。B1 audit 11 个调用点时,每个 engine-owned 点要么显式 domain、要么注释说明为何 General 合理。
- 明确:domain 用于**聚合统计与泄漏定位**,不参与身份/序列化(不得落盘当持久语义)。

### 3.2 Allocator owner / 生命周期

- 谁拥有 `DefaultAllocator` 单例(`memory::GetDefaultAllocator()`)、谁负责其 Shutdown 时机。
- `LinearAllocator`(frame)owner、reset 时机(每帧)。
- tool-domain allocator 与 runtime-domain 的边界:tool 进程的分配**不进** runtime 的 leak gate。

### 3.3 Leak 报告时机与形态

- `ReportLeaks()` / 显式 `Shutdown()` 返回 `Result<AllocationReport>`(B1 定义 `AllocationReport` 结构;
  B0 只声明它存在、按域聚合 current/peak/count + 未释放 record 列表)。
- **析构只做 no-throw 日志/断言**(服从 `:88-89`),不返 Result、不抛。
- 何时算 leak:进程/子系统显式 Shutdown 后仍有未 Free 的 record。

### 3.4 OOM policy

- 明确当前 `DefaultAllocator::Allocate` 失败是 `Fatal`(实测 `default_allocator.cpp:55-57`)。
- 决策:B1 是**保持 Fatal**(契约固化)还是**改为可选 policy**(返 Result / 调用方决定)。B0 必须给结论。
  - 若保持 Fatal:在契约里写明"core 分配 OOM = 不可恢复,Fatal";调用方需要可恢复分配的另走 API。
  - 若改 policy:声明 policy 注入点与默认值。
  - **不许留"待 B1 决定"** —— OOM 是契约级语义,必须在 B0 拍板。
- 服从 AGENTS 第 3 条:无论哪种,都不能 silent 返回 nullptr 让上层猜。

### 3.5 debugName 生命周期约束

- 写死:B1 的 `AllocationDesc::debugName` **不得**以悬空 `const char*` 形式长期存储。
- 给结论:要么 (a) 要求传入 static-lifetime 字符串、要么 (b) intern 成 string-id(B5,届时协调)。
- B0 选其一作为契约;若选 (b),注明"intern 机制在 B5,B1 先用 (a) 过渡且不得让悬空指针进 record"。

### 3.6 与既有契约的交叉引用

- 在 02 与 foundation-lifetime 里互相链接,并在其中写明"domain/debugName 不落盘、不作持久身份"
  (与 `identity-handles.md` §序列化边界一致)。
- **identity-handles.md 只读不改**:它已有"runtime handle / record index 不落盘"的约束(`:80-95`),
  domain/debugName 属同类语义,**B0 在 02 + foundation-lifetime 引用它即可,不编辑 identity-handles**
  (保持本 batch 严格只改 2 份 doc —— 见 §0.2、§7)。若日后确需在 identity-handles 补一句,另开微 PR,不在 B0。

---

## 4. 文档落点(精确锚点)

### 4.1 `02-core-foundation.md`

- front-matter(`:1-15`):`standards` 块当前有 `result-error-handling: implements` 等。**评估是否需要
  新增 memory-domain 相关 standard 项。** 若架构 doc 体系里没有对应 standard id,**不要凭空造** ——
  优先不动 front-matter(纯加 prose),在报告说明。
- §Planned Work(`:99-103`):改写 `:101`、`:103` 两条,标"触发条件已满足,契约见 foundation-lifetime
  §Memory Domain & Leak/OOM Contract,实现为 B1"。
- §当前 v0 表(`:42` Memory 行):补一句指向新契约,但**状态仍标 v0**(实现没动)。

### 4.2 `foundation-lifetime.md`

- 新增 §Memory Domain & Leak/OOM Contract(放在 §Shutdown 规则之后,逻辑上承接)。
- 内容 = §3.1–3.5 全部决策,明确标 status(target for B1)。
- 显式引用本文件 §Shutdown 规则 `:88-89` 作为 leak/OOM 形态的约束来源。

---

## 5. archmap 流程(若动 front-matter)

```bash
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
# archmap 非 console script 时:python -m archmap.cli check 等
```

> 预期 B0 大概率**只加 prose、不动 front-matter** → 无需 generate。先 `git diff docs/architecture` 确认
> front-matter(`---` 之间)未变;若确未变,报告写"未改 front-matter,跳过 archmap generate,仅
> `archmap check` 确认无破坏"。若动了任何 front-matter 字段,全流程一个不落。

---

## 6. 验收清单

- [ ] §3.1 domain taxonomy:有限、强类型 enum 类别清单已在 doc 定义(非开放 string)。
- [ ] §3.2 owner/生命周期:DefaultAllocator / LinearAllocator / tool-domain 边界已声明。
- [ ] §3.3 leak 报告:`ReportLeaks()`/`Shutdown()` 返 `Result<AllocationReport>`;析构 no-throw(服从 `:88-89`)。
- [ ] §3.4 OOM policy:已拍板(Fatal 固化 或 可选 policy),无"待定"。
- [ ] §3.5 debugName 生命周期:已写死约束,禁悬空 `const char*`。
- [ ] 所有新契约条目明确标 status(target/planned for B1),**无一处把未实现写成 implemented**。
- [ ] 契约与现有 `allocator.h` 三纯虚 + 三子类不矛盾(B0 描述目标,不谎报现状)。
- [ ] 仅改 2 份既有 doc,无第三份新文档。
- [ ] `git diff`:未碰任何 .cpp/.h;若动 front-matter 则 archmap 全流程绿,否则证明未动。

## 7. 完成定义(DoD)

1. domain / leak / OOM / debugName / owner 五类契约决策全部在 doc 里有明确结论。
2. 服从既有 §Shutdown no-throw 规则,无冲突偷改。
3. 无文档膨胀(单一事实源)、无凭空 front-matter、无 implemented 谎报。
4. 未写代码。
5. 报告含 §1.2 全部产出 + §6 清单。
6. 后续提示:B1 将照本契约实现 `AllocationDesc` + 三子类迁移 + `AllocationReport`(全仓库仅 11 个
   `Allocate(` 调用点,inline adapter 可零改动迁移 —— 见 batch-breakdown §0 事实 4)。
