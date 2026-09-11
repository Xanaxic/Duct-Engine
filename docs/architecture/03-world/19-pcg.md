---
id: pcg
layer: 7
title: PCG
status: planned
group: world
cmake_targets: []
depends_on: [ecs, scene, resource, terrain]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: Procedural Content Generation

## 职责

提供程序化内容生成框架：规则定义、空间采样、依赖图执行。覆盖：植被散布、建筑放置、道路生成、地下城生成、道具摆放、生物群系过渡、语法驱动建筑生成。

**核心理念**：PCG 不是单独的功能，而是一个**可组合的生成管线**，类似于 Houdini 节点图或 Unreal PCG Framework。整个系统围绕三个支柱构建：(1) 基于 DAG 的可视化节点图编辑器，(2) 确定性的种子层次体系确保可复现，(3) 离线烘焙与运行时增量生成双模式。

## 依赖

- `04-ecs.md` — 生成结果（Entity + Component）写入 World
- `05-scene-world.md` — 空间查询（哪里适合放置什么）
- `06-resource.md` — 资源引用
- `17-terrain.md` — 地形数据作为输入
- `02-core-foundation.md` — Math（采样、噪声函数）

---

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **DAG 节点图** | 所有生成逻辑建模为有向无环图中的节点，节点间通过 PCGPoint 数据流通信 |
| **确定性可复现** | 给定相同输入参数和种子，生成结果永远一致；种子从世界级逐层派生 |
| **离线 + 运行时双模式** | 编辑器 Cook 阶段离线烘焙到场景文件；运行时增量生成支持无尽世界流式加载 |
| **ECS 一等公民** | PCG 生成的 Entity 与手动放置的 Entity 完全平等——相同的 Component、相同的 System、可在编辑器中选择和编辑 |
| **可组合噪声系统** | 内置 Perlin/Voronoi/Blue Noise 等，支持分形叠加和域扭曲，90% 的自然感效果源于噪声 |
| **空间分区缓存** | 按空间网格缓存生成结果，支持增量失效和序列化，避免重复计算 |
| **编辑器所见即所得** | PCG 图在编辑器中可视化编辑，调整参数即时预览生成结果，每个节点可独立调试 |
| **帧预算可控** | 运行时生成按帧预算执行，支持分帧生成和优先级调度，不阻塞主循环 |

---

## 架构

### PCG Graph

```
PCG 节点图（DAG 执行）:
  数据从 Input 节点流入 → 经 Transform/Filter 节点处理 → Output 节点生成 Entity

  ┌──────────┐    ┌──────────────┐    ┌──────────────┐    ┌──────────┐
  │ Surface  │ →  │ PointSampler │ →  │ BoundsFilter │ →  │ Spawner  │
  │ Sampler  │    │ (Random)     │    │ (on terrain) │    │ (Entity) │
  └──────────┘    └──────────────┘    └──────────────┘    └──────────┘
```

### 数据流

PCG Graph 中流动的数据：

```
PCGData:
  points: PCGPoint[]
  volumes: VolumeData
  attributes: map<string, variant>

PCGPoint:
  position: float3
  rotation: quat
  scale: float3
  density: float         // 0-1, 放置概率
  seed: uint32           // 逐点种子（用于随机变换）
  attributes: map<string, variant>  // "slope", "height", "biome"...
```

### PCG 图执行模型

```
执行流程:
  1. 拓扑排序 → 确定节点执行顺序
  2. 对每个节点:
     a. 检查输入引脚是否就绪（上游节点已执行）
     b. 从输入引脚拉取 PCGData
     c. 执行节点内核（采样/变换/过滤/生成）
     d. 将结果写入输出引脚
  3. Output 节点生成 Entity 并提交到 ECS World

并行执行:
  - 无依赖关系的分支可并行执行（Job System）
  - 每个节点标记是否为线程安全
  - 默认：同层节点并行，跨层节点串行
```

---

## 节点类型

### Input 节点

| 节点 | 功能 |
|------|------|
| `SurfaceSampler` | 在地面/地形表面采样点 |
| `VolumeSampler` | 在 3D 体积内采样点（地下城） |
| `SplineSampler` | 沿曲线采样点（道路/河流） |
| `LandscapeLayer` | 从地形材质层获取遮罩 |
| `ManualPoints` | 手动放置种子点 |

### Transform 节点

| 节点 | 功能 |
|------|------|
| `RandomTransform` | 给点添加随机旋转/缩放 |
| `Offset` | 偏移点位置 |
| `ProjectOnSurface` | 投影到地形表面 |
| `AlignToNormal` | 使旋转对齐表面法线 |
| `Jitter` | 偏移位置添加随机抖动 |

### Filter 节点

| 节点 | 功能 |
|------|------|
| `SlopeFilter` | 按坡度过滤（min/max 角度） |
| `HeightFilter` | 按高度过滤 |
| `DensityFilter` | 按 density 属性随机剔除 |
| `DistanceFilter` | 两点间最小/最大距离 |
| `BoundsFilter` | 剔除包围盒外的点 |
| `LayerFilter` | 按地形材质层过滤 |
| `SelfPruning` | Poisson Disk 去重（保证最小间距） |

### Output 节点

| 节点 | 功能 |
|------|------|
| `StaticMeshSpawner` | 生成 Mesh Entity（石头、树、建筑） |
| `SplineMeshSpawner` | 沿曲线生成 Mesh（栅栏、管道） |
| `BlueprintSpawner` | 生成 Prefab Entity |
| `PointCloud` | 仅输出点数据（给下游 PCG 图） |

### 节点引脚与类型安全

```
节点引脚:
  每个节点有 N 个输入引脚和 M 个输出引脚
  引脚有类型标签: "Points", "Volume", "Spline", "Attribute"

类型兼容规则:
  - Points → Points (直通)
  - Points → Volume (包围盒转换)
  - Volume → Points (内部采样)
  - Spline → Points (曲线采样)
  - Attribute → * (属性注入)

连接验证:
  - 编辑器实时检查引脚类型兼容性
  - 不兼容连接显示红色，悬停提示原因
  - 支持隐式转换节点自动插入（如 Points→Volume 自动插入 BoundsFromPoints）
```

---

## 噪声系统

PCG 大量依赖噪声函数生成自然感分布：

| 噪声 | 用途 |
|------|------|
| Perlin / Simplex | 平滑连续噪声，高度场生成 |
| Voronoi / Worley | 细胞噪声，石质纹理、生物群系边界 |
| White Noise | 纯随机 |
| Blue Noise | 视觉均匀分布（Poisson Disk 采样基础） |
| Fractal (fBm) | 叠加多层 Perlin，细节丰富 |

**噪声库**：`FastNoise2` 或自研 VL。

### 噪声组合与域扭曲

