# World Building: Terrain System

## 职责

提供大规模户外地形：高度场编辑、多层材质混合、LOD、地形物理碰撞、植被散布。

目标：支持数公里级地形，实时编辑，高效渲染。

## 依赖

- `03c-rendering-scene.md` — 地形渲染 Pass
- `03a-rendering-rhi.md` — 专用 Shader + Compute
- `04-ecs.md` — Terrain Component
- `05-scene-world.md` — 空间划分（地形替代全局 Octree 的地面部分）
- `06-resource.md` — 高度图/材质层作为资源

---

## 数据模型

### Heightfield

```
Terrain:
  size: float2 (世界空间尺寸，如 4096×4096)
  heightMap: Texture2D R16_UNORM / R32_SFLOAT
  maxHeight: float
  sections: int2 (如 64×64 = 每 section 64m)

TerrainSection:
  index: int2
  heightData: 子区域高度图引用
  materialMask: 子区域材质权重纹理
  physicsCollider: Collider (每 section 独立碰撞)
```

### 材质层

```
TerrainMaterial:
  layers: TerrainLayer[] (最多 4-8 层)

TerrainLayer:
  name: string
  diffuseTexture: ResourceHandle<Texture>
  normalTexture: ResourceHandle<Texture>
  metallicRoughnessTexture: ResourceHandle<Texture>
  tileSize: float (世界空间每层平铺大小)
  fadeDistance: float (层间混合过渡距离)
```

**材质权重存储**：
- 4 层：RGBA 纹理（每通道一层的权重）
- 8 层：两张 RGBA 纹理
- Per-Vertex 或 Per-Pixel，取决于精度需求

---

## 渲染

### Terrain Mesh

不是一整块 Mesh——按 Section 分块，每块一个 Mesh chunk。

```
Section Mesh:
  顶点数: (resolution+1)²  (如 65×65)
  顶点数据:
    position.xz: 从 section 网格坐标计算
    position.y: 从 heightMap 采样
    normal: 从 heightMap 梯度计算（或预计算 normal texture）
    uv: 世界空间 xz / tileSize
    materialWeights: 4 通道材质权重
```

### LOD 系统

**CDLOD (Continuous Distance-Dependent LOD)**：

| LOD 级别 | 分辨率 | 距离 |
|---------|--------|------|
| LOD0 | 65×65 (全分辨率) | 0 - 100m |
| LOD1 | 33×33 (1/2) | 100 - 300m |
| LOD2 | 17×17 (1/4) | 300 - 800m |
| LOD3 | 9×9 (1/8) | 800 - 2000m |
| LOD4 | 5×5 (1/16) | 2000m+ |

**连续 LOD**：相邻 LOD 级别之间用过渡带（morphing），顶点在过渡带内平滑插值到下一级位置。

**接缝处理**：相邻不同 LOD 的 T 型接缝 → 高 LOD 边界跳顶点。

### Frustum Culling

- Section 级别的粗剔除：每个 Section 的 AABB 对 Frustum 测试
- 有效显著减少 Draw Call

### Terrain Shader

```
vertex:
  输入: gridPosition_xz
  1. 采样 heightMap → 高度
  2. LOD morph: 根据 LOD 过渡因子混合高度
  3. 计算 worldPos
  4. 变换到 clip space

fragment:
  1. 采样材质权重 (RGBA)
  2. 对每层材质:
     a. 采样 diffuse (平铺)
     b. 采样 normal
     c. 采样 metallic/roughness
  3. 各层按权重混合
  4. 标准 PBR 光照计算
```

---

## 编辑工具

### 高度编辑

| 工具 | 说明 |
|------|------|
| Raise/Lower | 鼠标位置抬升/降低高度（圆形笔刷） |
| Smooth | 平滑高度（平均周围高度） |
| Flatten | 平整到指定高度 |
| Noise | Perlin/Simplex 噪声叠加 |
| Erosion | 水力/热力侵蚀模拟（Compute Shader） |

### 材质绘制

| 工具 | 说明 |
|------|------|
| Paint Layer | 增加某层权重（减少其他层） |
| Erase Layer | 减少某层权重 |
| Auto-Texture | 根据高度/坡度自动分配材质层 |

**笔刷参数**：半径、强度/不透明度、衰减（Hard/Soft）。

### 植被散布

```
VegetationLayer:
  density: float (每平方米)
  meshVariants: ResourceHandle<Mesh>[]
  minSlope: float
  maxSlope: float
  minHeight: float
  maxHeight: float
  randomScale: float2 (min, max)
  randomRotation: bool
```

**生成流程**：
1. Compute Shader 生成散布点（Poisson Disk Sampling）
2. 根据 slope/height 过滤
3. CPU 读到散布点 → 创建 Entity（MeshRenderer + Transform）
4. 结果缓存，可重新生成

---

## 物理碰撞

- 每个 TerrainSection 生成对应的静态碰撞体（Heightfield Shape）
- 高度编辑后 → 局部重建碰撞体
- Jolt 原生支持 HeightFieldShape

---

## 性能优化

| 优化 | 说明 |
|------|------|
| LOD (CDLOD) | 远处低分辨率，近处高分辨率 |
| Section Culling | Frustum + Distance 剔除远端 Section |
| GPU Driven | 考虑 Compute Shader 生成 Indirect Draw |
| Virtual Texturing | 大地形纹理流送（后续） |

---

## 空间查询接口

Terrain 提供以下查询 API，供物理（地面检测）、AI（导航）、游戏逻辑（生成位置）使用：

```
GetHeight(worldX: float, worldZ: float) → float
  查询指定世界坐标处的地形高度（Y 值）

GetNormal(worldX: float, worldZ: float) → float3
  查询指定位置的地形法线

GetMaterialLayer(worldX: float, worldZ: float) → int
  查询指定位置的主材质层索引

SampleMaterialWeights(worldX: float, worldZ: float) → float[8]
  查询指定位置的材质混合权重

IsOnTerrain(worldX: float, worldZ: float) → bool
  检查指定位置是否在地形范围内
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Heightfield 而非 Voxel | 性能好、编辑直观、大多数地形场景够用 |
| CDLOD | 连续过渡无 Popping，比传统 Geometry Clipmap 简单 |
| Section 分块 | 流式加载、裁剪、碰撞分区均受益 |
| ECS 植被散布 | 与引擎渲染管线统一，可利用 LOD/剔除已有机 |

---

## 被依赖

- `05-scene-world.md` — 地形替代部分场景空间索引
- `07-physics.md` — 地形物理碰撞
- `11-editor.md` — 地形编辑工具（编辑器面板+Viewport 笔刷）
