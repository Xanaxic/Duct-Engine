# Batch N0+N1 — Network Foundation Contract & Codec Spec

> 类型:可执行 batch-spec(设计 + 契约)。落点遵循 `docs/README.md` 决策树第 5 条(plans/)。
> 命名沿用 B-系列承重契约批次族;N = Network。
> 本 spec 是 networking 的**地基切片**,不是 networking 功能。读之前先读 `AGENTS.md`、
> `docs/architecture/CODEBASE_REALITY.md`、`docs/architecture/05-infrastructure/26-networking.md`。

---

## 0. 一句话目标

锁住 networking 在**地基层真正依赖、且今天可建可测**的 seam——只依赖 `duct_core`、能独立
构建测试、不碰任何幽灵模块(physics / gameplay / scene-renderer / application)。产出:协议/身份
类型、独立 wire codec、loopback transport、一个 core 复制资格位,以及一份显式 deferral 契约,
防止后续 agent 把未定义的高层语义"走近似"塞进地基。

本批次**不是**多人联机功能。它是"先把契约钉死,让未来加 networking / physics / gameplay 时,
agent 无法把低层地基逼进死角"的 preserve-and-harden 动作。

---

## 1. 背景:为什么是现在,为什么只做这么多

`docs/architecture/05-infrastructure/26-networking.md` 是一份 ~1300 行的 L12 设计,但
`status: planned`、`cmake_targets: []`——`engine/` 下 0 行代码。它在金字塔最顶层,纸面
`depends_on: [ecs, serialization]`,但正文实际要求:服务器权威 tick 模拟、ECS 驱动的 entity
replication、physics rollback(lag comp)、确定性 movement 上的 client prediction、空间查询上的
interest management。这些要么是 v0、要么是 0 行幽灵。

**直接照 26-networking.md 实现 = 撞上 CODEBASE_REALITY §5 警告的"plan 依赖幽灵 → 半路卡死"陷阱。**

但地基层真正的承重 seam,经核对真实代码,已锁好或已有可复用 primitive(下表证据均来自当前代码,
非设计文档)。**注意区分"primitive/seam 存在"与"networking 消费者存在"——后者一律是 N2+ 未来:**

| networking 地基依赖 | 真实状态 | 证据 |
|---|---|---|
| 线上实体身份不能用 runtime id | ✅ 已立契约 | `engine/ecs/scheduler_type_id.h:6-21` 明令禁止 runtime id 持久化/上 wire |
| 身份用稳定 id | ✅ 一等反射类型 | `engine/core/reflection/type_registry.h:41` `PropertyType::SceneEntityId` |
| 固定步长时间 primitive | 🟡 app 侧 seam 在,网络 tick 是未来消费者 | `engine/application/game_loop.cpp:88-95` 有 FixedStepAccumulator + GameClock,但注释自陈 dt-consuming simulation systems **尚不存在**;authoritative **network** tick 是 N2+ 消费者,本批不建 |
| 系统排序 primitive | 🟡 ECS-local DAG 在,replication phase 是未来消费者 | `engine/ecs/scheduler.h:20-26` 是 ECS-local 5-stage DAG + 冲突检测,**不是** network send phase;replication 收集→发送排序是 N2+ 消费者,本批不建 |
| 哪些属性参与复制 | 🟡 机制在,资格位缺 | `type_registry.h:45-55` PropertyHints 是 uint32,只用了 8 位 |
| delta 压缩(只发变化) | ❌ 无 change tracking | —— |

结论:`scheduler_type_id` 的身份契约 + `SceneEntityId` 已锁死(✅);时间/排序只有**通用 primitive**,
其 networking 消费者全是未来(🟡,不在本批);唯一真正"开着"且今天可锁的地基 seam,是**复制资格
如何声明**(资格位缺那行)。这就是本批要补的那一刀。delta/change-tracking(❌ 行)依赖"复制什么
gameplay 状态",那些组件不存在,现在做 = 猜测,**显式推迟**(见 §7)。

---

## 2. 范围