```
噪声管线（可串联）:
  NoiseNode:
    type: Perlin | Simplex | Voronoi | White | Blue
    frequency: float
    octaves: int = 1              // fBm 叠加层数
    lacunarity: float = 2.0       // 频率倍增系数
    persistence: float = 0.5      // 振幅衰减系数
    seed: uint32
    outputRemap: [min, max]       // 输出重映射到 [0, 1]

DomainWarp (域扭曲):
  对采样坐标先做一次噪声扰动，再采样主噪声
  效果: 产生更有机的、非均匀的图案
  参数:
    warpNoise: NoiseNode          // 扭曲噪声源
    warpStrength: float           // 扭曲强度（0 = 无扭曲）

// 示例：扭曲 Perlin 生成熔岩纹理
FractalPerlin(freq=0.5, octaves=4)
  → DomainWarp(Voronoi(freq=2.0), strength=0.3)
  → Remap(0.3, 0.7)
```

---

## 道路生成

### 方法：基于样条曲线 + 地形适应

```
RoadGenerator:
  输入: RoadSpline (控制点列表)
  流程:
    1. Spline 采样 → 道路中心线点序列
    2. 每个采样点:
       a. 投影到地形高度
       b. 平滑高度（道路不能太陡）
       c. 生成横截面顶点（道路宽度）
    3. Mesh 生成 (procedural mesh)
       a. 路面（asphalt 材质）
       b. 路肩/路缘
       c. UV 沿道路方向平铺
    4. 地形适配:
       a. 道路下方地形凹陷（挖路）
       b. 道路上方地形隆起（筑路）
    5. 交叉口处理: 多条路相交时生成交叉口 Mesh
```

### 曲线编辑器

在编辑器中使用 Bezier 曲线定义道路走向，所见即所得。

### 道路网络拓扑

```
RoadNetwork:
  nodes: RoadNode[]              // 交叉口/终点
  edges: RoadEdge[]              // 路段
  constraints:
    maxSlope: float = 0.15       // 最大坡度（15%）
    minTurnRadius: float = 10.0  // 最小转弯半径（米）
    maxBridgelength: float = 200.0  // 超过此长度需要桥墩

RoadNode:
  position: float3
  type: Intersection | DeadEnd | Roundabout | T_Junction | Bridge

RoadEdge:
  nodeA, nodeB: RoadNode
  spline: BezierCurve
  lanes: int                     // 车道数（默认 2）
  width: float                   // 整体路宽
  material: RoadMaterial         // asphalt / gravel / dirt
  hasSidewalk: bool
  guardrail: GuardrailMode       // None | Left | Right | Both

道路层级:
  Highway → Arterial → Collector → Local → Path
  每层的宽度、车道数、材质、路缘样式不同
  PCG 生成时先布设主干道，再填充次级道路
```

---

## 地下城生成

### 方法：模块化房间 + 走廊

```
DungeonGenerator:
  1. 生成房间：
     BSP (Binary Space Partition) 或 Random Placement
  2. 选择连接：
     Delaunay Triangulation → MST (最小生成树) + 额外边
  3. 生成走廊：L-Shaped 或 Bresenham 走廊
  4. 放置 Entity:
     每个房间 → Prefab Entity (墙壁、地面、门)
     每个走廊 → 走廊 Prefab
  5. 后处理：
     放置道具（宝箱、敌人、装饰）
```

### 地下城主题与约束

```
DungeonTheme:
  name: string                   // "Crypt", "Cave", "Fortress"
  roomTemplates: RoomTemplate[]
  corridorTemplates: CorridorTemplate[]
  propSets: PropSet[]            // 宝箱、桶、火把等
  enemySpawnTables: SpawnTable[]

DungeonConstraints:
  minRooms: int = 5
  maxRooms: int = 20
  minRoomSize: float2 = (4, 4)
  maxRoomSize: float2 = (20, 20)
  roomPadding: float = 2.0      // 房间间最小间距
  corridorWidth: float = 2.0
  maxDepth: int = 3              // BSP 分割深度
  branchingFactor: float = 0.3   // 额外边的概率（0 = 最小生成树）
  loopProbability: float = 0.4   // 生成环路的概率（非树结构）
  guaranteeMainPath: bool = true // 保证从入口到 Boss 房间的路径可达

// 可达性后验证
PostValidate(dungeon):
  entrance → BFS 遍历所有房间
  不可达房间 → 标记为 "secret" 或重新连接
```

---

## 生物群系系统

```
Biome:
  name: string
  conditions:
    temperature: [min, max]
    humidity: [min, max]
    height: [min, max]
    slope: [min, max]

  terrainMaterial: TerrainMaterial 引用
  vegetation: VegetationLayer[]
  propSpawners: PCGGraph[]
```

### 运行时选择

```
对每个空间位置:
  1. 采样温度 (从 latitude + altitude 推导或预计算纹理)
  2. 采样湿度 (从 rainfall map)
  3. 采样高度、坡度
  4. 匹配条件最符合的 Biome
```

### 生物群系参数化

```
BiomeParameters:
  // 气候
  temperature: float            // 年均温度（摄氏度）
  temperatureRange: float       // 年温差
  humidity: float               // 0=干旱, 1=湿润
  rainfall: float               // 年降水量（mm）

  // 地形偏好
  preferredHeight: [min, max]   // 海拔范围
  preferredSlope: [min, max]    // 坡度范围
  terrainRoughness: float       // 期望的地形粗糙度

  // 衍生数据
  vegetationDensity: float      // 0=稀疏, 1=茂密
  treeLineAltitude: float       // 林线高度（高于此高度无树）
  snowLineAltitude: float       // 雪线高度

// 全局气候参数
ClimateGlobals:
  baseTemperature: float        // 赤道温度
  temperatureLapseRate: float   // 温度随高度递减率（℃/km）
  latitudeEffect: float         // 纬度对温度的影响系数
  rainShadowEffect: float       // 雨影效应强度
  prevailingWindDirection: float2  // 盛行风向
```

---

## 生物群系过渡混合

当两个不同生物群系相邻时，边界处需要平滑过渡而非硬切换。过渡区由噪声驱动的遮罩控制，植被密度、地形材质、道具在两个群系之间渐进混合。

### 过渡区域计算

```
BiomeTransition:
  对每个空间位置:
    1. 计算到最近群系边界的距离 d
    2. 与 transitionWidth 比较:
       if d > transitionWidth → 纯群系 A 规则
       if d > transitionWidth → 纯群系 B 规则
       else → 混合区域

TransitionMask:
  基于噪声的过渡遮罩（避免直线边界）:
    noiseValue = FractalPerlin(worldPos * transitionFrequency, seed=biomeSeed)
    mask = smoothstep(0, transitionWidth, d + noiseValue * noiseStrength)

  效果:
    mask=0 → 纯群系 A
    mask=1 → 纯群系 B
    中间值 → 混合
```

