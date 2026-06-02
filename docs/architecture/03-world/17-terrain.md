---
id: terrain
layer: 7
title: Terrain
status: planned
group: world
cmake_targets: []
depends_on: [rendering-rhi, ecs, scene, resource]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: Terrain System

## 职责

提供大规模户外地形：高度场编辑、多层材质混合、LOD、地形物理碰撞、植被散布、虚拟纹理流送、地形孔洞、贴花投影、侵蚀模拟。

目标：支持数公里级地形，实时编辑，高效渲染，无缝流式加载。

## 依赖

- `03a-rendering-rhi.md` — 专用 Shader + Compute（CDLOD、Virtual Texturing）；地形渲染 Pass 通过 Frame Graph 集成
- `04-ecs.md` — Terrain Component
- `05-scene-world.md` — 空间划分（地形替代全局 Octree 的地面部分）
- `06-resource.md` — 高度图/材质层作为资源

**集成点（非 CMake target 依赖）**：

- `31-weather.md` — 地形材质和植被系统可消费天气/环境参数（地面湿润度、积雪覆盖、风），但 `duct_terrain` 不直接链接 `duct_weather`。跨模块数据应通过 ECS/Scene 中的共享状态或上层调度参数传递。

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

**多分辨率高度数据**：为支持流式加载，高度数据以四叉树组织。

```
HeightDataTree:
  每个节点对应一块矩形区域
  L0 (根节点): 全地形低分辨率高度图（如 256×256，始终驻留内存）
  L1: 四块子区域，每块 256×256（按需加载）
  L2: 十六块，每块 256×256（接近相机时加载）
  ...

  节点状态:
    NotLoaded | Loading | Resident | Evicting

  加载优先级:
    距离相机越近 → 优先级越高
    所需 LOD 级别越高 → 优先级越高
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
  physicsMaterial: PhysicsMaterialHandle (物理材质属性：摩擦、恢复)
```

**材质权重存储**：
- 4 层：RGBA 纹理（每通道一层的权重）
- 8 层：两张 RGBA 纹理
- Per-Vertex 或 Per-Pixel，取决于精度需求

**权重归一化**：所有层的权重之和始终为 1.0。编辑某层权重时，按比例从其他层减去差额：
```
// 增加 layer[k] 的权重
newWeight_k = clamp(oldWeight_k + delta, 0, 1)
scale = (1 - newWeight_k) / (1 - oldWeight_k)   // 其他层缩放因子
for i != k: newWeight_i = oldWeight_i * scale
```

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

```
LOD Morph 算法:
  morphFactor = clamp((distance - lodNear) / (lodFar - lodNear), 0, 1)
  其中 lodNear = 当前级别进入距离，lodFar = 当前级别退出距离

  // 过渡带内，顶点高度插值到下一级 LOD 的高度
  height = lerp(currentLODHeight, nextLODHeight, morphFactor)

  // 过渡带宽度通常为 LOD 切换距离的 10-20%
  morphRange = (lodFar - lodNear) * 0.15
```

**接缝处理**：相邻不同 LOD 的 T 型接缝 → 高 LOD 边界跳顶点。

```
T-Junction 消除:
  高 LOD section 边界顶点强制对齐到低 LOD 边界顶点位置

  方法 A (Skirt): 在 section 边界额外生成一圈三角形（skirt），向下延伸
    → 简单但增加三角形数

  方法 B (Vertex Clamp): 高 LOD 边界顶点位置 clamp 到低 LOD 两个相邻顶点的连线
    → 零额外三角形，需在 Vertex Shader 中根据邻接 LOD 级别计算 clamp 量
    → 推荐方案
```

### Frustum Culling

- Section 级别的粗剔除：每个 Section 的 AABB 对 Frustum 测试
- 有效显著减少 Draw Call

**Frustum Culling 详细流程**：

```
每帧 Culling:
  1. 计算当前帧的 View Frustum（6 平面方程）
  2. 对每个 TerrainSection:
     a. 获取 section 的 AABB（min = sectionOrigin, max = sectionOrigin + sectionSize + maxHeight）
     b. AABB 与 Frustum 相交测试（分离轴定理 / 平面-盒子测试）
     c. 若不可见 → 跳过本 section
     d. 若可见 → 加入渲染队列
  3. 渲染队列按材质排序以减少状态切换
```

**Distance Culling**：在 Frustum Culling 之后，额外按距离剔除：
```
LOD4 距离 > 2000m → 若 LOD4 section 完全在 2000m 外 → 不渲染
最大可视距离由 CVar "terrain.viewDistance" 控制（默认 3000m）
```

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

### Terrain Lighting

#### 法线计算

两种方法，可通过 CVar 切换：

**方法 A: 高度梯度法线（默认）**
```
在 Vertex Shader 中，从 heightMap 采样相邻高度计算梯度:
  hL = sampleHeight(x-1, z)
  hR = sampleHeight(x+1, z)
  hD = sampleHeight(x, z-1)
  hU = sampleHeight(x, z+1)

  gradientX = (hR - hL) / (2 * texelSize)
  gradientZ = (hU - hD) / (2 * texelSize)

  normal = normalize(float3(-gradientX, 1.0, -gradientZ))
```
优点：无需额外纹理内存。缺点：远处 LOD 级别法线精度下降。

**方法 B: 预计算法线贴图**
```
// 离线或地形加载时预计算
NormalMap: Texture2D RGBA8_UNORM (R=normalX, G=normalY, B=normalZ)
// 与 heightMap 相同分辨率，随 LOD 级别一同 Mip
```
优点：法线质量稳定，支持烘焙细节法线。缺点：额外纹理内存（约为高度图 4 倍）。

**混合方案（推荐）**：LOD0/LOD1 使用高度梯度法线（精度足够），LOD2+ 切换到法线贴图（弥补精度损失）。

