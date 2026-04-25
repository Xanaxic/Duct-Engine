# L10: Material & Shader Editor

## 职责

提供可视化材质编辑器和 Shader 编辑器。美术/TA 可以拖拽节点创建材质，无需手写代码。生成材质资产，最终编译为 GPU Shader。

## 依赖

- `03c-rendering-scene.md` — PBR Material System
- `03a-rendering-rhi.md` — Shader 编译管线
- `04-ecs.md` — Material 作为 Component 引用
- `06-resource.md` — 材质作为资源
- `14-serialization.md` — 反射（材质参数）
- `11-editor.md` — 编辑器面板集成

---

## 架构

```
┌───────────────────────────────────────────────┐
│            Material Editor                     │
│                                                │
│  ┌─────────────────┐  ┌────────────────────┐  │
│  │   Node Graph     │  │   Preview Viewport  │  │
│  │  (节点画布)       │  │   (实时预览)         │  │
│  │                  │  │                      │  │
│  │  [Tex]→[Mul]→    │  │     [球体预览]       │  │
│  │   [BaseColor]    │  │                      │  │
│  └─────────────────┘  └────────────────────┘  │
│                                                │
│  ┌──────────────────────────────────────────┐ │
│  │         Property Panel                    │ │
│  │  选中节点的参数（颜色/数值/纹理选择）       │ │
│  └──────────────────────────────────────────┘ │
└───────────────────────────────────────────────┘
         │ 保存 → 生成
         ▼
┌───────────────────────────────────────────────┐
│         Material Asset (.ductmat)              │
│  ├─ Node Graph (序列化)                        │
│  ├─ Generated Shader Code (GLSL/HLSL)          │
│  └─ Compiled SPIR-V + Pipeline Variants        │
└───────────────────────────────────────────────┘
```

---

## 节点系统

### 核心节点类型

#### 输入节点

| 节点 | 输出类型 | 说明 |
|------|---------|------|
| `TextureSample` | float3/float4 | 纹理采样（含 UV 输入） |
| `Constant` | float/float3/float4 | 常量值 |
| `Parameter` | float/float3/float4 | 材质参数（可在 Inspector 中调整） |
| `VertexColor` | float4 | 顶点色 |
| `UV` | float2 | UV 坐标（可变换） |
| `Time` | float | 引擎时间 |
| `CameraVector` | float3 | 相机方向 |
| `WorldPosition` | float3 | 世界坐标 |
| `NormalWS` | float3 | 世界空间法线 |

#### 数学节点

| 节点 | 说明 |
|------|------|
| `Add / Sub / Mul / Div` | 四则运算 |
| `Dot / Cross` | 向量运算 |
| `Normalize` | 归一化 |
| `Lerp` | 线性插值 |
| `Clamp / Saturate` | 钳制 |
| `Smoothstep` | 平滑过渡 |
| `Power / Sqrt` | 幂/开方 |
| `Abs / Sign` | 绝对值/符号 |
| `Min / Max` | 最小/最大 |

#### 颜色节点

| 节点 | 说明 |
|------|------|
| `Desaturate` | 去饱和度 |
| `HueShift` | 色相偏移 |
| `Contrast` | 对比度调整 |
| `Blend` | 混合模式（Overlay/Multiply/Screen） |

#### PBR 输出节点

这是材质图的终点——连接到 PBR 输出槽：

```
MaterialOutput 节点:
  ┌─────────────────┐
  │ BaseColor    ○──│ → float3
  │ Metallic     ○──│ → float
  │ Roughness    ○──│ → float
  │ Normal       ○──│ → float3
  │ AO           ○──│ → float
  │ Emissive     ○──│ → float3
  │ Opacity      ○──│ → float (需要 alpha blend)
  │ AlphaClip    ○──│ → float (alpha test 阈值)
  └─────────────────┘
```

#### 高级节点

| 节点 | 说明 |
|------|------|
| `Fresnel` | 菲涅尔效果（边缘光） |
| `ParallaxOffset` | 视差贴图 UV 偏移 |
| `DetailTexturing` | 微细节叠加 |
| `Triplanar` | 三面映射（无需 UV） |
| `MatLayerBlend` | 材质层混合（地形用） |

---

## 节点图编辑器

### 画布功能

| 功能 | 说明 |
|------|------|
| 添加节点 | 右键菜单搜索/分类浏览 |
| 连线 | 从输出端口拖到输入端口（类型检查） |
| 删除 | Del 键删除选中节点/连线 |
| 框选 | 拖拽选择多个节点 |
| 缩放/平移 | 滚轮缩放，中键平移 |
| 折叠/展开 | 节点组折叠为单个复合节点 |
| 快捷键 | Ctrl+Z 撤销, Ctrl+C/V 复制粘贴 |
| 对齐 | 网格对齐，节点对齐辅助线 |