### 混合策略

| 混合项 | 策略 | 说明 |
|--------|------|------|
| **地形材质** | Alpha blend | 两种地形材质按 mask 值线性混合 |
| **植被密度** | Cross-fade | 群系 A 的树密度随 mask 递减，群系 B 递增 |
| **植被类型** | Replacement | 过渡区内两种群系的树种同时存在，比例渐变 |
| **道具/岩石** | Threshold | mask < 0.5 用群系 A 的道具集，否则用 B |
| **地面颜色** | Gradient | 地表颜色沿过渡区平滑插值 |
| **草的高度** | Interpolation | 两种草高度按 mask 插值 |

### 过渡区配置

```
BiomeTransitionConfig:
  transitionWidth: float = 50.0      // 过渡区宽度（米）
  transitionFrequency: float = 0.05  // 噪声频率（控制边界波浪程度）
  noiseStrength: float = 0.3         // 噪声对边界的扰动强度
  blendCurve: CurveType = SmoothStep // 混合曲线类型

CurveType:
  Linear                           // 线性过渡
  SmoothStep                       // 平滑阶跃（默认，自然感最强）
  EaseInOut                        // 缓入缓出
  Custom                           // 自定义曲线（编辑器可调）

// 多群系交汇点处理
TriboundaryJunction (三个群系交汇):
  使用 Voronoi 图确定每个位置最近的群系中心
  在交汇点附近，三个群系的特征同时存在
  过渡逻辑扩展为 N-way 混合
```

---

## 确定性种子管理

整个 PCG 系统的可复现性建立在严格的种子层次体系上。从世界种子开始，逐层派生子种子，确保给定相同输入时生成结果永远一致。

### 种子层次体系

```
种子派生树:
  World Seed (uint32, 项目设置中配置)
  ├── Biome Seed (hash(worldSeed, biomeName))
  │   ├── Terrain Seed (hash(biomeSeed, "terrain"))
  │   ├── Vegetation Seed (hash(biomeSeed, "vegetation"))
  │   │   ├── Tree Placement Seed (hash(vegSeed, "trees"))
  │   │   ├── Bush Placement Seed (hash(vegSeed, "bushes"))
  │   │   └── Grass Placement Seed (hash(vegSeed, "grass"))
  │   └── Prop Seed (hash(biomeSeed, "props"))
  ├── Road Network Seed (hash(worldSeed, "roads"))
  │   ├── Highway Seed
  │   ├── Arterial Seed
  │   └── Local Road Seed
  ├── Dungeon Seed (hash(worldSeed, dungeonName))
  │   ├── Room Layout Seed
  │   ├── Corridor Seed
  │   └── Prop Placement Seed
  └── POI Seed (hash(worldSeed, "poi"))
      ├── Village Seed
      └── Landmark Seed
```

### 种子派生算法

```
SeedHash(parentSeed: uint32, context: string) → uint32:
  // 基于 MurmurHash3 或 xxHash，确保均匀分布
  // 相同输入 → 相同输出（确定性）
  return hash_combine(parentSeed, fnv1a(context))

hash_combine(a: uint32, b: uint32) → uint32:
  // 黄金比例混合
  return a ^ (b + 0x9e3779b9 + (a << 6) + (a >> 2))
```

### 种子与随机数生成器

```
PCGRandom:
  每个 PCG 节点拥有独立的 RNG 实例
  初始化: rng.Seed(nodeSeed)
  每次生成: reset RNG → 保证相同节点、相同输入时产生相同随机序列

生成流程:
  1. 计算节点种子: nodeSeed = SeedHash(parentNodeSeed, nodeName)
  2. 创建 RNG: rng = PCGRandom(nodeSeed)
  3. 对每个采样点:
     point.seed = rng.NextU32()     // 为每个点分配独立的子种子
     点的随机变换使用 point.seed    // 保证每个点的随机结果独立且可复现
```

### 编辑器中的种子管理

```
种子检视面板:
  PCG World Seed: 12345678 [Randomize] [Reset]
  ├── Biome: Forest
  │   ├── Vegetation: 289134567 [Regenerate]
  │   ├── Props: 398214765 [Regenerate]
  │   └── ...
  └── Biome: Desert
      └── ...

种子操作:
  - Regenerate: 重新随机化该层级种子（影响下游），但不改变父种子
  - Lock: 锁定某层种子，避免被父级 Regenerate 影响
  - Randomize All: 从世界种子开始全部刷新
  - Export Seed Map: 导出完整种子层次为 JSON（版本控制友好）

种子可视化:
  - 视口中用颜色编码不同种子区域的生成结果
  - 选中区域高亮显示所用的种子层级
  - 种子冲突检测：两个区域使用相同种子产生不同结果 → 警告
```

---

## 地形自适应放置

PCG 对象放置必须感知地形特征——树木应沿斜坡生长但避开悬崖，岩石应聚集在陡峭区域，建筑应寻找平坦地面。地形自适应放置通过一系列约束和变换节点实现。

### 地形查询接口

```
TerrainQuery (由 terrain 模块提供):
  SampleHeight(x, z) → float
  SampleNormal(x, z) → float3
  SampleSlope(x, z) → float (角度, 0=水平, 90=垂直)
  SampleMaterialLayer(x, z) → MaterialLayerMask
  SampleOcclusion(x, z) → float (0=开阔, 1=被遮挡)
  IsUnderwater(x, z) → bool
  GetWaterDepth(x, z) → float
```

### 放置约束

| 约束 | 说明 | 参数 |
|------|------|------|
| **SlopeAlignment** | 物体旋转对齐地表法线 | `alignStrength`: 0=完全不, 1=完全对齐 |
| **TerrainSnap** | 位置 Z 轴吸附到地形表面 | `snapOffset`: 吸附后的偏移量 |
| **SlopeExclusion** | 坡度超出范围的位置排除 | `minSlope`, `maxSlope` (角度) |
| **HeightBand** | 限定在特定海拔范围 | `minHeight`, `maxHeight` |
| **WaterProximity** | 限定与水体的距离 | `minDist`, `maxDist` (米) |
| **CliffAvoidance** | 排除悬崖边缘附近 | `cliffThreshold`: 坡度阈值, `avoidanceRadius` |
| **OcclusionCulling** | 排除被遮挡位置（洞窟内不放树） | `occlusionThreshold` |
| **FlatnessRequirement** | 要求局部区域足够平坦（建筑用） | `flatRadius`, `maxSlopeInRadius` |

### 自适应变换