#### 阴影映射 (CSM)

地形是 Cascaded Shadow Maps 中覆盖面积最大的投射体：

```
CSM 对地形的特殊处理:
  1. 地形高度范围远大于普通网格体 → Cascade 分割需考虑 maxHeight
  2. 地形 Section Culling 同时用于阴影 Pass：
     - 对每个 Cascade 的 Shadow Frustum 做 Culling
     - 远处 Cascade 可降低 LOD 再渲染
  3. Shadow Bias 需根据地形的坡度动态调整：
     slopeScaledBias = baseBias * tan(acos(dot(N, L)))
     陡坡需要更大 bias 避免自阴影伪影
```

**Section 级阴影剔除**：
- 每个 Section 对每个 Cascade 的 AABB 做相交测试
- 仅对投射阴影的 Cascade 渲染对应 Section
- 第一级 Cascade（最近）渲染所有可见 Section 的 LOD0
- 第四级 Cascade（最远）仅渲染 LOD3/LOD4 Section

#### 环境光遮蔽 (Heightmap-Based AO)

地形特有：基于高度场的 Screen-Space AO 近似：

```
Heightmap AO (预计算，存于 TerrainSection):
  对每个高度图像素:
    采样周围 N 个方向的 horizon angle
    ao = average(1 - horizonAngle / maxAngle)
  结果写入 Section 的 AO 纹理（单通道 R8_UNORM）

  运行时：在 Fragment Shader 中采样 AO 纹理，乘以间接光照项
```

**实时 Ground-Truth AO 替代方案**（后续）：GTAO (Ground Truth Ambient Occlusion) 作为后处理 Pass，无需预计算。

### Virtual Texturing System Integration

虚拟纹理（Virtual Texturing / VT）解决大地形材质纹理内存过大的问题。传统方案需要将所有纹理层全部加载到 GPU 内存（如 4096×4096 地形 × 8 层 × 每层 2K 纹理 = 数百 MB），VT 仅加载可见部分。

#### 架构概述

```
虚拟纹理管线:
  ┌─────────────────────────────────────────────┐
  │  物理纹理 (Physical Texture / Page Cache)     │
  │  大小: 8192×8192 RGBA8 (256MB)               │
  │  划分为 256×256 的 Page（共 32×32 = 1024 Pages)│
  ├─────────────────────────────────────────────┤
  │  方向表 (Indirection Table)                   │
  │  大小: 512×512 R32_UINT                       │
  │  每个条目指向 Page Cache 中的 Page 坐标         │
  ├─────────────────────────────────────────────┤
  │  反馈 Pass (Feedback Pass)                    │
  │  Compute Shader 分析可见 Page 需求             │
  │  输出请求队列 → 异步加载线程                    │
  ├─────────────────────────────────────────────┤
  │  页表上传 (Page Upload)                       │
  │  异步加载完成后 → 上传到 Page Cache             │
  │  更新 Indirection Table 条目                   │
  └─────────────────────────────────────────────┘
```

#### 方向表 (Indirection Table)

```
IndirectionTable: Texture2D R32_UINT, 512×512

每个 Indirection Table 条目:
  bits[0:9]:   Page X 坐标 (0-1023, 对应 Page Cache 中的 X)
  bits[10:19]: Page Y 坐标 (0-1023)
  bits[20:23]: Mip Level (0-15)
  bits[24:31]: 保留

  特殊值:
    0xFFFFFFFF: Page 未加载（显示 fallback 低分辨率颜色）

  对于 4096×4096 地形:
    每 Page 覆盖 256×256 世界单位 → Indirection Table 为 16×16 条目
    实际使用 512×512 表的一部分，为多级 Mip 预留空间
```

**方向表更新**：当 Page 加载完成后，更新对应条目指向该 Page 在 Page Cache 中的位置。使用 `vkCmdCopyBufferToImage` 或 Compute Shader 局部更新。

#### 反馈 Pass (Feedback Pass)

每帧运行一次 Compute Shader，确定哪些 Page 需要加载：

```
Feedback Pass 流程:
  1. 渲染上一帧 → 在 Fragment Shader 中输出需要但缺失的 Page ID
     // 使用 imageAtomicOr 写入 feedback buffer
     if (!isPageResident(hash)) {
         feedbackBuffer[hash % feedbackSize] = hash;
     }

  2. Compute Shader 后处理:
     a. 读取 feedback buffer，去重后得到缺失 Page 列表
     b. 按距离相机远近排序（近处优先加载）
     c. 限制每帧加载 Page 数量（如每帧最多 64 Pages，避免 IO 尖峰）

  3. 请求队列:
     pageRequests: PageRequest[]
     PageRequest:
       pageID: uint32 (编码: sectionIndex + layerIndex + mipLevel + x + y)
       priority: float (距离反比)
       deadline: float (必须在多少秒内加载完成，近处 deadline 更紧)

  4. 异步加载线程:
     从请求队列取 Page → 从磁盘/VFS 读取纹理数据 → 上传到 Page Cache
     → 更新 Indirection Table → 标记 Page 为 Resident
```

#### Page Cache 管理

```
PageCache:
  physicalTexture: Texture2DArray RGBA8, 8192×8192, N layers
    N = 材质层数（如 8 层，每层独立 VT）

  pages: bitset[1024]           // Page 占用位图

  // LRU 驱逐
  lruList: PageLRUEntry[1024]
  PageLRUEntry:
    pageIndex: uint16
    lastAccessFrame: uint64
    isDirty: bool               // 是否有未写入的修改

  分配 Page:
    1. 若有空闲 Page → 直接分配
    2. 若无空闲 → 驱逐最久未使用的 Page (LRU tail)
       - 若 isDirty → 先写回（仅编辑器模式，运行时纹理不变）
       - 回收 Page slot
    3. 上传新纹理数据到回收的 slot

  每帧更新 LRU:
    渲染时访问的 Page → lastAccessFrame = currentFrame
    每 60 帧执行一次 LRU 整理
```

