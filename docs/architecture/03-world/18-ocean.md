---
id: ocean
layer: 7
title: Ocean
status: planned
group: world
cmake_targets: []
depends_on: [rendering-rhi, scene, terrain]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: Ocean System

## 职责

提供实时海洋渲染：动态波浪、泡沫、水下效果、海岸线交互。基于 FFT（快速傅里叶变换）生成物理可信的海洋表面。

覆盖完整的水体生态：波浪生成与级联、反射与折射、水下体积散射与焦散、海岸线波浪破碎与泡沫、浮力与流体阻力物理、交互式波浪响应、水下生物群系着色、天气驱动的海洋动态、编辑器参数预设与实时预览。

## 依赖

- `03a-rendering-rhi.md` — Compute Shader（FFT 波浪计算）、海洋渲染 Pass 通过 Frame Graph 集成
- `05-scene-world.md` — 空间位置（世界空间对齐）
- `17-terrain.md` — 海岸线检测（地形边界）

**集成点（非 CMake target 依赖）**：

- `31-weather.md` — 海洋系统可消费天气/环境参数（风速→波高、天空颜色→反射、降雨→涟漪），但 `duct_ocean` 不直接链接 `duct_weather`。跨模块数据应通过 ECS/Scene 中的共享状态或上层调度参数传递。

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

### OceanPreset (编辑器预设)

```
OceanPreset:
  name: string                    // "Calm", "Moderate", "Storm", "Custom"
  windSpeed: float
  windDirection: float2
  waveAmplitude: float
  choppiness: float
  foamIntensity: float
  swellDirection: float2          // 涌浪方向（可独立于风）
  swellAmplitude: float           // 涌浪幅度
  fetchDistance: float            // 风区长度（影响波浪发展）
  depth: float                    // 水深（影响波浪色散关系）
```

### UnderwaterBiome

```
UnderwaterBiome:
  name: string                    // "Tropical", "Coastal", "DeepOcean", "Arctic"
  absorptionCoefficient: float3   // RGB 吸收系数 (per meter)
  scatteringColor: float3         // 散射颜色
  causticsIntensity: float
  godRayIntensity: float
  fogColor: float3
  fogDensity: float
  planktonDensity: float          // 浮游生物粒子密度
  sedimentColor: float3           // 海底沉积物颜色
  bubbleDensity: float            // 气泡密度
```

### Buoyancy Component

```
Component Buoyancy:
  waterLevel: float               // 水位 Y 坐标（通常 = ocean.seaLevel）
  buoyancyForce: float            // 浮力系数（默认 = 1.0, 对应水密度 * g）
  dragForce: float                // 线性阻力系数
  angularDragForce: float         // 角阻力系数
  samplePoints: float3[]          // 船体采样点（局部空间）
  sampleRadius: float             // 每个采样点的球形体积半径
  waterCurrentInfluence: float    // 水流影响系数 (0-1)
  enableWaveResponse: bool        // 是否响应波浪高度
```

### Ocean Weather Binding

```
OceanWeatherBinding:
  windToWaveScale: Curve<float, float>       // 风速 → 波高缩放曲线
  windToChoppinessScale: Curve<float, float> // 风速 → 尖锐度曲线
  rainToRippleDensity: Curve<float, float>   // 降雨强度 → 涟漪密度曲线
  stormSurgeHeight: Curve<float, float>      // 风暴强度 → 海平面抬升曲线
  whitecapThreshold: float                   // 白浪出现的最小风速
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

### JONSWAP Spectrum (备选/扩展频谱)

针对风区受限的海域（近岸、湖泊），JONSWAP 频谱比 Phillips 更准确：

```
P_JONSWAP(k) = P_Phillips(k) * γ^Γ

其中:
  γ = 3.3 (峰值增强因子)
  Γ = exp(-(sqrt(k) - sqrt(kp))² / (2 * σ² * kp))
  kp = 峰值波数 (= g / U² * 峰值频率参数)
  σ = 0.07 (k <= kp), 0.09 (k > kp)
```

JONSWAP 在频谱峰值处产生更尖锐的峰，模拟近岸波浪的"尖峰"特征。引擎默认使用 Phillips（性能更优），JONSWAP 作为可选替代。

### 色散关系

深水色散关系：
```
ω²(k) = g * |k|
```

浅水色散关系（考虑水深 `d`）：
```
ω²(k) = g * |k| * tanh(|k| * d)
```

引擎默认使用深水色散关系。当场景包含可变水深（近岸区域）时，可切换到浅水色散关系，通过浅水色散纹理（预计算的水深图）每像素查询 `d`。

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

### 级联选择与LOD

级联选择基于相机到海面patch的距离：

```
Cascade Selection per Patch:
  dist = distance(cameraPosition, patchCenter)
  
  if dist < 50m:
    use Cascade 0 + Cascade 1 + Cascade 2 (全部叠加)
  elif dist < 200m:
    use Cascade 1 + Cascade 2 (中低频)
  elif dist < 800m:
    use Cascade 2 only (仅涌浪)
  else:
    use pre-baked low-frequency heightmap (静态位移图)
```

级联叠加时，各Cascade的位移和法线在Ocean Shader中按权重混合：
```
finalDisplacement = cascade0 * w0 + cascade1 * w1 + cascade2 * w2
其中 w_i 由距离和平滑过渡带决定
```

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

### 海面Mesh镶嵌 (Tessellation)

海面网格密度根据屏幕空间动态调整，近处密集，远处稀疏：

```
Screen-Space Tessellation Factors:
  对每个patch（如 16×16 顶点块）:
    screenSize = projectPatchToScreen(patchCorners)
    tessFactor = clamp(screenSize / targetPixelSize, 1.0, maxTessFactor)
    
  targetPixelSize: 16px per triangle edge (默认)
  maxTessFactor: 64 (硬件限制)
  
  // 边缘Tess因子需要与邻接patch对齐，避免裂缝
  edgeTessFactor = min(thisPatchFactor, neighborPatchFactor)
