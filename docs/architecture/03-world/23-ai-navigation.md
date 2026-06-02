---
id: ai-navigation
layer: 7
title: AI Navigation
status: planned
group: world
cmake_targets: []
depends_on: [ecs, scene, physics]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: AI & Navigation

## 职责

提供游戏 AI 基础设施：导航网格（NavMesh）、寻路、行为树、感知系统、人群模拟。设计为分层架构——底层数据 + 中层寻路 + 上层决策。涵盖完整的 AI 开发管线，从编辑器工具（行为树可视化编辑、NavMesh 生成与调试）到运行时系统（寻路、移动、行为执行、感知、编队、LOD）。

## 依赖

- `04-ecs.md` — AI Agent Component、AI System
- `05-scene-world.md` — 空间查询
- `07-physics.md` — 物理世界用于 NavMesh 生成
- `02-core-foundation.md` — Math

---

## 架构分层

```
┌──────────────────────────────────────────────────────────────────┐
│                    L3: 行为层 (Behavior)                          │
│   Behavior Tree · State Machine · GOAP · Blackboard · Service    │
├──────────────────────────────────────────────────────────────────┤
│                    L2: 移动层 (Movement)                          │
│   Path Following · Steering · Avoidance · Formation Movement     │
├──────────────────────────────────────────────────────────────────┤
│                    L1: 寻路层 (Pathfinding)                       │
│   NavMesh · A* Search · Recast/Detour · TileStreaming            │
├──────────────────────────────────────────────────────────────────┤
│                    L0: 感知层 (Perception)                        │
│   Sight · Hearing · Memory · Sensory Fusion · ThreatAssessment   │
└──────────────────────────────────────────────────────────────────┘
                              │
                              ▼
              ┌───────────────────────────────┐
              │   AI Debug & Visualization    │
              │   NavMesh Draw · Agent Debug  │
              │   Console Commands · LOD      │
              └───────────────────────────────┘
```

层与层之间通过 **Blackboard（黑板）** 解耦：感知层写入观察（"看到敌人"），行为层读取并决策（"追击"），移动层执行（"沿路径移动"）。每层可独立测试和替换。

---

## L0: 感知系统

感知系统负责收集 Agent 对世界的观察信息，将原始感官数据转换为结构化知识写入黑板。

### Sight（视觉）

```
Component AISight:
  range: float
  fovAngle: float          (视野角度，如 120°)
  fovRadius: float         (近处全方向感知半径，如 2m)
  obstructionMask: CollisionLayer (哪些物体会阻挡视线)
  raySampleCount: int      (FOV 内采样射线数量，默认 5)
  detectionInterval: float (检测间隔，高频目标用短间隔)

检测方法:
  Raycast from agent eye to target:
    → 如果在 range 内 && 在 FOV 内 && 无阻挡 → 可见
```

**视线遮挡优化**：分层检测（先 Distance → 再 FOV → 最后 Raycast，Raycast 最贵）。

**视觉锥体采样**：

视觉检测不是单条射线，而是对 FOV 锥体内多个采样点做射线检测，避免目标部分被遮挡时漏检。

```
Vision Cone Sampling:
  1. 以 Agent 朝向为中心，在 fovAngle 范围内均匀采样 N 条射线
  2. 对目标的包围盒做多点采样（头顶、胸口、脚底），防止蹲伏/半掩体漏检
  3. 采样权重：中心射线权重最高，边缘递减
  4. 目标可见性 = 加权采样命中率 > visibilityThreshold (如 0.4)
```

**遮挡缓存**：对静态障碍物缓存可见性结果（N 帧内同一位置不重复计算）。高频移动的目标不缓存。

**夜间/天气修正**：视觉 range 受环境光照和天气影响：
- 白天：full range
- 夜晚/室内：range * 0.3（除非 Agent 有夜视/手电筒）
- 雾/雨：range * attenuationFactor

### Hearing（听觉）

```
Component AIHearing:
  range: float
  threshold: float         (最小音量)
  frequencyBands: float[4] (可选：对不同声音类型的敏感度)
  decayPerMeter: float     (声音随距离衰减系数)

全局 Audio Event:
  Audio System 发出 Sound Event {position, volume, type}
  → AIHearing 检测:
    distance = |agent.position - event.position|
    if distance <= range * volume:
      感知到声音
```

**听觉事件传播**：

```
AudioEventPropagation:
  1. Audio System 产生 SoundEvent(position, baseVolume, soundType, sourceEntity)
  2. 物理世界参与传播计算：
     - 直线传播：distance attenuation = baseVolume / (1 + decayPerMeter * distance)
     - 遮挡衰减：从 sound source 到 listener 做少量射线采样，
       若存在障碍物，根据障碍物厚度/material 计算额外衰减
     - 反射/混响：不单独建模，统一作为"间接传播"：实际音量 = 直线音量 * 0.3
  3. 最终 audibleVolume = propagationVolume * frequencySensitivity
  4. 如果 audibleVolume >= threshold → AI 感知到声音，写入 Blackboard:
     "HeardSound" → true
     "HeardPosition" → 带误差的 float3 (误差随距离增加)
     "HeardType" → soundType
     "HeardConfidence" → 0.0~1.0
```

**声音类型**：
| 类型 | 传播方式 | 示例 |
|------|---------|------|
| Footstep | 直线+遮挡 | 脚步声 |
| Gunshot | 直线+远距离，低遮挡衰减 | 枪声 |
| Explosion | 全方向，穿透力强 | 爆炸 |
| Dialogue | 直线 | 对话/呼喊 |
| Environmental | 直线 | 破碎声、开门声 |

### Memory

```
Component AIMemory:
  knownTargets: AIMemoryEntry[] (已知目标列表)
  lastKnownPositions: map<Entity, TimedPosition> (目标最后已知位置)
  investigationPoints: InvestigationPoint[] (待调查的兴趣点)
  threatHistory: ThreatRecord[] (威胁历史)

AIMemoryEntry:
  entity: Entity
  lastSeenTime: float (引擎时间)
  lastSeenPosition: float3
  threatLevel: float (威胁评估)
  confidence: float (0~1, 位置可信度)
  predictedPosition: float3 (预测当前位置，见下文)
```

**过期机制**：超过 `memoryDuration` 未更新的记忆自动清除。

**位置预测 (Position Prediction)**：

当目标被遮挡后，AI 根据最后一次观察推断目标当前位置：

```
PositionPrediction:
  input:
    lastKnownPosition: float3
    lastKnownVelocity: float3 (来自最后观察帧计算)
    timeSinceLastSeen: float
    maxPredictionTime: float (最大预测时间，如 10s)
  
  computation:
    predictionAge = min(timeSinceLastSeen, maxPredictionTime)
    predictedPosition = lastKnownPosition + lastKnownVelocity * predictionAge
    confidence = max(0, 1.0 - predictionAge / maxPredictionTime)
  
  当 confidence < 0.2 时，放弃该目标的位置预测，转入 "Last Known Position" 模式
  (AI 移动到目标最后已知位置进行调查)
```

**威胁评估 (Threat Assessment)**：

```
ThreatRecord:
  sourceEntity: Entity
  lastThreatTime: float
  accumulatedDamage: float
  proximityDuration: float    (近距离接触持续时间)
  threatScore: float          (综合威胁评分)

ThreatScore 计算:
  baseScore = accumulatedDamage * damageWeight          // 伤害权重 0.4
            + proximityDuration * proximityWeight       // 近距离权重 0.2
            + (1.0 / timeSinceLastSeen) * recencyWeight // 近期权重 0.3
            + entityClassMultiplier                     // 类型乘数 (Boss=2.0, Player=1.5, NPC=0.5)
  
  decay: threatScore *= exp(-decayRate * deltaTime)     // 指数衰减
  
  用途：行为树中 TargetSelection 节点选择 threatScore 最高的目标
```

### Sensory Fusion（感官融合）

多个感官信息融合为统一的态势感知：

