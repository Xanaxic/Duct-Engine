# World Building: Ocean System

## 职责

提供实时海洋渲染：动态波浪、泡沫、水下效果、海岸线交互。基于 FFT（快速傅里叶变换）生成物理可信的海洋表面。

## 依赖

- `03c-rendering-scene.md` — 海洋渲染 Pass
- `03a-rendering-rhi.md` — Compute Shader
- `05-scene-world.md` — 空间位置（世界空间对齐）
- `17-terrain.md` — 海岸线检测（地形边界）

---

## 数据模型

### Ocean

```
Component Ocean (Singleton or World Entity):
  size: float2 (海面世界范围)
  gridResolution: int (FFT 网格分辨率，如 512)
  patchSize: float (每块网格的世界大小)
  windDirection: float2
  windSpeed: float
  waveAmplitude: float (整体波高)
  waveSuppression: float (小波浪抑制)
  choppiness: float (浪尖锐度)
  foamIntensity: float
  seaLevel: float (世界 Y 坐标)
```

---

## 波浪生成：FFT Ocean

### 理论背景

基于 **Tessendorf 波浪模型**（电影《泰坦尼克号》《加勒比海盗》同款）：

1. 频域中定义海浪频谱（Phillips Spectrum）
2. IFFT 转换到时域 → 位移图
3. 每帧更新相位（时间推进）

### 频谱

**Phillips Spectrum**：
```
P(k) = A * exp(-1/(kL)²) / k⁴ * |k̂ · ŵ|²
```
- `k`：波矢量
- `A`：全局振幅
- `L`：最大波长（= windSpeed² / g）
- `ŵ`：风向
- `|k̂ · ŵ|²`：方向权重（顺风波浪强）

### FFT 级联

```
每帧 Compute Shader:
  1. 初始化频谱: H0(k) = sqrt(P(k)/2) * (GaussianRandom + i*GaussianRandom)
  2. 时间推进: H(k, t) = H0(k) * exp(i*ω(k)*t) + H0*(-k)* * exp(-i*ω(k)*t)
  3. IFFT → displacementMap (水平偏移, R+G 通道)
  4. IFFT → heightMap (垂直位移, B 通道)
  5. 梯度计算 → normalMap (从 heightMap 推导)
  6. Jacobian → foamMap (泡沫分布)
```

### 级联细节

使用多个级联覆盖不同频率范围（类似 CSM）：

| 级联 | 分辨率 | 覆盖范围 | 频率 |
|------|--------|---------|------|
| Cascade 0 | 256 | ~10m | 高频细浪 |
| Cascade 1 | 256 | ~100m | 中频 |
| Cascade 2 | 256 | ~1000m | 低频涌浪 |

---

## 渲染

### Ocean Material

```
Ocean Shader:
  输入:
    displacementMap (R+G+B = 水平偏移 + 垂直高度)
    normalMap (RGB = 世界空间法线)
    foamMap (R = 泡沫密度)
    environmentMap (天空/环境 Cubemap)
    depthBuffer (水下深度)

  fragment:
    1. 位移后的世界位置
    2. 反射: reflect(viewDir, normal) → sample envMap
    3. 折射: refract(viewDir, normal, ior=1.33) → sample SceneColor
    4. Fresnel: 基于视角和法线夹角 → 混合反射和折射
    5. 泡沫: foam * whiteColor
    6. 水下颜色: exp(-depth * absorption)
    7. 高光: GGX specular (太阳高光)
```

### 渲染 Pass 顺序

```
Frame Graph:
  [1] Compute FFT Pass (GPU Compute, 所有级联)
  [2] Sky / Atmosphere Pass
  [3] Scene Opaque Pass (以上物体)
  [4] Ocean Pass ← 使用 displacement 渲染海面
  [5] Underwater Pass (如果相机在水下)
  [6] Post-Processing
```

### 水下效果

相机在水下时：
- 屏幕空间水下雾（Caustics 投射）
- 颜色吸收（深水偏蓝/绿，浅水清澈）
- 水下体积光（God Rays）

```
Underwater Pass:
  1. 全屏 quad
  2. 计算每像素的水深（水面到该像素世界位置的深度）
  3. 颜色 = sceneColor * exp(-depth * absorptionCoefficient)
  4. 叠加 Caustics（从 FFT 高度场计算焦散）
```

---

## 泡沫系统

### FFT 泡沫

```
Jacobian = Jxx*Jyy - Jxy*Jyx

When Jacobian < 0:
  波浪折叠（breaking wave）→ foam 强度++
```

### 海岸线泡沫

```
海岸线检测:
  从深度缓冲读取 depth
  if depth < threshold (浅水区域):
    foam += shoreFoamFactor
```

### 尾迹泡沫

```
Wake泡沫:
  物体在水面移动 → 动态泡沫纹理
  方法:
    注册 MovingObjects (船等)
    → 每帧渲染到 WakeFoam RenderTexture
    → 叠加到 Ocean Shader 的 foam 通道
```

---

## 海岸线 & 水体交互

### 水面下地形检测

```
每帧读回深度缓冲中的海底深度:
  if 深度 < 某个阈值:
    该区域标记为"浅水/海岸线"
    → 影响泡沫渲染
    → 可选：控制波浪消散
```

### 浮力系统（物理）

```
Component Buoyancy:
  waterLevel: float
  buoyancyForce: float
  dragForce: float

System "BuoyancySimulation":
  1. 采样水面高度（从 FFT heightMap CPU readback 或 GPU→CPU 异步读取）
  2. 如果物体低于水面: Apply buoyancy force (F = ρ * g * V_displaced)
  3. 应用水阻力
```

---

## 性能优化

| 优化 | 说明 |
|------|------|
| FFT 级联 | 近处高频，远处低频，GPU 计算可控 |
| LOD Mesh | 远处海面降低网格密度 |
| Horizon Culling | 海平面以下相机时不需要折射 |
| 合并 Pass | 可能时合并 Sky+Ocean 减少渲染目标切换 |
| 异步 Readback | Buoyancy 高度查询用上一帧数据 |

---

## 运行时查询接口

Ocean 提供以下查询 API，供浮力系统、物理、渲染使用：

```
GetWaveHeight(worldX: float, worldZ: float, time: float) → float
  查询指定世界位置在当前时间的波浪高度（CPU 回读 FFT heightMap）

GetWaveNormal(worldX: float, worldZ: float, time: float) → float3
  查询波浪表面法线

GetSeaLevel() → float
  获取海平面世界 Y 坐标

IsUnderwater(worldPos: float3) → bool
  检查指定位置是否在水面以下
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| FFT Tessendorf | 物理可信、视觉效果优秀、行业标准 |
| 多级联 FFT | 近处细节 + 远处波浪，性能合理 |
| Compute Shader 全 GPU | 避免 CPU→GPU 数据传输瓶颈 |
| 海面单独 Pass | 透明、混合水面需要在 Opaque 之后渲染 |
| 深度缓冲驱动海岸线 | 自动适配地形，无需预烘焙 |

---

## 后续扩展

- **水下体积散射**（真实 God Rays）
- **交互式波浪**（物体落入水面产生涟漪）
- **海洋生态系统**（鱼群、海草）
- **天气耦合**（风暴增强波浪）

---

## 被依赖

- `03c-rendering-scene.md` — Ocean Pass
- `03a-rendering-rhi.md` — 集成 Frame Graph
- `05-scene-world.md` — 空间位置
- `11-editor.md` — Ocean 参数面板
- `22-sequencer.md` — 过场动画中海洋时间控制