```
TerrainAdaptivePlacement:
  对每个 PCGPoint:
    // 1. 高度对齐
    terrainHeight = terrain.SampleHeight(point.position.x, point.position.z)
    point.position.z = terrainHeight + offset

    // 2. 法线对齐（树木/岩石沿坡生长）
    normal = terrain.SampleNormal(point.position.x, point.position.z)
    desiredUp = lerp(worldUp, normal, alignStrength)
    point.rotation = TryLookRotation(forward, desiredUp)

    // 3. 缩放适配（陡坡上的树稍大，增加视觉稳定性）
    slopeAngle = terrain.SampleSlope(point.position.x, point.position.z)
    slopeScale = 1.0 + slopeAdjustment * (slopeAngle / 90.0)
    point.scale *= slopeScale

    // 4. 密度调制（陡坡减少密度）
    densityModifier = 1.0 - densityFalloff * (slopeAngle / maxSlope)
    point.density *= saturate(densityModifier)
```

### 水岸适配

```
WaterEdgePlacement:
  // 水边特殊植被（芦苇、荷花、红树林）
  waterDepth = terrain.GetWaterDepth(position)
  distToShore = abs(waterDepth)

  if distToShore < shoreZoneWidth:
    // 在岸边区域
    point.density *= waterProximityCurve(distToShore)
    point.attributes["waterDepth"] = waterDepth
    // 芦苇: 根部在水中 (waterDepth > 0), 荷花: 漂浮 (waterDepth > 0.5m)
  else:
    // 远离水岸，正常陆地规则
    point.density *= 1.0

waterProximityCurve(dist):
  // 在水岸线附近密度最高，向两侧递减
  return 1.0 - saturate(abs(dist) / shoreZoneWidth)
```

---

## 语法驱动生成

对于人造结构（建筑、聚落、城墙），纯噪声采样效果不佳。需要使用形式语法描述结构规则。引擎支持两种互补的语法系统：**Shape Grammar**（形状语法，用于建筑立面和外轮廓）和 **L-System**（L 系统，用于分支结构和道路网）。

### Shape Grammar（形状语法）

Shape Grammar 通过递归的"分裂规则"将简单体量逐步细化为详细的建筑几何。核心操作：对体量进行分割（Split）、重复（Repeat）、替换（Replace）。

```
ShapeGrammar 规则格式:

Rule "BuildingFacade":
  Scope: BuildingFootprint × Height
  Split: Vertical {
    Floor1:   repeat(N=floors) → "FloorModule"
    Ground:   height=4.0m → "GroundFloor"
    Roof:     height=2.0m → "RoofModule"
  }

Rule "FloorModule":
  Scope: Width × 3.0m × Depth
  Split: Horizontal {
    Wall:   width=range(2.0, 4.0) → "WallSegment"
    Window: width=range(1.0, 2.5) → "WindowSegment"
  }

Rule "WallSegment":
  Replace → StaticMesh(wallMesh)
  Material(brickMaterial)

Rule "WindowSegment":
  Replace → StaticMesh(windowMesh)
  Material(glassMaterial)
```

### Shape Grammar 操作符

| 操作符 | 功能 | 示例 |
|--------|------|------|
| **Split** | 沿指定轴将体量分割为子体量 | `Split(Vertical, heights=[3,3,2]) → [Floor1, Floor2, Roof]` |
| **Repeat** | 沿轴重复放置子体量 N 次 | `Repeat(Horizontal, count=floors, height=3.0)` |
| **Replace** | 将体量替换为 StaticMesh 或子规则 | `Replace → StaticMesh(columnMesh)` |
| **Scale** | 缩放体量 | `Scale(1.0, 0.8, 1.0)` |
| **Translate** | 平移体量 | `Translate(0, 0, 2.0)` |
| **Rotate** | 旋转体量 | `Rotate(Y, angle)` |
| **ComponentSplit** | 按语义拆分为墙/窗/门/屋顶组件 | `ComponentSplit → {Wall, Window, Door}` |
| **Conditional** | 根据属性选择分支 | `if(floor == 1) → "GroundFloor" else → "UpperFloor"` |

### L-System（L 系统）

L 系统用于描述分支结构（树木、根系、河流支流）和道路网：

```
LSystem 定义:
  axiom: "A"                    // 起始符号
  iterations: 4                 // 迭代次数
  angle: 25.7                   // 分支角度（度）

  rules:
    "A" → "F[+A][-A]F[+A]A"    // 树杈规则
    "F" → "FF"                  // 枝干伸长规则

  interpretation:
    "F": MoveForward(length) + PlaceBranch()
    "+": RotateLeft(angle)
    "-": RotateRight(angle)
    "[": PushState()
    "]": PopState()

参数化 L-System:
  每个符号携带参数:
    "F"(length, radius)
    → "F"(length*0.8, radius*0.7)

  环境感知 L-System:
    生长方向受光照、重力、障碍物影响
    "F" → 计算最佳生长方向 → 调整角度
```

### 语法规则与 PCG 节点的映射

```
语法规则 → PCG 图节点:

  ShapeGrammarRule → GrammarSplitNode + GrammarReplaceNode
  LSystemRule → LSystemNode (输出 Spline 或 PointCloud)
  语法迭代 → 图中循环子图（通过 SubGraphNode 自引用）

SubGraphNode:
  // 允许 PCG 图递归引用自身（受最大深度限制）
  // 用于实现语法迭代
  maxDepth: int = 10
  onMaxDepth: Terminate | Continue

GrammarParameterization:
  // 语法规则可通过参数暴露到编辑器
  BuildingRule.params:
    floors: int = 3 (range: 1-20)
    windowRatio: float = 0.4 (range: 0.2-0.8)
    roofType: enum { Flat, Gable, Hip, Mansard }
    architecturalStyle: StyleRef
```

### 建筑风格规则库

```
ArchitecturalStyle:
  一组语法规则和参数的命名集合

  "Colonial":
    floors: 2-3
    windowRatio: 0.35
    roofType: Gable
    wallMaterial: brick_or_clapboard
    // 语法规则略

  "Modernist":
    floors: 1-6
    windowRatio: 0.60
    roofType: Flat
    wallMaterial: concrete_or_glass
    // 语法规则略

  "Victorian":
    floors: 2-4
    windowRatio: 0.30
    roofType: Mansard
    wallMaterial: painted_wood
    // 包含装饰性组件: cornice, bay_window, porch

StyleLibrary:
  styles: map<string, ArchitecturalStyle>
  blendRules: StyleBlendRule[]    // 两种风格之间的过渡规则
  factionStyles: map<Faction, Style[]>  // NPC 阵营的建筑风格偏好
```

---

## PCG 运行时管线

运行时 PCG 与离线 PCG 有本质区别：必须在有限帧预算内完成，支持玩家移动时的增量生成，并能回收玩家已离开区域的资源。

### 运行时 vs 离线对比