```
SensoryFusion:
  输入:
    - Sight: 视觉目标列表 {entity, confidence, position}
    - Hearing: 听觉事件列表 {position, confidence, type}
    - Memory: 历史记忆 {entity, lastPosition, threatScore}
  
  融合规则:
    1. 同源确认：视觉和听觉指向同一位置 (±errorRadius) → confidence 提升
       融合 confidence = 1 - (1 - visualConf) * (1 - audioConf)
    2. 新目标注册：视觉/听觉发现的新 Entity → 创建 AIMemoryEntry
    3. 记忆更新：已知目标的视觉/听觉更新 → 更新 lastSeenTime/Position
    4. 告警传播：同一 team 的 Agent 间共享感知
       - "Alert" 事件写入 Blackboard 后，附近的队友也更新 Blackboard
       - 传播范围 = communicationRange * alertLevel
       - 传播延迟: 0.1~0.5s (模拟通讯延迟)
```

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

### Recast 构建管线详解

完整的 NavMesh 生成分为以下阶段：

```
Recast Build Pipeline:

Phase 1: 体素化 (Voxelization)
  ├─ 输入：场景三角形网格 + 包围盒
  ├─ 将三角形光栅化到高度场（Heightfield）
  ├─ 每个体素存储：是否可行走（walkable flag）+ 高度区间（span）
  ├─ 参数：
  │   cellSize: float        (体素分辨率，如 0.3m — 越小越精细但内存越大)
  │   cellHeight: float      (体素高度，如 0.2m)
  └─ 输出：rcHeightfield (紧凑高度场)

Phase 2: 区域生成 (Region Generation)
  ├─ 压缩高度场：合并相邻 walkable span 为紧凑高度场 (rcCompactHeightfield)
  ├─ 过滤：根据 walkableHeight/walkableClimb 剔除不可通过区域
  ├─ 区域分割：
  │   - 分水岭算法 (Watershed) 或 单调区域 (Monotone) 或 层次 (Layers)
  │   - 将 walkable 表面分割为不重叠的 2D 区域
  │   - 分水岭算法最精确（保持距离场边界），单调最快（适合平面地形），层次是折中
  ├─ 区域过滤：移除面积 < minRegionArea 的孤立区域（去噪）
  └─ 输出：rcContourSet

Phase 3: 轮廓追踪 (Contour Tracing)
  ├─ 沿区域边界追踪轮廓线
  ├─ 轮廓简化：将体素步进轮廓简化为多边形轮廓
  │   maxSimplificationError: float (允许的最大简化误差，如 1.3 * cellSize)
  ├─ 空洞处理：检测并正确处理轮廓中的空洞
  └─ 输出：多边形轮廓集合

Phase 4: 凸多边形网格 (Convex Polygon Mesh)
  ├─ 将轮廓三角化为凸多边形
  ├─ 参数：
  │   maxEdgeLen: float    (多边形最大边长，超过则细分，0 = 不限)
  │   maxVertsPerPoly: int (每个多边形最大顶点数，通常 6，Vulkan/GL 友好)
  │   minRegionArea: float (合并小区域的最小面积阈值)
  ├─ 合并多边形：相邻同区域多边形合并
  └─ 输出：rcPolyMesh (凸多边形网格) → 即 NavMesh

Phase 5: 细节网格 (Detail Mesh)
  ├─ 将 NavMesh 多边形的高度近似替换为精确高度采样
  ├─ 参数：
  │   detailSampleDist: float    (细节采样距离，如 6 * cellSize)
  │   detailSampleMaxError: float (最大高度误差，如 cellHeight)
  └─ 输出：rcPolyMeshDetail (带精确高度的三角网格，用于渲染和查询)
```

**Recast 配置预设**：

| 预设 | cellSize | cellHeight | agentRadius | maxClimb | maxSlope | 用途 |
|------|----------|------------|-------------|----------|----------|------|
| Humanoid | 0.3m | 0.2m | 0.4m | 0.5m | 45° | 玩家/人形 NPC |
| Large | 0.5m | 0.3m | 0.8m | 1.0m | 40° | 大型怪物 |
| Vehicle | 1.0m | 0.5m | 2.0m | 0.3m | 20° | 载具（简单） |
| Tiny | 0.15m | 0.1m | 0.15m | 0.1m | 60° | 小型生物/无人机 |

### Agent 参数

```
NavAgentParams:
  radius: float (Agent 半径，如 0.5m)
  height: float (Agent 高度，如 2.0m)
  maxClimb: float (最大爬坡高度)
  maxSlope: float (最大坡度角度)
```

不同 Agent 类型共享同一 NavMesh（如：人类 Agent 用 player 参数，大型怪物用 troll 参数）。

### Off-Mesh Links（离网链接）

连接 NavMesh 上不相邻但可通行的区域：

```
OffMeshLink 类型:
  Jump Link:
    双向跳跃连接，带起点和终点的 platform offset
    params: { startPos, endPos, jumpHeight, duration }
    用途：平台跳跃、gap 跨越

  Climb Link:
    单向或双向攀爬连接
    params: { startPos, endPos, climbHeight, animationName }
    Agent 到达起点 → 播放攀爬动画 → 传送到终点
    用途：梯子、岩壁、翻墙

  Teleport Link:
    双向传送连接
    params: { startPos, endPos, teleportType }
    用途：传送门、上下楼梯入口、电梯门

  Custom Link:
    用户自定义遍历方式
    params: { startPos, endPos, traversalType, callback }
    用途：滑索、游泳水面出入口、飞行路径

OffMeshLink 配置:
  - 在编辑器中手动放置
  - 或从场景标记（NavLink component）自动生成
  - 运行时也可动态创建/销毁
```

### NavMesh Tile Streaming（分块流式加载）

大世界场景的 NavMesh 按 Tile 分块管理和流式加载：

```
NavMesh Tile System:

Tile 结构:
  ├─ tileSize: int (每个 Tile 的体素格数，如 32×32)
  ├─ 每个 Tile 独立构建和存储
  └─ Tile 边界无缝拼接（共享边界多边形）

流式策略:
  1. 以玩家/AI 兴趣点为中心，计算需要加载的 Tile 集合
     activeTiles = tiles within loadRadius (如 200m)
  
  2. Tile 加载优先级:
     Priority = 1.0 / max(distanceToCamera, 0.1) 
              + (hasActiveAgents ? 0.5 : 0)
              + (isInFrontOfCamera ? 0.3 : 0)
  
  3. 异步加载:
     - Tile 构建在 worker thread 执行
     - 构建完成后 swap 到 Detour NavMeshQuery
     - 每帧最多完成 N 个 Tile 构建 (如 3 个)
  
  4. Tile 卸载:
     - 距离 > unloadRadius 的 Tile 从内存移除
     - 保存修改过的 Tile 到磁盘/streaming buffer

内存预算:
  maxLoadedTiles: int    (如 256)
  maxTileMemory: size_t  (如 128 MB)
  超过预算时卸载最远/最低优先级的 Tile
```

### 动态 Tile 重建

运行时动态修改 NavMesh（如可破坏的桥、移动平台、开门）：

```
DynamicTileRebuild:

触发条件:
  - NavObstacle 的 carve=true 且障碍物停止移动 > settleTime
  - 场景破坏事件（桥梁断裂、墙壁倒塌）
  - 动态门/平台状态切换
  - 手动触发（脚本/蓝图调用 NavSystem::RebuildTile(areaBounds)）

重建流程:
  1. 标记受影响的 Tile(s) 为 dirty
  2. 收集 dirty tile 范围内的当前碰撞体（动态障碍已更新位置）
  3. 异步重建该 Tile（re-voxelize → region → contour → poly mesh）
  4. 构建完成 → 原子替换旧 Tile
  5. 通知 PathFollowingSystem：受影响路径可能需要重新寻路

性能考虑:
  - 重建限制在 1-2 个 Tile 范围内（< 100m²）
  - 大面积重建（如关卡切换）使用 LoadLevel 方式全量替换
  - 重建期间该 Tile 上的寻路请求使用旧 NavMesh 或返回 Partial
```

### 寻路

```
NavSystem.FindPath(start, end, agentParams) → PathResult

PathResult:
  points: float3[]         // 路径点
  status: Success | Partial | Failed
```

**A* 搜索**在 NavMesh 多边形图上执行。

**分层寻路 (Hierarchical Pathfinding)**：

大世界场景使用两层寻路结构的性能优化：