```

Tessellation 可选：在 GPU support 不足时回退到固定密度 mesh + LOD 切换。

### 反射系统

海洋反射使用分层策略，根据距离和性能预算自适应切换：

#### 反射技术分层

| 技术 | 距离 | 说明 |
|------|------|------|
| **Planar Reflection** | 0-100m | 从反射相机渲染场景到纹理 |
| **Screen-Space Reflection (SSR)** | 100-500m | 屏幕空间光线步进 |
| **Cubemap / Environment Map** | 500m+ | 预计算或实时更新的环境贴图 |
| **Sphere Probe** | 室外全局 | 降级方案（低配硬件） |

#### 技术切换与混合

```
Reflection Blending:
  blendFactor = smoothstep(planarMaxDist, ssrStartDist, dist)
  
  if dist < planarMaxDist:
    reflection = planarReflection
  elif dist < ssrMaxDist:
    reflection = lerp(ssrReflection, cubemapReflection, ssrBlendWeight)
  else:
    reflection = cubemapReflection
    
  // 过渡带内混合，避免硬切换
  ssrBlendWeight = smoothstep(ssrStartDist, ssrMaxDist, dist)
```

#### Planar Reflection (近岸/近处)

```
PlanarReflection Pass:
  1. 计算反射相机:
     reflectCamPosition = cameraPosition reflected about seaLevel plane
     reflectCamForward = reflect(cameraForward, waterPlaneNormal)
     obliqueNearPlane = clip plane at seaLevel (避免水下物体进入反射)
     
  2. 渲染场景到反射纹理 (ReflectionRT: 1024×1024 RGBA16F):
     - 仅渲染高于海平面的物体
     - 使用简化材质 (降低分辨率、跳过透明)
     - Frustum culling 裁剪水下section
     
  3. Ocean Shader 中采样:
     reflectUV = screenSpaceReflectionPosition.xy / screenResolution
     reflection = sampleReflectionRT(reflectUV + normal.xy * distortionStrength)
```

Planar Reflection 开销较大（相当于额外渲染一遍场景），限制为每 N 帧更新一次（N=2 或 3），或仅在近岸有可见反射面时启用。

#### Screen-Space Reflection (中距离)

```
SSR Ray March:
  for step in 0..MAX_SSR_STEPS:
    rayPos += reflectDir * stepSize
    screenUV = projectToScreen(rayPos)
    sceneDepth = sampleDepthBuffer(screenUV)
    rayDepth = linearizeDepth(rayPos, projMatrix)
    
    if rayDepth > sceneDepth:
      // 命中场景表面
      reflectionColor = sampleSceneColor(screenUV)
      break
      
  // 步进失败 → fallback to cubemap
  if not hit:
    reflectionColor = sampleCubemap(reflectDir)
```

SSR 限制：
- 仅在 screen-space 有信息时有效（屏幕边缘回退）
- 被遮挡的表面无法反射
- MAX_SSR_STEPS 控制质量 vs 性能权衡

#### Cubemap / Environment Map (远距离)

```
Cubemap Update (每 N 秒或手动触发):
  1. 在海平面放置捕获相机
  2. 渲染 6 面 → Cubemap (256×256 per face)
  3. 预卷积 Mip 链（不同粗糙度）
  
  Ocean Shader 采样:
    reflection = samplePrefilteredEnvMap(reflectDir, roughness)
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

## 水下渲染细节

### 体积散射 (God Rays / Light Shafts)

水下光线因水中悬浮粒子（浮游生物、沉积物）发生散射，形成可见的光束（God Rays）。使用屏幕空间体积散射近似（基于 Epipolar Sampling 或简单的屏幕空间 Ray March）：

```
Underwater God Rays:
  1. 确定太阳屏幕位置 sunScreenPos
  2. 从 sunScreenPos 出发，沿径向做 Ray March:
     for each sample along ray:
       worldPos = reconstructWorldPos(sampleUV, depthBuffer)
       // 采样该位置的"光照可见性"
       lightAttenuation = computeShadow(worldPos, sunDirection)
       // 散射 = 水中粒子密度 * 光照
       scattering += lightAttenuation * volumeDensity * exp(-dist * absorption)
       
  3. 叠加散射到最终颜色:
     finalColor += scattering * godRayColor * godRayIntensity
```

**性能优化**—使用降采样（1/4 分辨率）Ray March + 双边上采样：
```
  1. 在 1/4 分辨率的 RT 上执行 God Ray Ray March
  2. 使用深度感知的双边上采样（边缘保持模糊）
  3. 叠加到全分辨率场景
```

### 焦散投射 (Caustics Projection)

焦散是光线通过波浪表面折射后在水下表面（海底、物体表面）聚焦形成的光纹。从 FFT 高度场实时计算：

```
Caustics Generation (Compute Shader):
  输入: FFT heightMap, sunDirection
  输出: causticsTexture (R8_UNORM, tiled)

  算法 (基于 Tessendorf "Caustics from FFT"):
    1. 对每个 FFT grid 顶点:
       surfacePoint = worldPos + displacement
       surfaceNormal = computeNormal(heightMap, surfacePoint)
       
       // 折射光方向 (Snell's Law)
       refractedDir = refract(-sunDirection, surfaceNormal, 1.0/1.33)
       
       // 投影到海底平面
       t = (seaFloor.height - surfacePoint.y) / refractedDir.y
       seaFloorPoint = surfacePoint + refractedDir * t
       
    2. 能量守恒:
       // 光线汇聚 = 亮度增加, 光线发散 = 亮度降低
       causticIntensity = determinant(Jacobian of projection)
       
    3. 累积到焦散贴图:
       causticsTexture[seaFloorPoint_uv] += causticIntensity
       
    4. 时间平滑:
       焦散贴图在 N 帧间做指数平滑 (减少 flickering)
       causticsAccum = lerp(causticsAccum, currentCaustics, 0.2)
```

**焦散投射到水下物体**：
- 在 Underwater Pass 中，采样 causticsTexture（使用世界空间 xz 坐标映射到 UV）
- 叠加到物体表面光照: `surfaceColor *= 1.0 + caustics * causticsStrength`
- 可根据物体深度衰减（越深焦散越弱）

### 颜色吸收 (Depth/Wavelength-based Absorption)

不同波长的光在水中衰减速度不同：红色最快被吸收，蓝色最慢。使用波长相关的吸收系数：