### 类型系统

```
节点端口类型:
  float, float2, float3, float4
  自动类型转换: float → float3 (广播), float4 → float3 (截断 w)

连线规则:
  同类型 → 允许
  隐式转换 → 允许（显示转换标记）
  不兼容 → 阻止连线（红色提示）
```

---

## 材质预览

### 实时预览

每次修改节点 → 触发重新编译 → 在 Preview Viewport 中立即显示。

**预览模型可选**：
- 球体 (默认)
- 立方体
- 圆柱
- 平面
- 自定义 Mesh
- 引擎中的当前选中物体

### 预览光照

- 默认 HDR 环境光
- 可旋转方向光（鼠标拖动）
- 切换不同光照环境

---

## Shader 代码生成

### 编译流程

```
Node Graph → GLSL/HLSL 代码生成 → shaderc/DXC 编译 → SPIR-V → PSO

代码生成:
  1. 拓扑排序节点
  2. 为每个节点生成代码块（函数调用）
  3. 处理类型转换插入
  4. 合并为完整 fragment shader
  5. 结合标准 vertex shader
  6. 编译并缓存
```

### 生成示例

节点图：
```
[TextureSample brick_albedo] → [Mul] → MaterialOutput.BaseColor
[Constant 0.5]                → [Mul]
```

生成代码：
```glsl
// Generated fragment shader
vec3 node_0 = texture(sampler_brick_albedo, uv).rgb;
vec3 node_1 = vec3(0.5);
vec3 baseColor = node_0 * node_1;
```

### Shader 变体

如果材质图中有**可分支节点**（如 `StaticSwitch`），生成多个 Shader Variant：

```
StaticSwitch "UseNormalMap" → 
  变体 A: 包含 NormalMap 处理
  变体 B: 跳过 NormalMap
```

---

## 材质函数

允许将一组节点打包为可复用的**材质函数**（类似 Unreal Material Function）：

```
MaterialFunction "TriplanarMapping":
  输入: AlbedoTexture, NormalTexture, BlendSharpness
  输出: BaseColor, Normal
  实现: 内部节点图（Triplanar 投影逻辑）

在材质中作为节点使用:
  [TriplanarMapping] → MaterialOutput
```

**材质函数库**：引擎预置常用函数（打包为资源），项目也可自定义。

---

## Material Instance

材质图定义 Material Template，Material Instance 继承模板但覆盖参数：

```
Material Template "PBR_Standard":
  参数: BaseColor = White, Metallic = 1.0, Roughness = 0.5

Material Instance "PBR_Standard_RustyIron":
  覆盖: BaseColor = #8B4513, Roughness = 0.8
  其余: 继承模板默认值
```

**编辑器中**：Material Instance 只暴露可覆盖的参数，简化操作。

---

## 材质 Inspector

选中 Material 资源时，编辑器 Inspector 显示：

```
┌─ Material Inspector ─────────────────┐
│ Name:    brick_wall                  │
│ Shader:  PBR_Standard                │
│                                      │
│ ┌─ Parameters ──────────────────┐   │
│ │ BaseColor:     [■ #C47A5A]     │   │
│ │ Normal:        [brick_normal]  │   │
│ │ Roughness:     [0.65 ────●──]  │   │
│ │ Metallic:      [0.0  ●──────]  │   │
│ │ UseHeightMap:  [✓]             │   │
│ └────────────────────────────────┘   │
│                                      │
│ [Open in Material Editor]            │
│ [Create Instance]                    │
└──────────────────────────────────────┘
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 节点图 → 生成代码 → 编译 | 标准流程，与手写 Shader 一致，可复用编译管线 |
| 实时预览 | 美术/TA 即时反馈，类似 Substance Designer |
| Material Function | 复用逻辑，减少重复，团队标准化 |
| Material Instance | 模板→实例模式减少材质数量，运行时性能好 |
| 类型安全连线 | 编译前发现错误，减少 shader 编译失败 |

---

## 后续扩展

- **Shader 文本编辑器**：双模式（节点图 / 代码编辑器）切换，高级用户可直接写 Shader
- **Shader Debugger**：逐像素检视中间值（类似 RenderDoc）
- **Substance 集成**：直接导入 `.sbsar` 文件

---

## 被依赖

- `03c-rendering-scene.md` — 生成的 Shader 用于渲染
- `11-editor.md` — 编辑器面板集成
- `21-blueprint.md` — 蓝图中可引用材质参数