```
Hierarchical Pathfinding:
  Level 1 — 粗粒度 (Coarse):
    - 将 NavMesh 划分为 Cluster (如每 10×10 Tile 为一个 Cluster)
    - 预计算 Cluster 间的最短路径（离线或在 loading 时）
    - 查询 Cluster-level 路径: O(ClusterCount)
  
  Level 2 — 细粒度 (Fine):
    - 在 Cluster 内部使用标准 A*
    - 搜索空间限制在粗路径经过的 Cluster 链内
  
  适用于: 远距离路径（跨多个 Tile, > 500m）
  收益: 寻路时间从 O(N²) 降至 O(log N)
```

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

  FindNearestPoly(pos: float3, extents: float3) → PolyRef?
    查找包含或最接近给定位置的 NavMesh 多边形引用

  GetPolyArea(polyRef: PolyRef) → AreaType
    获取多边形区域类型（Walkable, Water, Grass, Road, Slope, OffLimits 等）

  GetPathCost(points: float3[], areaCosts: float[AreaTypeCount]) → float
    计算路径的综合成本（考虑区域类型权重）
```

### 动态障碍

```
Component NavObstacle:
  shape: Box | Sphere | Cylinder
  carve: bool (是否切割 NavMesh)
```

运行时移动的障碍物（如门、移动平台）动态修改 NavMesh（Detour Tile Cache）。

### 区域标记 (Area Flags)

NavMesh 多边形可标记区域类型，影响寻路成本：

```
Area Types:
  Walkable:       cost = 1.0x  (默认)
  Grass:          cost = 1.5x  (草地，略慢)
  Road:           cost = 0.8x  (道路，优先选择)
  Water_Shallow:  cost = 3.0x  (浅水，缓慢)
  Slope_Steep:    cost = 2.0x  (陡坡)
  OffMeshLink:    cost = 2.0x  (跳跃/攀爬有额外成本)
  Blocked:        cost = ∞     (完全不可通过)

Agent 自定义 cost 表:
  NavAgentParams.areaCosts[AreaTypeCount]: float[]
  不同 Agent 对同一区域的成本可不同 (如飞行单位忽略 Water)
```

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

**预瞄 (Look-Ahead)**：不只是看向当前 waypoint，而是计算前方 lookAheadDistance 处路径上的点作为实际目标，让转弯更平滑。

**路径平滑**：对 A* 输出的折线路径应用漏斗算法 (Funnel Algorithm)，将路径点字符串简化为最少拐点的平滑路径。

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

**Steering 组合**：多个 Steering 行为按权重叠加：

```
CombinedSteering:
  totalForce = Σ (behavior.force * behavior.weight)
  最终速度 = clamp(totalForce, maxSpeed)
  
  示例 (巡逻士兵):
    Seek(waypoint):      weight = 1.0
    Separation(allies):  weight = 0.5
    ObstacleAvoidance:   weight = 2.0 (最高优先级)
```

**避障转向 (Obstacle Avoidance Steering)**：

```
ObstacleAvoidance:
  1. 沿 Agent 前方投射多条检测射线 (如 3 条: 正前方, ±30°)
  2. 射线长度 = lookAheadDistance
  3. 命中障碍物时:
     lateralForce = 垂直于碰撞法线的侧向力 * (1 - hitDistance/lookAheadDistance)
     越近的障碍物排斥力越强
  4. 无射线命中 → 不施加避障力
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

**ORCA 详细流程**：

```
ORCASolver:
  输入:
    - 本 Agent: position, radius, preferredVelocity, maxSpeed
    - 邻居列表: 每个邻居的 {position, radius, velocity}
  
  对每个邻居:
    1. 计算相对位置和相对速度
    2. 构造 Velocity Obstacle (VO): 
       如果本 Agent 选择 VO 内的速度，将在 τ 时间内与邻居碰撞
    3. 将 VO 转换为 ORCA 半平面约束:
       寻找使 preferredVelocity 变化最小的可行速度
  
  求解:
    - 将所有 ORCA 半平面取交集 → 可行速度区域
    - 如果交集非空 → 选择最接近 preferredVelocity 的点
    - 如果交集为空（太多约束）→ 放松约束（允许轻微穿透）或使用 fallback:
      选择密度最小的方向移动
  
  输出: optimalVelocity (下一帧的目标速度)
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

#### 装饰节点详解 (Decorators in Depth)

装饰节点包装单个子节点，修改其行为或结果：

```
Cooldown:
  参数: cooldownDuration: float
  行为: 子节点 Running/Success/Failure 后，在 cooldownDuration 内再次 tick 时直接返回 Failure
  用途: 限制高频行为（如 "攻击冷却 2s"、"搜索喊话 30s 一次"）
  
  状态机:
    Ready → (子节点完成) → OnCooldown
    OnCooldown → (经过 cooldownDuration) → Ready

────────────────────────────────────────────────────

Rate Limit:
  参数: maxExecutionsPerSecond: float
  行为: 限制子节点每秒最大执行次数
  用途: 防止过于频繁的行为切换

────────────────────────────────────────────────────

ForceSuccess:
  参数: 无
  行为: 无论子节点返回什么，本节点始终返回 Success
  用途: Selector 中允许某分支失败但不阻塞后续分支

────────────────────────────────────────────────────

ForceFailure:
  参数: 无
  行为: 无论子节点返回什么，本节点始终返回 Failure
  用途: 临时禁用分支

────────────────────────────────────────────────────

Inverter:
  参数: 无
  行为: Success→Failure, Failure→Success, Running→Running
  用途: 将条件取反（如 IsEnemyVisible→Inverter → "没有敌人时执行"）

────────────────────────────────────────────────────

Repeater:
  参数: repeatCount: int (-1 = 无限), resetOnSuccess: bool
  行为: 重复执行子节点 repeatCount 次
  变体:
    - RepeatUntilFailure: 子节点 Failure 时停止
    - RepeatUntilSuccess: 子节点 Success 时停止
  用途: 巡逻循环、持续检查条件

────────────────────────────────────────────────────

TimeLimit:
  参数: maxDuration: float
  行为: 子节点 Running 超过 maxDuration → 强制返回 Failure
  用途: 超时保护（如 "追击超过 30s 放弃"）

────────────────────────────────────────────────────

Loop (高级 Repeater):
  参数: loopCount: int, loopKey: string
  行为: 类似 Repeater，但每次迭代将当前索引写入 Blackboard[key]
  用途: 遍历目标列表/巡逻点列表

────────────────────────────────────────────────────

RunParallel:
  参数: mainTask: Node, backgroundTask: Node
  行为: 允许子节点执行的同时，一个 background 节点也持续运行
  mainTask 的结果决定 RunParallel 的结果
  backgroundTask 在 mainTask 结束时中断
  用途: 移动时同时播放动画、警戒时持续扫描环境
```

#### Service 节点

Service 是一种特殊的节点类型，附加在组合节点（Selector/Sequence）上，当该组合分支活跃时每帧或按间隔 Tick：

```
Service:
  挂载位置: 附加到 Composite 节点上（非作为子节点）
  触发时机: 所挂载的 Composite 节点处于活跃状态时
  执行频率: 每帧 or 自定义间隔 (如 0.5s)
  典型用途: 更新 Blackboard、持续评估条件

Service 示例 - "UpdateThreatAssessment" (挂载在 Selector 上):
  tick:
    target = Blackboard.Get("TargetEntity")
    if target exists:
      threatScore = ComputeThreatScore(target)
      Blackboard.Set("ThreatScore", threatScore)
      Blackboard.Set("ShouldRetreat", threatScore > retreatThreshold)

Service 示例 - "UpdatePatrolPath" (挂载在巡逻 Sequence 上):
  interval: 3.0s
  tick:
    if Blackboard.Get("PatrolPointIndex") >= patrolPoints.Length:
      Blackboard.Set("PatrolPointIndex", 0)  // 循环巡逻

Service 示例 - "UpdateEngagementRange" (挂载在战斗 Selector 上):
  tick:
    weaponType = Blackboard.Get("WeaponType")
    Blackboard.Set("OptimalRange", GetOptimalRange(weaponType))
    Blackboard.Set("MaxRange", GetMaxRange(weaponType))
