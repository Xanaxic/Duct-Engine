# Duct Engine — 工业化地基修复计划（Industrialization Foundation Plan）

> 制定日期：2026-06-03
> 范围：把*已存在*的引擎地基里"会给后续留坑"的工业化缺口修干净，并为每个修复装上**强制门禁**，使其不可被悄悄回退。
> **不**在本计划里推进新功能（frame graph 编译器、异步加载、bindless、timeline 信号量等仍属 DEFER）。
> 依据：`industrialization-gap-register.md`（缺口清单 = What），本文 = How + 顺序；与 `tech-debt-remediation-plan.md` 同源同风格（沿用 FIX/HARDEN/DOCUMENT/DEFER 分类），与 `docs/standards/` 的契约文档配套。

---

## 0. 核心原则：每个修复都必须"自锁"

用户的真实诉求是**别再返工**、**Agent 别走捷径**。捷径之所以能存活，不是因为没人发现，而是因为**修复没有门禁、CI 不会响**。所以本计划只有一条铁律：

> **No fix lands without a locking gate.**
> 任何修复都必须同时提交一个"锁定门禁"：一个契约测试、一个编译期断言、或一个 CI 任务。门禁的作用是——当未来某个 Agent 为省事把这个修复绕回去时，**构建或 CI 直接红**，而不是静默退化。

这正面解决 register 自己暴露的结构性弱点（IG-033/034/035：测试把 v0 妥协冻结成"正确"）。门禁分三层强度：

| 强度 | 形式 | 适用 |
|---|---|---|
| **编译期** | `static_assert` / 编译失败 | 格式不变量、布局契约、类型名稳定性 —— 最强，改了直接编不过 |
| **CI 门禁** | 必跑的 CTest label / sanitizer job | 内存安全、并发、持久化金样本、确定性 |
| **契约测试** | 命名用例 + 明确断言 + 风险 label | 行为契约（不是"不崩溃"，而是"产出确定的结果/确定的错误"） |

每条工作项沿用四分类，避免把"加固"误做成"造功能"：

| 类别 | 含义 | 处理 |
|---|---|---|
| **FIX** | 真实正确性 / 内存安全 / 一致性缺陷 | 现在改 |
| **HARDEN** | v0 实现*保持 v0*，但"失败响亮 + 契约写清 + 门禁锁住" | 只加护栏，不实现完整功能 |
| **DOCUMENT** | 宣称 ≠ 现实 | 改文档，区分设计意图与 as-built |
| **DEFER** | 真功能 | 本轮不做，只在文档标"未来方向" |

### 优先级判据（与 tech-debt-plan 一致并扩展）

1. **内存安全 bug 最先**（越界写 / 溢出）——这是真 bug，不是设计 gap，且 sanitizer 一上就能持续抓。
2. **会固化进磁盘格式 / 跨模块契约**的东西次之（身份、字节序、type hash）——**趁数据少改，晚了是迁移噩梦**。
3. **公共并发契约**——现在单线程没事，但任何异步/流式特性都会踩；先把契约钉死。
4. 渲染鲁棒性、可观测性等随功能推进逐步加固。

---

## 1. 工业化工程标准（Non-Negotiables）

这些是地基阶段起就必须遵守的规则，新代码与本计划的修复都要满足。它们把散落的契约文档（`docs/standards/`）收敛成一份可检查清单。

### S1 持久化格式（disk format）
- 任何落盘格式都有**显式版本号**；不支持的版本返回明确 `ErrorCode`，不静默。（已有：CRC32 + v2，见 tech-debt A2）
- 版本变更必须：bump 版本 + 提交**金样本（golden blob）** + 明确旧文件是拒绝 / 迁移 / 双读。**禁止用当前 writer 现造"旧"数据来冒充兼容性测试**（IG-051/052）。
- **字节序是格式不变量，直接规定小端**（本引擎 PC-only：Windows/Linux 均小端）。在 writer/reader 加 `static_assert(std::endian::native == std::endian::little)` 并在格式文档写清。**不做** endianness tag + 运行期 swap 的双模式（那是为不存在的大端目标付的复杂度）；未来真要支持大端，再单独立 batch（IG-058）。
- 参见 `docs/standards/versioned-persistent-format.md`。