| 维度 | 离线生成 (Cook) | 运行时生成 |
|------|----------------|-----------|
| **触发时机** | 编辑器 Cook 按钮 | 玩家接近某区域时 |
| **帧预算** | 无限制（秒级） | 严格限制（每帧 ≤ 2ms） |
| **生成范围** | 整个关卡 | 以玩家为中心的流式窗口 |
| **输出** | Entity 写入场景文件 | Entity 直接写入 ECS World |
| **持久化** | 场景文件（版本控制） | 缓存 + 丢弃 |
| **预览** | 编辑器视口实时预览 | 无预览（直接就是最终结果） |

### 运行时帧预算管理

```
PCGRuntimeScheduler:
  maxFrameBudgetMs: float = 2.0     // 每帧最多花费 2ms 在 PCG 上
  priorityQueue: PCGTask[]          // 按优先级排序的生成任务
  currentTask: PCGTask?             // 当前正在执行的任务

  帧内流程:
    1. Tick(deltaTime):
       elapsed = 0
       while elapsed < maxFrameBudgetMs && priorityQueue not empty:
         task = priorityQueue.PopHighestPriority()
         workDone = task.Execute(timeSlice: maxFrameBudgetMs - elapsed)
         elapsed += workDone.timeMs
         if not task.IsComplete:
           priorityQueue.Push(task)  // 未完成，放回队列

    2. 优先级规则:
       距离玩家越近 → 优先级越高
       玩家面向方向 → 优先级提升
       关键路径（主任务区域）→ 最高优先级
       装饰性内容（草、碎石）→ 最低优先级

    3. 帧预算分配策略:
       ViewFrustum: 60%            // 视口内可见区域
       Perimeter: 25%              // 视口外周边（预生成）
       FarField: 15%               // 远距离低精度
```

### 增量生成（流式世界）

```
StreamingPCG:
  以玩家为中心的世界分块流式加载

WorldGrid:
  cellSize: 128m × 128m            // 每个 PCG 单元的大小
  activeRadius: 3 cells            // 玩家周围保持活跃的单元数
  preloadRadius: 5 cells           // 预生成的单元数

  玩家移动:
    OnPlayerCrossCellBoundary(newCell):
      1. 确定新活跃单元集合: cells within activeRadius
      2. 确定新预加载单元集合: cells within preloadRadius
      3. 移除离开范围的单元: UnloadCell(cell)
      4. 为新增单元排队生成任务: QueuePCGTask(cell)
      5. 更新预加载单元（低优先级后台生成）

UnloadCell(cell):
  - 销毁该单元内所有 PCG 生成的 Entity
  - 释放相关内存
  - 缓存标记: cell.cached = true（若配置了缓存则写入缓存）
  - 保留高度场等基础数据（体积小，重新采样开销大）

ReloadCell(cell):
  - 优先从缓存恢复（反序列化 → Entity 创建）
  - 缓存未命中 → 重新排队生成
```

### 结果回收与复用

```
PCGInstancePool:
  // 对象池复用，避免频繁创建/销毁 Entity
  pool[Archetype] → Entity[]

  AcquireEntity(archetype) → Entity:
    if pool has available:
      entity = pool.Pop()
      ResetComponents(entity)    // 清除上一轮的状态
      return entity
    else:
      return CreateEntity(archetype)

  ReleaseEntity(entity):
    DeactivateComponents(entity)   // 禁用渲染/物理
    pool.Push(entity)

跨区域复用:
  同一生物群系的不同区域，植被 Entity 可以复用
  不同区域通过 Transform 覆盖实现不同布局
  草地 Entity 池: 区域内随机选取池中 Entity + 设置新的 Transform
```

---

## PCG 缓存策略

缓存机制是运行时 PCG 性能的关键：避免在玩家来回移动时重复生成相同内容。缓存空间分区存储生成结果，支持基于输入参数的增量失效。

### 缓存层级

```
PCGCache 层次:
  L1: 内存缓存 (热数据)
    - 玩家周围 activeRadius 内的所有单元
    - 存储: 完整 PCGPoint 数组 + 生成参数哈希
    - 访问延迟: < 0.1ms
    - 容量: 受内存预算限制

  L2: 磁盘缓存 (温数据)
    - 预加载区域 + 最近卸载区域
    - 存储: 序列化的 PCGPoint 数组
    - 访问延迟: 1-5ms (异步 I/O)
    - 容量: 受磁盘空间限制

  L3: 无缓存 (冷数据)
    - 超出缓存范围，需要时重新全量生成
```

### 缓存结构

```
PCGCacheCell:
  cellCoord: int2               // 空间网格坐标
  graphHash: uint64             // PCG 图内容哈希（检测图修改）
  parameterHash: uint64         // 输入参数哈希（检测参数修改）
  seedHash: uint64              // 种子哈希
  terrainHash: uint64           // 该区域地形数据哈希

  data:
    pcgPoints: PCGPoint[]       // 生成的采样点
    entityBlueprints: EntityDescriptor[]  // 生成的 Entity 描述

  metadata:
    generationTimeMs: float     // 生成耗时（用于性能分析）
    timestamp: uint64           // 生成时间戳
    accessCount: uint32         // 被访问次数（LRU 淘汰依据）
    dataSizeBytes: uint64       // 缓存数据大小

缓存键:
  cacheKey = hash(cellCoord, graphHash, parameterHash, seedHash, terrainHash)
  → 相同键 = 相同结果，直接命中
```

### 缓存失效策略

```
缓存失效触发条件:
  1. PCG 图结构变更 → graphHash 变化 → 所有缓存单元失效
  2. 输入参数变更 → parameterHash 变化 → 受影响的缓存单元失效
  3. 世界种子变更 → seedHash 变化 → 全部缓存失效
  4. 地形修改（编辑器刷地形）→ terrainHash 变化 → 该单元 + 邻接单元失效
  5. 手动编辑 PCG Entity → 该 Entity 标记为 "手工覆盖"，不受 PCG 刷新影响

失效传播:
  地形修改 → 触发地形哈希重算 → PCG 缓存该单元失效
    → 如果生物群系边界因地形改变而移动 → 邻接单元也失效
    → 用户保存场景 → 离线重新 Cook 受影响区域
```

### 缓存内存预算

```
CacheMemoryBudget:
  totalBudgetMb: 256              // 总缓存内存预算
  l1BudgetMb: 128                 // 内存缓存上限
  l2BudgetMb: 1024                // 磁盘缓存上限

  currentL1UsageMb: float
  currentL2UsageMb: float

  淘汰策略:
    LRU (Least Recently Used):
      按 accessCount 和 timestamp 综合排序
      内存超预算时淘汰最久未访问的单元
      淘汰的单元写入 L2 磁盘缓存（若磁盘空间充足）

    Priority Eviction:
      高优先级（主线任务区域）→ 延迟淘汰
      低优先级（纯装饰区域）→ 优先淘汰
```