```

#### Dynamic Selector（动态选择器）

标准 Selector 从上次成功的子节点继续执行（直至完成或失败才尝试更高优先级分支）。Dynamic Selector 每帧重新评估所有子节点的 Condition：

```
Dynamic Selector:
  行为:
    每帧从左到右运行所有子节点的 Condition
    如果 Condition 成功 → 运行对应的 Action
    如果更高优先级的 Condition 变为 true → 中断当前 Action，切换到更高优先级
  
  与标准 Selector 的区别:
    标准 Selector: 先到先得，当前分支运行完成再检查高优先级
    Dynamic Selector: 持续评估，高优先级条件满足时立即中断切换
  
  Dynamic Selector "Combat AI":
    ├─ Condition: IsHealthBelow(20%)  → Action: Retreat()         // 优先级最高
    ├─ Condition: EnemyInMeleeRange()  → Action: MeleeAttack()
    ├─ Condition: EnemyInSight()       → Action: MoveToCover()
    └─ Default: Action: Patrol()
  
  场景: 正在巡逻 → 发现敌人 → 移动到掩体 → 敌人进入近战范围 → 立马切换近战攻击
        血量低于20% → 立即中断近战，撤退
  
  parallelMode: Parallel | InterruptOnHigherPriority
    Parallel: 允许新分支启动但不中断当前 Action (适合非独占行为)
    InterruptOnHigherPriority: 中断当前 Action 切换 (适合独占行为如攻击/移动)
```

#### 行为树执行流程

```
BehaviorTree Tick (每帧):
  1. 从根节点开始，递归 Tick
  2. 每个节点返回 Running | Success | Failure
  3. Running 节点在下一帧继续
  4. Selector: 遍历子节点，直到一个返回 Running 或 Success
  5. Sequence: 遍历子节点，直到一个返回 Running 或 Failure
  6. 根节点 Running → 下次从上次 Running 的子节点继续 (自恢复)
```

### 行为树编辑器

可视化行为树编辑——与 Blueprint Editor 类似但更侧重树形结构：

#### 节点面板 (Node Palette)

```
Node Palette 分类:
  ├─ Root
  │   └─ BehaviorTreeRoot (每个 BT 的入口节点)
  ├─ Composites (组合)
  │   ├─ Selector
  │   ├─ Sequence
  │   ├─ Parallel
  │   ├─ DynamicSelector
  │   └─ RandomSelector (随机选择)
  ├─ Decorators (装饰)
  │   ├─ Inverter
  │   ├─ Repeater / RepeatUntilFailure / RepeatUntilSuccess
  │   ├─ Cooldown
  │   ├─ RateLimit
  │   ├─ ForceSuccess / ForceFailure
  │   ├─ TimeLimit
  │   └─ Loop
  ├─ Services (服务)
  │   ├─ TimedService (按时间间隔 Tick)
  │   └─ ConditionalService (每帧评估，可导致分支中断)
  ├─ Conditions (条件)
  │   ├─ IsEnemyInRange
  │   ├─ HasLineOfSight
  │   ├─ IsHealthBelow
  │   ├─ IsAmmoAvailable
  │   ├─ BlackboardCompare (比较黑板值)
  │   ├─ IsAlertLevelAbove
  │   ├─ IsTargetAlive
  │   └─ TimeElapsed
  └─ Actions (行动)
      ├─ MoveTo
      ├─ MoveToCover
      ├─ Attack (近战/远程)
      ├─ PlayAnimation
      ├─ SetBlackboard
      ├─ Wait
      ├─ CallBlueprint / CallLua
      ├─ Patrol
      ├─ Investigate
      ├─ Flee
      ├─ UseObject
      ├─ CastAbility
      ├─ SendAlert
      └─ PlaySound
```

#### 拖拽编排 (Drag-Drop Composition)

```
编辑器画布 (Canvas):
  ├─ 背景网格 (可吸附)
  ├─ 节点拖拽：
  │   - 从 Node Palette 拖拽到画布创建新节点
  │   - 画布内拖拽节点改变位置
  │   - Ctrl+D 复制选中节点及其子树
  │   - 框选 + Delete 删除选中
  ├─ 连线编辑：
  │   - 从子节点输出引脚拖到父节点输入引脚
  │   - 连线颜色：绿色=子节点顺序、蓝色=Decorator 连接、黄色=Service 连接
  │   - 拖拽连线到空白处弹出快捷创建菜单
  ├─ 子树引用：
  │   - SubTreeNode 节点：引用另一个 .ductbt 资源作为子树
  │   - 双击跳转到被引用的子树编辑
  │   - 支持子树参数（传入 Blackboard key 映射）
  └─ 节点排列：
      - 自动布局 (Auto-arrange): 按树层级自动排列节点
      - 折叠/展开: 折叠子树以简化视图
```

#### 节点属性面板 (Property Inspector)

选中节点后，右侧 Inspector 显示节点属性：

```
Composite 节点属性:
  - Node Name (可读名称，如 "Combat Logic")
  - Comment (注释，在节点上显示小图标)
  - Breakpoint 开关
  - [DynamicSelector 专有] ReEvaluationMode: InterruptOnHigherPriority | Parallel

Decorator 节点属性:
  - 装饰器类型参数 (如 Cooldown: duration=2.0s)
  - Abort 模式: None | LowerPriority | Self | Both
    (触发条件满足时是否中断低优先级分支或自身)

Condition 节点属性:
  - 条件参数 (如 range=10.0m, team=enemy)
  - UseBlackboard: bool (从 Blackboard 读取参数还是使用配置值)
  - BlackboardKey (参数来源的黑板键名)
  - InvertCondition: bool (取反)

Action 节点属性:
  - 行动参数 (如 speed=5.0m/s, arrivalDistance=1.0m)
  - TargetSource: Self | BlackboardKey | NearestEnemy | Custom
  - Timeout: float (行动超时)

Service 节点属性:
  - TickInterval: float (0 = 每帧)
  - StartDelay: float
  - Service 特定参数
```

#### 实时调试 (Real-Time Debug Overlay)

运行时在编辑器中可视化行为树执行状态：

```
调试功能:
  ├─ 活跃节点高亮 (Active Node Highlight):
  │   - 当前正在执行的节点用绿色脉冲边框标记
  │   - Running 节点用黄色
  │   - 最近完成的节点显示淡出动画
  ├─ 执行轨迹 (Execution Trace):
  │   - 画布侧边显示最近 N 次 Tick 的节点执行序列
  │   - 时间线视图：水平显示每次 Tick 访问了哪些节点
  ├─ 变量监视 (Blackboard Watch):
  │   - Inspector 中实时显示 Blackboard 值
  │   - 值变化时高亮闪烁
  ├─ 断点支持 (Breakpoints):
  │   - 在任意节点上设置断点
  │   - 命中断点时暂停游戏，Inspector 显示当前上下文
  │   - 单步执行: Step Over (继续到下一个节点) / Step Into (进入子树)
  │   - 条件断点: 如 "仅当 TargetEntity == Player 时中断"
  ├─ 统计信息 (Execution Stats):
  │   - 每个节点的执行次数 / Success 次数 / Failure 次数 / 平均执行时间
  │   - 帮助识别性能瓶颈和逻辑问题
  └─ 远程调试:
      - 编辑器通过 TCP/IP 连接到运行中的游戏进程
      - 在编辑器中实时查看和调试 AI
```

#### 行为树版本控制 (Diff & Merge)

行为树以结构化文本格式序列化，支持版本控制友好的比较与合并：

```
.ductbt 资源格式（YAML 或 JSON）:
  behaviorTree:
    name: "Guard_AI"
    root:
      type: Selector
      children:
        - type: Sequence
          comment: "Combat response"
          children:
            - type: Condition
              conditionType: IsEnemyVisible
            - type: Action
              actionType: ChaseTarget
              params: { speed: 5.0 }
        - type: Sequence
          comment: "Default patrol"
          children:
            - type: Action
              actionType: Patrol

Diff 策略:
  - 基于节点 ID（UUID）的语义化 Diff（非逐行文本）
  - 识别变更类型: NodeAdded / NodeRemoved / NodeMoved / NodeParamsChanged / LinkChanged
  - Diff 可视化: 并排显示，绿色=新增、红色=删除、黄色=修改

Merge 策略:
  - 三路合并 (Three-Way Merge): 基于公共祖先版本
  - 冲突检测:
    - 同一节点被两人修改 → 冲突
    - 同一连线被删除 + 修改 → 冲突
    - 不同子树的不同修改 → 自动合并
  - 冲突解决界面: 图形化展示冲突节点，选择保留 A/B/两者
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

**Tick 调度**：并非所有 Agent 每帧 Tick。距离玩家远的 Agent 使用更低的 Tick 频率（见 AI LOD 系统）。

