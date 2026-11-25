---
id: post-processing
layer: 4
title: Post-Processing
status: v0
path: engine/rendering/postprocess/
group: renderer
cmake_targets: [duct_postprocess]
depends_on: [core, rendering-rhi, gpu-runtime, render-core, pipeline-cache]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L4: Post-Processing Pipeline

## 职责

在 SceneColor 渲染完成后、UI Pass 之前执行的一系列屏幕空间后处理效果。作为 Frame Graph 中的独立 Pass 组成管线。负责将 HDR 场景颜色转换为最终呈现给显示器的 LDR 图像，同时提供抗锯齿、环境光遮蔽、屏幕空间反射、景深、运动模糊、色调映射、色彩分级等效果。

后处理管线是整个渲染流程的"最后一公里"——它不创建几何体也不直接与光源交互，而是对场景颜色的像素级操作。管线的设计目标是：在保证视觉质量的前提下，通过 Frame Graph 的资源别名化和 Pass 条件执行来实现可预测的 GPU 性能预算。RF-00 后，后处理只能声明 pass 输入/输出、quality policy 和 pipeline slot；FrameGraph 是 frame resource state、pass scheduling、barrier、lifetime、aliasing 的最终 owner。

## 依赖

- `03a-rendering-rhi.md` — Frame Graph、RHI、Compute Shader、Vulkan 管线状态管理、资源屏障。所有后处理 Pass 通过 Frame Graph 声明输入/输出资源，不直接依赖 Scene 或 Scene Renderer
- `02-core-foundation.md` — Math（SIMD 向量运算、Halton 序列生成）
- `03f-pipeline-cache.md` — shader package bytecode 格式与 backend 对应关系（`shader::ExpectedBytecodeFormatForBackend`）

---

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **Frame Graph 驱动** | 所有 Pass 声明输入/输出、access stage/queue intent 和 imported output policy；FrameGraph 最终拥有调度、资源状态、barrier、lifetime 和 aliasing |
| **Pass 条件执行** | 每个 Pass 可独立开关；未引用 Pass 的剔除由 FrameGraph compiler 负责，当前 v0 尚未完成 |
| **内存别名化** | FrameGraph 目标能力；当前 v0 不提供自动别名化，post pass 不得私自拥有 aliasing 策略 |
| **分级质量** | Ultra/High/Medium/Low 四档，每档开关不同的 Pass 并使用不同的内部参数 |
| **可扩展上采样** | 通过抽象接口支持 TAAU、DLSS、FSR2/3、TSR 等多种上采样方案 |
| **后处理体积混合** | 全局设置 + 局部 Post-Process Volume 的加权混合，支持箱体和球体两种形状 |

---

## 模块划分

### Forward 相机介质输入

Forward 在进入 PostChain 前，以场景线性 HDR 合成空中透视与高度雾。不透明表面按 SceneDepth
合成；透明表面按各片元自己的深度合成，再按材质 alpha 混合。相机介质不写深度，
Motion 与 SceneDepth 仍描述原始几何。TAA 和 CAS 处理合成后的 HDR，之后才测光、Bloom 和
Tonemap。显示叠加仍在 Tonemap 之后；照明调试与烘焙捕获绕过相机介质。

### PostChain

`duct_postprocess` 的 `PostChain` 拥有 TAA、CAS、曝光、Bloom 与 Tonemap 的 prepare/build/retire。

`PostChain` 是不可复制、不可移动的独占 GPU owner。显式 Destroy 前必须满足既有 GPU retirement 前置；析构不隐式 WaitIdle。Build 校验输入和输出 binding 的 graph scope/reset epoch，正常追加 pass 不使已有 binding 失效。

- `PostChain` 接收显式 SceneColor（scene-linear HDR）与 display 输出（ViewportTexture ACES
  UNORM 或 swapchain sRGB）。资源访问和同步均由 FrameGraph 声明。
- Forward `BuildGraph` 调用 `PostChain::Build`；`render_pipeline_forward::FrameTargets` 不再接收 Tonemap
  bytecode，也不再拥有 Tonemap 状态。`duct_postprocess` 不 include Forward pipeline headers.

- 输入 `Image` 必须包含有效 `rhi::TextureHandle`、非零尺寸、已定义 HDR format 和
  concrete initial RHI state；tonemap 将该状态传入 FrameGraph imported texture，不猜测或
  重置调用方拥有的资源状态。
- 输出 `Image` 描述目标尺寸与格式；tonemap pass 通过 graphics pipeline
  采样 HDR SceneColor，并以 fullscreen triangle 写出 LDR 结果。
- `CreateTonemapProgram()`、`CreateTonemapInputBinding()` 和 `BindTonemapPassInput()` 接收
  `gpu_runtime::Runtime&`。GPU Runtime 管理 bind group、descriptor slot 和 sampler cache 的寿命。
- tonemap pass 支持两种输出目标（`AddTonemapPass`）：
  - **swapchain 直出**：调用方必须先用 FrameGraph 导入当前帧 backbuffer，并把 handle 写入
    `desc.ldrOutput.resource`；`AddTonemapPass` 不隐式导入 swapchain，因为 current-frame
    `frameSerial/frameSlot` 属于 render pipeline owner。该输出使用
    `colorAttachment.target.kind = Swapchain`、`initialState = ResourceState::Present`、
    `finalState = ResourceState::Present`。runtime-app 的 "scene" 模式走此路径，行为保持不变。
  - **texture 输出**（`ldrOutput.texture` 有效）：`colorAttachment.target.kind = Texture`、
    `target.texture = ldrOutput.texture`、`initialState` 由调用方声明、`finalState =
    ResourceState::ShaderRead`。
    editor render path 走此路径，把 tonemap 写到 LDR `ViewportColor`(`R8G8B8A8_UNorm`,
    `ColorAttachment | Sampled`) 中间纹理，供后续唯一的 swapchain pass 在面板内采样合成。
    UI 永远不直接采样未 tonemap 的 HDR `SceneColor`。
- Forward 按 `TAA → CAS → Exposure → Bloom → Tonemap` 处理场景色（只执行当前开启的环节）。
  网格、选择轮廓和世界辅助线在 Tonemap 后依次混合到 `DisplayAcesUnorm` 的 `ViewportColor`；
  网格直接使用主题显示色，不进入测光、Bloom 或 ACES。
- `PostChain` 独占手动/自动曝光及其 Bloom 变体的 `TonemapPassResources`；
  Bloom 变体按需创建。输入绑定按 OutputId、帧槽及变体复用。
  输出格式改变时先退休旧绑定再重建程序，不清除曝光历史。输入纹理在执行前绑定；程序销毁使用已完成的
  GPU retirement token。`outputFormat` 必须与 `ldrOutput.format` 一致。