```
Spectral Absorption Coefficients (per meter):
  波长 620nm (红):  ε_red   = 0.30 m⁻¹  (清澈海水)
  波长 540nm (绿):  ε_green = 0.05 m⁻¹
  波长 460nm (蓝):  ε_blue  = 0.02 m⁻¹

RGB 简化:
  absorption_RGB = float3(0.30, 0.05, 0.02)  // 清澈海水
  absorption_RGB = float3(0.50, 0.10, 0.03)  // 沿海水域
  absorption_RGB = float3(0.80, 0.30, 0.10)  // 浑浊水域

Fog Factor:
  fogFactor = exp(-waterDepth * absorption_RGB)
  underwaterColor = sceneColor * fogFactor + fogColor * (1.0 - fogFactor)
```

### 水下雾 (Exponential Height Fog Variant)

标准指数高度雾的变体，在水下场景中雾密度随深度增加：

```
Underwater Height Fog:
  深度 = distance(cameraWorldPos, waterSeaLevel)

  // 雾密度在接近水面时最大，随深度递减（光线从上方来）
  fogDensity = globalFogDensity * exp(-depth * fogDensityFalloff)
  
  // 也可以使用双层雾：
  // 近水面层: 高密度 (浮游生物、气泡)
  // 深层:     低密度 (更清澈)
  
  surfaceFogDensity = surfaceFogDensity * exp(-depth * surfaceFogFalloff)
  deepFogDensity    = deepFogDensity    * (1.0 - exp(-depth * deepFogFalloff))
  totalFogDensity   = surfaceFogDensity + deepFogDensity
```

### 表面边界过渡 (Snell's Window)

当相机在水下观看水面时，在特定角度内可以看到水上世界（Snell's Window），超出该角度的光线会被全内反射：

```
Snell's Window Rendering:
  // 临界角: θ_c = arcsin(n_air / n_water) = arcsin(1.0 / 1.33) ≈ 48.75°
  
  for each underwater pixel looking upward:
    viewAngle = acos(dot(viewDir, waterSurfaceNormal))
    
    if viewAngle < criticalAngle:
      // 在 Snell's Window 内 → 折射看到水上世界
      refractedDir = refract(viewDir, normal, 1.0/1.33)
      color = sampleSceneColorAtRefractedDirection(refractedDir)
    else:
      // 全内反射 → 看到水下世界的反射
      reflectedDir = reflect(viewDir, normal)
      color = sampleUnderwaterReflection(reflectedDir)
      
  // Snell's Window 边缘 Fresnel 过渡
  fresnel = computeFresnel(viewAngle, 1.33)
  color = lerp(refractedColor, reflectedColor, fresnel)
```

**实现注解**：Snell's Window 不需要单独的渲染 Pass——它是 Underwater Pass 的一部分。当检测到像素向上看水面时，切换折射/反射逻辑即可。为实现高质量效果，Snell's Window 内的水上世界建议使用 Planar Reflection 或别的方法预渲染到纹理。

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

### 海岸线泡沫（扩展：动态UV泡沫纹理）

浅水区域的泡沫使用动态 UV 纹理来模拟泡沫在海岸线上的流动：

```
Animated Shore Foam:
  // 双图层泡沫UV纹理 + 流动方向
  foamLayer1_UV = worldPos.xz * foamTiling + time * foamDriftSpeed1 * shoreFlowDir
  foamLayer2_UV = worldPos.xz * foamTiling * 1.7 + time * foamDriftSpeed2 * shoreFlowDir * 0.7
  
  foamTexture1 = sampleFoamTexture(foamLayer1_UV)
  foamTexture2 = sampleFoamTexture(foamLayer2_UV)
  
  // 用不同频率和速度混合，产生自然流动感
  animatedFoam = lerp(foamTexture1, foamTexture2, 0.5)
  
  // 与深度缓冲驱动的shoreFoamFactor结合
  finalFoam = animatedFoam * shoreFoamFactor + fftFoam
```

### Jacobian泡沫（扩展：多阈值泡沫分级）

不同Jacobian值对应不同的波浪破碎程度：

```
Foam Classification by Jacobian:
  J > 0:          无泡沫（正常波浪）
  -0.1 < J < 0:   轻度泡沫（白浪尖端）
  -0.3 < J < -0.1:  中度泡沫（波浪破碎边缘）
  J < -0.3:       强度泡沫（完全破碎的波浪）

  // 分级用于不同渲染处理:
  lightFoam  → 白色条纹，快速消散
  mediumFoam → 白色泡沫堆，中等消散
  heavyFoam  → 浓密泡沫 + 气泡粒子，缓慢消散
```

---

## 海岸线交互

### 波浪破碎 (Wave Breaking on Shore)

波浪在接近海岸时，因水深变浅而减速、波长缩短、波高增大，最终破碎。使用深度驱动的波浪阻尼模型：

```
Depth-Based Wave Dampening:
  水深 h = seaLevel - terrainHeight
  
  // 浅水波速 (色散关系)
  shallowCelerity = sqrt(g * h)  // 水深越浅, 波速越慢
  
  // 波浪阻尼因子
  if h > deepThreshold (e.g. 5m):
    dampFactor = 1.0              // 深水, 无阻尼
  elif h > shallowThreshold (e.g. 0.5m):
    dampFactor = smoothstep(shallowThreshold, deepThreshold, h)
  else:
    dampFactor = 0.0              // 极浅, 波浪完全消散
    
  // 阻尼因子传入Ocean Shader:
  waveHeight *= dampFactor
  displacement *= dampFactor
```

### 海岸线泡沫层 (Shoreline Foam)

当波浪破碎后，泡沫在海岸线上堆积和消散：

```
Shoreline Foam Accumulation:
  // 泡沫产生量正比于波浪破碎能量
  breakingEnergy = waveHeight² * dampFactor_derivative // 阻尼变化率
  
  // 泡沫在海岸线上堆积
  foamAccumulation += breakingEnergy * foamGenerationRate
  
  // 泡沫随时间消散
  foamAccumulation *= (1.0 - foamDissipationRate * dt)
  
  // 泡沫向岸上爬升
  foamPosition = shorelinePosition + waveRunUpDistance * shoreNormal
```

### 湿沙效果 (Wet Sand Effect)

水面与地形交界处的沙地因被水浸湿而颜色变深：