**子树并发**：Parallel 节点使用协程式调度——所有子节点在同一帧内依次 Tick（非真正的多线程）。对于真正需要并发的场景（如移动+播放动画同时进行），使用 Service 或 RunParallel 装饰器。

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

**黑板层级 (Blackboard Hierarchy)**：

```
黑板继承关系:
  Agent Blackboard (私有)
    ├─ 继承自 Behavior Tree 默认值
    └─ 共享黑板引用 (可选，用于小队共享信息)

SquadBlackboard (小队黑板):
  "AlertTarget" → Entity          // 被所有队员共享
  "SquadFormation" → FormationType
  "SquadObjective" → ObjectiveType
```

**黑板键类型系统**：

```
BlackboardKey 类型:
  - Bool
  - Int / Float
  - String / Name
  - Vector (float3)
  - Entity (Entity handle)
  - Object (typed resource reference)
  - Enum (enum class)
  - Struct (自定义嵌套结构)
  - Array<T> (动态数组)

黑板键值校验:
  - 行为树加载时验证所有引用的 Blackboard key 是否存在且类型匹配
  - 缺失 key 或类型不匹配 → 编译时报错（编辑器）或降级行为 + 警告（运行时）
```

---

### GOAP (Goal-Oriented Action Planning) — 未来扩展

GOAP 是一种替代行为树的 AI 决策架构，适合行为复杂且难以手工穷举的场景。

#### 架构概述

```
GOAP System:
  输入:
    - WorldState: 当前世界状态 (从 Blackboard + Perception 提取)
    - Goals: 目标列表 (Agent 想要达到的世界状态)
    - Actions: 可用行动列表 (每个行动有前置条件和效果)
    - Planner: A* 搜索行动空间

  输出:
    - ActionPlan: 有序行动序列 (从当前状态到目标状态)
    - 执行层逐行动执行，每帧重新评估计划有效性
```

#### Action 定义

```
GOAPAction:
  name: string                    (如 "AttackEnemy")
  cost: float                    (执行成本，用于 A* 路径选择)
  
  preconditions: WorldState[]    (行动执行前必须满足的条件)
    例: [ ("HasWeapon", true), ("EnemyInRange", true) ]
  
  effects: WorldState[]          (行动完成后对世界状态的改变)
    例: [ ("EnemyAlive", false), ("AlertLevel", +1) ]
  
  duration: float                (预计执行时间)
  isInterruptible: bool          (执行中是否可被更高优先级计划中断)
  
  proceduralCheck: function      (运行时条件检查，如 "是否有足够弹药？")
  proceduralEffect: function     (运行时效果，如 "生成伤害事件")

WorldState 格式:
  key-value pairs: { "Health": 85, "HasWeapon": true, "EnemiesVisible": 2 }
  世界状态是一个平面化的 hash map，所有 key 必须在编译时注册
```

#### Goal 定义

```
GOAPGoal:
  name: string                   (如 "EliminateThreats")
  priority: float                (动态优先级)
  
  desiredState: WorldState       (目标世界状态)
    例: [ ("EnemiesVisible", 0) ]
  
  priorityFunction: function     (运行时计算优先级)
    例: priority = threatLevel * 10 + (100 - health) * 0.5
    血量越低 → 生存类 Goal 优先级越高
    敌人威胁越大 → 战斗类 Goal 优先级越高

Goal 示例:
  "Survive":       desiredState = { "Health": ">30%", "InDanger": false }
  "EliminateThreat": desiredState = { "EnemiesVisible": 0 }
  "Patrol":         desiredState = { "PatrolComplete": true }
  "Reload":         desiredState = { "AmmoFull": true }
  "Investigate":    desiredState = { "UnknownSoundInvestigated": true }
```

#### Planner — A* 搜索行动空间

```
GOAPPlanner:
  状态空间:
    节点 = WorldState
    边 = GOAPAction (preconditions 满足时可用)
  
  A* 启发式:
    h(state) = distanceToGoal(state, desiredState)
    distanceToGoal = 不匹配的 world state key 数量 (简单版本)
                   或加权不匹配度 (复杂版本，考虑每个 key 的重要性)
  
  搜索:
    1. openSet = {currentWorldState}
    2. 从 openSet 中取出 f = g + h 最小的状态
    3. 找到所有 preconditions 满足的 Actions
    4. 对每个 Action:
       newState = ApplyEffects(state, action.effects)
       if newState matches desiredState → 找到计划
       else → 加入 openSet
    5. 重复直到找到计划或 openSet 为空 (无解)
    6. 返回行动序列 [Action1, Action2, Action3, ...]
  
  搜索限制:
    maxPlanLength: int (最大行动数，如 10)
    maxSearchTime: float (最大搜索时间，如 5ms)
    超过限制 → 返回当前最佳部分计划，剩余部分重规划
```

#### GOAP vs Behavior Tree 适用场景

| 维度 | Behavior Tree | GOAP |
|------|--------------|------|
| 可预测性 | 高（设计者完全控制） | 中（规划结果可能出乎意料） |
| 行为复杂性 | 适合中等复杂度 | 适合高复杂度、开放性问题 |
| 设计工作量 | 需手工构建每个分支 | 只需设计 Actions + Goals |
| 突发应对 | 需预设所有分支 | 自动组合 Actions 应对 |
| 调试难度 | 低（可视化执行路径） | 高（需理解规划器决策） |
| 性能 | 低开销 | 中等开销（A* 搜索） |
| 适合场景 | 守卫、巡逻、Boss 战 | 开放世界 NPC、生存 AI、策略游戏单位 |

**Duct Engine 策略**：行为树为主，GOAP 为补充。单个 Agent 可选择使用行为树或 GOAP，不应同时使用两者。GOAP 通过 `GOAPAgentComponent` + `GOAPPlannerSystem` 实现，与行为树共享 Blackboard 和 Action 基础设施。

---

## 编队系统 (Formation System)

### 编队类型

```
Formation Types:

  Line (横队):
    Agent 沿横向排成一行
    用途: 正面交火、封锁通道
    排列: 等间距，面向 leader 朝向
    ```
    A A A A A
        ↑ leader
    ```

  Wedge (楔形):
    Leader 在尖端，成员向后展开成 V 形
    用途: 突击阵型、穿过狭窄区域
    ```
        A
       A A
      A A A
    ```

  VShape (V 字形):
    类似 Wedge 但 leader 在中间
    用途: 防御阵型、护送
    ```
    A     A
     A   A
       L
    ```

  Circle (圆形):
    Agent 围绕中心点排列
    用途: 防御、包围、仪式
    ```
      A A A
     A     A
      A A A
    ```

  Column (纵队):
    Agent 排成一列
    用途: 快速行进、通过狭窄走廊
    ```
    A
    A
    A
    A
    ```

  Custom (自定义):
    模板文件定义每个 slot 的相对位置
    用途: 特殊队形（如方阵、多层防御圈）
```

### Slot 分配

```
Slot Assignment:
  1. 基于 Formation Type 和 spacing 计算 N 个 Slot 位置
     slotPositions[i] = leader.position + formationOffset[i] * leader.rotation
  
  2. Slot 分配策略:
     - ByIndex: 每个 Follower 指定固定 index
     - NearestSlot: 每个 Follower 分配到最近的空 slot
     - SpeedSorted: 越快的 Agent 分配到越靠外的 slot
     - RoleBased: 按角色分配 (如坦克Type → 前排, 治疗型 → 后排)
  
  3. 动态重分配:
     - Agent 加入/离开编队 → 重新分配受影响的 slot
     - 编队类型切换 → 全部重新分配
```

### 编队移动

```
FormationMovement:
  Leader:
    - 按照自己的寻路/行为树正常移动
    - 速度受限于编队中最慢的成员 (formationSpeed = min(all member maxSpeeds))
    - 转弯时考虑编队宽度，避免末端成员被甩到障碍物上

  Follower:
    ```
    Component FormationFollower:
      leader: Entity
      slotIndex: int
      targetSlot: SlotPosition (世界空间)
      formationSpeed: float
    ```
  
  Movement System:
    1. 每帧根据 leader 的 position + rotation 更新 targetSlot 世界位置
    2. Follower 使用 Steering (Seek + Separation + ObstacleAvoidance) 移向 targetSlot
    3. 如 targetSlot 在 NavMesh 外 → 为该 follower 单独寻路到最近的 NavMesh 位置
    4. 如 follower 距离 targetSlot > rejoinThreshold (如 10m) → 触发重新寻路

  Formation Maintenance During Pathfinding:
    - Leader 寻路使用标准 A*，考虑编队宽度 (agentRadius * formationWidth)
    - 路径宽度检测: 确保整条路径有足够宽度容纳编队
    - 遇到窄通道 → 临时切换为 Column 编队，通过后恢复原编队
    - 遇到不可通过区域 → Follower 独立寻路绕过后重新加入编队
```