### S2 身份（identity）—— 两类 ID，永不混用
- **`AssetId` = source/project asset 身份**：稳定、持久，供 scene / prefab / editor / save 跨边界引用。**权威持久在源文件旁的 meta sidecar（`<source>.ductmeta`），随文件一起移动/提交**（对标 Unity `.meta`）；首次铸一次随机 v4 写入 sidecar，之后读 sidecar 复用——随机 v4 在此**正确**（被持久化）。**绝不由 path 派生**（"path hash 作 AssetId" 是 `stable-guid-identity.md` 点名的反面教材、违反 OVR-000）；path 是 mutable locator，asset database 退化为可重建的索引。**不含** importer profile / content hash / platform —— 改导入设置、改源内容、换平台、**移动/改名**都**不能**改变 `AssetId`。
- **subasset key 单独定标准**（不要一刀切）：
  - 若 subasset 是**可持久引用的源子资产**（如源文件里有名字、scene/prefab 要稳定引用的某个 mesh/material），它在工程资产记录里有**自己的持久 `AssetId`**（locator = `父 source + semanticSubassetKey`，**不用**输出文件名）。
  - 否则（subasset 只是 cook 期的产物切分），subasset key **只进 `ArtifactId`**，不产生持久 `AssetId`。
- **`ArtifactId` = cook 产物身份**（本计划引入的概念，与 `AssetId` 解耦）：由结构化字节输入 `sourceAssetId + sourceContentHash + importerProfile + subassetKey + platform/format` 确定性派生（不用分隔符拼字符串）。换了导入设置/内容/平台 → `ArtifactId` 变；但同一 source 的 `AssetId` 不变。
- **`latestOutputPath` 永远只是 mutable metadata**，绝不参与任何 identity key（IG-001/020）。路径、输出文件名、记录下标都不是身份（IG-002/033）。
- 跨磁盘/编辑器/工程边界只允许 GUID 类持久 ID；运行期句柄（`EntityHandle`/`ResourceHandle`/RHI handle）永不落盘、不作稳定身份（IG-003/019）。
- **确定性的适用对象是 `ArtifactId`（可复现烘焙），不是 `AssetId`**：`ArtifactId` 同一输入 → 同一 ID（跨机器可复现）；`AssetId` 是持久化复用、不是内容派生（IG-057/021）。随机 v4 仅限 (a) source 记录首次铸 ID、(b) 临时/编辑器会话身份，集中到 allowlist。
- **`AssetId` 与 `ArtifactId` 必须是强类型，编译期不可互换**（不得双双 `= Guid`）。
- 参见 `docs/standards/stable-guid-identity.md`、`docs/engineering/project-coding-overrides.md` (OVR-000)。

### S3 内存安全（memory safety）
- 所有分配器的 size/offset 运算用**checked arithmetic**，溢出在分配/写入前拒绝（IG-062）。
- 每个分配器**显式声明线程契约**（单线程独占 or 内部同步），不留"有的锁有的不锁"的不一致（IG-063）。
- CI 必须有 ASan+UBSan（+ TSan 变体）任务，触及 memory/resource/io 的 PR 必跑（IG-068）。

### S4 并发（concurrency）
- 每个公共类型/子系统**要么内部线程安全，要么用断言强制单线程归属**。"注释说不安全"但无强制 = 不合规（IG-060/067）。
- 异步/流式特性**不得假设**下层有它没声明的线程安全。

### S5 错误策略（error policy）
- 可失败操作返回 `Result<T>`；**不得用 bool/nullptr 表示错误**，不得静默吞掉 `Result`（IG-023/030/032）。
- 每层明确 Fatal / Result 边界；分配器 OOM 与 GPU OOM 的策略要可解释、成体系（IG-016/041）。
- 参见 `docs/standards/result-error-handling.md`。

### S6 验证（verification）
- 测试断言的是**契约**（确定的产出 / 确定的错误），不是"没崩"（IG-035）。
- 高风险测试打 risk label（`contract` / `golden` / `migration` / `persistence` / `asset-identity` / `memory-safety` / `concurrency`），CI 与本地可按域定向跑（IG-053）。
- 文件系统测试统一用 `tests/shared/temp_dir.h`，禁止 `std::rand()` 拼临时路径（IG-039）。

