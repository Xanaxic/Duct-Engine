# L7: AI & Navigation

## 职责

提供游戏 AI 基础设施：导航网格（NavMesh）、寻路、行为树、感知系统、人群模拟。设计为分层架构——底层数据 + 中层寻路 + 上层决策。

## 依赖

- `04-ecs.md` — AI Agent Component、AI System
- `05-scene-world.md` — 空间查询
- `07-physics.md` — 物理世界用于 NavMesh 生成
- `02-core-foundation.md` — Math

---

## 架构分层

```
┌─────────────────────────────────────────┐
│         L3: 行为层 (Behavior)            │
│   Behavior Tree · State Machine · GOAP  │
├─────────────────────────────────────────┤
│         L2: 移动层 (Movement)            │
│   Path Following · Steering · Avoidance │
├─────────────────────────────────────────┤
│         L1: 寻路层 (Pathfinding)        │
│   NavMesh · A* Search · Recast/Detour   │
├─────────────────────────────────────────┤
│         L0: 感知层 (Perception)          │
│   Sight · Hearing · Memory              │
└─────────────────────────────────────────┘
```

---

## L0: 感知系统

### Sight（视觉）

```
Component AISight:
  range: float
  fovAngle: float (视野角度)
  fovRadius: float (近处全方向感知)
  obstructionMask: CollisionLayer (哪些物体会阻挡视线)

检测方法:
  Raycast from agent eye to target:
    → 如果在 range 内 && 在 FOV 内 && 无阻挡 → 可见
```

**视线遮挡优化**：分层检测（先 Distance → 再 FOV → 最后 Raycast，Raycast 最贵）。

### Hearing（听觉）

```
Component AIHearing:
  range: float
  threshold: float (最小音量)

全局 Audio Event:
  Audio System 发出 Sound Event {position, volume, type}
  → AIHearing 检测:
    distance = |agent.position - event.position|
    if distance <= range * volume:
      感知到声音
```

### Memory

```
Component AIMemory:
  knownTargets: AIMemoryEntry[] (已知目标列表)
  lastKnownPositions: map<Entity, TimedPosition> (目标最后已知位置)

AIMemoryEntry:
  entity: Entity
  lastSeenTime: float (引擎时间)
  lastSeenPosition: float3
  threatLevel: float (威胁评估)
```

**过期机制**：超过 `memoryDuration` 未更新的记忆自动清除。

---

## L1: 导航与寻路

### NavMesh 生成

使用 **Recast/Detour** 库：
- **Recast**：从场景几何体构建导航网格（离线或编辑器）
- **Detour**：运行时寻路查询

```
NavMesh 生成流程:
  1. 收集场景中所有 Collider (Static)
  2. Recast 输入: 三角形列表 + Agent 参数
  3. 输出: NavMesh (多边形网格)
  4. 序列化为资源 (.ductnav)
```

### Agent 参数

```
NavAgentParams:
  radius: float (Agent 半径，如 0.5m)
  height: float (Agent 高度，如 2.0m)
  maxClimb: float (最大爬坡高度)
  maxSlope: float (最大坡度角度)
```

不同 Agent 类型共享同一 NavMesh（如：人类 Agent 用 player 参数，大型怪物用 troll 参数）。

### 寻路

```
NavSystem.FindPath(start, end, agentParams) → PathResult

PathResult:
  points: float3[]         // 路径点
  status: Success | Partial | Failed
```

**A* 搜索**在 NavMesh 多边形图上执行。

### NavMesh 查询 API

```
NavMesh:
  FindPath(start: float3, end: float3, agentRadius: float, agentHeight: float) → float3[]
    计算从 start 到 end 的导航路径，返回路径点列表

  SamplePosition(pos: float3, maxDistance: float) → float3?
    在 NavMesh 上查找距离 pos 最近的可行走位置（用于出生点放置、AI 落地）

  GetRandomPoint() → float3
    在 NavMesh 上随机获取一个可行走位置

  GetClosestPoint(pos: float3) → float3
    获取 NavMesh 上距离 pos 最近的位置

  Raycast(start: float3, end: float3) → float?
    沿射线测试 NavMesh 边界，返回第一个命中点的距离参数 t
```

### 动态障碍

```
Component NavObstacle:
  shape: Box | Sphere | Cylinder
  carve: bool (是否切割 NavMesh)
```

运行时移动的障碍物（如门、移动平台）动态修改 NavMesh（Detour Tile Cache）。

---

## L2: 移动

### Path Following

```
Component PathFollower:
  path: PathResult
  currentWaypointIndex: int
  speed: float
  arrivalDistance: float (到达判定距离)
  lookAheadDistance: float (预瞄距离)

System "PathFollowing":
  1. 获取当前 waypoint
  2. 计算目标方向: normalize(waypoint - agent.position)
  3. 应用速度: velocity = direction * speed
  4. 距离 < arrivalDistance → 切换到下一 waypoint
  5. 全部 waypoint 到达 → clear path
```

### Steering