---

## 人群模拟 (Crowd Simulation)

大量 Agent 时使用简化的 Steering + Flow Field 寻路，降级渲染（LOD）。

### 基于 Flow Field 的人群寻路

当同屏 Agent 数量超过阈值（如 > 50），切换个体寻路为 Flow Field + 个体 Steering：

```
ContinuumCrowds 风格的 Flow Field:

Phase 1: 构建密度场 (Density Field)
  1. 将空间离散化为 grid (cellSize 如 1.0m)
  2. 每个 cell 的计算密度:
     density = Σ (Agent 对该 cell 的贡献)
     单个 Agent 贡献 = gaussianKernel(distance, agentRadius)
  
Phase 2: 构建速度场 (Velocity Field)
  1. 基于密度场计算每个 cell 的最优速度
  2. 速度 = 指向目标的单位向量 * (1 - density/densityMax) * maxSpeed
  3. 目标区域 (Goal) 的 cell → velocity 指向 goal

Phase 3: 动态势场 (Dynamic Potential Field)
  1. 从 Goal 向外扩散计算 Eikonal 方程
  2. 每个 cell 的 cost = 1.0 / (1.0 - density)  (密度越高 cost 越大)
  3. 势场梯度指引 Agent 沿最低 cost 方向移动

Phase 4: Agent 移动
  1. 每个 Agent 查询所在 cell 的速度方向
  2. 叠加个体 Steering (Separation, ObstacleAvoidance)
  3. 最终速度 = Lerp(flowVelocity, steeringVelocity, individualWeight)
```

### 密度管理 (Density Management)

```
Density Management:
  目标: 防止单区域 Agent 过于集中（避免踩踏、穿透、性能热点）

  区域容量:
    maxAgentsPerArea: int (如 每 10m² 最多 15 个 Agent)
  
  超出容量处理:
    1. 拒绝: 新 Agent 寻路时将该区域标记为 blocked (高 cost)
    2. 分流: 现有 Agent 被推向外围（密度梯度力）
    3. 降级: 超出容量区域内的 Agent 停用个体 Steering，只使用 Flow Field

  瓶颈检测 (Bottleneck Detection):
    检测 Agent 流动率显著下降的区域（如门口、走廊）
    → 临时放宽 Separation 力 → 允许更多 Agent 通过
    → 或触发 Lane Formation (见下文)
```

### Lane Formation（通道形成）

高密度相向而行的人群自然形成通道：

```
Lane Formation:
  检测: 同一区域内存在反向移动的 Agent 群组
  
  处理:
    1. 按移动方向将 Agent 分为 Group(左行) 和 Group(右行)
    2. 对每组的 Flow Field 施加横向偏移:
       leftGroup → 偏好左侧 cell
       rightGroup → 偏好右侧 cell
    3. 偏移量随密度增大而增大
  
  结果: Agent 自动分为左右两列，相向移动时互不阻挡
```

### 紧急行为 (Emergency Evacuation)

```
Emergency Evacuation:
  触发: 全局事件 (如火灾、爆炸) → AlertSystem 广播 Emergency
  行为变化:
    1. 行为树: 所有 Agent 切换到 "Evacuate" 子树
       (中断当前任务，忽略战斗/巡逻)
    2. 寻路: 目标改为最近的 Exit Point (预定义出口标记)
    3. 移动: Separation 权重降低，maxSpeed 提高 1.3x
    4. 密度管理: 容量限制放宽 (允许略微拥挤)，但增加 panic 随机扰动
    5. 出口分配: 根据出口容量均衡分配 Agent (避免全部涌向同一出口)
    
  Panic 参数:
    panicLevel: float (0=none, 1=max)
    影响: 移动速度 + 随机扰动、反应时间延迟、碰撞穿透概率
```

---

## AI LOD 系统

根据 Agent 与玩家/摄像机的距离，动态调整 AI 更新频率和行为复杂度：

### LOD 层级

```
AI LOD Levels:

  LOD 0 — Full (距离 < nearDistance, 如 0-50m):
    ├─ 行为树: 每帧完整 Tick
    ├─ 寻路: 标准 A* (需要时)
    ├─ 感知: 完整视觉锥体采样 (高密度射线)
    ├─ 移动: PathFollowing + Steering + ORCA
    ├─ 动画: 全身完整动画
    └─ 更新频率: 每帧

  LOD 1 — Simplified (距离 nearDistance ~ midDistance, 如 50-150m):
    ├─ 行为树: 简化为有限状态机 (离线将 BT 编译为 FSM)
    ├─ 寻路: 简化 A* (更大的多边形粒度，不重建细粒度路径)
    ├─ 感知: 简化视觉 (仅距离+朝向检查，不做 FOV 射线采样)
    ├─ 移动: PathFollowing + 简化 Steering (仅 ObstacleAvoidance，不计算 ORCA)
    ├─ 动画: 上半身简化 / 低帧率动画采样
    └─ 更新频率: 每 5 帧 (12Hz @60fps)

  LOD 2 — Basic (距离 midDistance ~ farDistance, 如 150-400m):
    ├─ 行为树: 停用，仅保留基础巡逻/闲置逻辑
    ├─ 寻路: Flow Field 跟随 (不个体寻路)
    ├─ 感知: 停用 (远距离无法有效感知)
    ├─ 移动: 沿 Flow Field 方向移动，无 Steering
    ├─ 动画: 仅下半身移动动画，无上半身
    └─ 更新频率: 每 20 帧 (3Hz @60fps)

  LOD 3 — Frozen (距离 > farDistance, 如 400m+):
    ├─ 行为树: 完全停用
    ├─ 寻路: 不执行
    ├─ 感知: 不执行
    ├─ 移动: Agent 冻结在最后位置
    ├─ 动画: 不更新
    └─ 更新频率: 仅在 LOD 级别切换时更新
```

### LOD 过渡

```
LOD Transition:
  升/降级条件:
    - 距离跨过阈值 → 触发 LOD 变更
    - 特殊标记 Agent (AlwaysFullLOD) → 强制 LOD 0 (如 Boss、剧情关键 NPC)
    - 正在战斗的 Agent → 最低 LOD 1 (战斗需要反应)
    - 可见性: 在玩家视野内的 Agent → 最低 LOD 1 (玩家可能看到)
  
  平滑过渡:
    - LOD 降级时: 行为状态序列化保存 (如当前巡逻点索引、记忆列表)
    - LOD 升级时: 状态恢复 + 重规划 (如重新寻路到原目标)
    - 过渡延迟: 离开阈值后等待 holdTime (如 2s) 再降级 (防止来回抖动)
  
  动画 LOD 耦合:
    LOD 0: AnimationSystem 更新骨骼，蒙皮 GPU skinning
    LOD 1: AnimationSystem 更新骨骼，简化为关键帧插值
    LOD 2: 不更新骨骼，使用最后姿势的静态 mesh
    LOD 3: 不渲染 (被 Renderer LOD 剔除)
```

---

## AI 调试与可视化

### NavMesh 渲染

```
NavMesh Debug Rendering (Console: ai.nav_show):

  模式:
    ai.nav_show 0    → 关闭
    ai.nav_show 1    → 显示可行走多边形 (绿色半透明)
    ai.nav_show 2    → 显示多边形边界 (白色线框)
    ai.nav_show 3    → 显示邻接关系 (多边形间连线)
    ai.nav_show 4    → 显示 Tile 边界 (不同颜色区分 Tile)

  附加 Overlay:
    ai.nav_show_areas    → 按 AreaType 着色:
      绿色 = Walkable
      黄色 = Grass
      蓝色 = Road
      浅蓝 = Water_Shallow
      红色 = Slope_Steep / OffMeshLink
  
  ai.nav_show_obstacles  → 显示动态障碍包围盒 (红色)
  ai.nav_show_offmesh    → 显示离网链接 (黄色虚线弧线，Bidirectional=双箭头)
  ai.nav_show_path       → 显示当前选中 Agent 的路径 (青色线 + 路径点球)
```