### 缓存序列化

```
磁盘缓存格式:
  cache/{worldName}/{cellX}_{cellY}.pcgcache

  文件结构 (Binary, 小端序):
    Header:
      magic: uint32 (0x50434743 = "PCGC")
      version: uint32
      cellCoord: int32, int32
      graphHash: uint64
      parameterHash: uint64
      seedHash: uint64
      terrainHash: uint64
      pointCount: uint32
      entityCount: uint32
      compressedSize: uint32

    CompressedBody (LZ4 或 Zstd):
      PCGPoint[] 序列化数据
      EntityDescriptor[] 序列化数据

  异步 I/O:
    - 写入: 后台 Job 线程执行，不阻塞主线程
    - 读取: 预加载时异步读取，完成回调入队
    - 写缓冲: 多个单元的写入合并为批量 I/O
```

---

## PCG 调试与可视化

PCG 图可能很复杂（数百个节点、深层嵌套子图），需要强大的调试和可视化工具来理解生成结果、定位性能瓶颈、排查生成错误。

### 节点级可视化

```
Per-Node Debug Draw (编辑器视口):
  Input 节点:
    SurfaceSampler: 显示采样区域的半透明面片
    SplineSampler: 显示输入曲线（黄色高亮）
    LandscapeLayer: 在地形上叠加材质遮罩热力图

  Transform 节点:
    显示变换前后的点集（灰色=变换前, 蓝色=变换后）
    箭头指示位移方向和距离

  Filter 节点:
    被接受的点: 绿色
    被拒绝的点: 红色（可切换显示/隐藏）
    显示过滤边界（坡度范围、高度范围等为半透明区域）

  Output 节点:
    预览最终放置的 Entity（线框或简化模型）
    显示每个 Entity 的包围盒
```

### 逐节点预览模式

```
节点预览:
  点击图中任意节点 → 视口实时显示该节点的输出数据
  支持逐步执行：暂停在某节点，查看中间结果
  属性面板同步显示该节点的输入/输出统计:
    Input points: 1,024
    Output points: 847
    Filter rate: 17.3%
    Execution time: 0.42ms

调试执行模式:
  Step-by-Step: 一次只执行一个节点，逐步跟踪数据变化
  Break on Condition: 当某节点输出点数为 0 或超出范围时暂停
  Node Isolation: 临时禁用所选节点之外的整个图，单独视察目标节点
```

### 性能分析

```
PCGProfiler (集成 Tracy):
  每节点计时:
    PCGNodeProfiler:
      nodeName: string
      executionTime: float (ms)
      callCount: uint32
      avgTime: float
      minTime: float
      maxTime: float
      lastFrameTime: float

  Tracy 插桩:
    ZoneScopedN("PCG::" + nodeName) 在每个节点执行时自动插入
    Tracy 时间线直接显示各节点耗时比例

瓶颈分析面板:
  列出 Top 10 最耗时的 PCG 节点
  颜色编码: 绿色(< 0.5ms), 黄色(0.5-2ms), 红色(> 2ms)
  点击跳转到对应节点

帧预算使用率:
  PCG Budget: 2.0ms → 本帧使用: 1.43ms (71%)
  历史图表: 最近 300 帧的 PCG 耗时曲线
```

### 生成失败报告

```
PCGErrorReport:
  节点失败时生成报告:
    Error: "SurfaceSampler[ForestTrees]: No surface points within bounds"
    Context:
      - Bounds: (0, 0, 100) → (1000, 1000, 1000)
      - Terrain: present
      - Layer filter: "Forest"
    Suggestions:
      - "Terrain layer 'Forest' may not be painted in this region"
      - "Try increasing bounds or checking terrain layer mask"

错误严重级别:
  Error: 节点完全失败，无输出 → 红色标记在图中
  Warning: 节点输出少于预期 → 黄色标记
  Info: 节点成功但可能非最优 → 蓝色标记

错误传播可视化:
  失败的节点 → 下游节点显示灰色虚线（未执行）
  上游节点正常但下游失败 → 定位到失败链的起点
```

---

## PCG 图编辑器集成

PCG 图编辑器是编辑器中的可视化工具，用于构建、编辑、调试 PCG 图。基于节点画布 UI 框架构建，支持拖拽连线、实时预览、节点库搜索。

### 编辑器布局

```
PCG Graph Editor 面板布局:
┌──────────────────────────────────────────────────────────┐
│ Toolbar: [Save] [Cook] [Cook Selected] [Auto-Preview ✓] │
├─────────────┬──────────────────────────────┬─────────────┤
│ Node Library│         Graph Canvas          │  Inspector  │
│ (左侧面板)   │       (中央节点画布)           │  (右侧面板)  │
│             │                              │             │
│ [Search...] │   ┌───┐     ┌──────┐        │ Node:       │
│             │   │In │────→│Filter│        │ PointSampler│
│ ▼ Input     │   └───┘     └──┬───┘        │             │
│   Surface   │                │            │ Count: 500  │
│   Volume    │            ┌───▼───┐        │ Seed: 1234  │
│   Spline    │            │Spawner│        │ Radius: 50  │
│ ▼ Transform │            └───────┘        │ ...         │
│   Random    │                              │             │
│   Project   │                              │ [Preview]   │
│   Align     │                              │             │
│ ▼ Filter    │                              │             │
│   Slope     │                              │             │
│   Height    │                              │             │
│   Density   │                              │             │
│ ▼ Output    │                              │             │
│   Mesh      │                              │             │
│   Blueprint │                              │             │
│   PointCloud│                              │             │
├─────────────┴──────────────────────────────┴─────────────┤
│ Status Bar: "13 nodes | Last Cook: 0.8ms | Auto-Preview" │
└──────────────────────────────────────────────────────────┘
```

### 节点库与搜索

```
Node Library:
  分类浏览:
    Input (5 nodes)
    Transform (4 nodes)
    Filter (7 nodes)
    Output (4 nodes)
    Math (noise, select, blend, remap)
    Utility (subgraph, comment, reroute)

  搜索: 输入 "slope" → 匹配 SlopeFilter, SlopeAlignmentTransform

  收藏: 右键节点 → "Add to Favorites" → 收藏夹在列表顶部

  最近使用: 自动记录最近使用的 10 个节点

  节点描述:
    悬停节点 → 工具提示: 功能描述 + 引脚说明 + 使用示例
```

### 实时预览