**Page Cache 大小配置**：

| 配置 | Page Cache 尺寸 | Page 数 | GPU 内存 |
|------|----------------|---------|----------|
| Low | 4096×4096 | 256 | 64 MB |
| Medium (默认) | 8192×8192 | 1024 | 256 MB |
| High | 16384×16384 | 4096 | 1 GB |
| Ultra | 32768×32768 | 16384 | 4 GB |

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

### Brush System Detail

地形编辑的笔刷系统负责将用户输入（鼠标位置、压感、按键）转换为对高度图/材质权重的修改。

#### 笔刷形状库

```
BrushShape 类型:
  Circle:
    radius: float (世界单位)
    falloffCurve: FalloffCurve

  Square:
    size: float2 (世界单位)
    falloffCurve: FalloffCurve

  ImageMask:
    maskTexture: Texture2D R8_UNORM
    size: float2 (世界单位)
    rotation: float (弧度)

  Procedural:
    type: Perlin | Simplex | Voronoi
    scale: float (频率控制)
    octaves: int (1-8)
    persistence: float (0.0-1.0, 每 octave 幅度衰减)
    seed: uint32
    threshold: float (0.0-1.0, 低于此值不生效)
```

#### 衰减曲线

```
FalloffCurve 枚举:
  Hard:
    笔刷半径内全强度，边缘硬切
    falloff(d) = d <= radius ? 1.0 : 0.0

  Linear:
    线性过渡
    falloff(d) = 1.0 - d / radius  (clamped to [0, 1])

  Smooth:
    平滑三次过渡（推荐默认）
    falloff(d) = smoothstep(1.0, 0.0, d / radius)
    // smoothstep(t) = t*t*(3 - 2*t)

  Quadratic:
    falloff(d) = (1.0 - d / radius)²

  Custom:
    curveTexture: Texture1D R8_UNORM (128texel, 用户可绘制自定义曲线)
```

**笔刷强度叠加**：
```
笔刷最终强度 = baseStrength × falloff(distance) × pressureMultiplier

// 压感输入（从 Input System 获取）
pressureMultiplier: float (0.0-1.0, 来自手绘板压感或鼠标速度映射)

// 累积编辑（additive painting）
每帧编辑量 = brushDelta * deltaTime
// 长时间按住鼠标时，编辑量累积而非每帧重置，避免"按得越久越高"的不可控感
```

#### 笔刷预览

编辑器中，用 Decal 或 Procedural Mesh 渲染笔刷预览：

```
BrushPreview (Editor only):
  // 圆形笔刷 → 在地形上投影一个半透明圆环
  // 方形笔刷 → 投影矩形线框
  // Image Mask → 投影 mask 的轮廓

  渲染方法:
    1. 在 Terrain Shader 中接受一个 BrushPreview uniform
    2. Fragment Shader 检测当前像素是否在笔刷影响范围内
    3. 在范围内 → 叠加半透明高亮色
    4. 范围外 → 正常渲染
```

### 材质绘制

| 工具 | 说明 |
|------|------|
| Paint Layer | 增加某层权重（减少其他层） |
| Erase Layer | 减少某层权重 |
| Auto-Texture | 根据高度/坡度自动分配材质层 |

**笔刷参数**：半径、强度/不透明度、衰减（Hard/Soft）。

**Auto-Texture 规则**：

```
AutoTextureRule:
  conditions:
    minHeight: float = -inf
    maxHeight: float = +inf
    minSlope: float = 0.0     // 坡度角（度）
    maxSlope: float = 90.0
    curvature: CurvatureRange // 凸面/凹面

  layerIndex: int             // 满足条件时分配的材质层

// 典型规则示例:
// 悬崖/岩壁 → 坡度 > 45° → 岩石层
// 低洼处   → 高度 < 0.2 × maxHeight → 湿地层
// 平地     → 坡度 < 10°, 高度 > 0.3 → 草地层
// 山峰顶   → 高度 > 0.8 × maxHeight → 雪地层

// 冲突解决: 按规则列表顺序匹配，首个匹配的规则生效
```

### Erosion Simulation

侵蚀模拟通过 Compute Shader 在 GPU 上运行，模拟自然界的地貌演化过程。编辑器可实时预览侵蚀效果，确认后提交到高度图。

#### 水力侵蚀 (Hydraulic Erosion)

模拟水滴从高处流下，携带和沉积泥沙的过程：

```
水力侵蚀 Compute Shader 流程（每次迭代）:

  对每个高度图像素（并行处理）:

    // 1. 水滴生成
    if (random() < rainRate):
      water[pixel] += rainAmount          // 局部水量增加

    // 2. 流向计算
    gradient = computeGradient(height, pixel)
    flowDir = normalize(-gradient.xz)      // 沿最陡下降方向
    neighborLowest = pixel + flowDir * stepSize

    // 3. 水流传输
    deltaHeight = height[pixel] - height[neighborLowest]
    if (deltaHeight > 内0):
      flow = min(water[pixel], deltaHeight * flowRate)
      water[pixel] -= flow
      water[neighborLowest] += flow

    // 4. 泥沙侵蚀
    sedimentCapacity = flowSpeed * slope * capacityFactor
    if (sediment[pixel] < sedimentCapacity):
      eroded = min(sedimentCapacity - sediment[pixel], erosionRate)
      height[pixel] -= eroded
      sediment[pixel] += eroded

    // 5. 泥沙沉积
    if (sediment[pixel] > sedimentCapacity):
      deposited = (sediment[pixel] - sedimentCapacity) * depositionRate
      height[pixel] += deposited
      sediment[pixel] -= deposited

    // 6. 蒸发
    water[pixel] *= (1.0 - evaporationRate)
    sediment[pixel] *= (1.0 - evaporationRate)
```