### S7 GPU 对象生命周期（GPU lifetime）
- **常规运行期销毁 GPU 对象必须走 retirement 队列**（等 in-flight 命令缓冲对应的 fence signal 后再 destroy）。`DestroyBuffer/DestroyTexture/DestroySampler` 的**直接调用仅限**两种场景：shutdown `WaitIdle()` 之后，或明确证明 idle 的 debug/测试路径（IG-025）。
- **缓存淘汰（eviction）是 retirement 的下游**：在最小 retirement 队列存在之前，**任何缓存都不许为了 eviction 直接调用 RHI destroy**——否则会销毁仍在飞的 GPU 对象（use-after-free / validation 错误）。无 retirement 时缓存只能做"统计 + 预算告警"，不能 evict（IG-061）。
- 这条 retirement 队列**不需要** timeline 信号量；用现有 per-frame fence 即可实现最小版本。

---

## 2. 阶段计划（Waves）

每个 wave：**目标 → 范围(IG) → 改动 → 验收 → 锁定门禁 → 退出条件**。强烈建议每 wave 一个独立分支/PR，便于回滚。

> **每个 Wave 的 file:line 级可执行拆解见 [`foundation-batches/`](foundation-batches/README.md)**（Batch 0/1/2/3/3b/4）。本节是概览与顺序；具体改哪一行、改成什么、配什么测试，去对应 batch 文档。

> 本仓库构建/测试入口（与 tech-debt-plan 一致）：
> `\.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`
> `\.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure -L unit`
> 跨编译器/Linux 侧：普通 GCC/Clang 用 `.\tools\run_wsl_linux_verification.ps1 -Compiler both`；sanitizer 用 Batch 0 扩展后的 `.\tools\run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer asan-ubsan|tsan` 或 CI 等价 job。

> **门禁会"红"的不是预期失败，而是契约违反。** 不要设"当前代码注定挂、但已 required"的门禁——那种门禁让本轮 PR 无法单独合并。规则：**新加的 required gate 必须在它合并的那个 PR 里就是绿的**。所以 sanitizer 的 required 状态和"修好它要抓的 bug"必须同一批落地（见 Wave 0/1）。

### Wave 0 — 验证基础设施落地（non-blocking 先行，最高杠杆）
**类别 HARDEN｜范围 IG-068 / IG-069 / IG-053 / IG-039｜先做这一个，让后续所有 wave 的门禁有处可落。本 wave 不把任何 sanitizer 设为 required。**

- 改动：
  1. 新增 sanitizer CMake 预设（Linux clang）：`asan-ubsan`（`-fsanitize=address,undefined -fno-sanitize-recover=all`）与 `tsan`（`-fsanitize=thread`）。Windows 侧保持现有 nmake/clangcl 预设不变。
  2. 扩展 `tools/run_wsl_linux_verification.ps1`，增加显式 sanitizer 选择（如 `-Sanitizer asan-ubsan|tsan|none`），让本地 WSL 命令能真正跑新增 preset，而不是仍跑普通 `linux-clang`。
  3. CI 新增 **ASan+UBSan** 与 **TSan** 两个独立 job，但**先全部 non-blocking（`continue-on-error`）**。分 job 是为了 Wave 1 只翻 ASan+UBSan，Wave 3 只翻 TSan。运行集合用精确命令，避免被弱执行者跑成全量 GPU：
     ```powershell
     ctest --preset <san-preset> -L unit --output-on-failure
     ctest --preset <san-preset> -L integration -LE "gpu|window|vulkan" --output-on-failure
     ```
     （GPU/window/vulkan 集成测试也带 `integration` label，必须用 `-LE "gpu|window|vulkan"` 排除，与现有 `ci.yml` 一致。）
  4. 引入 risk label 体系（S6），先给 persistence / asset-identity / serialization / memory 相关测试打标。
  5. 统一 `temp_dir.h`，清掉 `std::rand()` 临时路径（IG-039）。
  6. （可选、non-blocking）coverage 预设 + 高风险模块报告；fuzz 目标骨架（`binary_reader` / 场景加载 / manifest-json / 路径规范化）留待 Wave 2 末尾接入。
