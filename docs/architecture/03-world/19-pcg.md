# World Building: Procedural Content Generation (PCG)

## 职责

提供程序化内容生成框架：规则定义、空间采样、依赖图执行。覆盖：植被散布、建筑放置、道路生成、地下城生成、道具摆放。

**核心理念**：PCG 不是单独的功能，而是一个**可组合的生成管线**，类似于 Houdini 节点图或 Unreal PCG Framework。

## 依赖

- `04-ecs.md` — 生成结果（Entity + Component）写入 World
- `05-scene-world.md` — 空间查询（哪里适合放置什么）
- `06-resource.md` — 资源引用
- `17-terrain.md` — 地形数据作为输入
- `02-core-foundation.md` — Math（采样、噪声函数）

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
  attributes: map<string, variant>  // "slope", "height", "biome"...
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

---

## 设计决策

| 决策 | 理由 |
|------|------|
| DAG 节点图 | 可组合、可复用、可视化编辑 |
| PCGPoint 数据流 | 统一中间格式，任意节点链接 |
| 离线 + 运行时双模式 | 编辑灵活，运行时性能可控 |
| 生成 Entity 直接入 ECS | 与引擎其他系统无缝集成 |
| 噪声系统内置 | 90% PCG 效果依赖噪声 |

---

## 被依赖

- `11-editor.md` — PCG Graph 编辑器面板
- `17-terrain.md` — 地形数据作为 PCG 输入