**水力侵蚀参数**：

| 参数 | 默认值 | 说明 |
|------|-------|------|
| `iterations` | 200 | 模拟迭代次数（越多越自然） |
| `rainRate` | 0.01 | 每迭代降雨概率 |
| `rainAmount` | 0.2 | 每次降雨水量 |
| `erosionRate` | 0.3 | 侵蚀强度 |
| `depositionRate` | 0.3 | 沉积强度 |
| `evaporationRate` | 0.02 | 蒸发速率 |
| `flowRate` | 0.5 | 水流速度 |
| `capacityFactor` | 4.0 | 输沙能力系数 |
| `minSlope` | 0.01 | 最小坡度阈值（避免除零） |

#### 热力侵蚀 (Thermal Erosion / Talus)

模拟碎石沿坡面滑落，使陡坡稳定在最大休止角：

```
热力侵蚀 Compute Shader（每次迭代）:

  对每个高度图像素:
    // 检查周围 8 邻域
    for each neighbor:
      slope = (height[pixel] - height[neighbor]) / cellSize
      if (slope > talusAngle):
        excess = (slope - talusAngle) * cellSize * talusRate
        height[pixel] -= excess * 0.5
        height[neighbor] += excess * 0.5
```

**热力侵蚀参数**：

| 参数 | 默认值 | 说明 |
|------|-------|------|
| `iterations` | 50 | 迭代次数 |
| `talusAngle` | 0.577 (≈30°) | 最大休止角 (tan) |
| `talusRate` | 0.5 | 侵蚀速率 |

#### 风蚀 (Wind Erosion)

模拟风从地表携带松散颗粒的过程：

```
风蚀 Compute Shader（每次迭代）:

  对每个高度图像素:
    windForce = dot(windDirection, normalize(gradient))
    if (windForce > threshold):
      // 迎风面受侵蚀
      height[pixel] -= windStrength * windForce * dt
    else:
      // 背风面沉积
      height[pixel] += windStrength * abs(windForce) * dt * 0.5
```

**风蚀参数**：

| 参数 | 默认值 | 说明 |
|------|-------|------|
| `windDirection` | (1, 0) | 主导风向 |
| `windStrength` | 0.1 | 风力强度 |
| `threshold` | 0.3 | 有效风蚀的最小迎风角 |

#### 侵蚀工作流

```
编辑器侵蚀工作流:
  1. 用户选择侵蚀类型和参数
  2. 点击"Preview" → Compute Shader 迭代运行，实时更新预览高度图
  3. 用户可暂停/调整参数/恢复 → 实时反馈
  4. 满意后点击"Apply" → 提交修改到正式高度图
  5. 记录 Undo 快照

  // Undo/Redo:
  UndoStack:
    每次 Apply 前保存修改区域的高度图像素快照
    仅保存受影响的像素（dirty rect）以节省内存
    Undo: 恢复上次快照
    Redo: 重新应用上次修改
```

### Decal Projection on Terrain

地形贴花系统用于在地形表面投射道路、小径、焦痕、弹坑等效果，以极低成本为地形增加视觉细节。

#### 贴花类型

```
TerrainDecal:
  type: DecalType

DecalType 枚举:
  Road            // 道路/小径（沿样条曲线投射）
  Path            // 小径/足迹
  Scorch          // 焦痕/弹坑
  Puddle          // 水坑
  DetailOverlay   // 细节叠加（如碎石、裂缝）
  Custom          // 自定义（任意纹理）

  transform: float4x4          // 贴花的世界空间变换（投影矩阵）
  albedoTexture: ResourceHandle<Texture>
  normalTexture: ResourceHandle<Texture>  (可选)
  roughnessTexture: ResourceHandle<Texture> (可选)
  blendMode: BlendMode
  opacity: float (0-1)
  sortOrder: int               // 渲染顺序（道路在焦痕之上等）
  fadeDistance: float          // 贴花边缘淡出距离
```

#### 贴花投影数学

贴花使用正交投影或透视投影将纹理映射到地形表面：

```
Decal Projection 流程:

  1. 贴花包围盒 (OBB):
     // 贴花在世界空间定义为一个盒子
     // 盒子的局部空间: [-1,-1,-1] 到 [1,1,1]
     worldToDecal = inverse(decaleTransform)

  2. 顶点着色器判断:
     decalUV = worldToDecal * worldPos
     if (any(abs(decalUV) > 1.0)):
       跳过此顶点（在包围盒外）

  3. 投影到高度场:
     // 对于地表上的点，需要沿 Y 轴投影
     // 在 Decal Shader 中:
     rayOrigin = worldPos + float3(0, maxHeight, 0)    // 从上方射下
     rayDir = float3(0, -1, 0)
     // 沿射线步进直到命中高度场
     for step in 0..MAX_STEPS:
       rayPos = rayOrigin + rayDir * step * stepSize
       terrainHeight = sampleHeightMap(rayPos.xz)
       if rayPos.y <= terrainHeight:
         decalHit = rayPos
         break

  4. Fragment Shader 混合:
     decalColor = sampleDecalTexture(decalUV.xy * 0.5 + 0.5)
     baseColor = lerp(baseColor, decalColor.rgb, decalColor.a * opacity)
     // normal 混合（若提供法线贴图）
     baseNormal = blendNormals(baseNormal, decalNormal, decalColor.a * opacity)
```

#### 样条曲线贴花（道路/河流）

道路和河流沿样条线延伸，需要特殊处理：