```
Auto-Preview 模式:
  - 任何参数修改 → 自动重新 Cook 受影响节点
  - 使用去抖（debounce, 200ms）避免每帧 Cook
  - 只重新执行变更节点的下游子图

Live Viewport Preview:
  - 编辑器视口中直接看到生成结果
  - 选中节点 → 视口高亮该节点的输出
  - 拖动节点参数滑块 → 视口实时更新

预览范围控制:
  PreviewBounds: 编辑器视口中的包围盒
  仅预览范围内的内容（避免全图 Cook）
  拖动包围盒 → 预览不同区域
```

### 自定义节点注册

```
自定义 PCG 节点 (C++ 或 Lua):

C++ 自定义节点:
  class MyCustomFilter : public PCGNode {
    DEFINE_PCG_NODE("MyCustomFilter", Category::Filter)

    void Execute(PCGContext& ctx) override {
      auto& points = ctx.GetInput<PCGPointArray>("In");
      float threshold = ctx.GetParameter<float>("Threshold");

      for (auto& p : points) {
        if (p.attributes["customAttr"].Get<float>() > threshold) {
          ctx.Output("Out", p);
        }
      }
    }
  };

  REGISTER_PCG_NODE(MyCustomFilter)

Lua 自定义节点:
  -- 在游戏项目的脚本目录中
  PCG.RegisterNode("MyCustomFilter", {
    category = "Filter",
    pins = { In = "Points", Out = "Points" },
    parameters = { Threshold = { type = "float", default = 0.5, min = 0, max = 1 } },
    execute = function(ctx)
      for _, p in ipairs(ctx.inputs["In"]) do
        if p.attributes.customAttr > ctx.params.Threshold then
          ctx.output("Out", p)
        end
      end
    end
  })

节点注册表:
  启动时扫描:
    - C++: REGISTER_PCG_NODE 宏的静态注册
    - Lua: scripts/pcg_nodes/*.lua 自动加载
```

---

## 分布式 PCG 生成

多人游戏中，PCG 内容需要区分哪些由服务端权威生成（影响 gameplay），哪些可由客户端独立生成（仅视觉效果）。服务端生成的确定性保证所有客户端看到一致的世界。

### 服务端权威 PCG

```
Server-Authoritative PCG:
  以下内容由服务端生成并同步到所有客户端:
    - 建筑、桥梁、道路（影响导航和碰撞）
    - 宝箱、敌人、资源节点（影响 gameplay）
    - 地下城布局（影响关卡进度）
    - 任务相关 POI

服务端生成流程:
  1. 服务端加载世界种子
  2. 为每个流式区块运行 PCG 图
  3. 生成的 Entity 写入服务端 ECS World
  4. Entity 通过网络复制到客户端（使用 NetRelevance 过滤）
  5. 客户端接收 Entity → 创建本地 ECS Entity + 初始化 Component

带宽优化:
  - 只同步 Entity ID + Transform + 必要的 gameplay Component
  - Mesh/材质通过资源引用（客户端已有资源包）
  - ProceduralMesh（道路、地形）→ 传输顶点数据（压缩）
```

### 客户端 PCG

```
Client-Only PCG:
  以下内容由客户端独立生成，不同步:
    - 草、碎石、小装饰物（纯视觉效果）
    - 远距离 LOD 植被
    - 环境音效位置
    - 粒子效果放置

客户端生成注意事项:
  - 使用相同的世界种子（从服务端获取）→ 确定性生成，与服务器视觉一致
  - 客户端可基于画面质量设置调整密度
  - 不同客户端的画质设置不影响 gameplay（因为 gameplay 相关的内容是服务端权威的）

画质缩放:
  PCG_Quality CVar (客户端):
    Low:    植被密度 ×0.3, 禁用远景装饰
    Medium: 植被密度 ×0.7, 启用远景装饰
    High:   植被密度 ×1.0, 全量装饰
    Ultra:  植被密度 ×1.2, 额外细节装饰
```

### 确定性验证

```
PCG 确定性检查:
  多人游戏中的关键问题：服务端和客户端是否生成完全一致的内容？

校验机制:
  Server: CookCell(cell) → 计算 checksum = hash(all point positions)
  Client: CookCell(cell) → 计算 checksum
  服务端发送 checksum 给客户端
  客户端比较 → mismatch → 上报 + 使用服务端权威版本回退

Mismatch 原因排查:
  - 浮点运算差异（不同 CPU 架构 / 编译器优化）
  - 随机数生成器实现差异
  - 资源版本不一致
  - 不同平台的地形数据精度差异

缓解措施:
  - PCG 中使用定点数学或足够精度确保跨平台一致性
  - RNG 使用独立实现（不含 std::mt19937，保证跨编译器一致）
  - 关键计算使用 double 精度
```

---

## PCG 与其他系统集成

PCG 不是孤立系统——生成的 Entity 需要与物理碰撞、AI 导航、音频环境等系统协同工作。

### 物理集成

```
Physics-PCG 交互:

自动碰撞生成:
  PCG StaticMeshSpawner 生成 Entity 后:
    1. 检查 Mesh 资源中的碰撞预设
    2. 若 Mesh 标记为 "PCG_AutoCollision" → 自动创建 PhysicsBody
    3. 静态物体 → Static RigidBody（三角网格碰撞）
    4. 小装饰物 → 可选 NoCollision（草、碎石）节省物理开销

碰撞体生成策略:
  PCGObjectCollision:
    None:            无碰撞（草、花瓣）
    SimpleBox:       AABB 碰撞体（岩石、箱子）
    SimpleSphere:    球体碰撞（球形石头）
    SimpleCapsule:   胶囊体（树干、柱子）
    ComplexTriangle: 三角网格（建筑、桥梁）— 仅大型静态物体
    ConvexDecomposition: 凸分解（复杂形状但需要精确碰撞）

碰撞区域标记:
  PCG_Density 场景查询:
    物理系统查询 PCG 生成密度 → 用于角色移动验证
    生成建筑前先查询是否有玩家/NPC → 避免在活物位置生成建筑
```

### AI / 导航网格集成

```
NavMesh-PCG 集成:

动态 NavMesh 更新:
  PCG 生成建筑/道路后:
    1. 标记受影响区域（building bounds + margin）
    2. 触发局部 NavMesh 重建（仅重建标记区域，非全量）
    3. 重建完成后 AI 才能在新区域导航

NavMesh 分块:
  与 PCG 缓存对齐: 使用相同的空间网格
  当 PCG 单元更新时 → 对应 NavMesh 分块也更新

道路与 NavMesh:
  道路生成后自动作为"高速导航区域"标记
  NavMesh 上道路区域 → 移动速度加权（AI 倾向于走道路）
  道路交叉口 → NavMesh 自动生成连接

地下城 NavMesh:
  地下城生成后重建 NavMesh
  动态障碍物（门、可破坏墙壁）→ NavMesh 障碍物组件
  走廊 → NavMesh 行走区域
```

### 音频集成