### 2.1 In scope (N0+N1)

- **N0 — 契约 + skeleton + 身份类型 + core 复制资格位**
  - 新建 `engine/networking/` + `duct_networking` target(layer 12, namespace `duct::networking`)。
  - 定义 wire-scoped runtime 身份类型(§4)。
  - core `PropertyHints` 增加**单个** `Replicated` 位(§5)。
  - 更新 26-networking.md front-matter + 正文 deferral 标注(§8)。
- **N1 — wire codec + loopback transport**
  - 独立 `PacketWriter` / `PacketReader`(不复用持久化 `BinaryWriter`)(§6)。
  - in-memory loopback transport(§6)。
  - golden-bytes / malformed / fuzz-seed / round-trip 测试(§9)。

### 2.2 Out of scope (显式推迟,写进契约见 §7)

RPC 系统、全套 replication、prediction / interpolation / reconciliation、interest management、
delta / ECS dirty tracking、dedicated server build、UDP / ENet / Steam / EOS transport、NAT 穿透、
加密、session / lobby / matchmaking、复制策略细分位(Interpolated / Predicted / Compressed /
OwnerOnly)。统一理由:坐在 physics / gameplay / prefab-spawn 幽灵上,现做空转且必被重写。

### 2.3 N2 预告(不在本批,单独 spec)

复制验证 pilot:用一个纯 POD component 做一次性 snapshot/diff 验证,确认反射元数据是否够支撑
复制。它**依赖本批 N0 的 `Replicated` 位先落地**,且是一次性可丢弃探针(带测试),不是 replication
系统的种子。本批不做。

---

## 3. 架构与依赖

- 新建目录 `engine/networking/`,target `duct_networking`(静态库,沿用引擎 static-lib 惯例),
  namespace `duct::networking`,architecture layer **12**。
- **依赖面收紧到只有 `duct_core`。** 不依赖 application / rendering / scene / scene_renderer /
  ecs / serialization。
  - 理由:N0 身份类型只是强类型 + 不变量;N1 codec 是独立字节序列化,不需要持久化反射;loopback
    transport 是 in-memory 队列。三者都只需要 core 的 `Result`、`StringId`、整数类型。
  - 26-networking.md front-matter 当前写 `depends_on: [ecs, serialization]`——按"front-matter 是
    当前现实的源头"原则(AGENTS.md archmap 节)改成 `[core]`。ecs / serialization 留到 N2+ 真消费时
    再加回。编辑器批次"把 planned scripting 移出 active depends_on"是同款先例。
- **反向依赖禁令(rule 2):** core 不得 include networking;networking 不得 include
  rendering / scene / application / editor。include boundary 加规则强制(§9)。

### 3.1 文件落点与命名

**源码 + 公开头(`duct_networking`):**

| 文件 | 内容 |
|---|---|
| `engine/networking/network_ids.h` | wire-scoped runtime 身份类型(§4) |
| `engine/networking/packet_writer.h/.cpp` | wire 编码器(§6) |
| `engine/networking/packet_reader.h/.cpp` | wire 解码器(§6) |
| `engine/networking/loopback_transport.h/.cpp` | in-memory transport(§6) |
| `engine/networking/networking.h` | 汇总公开头(self-contained, rule) |

**构建接入(漏掉则 target 不存在或假落地——必须显式落地,非 header-only):**

| 文件 | 改动 |
|---|---|
| `engine/networking/CMakeLists.txt` | **新建**。`add_library(duct_networking STATIC ...)`,仿 `engine/camera/CMakeLists.txt` 模板:`target_link_libraries(... PUBLIC duct_core)`(仅 core)、`cxx_std_20`、三配置 `DUCT_*` define、平台 define、`duct_set_target_warnings`、`duct_target_precompiled_headers`、`source_group` |
| `engine/CMakeLists.txt` | 在 `add_subdirectory(ui)` 后加 `add_subdirectory(networking)`(按层序排在末尾) |
| `tests/unit/networking/CMakeLists.txt` | **新建**。注册各测试 target,link `duct_networking` + 测试框架,挂 `unit` label |
| `tests/unit/CMakeLists.txt` | 加 `add_subdirectory(networking)` |