- 验收：sanitizer job 能在 CI 跑起来并产出报告（此时**可能是红的——没关系，它是 non-blocking**，正好暴露 Wave 1 要修的目标）；label 可定向筛选；无 `std::rand()` 临时路径。
- 锁定门禁：本 wave 只交付"能跑"的 non-blocking job；**不**设 required（required 在 Wave 1/3 才落）。
- 退出：CI 能在 ASan/UBSan/TSan 下跑非 GPU 测试集；本 PR 自身全绿（因为 sanitizer non-blocking）。

### Wave 1 — 内存安全门禁（真 bug + 把 ASan/UBSan 转 required，一批落地）
**类别 FIX｜范围 IG-062 / IG-063｜本 wave 结束时 ASan/UBSan 从 non-blocking 转 required。**

- 改动：
  1. `pool_allocator.cpp:26` 的 `blockStride_ * maxBlocks`、`linear_allocator.cpp:22` 的 `alignedOffset + size + guard` 改为 checked arithmetic（溢出即拒绝/Fatal，**在写入/分配前**）。审一遍其余分配器 size/offset 运算。
  2. 给 `PoolAllocator` / `LinearAllocator` 头部写明线程契约；按选择补内部同步或线程归属断言（与 `DefaultAllocator` 的 mutex 策略对齐口径）。
  3. 新增近 `SIZE_MAX` 入参的 `memory-safety` 用例；确认 ASan/UBSan 下 memory 测试全绿后，**把 ASan+UBSan job 从 `continue-on-error` 转为 required**（触及 memory/resource/io 的 PR 必跑）。
- 验收：溢出用例在修复后干净失败（拒绝）而非越界；ASan/UBSan 下 memory 模块零报错。
- 锁定门禁：`memory-safety` 用例 + **已 required 的 ASan/UBSan job**。
- 退出：ASan/UBSan required 且本 PR 绿。（TSan 仍 non-blocking，留待 Wave 3。）

### Wave 2 — 身份地基（趁数据少，最高长期收益）
**类别 FIX/HARDEN｜范围 IG-001 / IG-020 / IG-021 / IG-033 / IG-057 + IG-058 / IG-059（衔接 tech-debt A1/A2）**
**重点：不是"把现有 key 做成确定性"，而是先把身份契约改对，再确定性派生。**

- 改动：
  1. **身份契约重定（IG-001/020/021）**：按 S2 落地 `AssetId`（source/project 身份）与 `ArtifactId`（cook 产物身份）的分离。
     - 从 `EntryKey(...)`（`asset_database.cpp:266`）里**移除 `latestOutputPath`**，它降级为 mutable metadata。
     - source asset / 可持久引用的 source subasset 的 `AssetId` 权威在 `.ductmeta` sidecar：首次铸随机 v4 后持久化复用，随源文件移动/提交；**不从 path、content、profile、platform 或输出名派生**。
     - sidecar cook 产物身份不再依赖输出文件名/mesh layout（IG-020）；`ArtifactId` 由结构化输入 `sourceAssetId + sourceContentHash + importerProfile + semanticSubassetKey + platform/format` 确定性派生。
     - `importerProfile` / `sourceContentHash` / `platform` 不得进入 `AssetId` 输入；它们只影响 `ArtifactId`（IG-021）。
  2. **确定性范围（IG-057）**：`ArtifactId` 按 cook/import 产物 identity 确定性派生；`AssetId` 靠 `.ductmeta` 持久复用而稳定。随机 v4 仅限 source/subasset sidecar 首次铸 ID 与临时身份，并集中到 allowlist。
  3. **过渡格式（IG-027 方向，最小化）**：asset database 现 schema 视为过渡；本轮 bump schema，新 schema **不**向后双读旧的错误身份契约，旧格式**明确报错**即可（不造迁移引擎）。
  4. **字节序不变量（IG-058）**：`binary_writer` / `scene_serializer` 加 `static_assert(std::endian::native == std::endian::little)` + 文档写清（按 S1，不做双模式）。
  5. **type hash 防碰撞（IG-059）**：注册期检测两个不同类型名碰撞同一 64-bit hash → 硬错误；读取期用 on-disk 已存的 name 校验注册名一致。**name 已落盘，只是没被用来校验**——本轮是"用起来"，不改格式。