```
Steering Behaviors (组合模式):
  Seek: 向目标移动
  Flee: 远离目标
  Arrive: 减速靠近目标
  Pursuit: 追踪移动目标（预测位置）
  Evade: 躲避追踪者
  Wander: 随机游荡
  Separation: 与附近 Agent 保持距离
  Cohesion: 向群体中心移动
  Alignment: 与群体方向对齐
```

### 动态避障（Local Avoidance）

```
RVO (Reciprocal Velocity Obstacles) 或 ORCA:
  Agent 之间互相避开，无需沟通

每个 Agent:
  1. 检测附近其他 Agent (distance < neighborRadius)
  2. 计算 preferredVelocity (指向下一个 waypoint)
  3. ORCA 求解最优速度（不碰撞且接近 preferredVelocity）
```

---

## L3: 行为决策

### 行为树（Behavior Tree）

**推荐方案**：行为树——比状态机更适合复杂 AI。

```
Behavior Tree "Guard AI":
  ├─ Selector (选择器)
  │   ├─ Sequence (序列) [优先级最高]
  │   │   ├─ Condition: IsEnemyVisible?
  │   │   ├─ Action: AlertAllies()
  │   │   └─ Action: ChaseTarget()
  │   │
  │   ├─ Sequence
  │   │   ├─ Condition: IsHeardSound?
  │   │   └─ Action: Investigate()
  │   │
  │   └─ Sequence [默认]
  │       ├─ Action: SelectPatrolPoint()
  │       └─ Action: MoveTo(point)
```

#### 节点类型

| 类型 | 节点 | 说明 |
|------|------|------|
| 组合节点 | **Selector** | 从左到右执行子节点，第一个 Success 则 Success |
| 组合节点 | **Sequence** | 从左到右执行，全部 Success 才 Success，任一 Failure 则 Failure |
| 组合节点 | **Parallel** | 所有子节点并行执行 |
| 装饰节点 | **Inverter** | 翻转子节点结果 |
| 装饰节点 | **Repeat** | 重复执行 N 次 |
| 装饰节点 | **Cooldown** | 冷却 N 秒后才可再次执行 |
| 条件节点 | **IsEnemyInRange** | 检查条件 |
| 条件节点 | **HasLineOfSight** | 视线检测 |
| 行动节点 | **MoveTo** | 移动到目标 |
| 行动节点 | **Attack** | 攻击 |
| 行动节点 | **PlayAnimation** | 播放动画 |
| 行动节点 | **Wait** | 等待 |
| 行动节点 | **CallBlueprint** | 调用蓝图/Lua 函数 |

### 行为树编辑器

可视化行为树编辑——与 Blueprint Editor 类似但更侧重树形结构：

```
编辑器功能:
  ├─ 拖拽节点
  ├─ 连线定义子节点
  ├─ 属性面板（Cooldown 秒数、Range 距离等）
  ├─ 实时调试（运行中高亮当前活跃节点）
  └─ 断点支持

导出: Behavior Tree 资源 (.ductbt)
```

### 运行时执行

```
Component BehaviorTree:
  asset: ResourceHandle<BehaviorTree>
  blackboard: Blackboard

Blackboard:
  variables: map<string, variant>  // "target", "patrolIndex", "alertLevel"
```

每帧 System "UpdateBehaviorTrees" 对所有 Agent 的 Behavior Tree 执行一次 Tick。

### 黑板 (Blackboard)

行为树与 Agent 之间共享数据的键值存储：

```
Blackboard:
  "TargetEntity" → Entity
  "TargetPosition" → float3
  "AlertLevel" → float
  "PatrolPointIndex" → int
  "IsAttacking" → bool
```

行为树节点读写黑板，感知系统写入黑板（如"看到敌人" → 设置 `TargetEntity`）。

---

## 群组 AI

### 编队

```
Component FormationLeader:
  formationType: Line | Wedge | Circle | VShape
  spacing: float

Component FormationFollower:
  leader: Entity
  slotIndex: int
```

### 人群模拟

大量 Agent 时使用简化的 Steering + Flow Field 寻路，降级渲染（LOD）。

---

## ECS 集成

```
Component AIAgent:
  behaviorTree: ResourceHandle<BehaviorTree>
  navAgentParams: NavAgentParams
  maxSpeed: float
  team: int (阵营)

System "UpdateAI" (Stage: Update):
  1. PerceptionSystem: 视觉/听觉检测 → 写入 Blackboard
  2. BehaviorTreeSystem: 决策 → 写入 Action (MoveTo, Attack...)
  3. PathfindingSystem: 寻路请求 → PathResult
  4. MovementSystem: PathFollowing + Steering + Avoidance
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Recast/Detour | 行业标准，开源，性能好 |
| 行为树而非状态机 | 可组合、可复用、易调试、可视化编辑 |
| 黑板模式 | 行为树与 Agent 解耦，数据驱动 |
| ORCA 避障 | 平滑避让，支持大量 Agent |
| ECS 集成 | AI 与其他系统统一调度，可序列化 |

---

## 被依赖

- `11-editor.md` — 行为树编辑器、NavMesh 可视化
- `21-blueprint.md` — 行为树节点可调用蓝图函数
- `22-sequencer.md` — Sequencer 可控制 AI 开关