```
Wet Sand Rendering:
  // 在地形Shader中或通过贴花实现
  
  对海岸线附近的地形像素:
    waterDepth = seaLevel + waveHeight - terrainHeight
    wetZoneWidth = 0.3  // 湿沙带宽度（米）
    
    if abs(waterDepth) < wetZoneWidth:
      // 在湿沙带内
      wetness = 1.0 - abs(waterDepth) / wetZoneWidth
      
      // 湿沙颜色: 变暗 + 增加高光度
      terrainAlbedo *= lerp(1.0, wetSandDarkenFactor, wetness)
      terrainRoughness *= lerp(1.0, wetSmoothnessFactor, wetness)
      
    // 可选: 后退水迹 (receding water line)
    if waterDepth < 0 and waterDepth > -recedingTrailWidth:
      // 水面刚退去，地面仍湿 → 水位变化率决定湿润度
      wetness *= waterRecedingFactor
```

### 波浪爬升计算 (Wave Run-Up)

波浪冲向海岸后在斜面上的爬升高度：

```
Wave Run-Up Calculation:
  // 经验公式: R = 0.158 * sqrt(Hs * L0)
  // Hs = 有效波高, L0 = 深水波长
  
  runUpHeight = waveRunUpCoefficient * sqrt(waveAmplitude * deepWaterWavelength)
  
  // 沿地形坡度投影
  slopeAngle = acos(dot(terrainNormal, upVector))
  horizontalRunUp = runUpHeight / tan(slopeAngle)
  
  // 更新海岸线泡沫边界的最高位置
  foamHighWaterMark = seaLevel + waveHeight + runUpHeight
```

### 离岸流与回冲模拟 (Rip Current & Backwash)

波浪冲向海岸后回退产生的离岸流，对浮力物体施加水流动：

```
Backwash Current:
  // 回冲速度方向: 沿地形坡度向下（回海水方向）
  terrainHeight = sampleTerrainHeight(currentPos.xz)
  slopeDir2D = normalize(gradient(terrainHeight))
  
  // 回冲速度取决于波浪能量和地形坡度
  backwashSpeed = waveEnergy * slopeFactor * (1.0 - dampFactor)
  currentVelocity += slopeDir2D * backwashSpeed

Rip Current (离岸流):
  // 离岸流在海岸线不规则处形成（地形凹陷处）
  // 简化模型: 检测海岸线曲率，在凹陷处加速向海流
  shorelineCurvature = computeShorelineCurvature(position, depthBuffer)
  if shorelineCurvature < ripFormationThreshold:
    ripStrength = abs(shorelineCurvature - ripFormationThreshold) * ripScale
    ripDirection = -shoreNormDirection  // 离岸方向
    currentVelocity += ripDirection * ripStrength
```

---

## 浮力系统

### 刚体浮力 (RigidBody Buoyancy)

浮力系统为水中的刚体提供物理正确的浮力和阻力。核心原理：阿基米德浮力 + 流体阻力。

```
System "BuoyancySimulation":
  1. 采样水面高度（从 FFT heightMap CPU readback 或 GPU→CPU 异步读取）
  2. 如果物体低于水面: Apply buoyancy force (F = ρ * g * V_displaced)
  3. 应用水阻力
```

### 沉浸体积计算

使用预定义的采样点集合近似船体形状，计算沉浸体积：

```
Sample Points for Hull Approximation:
  对每个采样点 (局部空间坐标):
    1. 转换到世界空间:
       worldPoint = bodyTransform * samplePoint
       
    2. 查询该点的水面高度:
       waveHeight = GetWaveHeight(worldPoint.x, worldPoint.z, time)
       waterSurface = seaLevel + waveHeight
       
    3. 判断浸没深度:
       submersion = waterSurface - worldPoint.y
       submersion = clamp(submersion, 0.0, 2.0 * sampleRadius)
       
    4. 计算该采样点贡献的浸没体积:
       // 使用球形近似: 浸没的球冠体积
       h = submersion
       r = sampleRadius
       V_partial = π * h² * (3*r - h) / 3
       
    5. 累积总浸没体积:
       totalSubmergedVolume += V_partial
```

**采样点配置策略**：

| 船体类型 | 采样点数 | 分布 | 说明 |
|---------|---------|------|------|
| 简单浮筒 | 8-16 | 均匀分布在船底 | 基本浮力 |
| 小船/皮划艇 | 32-64 | 船底轮廓 | 准确倾斜响应 |
| 大船/战舰 | 128-256 | 船体网格采样 | 精确吃水模拟 |
| 任意刚体 | 16-32 | 包围盒分层采样 | 通用fallback |

**采样点优化**：使用 Poisson Disk 在船体投影面上生成采样点（而非均匀网格），可以用更少的采样点覆盖相同的船底面积。采样点位置离线预计算，存储在 Buoyancy Component 中。

### 浮力计算

```
Buoyancy Force:
  F_buoyancy = ρ_water * g * V_submerged * upVector
  
  其中:
    ρ_water = 1025 kg/m³ (海水) 或 1000 kg/m³ (淡水)
    g = 9.81 m/s²
    V_submerged = totalSubmergedVolume (从采样点累积)
    
  // 施力点: 浸没体积的质心 (浮心)
  buoyancyCenter = weightedAverage(samplePoints, submersion_i)
  
  // 施加浮力到刚体
  rigidBody.AddForceAtPosition(F_buoyancy, buoyancyCenter)
```

### 阻力计算 (Drag Forces)

```
Linear Drag (粘性阻力):
  // 与速度成正比，模拟水的粘性
  v = rigidBody.GetLinearVelocity()
  F_linearDrag = -dragForce * v * submergedRatio

Quadratic Drag (压力阻力):
  // 与速度平方成正比，模拟湍流阻力
  v_sq = v * length(v)
  F_quadraticDrag = -quadraticDragForce * v_sq * submergedRatio

Angular Drag:
  ω = rigidBody.GetAngularVelocity()
  τ_drag = -angularDragForce * ω * submergedRatio

// submergedRatio = clamp(V_submerged / V_total, 0, 1)
// 部分浸没时按比例缩放阻力
```

### 水流影响