- 验收（必须锁住最终契约，不保留 v0）：
  - 同一 source asset **改 output path → `AssetId` 不变**。
  - **改 importer settings / 源内容 / platform → 只影响 `ArtifactId`，`AssetId` 不变**（注意：subasset key 不在此列——它要么决定某个源子资产自己的 `AssetId`，要么只进 `ArtifactId`，按 S2）。
  - 同一 fixture 重复导入（保留 `.ductmeta`）→ `AssetId` 相同；同一 cook 输入 → `ArtifactId` 完全相同（可复现）。
  - 合成 type-hash 碰撞触发硬错误；name/hash 不一致样本被拒。
- 锁定门禁：`asset-identity` / `persistence` label 用例 + 金样本回读；编译期断言。
- 退出：**删除 / 改写 `test_asset_database.cpp:70` 的 `TestDifferentOutputPathGetsDifferentIds`（IG-033）**——它锁定的是被废弃的错误契约；改成断言"output path 变化不 churn `AssetId`"。旧错误身份契约在代码与测试里都不再存在。

### Wave 3 — 资源与并发契约（GPU 缓存本轮只做统计/预算，不做 eviction）
**类别 HARDEN｜范围 IG-060 / IG-067 + IG-061（降级）｜本 wave 结束时 TSan 转 required。**

- 改动：
  1. `ResourceRegistry` 写明线程模型 + load-in-progress 状态（防同路径重入双计数）；按选择内部同步或单线程断言（IG-060）。
  2. VFS 读路径同步或线程归属断言，消除"注释说不安全但无强制"（IG-067）。
  3. **GPU 缓存（IG-061）本轮只做 memory accounting + budget 告警**——按 S7，没有 retirement 队列就**不许 eviction**（直接 destroy 在飞对象 = use-after-free）。真正的 bounded eviction **defer 到最小 retirement 队列（IG-025）落地之后**，单独成项。本轮交付：每类缓存的驻留计数 / 字节数统计 + 超预算日志告警。
- 验收：本 wave 选定 `ResourceRegistry` / VFS 为**单线程归属**标准，TSan 正向用例只跑合法单线程工作流并零报；跨线程访问用 debug 断言/死亡测试锁住，不写"并发零竞争"用例。缓存统计/告警可用；**无为 eviction 新增的直接 destroy**。已有的 shutdown direct destroy（如 `gpu_material_cache.cpp` / `gpu_texture_cache.cpp` 的 `DestroyAll`）允许保留，但必须限定在 `WaitIdle()`/idle invariant 下，或留给 Wave 3.5 retirement 收口（按 S7）。
- 锁定门禁：`concurrency` label 的 TSan 单线程契约用例 + 跨线程断言/死亡测试（修完并发契约后 **TSan 转 required**）；缓存"不直接 destroy"的断言/审查。
- 退出：TSan required 且本 PR 绿；缓存代码无为 eviction 而做的直接 RHI destroy。

### Wave 3.5（前置于真正 eviction）— 最小 GPU retirement 队列
**类别 FIX｜范围 IG-025（最小版）｜仅在需要 bounded eviction 前做。**

- 改动：引入用现有 per-frame fence 实现的 deferred-destruction 队列：常规 `Destroy*` 入队，等对应帧 fence signal 后真正 destroy；直接 destroy 收紧到 shutdown/idle 路径（按 S7）。
- 验收：no-idle teardown / in-flight 销毁场景下 validation 零报错。
- 退出：retirement API 就位后，IG-061 的 bounded eviction 才可作为后续项实施。

### Wave 4 — 渲染鲁棒性
**类别 FIX/HARDEN｜范围 IG-064 / IG-065 / IG-066**

- 改动：
  1. SUBOPTIMAL 当帧照常 present，重建延到帧边界；OUT_OF_DATE 才立即重建（IG-064）。
  2. present mode 兜底落到 FIFO（唯一保证项），IMMEDIATE/MAILBOX 仅在 advertised 时用（IG-065）。
  3. image count 与 frames-in-flight 显式对齐，按对齐结果分配 per-image / per-frame 同步原语（IG-066）。
- 验收：缺 IMMEDIATE 的 present-mode 列表选中 FIFO（单测）；GPU 预设集成测试出帧、validation 零报错。
- 锁定门禁：present-mode 单测 + 现有 GPU 集成测试 validation 零报错。
- 退出：上述测试全绿。

