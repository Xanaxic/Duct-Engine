# L12: Networking

## 职责

提供多人联机能力。**不强制所有项目使用网络**——通过条件编译和模块化设计，单机项目可完全剔除网络模块。

## 依赖

- `04-ecs.md` — Entity 网络复制
- `14-serialization.md` — 网络序列化（二进制）
- `02-core-foundation.md` — Threading

---

## 网络架构选项

| 架构 | 说明 | 适合 |
|------|------|------|
| **Dedicated Server (推荐)** | 权威服务器，客户端为哑终端 | 竞技/在线游戏 |
| Listen Server | Host 同时是玩家 | 合作/P2P |
| P2P (通过 Steam/Epic) | 玩家直接互联 | 小规模合作 |

**推荐主攻 Dedicated Server 模式**，兼容 Listen Server。

---

## 核心概念

### 网络身份

```
每个 Entity 有:
  networkID: uint32 (服务器分配的唯一 ID)
  ownerID: uint32 (哪个客户端拥有该 Entity)
  authority: Server | Client | Shared
```

### Replication (复制)

服务器将 Entity 状态同步到客户端。

```
同步策略:
  Static:     创建后不再变化（世界几何体）
  Dynamic:    持续变化（位置、血量）
  InitialOnly: 创建时同步一次，之后不再同步
  OwnerOnly:  仅同步给拥有者客户端
```

### RPC (远程过程调用)

```
RPC 方向:
  ServerRPC:  客户端 → 服务器 (请求攻击、拾取物品)
  ClientRPC:  服务器 → 客户端 (播放特效、通知)
  MulticastRPC: 服务器 → 所有客户端 (爆炸、全局事件)
```

---

## Component 标记

```
Component NetworkReplicated:
  replicationStrategy: Static | Dynamic | InitialOnly | OwnerOnly
  relevanceDistance: float (超过此距离不同步)
  priority: int (带宽分配优先级)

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

### 插值 & 预测

| 技术 | 用途 |
|------|------|
| **插值 (Interpolation)** | 客户端平滑显示其他玩家（延迟 100ms 插值窗口） |
| **外推 (Extrapolation)** | 短暂失去同步时猜测位置 |
| **客户端预测 (Client Prediction)** | 本地玩家立即响应输入，服务器后验证 |
| **和解 (Reconciliation)** | 服务器纠错 → 客户端回滚重放 |

### 带宽管理

```
每帧带宽预算:
  TotalBudget: 如 256KB/s

分配策略:
  1. 按 priority 排序所有待复制 Entity
  2. 优先同步高 priority (玩家 > NPC > 道具)
  3. 跳过超出 relevanceDistance 的 Entity
  4. 剩余带宽分配给低优先
```

---

## 网络传输

### 传输层选择

**ENet** 或 **自研基于 UDP** 的可靠/不可靠传输。

```
通道:
  Reliable Ordered:   状态更新（血量、物品）→ 确保到达且有序
  Unreliable:         位置更新 → 不重传，新数据覆盖旧数据
  Reliable Unordered: 事件（RPC）→ 确保到达但不保证顺序
```

### 连接管理

```
NetworkManager:
  StartServer(port) → serverID
  ConnectToServer(ip, port) → clientID
  Disconnect()

Connection:
  state: Connecting | Connected | Disconnecting | Disconnected
  ping: float (RTT)
  packetLoss: float (丢包率)
  timeout: bool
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

---

## 安全性

### 服务器权威

```
规则: 服务器永远是对的

服务器:
  - 验证所有客户端 RPC（移动距离是否合法？伤害是否可能？）
  - 拒绝异常行为（瞬移、超速、非法物品）
```

### 反作弊基础

| 检测 | 说明 |
|------|------|
| Speed Hack | 服务器记录每帧 deltaTime，异常检测 |
| Wall Hack | 服务器端可见性判断 |
| Memory Integrity | 校验关键 Component 内存 |

**不追求商业级反作弊**（那是另一整个团队的事），但服务器权威架构已阻止大部分作弊。

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Dedicated Server 优先 | 权威架构，防作弊，专业部署 |
| 反射驱动属性同步 | 减少手写同步代码，与编辑器/序列化统一 |
| Delta 压缩 | 带宽可控，适合大量 Entity |
| ENet/UDP | 游戏行业标准，ENet 成熟稳定 |
| 条件编译剔除网络 | 单机项目不承担网络开销 |

---

## 后续扩展

- **网络物理同步**：刚体同步（位置+速度，插值+预测）
- **无缝 World Streaming**：多人世界分区域动态加载
- **回放系统**：输入回放 + 状态回放（Replay）

---

## 被依赖

- `25-save-system.md` — 存档可能含网络状态（MMO）
- `11-editor.md` — 网络模拟工具（延迟、丢包模拟）
- `21-blueprint.md` — 蓝图 RPC 节点