测试 target 命名与 label 沿用现有 `tests/unit/<module>/` 惯例(`duct_test_<name>`,label `unit`)。

命名遵循约定:文件 `snake_case`、类型 `PascalCase`、私有状态 `camelCase_`、常量 `kPascalCase`。

---

## 4. 身份类型(N0)—— wire-scoped,非 persistent

定义于 `engine/networking/network_ids.h`。全部是 runtime 强类型(不是裸 `uint32`,避免互相误用)。

**关键区分(此处比初版措辞更精确):身份不是"不准上 wire",而是"wire-scoped,非 persistent"。**
有的类型必须上 wire(收不到的序列号毫无意义),但没有任何一个能落盘或跨 session 当稳定身份。

| 类型 | 上 wire? | scope | 不变量 |
|---|---|---|---|
| `ConnectionId` | ❌ | 服务器进程本地 | peer 句柄,纯本地路由,永不进 packet 负载 |
| `PacketSequence` | ✅ | per-connection | 单调递增序列号,只在该 connection 内有效 |
| `ChannelId` | ✅ | per-protocol | 通道编号,协议协商范围内有效 |
| `NetworkTick` | ✅ | per-session | 权威 tick 计数,session 范围内有效 |
| `NetworkEntityId` | ✅ | per-session | 服务器分配,装在未来 SpawnPacket;通过服务器持有的 runtime map 与 `SceneEntityId` 和解,**永不替代**它 |

**统一铁律(写进头注释,精神同 `scheduler_type_id.h` 但规则不同):**