```
SplineDecal:
  controlPoints: float3[]   // 世界空间控制点
  width: float              // 道路宽度（世界单位）
  texture: ResourceHandle<Texture>  // 沿样条平铺的纹理

  渲染:
    1. 将样条线细分为段
    2. 每段生成一个四边形 strip
    3. 四边形顶点投影到高度场（ray marching）
    4. Fragment Shader 中 V 坐标沿样条线方向，U 坐标垂直于样条线

  纹理平铺:
    tileLength: float       // 每世界单位平铺数
    V = cumulativeSplineDistance * tileLength
```

#### 贴花 Atlas

为减少纹理绑定切换，将多个贴花纹理打包到 Atlas：

```
DecalAtlas:
  texture: Texture2DArray RGBA8, 2048×2048, 64 layers
  每层存储一个贴花的 albedo

  atlasIndex: int  // 贴花在 Atlas 中的层索引

  贴花 Shader:
    decalColor = sampleDecalAtlas(decalUV, atlasIndex)
```

#### 贴花与材质层混合

```
// Fragment Shader 中的混合顺序:
// 1. 计算基础材质层混合颜色
baseColor = blendTerrainLayers(weights, layerTextures)

// 2. 叠加贴花（按 sortOrder 降序）
for each overlapping decal:
  decalColor = sampleDecal(decal, worldPos)
  baseColor = lerp(baseColor, decalColor.rgb, decalColor.a * decal.opacity)

// 3. 输出最终颜色
return baseColor
```

---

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

### Grass & Detail Rendering

草地和细节物体（小石头、灌木、花）通过 GPU 实例化高效渲染，使用间接绘制实现 GPU-driven 剔除。

#### 草地密度图

```
GrassDensityMap: Texture2D R8_UNORM
  分辨率 = 高度图分辨率 / grassDensityScale (如 1024×1024)
  每个像素表示该区域草的密度 (0=无草, 1=最大密度)

  密度图来源:
    a. 手绘：编辑器中使用笔刷在密度图上绘制
    b. 程序化：根据高度/坡度/材质层自动生成规则
       // 例如: 草地层 → 密度 1.0, 岩石层 → 密度 0.2, 雪地层 → 密度 0.0
    c. 混合：手绘 + 程序化叠加
```

#### 草地实例化渲染

```
Grass Rendering 管线:

  1. GPU Culling (Compute Shader):
     输入:
       - 草地放置点 buffer (从密度图生成，Poisson Disk 分布)
       - Camera frustum
       - 高度图（用于剔除被地形遮挡的草）
     输出:
       - 可见实例列表 (instanceIndex buffer)
       - 可见实例数量 (indirectCount buffer)

  2. LOD 选择:
     LOD0 (近距离 0-50m):    完整草地 mesh (7-12 triangles per blade)
     LOD1 (中距离 50-150m):  简化草地 mesh (3 triangles per blade)
     LOD2 (远距离 150m+):    退化为 terrain material 颜色（不渲染实例）

  3. Indirect Draw:
     vkCmdDrawIndexedIndirectCount(
       indexBuffer,
       indirectCountBuffer,    // GPU 写入的可见数量
       indirectDrawBuffer,     // GPU 写入的绘制参数
       maxDrawCount,
       stride
     )

  // 完全 GPU-driven：CPU 不读取任何实例数据
```

#### 草的风动画

在 Vertex Shader 中通过顶点位移实现：

```
// Vertex Shader 风动画
float3 WindAnimation(float3 worldPos, float windStrength, float time):

  // 草的根部不位移（vertexColor.r = 0 表示根部, 1 = 尖端）
  float bladeHeight = vertexColor.r // 顶点沿 blade 高度的位置

  // 多频率叠加（自然风感）
  float phase1 = sin(worldPos.x * 0.1 + time * 1.5) * cos(worldPos.z * 0.1 + time * 1.3)
  float phase2 = sin(worldPos.x * 0.05 + time * 2.1) * cos(worldPos.z * 0.07 + time * 1.8) * 0.5
  float phase3 = sin(worldPos.x * 0.3 + time * 3.0) * cos(worldPos.z * 0.3 + time * 2.7) * 0.25

  float wind = (phase1 + phase2 + phase3) * windStrength * bladeHeight * bladeHeight
  // bladeHeight² 使根部不动、尖端位移最大

  // 位移方向：水平位移，沿风向
  float3 displacement = windDirection * wind

  // 可选：微小垂直位移（草被压弯时略降低高度）
  displacement.y = -abs(wind) * bladeHeight * 0.2

  return displacement
```

#### 草地剔除策略

```
草地剔除优先级:
  1. Frustum Culling:     patch AABB 不在视锥内 → 整个 patch 剔除
  2. Distance Culling:    patch 距离超过草地最大可视距离 → 剔除
  3. Occlusion Culling:   patch 被地形遮挡（如山丘后面）→ 剔除
     方法: 从相机向 patch 中心做 ray marching，检测高度图遮挡
  4. Density Culling:     密度图值为 0 的 patch → 剔除（放置阶段已过滤）

  // Patch = 32×32 世界单位的草地放置区域
  // 每个 patch 独立裁剪，patch 数量的典型值是 (terrainSize / 32)²
```

#### 细节物体渲染

小石头、灌木、花等细节物体与草地共用同一套 GPU-driven 管线：

```
DetailObjectConfig:
  mesh: ResourceHandle<Mesh>
  density: float (per m²)
  minScale: float
  maxScale: float
  alignToNormal: bool          // 是否对齐地形法线
  randomYRotation: bool
  minSlope/maxSlope: float     // 坡度过滤
  minHeight/maxHeight: float   // 高度过滤

  // 与草地渲染的差异:
  // - 细节物体使用完整 mesh 而非 blade
  // - LOD 使用 mesh 自带的 LOD 链（而非简化 blade）
  // - 支持更多变体（如不同形状的石头）
```

---

## Terrain Streaming

