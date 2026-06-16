---
id: networking
layer: 12
title: Networking
status: v0
group: infrastructure
cmake_targets: [duct_networking]
depends_on: [core]
depends_on_planned: [ecs, serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

> **实现状态（2026-06-16，batch N0+N1 + D/N2 pilot）。** 本文档大部分是**前瞻设计**，不是已实现契约。
> 当前 networking 代码（`engine/networking/`，`duct_networking`，仅依赖 `duct_core`）只落地了**地基切片**：
> wire-scoped 运行时身份类型、独立 wire codec（`PacketWriter`/`PacketReader`）、in-memory
> 单端点 loopback transport，以及 core 反射的 `PropertyHints::Replicated` 资格位。
> N2 replication pilot 已作为独立高层模块 `engine/replication/`（`duct_replication`，依赖
> `core + ecs + scene + networking`）落地；它不是 `duct_networking` 的反向依赖。
>
> | 本文档章节 | 状态 |
> |---|---|
> | 网络身份（identity 类型） | 🟡 v0：类型 + 不变量已落地；分配/和解逻辑未实现 |
> | 网络传输（codec + loopback） | 🟡 v0：codec + loopback 已落地；真实 socket（UDP/ENet/Steam）未实现 |
> | Replication / Delta / 快照 | 🟡 N2 pilot：`duct_replication` 已落地 reflection-driven snapshot + announce，经 loopback 验证身份重对账与 Transform host→client 同步；delta/session/prediction/interest management 仍 deferred |
> | RPC | 🔵 deferred — 后续独立 spec |
> | Interest Management | 🔵 deferred — 依赖 gameplay/physics/spatial query |
> | Lag Compensation | 🔵 deferred — 依赖 physics rollback / gameplay hit validation |
> | Client-Side Prediction / 和解 | 🔵 deferred — 依赖 deterministic movement/simulation contract |
> | Session / Lobby / Matchmaking | 🔵 deferred — 后续独立 spec |
> | NAT 穿透 | 🔵 deferred — 后续独立 spec |
> | Security / 加密 / Anti-Cheat | 🔵 deferred — 后续独立 spec |
> | Dedicated / Listen Server build | 🔵 deferred — 依赖 headless simulation/server lifecycle |
>
> 🔵 标记的章节是**未实现的设计意图**，依赖 physics/gameplay/prefab-spawn 等尚不存在的上层。
> 实现新功能前先按本表核对真实代码，不得把下面的 replication/RPC/session 等散文当作
> N0+N1 或 D/N2 已实现契约。

# L12: Networking

## 职责

提供多人联机能力。**不强制所有项目使用网络**——通过条件编译和模块化设计，单机项目可完全剔除网络模块。

网络层负责：
- 客户端-服务器连接管理与会话生命周期
- Entity 状态复制（Replication）— 服务器权威，客户端插值/预测
- 远程过程调用（RPC）— 双向、多播、可靠/不可靠
- 兴趣管理（Interest Management）— 空间/队伍/自定义过滤器决定复制范围
- 延迟补偿（Lag Compensation）— 服务器端回滚验证客户端射击
- 客户端预测与和解 — 本地玩家即时响应，服务器后验证
- 带宽管理 — 优先级调度、Delta 压缩、快照量化
- 网络 Profiler — 连接统计、实体复制统计、Tracy 集成
- NAT 穿透 — STUN/TURN 集成，平台 SDK 中继
- 安全性 — 服务器权威验证、速率限制、加密、反作弊集成点

## 依赖

- `04-ecs.md` — Entity 网络复制
- `14-serialization.md` — 网络序列化（二进制）
- `02-core-foundation.md` — Threading

---

## 网络拓扑架构

### 三种运行模式

| 架构 | 说明 | 适合 |
|------|------|------|
| **Dedicated Server（推荐）** | 权威服务器，客户端为哑终端 | 竞技/在线游戏 |
| Listen Server | Host 同时是玩家 | 合作/P2P |
| P2P（通过 Steam/Epic） | 玩家直接互联 | 小规模合作 |

**推荐主攻 Dedicated Server 模式**，兼容 Listen Server。

### Dedicated Server 架构详解

Dedicated Server 是无渲染的权威服务端进程。编译时通过 `DUCT_SERVER_BUILD` 宏剔除所有渲染、UI、音频代码，仅保留核心模拟逻辑。

```
Dedicated Server 特征:
  - 无窗口、无渲染后端（不链接 Vulkan/SDL3 视频子系统）
  - 完整物理模拟（Jolt Physics 服务端运行）
  - 完整 ECS World（包括 AI、寻路、Gameplay 逻辑）
  - 权威 Replication：服务器状态 = 真相
  - 命令行启动：./duct_server --map=m01 --port=7777 --max-players=64
  - 支持 Tick Rate 配置（默认 60Hz 模拟，可配置 30/60/120）
  - 后台服务模式（Linux systemd / Windows Service）

启动参数:
  --port <uint16>          监听端口（默认 7777）
  --max-players <uint32>   最大玩家数（默认 64）
  --map <string>           启动地图
  --game-mode <string>     游戏模式
  --public <bool>          是否对公网可见
  --tick-rate <uint32>     服务端 Tick 频率（默认 60）
  --log-level <string>     日志级别
  --headless               无控制台交互模式（systemd）
```

### Listen Server 架构

Listen Server 是 Host 客户端同时运行服务端模拟的模式。Host 拥有完整渲染和输入，其他客户端通过网络连接。

```
Listen Server 特征:
  - Host 客户端本地运行服务端逻辑（同一进程）
  - Host 的本地玩家通过内部通道交互（绕过网络层）
  - 其他客户端通过标准网络连接
  - 适合合作游戏、小型联机（2-4 人）
  - 缺点：Host 退出 → 游戏结束（需 Host Migration 支持）
```

### Client-Only 模式

```
Client-Only 特征:
  - 仅渲染 + 输入预测，无服务端逻辑
  - 不运行 Physics Simulation（仅插值显示）
  - 不运行 AI / Gameplay 逻辑（仅表现层）
  - 所有 RPC 发往服务器，无本地权威
```

---

## 核心概念

### 网络身份

```
每个 Entity 有:
  networkID: uint32（服务器分配的唯一 ID）
  ownerID: uint32（哪个客户端拥有该 Entity）
  authority: Server | Client | Shared
```

**Authority 详解**：

| Authority | 含义 | 示例 |
|-----------|------|------|
| `Server` | 服务器完全控制，客户端无写入权限 | NPC、道具、环境物体 |
| `Client` | 客户端拥有控制权，服务器验证 | 本地玩家角色 |
| `Shared` | 客户端可修改，服务器仲裁 | 可交互物体（门、开关）|

**NetworkID 分配策略**：

```
服务器启动时 NetworkID 从 1 开始递增。
0 保留为无效 ID。
NetworkID 不回收——Entity 销毁后其 ID 永久废弃（避免 ABA 问题）。

客户端侧的 NetworkID 仅作为"镜像标识符"，
不用于权威查找——服务器始终是 NetworkID 的分配源。
```

### Replication（复制）

服务器将 Entity 状态同步到客户端。

```
同步策略:
  Static:      创建后不再变化（世界几何体）
  Dynamic:     持续变化（位置、血量）
  InitialOnly: 创建时同步一次，之后不再同步
  OwnerOnly:   仅同步给拥有者客户端
```

**复制流程（每帧）**：

```
1. [服务器] 收集所有标记为 Replicated 的 Component
2. [服务器] 对每个 Entity，计算哪些客户端在其 relevance 范围内（Interest Management）
3. [服务器] 按 priority 排序，在带宽预算内打包数据
4. [服务器] Delta 编码：对比上次同步状态，仅发送变化部分
5. [服务器] 发送到各客户端
6. [客户端] 接收数据包，解包 Dela
7. [客户端] 应用到本地 ECS World（插值 / 直接应用）
8. [客户端] 对本地玩家 Entity，检测预测误差 → 触发 Reconciliation
```

**Spawn / Despawn 处理**：

```
Spawn（实体创建）:
  - 服务器发送 SpawnPacket：
    { networkID, prefabID, initialComponents[], ownerID }
  - 客户端收到后：
    1. 实例化 Prefab → 创建本地 Entity
    2. 设置 NetworkID component
    3. 应用初始组件值
    4. 注册到 NetworkManager 的 entityMap[networkID] = localEntity

Despawn（实体销毁）:
  - 服务器发送 DespawnPacket：{ networkID }
  - 客户端收到后：
    1. 查找 entityMap[networkID]
    2. 销毁本地 Entity
    3. 从 entityMap 移除映射
```

### RPC（远程过程调用）

```
RPC 方向:
  ServerRPC:   客户端 → 服务器（请求攻击、拾取物品）
  ClientRPC:   服务器 → 客户端（播放特效、通知）
  MulticastRPC: 服务器 → 所有客户端（爆炸、全局事件）
```

**RPC 调用流程**：

```
ClientRPC 示例（服务器 → 单个客户端）:
  // C++ 调用侧
  rpcManager.SendClientRPC(targetClientID, "PlaySound", { soundID: 42, position: vec3(1,2,3) });

  // 网络层处理
  1. 查找 RPC 注册表：RPCNameRegistry["PlaySound"] → RPC_ID=0x0003
  2. 序列化参数：RPC_ID (2 bytes) + 参数列表（序列化后的二进制）
  3. 通过可靠通道发送（Reliable Unordered）
  4. 客户端收到：
     a. 反序列化 RPC_ID
     b. 查找回调：rpcHandlers[0x0003](clientID, payload)
     c. 执行：AudioSystem.PlaySound(soundID, position)

ServerRPC 示例（客户端 → 服务器）:
  // 客户端调用
  rpcManager.SendServerRPC("RequestAttack", { weaponSlot: 0, targetEntity: enemyID });

  // 服务器接收
  1. 反序列化 → 查找 RPC handler
  2. 验证：客户端是否拥有该武器？目标是否在攻击范围内？
  3. 若不合法 → 记录日志 + 忽略（可能作弊）
  4. 若合法 → 执行攻击逻辑 + 广播结果给相关客户端
```

**RPC 注册表**：

```
每个 RPC 在编译期注册到全局注册表：

DUCT_RPC_REGISTER(PlaySound, RPCType::ClientRPC, Reliability::Reliable)
    .Param<int>("soundID")
    .Param<vec3>("position");

DUCT_RPC_REGISTER(RequestAttack, RPCType::ServerRPC, Reliability::Reliable)
    .Param<int>("weaponSlot")
    .Param<EntityID>("targetEntity");
```

---

## Component 标记

```
Component NetworkReplicated:
  replicationStrategy: Static | Dynamic | InitialOnly | OwnerOnly
  relevanceDistance: float（超过此距离不同步）
  priority: int（带宽分配优先级）

Component NetworkOwned:
  owningConnection: uint32
```

### 属性同步标记

通过反射的 PropertyHint 标记哪些属性需要网络同步：

```
DUCT_REFLECT_BEGIN(Transform)
    DUCT_PROPERTY(position, ..., PropertyHint::Replicated)
    DUCT_PROPERTY(rotation, ..., PropertyHint::Replicated)
    DUCT_PROPERTY(scale, ..., PropertyHint::Replicated | PropertyHint::Interpolated)
DUCT_REFLECT_END()
```

**PropertyHint 网络相关标志**：

| 标志 | 含义 |
|------|------|
| `Replicated` | 此属性参与网络复制 |
| `Interpolated` | 客户端对此属性进行插值（平滑显示） |
| `Predicted` | 客户端可预测此属性（本地玩家输入驱动） |
| `InitialOnly` | 仅在实体 Spawn 时同步一次 |
| `OwnerOnly` | 仅同步给拥有者客户端 |
| `Compressed` | 对此属性应用量化压缩（如 float → uint16） |

---

## 同步模型

### Delta 压缩

```
不是每帧同步完整 Component：
  1. 记录上次同步的值
  2. 仅当值变化超过 threshold → 发送 Delta
  3. Delta = ComponentType.Hash + PropertyIndex + NewValue

阈值示例:
  position: 变化 > 0.01m → 同步
  rotation: 变化 > 0.5° → 同步
  health: 任何变化 → 同步
```

### 快照压缩技术

Delta 压缩之外，快照本身还需进一步压缩：

#### 量化（Quantization）

```
将 float 值量化到有限精度整数，大幅减少字节数：

示例：位置量化
  - 世界范围：-1000m ~ 1000m（2000m）
  - 精度：0.01m
  - 所需步数：2000 / 0.01 = 200,000
  - 编码：uint16（65535）不够 → uint32

  实际方案：
  - 相对于 Entity 的"锚点位置"编码
  - 锚点位置：每 10 秒全量同步一次（3 × float = 12 bytes）
  - Delta 同步：相对锚点的偏移，uint16 per axis（精度 0.001m，范围 ±32m）
  - 单次位置更新：2 × 3 = 6 bytes（vs 12 bytes 全 float）

旋转量化（Quaternion）:
  - 最大分量：2 bits（标记哪个分量最大）
  - 其余三个分量：各 10 bits 有符号整数
  - 总计：2 + 3 × 10 = 32 bits = 4 bytes（vs 4 × float = 16 bytes）
```

#### 熵编码（Entropy Coding）

```
对高频更新的属性，使用简单的行程编码或字典编码：

行程编码（Run-Length Encoding）:
  连续 N 帧位置不变 → 发送 "unchanged, count=N"（1 byte）

字典编码:
  常用属性组合 → 预定义字典条目
  如 "health=100" → ID=0x01（1 byte vs 5 bytes）
```

#### 优先级调度

```
每帧带宽预算:
  TotalBudget: 如 256KB/s（可配置）

分配策略:
  1. 按 priority 排序所有待复制 Entity
  2. 优先同步高 priority（玩家 > NPC > 道具）
  3. 跳过超出 relevanceDistance 的 Entity
  4. 剩余带宽分配给低优先

Priority 类别:
  1 (最高): 本地玩家角色（OwnerOnly 通道）
  2:       其他玩家角色
  3:       重要 NPC / Boss
  4:       普通 NPC / 移动物体
  5:       交互物体（门、开关、拾取物）
  6 (最低): 装饰性物体、远距离 Entity
```

### 插值 & 预测

| 技术 | 用途 |
|------|------|
| **插值（Interpolation）** | 客户端平滑显示其他玩家（延迟 100ms 插值窗口） |
| **外推（Extrapolation）** | 短暂失去同步时猜测位置 |
| **客户端预测（Client Prediction）** | 本地玩家立即响应输入，服务器后验证 |
| **和解（Reconciliation）** | 服务器纠错 → 客户端回滚重放 |

### 带宽管理

```
每帧带宽预算:
  TotalBudget: 如 256KB/s

分配策略:
  1. 按 priority 排序所有待复制 Entity
  2. 优先同步高 priority（玩家 > NPC > 道具）
  3. 跳过超出 relevanceDistance 的 Entity
  4. 剩余带宽分配给低优先
```

**带宽管理详细算法**：

```
Function AllocateBandwidth(replicableEntities, budgetBytes):
    // Phase 1: 收集并排序
    candidates = []
    for entity in replicableEntities:
        if not IsRelevant(entity, client):
            continue
        if HasDeltaSinceLastSync(entity, client):
            candidates.push(entity, entity.priority)

    sortByPriority(candidates)  // 低值 = 高优先级

    // Phase 2: 分配
    usedBytes = 0
    for entity in candidates:
        deltaSize = EstimateDeltaSize(entity, client)
        if usedBytes + deltaSize > budgetBytes:
            break  // 预算耗尽，跳过低优先级

        SendDelta(entity, client, deltaSize)
        usedBytes += deltaSize
        MarkSynced(entity, client)

    // Phase 3: 对超预算的 Entity 记录漏帧
    for entity in remaining:
        entity.skipCount++
        if entity.skipCount > maxSkipFrames:
            // 强制同步一次，即使超预算
            SendFullState(entity, client)
            entity.skipCount = 0
```

---

## Interest Management（兴趣管理）

**问题**：在大规模多人场景中（100+ 玩家、数千 NPC），将所有 Entity 状态同步给所有客户端既不现实也无必要。兴趣管理系统决定"哪个客户端需要知道哪些 Entity"。

### 空间兴趣（Spatial Interest）

基于距离的最基础过滤：

```
SpatialInterestConfig:
  maxRelevanceDistance: float = 200.0  // 超过此距离的 Entity 完全不同步
  priorityBands:
    - distance: 0-50m   → full replication (position, health, animation, inventory)
    - distance: 50-100m → partial replication (position only, low freq)
    - distance: 100-200m → minimal replication (position only, lowest freq)
    - distance: 200m+   → no replication
```

### 网格兴趣（Grid-Based Interest）

将世界划分为固定大小的空间哈希网格。每个客户端订阅其视野范围内的网格单元。

```
InterestGrid:
  cellSize: float = 50.0（每个 cell 50m × 50m）
  cellsPerClient: int = 9（3×3 网格）

  每帧更新:
    1. 计算客户端所在 cell：cellX = floor(pos.x / cellSize)
    2. 订阅 3×3 网格（客户端所在 cell + 周围 8 个 cell）
    3. 只有位于已订阅 cell 中的 Entity 才会被复制到该客户端

  优势:
    - O(1) 查询：直接查 hash map
    - 空间局部性好：只需更新移动中的 Entity 的 cell 归属
    - 可扩展到海量 Entity

  实现:
    InterestGrid:
      cells: HashMap<CellCoord, EntitySet>

      UpdateEntity(entity, oldPos, newPos):
          oldCell = GetCell(oldPos)
          newCell = GetCell(newPos)
          if oldCell != newCell:
              cells[oldCell].Remove(entity)
              cells[newCell].Add(entity)

      GetRelevantEntities(clientPos):
          result = Set<Entity>
          for cell in GetSubscribedCells(clientPos):
              result.Union(cells[cell])
          return result
```

### 队伍/阵营兴趣（Team/Faction-Based Interest）

基于游戏逻辑分组——队友总是相关，敌人仅近距离相关：

```
TeamInterestFilter:
  - 队友：始终完全同步（无论距离）
  - 敌人：仅在空间兴趣范围内同步（距离限制 + 视线检测）
  - 中立：空间兴趣 + 降低更新频率

FactionMask:
  每个 Entity 有一个 FactionMask（uint32，最多 32 个阵营）
  客户端有一个 TeamID
  比较逻辑：IsAlly(entity, client) = (entity.faction & client.teamMask) != 0
```

### 自定义兴趣过滤器

为特殊游戏机制提供可编程过滤：

```
IInterestFilter (接口):
    // 返回 true = 该 entity 应被复制到 client
    IsRelevant(entity: Entity, client: ClientID, world: World) → bool

  内置实现:
    SpatialInterestFilter       // 距离 + 视线
    TeamInterestFilter          // 队伍
    GridInterestFilter          // 空间哈希网格
    AlwaysRelevantFilter        // 全局实体（GameState、计时器）
    CompositeInterestFilter     // 组合多个过滤器的 AND/OR

  使用示例:
    interestManager.SetFilter(
        CompositeFilter::AllOf({
            SpatialInterestFilter(200.0),
            TeamInterestFilter(),
        })
    );
```

### 相关性对 RPC 的影响

```
MulticastRPC 不是真正发给"所有"客户端：
  - 服务器先确定哪些客户端对该 Entity "感兴趣"
  - 仅对相关客户端发送
  - "全局 RPC"（如游戏结束通知）→ 使用 AlwaysRelevantFilter

示例:
  // 爆炸：仅对 100m 内的玩家发送 VFX RPC
  rpcManager.SendMulticastRPC("PlayExplosionVFX", { position },
      SpatialFilter(explosionPosition, 100.0));
```

---

## Lag Compensation（延迟补偿）

**问题**：客户端 A（ping 80ms）射击客户端 B（ping 50ms）。A 看到的 B 位置是 80ms 前服务器发来的 + 插值延迟后的画面。直接做服务器端碰撞检测会因时间差而判定"未命中"——尽管在 A 的屏幕上看起来打中了。

**解决方案**：服务器回滚到"A 看到 B 的时刻"的物理状态，再判定命中。

### 回滚/重放机制

```
Server-Side Hit Registration:

1. A 发送射击 RPC → 服务器
   数据包：{ timestamp: A's_client_time, aimDirection, weaponID }

2. 服务器收到 RPC 时：
   a. 计算回滚时间：targetTime = serverTime - (RTT_A / 2) - interpolationDelay
   b. RTT_A = serverTime - clientTimestamp（或直接使用 ping 值）
   c. interpolationDelay = 固定值（如 100ms）或客户端报告的插值窗口

3. 服务器执行回滚：
   a. 保存当前物理世界快照
   b. 将物理世界倒回到 targetTime 时刻
      - 使用存储的历史物理状态（环形缓冲区，保留最近 500ms）
      - CollisionShape 位置回退
      - 仅回退相关 Entity（射击线范围内的 Entity）
   c. 在回退后的世界中做射线检测 / 碰撞检测
   d. 恢复物理世界到当前状态

4. 返回结果给客户端 A：
   - 命中：{ hit: true, targetEntity: B, damage: 35 }
   - 未命中：{ hit: false }
```

### 物理历史缓冲区

```
PhysicsHistoryBuffer:
  capacity: 500ms（以 60Hz 物理步进 = 30 个快照）
  snapshots: RingBuffer<PhysicsSnapshot, 32>

  PhysicsSnapshot:
    timestamp: float（服务器时间）
    transforms: HashMap<EntityID, TransformState>
      // 仅存储可移动/可被击中的 Entity
    collisionStates: HashMap<EntityID, CollisionState>

  RecordSnapshot(timestamp):
      for entity in dynamicPhysicsEntities:
          snapshots.push(entity.id, entity.transform, entity.collision)

  GetSnapshotAt(targetTime):
      // 二分查找最接近的快照
      index = binarySearch(snapshots, targetTime)
      return snapshots[index]
```

### 插值延迟权衡

```
InterpolationDelay 配置:

  高延迟（150ms）:
    + 更平滑的显示（更多缓冲帧）
    + 丢包时更稳定
    - 玩家看到的其他玩家位置比实际位置"老"

  低延迟（50ms）:
    + 看到的更接近真实位置
    - 丢包时可能卡顿
    - 需要更激进的预测

  默认推荐: 100ms（2 × avg ping 的安全值）

  LagCompensation 的 targetTime 会考虑这个延迟:
    targetTime = serverTime - (clientPing / 2) - interpDelay
```

---

## Client-Side Prediction（客户端预测）深度

### 输入预测架构

本地玩家的输入必须立即响应——不能等服务器往返（RTT 80ms+ 会导致明显的输入延迟）。

```
预测状态分离:

  Client-Side Entity 有三种状态副本:
    1. Predicted State（预测状态）
       - 本地输入驱动，立即更新
       - 每帧通过 Input History + 本地模拟生成
       - 显示给本地玩家

    2. Replicated State（复制状态）
       - 服务器发来的"权威"状态
       - 可能与 Predicted State 不同步
       - 用于比较和纠错

    3. Render State（渲染状态）
       - = Predicted State（对于本地玩家）
       - = Interpolated Replicated State（对于其他玩家）

  Entity Component 模式:
    struct PredictedMovement {
        vec3 predictedPosition;
        vec3 predictedVelocity;
        uint32 lastPredictedFrame;
    };

    struct ReplicatedMovement {
        vec3 authoritativePosition;
        vec3 authoritativeVelocity;
        uint32 authoritativeFrame;
    };
```

### 预测流程

```
每帧预测循环:

  客户端:
    1. 采样本地输入 → InputSnapshot { moveDir, lookDir, jump, sprint, frameID }
    2. InputSnapshot 存入 InputHistory（环形缓冲区，保留最近 256 帧）
    3. 用本地物理/移动系统推进 Predicted State
    4. 发送 InputSnapshot 到服务器
    5. 渲染 Predicted State

  服务器:
    1. 收到 InputSnapshot[frameID=42]
    2. 用服务器端物理/移动系统处理输入 → 得到权威位置
    3. 发送 Replicated State 回客户端：
       { frameID: 42, position: vec3, velocity: vec3 }

  客户端收到 Replicated State:
    1. 比较 Replicated State vs Predicted State[frameID=42]
    2. 若差异 < threshold → 平滑纠正（Lerp）
    3. 若差异 > threshold → 硬纠正（Snap）+ 回滚重放
```

### Reconciliation（和解）

当服务器权威状态与客户端预测差异过大时，需要纠错：

```
Reconciliation 流程:

  1. 收到服务器回复 { frameID: 42, serverPos, serverVel }

  2. 查找 InputHistory[42]:
     predictedPos = history[42].predictedPos
     error = |serverPos - predictedPos|

  3. 纠正策略:
     if error < smallThreshold (0.1m):
         // 微小误差，忽略（避免抖动）
         do nothing
     else if error < largeThreshold (1.0m):
         // 中等误差，平滑插值
         correctionVector = (serverPos - currentPredictedPos) * 0.2
         currentPredictedPos += correctionVector  // 每帧拉回 20%
     else:
         // 大误差，硬纠正 + 回滚重放
         SetState(serverPos, serverVel)
         ReplayInputs(fromFrame=43, toFrame=currentFrame)
         // 从 frameID=43 到当前帧，用正确初始状态重放所有输入

  ReplayInputs:
      // 从纠正后的状态开始，重新模拟到当前帧
      state = serverState
      for i in [43 .. currentFrame]:
          input = InputHistory[i]
          state = SimulateMovement(state, input)
      currentPredictedState = state
```

**误差阈值配置**：

| 阈值 | 默认值 | 含义 |
|------|--------|------|
| `ignoreThreshold` | 0.05m | 小于此值，忽略误差（减少抖动） |
| `smoothThreshold` | 1.0m | 小于此值，平滑拉回（Lerp 20%） |
| `snapThreshold` | 1.0m+ | 大于此值，硬纠正 + 回滚重放 |

### 预测实体类型

| 预测类型 | 适用 | 说明 |
|----------|------|------|
| **Full Prediction** | 本地玩家角色 | 输入预测 + 物理模拟 + 动画预测 |
| **Partial Prediction** | 本地玩家操控的载具 | 仅位置预测，无动画 |
| **No Prediction** | 其他玩家、NPC | 纯插值显示 |

---

## 网络传输

### 传输层选择

**ENet** 或 **自研基于 UDP** 的可靠/不可靠传输。

```
通道:
  Reliable Ordered:    状态更新（血量、物品）→ 确保到达且有序
  Unreliable:          位置更新 → 不重传，新数据覆盖旧数据
  Reliable Unordered:  事件（RPC）→ 确保到达但不保证顺序
```

### Reliability & Channels 详细配置

#### ENet Channel 配置

```
ENet 内置通道（channel）机制：
  - 每个 channel 是独立的发送/接收队列
  - channel 0-255（最多 256 个通道）
  - 通道数在连接建立时协商（不可动态增加）

Duct Engine 通道分配:
  Channel 0:  Reliable Ordered    — 关键状态（Health、Inventory、GameState）
  Channel 1:  Reliable Unordered  — RPC 调用
  Channel 2:  Unreliable Sequenced   — 位置/旋转（最新数据覆盖旧数据）
  Channel 3:  Unreliable          — 特效触发、瞬时事件
  Channel 4-7: Reserved           — 后续扩展（音频、动画、调试）

ENet packet flags:
  ENET_PACKET_FLAG_RELIABLE     → 可靠传输（ACK + 重传）
  ENET_PACKET_FLAG_UNSEQUENCED  → 不排序（Reliable Unordered）
  ENET_PACKET_FLAG_UNRELIABLE_FRAGMENT → 不可靠分片
  ENET_PACKET_FLAG_NO_ALLOCATE  → 零拷贝（外部管理内存）
  ENET_PACKET_FLAG_SENT         → 已发送标记（内部使用）
```

#### 可靠性选择指南

| 数据类型 | 通道 | 可靠性 | 理由 |
|----------|------|--------|------|
| Health、Ammo、Score | Channel 0 | Reliable Ordered | 必须准确，顺序重要 |
| Chat 消息 | Channel 0 | Reliable Ordered | 玩家期望消息有序 |
| ServerRPC（攻击、拾取） | Channel 1 | Reliable Unordered | 必须到达，并行操作不关心顺序 |
| ClientRPC（播放 VFX） | Channel 1 | Reliable Unordered | 特效触发必须到达 |
| Position、Rotation | Channel 2 | Unreliable Sequenced | 新数据覆盖旧数据，丢包无所谓 |
| Animation State | Channel 2 | Unreliable Sequenced | 以最新状态为准 |
| 瞬时特效（枪口火焰） | Channel 3 | Unreliable | 丢了就丢了，不是关键信息 |
| 音频事件 | Channel 3 | Unreliable | 瞬时可丢弃 |
| MulticastRPC（全局事件） | Channel 1 | Reliable Unordered | 全员需要收到 |

#### 通道数量与内存权衡

```
每个 Channel 的内存开销:
  - 发送队列：默认最多 64 个待 ACK 包
  - 接收队列：默认最多 64 个待处理包
  - 每包最大 ~1KB（可配置 MTU）
  - 每通道 ~128KB 最坏情况缓冲区

256 通道的最坏内存:
  256 × 128KB = 32MB per connection（不可接受）

Duct 使用 8 个通道:
  8 × 128KB = ~1MB per connection（可接受）
  实际使用远低于最坏情况
```

### 连接管理

```
NetworkManager:
  StartServer(port) → serverID
  ConnectToServer(ip, port) → clientID
  Disconnect()

Connection:
  state: Connecting | Connected | Disconnecting | Disconnected
  ping: float（RTT）
  packetLoss: float（丢包率）
  timeout: bool
```

**连接状态机**：

```
Client 侧:
  [Disconnected] → ConnectToServer() → [Connecting]
  [Connecting] → 收到 ENet connect 确认 → [Connected]
  [Connecting] → 超时 / 拒绝 → [Disconnected]
  [Connected] → Disconnect() / 超时 → [Disconnecting]
  [Disconnecting] → ENet disconnect 完成 → [Disconnected]

Server 侧:
  [Listening] → 收到入站连接 → Accept → [Connected]
  [Connected] → 超时 / Kick → [Disconnected]

超时配置:
  connectionTimeout: 5.0s       // 连接建立超时
  disconnectTimeout: 3.0s       // 断开确认超时
  heartbeatInterval: 1.0s       // 心跳间隔
  heartbeatTimeout: 5.0s        // 无心跳视为超时
```

**连接质量指标**：

```
ConnectionStats（每连接维护）:
  rtt: float                      // 当前 RTT（指数平滑）
  rttJitter: float                // RTT 抖动（标准差近似）
  packetLoss: float               // 丢包率（滑动窗口，最近 100 帧）
  bytesSentPerSec: float          // 发送带宽（滑动平均）
  bytesReceivedPerSec: float      // 接收带宽
  packetsQueued: int              // 发送队列积压量
  lastHeatbeatTime: float         // 上次心跳时间
  totalResends: uint32            // 总重传次数
```

---

## NAT Traversal（NAT 穿透）

### 穿透层次

```
直接连接:
  A ← → B                            // 双方都在公网，或有 UPnP 端口映射

STUN（Session Traversal Utilities for NAT）:
  A → STUN Server → B                // 发现公网 IP:Port，尝试直接穿透

TURN（Traversal Using Relays around NAT）:
  A → TURN Relay → B                 // 无法直接穿透时，中继转发

平台 SDK 封装:
  - Steamworks: ISteamNetworking（内置 STUN/TURN）
  - Epic Online Services (EOS): EOS_P2P（内置 NAT 穿透）
```

### 平台 SDK 集成

```
Steamworks 集成:
  // Steam Datagram Relay (SDR) — Steam 自动处理 NAT 穿透
  ISteamNetworkingMessages::SendMessageToUser(steamID, data, size, sendFlags);

  特性:
    - 自动 STUN/TURN
    - 全球中继网络
    - DDoS 防护
    - 端到端加密可选

EOS 集成:
  EOS_P2P_SendPacket(EOS_HP2P, socketID, data, size, channel, reliability);
  - 自动 NAT 穿透
  - 支持可靠/不可靠通道
```

### 穿透策略

```
ConnectionStrategy（优先级降序）:
  1. Direct Connection（尝试直连，包括 UPnP 端口映射）
  2. STUN Hole Punching（双方通过 STUN 发现公网地址，尝试打洞）
  3. Platform Relay（Steam SDR / EOS Relay）
  4. TURN Relay（最后的备用方案，成本最高）

  Fallback 时机:
    1. 直接连接 5 秒超时 → 尝试 STUN
    2. STUN 5 秒超时 → 使用平台中继
    3. 平台不可用 → 尝试 TURN
```

---

## Session Management（会话管理）

### 会话生命周期

```
Session 完整流程:

  1. Create Session（创建房间）
     - Host 调用 SessionManager::CreateSession(desc)
     - 本地启动 Listen Server 或分配 Dedicated Server
     - Session 状态: Lobby（等待玩家加入）

  2. Find Sessions（搜索房间）
     - 客户端调用 SessionManager::FindSessions(filters)
     - 返回可用 Session 列表
     - 支持的过滤：map、gameMode、maxPlayers、isPublic、pingLimit

  3. Join Session（加入房间）
     - 客户端调用 SessionManager::JoinSession(sessionID)
     - 建立到 Host/Server 的网络连接
     - 服务器确认加入 → 发送 World State
     - 客户端进入 Loading → Ready → Playing

  4. Leave Session（离开房间）
     - 客户端调用 SessionManager::LeaveSession()
     - 断开连接、清理 ECS 状态
     - 通知服务器移除该玩家

  5. Destroy Session（销毁房间）
     - Host 调用 SessionManager::DestroySession()
     - 所有客户端收到 Disconnect 通知
     - 服务器清理所有连接和状态
```

### Session 属性

```
GameSession:
  sessionID: string             // 唯一标识符（UUID）
  name: string                  // 房间名称
  maxPlayers: int               // 最大玩家数
  currentPlayers: int           // 当前玩家数
  map: string                   // 地图名称
  gameMode: string              // 游戏模式
  isPrivate: bool               // 公开/私有
  isJoinable: bool              // 是否允许新玩家加入
  hostPlayerID: PlayerID        // Host 玩家 ID
  pingToHost: float             // 客户端到 Host 的延迟（查询结果中）
  serverRegion: string          // 服务器区域（如 "us-east", "eu-west"）
  customData: HashMap<string, string>  // 自定义键值对（mod 信息等）
```

### 匹配系统集成点

```
接口抽象 — 平台无关的匹配接口:

  IMatchmakingProvider:
    CreateSession(desc) → Result<Session>
    FindSessions(filters) → Result<Session[]>
    JoinSession(sessionID) → Result<ConnectionInfo>
    LeaveSession() → Result<void>
    DestroySession() → Result<void>

  实现:
    - SteamMatchmakingProvider（Steamworks）
    - EOSMatchmakingProvider（Epic Online Services）
    - LocalMatchmakingProvider（自建 HTTP API / LAN 发现）
    - NullMatchmakingProvider（单机/开发模式）

  LAN 发现（本地网络）:
    - UDP 广播（端口 7778）
    - 客户端发送 discovery probe
    - 服务器回复 session info
    - 用于本地合作 / 局域网联机
```

### Host Migration（主机迁移）

当 Listen Server 的 Host 离开时，自动迁移主机权到另一玩家：

```
Host Migration 流程:

  1. Host 离开检测:
     - Host 连接超时或主动断连

  2. 新 Host 选举:
     a. 所有剩余客户端排序：按 ping 稳定性 > 加入时间 > playerID
     b. 选择最优客户端作为新 Host
     c. 服务器发 HostMigration RPC 给新 Host

  3. 迁移执行:
     a. 新 Host 从本地状态重建服务器端 World
     b. 所有其他客户端重连到新 Host
     c. 短暂暂停（< 3 秒）→ 恢复游戏
     d. 通知所有客户端新 Host 身份

  4. 迁移期间:
     - 游戏逻辑暂停（冻结状态）
     - 所有客户端显示 "Host migrating..." 提示
     - 若 10 秒未完成 → 回到主菜单

  限制:
    - 仅适用于 Listen Server 模式
    - Dedicated Server 不需要迁移（服务端独立运行）
    - 恢复后可能有少量状态丢失（最近 1-2 帧的输入）
```

---

## Network Profiler（网络性能分析器）

### Per-Connection Stats

```
ConnectionProfiler:

  // 每连接基础统计
  struct ConnectionMetrics {
      float rtt;                    // 当前 RTT（ms）
      float rttJitter;              // RTT 抖动
      float packetLoss;             // 丢包率（%）
      uint64 bytesSent;             // 累计发送字节
      uint64 bytesReceived;         // 累计接收字节
      float bytesPerSecSent;        // 发送带宽（滑动窗口）
      float bytesPerSecRecv;        // 接收带宽
      uint32 packetsSent;           // 累计发送包数
      uint32 packetsLost;           // 累计丢包数
      uint32 packetsResent;         // 累计重传数
      uint32 messagesQueued;        // 发送队列积压
      uint32 channelsUsed;          // 使用的通道数
  };

  Per-Entity Replication Stats:
    struct EntityReplicationMetrics {
        EntityID entity;
        uint32 updateCount;         // 本帧更新次数
        uint32 bytesUsed;           // 本帧带宽消耗
        uint32 skipCount;           // 连续未同步的帧数
        float lastSyncTime;         // 上次同步时间
    };

  查询接口:
    profiler.GetConnectionStats(clientID) → ConnectionMetrics
    profiler.GetEntityStats(clientID) → EntityReplicationMetrics[]
    profiler.GetTopBandwidthConsumers(clientID, topN) → EntityReplicationMetrics[]
```

### Console Commands

```
net.stats                    // 显示当前连接统计
net.stats 1                  // 开启持续显示
net.stats 0                  // 关闭持续显示

net.entity_stats <entityID>  // 显示特定 Entity 的复制统计
net.entity_top <N>           // 显示带宽消耗 Top N Entity

net.ping                     // 显示所有客户端的 ping
net.connections              // 列出所有连接及其状态

net.bandwidth_limit <KB>     // 设置或查看当前带宽限制
net.tick_rate <Hz>           // 设置或查看服务端 Tick Rate

net.debug 1                  // 开启网络调试日志
net.debug 0                  // 关闭网络调试日志
```

### Tracy Integration

```
Tracy 集成点:
  网络层所有关键路径都插入 Tracy 标记:

  ZoneScopedN("NetworkSend"):
      for each client:
          ZoneScopedN("ClientPacket")
          ZoneText(clientID, connectionCount)
          // 收集 Delta、序列化、加密、发送

  ZoneScopedN("NetworkRecv"):
      for each packet:
          ZoneScopedN("PacketProcess")
          // 解密、反序列化、应用 Delta

  Tracy 网络图:
    - "Network Sent" plot: bytes/sec 输出
    - "Network Recv" plot: bytes/sec 输入
    - "Packets Queued" plot: 每客户端发送队列深度
    - "RTT" plot: 每客户端 RTT 变化

  Tracy Message:
    连接/断开事件: TracyMessage("Client connected: 192.168.1.100:54321", color=Green)
    丢包事件: TracyMessage("Packet loss spike: client 3, 15%", color=Orange)
    超时事件: TracyMessage("Client 4 timeout after 5s", color=Red)
```

---

## 房间/大厅

### Session 管理

如果集成 **Steamworks / Epic Online Services**：
- 大厅创建/搜索/加入
- 好友邀请
- NAT 穿透

无平台 SDK 时：自建房间列表服务器（简单 HTTP API）。

```
GameSession:
  sessionID: string
  name: string
  maxPlayers: int
  currentPlayers: int
  map: string
  gameMode: string
  isPrivate: bool
```

### 大厅系统（Lobby System）

```
Lobby = GameSession + 社交功能

Lobby 特性:
  - 文本聊天（预游戏阶段）
  - 语音聊天集成（平台 SDK 提供）
  - 玩家就绪状态：Ready / NotReady
  - 队伍分配（Team A / Team B / Spectator）
  - 地图投票（多地图选择，多数决）
  - 游戏设置协商（难度、回合数、时间限制等）

Lobby 状态机:
  [LobbyCreated] → [WaitingForPlayers] → [ReadyCheck]
       ↑                                        ↓
       └──── [InGame] ← [StartingGame] ← [AllReady]
                     ↓
              [PostGame] → [ReturnToLobby] ┐
                                           ↓
                                    [WaitingForPlayers]
```

---

## Security Architecture（安全架构）

### 服务器权威模型

```
规则: 服务器永远是对的

服务器:
  - 验证所有客户端 RPC（移动距离是否合法？伤害是否可能？）
  - 拒绝异常行为（瞬移、超速、非法物品）
```

### 输入验证

```
ServerRPC 验证层级:

  Layer 1: 协议验证
    - RPC ID 是否已注册？
    - 参数数量、类型是否匹配？
    - Packet 大小是否合理（防超大 payload 攻击）？

  Layer 2: 逻辑验证
    - 客户端是否拥有执行该 RPC 所需的 Entity/Item？
    - 冷却时间：该操作是否还在 CD 中？
    - 资源验证：是否有足够的弹药/魔力？

  Layer 3: 物理验证
    - 移动距离检查：
        maxMoveDistance = maxSpeed * deltaTime * 1.2（20% 容差）
        if (distanceMoved > maxMoveDistance) → 拒绝 + 记录日志
    - 攻击范围检查：
        if (distance(attacker, target) > weaponRange * 1.1) → 拒绝
    - 穿墙检查：
        if (LineOfSightBlocked(attacker, target)) → 拒绝

  Layer 4: 行为分析（后续）
    - 统计短时间内的 RPC 频率
    - 异常模式检测（如完美爆头率过高）
```

### Rate Limiting（速率限制）

```
RateLimiter（每个客户端独立）:

  Token Bucket 算法:
    bucket: tokensPerSecond（如 60，即每秒允许 60 个 RPC）
    maxTokens: burstSize（如 10，允许瞬时爆发 10 个 RPC）
    currentTokens: float（当前可用 token 数）

    OnRPCRequest(clientID):
        if currentTokens < 1.0:
            LogWarning + Drop RPC + IncrementViolationCounter
            return REJECTED
        currentTokens -= 1.0
        return ACCEPTED

    Per-Frame（每帧补充 token）:
        currentTokens = min(maxTokens, currentTokens + tokensPerSecond * dt)

  违规响应:
    1 次违规: 日志记录 + 丢弃 RPC
    5 次违规/秒: 警告客户端
    10 次违规/秒: Kick 客户端
    20 次违规累计: Ban（临时封禁）
```

### Anti-Cheat 基础

| 检测 | 说明 |
|------|------|
| Speed Hack | 服务器记录每帧 deltaTime，异常检测 |
| Wall Hack | 服务器端可见性判断 |
| Memory Integrity | 校验关键 Component 内存 |

**不追求商业级反作弊**（那是另一整个团队的事），但服务器权威架构已阻止大部分作弊。

### Anti-Cheat 集成点（扩展）

```
反作弊系统外部接口:

  IAntiCheatProvider:
    Initialize() → Result<void>
    StartSession(playerID) → Result<void>
    EndSession(playerID) → Result<void>
    ReportViolation(playerID, violationType, evidence) → Result<void>

  集成方案:
    - Easy Anti-Cheat (EAC) — Epic 旗下，与 EOS 深度集成
    - Valve Anti-Cheat (VAC) — Steamworks 内置
    - 自研基础检测 — 无第三方 SDK 时的轻量方案

  自研检测模块:
    - SpeedCheck: 验证帧间移动速度
    - IntegrityCheck: 校验关键组件的内存校验和
    - VisibilityCheck: 服务器端 Line-of-Sight 验证
    - CooldownCheck: 验证操作冷却时间
```

### 加密

```
传输层加密:

  DTLS（Datagram Transport Layer Security）:
    - UDP 上的 TLS
    - 握手开销一次性
    - 每包加密开销小（~20-30 bytes AEAD tag）
    - 防止中间人攻击和包嗅探

  备选方案:
    - ENet 不支持内置加密，需在应用层添加
    - 自研 UDP 传输可直接使用 libsodium（NaCl）加密
    - Steam Datagram Relay 内置端到端加密（可选开启）

  加密范围:
    - 不加密：静态世界数据（地图几何体一次性传输）
    - 加密：所有 RPC、玩家状态、聊天消息

  实现方式:
    // 在 ENet payload 外包装加密层
    SendPacket(data):
        encrypted = Crypto::Encrypt_AES256_GCM(data, sessionKey)
        enet_host_send(peer, channel, encrypted)

    RecvPacket(encrypted):
        data = Crypto::Decrypt_AES256_GCM(encrypted, sessionKey)
        ProcessPacket(data)

  密钥交换:
    - 连接建立时使用 ECDH（Elliptic Curve Diffie-Hellman）
    - 每个连接独立会话密钥
    - 定期轮换（每 5 分钟或每 10,000 包）
```

### 防 DoS 基础

```
连接级防护:
  - 连接速率限制：同一 IP 30 秒内最多 3 次连接尝试
  - 初始包大小限制：首包不得超过 4KB
  - 未认证连接超时：3 秒内未完成握手 → 断开

包级防护:
  - 最大包大小：MTU 限制（默认 1400 bytes）
  - 碎片化攻击防护：拒绝超大分片包
  - 序列号验证：拒绝过期/重复的序列号包
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Dedicated Server 优先 | 权威架构，防作弊，专业部署 |
| 反射驱动属性同步 | 减少手写同步代码，与编辑器/序列化统一 |
| Delta 压缩 | 带宽可控，适合大量 Entity |
| ENet/UDP | 游戏行业标准，ENet 成熟稳定 |
| 条件编译剔除网络 | 单机项目不承担网络开销 |
| 空间哈希网格 Interest Management | O(1) 查询，可扩展到海量 Entity；比单纯距离检测更高效 |
| 服务器端 Lag Compensation | 回滚重放是行业标准（Source Engine、Overwatch）；解决高 ping 玩家体验问题 |
| 客户端预测 + 和解 | 本地玩家零感知延迟；服务器纠错保证一致性；阈值分离避免抖动 |
| Token Bucket Rate Limiting | 简单高效，CPU 开销极低；Burst 机制容忍合法的高频操作（如连射） |
| 8 通道而非 256 通道 | 每个通道有内存成本；8 通道覆盖所有可靠性需求，避免过度设计 |
| DTLS / libsodium 加密 | 游戏包加密是基本安全需求；libsodium 审计过的密码学库 |
| 平台 SDK 抽象 | Steamworks / EOS 提供开箱即用的匹配、NAT、大厅功能；自建方案作为 fallback |
| 网络 Profiler 集成 Tracy | 与引擎现有 Profiler 统一；减少独立工具链维护成本 |

---

## 后续扩展

- **网络物理同步**：刚体同步（位置+速度，插值+预测）
- **无缝 World Streaming**：多人世界分区域动态加载
- **回放系统**：输入回放 + 状态回放（Replay）
- **分布式 ECS**：跨服务器的 Entity 同步，为 MMO 架构打基础
- **网络音频同步**：3D 空间化音频的多人同步
- **带宽自适应**：根据丢包率和 RTT 动态调整同步频率和量化精度
- **网络 LOD**：远距离实体以更低频率、更粗粒度同步

---

## 被依赖

- `25-save-system.md` — 存档可能含网络状态（MMO）
- `11-editor.md` — 网络模拟工具（延迟、丢包模拟）
- `21-blueprint.md` — 蓝图 RPC 节点