```
Water Current Influence:
  // 查询当前位置的水流速度
  currentVelocity = GetWaterCurrent(worldPos)
  
  // 水流可以来自:
  // 1. 全局海流 (Ocean 配置)
  // 2. 河流流向 (Terrain / WaterBody 配置)
  // 3. 离岸流/回冲 (海岸线动态计算)
  // 4. 天气驱动的风暴潮
  
  // 水流对物体的影响
  relativeVelocity = rigidBody.GetLinearVelocity() - currentVelocity
  F_waterCurrent = -currentInfluence * relativeVelocity * submergedRatio
```

### 水位查询与异步回读

```
Water Height Query:
  // 高频查询 (每物理步) - 使用上一帧的 CPU 回读数据
  // 低频查询 (>物理步) - 直接GPU回读 (1帧延迟可接受)
  
  Async Readback Pipeline:
    Frame N: GPU 计算 FFT → heightMap 写入 GPU buffer
    Frame N+1: GPU→CPU async readback → heightDataCPU 可用
    Frame N+2: BuoyancySystem 使用 heightDataCPU 计算浮力
    
    对于 N 个物体的查询:
      - 批量读取: 一次性回读所有物体位置的height到统一buffer
      - 避免每个物体单独回读 (减少 readback 调用)
```
```

---

## 交互式波浪

### 物体-水面交互 (Object-Water Interaction)

当物体进入或在水面移动时，产生局部波浪扰动：

### 粒子涟漪生成 (Particle-Based Ripple)

使用纹理传播的方式模拟物体产生的涟漪：

```
Ripple Propagation (以纹理为基础):
  1. Ripple Source Buffer (R16G16_SNORM, 256×256):
     // 每帧写入扰动源
     for each interacting object:
       screenUV = projectWaterPosition(obj.worldPos)
       rippleSource[screenUV] = waveImpulse * rippleStrength
       
  2. Ripple Propagation Compute:
     // 2D 波方程数值解 (类似浅水方程)
     for each texel:
       h = currentHeight[texel]
       h_neighbors = average of 4 neighbors
       
       // 离散波动方程: ∂²h/∂t² = c² * ∇²h
       newHeight = 2*h - previousHeight + c² * (h_neighbors - h)
       
       // 衰减
       newHeight *= rippleDamping
       
  3. 将涟漪高度叠加到 Ocean Shader:
     oceanHeight += sampleRippleTexture(worldPos.xz)
```

**Ripple Source 类型**：
| 事件 | 参数 | 说明 |
|------|------|------|
| Object Enter Water | impulseStrength, splashRadius | 物体落入水面 |
| Object Move (Boat) | wakeStrength, wakeSpreadAngle | 船行波 |
| Explosion / Impact | blastStrength, blastRadius | 爆炸冲击 |
| Rain Drop | dropStrength, dropRadius | 单滴雨水 |

### 船行波 (Boat Wake)

船只在水中移动产生的 V 形航迹：

```
Boat Wake:
  1. Wake Profile (Kelvin Wake Pattern):
     // 船头尖波 + 扩散横波
     wakeAngle = 19.47° (Kelvin angle, 深水)
     
     // 沿船行进方向绘制扩散波纹
     for each wake sample point:
       distBehind = dot(samplePos - boatPos, -boatForward)
       lateralDist = dot(samplePos - boatPos, boatRight)
       
       // 尖波 (船头)
       bowWave = exp(-lateralDist² / bowWidth²) * cos(distBehind * bowFreq)
       
       // 扩散横波
       spreadWave = exp(-lateralDist² / spreadWidth²) * cos(lateralDist * spreadFreq)
       
       wakeHeight = boatSpeedFactor * (bowWave + spreadWave)
       
  2. Wake Foam:
     // 船行波破碎区域产生泡沫
     wakeFoam = wakeHeight > foamThreshold ? wakeHeight * foamFactor : 0
     
  3. 渲染到 Wake RenderTexture:
     // 叠加到全局 WakeFoam RT
     drawWakeToTexture(wakeHeight, wakeFoam, boatTransform)
```

### 波浪吸收 (Wave Absorption Near Shore)

海岸线几何体附近的波浪能量被吸收，减少反弹和伪影：

```
Shore Absorption:
  // 在FFT displacement中应用空间变异的吸收mask
  absorptionMask: Texture2D R8_UNORM (预计算)
    0.0: 完全吸收 (陆地内部)
    1.0: 无吸收 (开阔水域)
    
  预计算:
    对每个FFT网格顶点:
      shoreDistance = distanceToShore(worldPos)
      absorptionMask = smoothstep(0, absorptionWidth, shoreDistance)
      
  Ocean Shader 中应用:
    displacement *= absorptionMask
    // 注意: 仅吸收高频部分，保留涌浪 (低频级联不应用吸收)
    cascade0_displacement *= absorptionMask
    cascade1_displacement *= lerp(1.0, absorptionMask, 0.5)
```

### 交互贴花 (Decal-Based Interaction Stamps)

短时交互效果（脚印、物体落地飞溅）使用贴花系统在海洋纹理上盖印：

```
Water Decal Stamp:
  1. 创建 stamp 纹理 (64×64, R16F):
     // 预计算的扰动图案 (如圆形涟漪、溅射图案)
     
  2. 投影到海洋高度图:
     stampWorldPos = interactionWorldPos
     stampRadius = interactionStrength * baseRadius
     
     for each texel in stamp coverage area:
       worldUV = (texelWorldPos - oceanOrigin) / oceanSize
       displacement[texel] += stampTexture * stampFade(distance)
       
  3. 衰减与寿命:
     stampLife -= dt
     stampStrength *= stampFadeCurve
     if stampLife <= 0: remove stamp