大型地形的高度数据无法全部放入内存，需要流式加载。流式系统按需加载高度图区块，释放远离相机的区块。

### 流式架构

```
TerrainStreamer:
  sectorTree: SectorNode 四叉树

  SectorNode:
    bounds: AABB2D (xz 平面)
    heightData: HeightDataHandle?  (NotLoaded | Loading | Resident | Evicting)
    materialData: MaterialDataHandle?
    lodLevel: int
    priority: float               // 加载优先级（每帧更新）

    children: SectorNode[4]       // 四叉树子节点

  // 根节点: 覆盖整个地形，低分辨率数据始终 Resident
  // 叶节点: 对应单个 TerrainSection 的高分辨率数据
```

### 加载优先级

```
每帧优先级计算:
  for each SectorNode:
    dist = distance(camera.position, node.center)
    lodNeeded = computeLOD(dist)       // 根据距离计算所需 LOD 级别

    if node.heightData not loaded and node.lodLevel <= lodNeeded:
      priority = 1.0 / (dist + 0.001)  // 距离反比
      priority *= lodWeight[lodNeeded]  // 低 LOD 加载权重更高
    else:
      priority = 0.0                    // 不需要加载

  // 每帧按 priority 降序处理加载请求
  // 限制每帧加载 Sector 数量（如 16 个），避免 IO 阻塞
```

### 加载与卸载

```
加载流程:
  1. TerrainStreamer 发出加载请求 → VFS 异步读取
  2. VFS 回调 → 高度数据就绪
  3. 将数据上传到 GPU (staging buffer → height texture, 局部更新)
  4. 重建受影响的 TerrainSection Mesh（或仅更新顶点缓冲的 Y 分量）
  5. 更新节点状态为 Resident

卸载流程:
  1. 每 N 秒（如 5 秒）检查一次 Resident 节点
  2. 若节点距相机足够远且 camera 正在远离 → 卸载
  3. 保留低分辨率版本（父节点数据）
  4. 释放 GPU 高度图区域（仅释放该 section 对应的纹理子区域）
  5. 若使用虚拟纹理 → 标记对应 Page 可驱逐
```

### 无缝过渡

```
LOD 提升过渡:
  当高分辨率数据加载完成时，不立即切换 mesh：
    1. 保留旧低分辨率 mesh 继续渲染
    2. 生成新 mesh（异步 Compute Shader）
    3. 新 mesh 就绪 → alpha blend 过渡（0.2 秒内 fade）
    4. 丢弃旧 mesh

  // 避免"pop"效果：旧 LOD 和新 LOD 之间短暂交叉淡入淡出
```

---

## 物理碰撞

- 每个 TerrainSection 生成对应的静态碰撞体（Heightfield Shape）
- 高度编辑后 → 局部重建碰撞体
- Jolt 原生支持 HeightFieldShape

### Terrain Physics Integration

#### HeightFieldShape 创建

```
Jolt HeightFieldShape 创建:

  // 每个 TerrainSection 对应一个 HeightFieldShape
  HeightFieldShapeSettings:
    offset: float3 (section 世界空间偏移)
    scale: float3 (section 尺寸)
    heightSamples: uint16[] (高度图数据, R16_UNORM)
    sampleCount: int (每边采样数, 如 65×65)
    blockSize: int = 2 (Jolt 内部 block 大小)

  // 创建物理体
  bodyCreationSettings:
    shape: HeightFieldShape
    motionType: Static
    layer: NonMoving
    userData: TerrainSection 指针（用于碰撞回调识别）

  bodyInterface.CreateBody(bodyCreationSettings)
```

#### 增量物理更新

地形编辑后，仅重建受影响的 HeightFieldShape 部分：

```
高度编辑 → 物理更新流程:
  1. 确定受影响的像素范围 (dirty rect on height map)
  2. 将 dirty rect 映射到受影响的 TerrainSection 列表
  3. 对每个受影响的 TerrainSection:
     a. 更新 heightSamples 对应区域的数据
     b. 若 Jolt 支持局部更新（HeightFieldShape::SetHeights 或类似 API）
        → 局部更新，保留物理体句柄
     c. 若不支持局部更新 → 重建整个 section 的 HeightFieldShape
        → 移除旧物理体 → 创建新物理体 → 重新添加到 PhysicsWorld
  4. 更新 section 的 AABB（供碰撞 broad phase 使用）

  // 性能考量:
  // - 局部更新比完全重建快 10-100x
  // - Jolt HeightFieldShape 支持运行时修改高度值并增量更新内部结构
```

#### 物理材质映射

每个地形材质层可映射到物理材质：

```
TerrainLayer 物理属性:
  friction: float = 0.5       // 摩擦系数 (0=冰面, 1=砂纸)
  restitution: float = 0.0    // 弹性 (0=泥地, 0.5=岩石)

  运行时材质查询:
    PhysicsMaterial GetPhysicsMaterial(worldX, worldZ):
      weights = SampleMaterialWeights(worldX, worldZ)
      // 按权重混合各层的物理属性
      friction = sum(weights[i] * layers[i].friction)
      restitution = sum(weights[i] * layers[i].restitution)
      return { friction, restitution }

  // Jolt 的 ContactListener 在每次碰撞时查询物理材质
  // 用于产生不同的脚步声、轮胎摩擦音、粒子效果等
```

#### 地面检测

物理系统和游戏逻辑需要频繁查询地形高度：

```
// 高效地面检测（优先使用地形 API，而非射线投射）
GetHeight(worldX, worldZ):
  // 定位到 section
  section = findSection(worldX, worldZ)

  // 从高度图采样（双线性插值）
  localUV = (worldPos.xz - section.origin) / section.size
  height = sampleBilinear(section.heightData, localUV)

  return height * terrain.maxHeight
```

---

## Terrain Holes