- Bloom 默认关闭，只在正常 Lit 显示视图且强度非零、源尺寸至少 2×2 时录制；
  探针采集、线框与照明调试视图保留原 Tonemap 路径。Compute 直接读取当帧曝光缓冲，
  不改变测光范围。计算与合成见 [Bloom](#7-bloom)。
- 金字塔纹理由 FrameGraph transient pool 回收；每个输出的帧槽保留描述符，
  物理输入不变时不重写，输出退休时按 GPU token 回收。独立 Tonemap 调用者不需要提供 Bloom。

### 1. Motion Vector Pass

Motion Vector 是 TAA、Motion Blur、DLSS/FSR 等多项后处理技术的共同基础输入。它描述了每个像素从上一帧到当前帧的屏幕空间位移。

#### 生成方式

**每对象运动向量（Per-Object Motion Vector）**——主要来源：

```
// Vertex Shader: 输出两个裁剪空间位置
currentClipPos  = viewProj * currentModel * localPos
previousClipPos = prevViewProj * previousModel * localPos

// 写入 GBuffer 的 MotionVector RT (RG16F)
motionVector = currentClipPos.xy / currentClipPos.w - previousClipPos.xy / previousClipPos.w
```

每对象运动向量的优势：
- 精确捕捉刚体运动（旋转、平移、缩放）
- 正确处理骨骼动画（每顶点计算上一帧的蒙皮矩阵）
- 与 GPU-Driven 管线兼容（Object 的上一帧 Model 矩阵存储在 GPU Buffer 中）

**摄像机运动贡献**——当对象静止但摄像机移动时，运动向量完全由投影矩阵差异产生：

```
// 静态对象（World Position Offset = 0 的情况）
previousClipPos = prevViewProj * currentModel * localPos  // 注意：使用当前 Model 但上一帧 ViewProj
```

对于完全静态的场景（如建筑），运动向量退化为纯摄像机运动，精度要求降低。

#### 运动向量精度

| 方案 | 精度 | 开销 | 说明 |
|------|------|------|------|
| Per-Pixel | 最高 | 高 | 每个像素独立计算运动向量，正确处理顶点动画 |
| Per-Object | 中 | 低 | 整个对象使用统一的运动向量，小物体和静态场景足够 |
| Mixed | 自适应 | 中 | 大屏占比对象用 Per-Pixel，远处/小物体用 Per-Object |

Duct Engine 默认使用 Mixed 方案：屏幕空间覆盖面积 > 5% 的对象使用 Per-Pixel，其余使用 Per-Object。运动向量以 RG16F 格式存储（-1~1 NDC 偏移范围），在 GBuffer 中作为一个独立 RenderTarget。

#### 运动向量验证

为保证 TAA 重投影质量，需要验证运动向量的有效性：

```
isValid = (currentPos.x >= 0 && currentPos.x <= 1 && currentPos.y >= 0 && currentPos.y <= 1)
       && (previousPos.x >= 0 && previousPos.x <= 1 && previousPos.y >= 0 && previousPos.y <= 1)
       && (linearDepth < kMaxDepth)    // 排除天空盒（无限远）
```

无效的像素（如新出现的 disocclusion）标记为 `MOTION_VECTOR_INVALID`，TAA 将跳过历史混合，直接使用当前帧颜色。

---

### 2. Temporal Anti-Aliasing (TAA) — 深度展开

TAA 是后处理管线中最重要的质量锚点。它利用多帧的 sub-pixel jitter 采样累积，将锯齿（几何边缘和 shader aliasing）转换为接近超采样的结果。

#### 2.1 Jitter 序列

每帧在投影矩阵上施加 sub-pixel 偏移，使不同帧采样子像素位置不同：

```
// 投影矩阵 jitter
jitterX = (sample.x * 2.0 - 1.0) / viewportWidth
jitterY = (sample.y * 2.0 - 1.0) / viewportHeight
projMatrix[2][0] += jitterX
projMatrix[2][1] += jitterY
```

**Halton 序列（默认）**：

Halton(2,3) 序列在 2D 中生成低差异分布的采样点。默认使用 8 帧循环（8 个 sub-pixel 偏移），序列为：

```
Halton(2,3): base=2 [1/2, 1/4, 3/4, 1/8, 5/8, 3/8, 7/8, 1/16, ...]
             base=3 [1/3, 2/3, 1/9, 4/9, 7/9, 2/9, 5/9, 8/9, ...]
```

Halton 序列优势：
- 确定性（可重现）、易于计算（无预计算纹理）
- 低差异保证均匀覆盖
- 8 帧循环可被绝大多数人眼感知为稳定画面

**蓝色噪声（高质量备选）**：

预计算的 64x64 蓝色噪声纹理提供更优的感知质量——高频分量集中，低频分量被抑制，人眼不易察觉 shimmering（闪烁）：

```
// 蓝色噪声 jitter 采样
uint2 noiseCoord = pixelCoord % 64;
float2 jitter = blueNoiseTexture.Load(noiseCoord) - 0.5;
```

| Jitter 类型 | 质量 | 内存 | 感知闪烁 | 实现复杂度 |
|-------------|------|------|----------|-----------|
| Halton(2,3) 8帧 | 好 | 0 | 极轻微 | 极低 |
| Halton(2,3) 16帧 | 更好 | 0 | 几乎无 | 低 |
| Blue Noise 64x64 | 最好 | 16KB | 无 | 中 |
| Interleaved Gradient Noise | 中 | 0 | 轻微 | 极低 |

Duct Engine 默认使用 Halton(2,3) 8 帧，在 Ultra 画质下使用 Blue Noise 纹理。

#### 2.2 历史重投影与校验（History Rectification）

重投影像素位置计算：

```
float2 historyUV = currentUV - motionVector;

// 使用双线性采样从 HistoryColor 中读取
float3 historyColor = HistoryColor.Sample(bilinearSampler, historyUV);
```

**问题**：如果 historyUV 指向的像素在上一帧被遮挡（disocclusion）、或是不同表面（shading change）、或是阴影变化区域，直接混合会导致 ghosting（鬼影）。

**邻域钳制（Neighborhood Clamp）**——默认策略：

```
// 对当前帧 3x3 邻域计算 min/max
float3 colorMin = min(currentColor, min3x3(currentColor, pixelCoord))
float3 colorMax = max(currentColor, max3x3(currentColor, pixelCoord))

// 扩展范围以减少过度钳制
float3 boxCenter = (colorMin + colorMax) * 0.5
float3 boxExtent = (colorMax - colorMin) * 0.5
colorMin = boxCenter - boxExtent * 1.25
colorMax = boxCenter + boxExtent * 1.25

// 将 historyColor 钳制到 [colorMin, colorMax]
historyColor = clamp(historyColor, colorMin, colorMax)
```

**方差裁剪（Variance Clip）**——备选/组合策略，基于 3x3 邻域的均值和标准差：

```
float3 mu = mean3x3(currentColor, pixelCoord)
float3 sigma = sqrt(variance3x3(currentColor, pixelCoord, mu))

// 更严格的 clip：使用标准差而非简单的 min/max
// gamma = 1.0 (保守) 到 2.0 (激进)
historyColor = clamp(historyColor, mu - sigma * gamma, mu + sigma * gamma)
```

Duct Engine 在 Ultra 下使用 Variance Clip（`gamma=1.5`），High 及以下使用 Neighborhood Clamp。

#### 2.3 Ghosting 减除

即使有历史校验，某些场景（高对比度边缘、快速移动的细线）仍可能产生 ghosting。额外策略：

| 策略 | 说明 | 开销 |
|------|------|------|
| **Disocclusion 检测** | 深度差异 > 阈值 → feedbackFactor = 0（不用历史） | 低 |
| **Luminance 差异** | 亮度差异 > 阈值 → 降低 feedbackFactor | 低 |
| **Velocity 反压** | 运动向量幅度大 → 减小 feedbackFactor（快速运动多用当前帧） | 极低 |
| **动态 Feedback Factor** | `ff = clamp(ffBase / (1.0 + velocityLength * 100.0), 0.02, 0.1)` | 极低 |

#### 2.4 TAA 锐化（Contrast-Adaptive Sharpening）

TAA 的累积混合本质上是低通滤波，会使画面变"柔和"。锐化是恢复感知清晰度的必要补充。

Duct Engine 使用对比度自适应锐化（CAS），避免对平坦区域引入高频噪声：

```
// 3x3 邻域分析
float centerLuma = luminance(center)
float neighborLuma[8] = ...

// 计算对比度：邻域亮度标准差 / 中心亮度
float contrast = stddev(neighborLuma) / (centerLuma + 0.001)

// CAS 核 = unsharp mask + contrast adaptation
// contrast 低 → 弱锐化（避免在天空/平坦墙面产生噪声）
// contrast 高 → 强锐化（边缘处补偿 TAA 柔和）
float sharpenAmount = lerp(0.1, 1.0, saturate(contrast * 4.0))
float3 sharpened = center + (center - blur3x3(neighbors)) * sharpenAmount * 0.25
```

锐化在 TAA 之后、DOF 之前执行，不在 TAA 循环内（避免历史累积锐化漂移）。

#### 2.5 TAA 累积混合

```
步骤:
  1. 使用 MotionVector 重投影 HistoryColor
  2. 对比当前帧与重投影像素的颜色差异
  3. 根据差异裁剪 History（防止 ghosting）
  4. 混合: result = lerp(current, history, feedbackFactor)  // 通常 0.05-0.1
  5. 锐化（可选）: 轻微 sharpen 补偿 TAA 带来的柔和

Jitter: 每帧 sub-pixel 偏移投影矩阵（Halton 序列）
```

#### 2.6 TAA 与上采样集成（TAAU）

TAA 天然可以被扩展为上采样（Temporal Anti-Aliasing Upsampling, TAAU）：

```
TAAU 额外步骤:
  1. 从低分辨率当前帧采样（使用 jitter 偏移）
  2. 从全分辨率 HistoryColor 中重投影
  3. 在高分辨率输出上累积
  4. 结果是全分辨率的抗锯齿图像

TAAU 开销比原生 TAA 高约 30%（额外的纹理采样），但比独立上采样 + TAA 更低。
TAAU 可作为默认的非 DLSS/FSR 上采样方案。
```

---

### 3. Motion Blur

```
输入: SceneColor, MotionVector, Depth
输出: MotionBlurredColor

Motion Vector:
  pixel.currentScreenPos → pixel.previousScreenPos
  velocity = current - previous

算法: 沿 velocity 方向采样 N 次，加权平均
优化: 使用 Depth 区分前景/背景（前景快速移动更模糊）
```

#### 运动模糊采样策略

| 质量 | 采样次数 | 说明 |
|------|---------|------|
| Ultra | 32 | 高质量软组织模糊，无伪影 |
| High | 16 | 标准质量 |
| Medium | 8 | 降低开销 |
| Low | 禁用 | 跳过运动模糊 |

采样核沿 velocity 方向均匀分布，中心权重最高（高斯衰减）。为提高质量，使用 interleaved 采样模式——相邻像素交替使用正/负 velocity 方向的采样点，降低走样。

#### 与 TAA 的 Pass 顺序

Motion Blur 在 TAA 之前执行（在 MotionBlurredColor 上做 TAA 累积）。原因：
1. 在模糊后的图像上累积比在锯齿化的图像上累积更稳定
2. Motion Vector 被两个 Pass 复用，不需要额外 RT

---

### 4. Screen Space Ambient Occlusion (SSAO) — 算法对比与选择

```
输入: Depth, Normal (从 GBuffer)
输出: AO (单通道)

算法选择: GTAO (Ground Truth AO) — 质量好，中等开销

步骤:
  1. 对每个 pixel，在半球内采样 N 个点（16-32）
  2. 检查采样点是否被深度缓冲遮挡
  3. 根据遮挡比例计算 AO
  4. 空间滤波: 双边或 Cross-Bilateral 去噪
```

#### 算法对比

| 特性 | GTAO | HBAO+ | CACAO |
|------|------|-------|-------|
| **质量参照** | 路径追踪参考（Ground Truth 级） | 视角无关启发式 | 时域累积提升 |
| **遮挡精度** | 考虑余弦加权和距离衰减，接近 Monte Carlo | 仅 horizon 角度，忽略距离衰减 | 轻量采样 + 时域回填 |
| **开销 (1080p)** | ~1.5ms (16 samples) | ~0.8ms | ~0.6ms |
| **暗角伪影** | 几乎无（角度+距离双遮蔽）| 偶有（缺乏距离项）| 时域稳定后轻微 |
| **薄几何遮挡** | 较准确 | 遗漏细缝 | 依赖时域重建 |
| **正常方向依赖** | 强（正确遮蔽不朝向法线的方向）| 中 | 弱 |
| **时域稳定性** | 空间滤波即可 | 有时域闪烁 | 内置时域累积 |

#### GTAO 可见性积分

GTAO 的核心优点是它解算了一个简化的渲染方程——将可见性函数（visibility）在半球上积分，同时考虑距离衰减和余弦项（Lambert's cosine law）。这使得 GTAO 的结果与离线路径追踪的 AO Pass 高度一致（PSNR > 35dB 通常）。

GTAO 的计算步骤：

```
1. 在像素切线空间中，以 normal 为中心半球，采样 N 个方向
2. 对每个方向：
   a. 在深度缓冲中沿方向搜索 Horizon Angle（地平线角度）
   b. 根据地平线角度计算该方向的可见性积分（考虑余弦加权）
   c. 应用距离衰减：falloff = 1.0 - exp(-distance^2 / (2 * radius^2))
3. AO = 所有方向可见性的加权平均
4. 空间去噪（Cross-Bilateral Filter，以法线和深度为导向）
```

#### 采样数与半径调优

| 参数 | Ultra | High | Medium | Low |
|------|-------|------|--------|-----|
| 采样方向数 | 32 | 16 | 8 | 禁用 |
| AO 半径（世界单位） | 0.3m | 0.45m | 0.6m | N/A |
| 距离衰减系数 | 0.5 | 0.7 | 1.0 | N/A |
| 空间滤波半径 | 4px | 3px | 2px | N/A |

采样方向使用低差异序列（预计算的 32 方向球形 Fibonacci 螺旋），确保均匀覆盖法线半球。

---

### 5. Screen Space Reflections (SSR)

```
输入: SceneColor, Depth, Normal, Roughness
输出: ReflectionColor

算法: Hierarchical Z-Buffer Ray Marching

步骤:
  1. 从屏幕空间反射方向出发
  2. 在 Hi-Z Buffer 中进行 ray marching (大步进)
  3. 检测到相交 → 精确二分查找
  4. 根据 Roughness mip 采样颜色（粗糙表面模糊采样）
  5. Fallback: 未命中的像素回退到 Cubemap/Probe 反射
```

#### Hi-Z Ray Marching 详解

Hi-Z（Hierarchical Z-Buffer）Ray Marching 将深度缓冲构建为 Mipmap 金字塔，每级存储该区域的最大深度（或最小深度，取决于方向）。Ray marching 在粗 mip 上快速推进，在检测到相交时退回更细 mip 做精确搜索。

```
Hi-Z 构建:
  Mip 0: 全分辨率 Depth
  Mip 1: 每个 2x2 块的 max(depth)  // 或 min，取决于视线方向
  Mip 2: 每个 4x4 块的 max(depth)
  ...
  Mip N: 1x1 全局最远深度

Ray March 伪代码:
  stepSize = 初始步长（屏幕空间像素）
  currentMip = 粗 mip (如 Mip 4)
  
  for i = 0; i < maxSteps; i++:
      currentPos += rayDir * stepSize * (1 << currentMip)
      
      if currentPos 超出屏幕边界: break
      
      sampledDepth = HiZ[currentMip].Sample(currentPos)
      if rayZ 已越过 sampledDepth:
          if currentMip == 0:  // 已到最细 mip
              二分查找精确交点 → 成功
          else:
              currentMip -= 1  // 退回更细 mip
              stepSize *= 0.5
```

#### 性能分级

| 质量 | Hi-Z 步数上限 | Hi-Z 起始 Mip | 反射分辨率 |
|------|-------------|--------------|-----------|
| Ultra | 64 | 3 | 全分辨率 |
| High | 32 | 2 | 全分辨率 |
| Medium | 16 | 1 | 1/2 分辨率 |
| Low | 禁用 | N/A | N/A |

#### Roughness 感知的模糊

Roughness 高的表面反射应是模糊的。在命中后，根据 Roughness 预计算的 mip 级别采样 SceneColor：

```
mipLevel = roughness * roughness * (mipCount - 1)
reflectionColor = SceneColorMipChain.SampleLevel(hitUV, mipLevel)
```

---

### 6. Depth of Field (DOF)

```
输入: AntiAliasedColor, Depth
输出: DOFColor

步骤:
  1. 计算 CoC (Circle of Confusion):
     CoC = abs(depth - focusDistance) * aperture / depth
  2. 根据 CoC 将像素分为 3 层:
     - Near (大 CoC) → 大半径模糊
     - Focus (小 CoC) → 不处理
     - Far (大 CoC) → 大半径模糊
  3. 各层分别模糊 (Separable Gaussian / Bokeh)
  4. 按 CoC 混合三层
```

#### 散景（Bokeh）形状

在 Ultra 质量下，使用十边形（10 边形）散景形状模拟真实镜头的光圈叶片：

```
Bokeh 核生成:
  对最大 CoC 半径 R，采样圆形内核
  每个采样点的权重由到中心的距离和角度插值决定
  叶片数 = 10, 叶片曲率 = 0.2 (轻微弯曲的边缘)
```

High 及以下使用 separable Gaussian，忽略散景形状以降低开销。

#### CoC 计算细节

```
CoC = abs(linearDepth - focusDistance) / linearDepth * apertureDiameter / fStop

其中:
  linearDepth = 线性世界空间深度（米）
  focusDistance = 对焦距离（米）
  apertureDiameter = focalLength / fStop
  fStop = 光圈值（如 f/2.8, f/5.6）
  maxCoC = 0.03mm * screenHeight / sensorHeight  (转换到像素空间)
```

---

### 7. Bloom

Forward 在场景 TAA/CAS 与测光后、Tonemap 前执行
[Jimenez 2014 渐进双滤波](https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare/)。

1. 从半分辨率起逐级减半，下一层任一边不足 2 texel 时停止，最多 6 级。每级是独立的单 mip
   RGBA16F transient 纹理；降采样与上采样不原地读写。
2. 降采样以目标像素中心为基准，按源 texel 尺寸偏移：外圈 ±1、内圈 ±0.5。13 次双线性采样
   组成五个 2×2 组，四角各重 0.125，中心重 0.5。首级先对每个 tap 应用当帧曝光、有限值保护和
   软阈值，再按组用 `1 / (1 + Rec.709 luminance)` 做归一化 Karis 加权；后续各级只做降采样。
3. 粗级经 3×3 Tent 上采样后与同级降采样结果相加。偏移步长为
   `filterRadius * coarseTexelSize`。单级时直接使用降采样结果。
4. Tonemap 在 ACES 之前加回 `max(bloom, 0) * intensity / mipCount`。除以 mip 数使均匀输入
   不因链长变化而改变增益；无显示变换时不合成。

---

### 8. Auto Exposure

```
输入: Luminance (从 SceneColor 计算)
输出: Exposure 值

步骤:
  1. 计算全屏平均亮度 (Compute Shader Histogram)
  2. 时间平滑: exposure = lerp(prevExposure, targetExposure, adaptSpeed)
  3. 范围钳制: min/max exposure

直方图方法:
  - 降采样到 1/16
  - Compute Shader 生成 256 bin 直方图
  - 计算加权平均（暗部降权，避免暗场景过曝）
```

#### 曝光适应速度

人眼从亮环境到暗环境的适应速度不对称——暗适应慢（约 30 分钟完全适应），亮适应快（约 2-5 分钟）。引擎模拟这个行为：

```
adaptSpeed = (targetExposure > currentExposure)
    ? kDarkAdaptSpeed   // 0.5 / sec (进入亮环境 — 快)
    : kLightAdaptSpeed  // 2.0 / sec (进入暗环境 — 慢)
```

速度值可通过 CVar 调节：`exposure.adaptSpeedDark` / `exposure.adaptSpeedLight`。

#### 直方图加权

256-bin 直方图，每个 bin 覆盖约 0.04 log2 单位（覆盖 -8 到 +4 EV）：

```
// 加权平均
float weightedSum = 0;
float totalWeight = 0;
for (int bin = 0; bin < 256; bin++) {
    float weight = histogram[bin] * (1.0 - smoothstep(-3.0, 2.0, binToEV(bin)));
    weightedSum += binCenterLuminance(bin) * weight;
    totalWeight += weight;
}
float avgLuma = weightedSum / totalWeight;

// 目标曝光 = 中间灰 / 平均亮度
float targetEV = log2(kMiddleGrey / (avgLuma + 0.0001));
float targetExposure = exp2(targetEV);
```

暗部降权的目的是：如果一个场景大部分是黑暗的（夜景），不应用过高的曝光将其"提亮"为白天——保持暗部应有的氛围。

---

### 9. Tonemapping

```
输入: HDR SceneColor, Exposure
输出: LDR SceneColor

算法: ACES Filmic (Academy Color Encoding System)

效果: 高光 soft clip，暗部保留细节，胶片感色彩响应
```

#### ACES 流程

```
1. 应用曝光: color *= exposure
2. ACES RRT (Reference Rendering Transform):
   // ACES 官方拟合曲线
   float3 a = color * (color + 0.0245786) - 0.000090537;
   float3 b = color * (0.983729 * color + 0.4329510) + 0.238081;
   color = a / b;
3. ACES ODT (Output Display Transform): sRGB 色彩空间转换
```

ACES 的曲线特性：
- 高光自然"滚降"（roll-off），而非硬裁剪
- 饱和度随亮度增加而自然降低（去饱和度高光）
- 暗部细节保留，对比度适中

备选 Tonemapper（通过 CVar `tonemapper.algorithm` 切换）：

| 算法 | 特点 | 开销 |
|------|------|------|
| ACES Filmic (默认) | 行业标准，色彩还原好 | 低 |
| Uncharted 2 Filmic | Nathan Reed 经典实现 | 低 |
| Reinhard (Extended) | 更柔软的高光 | 极低 |
| AgX | 更好的暗部处理，Blender 使用 | 中 |
| Tony McMapface | 高对比度风格化 | 低 |

---

### 10. Color Grading

```
输入: LDR SceneColor
输出: GradedColor

方法: 3D LUT (Look-Up Texture, 32×32×32)

LUT 生成:
  - 外部调色软件导出 .cube 格式
  - 引擎加载为 3D Texture
  - Shader 中 tex3D 采样应用
```

#### LUT 应用

```
// Shader 中的 3D LUT 采样
float3 gradedColor = LutTexture3D.SampleLevel(linearClampSampler, gradedColor, 0);

// 需要处理的色彩空间转换：
// - LUT 通常在 sRGB 空间中定义
// - Tonemapping 输出在线性空间中
// - 采样 LUT 前需先做线性 → sRGB 转换
```

#### 多种 LUT 混合

编辑器允许混合多个 LUT（如白天 LUT + 角色肤色保护 LUT）：

```
gradedColor = lerp(gradedColor, LutTexture3D_Override.SampleLevel(sampler, gradedColor, 0), overrideWeight);
```

LUT 纹理通过 Resource 系统加载，支持热重载（编辑器中实时预览调色效果）。

---

### 11. Vignette

```
输入: GradedColor, ScreenUV
输出: VignettedColor

简单的屏幕边缘变暗:
  vignette = smoothstep(innerRadius, outerRadius, distanceFromCenter)
  color *= lerp(vignetteColor, 1.0, vignette)
```

#### 参数化

| 参数 | 默认值 | 说明 |
|------|--------|------|
| Center | (0.5, 0.5) | 屏幕中心 UV |
| Inner Radius | 0.5 | 内圈半径（不衰减区域） |
| Outer Radius | 1.2 | 外圈半径（完全衰减在屏幕外） |
| Intensity | 0.3 | 暗角强度 (0=无, 1=全黑) |
| Color | #000000 | 暗角色调 |
| Smoothness | 2.0 | 衰减曲线指数 (1=线性, 3=陡峭) |

---

### 12. Film Grain

```
输入: VignettedColor, 伪随机噪声
输出: FinalColor

方法: 叠加极低强度的噪声纹理 (预计算 128×128 tile)
  噪声按帧变化 (随机 UV offset)
  grainIntensity 根据亮度自适应 (暗部更强)
```

#### 自适应颗粒

胶片颗粒在暗部更明显（模拟真实胶片特性）：

```
float luma = luminance(color);
float grainScale = lerp(1.0, 0.2, luma);  // 暗部 full grain，亮部 20%
float3 grain = grainTexture.Sample(sampler, uv + frameOffset) * grainIntensity * grainScale;
color += grain;
```

Film Grain 在 CVar `film_grain.enabled` 控制，强度由 `film_grain.intensity` 控制（默认 0.05）。

---

### 13. Dithering

```
输入: FinalColor (高精度)
输出: 量化到 8-bit/sRGB

方法: 蓝色噪声抖动 (Blue Noise Dithering):
  - 预计算 64×64 蓝色噪声纹理
  - 每像素加偏移: color += noise[screenPos % 64] / 255.0
  - 避免 banding (色带)

为什么需要: 即使 HDR→LDR 后格式降低，仍可能产生色带
```

#### 量化精度

```
// 将 float16 颜色量化到 8-bit 每通道
color = floor(color * 255.0 + 0.5 + noiseValue) / 255.0;
```

蓝色噪声的频率分布（高频为主，低频被抑制）确保抖动图案在视觉上不易察觉——人眼对低频图案敏感但对高频噪声容忍度高。

---

### 14. UI Pass

UI 渲染在 Tonemapping 之后、Dithering 之前或之后：
- **之后**：UI 不受后处理影响（标准做法）
- **之前**：UI 受 Bloom/Color Grading 影响（适合科幻 HUD）

提供选项控制。

---

### 15. Motion Vectors — 多用途输入

Motion Vectors 在 GBuffer 中以 RG16F 精度存储，是以下效果的核心输入：

| 消费方 | 用途 | 精度需求 |
|--------|------|---------|
| TAA | 历史重投影 | 高（重投影错误产生 ghosting） |
| Motion Blur | 模糊方向和强度 | 中（方向错误产生拖尾，但人眼对拖尾方向敏感度低于 ghosting） |
| DLSS/FSR/TSR | 帧间重投影 + 时序累积 | 高（上采样质量的基石） |
| Frame Generation (FG) | 插值帧的光流/运动推断 | 极高（假帧的质量完全依赖运动向量） |

**摄像机运动提取**：

如果 Motion Vector Pass 只输出每对象运动向量，摄像机运动需要通过投影矩阵差异单独计算：

```
cameraMotion = reproject(currentUV, depth, inverseProj, prevViewProj) - currentUV
totalMotion = objectMotion + cameraMotion
```

摄像机运动对所有像素一致，可在一个全屏 Quad Pass 中应用，开销极低。

---

### 16. DLSS / FSR / TSR 上采样集成

#### 抽象上采样接口

上采样方案通过统一接口接入管线：

```
IUpscaler (抽象接口):
  GetDisplaySize(renderWidth, renderHeight) → (displayWidth, displayHeight)
    // 给定渲染分辨率，返回显示分辨率

  GetJitterOffset(frameIndex, renderWidth, renderHeight) → float2
    // 返回该帧的 sub-pixel jitter 偏移（NDC 坐标）
    // DLSS/FSR/TSR 各自有特定的 jitter 序列要求

  GetRequiredInputs() → UpscalerInputFlags
    // Color | Depth | MotionVectors | Exposure | ReactivityMask

  Upscale(params: UpscaleParams) → Result<TextureHandle>
    UpscaleParams:
      color: TextureHandle            // 当前帧 HDR SceneColor
      depth: TextureHandle            // 线性深度
      motionVectors: TextureHandle    // RG16F 运动向量
      exposure: float                 // 当前帧曝光值（DLSS 需要 1:1 映射到游戏曝光）
      jitterOffsetX: float            // 当前帧 jitter X
      jitterOffsetY: float            // 当前帧 jitter Y
      deltaTime: float                // 帧间隔（秒）
      cameraNear: float               // 近剪裁面（DLSS 需要用于视锥计算）
      cameraFar: float                // 远剪裁面
      cameraFOV: float                // 垂直 FOV（弧度）
      resetAccumulation: bool         // 摄像机跳变/场景切换时重置历史
      sharpness: float                // 锐化强度 [-1.0, 1.0]，0 = 默认
      uiMask: TextureHandle?          // UI 区域遮罩（UI 不参与上采样）

  GetDebugInfo() → UpscalerDebugInfo
    UpscalerDebugInfo:
      name: string                    // "DLSS", "FSR2", "FSR3", "TSR", "TAAU"
      version: string                 // "3.7.0"
      renderResolution: int2
      displayResolution: int2
      supportedQualityModes: QualityMode[]
      currentQualityMode: QualityMode
      requiresJitter: bool
      supportsFrameGeneration: bool
```

#### 各方案集成要求

| 上采样方案 | Jitter 要求 | 必需输入 | 特殊要求 |
|-----------|------------|---------|---------|
| **TAAU** (内置) | Halton/Blue Noise | Color, Depth, MotionVectors | 无 |
| **DLSS 3.7+** | DLSS 推荐序列 | Color, Depth, MotionVectors, Exposure, CameraNear/Far | NGX SDK 初始化；motion vector 必须在 NDC [-1,1]；Color 必须 HDR（曝光未应用） |
| **FSR 2.2** | FSR 推荐序列 | Color, Depth, MotionVectors, Exposure | Color 必须 HDR pre-tonemap；motion vectors 在 NDC [-1,1] |
| **FSR 3.1** | FSR 推荐序列 | 同 FSR 2.2 + UI Mask | 解耦了上采样和帧生成 |
| **TSR** (UE5) | Halton 8-16帧 | Color, Depth, MotionVectors | 需要 reactivity mask（半透明区域标记） |

#### Pass 顺序与上采样的集成

上采样在 TAA 之后、Bloom 之前执行（如果在 TAA 之后进行上采样）：

```
原始顺序:
  SceneColor (N%) → TAA → Bloom → DOF → Tonemapping → ... → UI

上采样插入位置 (方案 A — 推荐):
  SceneColor (N%) → TAA (在低分辨率) → Upscale (N% → 100%) → Bloom → DOF → Tonemapping → ... → UI

  优势: Bloom/DOF 在全分辨率运行（高质量光晕和散景）
  劣势: Bloom/DOF 在全分辨率运行（高开销）

上采样插入位置 (方案 B — 性能优先):
  SceneColor (N%) → TAA + Bloom + DOF (低分辨率) → Upscale (N% → 100%) → Tonemapping → ... → UI

  优势: Bloom/DOF 在低分辨率（省性能）
  劣势: 光晕和散景可能模糊
```

Duct Engine 默认使用方案 B，在 Ultra 下使用方案 A。

#### DLSS/FSR 质量和分辨率比

| Quality Mode | 分辨率比 | 1080p 渲染 | 1440p 渲染 | 2160p 渲染 |
|-------------|---------|-----------|-----------|-----------|
| Ultra Quality | 77% | 1478×831 | 1972×1109 | 2953×1661 |
| Quality | 67% | 1280×720 | 1706×960 | 2560×1440 |
| Balanced | 59% | 1122×631 | 1496×842 | 2245×1263 |
| Performance | 50% | 960×540 | 1280×720 | 1920×1080 |
| Ultra Performance | 33% | 640×360 | 853×480 | 1280×720 |

---

### 17. Checkerboard Rendering（控制台性能模式）

为低性能目标（如集成 GPU、Steam Deck、上一代控制台）提供 Checkerboard Rendering 模式，以 50% 像素渲染模拟全分辨率输出。

#### Checkerboard 模式管理

```
Checkerboard 模式:
  帧 0: 渲染黑色方格位置的像素（奇偶交错）
  帧 1: 渲染白色方格位置的像素
  累积: 利用 Motion Vector 从上一帧填补未渲染的像素
  
  视觉结果: 50% shader 调用 + 运动补偿重建 ≈ 接近全分辨率的感知质量
```

#### 棋盘图案

```
// 帧 N (even): 渲染 (x+y) % 2 == 0 的像素
// 帧 N+1 (odd): 渲染 (x+y) % 2 == 1 的像素
// checkerMask = (frameIndex + pixelX + pixelY) % 2
```

#### 重建滤波器

未渲染的像素（checkerMask 为 0 的像素）从邻居和上一帧重建：

```
重建权重:
  当前帧邻居（同颜色）:  50%
  上一帧重投影（历史）:   30%
  对角色邻居（异色）:     20%

Reconstruction Filter (3x3):
  中心像素未渲染时:
    weight = [0.25, 0.50, 0.25]  (水平方向邻居 + 上一帧)
    这 3 个邻居全是同色 checker 位置，保证有效数据
```

#### 与 TAA 的关系

Checkerboard Rendering 可使 TAA 的可累积采样数翻倍（因为每个像素在 2 帧而非 1 帧内获得一个有效采样）。但代价是重建伪影——在快速运动时，未渲染像素的重建可能"漏出"锯齿。

Checkerboard 通过 CVar `checkerboard.enabled` 启用，仅在 Medium/Low 质量下可用。

---

### 18. Frame Generation（DLSS-FG / FSR3-FG）

Frame Generation 在渲染管线的最后阶段——GUI 之前、Present 之前——插入 AI/算法生成的"假帧"，将感知帧率翻倍。

#### 输入要求

```
FrameGenerationInput:
  color: TextureHandle            // 当前帧最终颜色 (LDR, 已 Tonemapped)
  depth: TextureHandle            // 线性深度
  motionVectors: TextureHandle    // 运动向量 (NDC [-1,1])
  uiMask: TextureHandle           // UI 区域标记 (1.0=UI, 0.0=场景)
  deltaTime: float                // 真实帧间隔
  jitterOffsetX: float            // 当前帧 jitter X
  jitterOffsetY: float            // 当前帧 jitter Y
  cameraNear: float
  cameraFar: float
  cameraFOV: float
```

#### 集成点

Frame Generation 在 Dithering 之后、Present 之前执行：

```
管线末尾:
  ... → Tonemapping → Color Grading → Vignette → Film Grain → Dithering
       → [DLSS-FG / FSR3-FG] → UIMaskComposite → Present
```

**与上采样的关系**：
- DLSS 3.x (Super Resolution + Frame Generation): 上采样后 → Frame Generation
- FSR 3.1 (解耦): 上采样和 FG 是独立 Pass，可以 TAAU 上采样 + FSR3-FG
- 推荐配置: DLSS SR + DLSS FG（质量最高）、FSR3 SR + FSR3 FG（跨平台）

#### 延迟与 Reflex

Frame Generation 在 CPU/GPU 管线中引入额外的一帧延迟（插值帧需要等待下一帧开始才能提交）。NVIDIA Reflex / AMD Anti-Lag 2 用于将延迟降低到可接受水平：

```
无 FG + Reflex:
  CPU: [Frame N] → GPU: [Render N] → Present N
  延迟: ~1 frame

有 FG + Reflex:
  CPU: [Frame N, N+1] → GPU: [Render N, FG(N→N+1), Render N+1] → Present N, Present(N→N+1)
  延迟: ~1.5 frames (Reflex 优化后)
```

Reflex 集成通过 `platform::PresentMode` 和 RHI 层的 `VK_NV_low_latency2` 扩展实现。

#### 帧生成质量要求

FG 质量高度依赖运动向量精度。FG 需要的运动向量比 TAA 更严格：
- 粒子系统（Burst/Ongoing）需在 MotionVector RT 中写入运动向量，否则生成的粒子在假帧中会"粘"在原地
- 半透明对象（Alpha Blend）需要特殊处理——Dither/discard 像素的运动向量可能不准确
- 天空盒必须标记 MOTION_VECTOR_INVALID 或提供正确的无限远运动向量

---

### 19. Post-Process Volume Blending（后处理体积混合）

允许关卡中放置 Post-Process Volume，局部覆盖全局后处理设置。

#### Volume 类型

| 类型 | 形状 | 用途 | 混合方式 |
|------|------|------|---------|
| **Box** | 轴对齐箱体 | 室内区域、走廊、房间 | 3D 距离衰减 |
| **Sphere** | 球体 | 区域性效果（如毒雾区域的颜色偏移） | 径向距离衰减 |
| **Global** | 无边界 | 全局默认设置（永远存在） | 基础层，优先级最低 |

#### 混合权重计算

多个 Volume 重叠时，使用优先级 + 权重混合：

```
// 1. 按优先级排序所有包含相机的 Volume
sortedVolumes = sort_by_priority(volumes_containing_camera)

// 2. 从低优先级到高优先级逐层混合
currentSettings = globalSettings
for volume in sortedVolumes:
    weight = CalculateBlendWeight(cameraPos, volume)
    currentSettings = lerp(currentSettings, volume.settings, weight * volume.blendFactor)

// 3. Blend Weight 计算
Box BlendWeight:
    // 计算相机到 Box 内部的距离（相对于 Box 边界的归一化距离）
    // 在 Box 中心: weight = 1.0
    // 在 Box 边缘: weight = 由 BlendRadius 决定的过渡值
    distanceToEdge = min(distToLeft, distToRight, distToTop, distToBottom, distToFront, distToBack)
    weight = smoothstep(0, blendRadius, distanceToEdge)

Sphere BlendWeight:
    distanceToSurface = sphereRadius - distance(cameraPos, sphereCenter)
    weight = smoothstep(0, blendRadius, distanceToSurface)
```

#### 可覆盖的后处理参数

Volume 可覆盖的参数列表：

```
PostProcessSettings:
  // Bloom
  bloomThreshold: float
  bloomIntensity: float
  bloomTint: float3

  // Tonemapping
  tonemapAlgorithm: TonemapAlgorithm  // ACES / Reinhard / AgX
  exposureCompensation: float

  // Color Grading
  colorGradingLUT: TextureHandle?    // 覆盖 3D LUT
  colorGradingIntensity: float       // 0=无, 1=全效
  saturation: float
  contrast: float

  // DOF
  dofFocusDistance: float
  dofAperture: float

  // Vignette
  vignetteIntensity: float

  // Motion Blur
  motionBlurAmount: float

  // Ambient Occlusion
  aoIntensity: float
  aoRadius: float
```

#### Volume 优先级系统

| 优先级 | 用途示例 |
|--------|---------|
| 0 | 全局默认 |
| 1-10 | 大区域（室外→室内过渡） |
| 11-50 | 中型区域（房间、走廊） |
| 51-99 | 小型区域（角落效果） |
| 100 | 特殊优先级（过场动画覆盖、脚本触发） |

---

## 接口（供上层调用的完整 API 摘要）

```
// ═══════════════════════════════════════════
// 后处理管线生命周期
// ═══════════════════════════════════════════

PostProcessingPipeline:
  Init(device: DeviceHandle, frameGraph: FrameGraph) → Result<PostProcessingPipeline>
  Shutdown() → void

  // 每帧调用
  BuildPasses(frameGraph: FrameGraph, inputs: PostProcessInputs, quality: QualityLevel) → PostProcessOutputs
    PostProcessInputs:
      sceneColor: TextureHandle            // HDR SceneColor (R16G16B16A16F)
      depth: TextureHandle                 // Depth (D32S8 或 D32F)
      normal: TextureHandle                // World Normal (R16G16B16A16F)
      roughness: TextureHandle             // Roughness (R8 UNORM)
      motionVectors: TextureHandle         // Motion Vectors (R16G16F)
      exposure: float                      // 当前曝光值
      jitterOffset: float2                 // 当前帧 jitter
      deltaTime: float                     // 帧时间
      outputWidth: uint32                  // 输出宽度
      outputHeight: uint32                 // 输出高度
    
    PostProcessOutputs:
      finalColor: TextureHandle            // LDR FinalColor (R8G8B8A8 SRGB)
      debugTextures: DebugTextureSet?      // 调试视图纹理（可选）

  // 上采样器管理
  SetUpscaler(upscalerType: UpscalerType) → Result<void>
  GetUpscaler() → IUpscaler
  GetAvailableUpscalers() → UpscalerType[]

  UpscalerType 枚举:
    TAAU           // 内置 TAA 上采样
    DLSS           // NVIDIA DLSS Super Resolution
    FSR2           // AMD FidelityFX Super Resolution 2
    FSR3           // AMD FidelityFX Super Resolution 3
    TSR            // Temporal Super Resolution
    Checkerboard   // Checkerboard Rendering

  // Frame Generation
  SetFrameGeneration(enabled: bool) → Result<void>
  IsFrameGenerationSupported() → bool
  GetFrameGenerationType() → FrameGenType  // None | DLSS_FG | FSR3_FG

  // 质量等级
  SetQualityLevel(level: QualityLevel)
  GetQualityLevel() → QualityLevel

  QualityLevel 枚举:
    Ultra
    High
    Medium
    Low

  // Pass 开关（编辑器 / 运行时）
  SetPassEnabled(pass: PostProcessPass, enabled: bool)
  IsPassEnabled(pass: PostProcessPass) → bool

  PostProcessPass 枚举:
    MotionBlur
    TAA
    DepthOfField
    Bloom
    SSAO
    SSR
    AutoExposure
    Tonemapping
    ColorGrading
    Vignette
    FilmGrain
    Dithering

// ═══════════════════════════════════════════
// Post-Process Volume 管理
// ═══════════════════════════════════════════

PostProcessVolumeManager:
  AddVolume(volume: PostProcessVolume) → VolumeID
  RemoveVolume(id: VolumeID)
  UpdateVolume(id: VolumeID, settings: PostProcessSettings)
  SetVolumePriority(id: VolumeID, priority: int32)
  GetBlendedSettings(worldPos: float3) → PostProcessSettings

  PostProcessVolume:
    shape: VolumeShape              // Box | Sphere
    transform: float4x4             // 世界变换
    blendRadius: float              // 边缘过渡距离（世界单位）
    blendFactor: float              // 整体混合权重 [0, 1]
    priority: int32                 // 优先级（高值优先）
    settings: PostProcessSettings

// ═══════════════════════════════════════════
// 调试与可视化
// ═══════════════════════════════════════════

PostProcessDebug:
  SetDebugView(view: DebugView)
  GetDebugView() → DebugView

  DebugView 枚举:
    None
    SplitScreen_TAA                 // 左:TAA 关闭, 右:TAA 开启
    SplitScreen_SSAO                // 左:AO 关闭, 右:AO 开启
    Heatmap_MotionVectors           // 运动向量热力图 (R=U, G=V)
    Heatmap_AO                      // AO 单通道热力图
    Heatmap_CoC                     // CoC 热力图 (景深范围可视化)
    Heatmap_Overdraw                // Overdraw 可视化
    Heatmap_Luminance               // HDR 亮度热力图
    Isolation_SSR                   // 仅显示 SSR 反射
    Profile_GPU                     // 每个 Pass 的开销覆盖层

  SetDebugOverlay(enabled: bool)    // GPU 时间 / Pass 名称覆盖层
  GetPassGPUTime(pass: PostProcessPass) → float  // 最近帧的 GPU 时间 (ms)
  GetAllPassGPUTimes() → PostProcessGPUTimings

  PostProcessGPUTimings:
    motionBlurMs: float
    taaMs: float
    depthOfFieldMs: float
    bloomMs: float
    ssaoMs: float
    ssrMs: float
    autoExposureMs: float
    tonemappingMs: float
    colorGradingMs: float
    vignetteMs: float
    filmGrainMs: float
    ditheringMs: float
    upscalerMs: float
    frameGenerationMs: float
    totalPostProcessMs: float
```

---

## 后处理 Pass 顺序

规划中的完整效果链如下；现行 Forward 调度见 [PostChain](#postchain)。

```
SceneColor (HDR) ─────────────────────────────────────┐
                                                       │
  [1] Motion Blur        ← MotionVector, Depth         │
  [2] Temporal AA (TAA)  ← MotionVector, Depth, History │
  [3] Depth of Field     ← Depth, CoC Calculation      │
  [4] SSAO / RTAO        ← Depth, Normal               │
  [5] SSR                ← SceneColor, Depth, Normal   │
  [6] Auto Exposure      ← Luminance Histogram         │
  [7] Bloom              ← Prefilter → Downsample → Upsample
  [8] Tonemapping        ← ACES Filmic                  │
  [9] Color Grading      ← LUT 3D                       │
  [10] Vignette           ← Screen UV                   │
  [11] Film Grain         ← Random Noise                │
  [12] Dithering          ← 量化误差扩散                 │
                                                       │
FinalColor (LDR) ──────────────────────────────────────┘
        │
  [13] UI Pass            ← 在 FinalColor 之上
        │
  Backbuffer
```

### Pass 分类

| 类别 | Pass | 说明 |
|------|------|------|
| **物理模拟** | Motion Blur, DOF | 基于物理光学 |
| **抗锯齿** | TAA | 时域累积 |
| **光照增强** | Bloom, SSAO | 模拟光传播 |
| **反射** | SSR | 屏幕空间反射 |
| **色彩映射** | Tonemapping, Color Grading | HDR→LDR |
| **风格化** | Vignette, Film Grain | 艺术效果 |

---

## Frame Graph 集成

每个后处理 Pass 在 Frame Graph 中声明输入/输出：

```
Bloom prefilter: SceneColor, Exposure → BloomDown[0]
Bloom downsample: BloomDown[i-1] → BloomDown[i]
Bloom upsample: coarse result, BloomDown[i] → BloomUp[i]

Pass "Tonemapping":
  Input: SceneColor, Exposure, BloomUp[0] (or BloomDown[0] for one level)
  Output: LDRColor

Pass "ColorGrading":
  Input: LDRColor, Lut3D
  Output: FinalColor
```

**规则**：所有后处理 Pass 可分别开关（编辑器 / 性能配置）。

### 内存别名化（Memory Aliasing）在 Frame Graph 中的实现

本节描述 FrameGraph 的目标能力，不是当前 `duct_postprocess` v0 已实现能力。FrameGraph 的一个关键优化是自动分析每个 RenderTarget 的生命周期，对生命周期不重叠的资源进行 GPU 内存别名化：

```
资源生命周期分析:
  BloomDownsample[1/2]:  [Bloom Start ............ Bloom End]
  BloomUpsample[1/2]:            [Upsample Start ... Upsample End]
  SSRRaw:                                      [SSR Start ........... SSR End]
  SSRBlur:                                            [SSR Blur ..... End]

  → BloomDownsample[1/2] 和 SSRRaw 生命周期不重叠
  → 可以别名化同一块 GPU 内存
```

FrameGraph 自动别名化的目标收益通常在 30-50%（取决于启用的 Pass 数量和后处理分辨率）。在 FrameGraph allocator/lifetime/barrier 前置能力完成前，后处理文档不得把该能力描述为当前可用。

**Read-After-Write (RAW) 冒险处理**：

当别名化的资源间有依赖时，目标 FrameGraph compiler 自动插入 backend-neutral barrier/transition：

```
// 从 BloomDownsample (WRITE) 到 SSR (READ) 的别名化
VkImageMemoryBarrier:
  srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
  dstAccessMask = VK_ACCESS_SHADER_READ_BIT
  oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
  newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
```

最终所有 barrier 由 FrameGraph 自动推导，后处理 Pass 只需声明输入/输出、access stage/queue intent 和 output policy，不需要手动管理 barrier。自动 barrier、aliasing、pass culling 的完成度见 [IMPLEMENTATION_STATUS.md](../IMPLEMENTATION_STATUS.md)。post pass 不拥有该策略。tonemap 通过 FrameGraph 声明 HDR read 与 LDR/write attachment。

---

## 性能预算

### 目标 GPU 与帧时间预算

| 目标 GPU | 性能等级 | 1080p 后处理预算 | 1440p 后处理预算 | 2160p 后处理预算 |
|----------|---------|-----------------|-----------------|-----------------|
| RTX 4090 / RX 7900 XTX | Ultra | 2.0ms (16.6ms@60fps) | 2.5ms | 3.5ms |
| RTX 3070 / RX 6800 | High | 2.5ms | 3.0ms | 4.0ms |
| RTX 2060 / RX 6600 | Medium | 3.0ms | 4.0ms | N/A (建议 1080p) |
| GTX 1060 / RX 580 | Low | 2.0ms | N/A (建议 1080p) | N/A |
| Steam Deck | Low (50%) | 1.5ms (800p) | N/A | N/A |

### 每 Pass GPU 时间预算 (Ultra, 1440p, 目标 2.5ms)

| Pass | 时间预算 | 占比 | 内部参数 |
|------|---------|------|---------|
| Motion Blur | 0.15ms | 6% | 32 samples |
| TAA + TAAU | 0.40ms | 16% | Variance Clip, Blue Noise Jitter |
| DOF | 0.25ms | 10% | Bokeh, Full Res |
| Bloom | 0.30ms | 12% | 6 mips, 13-tap downsample + Tent |
| SSAO | 0.35ms | 14% | 32 dirs, Cross-Bilateral 4px |
| SSR | 0.50ms | 20% | 64 steps, Full Res |
| Auto Exposure | 0.05ms | 2% | 256-bin histogram |
| Tonemapping | 0.10ms | 4% | ACES |
| Color Grading | 0.10ms | 4% | 32³ 3D LUT |
| Vignette | 0.05ms | 2% | — |
| Film Grain | 0.10ms | 4% | — |
| Dithering | 0.05ms | 2% | Blue Noise |
| **总计** | **~2.40ms** | **96%** | +0.1ms margin |

### 动态质量缩放

当帧时间超过目标时，自动降低后处理质量以回收帧时间：

```
DynamicQualityController:
  检查: 最近 60 帧的平均帧时间 > 目标帧时间 * 1.1
  
  响应顺序（从最高开销降到最低）:
    1. SSR 降低至 1/2 分辨率（节省 ~0.25ms）
    2. SSAO 降低至 16 dirs（节省 ~0.15ms）
    3. Bloom 降低至 4 mips（节省 ~0.10ms）
    4. Motion Blur 降低至 16 samples（节省 ~0.08ms）
    5. DOF 降低至 Gaussian（节省 ~0.10ms）
    6. TAA Jitter 降到 Halton 8 帧（节省 ~0.02ms，几乎无）
  
  恢复: 帧时间恢复正常水平持续 120 帧后，逐级恢复质量
  Hysteresis: 下降到 L 需要 M 标准差以上的尖峰，恢复到 L-1 需要低于目标 5%
```

---

## Debug Views（调试视图）

### 分割屏比较

```
SplitScreen:
  mode: Horizontal | Vertical
  position: 0.5 (中心位置, 0-1)
  leftView: DebugView 枚举值
  rightView: DebugView 枚举值

  示例:
    SplitScreen_Vertical(0.5, Left=TAA_Off, Right=TAA_On)
    → 左半屏无 TAA（锯齿可见），右半屏 TAA 开启
```

### 运动向量热力图

```
MotionVectorHeatmap:
  将运动向量的 X/Y 分别映射到 R/G 通道:
    R = remap(mv.x, -maxVelocity, maxVelocity, 0, 1)
    G = remap(mv.y, -maxVelocity, maxVelocity, 0, 1)
    B = 0
  
  使用: maxVelocity 由 CVar motion_vectors.heatmap_max_velocity 控制（默认 0.02 NDC）
  静止物体 → 中性灰 (128, 128, 0)
  快速右移 → 亮红
  快速上移 → 亮绿
```

### Overdraw 可视化

```
OverdrawVisualizer:
  对每个 Pass 渲染的 quad 计数（通过 Atomic 累加）
  热力图:
    1x overdraw  → 绿色  (理想)
    2x overdraw  → 黄色
    3x overdraw  → 橙色
    4x+ overdraw → 红色  (需优化)
  
  用途: 识别后处理 Pass 的冗余像素处理（如全覆盖 Quad 上的多余 fragment shader 调用）
```

### Pass 耗时覆盖层

```
GPUProfilerOverlay:
  在屏幕左上角显示每个 Pass 的 GPU 时间（毫秒）
  颜色编码:
    绿色:  < 80% 预算
    黄色:  80%-95% 预算
    橙色:  95%-110% 预算
    红色:  > 110% 预算
  
  示例显示:
    MotionBlur:  0.14ms
    TAA:         0.35ms
    DOF:         0.22ms
    Bloom:       0.28ms
    SSAO:        0.31ms
    SSR:         0.48ms
    Exposure:    0.04ms
    Tonemap:     0.08ms
    Grading:     0.09ms
    Vignette:    0.04ms
    Grain:       0.07ms
    Dither:      0.03ms
    ─────────────────
    Total:       2.13ms
```

所有调试视图通过 CVar `postprocess.debug_view` 控制，可在运行时切换，无需重新编译。

---

## 性能分级

| 质量档位 | 分辨率缩放 | 启用 Pass |
|---------|-----------|----------|
| **Ultra** | 100% | 全部 Pass，高质量参数 |
| **High** | 100% | TAA + Bloom + Tonemapping + SSAO + SSR (1/2 分辨率) |
| **Medium** | 75% | TAA + Bloom + Tonemapping |
| **Low** | 50% | Tonemapping only |

### 扩展性能分级（含上采样和 Checkerboard）

| 质量档位 | 渲染分辨率 | 上采样 | Checkerboard | 启用 Pass |
|---------|-----------|--------|-------------|----------|
| **Ultra** | 100% | None | Off | 全部 Pass 高质量 |
| **High** | 100% | None | Off | TAA + Bloom + Tonemapping + SSAO + SSR (1/2) |
| **Medium** | 67% | TAAU / FSR2 | Off | TAA + Bloom + Tonemapping |
| **Low** | 50% | TAAU | On (可选) | Tonemapping only |
| **Low-UltraPerf** | 33% | DLSS/FSR UltraPerf | On | Tonemapping only |

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Pass 顺序固定 | 避免循环依赖，简化 Frame Graph |
| GTAO 而非 HBAO+/CACAO | 质量与离线参考最一致（PSNR > 35dB），开销可控（1.5ms@1440p 16 samples） |
| ACES Tonemapping | 行业标准，色彩还原好；备选支持 AgX 等 |
| 3D LUT Color Grading | 灵活，外部工具链成熟；支持多 LUT 混合和热重载 |
| TAA 而非 MSAA | 兼容延迟渲染，同时处理几何+shader aliasing |
| Mixed Per-Pixel / Per-Object Motion Vectors | 平衡精度和性能；大对象精确追踪，小对象低开销 |
| Halton(2,3) 8帧 + Blue Noise 备选 | Halton 零内存开销确定性好；Blue Noise 提供最高感知质量 |
| Variance Clip + Neighborhood Clamp 分层 | Ultra 使用更严格的方差裁剪，High 及以下使用邻域钳制 |
| Contrast-Adaptive Sharpening (CAS) | 避免平坦区域出现锐化噪声，对 TAA 柔和画面做针对性补偿 |
| Motion Blur 在 TAA 之前 | 在模糊图像上做时域累积比在锯齿化图像上更稳定 |
| Bloom/DOF 在 TAA 之后 | 全分辨率 Bloom/DOF 质量更高，Ultra 下不妥协 |
| 上采样在 TAA 后 / Bloom 前 | Medium/Low 下 Bloom 在低分辨率做以省性能，Ultra 下全分辨率 |
| 各 Pass 可独立开关 | 编辑器调参、性能诊断、不同画质档位 |
| 抽象上采样接口 | 支持 TAAU/DLSS/FSR/TSR，切换不需要改管线代码 |
| Frame Generation 在 Dithering 之后 | FG 需要最终颜色（含所有后处理）作为输入 |
| UI Mask 保护 UI 不受 FG 影响 | UI 元素（文字、菜单）不应被帧生成产生 ghosting/模糊 |
| Checkerboard 作为低端备选 | Steam Deck / 集成 GPU 无法运行 DLSS/FSR2，Checkerboard 是唯一上采样方案 |
| Post-Process Volume 优先级+混合 | Box/Sphere 形状 + BlendRadius + 优先级，灵活的关卡布局 |
| 动态质量缩放 | 保证帧率稳定性；先降最大开销的 Pass；滞后恢复避免质量振荡 |
| FrameGraph 内存别名化 | FrameGraph 的目标能力；post pass 不拥有 aliasing 策略 |
| 调试视图集成到 CVar | 运行时切换，编辑器/游戏内可随时诊断；分割屏比较直观 |
| Halton 8帧周期（非 16 帧） | 8 帧循环足以填满 sub-pixel 采样，16 帧的改善人眼难以察觉但 history buffer 占用翻倍 |

---

## 被依赖

- `03a-rendering-rhi.md` — Frame Graph 调度所有 Pass；RHI 提供 Compute Shader 和管线状态；Vulkan Memory Aliasing 执行
- `11-editor.md` — 编辑器后处理开关/参数面板；Post-Process Volume 可视化编辑（Gizmo 拖放）
- `12-application.md` — Game Loop 在每帧末调用 `PostProcessingPipeline::BuildPasses()`
- `24-camera.md` — 投影矩阵 Jitter、焦距、光圈参数通过相机组件传入