> 本计划除新增的 IG-057–IG-069 外，还**主动拉入了几条与地基契约强耦合的旧条目**：身份契约 IG-001/020/021/033（Wave 2，否则确定性身份会建在错误的 key 上）与最小 GPU retirement IG-025（Wave 3.5，否则缓存 eviction 不安全）。其余更高层架构 gap（frame graph 编译器、bindless、异步加载等功能性条目）**不在本"地基"计划内**，按 register 的 *Suggested Sweep Order* 在地基稳固后逐波推进。本计划只负责把**地基契约与防回退机制**钉死。

---

## 3. 与现有文档的关系

| 文档 | 角色 |
|---|---|
| `industrialization-gap-register.md` | **What**：缺口清单（含本轮新增 IG-057–IG-069）。 |
| `industrialization-foundation-plan.md`（本文） | **How + 顺序 + 门禁**：地基子集的可执行计划。 |
| `tech-debt-remediation-plan.md` | 先行的局部技术债清理（type hash 名稳定性 A1、CRC32 A2 等已完成项），本计划在其上衔接。 |
| `docs/standards/*` | 契约**规则**正文（GUID 身份、版本化格式、错误处理、分层、纯数据组件）。第 1 节标准引用它们。 |

---

## 4. 完成判据（Definition of Done）

- [ ] 各 wave 独立 PR 合并；每步按上方命令完成 build/test，代码 wave 至少 NMake build + unit 全绿。**新加的 required gate 在其合并 PR 里就是绿的**（无"预期红但 required"的门禁）。
- [ ] ASan+UBSan job 在 Wave 1 末转 required（memory/resource/io PR 必跑）；TSan job 在 Wave 3 末转 required；二者转 required 前为 non-blocking。
- [ ] 分配器 size/offset 全部 checked arithmetic；ASan/UBSan 下 memory 模块零报错。
- [ ] 身份契约：`latestOutputPath` 已移出 identity key；`AssetId`（source/project）与 `ArtifactId`（cook 产物）分离且强类型不可互换；`AssetId` 权威在 `.ductmeta`，移动/改名/改 output path/删 DB 保留 sidecar 都不变；同一 cook 输入的 `ArtifactId` 完全一致；随机 v4 仅限 sidecar 首次铸 ID 与临时身份 allowlist。
- [ ] **IG-033 的 `TestDifferentOutputPathGetsDifferentIds` 已删除/改写**，不再锁定被废弃的 output-path 身份契约。
- [ ] 持久化格式有 `static_assert` 小端不变量 + 金样本；type hash 注册期防碰撞、读取期校验 name；旧错误 schema 明确报错（不双读）。
- [ ] `ResourceRegistry` / VFS 有明确并发契约且有强制（同步或断言）。
- [ ] GPU 缓存本轮只做统计/预算告警，**无为 eviction 而做的直接 RHI destroy**；bounded eviction 仅在最小 retirement 队列（IG-025，Wave 3.5）落地后实施。
- [ ] 渲染：SUBOPTIMAL 不再误重建；present 兜底为 FIFO；image count 与 frames-in-flight 对齐。
- [ ] register 中 IG-057–IG-069 每条的 `Locking gate` 都有对应的已落地门禁。
- [ ] 高风险测试均带 risk label；文件系统测试统一 `temp_dir.h`。

---

## 5. 明确"本轮不做"（DEFER）

- Frame Graph 真正的图编译器（自动 barrier / aliasing / pass 剔除）——IG-011/029。
- 异步/流式资源加载、热重载、GC——本计划只钉**并发契约**，不实现异步本身。
- Bindless / 描述符池增长 / 多池——IG-012/045。
- GPU 上传 staging ring（替换立即同步 copy）——IG-013。
- Timeline 信号量、GPU allocator/VMA、内存域预算系统——IG-008/009/040。（Wave 3.5 的最小 retirement 队列用现有 per-frame fence，**不**等同 timeline 信号量。）
- GPU 缓存真正的 bounded eviction（IG-061 完整版）——defer 到 Wave 3.5 最小 retirement 队列之后；本轮只做统计/预算告警。
- 完整迁移框架（migration hooks）——IG-027/031；本轮只立"版本 bump + 金样本 + 明确拒绝旧格式"的规则，不造迁移引擎，不做双读兼容。
- 构建分区 / install-export 打包——IG-056。

> 这些是**功能**，不是"地基坑"。本计划只保证它们在文档里被诚实标注为未来方向，并保证地基不会逼着将来返工。