地形孔洞系统允许在地形上创建"洞"，用于表示洞穴入口、地下隧道、拱门、悬崖下切等 Voxel 方案才能表示的几何特征。

### 孔洞表示

```
HoleMask: Texture2D R8_UINT (per-section)
  分辨率: 与 section 高度图相同（或 2× 密度）
  值:
    0: 正常渲染
    1: 孔洞（不渲染、不碰撞）
  用途: 每个 TerrainSection 持有一张 HoleMask

  // 存储优化: 可打包为 R8_UINT 每个像素 8 个 hole bit
  // 每个 bit 对应一个 hole layer（支持重叠孔洞）
```

### 孔洞对 LOD 的影响

```
LOD 简化时的孔洞处理:

  低 LOD mesh 生成:
    若高 LOD 中某个顶点被标记为孔洞 → 低 LOD 中对应的退化顶点也标记为孔洞

  问题: LOD 降低分辨率后，孔洞边界可能模糊
  解决方案:
    1. 低 LOD 的 HoleMask 通过降采样生成:
       // 若对应的高 LOD 2×2 区域中任一像素为孔洞 → 低 LOD 像素为孔洞
       // 保守策略: 宁可多标记，不可漏标记
       lowResHole[x][y] = any(highResHole[2x..2x+1][2y..2y+1])

    2. 接缝处理: 相邻 section 间，孔洞边界对齐
       // 确保孔洞不会在 section 边界处意外封闭

  孔洞 T-Junction:
    与 LOD T-Junction 类似:
    高 LOD 孔洞边界与低 LOD 非孔洞区域的接缝 → 需要额外退化三角形缝合
```

### 孔洞渲染

```
带孔洞的 Terrain Shader 修改:

  vertex:
    输入: gridPosition_xz + holeMask

    // 若顶点在孔洞中 → 将顶点推到远平面外（剔除整个三角形）
    if (holeMask[vertexID] == 1):
      output.position = float4(0, 0, -1, 0)  // 远平面外
      return
    // 正常处理...

  fragment:
    // 孔洞像素不做任何处理（顶点已被剔除）
```

**孔洞边缘处理**：
- 孔洞边缘的三角形邻接非孔洞区域 → 对三角形做 clip，仅保留非孔洞部分
- 孔洞太大时，不依赖 vertex discard（会导致整个三角形消失），改用 alpha mask

### 孔洞用例

| 用例 | 说明 |
|------|------|
| 洞穴入口 | 在地形表面打"洞"，露出下方的洞穴 mesh |
| 隧道入口 | 道路切入陡坡，洞口穿透地形表面 |
| 拱门/天生桥 | 地形上下打通，保留周围地形 |
| 悬崖下切 | 悬崖底部被水/风侵蚀的内凹（Overhang） |
| 地下室天窗 | 编辑器：建筑在地下，顶部开天窗 |

### 孔洞编辑工具

```
编辑器孔洞工具:
  操作模式:
    Add Hole:    笔刷在地形上绘制孔洞区域
    Remove Hole: 填充孔洞区域

  笔刷参数:
    radius: float            // 孔洞笔刷半径
    hardness: float (0-1)    // 孔洞边缘硬度 (0=模糊边缘, 1=硬边)

  实现:
    编辑时直接修改当前 section 的 HoleMask 纹理
    使用 Compute Shader 对受影响区域执行局部更新
    增量更新物理碰撞（移除孔洞区域的物理体）
```

---

## Terrain Hole Detection for NavMesh

地形孔洞信息必须传递给 AI 导航系统，以便 NavMesh 生成时正确处理不可行走区域。

### 接口

```
NavMesh 生成时查询孔洞:

  Terrain::GetHoleMask(sectionIndex: int2) → Texture2D R8_UINT
    返回指定 section 的孔洞遮罩

  Terrain::IsHole(worldX: float, worldZ: float) → bool
    查询指定世界坐标是否为孔洞

  Terrain::GetAllHoleBounds() → AABB2D[]
    返回所有孔洞的包围盒列表（用于 NavMesh 粗剔除）
```

### NavMesh 生成集成

```
NavMesh 生成流程中的孔洞处理:

  1. Recast/Detour NavMesh 生成:
     // Recast 的 rcContext 在体素化阶段查询地形高度
     // 对于孔洞区域 → 标记为不可行走（将体素标记为 RC_NULL_AREA）

  2. 体素化时的孔洞检测:
     for each voxel on terrain surface:
       if terrain.IsHole(voxel.worldX, voxel.worldZ):
         voxel.area = RC_NULL_AREA      // 不可行走
         continue
       // 正常体素化...

  3. 孔洞边缘的 NavMesh 边界:
     // 孔洞周围自动生成 NavMesh 边界（不可跨越）
     // AI agent 不会走入孔洞

  4. 动态孔洞更新（后续）:
     // 运行时地形编辑改变孔洞 → 局部 NavMesh 重生成 (tile-based)
```

---

## 性能优化

| 优化 | 说明 |
|------|------|
| LOD (CDLOD) | 远处低分辨率，近处高分辨率 |
| Section Culling | Frustum + Distance 剔除远端 Section |
| GPU Driven | 考虑 Compute Shader 生成 Indirect Draw |
| Virtual Texturing | 大地形纹理流送（后续） |

### 额外性能策略