- 任何一个都**不准落盘 / 存档 / 当跨 session 稳定身份**。
- `NetworkEntityId` **不准替代** `SceneEntityId` / `AssetId`;两者通过服务器 runtime map 和解。
- 注意与 `scheduler_type_id.h` 的差异:scheduler runtime id **任何地方都不序列化**;network id
  **会**序列化到 wire(只是不到持久化存储)。所以头注释与 scheduler 精神一致(定义"是什么、不是
  什么"),但**规则本身不同**——不可照抄"绝不序列化"那句。

本批只定义类型 + 不变量注释 + 编译期 distinctness(强类型不可隐式互转)。**不实现** connection 管理、
握手、ack、序列号生成逻辑——那些属未来批次。

---

## 5. 复制资格位(N0)—— core 只加一个 `Replicated`

这是本批唯一改动 `engine/core/` 的地方,也是本设计与初版/外部计划唯一的实质分歧点,经评审收敛。

### 5.1 落点:core `PropertyHints`,顺已确立惯例

`engine/core/reflection/type_registry.h:45-55` 的 `PropertyHints` 是 `uint32`,当前只用了 8 位
(`ReadOnly`/`Hidden`/`Transient`/`Range`/`Color`/`FilePick`/`AssetRef`/`Category`)。其中
`Color`/`FilePick` 是编辑器(L11)语义、`AssetRef` 是资源(L4)语义、`Transient` 是序列化(L3)语义。
**core 自身从不解释这些位,只存 opaque bit,由对应高层去读。** 这是已确立的惯例:core 反射当
"跨层注解袋",不构成反向依赖(core 不 include 任何高层)。

`Replicated` 顺这条惯例加 `1 << 8`,与现状完全一致。

### 5.2 只加 `Replicated`,不加策略位

新增**单个**位:

```cpp
Replicated = 1 << 8,  // 该 reflected property 有资格进入 replication schema。
                      // core 永不解释此位(同 AssetRef/Color);未来 networking 层读取。
```

**显式不加** `Interpolated` / `Predicted` / `OwnerOnly` / `Compressed`。理由(这是反 shortcut 的核心):

- 已用的 8 个位全是**无参数二元事实**(只读吗?隐藏吗?瞬态吗?)。`Replicated` 也是这种事实
  ("有资格进 replication schema"——二元、无参,和 `Transient` 同构),所以它**适配** PropertyHints。
- 但 `Interpolated`(要插值模式)、`Predicted`(要 reconciliation 阈值)、`Compressed`(要量化范围/
  精度)、`OwnerOnly`(要 owner resolver)都是**带参数的策略**。今天做成裸 bool 位 = 设了但欠定义、
  无人消费的谎,正是 AGENTS.md rule 4 禁止的"magic constant / 临时约定当最终设计"的软版本。
- 长期正确做法:core `Replicated` 只表达**静态复制资格**;策略细分留给未来 networking 层的
  `ReplicationPropertyPolicy`(插值/预测/压缩/owner 可见性)。**这条推迟本身写进契约**(§7),
  防止后续 agent 把策略位塞回 core 当扁平位。

### 5.3 为什么"真加位"而非"纯文档预留"

N2 复制验证 pilot 需要能在注册点真标注 `Replicated` 并读回。若本批只在文档里预留、不加真位,
会逼 N2 要么自己加位(范围外溢、违背"一类改动一个家")、要么硬编码组件列表(被 §7 明令禁止的
近似)。所以加这一个真位,是让 N2 能在契约内进行的最小必要落地。

### 5.4 锁死的复制集推导规则(进 26-networking.md 正文 + §7 register)

> 复制集**必须**从反射元数据(`Replicated` 位)+ 未来 networking policy 推导。
> **禁止**:硬编码组件列表、另造 `bool networked` 字段、用 runtime id 或裸 handle 当 wire 身份、
> 把策略语义(插值/预测/压缩)塞进 core PropertyHints。

---

## 6. Wire Codec + Loopback Transport(N1)

### 6.1 `PacketWriter` / `PacketReader` —— 独立 wire codec

**不复用持久化 `BinaryWriter` / `BinaryReader`。** 理由:wire protocol 与 persistent format 的演进
约束根本不同——持久化要长期向后兼容 + 迁移 reader;wire 格式按 protocol version 协商、可整体跳版。
混用会让一方的兼容约束污染另一方。这是经典错误,显式避免。

`PacketWriter`(写入端):

- **字节序:** 固定小端(跨平台确定性,不随主机字节序漂移)。多字节整数显式按小端拆字节,
  不 `memcpy` 主机表示。
- **float 表示:** `WriteF32`/`WriteF64` 用 `std::bit_cast<uint32/uint64>` 取 IEEE-754 位模式,
  再按小端写。**禁止**直接 `memcpy` float(避免主机浮点表示/字节序假设)。
- **长度上限:** `kMaxPacketBytes = 1400`(单 packet 字节上限,贴近常见 UDP MTU 安全值,wire
  契约硬常量)。写入使总长超过它返回 `Result::Err`(非 silent grow)。
- **blob:** `WriteBlob(span)` 写 **`uint32` 小端长度前缀** + 原始字节。长度前缀宽度固定 4 字节,
  不变。
- **原始写入集:** `WriteU8/U16/U32/U64`、`WriteI8/I16/I32/I64`、`WriteF32/F64`、
  `WriteBytes(span)`(无前缀,定长)、`WriteBlob(span)`(带前缀)。**不做**反射驱动对象序列化
  (那要 serialization 依赖,范围外)。

`PacketReader`(读取端):

- **事务性读(fuzz 安全关键):** 每次读取先 bounds check;剩余字节不足 → 返回
  `Result::Err(InvalidData)` **且 cursor 不前进**(读失败后状态不变,可安全终止)。绝不读越界、
  绝不 silent truncate / 补零。
- 对称解码:小端整数、`bit_cast` 还原 float、`ReadBlob` 先读 `uint32` 长度再校验"长度 ≤ 剩余"
  再取字节,长度越界 → 显式 `Err`。
- malformed packet(长度前缀超过剩余、blob 越界等)一律显式 `Err`,不 warn-and-continue。

### 6.2 `LoopbackTransport` —— in-memory only

**接口钉死(不留"或等价 API"的临场猜测空间):**

```cpp
// payload 入队时复制;ReceivedPacket 拥有自己的字节,生命周期独立于调用方 span。
struct ReceivedPacket {
    ConnectionId from;          // 本地路由元数据,不来自 wire payload
    ChannelId    channel;
    std::vector<std::byte> bytes;
};

auto Send(ConnectionId to, ChannelId channel, std::span<const std::byte> payload)
    -> Result<void>;            // 入队时复制 payload;调用方 span 之后可失效
auto Poll() -> Result<std::optional<ReceivedPacket>>;
```

**合同要点:**

- **所有权:** `Send` 入队时**复制** `payload` 字节(调用方 span 之后可失效);`ReceivedPacket`
  拥有 `std::vector<std::byte>`,移动给调用方。无跨边界裸指针/借用。
- **空队列语义(关键):** 空队列是**正常状态**,不是错误。`Poll()` 返回 `Ok(std::nullopt)`;有数据
  返回 `Ok(ReceivedPacket)`;只有真实失败(若有)才 `Err`。**禁止**用 `Err` 表达"暂无数据"。
- **`ConnectionId` 定位:** 本地路由元数据,标识 peer。**不进 packet payload、不上 wire**(见 §4)。
- **方向语义(本批 = 单端点 echo transport):** 单队列 loopback。`Send(to=X, ...)` 入队后,
  `Poll()` 返回的 `ReceivedPacket::from == X`(echo 回同一 endpoint id)。**本批不做**多端点路由 /
  `LoopbackPair`(A 端 `Send(to=B)` → B 端 `Poll()` 得 `from=A`)——那是未来真实 transport 的形状,
  范围外。单端点 echo 已足以验证 codec + transport 接口契约。
- 实现:进程内队列。**不接任何真实 socket**(UDP/ENet/Steam 全部范围外)。目的:让 codec +
  transport 的接口契约和测试先成立,不被 socket / 网络栈细节污染。未来真实 transport 实现同一接口。
- **背压:** 队列有容量上限 `kLoopbackQueueCapacity`;满时 `Send` 返回显式 `Err`(背压可见),
  非无界增长、非 silent drop。

### 6.3 错误处理总则(rule 3)

所有可失败操作返回 `Result<T>` / `Result<void>`。无 silent fallback。malformed / 越界 / 溢出 /
队列满全部映射到显式 `ErrorCode`,带描述性 message。

---

## 7. Deferral 契约(反 shortcut register)

本节本身是契约。它存在的目的:把"现在不做、以后才做"显式钉死,让后续 agent 无法以"顺手补上"
为名把未定义的高层语义走近似塞进地基。每条都给出**禁止的近似**和**正确的未来路径**。

| 推迟项 | 禁止的 shortcut | 正确未来路径 |
|---|---|---|
| 复制策略(插值/预测/压缩/owner 可见性) | 在 core PropertyHints 加 `Interpolated`/`Predicted`/`Compressed`/`OwnerOnly` 裸位 | networking 层 `ReplicationPropertyPolicy`,带模式/阈值/范围参数 |
| 复制集选择 | 硬编码组件列表、`bool networked` 字段 | 从反射 `Replicated` 位 + policy 推导 |
| wire 实体身份 | 用 runtime `EntityHandle` / scheduler id / 路径 hash 上 wire | `NetworkEntityId` + 服务器 runtime map 和解到 `SceneEntityId` |
| delta / 变化检测 | 现在造一套 ECS dirty tracking | 等"复制什么 gameplay 状态"确定后,在 N2+ 设计 |
| 真实 transport | 现在接 UDP/ENet/Steam | 实现 loopback 同接口替换 |
| RPC / session / lobby / 加密 / interest / lag-comp / prediction | 任何骨架 | 各自独立后续 spec,依赖 physics/gameplay 先存在 |

**任一推迟项被某次改动"顺手"实现 = 触发 §11 hard-stop 报告,停止并上报,不得继续写。**

---

## 8. 文档与 archmap 改动

- 更新 `docs/architecture/05-infrastructure/26-networking.md`:
  - front-matter:`status` 由 `planned` 改为 **`v0`**(archmap `status` 是自由字符串,仓库约定取值
    `planned`/`v0`/`v1`;本批落地 skeleton + 契约 + codec,正是 `v0`)。`cmake_targets: []` →
    `[duct_networking]`。
  - **依赖拆分(用真实 front-matter 字段,不是直接丢弃)**:active `depends_on: [ecs, serialization]`
    → `depends_on: [core]`;把 `ecs` / `serialization` 移入 `depends_on_planned: [ecs, serialization]`
    (archmap `model.py` 有此独立字段,表达"未来才连的依赖")。这样既反映 N0+N1 只依赖 core 的现实,
    又诚实保留未来 N2+ 会连 ecs/serialization 的意图,不丢信息。
  - 正文:在每个高层功能段(RPC / replication / prediction / interest / lag-comp / session / 安全 /
    NAT / dedicated server)顶部加 **future / deferred 标注**,指向本 spec §7,防止正文被当成已实现契约。
- 不得手改生成产物(`MAP.md` / `architecture.json` / `module-registry.md`)当源;按 archmap 流程重生成。
- 走完整 archmap 流程(§10)。

---

## 9. 测试与门禁

**身份类型(N0):**

- 编译期 distinctness:`ConnectionId` 与 `NetworkEntityId` 等不可隐式互转(用 `static_assert` /
  类型 trait 测试或不可编译测试表达)。

**复制资格位(N0):**

- 注册一个带 `Replicated` 标注属性的测试组件,经 `TypeRegistry` 读回,确认该位存在且可查询。
- 确认 core 不解释该位(无行为依赖,仅存取)。

**Codec(N1):**

- **golden-bytes**:对固定输入,写出字节逐字节钉死(锁住小端 + 布局,防未来无意改 wire 格式)。
- round-trip:write→read 还原所有支持类型。
- **malformed**:截断 packet、长度前缀越界、blob 越界 → 全部显式 `Err`,无 silent truncate。
- **fuzz-seed 风格**:一批随机/边界字节喂给 `PacketReader`,断言永不越界读、永不 crash,只返回
  `Ok` 或 `Err`。
- 溢出:写超过 `kMaxPacketBytes` → `Err`。

**Loopback transport(N1):**

- round-trip:`Send` 的字节经 `Poll` 原样取回。
- 队列满 → `Send` 返回显式 `Err`(背压可见)。
- 空队列 `Poll` → 明确的"无数据"信号(非阻塞、非 silent)。

**Include boundary(`tools/check_include_boundaries.py` 加规则):**

- `engine/networking/**` 禁 include:`engine/rendering/` / `engine/scene/` / `engine/application/` /
  `engine/ui/editor_*` / `editor-app/**`。
- `engine/core/**` 禁 include `engine/networking/`(反向依赖禁令)。

---

## 10. 验证命令(完成前必跑,rule 7)

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
.\tools\run_wsl_linux_verification.ps1 -Compiler both
git diff --check
```

无法执行某命令时,写成 blocking caveat,不得写"应该没问题"。

---

## 11. Hard-stop 条件(遇到必须停止并上报,不得继续写)

- core `PropertyHints` 无法在不引入反向依赖的前提下加 `Replicated` 位。
- 身份类型无法在只依赖 `duct_core` 的前提下定义。
- wire codec 无法在不复用持久化 `BinaryWriter` 的前提下独立实现。
- §7 任一推迟项被发现必须在本批实现才能让本批编译/通过(说明前置缺失,应先补前置或停止)。
- 任一验证命令无法运行且无 CI 等价门禁。
- archmap front-matter 改动无法在不手改生成产物的前提下完成。

报告格式:

```md
## Blocking Gap Report
Batch: N0+N1
Gap:
Evidence:
Why current plan cannot proceed safely:
Files inspected:
Required foundation before retry:
Verification not run:
```