```

---

## 水下生物群系

### 生物群系定义

不同水域类型具有不同的视觉特征，通过生物群系参数驱动：

| 群系 | 吸收色 | 散射色 | 焦散强度 | 雾密度 | 特征 |
|------|--------|--------|---------|--------|------|
| **Tropical (热带)** | (0.05, 0.02, 0.01) | Turquoise | 1.5x | 低 | 清澈蓝绿、明亮焦散 |
| **Coastal (沿海)** | (0.15, 0.08, 0.03) | Greenish | 1.0x | 中 | 偏绿、悬浮沉积物 |
| **Deep Ocean (深海)** | (0.40, 0.10, 0.03) | Deep Blue | 0.3x | 低(近表面)/高(深层) | 深蓝、弱焦散 |
| **Arctic (极地)** | (0.02, 0.01, 0.01) | Ice Blue | 1.2x | 极低 | 冰蓝、高能见度 |
| **Swamp (沼泽)** | (0.80, 0.30, 0.15) | Murky Green | 0.2x | 高 | 浑浊、低能见度 |
| **River (河流)** | (0.25, 0.12, 0.05) | Fresh Water | 0.8x | 中-高 | 淡水、随流速变化 |

### 生物群系混合

与地形生物群系类似，水域群系之间也通过噪声驱动的遮罩平滑过渡：

```
UnderwaterBiomeBlending:
  对每个水下像素:
    biomeA, biomeB = queryBiomes(worldPos)
    blendFactor = noiseDrivenBlend(worldPos, biomeA, biomeB)
    
    absorption = lerp(biomeA.absorption, biomeB.absorption, blendFactor)
    scattering = lerp(biomeA.scatteringColor, biomeB.scatteringColor, blendFactor)
    fogDensity = lerp(biomeA.fogDensity, biomeB.fogDensity, blendFactor)
```

### 光吸收系数 (Per-Biome Spectral Absorption)

```
Spectral Absorption (3-band approximation, units: m⁻¹):

                  R      G      B
  Tropical:    0.05   0.02   0.01
  Coastal:     0.15   0.08   0.03
  DeepOcean:   0.40   0.10   0.03
  Arctic:      0.02   0.01   0.01
  Swamp:       0.80   0.30   0.15
  River:       0.25   0.12   0.05
  Default:     0.30   0.05   0.02

// 最终水下颜色:
underwaterColor = sceneColor * exp(-depth * absorption) + scatteringColor * (1 - exp(-depth * absorption))
```

### 水下粒子效果

```
Underwater Particles:
  1. Bubbles (气泡):
     - 从水底、物体运动、波浪破碎处产生
     - 上升运动: velocity.y = bubbleRiseSpeed + turbulence
     - 大小: 随机 0.5mm - 5mm
     - 密度: biome.bubbleDensity * depthFactor
     
  2. Plankton (浮游生物):
     - 悬浮在水体中上层
     - 微弱自发光 (生物荧光)
     - 随水流漂移: velocity = waterCurrent + brownianNoise
     - 密度: biome.planktonDensity
     - 日夜循环: 夜间浮游生物密度 ×1.3 (垂直迁移模拟)
     
  3. Sediment (沉积物):
     - 靠近海底分布
     - 波形运动/物体碰撞激起
     - 沉降: 被扰动后缓慢下沉
     - 密度: biome.sedimentDensity * distToSeaFloor
     
Particle Render:
  - 使用 GPU 粒子系统 (Compute Shader 更新 + Graphics Pipeline 渲染)
  - 气泡: 半透明球体 + 环境反射
  - 浮游生物: 点精灵 + 微弱发光
  - 沉积物: 小不规则Mesh或点精灵
```

---

## 天气集成

### 风 → 波浪映射

天气系统的风参数通过曲线映射到海洋参数：

```
Weather → Ocean Mapping:
  // 风速 → 波高 (非线性关系)
  waveHeight = waveHeightBase * windToWaveScale.Evaluate(windSpeed)
  
  // 典型曲线:
  // 0 m/s  → scale 0.0  (镜面)
  // 5 m/s  → scale 0.3  (微浪)
  // 10 m/s → scale 0.7  (中等海浪)
  // 15 m/s → scale 1.0  (大浪)
  // 20 m/s → scale 1.3  (暴风浪)
  // 25 m/s → scale 1.5  (狂浪)
  
  // 风速 → 波浪尖锐度
  choppiness = choppinessBase * windToChoppinessScale.Evaluate(windSpeed)
  
  // 风速 → 白浪阈值
  whitecapCoverage = 0.0
  if windSpeed > whitecapThreshold:
    whitecapCoverage = (windSpeed - whitecapThreshold) * whitecapScale
    whitecapCoverage = clamp(whitecapCoverage, 0, 1)
```

### 降雨 → 涟漪映射

```
Rain → Ripple Mapping:
  // 降雨强度 → 涟漪密度
  rippleDensity = rainToRippleDensity.Evaluate(rainIntensity)
  
  // 涟漪生成:
  // 每帧在随机水面位置生成 ripple source
  ripplesPerFrame = rippleDensity * oceanSurfaceArea / avgRippleRadius²
  
  for i in 0..ripplesPerFrame:
    randomPos = random2D() * oceanSize
    rippleStrength = random(0.5, 1.0) * rainIntensity * dropStrength
    EmitRipple(randomPos, rippleStrength, rippleRadius=0.1m)
    
  // 涟漪累积使水面法线微扰动
  rainNormalPerturbation = sampleRippleTexture * rainNormalStrength
  oceanNormal = blendNormals(oceanNormal, rainNormalPerturbation)
```

### 风暴 → 波浪增强

```
Storm Effect:
  // 风暴强度 (0-1) 来自天气系统
  stormIntensity = weatherSystem.GetStormIntensity(worldPos)
  
  // 风暴增强波浪幅度
  waveAmplitude *= 1.0 + stormIntensity * stormWaveBoost
  
  // 风暴增强尖锐度
  choppiness *= 1.0 + stormIntensity * stormChopBoost
  
  // 风暴潮 (海平面抬升)
  stormSurge = stormSurgeHeight.Evaluate(stormIntensity)
  effectiveSeaLevel = seaLevel + stormSurge
  
  // 风暴驱动水流 (风生流)
  stormCurrent = windDirection * windSpeed * stormDriftFactor * stormIntensity
  
  // 风暴降低水下能见度
  underwaterVisibility *= 1.0 - stormIntensity * 0.7
```

### 天气过渡

```
Weather Transition:
  // 天气参数平滑过渡 (避免突变)
  transitionSpeed = 0.1  // 过渡速率 (per second)
  
  currentWindSpeed = lerp(currentWindSpeed, targetWindSpeed, transitionSpeed * dt)
  currentRainIntensity = lerp(currentRainIntensity, targetRainIntensity, transitionSpeed * dt)
  
  // 过渡期间，海洋参数随天气参数同步过渡
  // 通过OceanWeatherBinding中的曲线动态采样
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