### AI Agent 调试

```
Agent Debug (Console: ai.debug_agent <EntityID | "nearest">):

  显示内容 (3D 世界叠加):
    ├─ 路径线 (Path Line):
    │   青色折线: 当前 A* 路径
    │   路径点: 青色小球 (waypoint), 大球 (当前目标 waypoint)
    │   
    ├─ 行为树状态 (BT State Overlay):
    │   Agent 头顶悬浮文字:
    │   "BT: Guard_AI"
    │   "Active: Selector > Sequence > ChaseTarget [Running]"
    │   活跃节点对应的实体高亮
    │   
    ├─ 感知范围 (Perception Display):
    │   视野锥体: 半透明三角形 (Sight cone, 颜色随检测状态变化)
    │     - 白色: 无目标
    │     - 红色: 检测到敌对目标
    │     - 黄色: 目标被遮挡
    │   听觉范围: 半透明圆环 (Hearing range)
    │   视觉射线: 从 Agent 眼睛到目标的彩色射线
    │     - 绿色: 可见
    │     - 红色: 被遮挡
    │   
    ├─ 记忆显示 (Memory Display):
    │   已知目标最后位置: 半透明图标 (头像) + 置信度环 (越大越确定)
    │   目标预测位置: 虚线圆 (半径 = 预测误差)
    │   威胁等级: 颜色 (绿→黄→红)
    │   
    ├─ Steering 力向量:
    │   青色箭头: Seek 方向
    │   红色箭头: Separation 力
    │   黄色箭头: Obstacle Avoidance 力
    │   绿色箭头: 最终合速度
    │   
    └─ 状态文本:
        "Speed: 4.2m/s | LOD: 0 | Team: 2"
        "Blackboard: Target=Player_01 | AlertLevel=0.8"

  面板信息 (Editor Panel):
    ├─ Blackboard 完整键值表 (实时刷新)
    ├─ AIMemory 目标列表 (可展开看详情)
    ├─ Behavior Tree 执行统计 (每个节点的执行次数/时间)
    └─ 当前 Plan/Goal (如果使用 GOAP)
```

### 控制台命令 (Console Commands)

```
AI 调试控制台命令:

  ai.nav_show <mode>              — NavMesh 显示模式 (0-4)
  ai.nav_show_areas <bool>        — 按区域类型着色
  ai.nav_show_obstacles <bool>    — 显示动态障碍
  ai.nav_show_offmesh <bool>      — 显示离网链接
  ai.nav_show_path <bool>         — 显示调试 Agent 的路径

  ai.debug_agent <id|nearest>     — 选择调试的 Agent (0 = 清除)
  ai.debug_agent_clear            — 清除所有 Agent 调试

  ai.bt_debug <bool>              — 行为树实时调试开关
  ai.bt_breakpoint <nodePath>     — 添加/移除断点
  ai.bt_step                       — 单步执行选中 Agent 的行为树
  ai.bt_list_nodes                — 列出当前调试 Agent 的行为树节点路径

  ai.perception_show <bool>       — 显示选中 Agent 的感知可视化

  ai.lod_override <level>         — 强制所有 Agent 使用指定 LOD 级别 (-1=自动)
  ai.lod_stats                    — 显示当前各 LOD 级别的 Agent 数量

  ai.pause <bool>                 — 暂停/恢复所有 AI 更新
  ai.stats                        — 显示 AI 系统性能统计
                                      (每个 System 的 CPU 时间、Agent 数量、寻路请求数)

  ai.rebuild_navmesh <bounds>     — 手动触发 NavMesh 指定区域重建
  ai.reload_bt <assetPath>        — 热重载指定行为树资源 (所有使用该 BT 的 Agent 即时更新)
```

### 性能仪表板 (AI Profiler Overlay)

```
AI Profiler Overlay (ai.profiler 1):
  显示:
    ┌─────────────────────────────────────┐
    │ AI Systems              CPU (ms)    │
    │ ├─ PerceptionSystem      0.85       │
    │ ├─ BehaviorTreeSystem    2.30       │
    │ ├─ PathfindingSystem     0.42       │
    │ ├─ MovementSystem        1.10       │
    │ ├─ FormationSystem       0.15       │
    │ └─ CrowdFlowField        0.55       │
    ├─────────────────────────────────────┤
    │ Agent Count:  342                    │
    │   LOD 0: 12   LOD 1: 45             │
    │   LOD 2: 120  LOD 3: 165            │
    │ Path Requests: 8 queued / 3 active  │
    │ NavMesh Tiles: 47 loaded / 256 max  │
    │ Blackboard writes: 2,340/frame      │
    └─────────────────────────────────────┘
```

---

## ECS 集成

### AI 相关 Component 全览

```
AI Components (完整列表):

  ┌─── Agent 身份 ────────────────────────────┐
  │ AIAgent:                                  │
  │   behaviorTree: ResourceHandle<BehaviorTree>
  │   navAgentParams: NavAgentParams          │
  │   maxSpeed: float                         │
  │   team: int (阵营)                        │
  │   lodLevel: AILODLevel (运行时LOD级别)    │
  │   alwaysFullLOD: bool (强制LOD 0)         │
  │   isActive: bool (全局AI开关)             │
  ├───────────────────────────────────────────┤
  │ AIState:                                  │
  │   currentState: string (如 "Patrol")      │
  │   previousState: string                   │
  │   stateStartTime: float                   │
  │   alertLevel: float (0~1)                 │
  │   emotionState: EmotionType               │
  ├─── 黑板 ──────────────────────────────────┤
  │ Blackboard:                               │
  │   variables: map<string, BlackboardValue> │
  │   sharedBlackboard: Blackboard* (可选)    │
  │   defaultValues: Blackboard* (BT默认值)   │
  ├─── 寻路/移动 ─────────────────────────────┤
  │ PathFollower:                             │
  │   path: PathResult                        │
  │   currentWaypointIndex: int               │
  │   speed: float                            │
  │   arrivalDistance: float                  │
  │   lookAheadDistance: float                │
  ├───────────────────────────────────────────┤
  │ Steering:                                 │
  │   activeBehaviors: SteeringType[]         │
  │   weights: float[SteeringType]            │
  │   neighborRadius: float                   │
  │   separationWeight: float                 │
  ├───────────────────────────────────────────┤
  │ FormationFollower:                        │
  │   leader: Entity                          │
  │   slotIndex: int                          │
  │   targetSlot: float3 (世界空间)           │
  │   formationSpeed: float                   │
  ├───────────────────────────────────────────┤
  │ FormationLeader:                          │
  │   formationType: FormationType            │
  │   spacing: float                          │
  │   followers: Entity[] (运行时跟踪)        │
  │   formationWidth: float                   │
  ├─── 感知 ──────────────────────────────────┤
  │ AIPerception:                             │
  │   sight: AISight                          │
  │   hearing: AIHearing                      │
  │   detectionInterval: float                │
  │   lastDetectionTime: float                │
  ├───────────────────────────────────────────┤
  │ AIMemory:                                 │
  │   knownTargets: AIMemoryEntry[]           │
  │   lastKnownPositions: map<Entity, TimedPosition>
  │   investigationPoints: InvestigationPoint[]
  │   threatHistory: ThreatRecord[]           │
  │   memoryDuration: float                   │
  ├─── 障碍 ──────────────────────────────────┤
  │ NavObstacle:                              │
  │   shape: Box | Sphere | Cylinder          │
  │   carve: bool                             │
  │   isMoving: bool (运行时标记)             │
  │   lastCarvePosition: float3 (缓存)        │
  ├─── GOAP (未来) ───────────────────────────┤
  │ GOAPAgent:                                │
  │   availableActions: GOAPAction[]          │
  │   goals: GOAPGoal[]                       │
  │   currentPlan: ActionPlan?                │
  │   worldState: WorldState                  │
  │   planInterval: float                     │
  └───────────────────────────────────────────┘
```

### AI Systems 执行顺序

