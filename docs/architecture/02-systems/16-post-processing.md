# L4: Post-Processing Pipeline

## 职责

在 SceneColor 渲染完成后、UI Pass 之前执行的一系列屏幕空间后处理效果。作为 Frame Graph 中的独立 Pass 组成管线。

## 依赖

- `03a-rendering-rhi.md` — Frame Graph、RHI、Compute Shader
- `02-core-foundation.md` — Math

---

## 后处理 Pass 顺序

```
SceneColor (HDR) ─────────────────────────────────────┐
                                                       │
  [1] Motion Blur        ← MotionVector, Depth         │
  [2] Temporal AA (TAA)  ← MotionVector, Depth, History │
  [3] Depth of Field     ← Depth, CoC Calculation      │
  [4] Bloom              ← Threshold → Downsample → Blur → Upsample → Composite
  [5] SSAO / RTAO        ← Depth, Normal               │
  [6] SSR                ← SceneColor, Depth, Normal   │
  [7] Auto Exposure      ← Luminance Histogram         │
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

## 各 Pass 详细设计

### 1. Motion Blur

```
输入: SceneColor, MotionVector, Depth
输出: MotionBlurredColor

Motion Vector:
  pixel.currentScreenPos → pixel.previousScreenPos
  velocity = current - previous

算法: 沿 velocity 方向采样 N 次，加权平均
优化: 使用 Depth 区分前景/背景（前景快速移动更模糊）
```

### 2. Temporal Anti-Aliasing (TAA)

```
输入: MotionBlurredColor, MotionVector, Depth, HistoryColor
输出: AntiAliasedColor

步骤:
  1. 使用 MotionVector 重投影 HistoryColor
  2. 对比当前帧与重投影像素的颜色差异
  3. 根据差异裁剪 History（防止 ghosting）
  4. 混合: result = lerp(current, history, feedbackFactor)  // 通常 0.05-0.1
  5. 锐化（可选）: 轻微 sharpen 补偿 TAA 带来的柔和

Jitter: 每帧 sub-pixel 偏移投影矩阵（Halton 序列）
```

### 3. Depth of Field (DOF)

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

### 4. Bloom

```
输入: DOFColor
输出: BloomComposite

步骤:
  1. Bright Pass: 提取亮度 > threshold 的像素
  2. Downsample 链: 依次缩小至 1/2, 1/4, 1/8, 1/16, 1/32
  3. Blur 链: 每个 mip 做 separable Gaussian (可重载 Tent/Kawase)
  4. Upsample 链: 从最小 mip 逐级放大并与下一级混合
  5. Composite: bloomResult + original → toneMapped scene
```

### 5. Screen Space Ambient Occlusion (SSAO)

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

### 6. Screen Space Reflections (SSR)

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

### 7. Auto Exposure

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

### 8. Tonemapping

```
输入: HDR SceneColor, Exposure
输出: LDR SceneColor

算法: ACES Filmic (Academy Color Encoding System)

效果: 高光 soft clip，暗部保留细节，胶片感色彩响应
```

### 9. Color Grading

```
输入: LDR SceneColor
输出: GradedColor

方法: 3D LUT (Look-Up Texture, 32×32×32)

LUT 生成:
  - 外部调色软件导出 .cube 格式
  - 引擎加载为 3D Texture
  - Shader 中 tex3D 采样应用
```

### 10. Vignette

```
输入: GradedColor, ScreenUV
输出: VignettedColor

简单的屏幕边缘变暗:
  vignette = smoothstep(innerRadius, outerRadius, distanceFromCenter)
  color *= lerp(vignetteColor, 1.0, vignette)
```

### 11. Film Grain

```
输入: VignettedColor, 伪随机噪声
输出: FinalColor

方法: 叠加极低强度的噪声纹理 (预计算 128×128 tile)
  噪声按帧变化 (随机 UV offset)
  grainIntensity 根据亮度自适应 (暗部更强)
```

### 12. Dithering

```
输入: FinalColor (高精度)
输出: 量化到 8-bit/sRGB

方法: 蓝色噪声抖动 (Blue Noise Dithering):
  - 预计算 64×64 蓝色噪声纹理
  - 每像素加偏移: color += noise[screenPos % 64] / 255.0
  - 避免 banding (色带)

为什么需要: 即使 HDR→LDR 后格式降低，仍可能产生色带
```

### 13. UI Pass

UI 渲染在 Tonemapping 之后、Dithering 之前或之后：
- **之后**：UI 不受后处理影响（标准做法）
- **之前**：UI 受 Bloom/Color Grading 影响（适合科幻 HUD）

提供选项控制。

---

## Frame Graph 集成

每个后处理 Pass 在 Frame Graph 中声明输入/输出：

```
Pass "Bloom":
  Input: SceneColor
  Output: BloomTemp[1/2, 1/4, 1/8, 1/16, 1/32]
  Output: BloomComposite → feeds Tonemapping Pass

Pass "Tonemapping":
  Input: SceneColor, BloomComposite, Exposure
  Output: LDRColor

Pass "ColorGrading":
  Input: LDRColor, Lut3D
  Output: FinalColor
```

**规则**：所有后处理 Pass 可分别开关（编辑器 / 性能配置）。

---

## 性能分级

| 质量档位 | 分辨率缩放 | 启用 Pass |
|---------|-----------|----------|
| **Ultra** | 100% | 全部 Pass，高质量参数 |
| **High** | 100% | TAA + Bloom + Tonemapping + SSAO + SSR (1/2 分辨率) |
| **Medium** | 75% | TAA + Bloom + Tonemapping |
| **Low** | 50% | Tonemapping only |

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Pass 顺序固定 | 避免循环依赖，简化 Frame Graph |
| GTAO 而非 SSAO | 质量明显好，开销可控 |
| ACES Tonemapping | 行业标准，色彩还原好 |
| 3D LUT Color Grading | 灵活，外部工具链成熟 |
| TAA 而非 MSAA | 兼容延迟渲染，同时处理几何+shader aliasing |

---

## 被依赖

- `03a-rendering-rhi.md` — Frame Graph 调度所有 Pass
- `11-editor.md` — 编辑器后处理开关/参数面板