### 级联LOD选择策略

```
Cascade LOD per Ocean Patch:
  每个 patch (e.g., 64m × 64m) 独立选择激活的级联:
  
  distToCamera = distance(cameraPos, patchCenter)
  
  if distToCamera < 50m:
    cascades = {C0, C1, C2}          // 全部级联
    tessFactor = maxTessFactor
  elif distToCamera < 150m:
    cascades = {C1, C2}              // 中去掉最高频
    tessFactor = maxTessFactor * 0.5
  elif distToCamera < 400m:
    cascades = {C2}                  // 仅涌浪
    tessFactor = maxTessFactor * 0.25
  elif distToCamera < 1000m:
    cascades = {}                    // 无FFT, 使用预计算低频高度图
    tessFactor = 4
  else:
    cascades = {}                    // 远距离: 简单平面 + 环境反射
    tessFactor = 1
```

### FFT分辨率缩放

```
FFT Resolution Scaling:
  距离相机越远的Cascade，可使用降分辨率的FFT:
  
  Cascade 0 (10m 覆盖): 256×256 FFT (全分辨率)
  Cascade 1 (100m 覆盖): 256×256 FFT → 远距离降为 128×128
  Cascade 2 (1000m 覆盖): 256×256 FFT → 远距离降为 64×64
  
  降采样在Compute Shader中通过频域截断实现:
    // 丢弃高频分量 (超过降采样Nyquist的部分)
    // 再做较小尺寸的IFFT
    lowResH0 = truncateHighFrequency(H0, targetResolution)
    lowResDisplacement = IFFT(lowResH0)
```

### Async Compute for FFT

```
Async Compute Pipeline:
  使用Vulkan Async Compute Queue并行执行FFT:
  
  Frame N:
    Graphics Queue: 渲染场景Opaque + Ocean (使用上一帧FFT结果)
    Async Compute Queue: 计算本帧FFT (Cascade 0, 1, 2)
    
  Frame N+1:
    Graphics Queue: 渲染场景Opaque + Ocean (使用Frame N的FFT结果)
    Async Compute Queue: 计算本帧FFT
    
  效果: FFT计算与渲染完全重叠，FFT延迟1帧 (视觉不可见)
  
  同步:
    使用Timeline Semaphore:
      1. Graphics Queue signals semaphore when ocean pass starts
      2. Async Compute waits for FFT input ready, signals when FFT done
      3. Graphics Queue waits for FFT complete before using results
```

### 性能预算参考

| 阶段 | 预算 (ms) | 说明 |
|------|-----------|------|
| FFT Compute (3 cascades, 256²) | ~0.5ms | Async Compute, 不阻塞Graphics |
| Ocean Mesh Tessellation | ~0.1ms | Hull Shader + Domain Shader |
| Ocean Shading (Fragment) | ~0.8ms | Full res, 包含反射/折射 |
| Planar Reflection (每3帧) | ~1.5ms | 额外场景渲染 |
| Underwater Pass | ~0.3ms | 仅水下时 |
| SSR Ray March | ~0.4ms | 取决于步数 |
| Caustics Compute | ~0.2ms | Async Compute |
| Buoyancy CPU Readback | ~0.05ms | CPU, 异步 |
| Ripple Propagation | ~0.1ms | Compute Shader |

**总计 (典型场景)**: ~2.5ms/frame @ 1440p, RTX 3070-class GPU
**总计 (水下场景)**: ~3.5ms/frame (增加水下Pass + God Rays + 焦散)

---

## 编辑器工具

### Ocean参数面板

编辑器提供Ocean参数的实时控制面板：

```
Ocean Editor Panel 布局:
┌──────────────────────────────────────────┐
│ Ocean Settings                           │
├──────────────────────────────────────────┤
│ Preset: [Calm ▼] [Save] [Load] [Reset]  │
├──────────────────────────────────────────┤
│ Wind                                      │
│   Direction: [↗ 135°] [Gizmo]            │
│   Speed:     [━━━━━━━○━━━━] 12.5 m/s     │
├──────────────────────────────────────────┤
│ Waves                                     │
│   Amplitude: [━━━━○━━━━━━] 1.2           │
│   Choppiness:[━━━━━○━━━━━] 0.8           │
│   Suppression:[━━○━━━━━━━] 0.15          │
│   Swell Amp: [━━━━━━○━━━━] 0.6           │
├──────────────────────────────────────────┤
│ Foam                                      │
│   Intensity: [━━━━━○━━━━━] 0.7           │
│   Shore Foam: [━━━━━━○━━━━] 0.9          │
├──────────────────────────────────────────┤
│ Underwater                                │
│   Biome: [Tropical ▼]                     │
│   God Rays: [━━━━━━━○━━━] 0.6            │
│   Caustics: [━━━━━━━○━━━] 1.0            │
│   Visibility:[━━━━━━━━○━━] 15.0m          │
├──────────────────────────────────────────┤
│ Advanced                                  │
│   FFT Resolution: [512 ▼]                │
│   Cascade Count: [3]                      │
│   Deep Water Depth: 200m                  │
│   Shore Absorption: [✓]                   │
├──────────────────────────────────────────┤
│ [▶ Preview] [⏹ Stop] [🔲 Toggle Wire]   │
└──────────────────────────────────────────┘
```

### 预设 (Presets)

```
OceanPreset Library:

  Calm (平静):
    windSpeed: 3 m/s
    waveAmplitude: 0.2
    choppiness: 0.1
    foamIntensity: 0.05
    // 小涟漪, 镜面反射强

  Moderate (中等):
    windSpeed: 10 m/s
    waveAmplitude: 0.8
    choppiness: 0.5
    foamIntensity: 0.4
    // 明显的波浪, 适中白浪

  Storm (风暴):
    windSpeed: 22 m/s
    waveAmplitude: 1.8
    choppiness: 1.2
    foamIntensity: 1.0
    // 大浪, 大量白浪, 暴风浪

  Custom (自定义):
    // 用户定义的所有参数
    // 可保存为命名预设, 跨项目共享
```

### 风向Gizmo

在编辑器视口中显示风向可视化控件：