| 优化 | 说明 |
|------|------|
| **Section 合并** | 远处连续同 LOD 的多个 Section 可合并为单次 Draw Call（合并顶点缓冲） |
| **视锥剔除渐进细化** | 先用粗 AABB 剔除，再用精确 OBB 剔除（减少误判） |
| **高度图压缩** | 远处 LOD 级别高度图使用 BC4 (R8_UNORM) 压缩，减少 GPU 带宽 |
| **顶点 Shader 简化** | LOD3+ 在 Vertex Shader 跳过材质权重采样（仅用高度 + 远处简化材质） |
| **Indirect Draw** | CPU 仅提交 Draw Call 参数，GPU 通过 Compute Shader 决定绘制哪些 Section |
| **Async Compute** | 地形 mesh 生成、LOD 更新在 Async Compute Queue 上执行，与 Graphics Queue 并行 |
| **Section Frustum Culling 并行化** | Culling 使用 Job System 多线程并行测试（每个 Section 独立） |
| **Bindless Texture** | 所有地形层纹理通过 Descriptor Indexing (Vulkan 1.2+) 绑定，减少 Descriptor Set 切换 |

### GPU-Driven Rendering 详解（目标架构）

```
完全 GPU-Driven 地形渲染管线:

  Compute Pass 1: Section Culling
    输入: Section AABB buffer, Frustum planes uniform
    输出: visibleSectionIndices[], visibleSectionCount
    每个 Section 一个 GPU 线程

  Compute Pass 2: LOD Selection
    输入: visibleSectionIndices[], cameraPosition
    输出: per-section LOD level + indirect draw commands
    选择规则:
      dist < 100 → LOD0
      dist < 300 → LOD1
      ...

  Compute Pass 3 (可选): Instance Data Generation
    输入: Section + LOD 信息
    输出: per-instance uniform data (transform, material index, etc.)

  Graphics Pass:
    vkCmdDrawIndexedIndirectCount(...)
    // 所有 Section 共享同一个 Vertex/Index Buffer
    // Instance data 从 GPU 生成的 buffer 读取
```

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

GetSlope(worldX: float, worldZ: float) → float
  查询指定位置的地形坡度角（度），从法线与上方向量夹角计算

GetSlopeDirection(worldX: float, worldZ: float) → float2
  查询指定位置的坡向（最陡下降方向在水平面上的投影），归一化

FindSteepestPath(worldX: float, worldZ: float, maxSteps: int) → float3[]
  沿最陡下降方向追踪水流路径，用于河流/侵蚀模拟和游戏逻辑

RaycastTerrain(origin: float3, direction: float3, maxDist: float) → RaycastHit?
  沿射线检测与地形的交点，返回交点位置、法线、section 索引
  实现: 在高度图上沿射线步进 (heightmap ray marching)
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Heightfield 而非 Voxel | 性能好、编辑直观、大多数地形场景够用 |
| CDLOD | 连续过渡无 Popping，比传统 Geometry Clipmap 简单 |
| Section 分块 | 流式加载、裁剪、碰撞分区均受益 |
| ECS 植被散布 | 与引擎渲染管线统一，可利用 LOD/剔除已有机 |
| 虚拟纹理 (VT) 用于材质 | 大地形多材质层纹理内存需求巨大（数百 MB），VT 仅加载可见 Page，降低 GPU 内存占用 60-80% |
| Page Cache + LRU 驱逐 | 经典的虚拟内存映射模式，成熟稳定；LRU 在地形场景中表现良好（相机移动有连续性） |
| 反馈 Pass 驱动 Page 加载 | 仅加载真正需要的 Page；避免预加载浪费；利用上一帧的渲染结果指导下一帧加载 |
| 贴花系统用于线性特征 | 道路、河流、焦痕等线性特征不适合材质层方案；贴花更灵活、无需修改材质权重纹理 |
| 样条线贴花 (Spline Decal) | 道路/河流沿曲线走向，样条线比顶点绘制更精确可控；编辑器可拖拽控制点直观编辑 |
| 孔洞使用 HoleMask 纹理 | Per-vertex hole bit 与高度图同分辨率，方便 LOD 降采样；比几何裁剪更高效；支持任意形状孔洞 |
| 孔洞保守降采样 | "任一子像素为孔洞即标记孔洞"，避免低 LOD 的孔洞意外消失（玩家掉入无碰撞区） |
| 侵蚀模拟在 GPU (Compute) | 高度图大（4096×4096+），CPU 迭代太慢；GPU 并行每个像素独立计算，数千次迭代实时完成 |
| GPU-Driven 草地渲染 | 草地实例数可达百万级，CPU 无法逐个剔除；GPU Compute Shader 并行剔除 + Indirect Draw |
| 草地风动画在 Vertex Shader | GPU 上每顶点并行计算；多频率叠加产生自然效果；无需 CPU 更新每帧实例数据 |
| 多分辨率高度数据流式加载 | 支持超大地形（16K×16K+）而不全量加载到内存；低分辨率数据始终可用（远景渲染） |
| 地形物理使用 HeightFieldShape | Jolt 原生支持，比 Triangle Mesh 内存小 10-20x，碰撞检测效率高 5-10x |
| 增量物理更新 | 地形编辑后仅重建受影响 section，不重建整个地形物理体；编辑器实时编辑可维持在 60fps |
| Heightmap-Based AO | 地形场景中大部分遮挡来自地形自身起伏；高度图 AO 预计算开销极小；比全屏 SSAO 更适合地形 |
| 阴影映射对地形使用特殊 bias | 地形表面法线变化大（从平面到悬崖）；slope-scaled bias 避免陡坡自阴影，同时保持平面阴影精度 |
| NavMesh 集成孔洞查询 | AI agent 需要知道哪里不可行走；孔洞信息直接来自地形避免数据重复；实时更新支持动态地形编辑 |

---

## 被依赖

- `05-scene-world.md` — 地形替代部分场景空间索引
- `07-physics.md` — 地形物理碰撞
- `11-editor.md` — 地形编辑工具（编辑器面板+Viewport 笔刷）
- `23-ai-navigation.md` — NavMesh 生成时查询孔洞和地形高度
- `09-audio.md` — 脚步声材质查询（通过物理材质映射）
- `10-scripting.md` — Lua 脚本通过空间查询 API 获取地形高度/法线