```
Audio-PCG 集成:

环境音效放置:
  PCG 可为环境音效生成发声体位置:
    - 河流/瀑布 → 水声音源（Looped, 3D spatialized）
    - 森林区域 → 鸟鸣/风声随机放置
    - 海岸 → 海浪声音源
    - 地下城 → 滴水/回声区域标记

AudioSpawnerNode (PCG Output 节点):
  type: "AudioAmbience"
  parameters:
    soundEvent: string              // Audio Event 引用
    placementRule: RandomInVolume | AtPoints | AlongSpline
    density: float                  // 声源密度（每平米）
    minDistance: float              // 衰减距离
    maxDistance: float
    spatialBlend: float (0=2D, 1=3D)

实例:
  ForestAmbience:
    - WindZone (1个): 森林中心，大范围 2D 衰减
    - Birds (5-10个): 随机树冠位置，3D 空间化
    - RiverSound (沿河流曲线): Spline 放置，每 30m 一个声源
```

### 渲染集成

```
Rendering-PCG 集成:

实例化渲染:
  PCG 生成的大量相同 Mesh（草、树、岩石）→ 自动合并为 GPU 实例化批次
  InstanceGroup:
    同 Mesh + 同 Material → 合并为一个 DrawIndirect 调用
    每帧根据视锥体剔除动态调整可见实例
    由 GPU Driven Rendering 管线处理

LOD 管理:
  PCG 生成时自动为每个 Entity 分配 LOD 级别
  根据到摄像机的距离动态切换
  草: LOD0(3D mesh 近距离), LOD1(2D billboard), LOD2(null 极远)
  远距离装饰物 → 不生成 Entity，仅影响地形材质混合

Imposter / Billboard:
  远景树 → 自动替换为 Billboard（PCG 生成时标注）
  建筑群远景 → 替换为 Imposter 纹理
```

---

## PCG 运行时 vs 离线

| 模式 | 说明 |
|------|------|
| **离线生成** | Cook 阶段运行 PCG Graph，生成 Entity 存入场景文件 |
| **运行时生成** | 游戏加载时/运行时动态生成（适合无尽世界） |
| **编辑器实时预览** | 调整参数即时看到结果 |

---

## ECS 集成

PCG 生成的 Entity 直接写入 ECS World：

```
PCG Output → ECS:
  CreateEntity(archetypes[matching_archetype])
  SetComponent<Transform>(...)
  SetComponent<MeshRenderer>(...)
  SetComponent<PCGGenerated>({ graphId, seed })

Component PCGGenerated (Tag):
  graphId: UUID      // 来源 PCG Graph
  seed: uint32       // 生成时用的种子
```

**优点**：PCG Entity 与手动放置的 Entity 完全平等——可以用相同 System、编辑器选中、序列化。

### PCG 生成的 Component 分类

```
PCG 特有 Component:
  PCGGenerated:
    graphId: UUID
    nodeId: UUID             // 具体由哪个节点生成
    seed: uint32
    generationTimestamp: uint64
    cacheKey: uint64         // 缓存键（用于快速失效检测）
    generationHash: uint64   // 生成参数哈希
    manualOverride: bool     // 用户是否手动编辑过此 Entity

  PCGProceduralMesh:
    // 道路、地形等动态生成的 Mesh 数据
    vertexData: BufferHandle
    indexData: BufferHandle
    needsRegeneration: bool  // 参数变更后标记重新生成

PCG Entity 生命周期:
  创建: PCG Output 节点 → EntityManager.CreateEntity()
  修改: 用户在编辑器中选中并修改 → manualOverride = true
  刷新: 重新 Cook PCG 图 → 非 manualOverride 的 Entity 被重建
  销毁: 玩家离开区域 → EntityManager.DestroyEntity()
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| DAG 节点图 | 可组合、可复用、可视化编辑 |
| PCGPoint 数据流 | 统一中间格式，任意节点链接 |
| 离线 + 运行时双模式 | 编辑灵活，运行时性能可控 |
| 生成 Entity 直接入 ECS | 与引擎其他系统无缝集成 |
| 噪声系统内置 | 90% PCG 效果依赖噪声 |
| 种子层次体系（世界→群系→特征→对象） | 确定性可复现；局部修改不影响全局；方便迭代调试 |
| Shape Grammar + L-System 双语法 | Shape Grammar 适合建筑/立面（体量分割），L-System 适合分支结构（树木/河流）；互补覆盖所有人造和自然结构 |
| 生物群系过渡使用噪声驱动遮罩 | 避免硬边界；噪声扰动产生自然蜿蜒的过渡带；多群系交汇点用 Voronoi 图自然过渡 |
| 空间分区缓存 + 哈希失效 | 避免玩家来回移动时重复生成；哈希级联确保参数变更准确定位失效范围 |
| 运行时帧预算调度 | 确保 PCG 不阻塞渲染；根据玩家距离优先级分配预算；装饰性内容低优先级 |
| PCG 节点支持 C++ 和 Lua 注册 | C++ 用于性能敏感的复杂节点（噪声、道路生成）；Lua 用于快速原型和游戏专有逻辑 |
| 服务端权威 + 客户端视觉 PCG | 竞争游戏需要服务端权威（防止作弊）；视觉 PCG 客户端独立可降低网络带宽 |
| PCG 自动集成物理碰撞和 NavMesh | 降低手动配置成本；建筑/道路影响导航，必须更新 NavMesh；碎石/装饰不需要碰撞 |
| 编辑器所见即所得 + 逐节点预览 | 降低 PCG 调试门槛；美术/策划可直接调整规则而非代码；节点级预览加速问题定位 |
| 对象池复用 PCG Entity | 流式世界中频繁创建/销毁 Entity；对象池避免碎片化和分配开销 |

---

## 被依赖

- `11-editor.md` — PCG Graph 编辑器面板
- `17-terrain.md` — 地形数据作为 PCG 输入（注：PCG 依赖 Terrain，见上方依赖列表。此处列出说明 PCG 生成的地形修改可通过 Terrain 的 Brush API 应用）
- `07-physics.md` — PCG 生成的碰撞体自动注册；空间查询（哪里可以放置物体）
- `23-ai-navigation.md` — PCG 建筑/道路影响 NavMesh；PCG 生成后触发局部重建
- `09-audio.md` — PCG 生成环境音效位置（河流、森林）
- `03a-rendering-rhi.md` — PCG 生成的大量 Entity 通过 GPU 实例化渲染；Imposter/Billboard 远距离替代
- `05-scene-world.md` — 流式世界加载触发 PCG 增量生成；PCG 单元与 World Grid 对齐
- `10-scripting.md` — Lua 自定义 PCG 节点注册和调用
- `12-application.md` — Player 位置驱动运行时 PCG 流式加载