```
Wind Direction Gizmo:
  - 圆盘形Gizmo放置在海面上方
  - 箭头指示当前风向
  - 拖拽箭头旋转调整风向
  - Gizmo周围显示波浪传播方向预览 (粒子线)
  - 按风速着色: 微风=绿色, 中风=黄色, 暴风=红色
```

### 实时预览

```
Real-Time Ocean Preview:
  - 编辑器视口中实时渲染海洋效果
  - 参数调整即时反映 (无需Cook)
  - 可暂停波浪动画以检查特定帧的波形
  - 线框模式展示Tessellation网格密度
  - 级联可视化: 不同颜色显示不同Cascade的覆盖区域
  
  预览控制:
    - 时间缩放: 加速/减速波浪动画 (用于检查波浪形态)
    - 冻结时间: 暂停动画, 检查静态波形
    - 相机: 自由飞行 + 固定水面视角 + 水下视角
```

### 波浪频谱可视化 (Wave Spectrum Visualizer)

```
Wave Spectrum Visualizer:
  - 2D频谱图 (k-space 显示)
    横轴: kx (波矢量X)
    纵轴: ky (波矢量Y)
    亮度: 频谱能量 P(kx, ky)
    
  - 方向分布图 (极坐标)
    角度: 波浪传播方向
    半径: 波数 |k|
    颜色: 频谱能量
    
  - 频谱随时间演变动画
    显示 H(k,t) 相位旋转
    
  用途:
    - 验证风向是否正确影响频谱方向分布
    - 检查频域截断 (Cascade范围)
    - 调试Phillips vs JONSWAP频谱差异
```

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

GetWaterCurrent(worldPos: float3) → float3
  查询指定位置的水流速度（含全局海流 + 离岸流 + 风暴流）

GetWaterDepth(worldPos: float3) → float
  查询指定位置的水深 (seaLevel + waveHeight - terrainHeight)

GetUnderwaterBiome(worldPos: float3) → UnderwaterBiome
  查询指定位置的水下生物群系参数

GetShoreDistance(worldPos: float3) → float
  查询到最近海岸线的距离（用于生物群系过渡和效果衰减）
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
| Planar + SSR + Cubemap 反射分层 | 单种反射技术无法兼顾质量和性能；Planar 近处高精度，SSR 中距离，Cubemap 远距离 |
| 反射技术按距离混合 | 避免硬切换造成的视觉突变；过渡带平滑插值 |
| 焦散由 FFT 高度场实时计算 | 比预烘焙焦散贴图更动态；随波浪和太阳位置实时变化 |
| 焦散时间平滑（指数平均） | 减少帧间 flickering；累积多帧焦散结果 |
| 波长相关吸收 (RGB分离) | 比单通道吸收更真实；红色先消失、蓝色最后消失符合物理 |
| 水下雾使用指数高度雾变体 | 适应水中悬浮粒子浓度随深度指数衰减的特点 |
| 波浪吸收mask | 避免波浪"穿透"海岸几何体；预计算吸收贴图在Shader中应用 |
| 动态UV泡沫贴图 | 比纯程序化泡沫更自然；多层不同速度叠加模拟流动 |
| 采样点法近似浸没体积 | 比三角网格精确计算快100x；可接受精度损失（航运仿真已证明足够） |
| Poisson Disk采样点分布 | 比均匀网格更高效；相同点数覆盖更均匀 |
| 异步回读 + 1帧延迟浮力 | 浮力物理对1帧延迟不敏感（60fps下≈16ms延迟）；避免GPU stall |
| 涟漪纹理传播 | 比FFT重计算快；适合局部小范围交互；支持多个交互源同时存在 |
| 船行波使用Kelvin模型 | 物理正确的V形角度（19.47°）；深水条件下视觉效果准确 |
| 交互贴花用于短时效果 | 灵活的stamp系统；适合脚印、飞溅等短寿命效果；无需持续计算 |
| 水下生物群系参数化 | 不同水域视觉特征差异巨大（热带vs深海）；参数化便于美术调整 |
| 生物群系噪声过渡 | 避免硬边界；与PCG生物群系过渡机制一致 |
| 天气曲线映射 (风→浪) | 非线性关系不适合线性插值；曲线给美术精确控制 |
| 风暴潮海平面抬升 | 真实风暴中海平面局部抬升可达数米；对海岸线游戏逻辑影响显著 |
| 级联LOD按patch选择 | 比全局统一LOD更灵活；patch级控制减少不必要的计算 |
| FFT分辨率随距离缩放 | 远处Cascade不需要全分辨率；频域截断计算量减半以上 |
| Async Compute for FFT | FFT计算与渲染重叠，有效隐藏计算延迟 |
| 编辑预设 (Calm/Moderate/Storm) | 快速切换场景氛围；减少逐个参数调试时间 |
| 风向Gizmo | 直观的方向控制；比输入角度数字更高效 |
| 频谱可视化 | 调试/验证频域操作；确保FFT参数产生期望的波浪形态 |

---

## 后续扩展

- **水下体积散射**（真实 God Rays）
- **交互式波浪**（物体落入水面产生涟漪）
- **海洋生态系统**（鱼群、海草）
- **天气耦合**（风暴增强波浪）
- **动态水位系统**（潮汐、洪水、可排水区域）
- **水下音频**（声音衰减、混响变化）
- **冰面渲染**（极地群系、冰层覆盖与破碎）
- **海洋流场**（大规模洋流数据驱动、浮力物体漂移）

---

## 被依赖

- `05-scene-world.md` — 空间位置
- `11-editor.md` — Ocean 参数面板
- `22-sequencer.md` — 过场动画中海洋时间控制
- `07-physics.md` — BuoyancySystem 集成；水流查询；水下物理材质
- `17-terrain.md` — 海岸线检测；地形高度查询（水深计算）；湿沙效果
- `19-pcg.md` — 水下生物群系驱动PCG植被（珊瑚、海草）；水岸线PCG（芦苇、红树林）
- `09-audio.md` — 水下音频效果；海浪声源放置
- `31-weather.md` — 天气参数映射到海洋（风速→波高、降雨→涟漪、风暴→增强），属于运行时集成点而非 `duct_ocean` 的硬 target 依赖
- `23-ai-navigation.md` — 水体深度 > AI涉水能力时标记为不可行走区
- `10-scripting.md` — Lua 脚本查询波浪高度/水流/Buoyancy状态