```
System Execution Order (在 ECS Update Stage 内):

Frame Begin:
  │
  ├─[1] AI LOD Update System ─────────────────────────────
  │     根据距离更新每个 Agent 的 lodLevel
  │     管理 LOD 过渡状态 (进入/离开延迟)
  │     输入: Transform, LOD settings
  │     输出: updated AIAgent.lodLevel
  │
  ├─[2] Perception System ────────────────────────────────
  │     LOD 0: 完整视觉锥体采样 + 听觉 + 记忆更新
  │     LOD 1: 简化视觉 (距离+朝向) + 听觉
  │     LOD 2+: 跳过
  │     输入: AIPerception, Transform, Physics world
  │     输出: updated AIMemory, Blackboard writes
  │
  ├─[3] Sensory Fusion System ────────────────────────────
  │     融合视觉/听觉/记忆 → 统一态势感知
  │     告警传播 (同队共享)
  │     输入: AIMemory, Blackboard
  │     输出: updated Blackboard (Target, Alert...)
  │
  ├─[4] Behavior Tree System ─────────────────────────────
  │     LOD 0: 完整 BT Tick
  │     LOD 1: 简化 FSM
  │     LOD 2+: 跳过
  │     输入: BehaviorTree, Blackboard
  │     输出: Blackboard writes (MoveTarget, AttackTarget...)
  │
  ├─[5] GOAP Planner System (future) ─────────────────────
  │     规划行动序列 (A* 搜索)
  │     输入: GOAPAgent, Blackboard
  │     输出: ActionPlan
  │
  ├─[6] Pathfinding Request System ───────────────────────
  │     收集所有 Agent 的寻路请求
  │     调整、异步分发到 NavMesh Query
  │     输入: Blackboard["MoveTarget"], Transform
  │     输出: PathFollower.path (pending/complete)
  │
  ├─[7] Path Following System ────────────────────────────
  │     LOD 0/1: 标准路径跟随
  │     LOD 2: 简化跟随 (只跟 Flow Field)
  │     输入: PathFollower, Transform
  │     输出: preferredVelocity
  │
  ├─[8] Steering System ──────────────────────────────────
  │     计算 Steering force (Seek/Flee/Separation/...)
  │     输入: Steering components, nearby Agents
  │     输出: steeringVelocity
  │
  ├─[9] ORCA Avoidance System ────────────────────────────
  │     LOD 0: 完整 ORCA
  │     LOD 1: 简化避障 (仅 Obstacle Avoidance)
  │     LOD 2+: 跳过
  │     输入: preferredVelocity, steeringVelocity, 邻居
  │     输出: optimalVelocity → velocity component
  │
  ├─[10] Formation Movement System ───────────────────────
  │     更新编队 slot 位置, 移动 follower
  │     输入: FormationLeader, FormationFollower
  │     输出: follower preferredVelocity
  │
  ├─[11] Crowd Flow Field System ─────────────────────────
  │     高密度 Agent (> 阈值) 的流场计算
  │     输入: Agent positions, goals, density
  │     输出: flowFieldVelocity
  │
  ├─[12] NavObstacle System ──────────────────────────────
  │     检测移动障碍物，触发 NavMesh 局部重建
  │     输入: NavObstacle, Transform
  │     输出: dirty tile requests
  │
  └─[13] AI Debug System ─────────────────────────────────
        Only in DUCT_DEBUG / DUCT_DEVELOPMENT
        收集调试可视化数据 (路径、感知、BT状态)
        输入: 所有 AI components
        输出: debug draw requests
```

### 数据流图

```
                         ┌─────────────────────────┐
                         │     Physics World        │
                         │ (Colliders, Raycasts)    │
                         └───────────┬─────────────┘
                                     │
                    ┌────────────────┼────────────────┐
                    │                │                │
                    ▼                ▼                ▼
            ┌──────────┐    ┌──────────────┐   ┌──────────┐
            │ AISight  │    │  AIHearing   │   │ Audio    │
            │ (视觉)   │    │  (听觉)      │◄──│ Events   │
            └────┬─────┘    └──────┬───────┘   └──────────┘
                 │                 │
                 ▼                 ▼
            ┌──────────────────────────┐
            │    AIMemory + Fusion     │
            │ (记忆存储 + 感官融合)     │
            └────────────┬─────────────┘
                         │ write ("Target", "AlertLevel"...)
                         ▼
                ┌─────────────────┐
                │   Blackboard    │◄────── Behavior Tree Services (periodic update)
                │ (键值存储)       │◄────── Blueprint / Lua scripts
                └────────┬────────┘
                         │ read/write
                         ▼
            ┌──────────────────────────┐
            │  Behavior Tree / GOAP    │
            │  (决策层)                 │
            └────────────┬─────────────┘
                         │ write ("MoveTarget", "AttackTarget"...)
                         ▼
                ┌─────────────────┐
                │   Blackboard    │
                └────────┬────────┘
                         │ read
        ┌────────────────┼─────────────────┐
        │                │                 │
        ▼                ▼                 ▼
┌──────────────┐  ┌──────────────┐  ┌──────────────┐
│ Pathfinding  │  │  Formation   │  │   Combat     │
│ (A* / NavMesh)│  │  Movement    │  │   (外部系统) │
└──────┬───────┘  └──────┬───────┘  └──────────────┘
       │                 │
       ▼                 ▼
┌──────────────────────────────────────┐
│         Movement Layer               │
│  PathFollowing + Steering + ORCA     │
└──────────────────┬───────────────────┘
                   │ velocity
                   ▼
          ┌─────────────────┐
          │  Transform       │
          │  (最终位置更新)   │
          └─────────────────┘
```

**关键数据流说明**：
- 感知系统只写入 Blackboard，不直接驱动行为——行为树通过读取 Blackboard 获知世界状态
- 行为树/GOAP 只写入意图（"想去哪""想攻击谁"），不直接控制移动——移动系统读取 Blackboard 执行意图
- Blackboard 是感知→决策→执行的唯一数据通道，保证解耦
- Team 信息通过 Blackboard 共享实现协同（"敌人在这"在队伍黑板中同步）

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Recast/Detour | 行业标准，开源，性能好 |
| 行为树而非状态机 | 可组合、可复用、易调试、可视化编辑 |
| 黑板模式 | 行为树与 Agent 解耦，数据驱动 |
| ORCA 避障 | 平滑避让，支持大量 Agent |
| ECS 集成 | AI 与其他系统统一调度，可序列化 |
| 行为树为主、GOAP 为辅 | 行为树覆盖80%用例，GOAP仅在开放世界复杂行为时使用 |
| 分层寻路 (Hierarchical A*) | 大世界远距离寻路性能保障 |
| Flow Field 人群寻路 | 高密度 Agent 时个体 A* 不划算，流场 O(1) 每个 Agent |
| AI LOD 系统 | 远处 Agent 不做完整 AI，性能随距离优雅降级 |
| 可视化行为树编辑器 | 设计者无需写代码即可构建 AI 行为，所见即所得 |
| Service 节点 | 行为分支活跃时持续更新 Blackboard，比每帧 Condition 节点 Tick 更高效 |
| Dynamic Selector | 支持条件变化时立即切换行为，而非等待当前行为完成 |
| 感官融合 | 多感官信息统一处理，避免视觉/听觉矛盾导致的 AI 行为抖动 |
| 记忆系统含位置预测 | 目标被遮挡后 AI 行为合理（移动到预测位置而非原地发呆） |
| 黑板层级（Agent + Squad） | 支持个体和团队信息共享，编队/协同作战场景必需 |
| Off-mesh Link 丰富类型 | 跳跃/攀爬/传送是3D游戏导航的基础需求，不能只用平面寻路 |
| NavMesh Tile Streaming | 开放世界不能一次性加载全部 NavMesh，流式加载是刚需 |
| 动态 Tile 重建 | 可破坏场景 + 移动障碍物要求 NavMesh 运行时修改能力 |

---

## 被依赖

- `11-editor.md` — 行为树编辑器、NavMesh 可视化
- `21-blueprint.md` — 行为树节点可调用蓝图函数
- `22-sequencer.md` — Sequencer 可控制 AI 开关
- `05-scene-world.md` — AI Agent 作为场景实体，依赖空间查询
- `07-physics.md` — 感知系统依赖物理射线，NavMesh 生成依赖碰撞几何
- `08-animation.md` — 行为树 PlayAnimation 节点驱动动画系统，AI LOD 与动画 LOD 耦合
- `10-scripting.md` — 行为树 CallBlueprint/CallLua 节点调用脚本逻辑
- `09-audio.md` — AI 听觉依赖音频系统的事件广播
