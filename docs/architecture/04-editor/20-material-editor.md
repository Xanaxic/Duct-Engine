---
id: material-editor
layer: 10
title: Material Editor
status: planned
group: tools
cmake_targets: []
depends_on: [scene-renderer, rendering-rhi, ecs, resource, serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L10: Material & Shader Editor

> **状态：** docs-only / `planned`。无 CMake target，无实现代码。本文是规划文档，不是现行实现说明。

## 职责

提供可视化材质编辑器和 Shader 编辑器。美术/TA 可以拖拽节点创建材质，无需手写代码。生成材质资产，最终编译为 GPU Shader。

Material Editor 的界面尚未实现。source of truth 是 runtime/tooling 共享的
`MaterialResource` / material schema：只接受 StandardPBR。旧 DMAT 文件必须通过 migration/cook
工具升级，runtime 不做旧格式双读。Material Editor 必须编辑并 cook 到这个 schema；它不能发明
另一套 material model、texture slot、color-space 或 fallback 规则。实现进度见
[IMPLEMENTATION_STATUS.md](../IMPLEMENTATION_STATUS.md)。

## 依赖

- `03c-rendering-scene.md` — PBR Material System
- `03a-rendering-rhi.md` — Shader 编译管线
- `04-ecs.md` — Material 作为 Component 引用
- `06-resource.md` — 材质作为资源
- `14-serialization.md` — 反射（材质参数）
- `11-editor.md` — 编辑器面板集成（注：L10→L11 同层边界依赖，材质编辑器作为工具由编辑器框架承载。此依赖方向正确——编辑器提供面板托管 API，材质编辑器实现该接口）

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

### 编辑器窗口布局

Material Editor 采用三面板布局，可自由拖拽调整比例：

```
┌─ Material Editor ──────────────────────────────────────────────┐
│  Toolbar: [Save] [Compile] [Show Variants] [Material Functions] │
├────────────┬──────────────────────────┬────────────────────────┤
│  Node      │                          │  Preview Viewport      │
│  Palette   │     Node Graph Canvas    │                        │
│  ────────  │                          │  ┌──────────────────┐ │
│  [Search]  │   [Tex]──→[Mul]──→       │  │  Sphere Preview  │ │
│            │                  [Out]    │  │                  │ │
│  ▶ Input   │                          │  │  Auto-Rotate: ON │ │
│    UV      │                          │  │  Env: Studio     │ │
│    Const   │                          │  └──────────────────┘ │
│    Param   │                          │                        │
│  ▶ Math    │                          │  ┌──────────────────┐ │
│    Add     │                          │  │  Details Panel   │ │
│    Mul     │                          │  │  Node: Mul       │ │
│    Lerp    │                          │  │  A: [connect]    │ │
│  ▶ PBR     │                          │  │  B: Constant 0.5 │ │
│    Output  │                          │  └──────────────────┘ │
│  ▶ Funcs   │                          │                        │
├────────────┴──────────────────────────┴────────────────────────┤
│  Status Bar: Nodes: 12 | Last Compile: 0.3s | Variant: Default │
└────────────────────────────────────────────────────────────────┘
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

MaterialOutput 节点的每个引脚都是可选的——未连接的引脚使用引擎默认值（例如 Metallic=0, Roughness=0.5, AO=1.0）。材质图可以有多个 MaterialOutput 节点，通过 StaticSwitch 选择活跃的输出路径；但在同一 Shader Variant 中只有一个 MaterialOutput 生效。

#### 高级节点

| 节点 | 说明 |
|------|------|
| `Fresnel` | 菲涅尔效果（边缘光） |
| `ParallaxOffset` | 视差贴图 UV 偏移 |
| `DetailTexturing` | 微细节叠加 |
| `Triplanar` | 三面映射（无需 UV） |
| `MatLayerBlend` | 材质层混合（地形用） |

### 节点内部结构

每个节点在数据模型中由以下部分组成：

```
struct MaterialNode {
    NodeId id;                          // 唯一标识 (UUID)
    NodeType type;                      // 节点类型枚举
    std::string displayName;            // 画布上显示的标签
    glm::vec2 position;                 // 画布坐标
    std::vector<InputPin> inputs;       // 输入引脚列表
    std::vector<OutputPin> outputs;     // 输出引脚列表
    PropertyBag properties;             // 节点属性（颜色、数值等）
    bool collapsed;                     // 是否折叠显示
};

struct InputPin {
    PinId id;
    std::string name;                   // "A", "BaseColor" 等
    PinType type;                       // float, float2, float3, float4, sampler2D...
    PinId connectedOutput;              // 连接到的输出引脚（null if unconnected）
    Variant defaultValue;              // 未连线时的默认值
};

struct OutputPin {
    PinId id;
    std::string name;
    PinType type;
    std::vector<PinId> connectedInputs; // 可连到多个输入
};
```

### 节点注册与插件机制

节点类型通过注册表系统管理，允许引擎模块和游戏项目注册自定义节点：

```
// 引擎内置注册
REGISTER_MATERIAL_NODE(Node_Mul, "Math", "Multiply", "Multiplies two values");
REGISTER_MATERIAL_NODE(Node_Fresnel, "Advanced", "Fresnel", "Fresnel edge glow");

// 项目自定义注册（在 game/ 目录下）
REGISTER_MATERIAL_NODE(Node_CustomWeathering, "Project/Weathering", "Weathering", "...");
```

每个节点需要提供三个关键函数：
- `GetCodeTemplate()` — 代码生成用的 GLSL/HLSL 模板
- `GetInputPins()` / `GetOutputPins()` — 引脚定义
- `Validate()` — 连接验证逻辑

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

### 交互细节

**连线操作**：从输出引脚拖拽时，鼠标位置到目标输入引脚之间显示临时贝塞尔曲线。拖拽到兼容类型的输入引脚时，目标引脚高亮（绿色边框）；拖拽到不兼容类型时，目标引脚显示红色禁止标志。释放到空白区域则取消连线。Alt+点击连线可插入转换节点（如 float→float3 的 broadcast 节点）。

**引脚连接规则**：
- 一个输入引脚只能接受一条连线（再次连线会替换旧连接）
- 一个输出引脚可以连接到多个输入引脚（扇出，fan-out）
- 不允许自循环连接（一个节点的输出不能通过任何路径连回自己的输入）

**框选与批量操作**：
- 矩形框选选中节点后，可整体拖拽移动
- Ctrl+A 全选，Ctrl+D 取消选择
- 选中节点后 Ctrl+G 创建节点组（折叠为单个复合节点）
- 节点组可以双击展开编辑内部图，也可在外部图中作为一个节点使用

**网格与对齐**：
- 画布默认显示 16px 间距的网格点
- 拖拽节点时自动吸附到最近的网格点（Shift 按住时禁用吸附）
- 多选拖拽时，显示与其他节点的水平和垂直对齐辅助线

**撤销/重做**：
- 完整记录所有编辑操作（添加节点、删除节点、连线、断线、移动、属性修改）
- 通过 CommandHistory 管理，默认保留 256 步操作历史
- 操作合并：连续拖拽同一个节点的位置变化在 300ms 内自动合并为单条 Move 记录

### 连线视觉样式

```
输入引脚 (左侧圆形):
  ● float     — 灰色
  ● float2    — 黄色
  ● float3    — 橙色
  ● float4    — 红色
  ● sampler2D — 蓝色

输出引脚 (右侧三角形):
  ▶ float     — 灰色
  ▶ float2    — 黄色
  ▶ float3    — 橙色
  ▶ float4    — 红色
  ▶ sampler2D — 蓝色

连线颜色继承源输出引脚的颜色。
隐式类型转换的连线为虚线。
```

### 导航辅助

- **Minimap**：画布右下角显示缩略图，红色矩形表示当前视口范围，点击/拖拽快速导航
- **面包屑导航**：编辑嵌套节点组时，顶部显示路径如 `Material > Group_Tiling > Inner_Mixer`
- **节点搜索高亮**：Ctrl+F 搜索节点后，匹配的节点短暂闪烁

---

## 类型系统与验证

### 完整类型层次

```
PinType 层级:
  ├─ Scalar
  │   ├─ float
  │   └─ int
  ├─ Vector
  │   ├─ float2
  │   ├─ float3
  │   ├─ float4
  │   ├─ int2
  │   └─ int3
  ├─ Matrix
  │   ├─ float3x3
  │   └─ float4x4
  ├─ Texture
  │   ├─ sampler2D
  │   ├─ samplerCube
  │   └─ sampler3D
  └─ Special
      ├─ MaterialAttributes (打包的材质属性结构体)
      └─ CustomStruct (用户自定义结构体)
```

### 隐式类型转换规则

转换规则定义了何时允许在不兼容类型引脚之间自动插入转换节点：

| 源类型 | 目标类型 | 转换方式 | 示例 |
|--------|---------|---------|------|
| float | float2 | Broadcast | `0.5 → (0.5, 0.5)` |
| float | float3 | Broadcast | `1.0 → (1.0, 1.0, 1.0)` |
| float | float4 | Broadcast | `0.0 → (0.0, 0.0, 0.0, 0.0)` |
| float2 | float3 | Append (z=0) | `(u,v) → (u, v, 0)` |
| float2 | float4 | Append (z=0,w=0) | `(u,v) → (u, v, 0, 0)` |
| float3 | float2 | Truncate (drop z) | `(r,g,b) → (r, g)` |
| float3 | float4 | Append (w=1) | `(r,g,b) → (r, g, b, 1)` |
| float4 | float3 | Truncate (drop w) | `(r,g,b,a) → (r, g, b)` |
| float4 | float2 | Truncate | `(r,g,b,a) → (r, g)` |
| float | int | Floor-to-int | `3.7 → 3` |
| int | float | Int-to-float | `3 → 3.0` |

所有隐式转换的连线以虚线绘制，并在连线中点显示一个小型转换图标（例如 "B" 表示 Broadcast）。用户可以右键点击转换图标选择 "Make Explicit" 来插入可见的转换节点。

### 显式转换节点

当隐式转换不够精确或用户需要明确控制转换行为时，可手动插入以下转换节点：

| 节点 | 功能 |
|------|------|
| `Swizzle` | 重组向量分量 (`.xy`, `.zxy`, `.rrr` 等) |
| `Append` | 将多个标量/向量合并为更大的向量 |
| `Split` | 将向量拆分为分量 |
| `Cast` | 类型强转（float↔int） |
| `Broadcast` | 显式标量→向量广播 |

### 实时验证系统

每次编辑操作后立即运行验证，在画布上标记问题：

**验证规则清单**：
1. 类型兼容性 — 每条连线的源类型是否可转换到目标类型
2. 引脚已连接 — MaterialOutput 的必要引脚（至少 BaseColor）是否已连接
3. 无悬空必需输入 — 非可选输入引脚是否已连线或有默认值
4. 无循环依赖 — 节点图中是否存在环路
5. 纹理采样器存在 — TextureSample 节点引用的纹理 GUID 是否有效
6. 材质函数签名匹配 — 材质函数实例化时的输入输出类型是否与声明一致
7. StaticSwitch 有效 — 静态开关的 key 是否在允许的变体列表中

**错误呈现**：
- 类型不兼容的连线：红色高亮，目标引脚闪烁红色边框
- 缺失连接的必需引脚：黄色警告标记（⚠）在引脚旁
- 循环依赖检测到：环路中所有连线和节点显示红色虚线边框
- 无效纹理引用：TextureSample 节点显示 "Missing Texture" 提示

**错误消息面板**（画布底部可折叠区域）：

```
┌─ Validation Errors (3) ─────────────────────────────────┐
│ ⚠ MaterialOutput.BaseColor: 未连接 (必需)              │
│ ❌ Normalize.Result→Lerp.A: 类型不兼容 float3 → float   │
│ ❌ 检测到循环: Mul→Add→Sub→Mul                          │
└─────────────────────────────────────────────────────────┘
```

双击错误消息自动跳转到对应节点并高亮问题连线。

### 验证时机

| 时机 | 验证范围 | 说明 |
|------|---------|------|
| 连线创建 | 新连线 + 受影响节点 | 即时反馈 |
| 节点属性修改 | 该节点及其下游 | 例如修改 TextureSample 的 GUID |
| 节点删除 | 剩余图（重新拓扑排序后） | 验证断开连接的影响 |
| 显式手动触发 | 全图 | Ctrl+Shift+V 运行完整验证 |
| 编译前 | 全图 + 所有变体 | 编译前自动运行 |

---

## 节点搜索与组织

### 搜索面板

右键画布或按 Tab 键弹出节点搜索面板：

```
┌─ Add Node ───────────────────────────────┐
│  Search: [triplanar                  ]   │
│                                           │
│  ▶ Advanced/Triplanar                     │
│  ▶ Advanced/TriplanarNormal               │
│                                           │
│  ── Recent ─────────────────────────      │
│  Multiple    Lerp    TextureSample        |
│                                           │
│  ── Favorites ──────────────────────      │
│  Fresnel     Desaturate    Blend          │
└───────────────────────────────────────────┘
```

**搜索特性**：
- **模糊匹配**：输入 "trpln" 仍能匹配 "Triplanar"
- **缩写匹配**：输入 "SM" 匹配 "Smoothstep"，"TS" 匹配 "TextureSample"
- **中文/日文标注**：节点名称支持多语言别名，输入中文描述也能匹配
- **搜索历史**：按频率+时间排序的最近搜索结果
- **键盘导航**：上下箭头选择，Enter 确认添加，按 Esc 关闭

### 节点分类目录

节点按功能分为以下主类别和子类别：

```
Input/
  ├─ Coordinates    (UV, WorldPosition, NormalWS, CameraVector)
  ├─ Textures       (TextureSample, TextureSampleCube)
  ├─ Constants      (Constant, Parameter)
  └─ Engine         (Time, DeltaTime, VertexColor)

Math/
  ├─ Basic          (Add, Sub, Mul, Div)
  ├─ Vector         (Dot, Cross, Normalize, Length)
  ├─ Interpolation  (Lerp, Smoothstep, InverseLerp)
  ├─ Trigonometry   (Sin, Cos, Tan, Atan2)
  ├─ Rounding       (Floor, Ceil, Round, Trunc)
  └─ Range          (Clamp, Saturate, Remap, Min, Max)

Color/
  ├─ Adjustment     (Desaturate, HueShift, Contrast, Brightness)
  ├─ Blend          (Blend Overlay, Blend Multiply, Blend Screen)
  └─ Space          (RGBtoHSV, HSVtoRGB, LinearToSRGB, SRGBToLinear)

PBR/
  ├─ Output         (MaterialOutput)
  ├─ Lighting       (Fresnel, SpecularAA)
  └─ Detail         (DetailTexturing, DetailNormal)

Advanced/
  ├─ Mapping        (Triplanar, ParallaxOffset, WorldAlignedTexture)
  ├─ Layers         (MatLayerBlend, MatLayerStack, HeightLerp)
  ├─ Noise          (SimpleNoise, GradientNoise, Voronoi, Perlin3D)
  └─ Utility        (StaticSwitch, ComponentMask, AppendVector)

Material Functions/
  ├─ Engine Built-in (引擎预置材质函数，按功能分组)
  └─ Project/        (项目自定义材质函数)

Recent/            (最近使用，按使用频率排序)
Favorites/         (用户手动收藏/书签的节点)
```

### 自定义节点调色板

每个项目可在项目配置中定义自定义节点调色板，限制或扩展可见节点：

```toml
# game_project/config/material_palette.toml
[palette]
name = "Stylized Art Palette"
hide_categories = ["PBR/Lighting", "Advanced/Noise"]

[palette.custom_category]
name = "Stylized FX"
nodes = ["Node_ToonRamp", "Node_OutlineThickness", "Node_CelShading"]

[palette.favorites]
# 预设的收藏节点，对新加入项目的 TA 友好
presets = ["Fresnel", "Desaturate", "Lerp", "TextureSample", "MaterialOutput"]
```

调色板在编辑器的 View 菜单中切换，不同的 TA 可以保存和使用不同的调色板配置。调色板配置本身也作为项目资产（`.ductpalette`）版本化管理。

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

### 预览视口详细设计

材质预览使用一个**独立的轻量级渲染器**，与引擎主渲染器共享 RHI 层但不走完整的场景渲染管线。它拥有自己的简化帧图：

```
Preview Frame Graph (简化):
  GBuffer Pass → Lighting Pass → Post-Process → Present
  (仅渲染单个预览模型，无场景剔除/阴影/LOD等开销)
```

#### 预览环境预设

预览视口支持多种光照环境预设，用于在不同条件下检视材质效果：

| 预设名称 | 光照配置 | 用途 |
|---------|---------|------|
| `Studio` | 三点光照（Key + Fill + Rim），中性 HDR 环境贴图 | 默认，通用材质查看 |
| `Outdoor Sunny` | 强方向光 (5500K) + 晴朗天空 HDR | 户外场景模拟 |
| `Outdoor Overcast` | 柔光 + 阴天 HDR | 漫反射主导场景 |
| `Dark Interior` | 弱环境光 + 单点光源 | 暗光条件测试 |
| `Night` | 月光级亮度 + 夜间 HDR | 自发光/发光材质测试 |
| `Neutral` | 均匀灰色环境 (50% gray) | 无反照干扰，观察 BaseColor 本色 |
| `Custom` | 用户自定义 HDRI 和方向光参数 | 匹配项目美术风格 |

每个预设包含：
- HDRI 环境贴图路径（或不使用）
- 环境光强度 (lux)
- 方向光颜色、强度、方位角和仰角
- 环境雾颜色和密度（可选）

#### 预览模型选择

```
┌─ Preview Mesh ──────────────────────────┐
│  ○ Sphere          (默认)               │
│  ○ Cube                                 │
│  ○ Cylinder                             │
│  ○ Plane                                │
│  ○ Torus                                │
│  ○ Teapot / Utah Teapot                 │
│  ○ Custom Mesh  [Browse...]             │
│  ○ Selected Object (from active World)  │
│                                         │
│  ☑ Cast Shadows                         │
│  ☑ Receive Shadows                      │
│  ☐ Wireframe Overlay                    │
└─────────────────────────────────────────┘
```

引擎内置预览模型在编辑器启动时预加载，切换模型无延迟。自定义 Mesh 通过资源浏览器选择 `.ductmesh` 资产。

#### 预览相机控制

| 操作 | 效果 |
|------|------|
| 左键拖拽 | 旋转视角（绕预览模型中心） |
| 滚轮 | 缩放（限制范围 0.1x ~ 10x 模型半径） |
| 中键拖拽 | 平移视野 |
| 右键拖拽 | 旋转方向光方向 |
| F 键 | 重置相机到默认视角 |
| A 键 | 切换自动旋转 |

**自动旋转**：勾选后模型以可配置速度（默认 15 度/秒）绕 Y 轴匀速旋转。旋转角度显示在视口左下角。

#### 预览统计覆盖

预览视口的右上角可显示实时统计信息（通过 View 菜单开关）：

```
┌─ Preview Stats ──┐
│ FPS:    144       │
│ Frame:  0.8 ms   │
│ Shader: 2.1 ms   │
│ Variant: Default │
│ Nodes:  12       │
│ Textures: 3      │
└──────────────────┘
```

---

## 预览性能与异步编译

### 挑战

节点图的每次修改都可能触发 Shader 重新编译。对于复杂材质（50+ 节点），完整 GLSL 生成 + SPIR-V 编译可能耗时 500ms ~ 2s，阻塞主线程会卡住编辑器 UI。

### 异步编译管线

```
用户修改节点
    │
    ▼
Node Graph 变更通知
    │
    ├─→ 立即: GLSL 代码生成（通常 <5ms，主线程同步执行）
    │
    └─→ 异步: 提交到 ShaderCompileWorker 线程池
              │
              ├─→ glslangValidator / shaderc 编译 GLSL→SPIR-V
              │
              └─→ 完成回调: 上传新 Shader 到 Preview Renderer
                    └─→ Preview Viewport 刷新
```

### 编译状态 UI

编译进行中和完成时，编辑器提供清晰的状态反馈：

**视口覆盖层**（编译中）：

```
┌──────────────────────────────┐
│                              │
│       ⏳ Compiling...        │
│       Variant 2/4            │
│       [████████░░░░] 65%     │
│                              │
│  Previous result still shown │
└──────────────────────────────┘
```

编译期间，预览视口继续显示上次成功编译的 Shader 结果，不会出现黑屏或闪烁。当新 Shader 编译完成后，通过原子交换无缝切换到新 Shader。

**状态栏指示器**：

```
Nodes: 12 | Shader: Compiling... (1.2s) | Variant: 3/4 | ● Async
      绿=compiled 黄=compiling 红=failed 灰=idle
```

- 绿色圆点：所有变体编译完成
- 黄色圆点动画：正在编译
- 红色圆点：编译失败（显示错误详情）

### 编译缓存策略

为减少重复编译，实现多级缓存：

1. **Shader 文本缓存**：以节点图内容的哈希为键，缓存生成的 GLSL 源码文本。如果节点图未实质变更（例如仅移动了节点位置），直接复用缓存文本。

2. **SPIR-V 二进制缓存**：以 GLSL 源码 + 编译选项 + 平台标识的哈希为键。编译过的变体持久化到磁盘缓存目录（`$PROJECT/intermediate/shaders/cache/`），项目重新打开时可直接加载。

3. **PSO 缓存**：最终 Pipeline State Object 通过 Vulkan Pipeline Cache 序列化（`VkPipelineCache`），在应用启动时恢复。

4. **增量重编译**：只重新编译受修改影响的节点子图。当修改节点 N 时，只有 N 及 N 的下游节点需要重新生成代码；上游节点和横向无关分支的代码可复用。

**缓存失效**：
- 引擎版本变更（通过版本号检查）
- 项目 Shader 编译选项变更
- 手动 "Clean Shader Cache" 操作
- 缓存文件被手动删除

### 预览降级策略

当 Shader 编译超时（例如超过 5 秒仍未完成），编辑器提供降级预览选项：

| 策略 | 说明 |
|------|------|
| `Show Last Valid` (默认) | 继续显示上次成功编译的结果 |
| `Show Fallback Shader` | 切换到简单的灰色 PBR fallback shader |
| `Show Checkerboard` | 显示棋盘格图案，明确表示 "missing/invalid" |

用户在编辑器设置中配置超时阈值和降级策略。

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

### 图线性化算法

代码生成的第一步是将有向无环图（DAG）线性化为顺序执行语句。采用 Kahn 算法进行拓扑排序：

```
伪代码:
 1. 构建邻接表 (每个节点→下游节点列表)
 2. 计算入度 (每个节点→上游节点数)
 3. 初始化队列，入度为0的节点入队
 4. 循环: 从队列取出节点 → 生成该节点的代码行 → 其下游节点入度-1 → 入度为0者入队
 5. 所有节点处理完毕 → 线性化完成
```

**特殊处理**：
- 当多个节点入度同时为 0（无依赖），按画布 Y 坐标排序生成（使代码与视觉布局一致，便于调试）
- MaterialOutput 节点始终最后生成（作为所有路径的汇聚点）
- MaterialAttributes 打包/解包节点在需要时自动插入

### 临时变量命名

每个节点输出分配一个临时变量名，命名规则为：

```
格式:  node_{NodeId}_{SanitizedName}

示例:
  node_3_TextureSample   — TextureSample 节点的输出
  node_7_Mul             — Mul 节点的输出
  node_12_Lerp           — Lerp 节点的输出

MaterialOutput 输出直接使用 pin 名称:
  baseColor, metallic, roughness, normal, ao, emissive, opacity
```

命名冲突处理：如果两个节点有相同的显示名（例如都叫 "Mul"），追加递增数字后缀：
```
node_7_Mul
node_9_Mul_2
```

### 死代码消除 (DCE)

在拓扑排序之后、代码生成之前，执行死代码消除，移除对最终输出无贡献的节点：

**算法**：
1. 从所有 MaterialOutput 节点的连接引脚开始，反向标记所有可达节点
2. 任何未被标记的节点（孤岛或死分支）视为死代码
3. 死代码节点不参与代码生成，其关联纹理也不被绑定

**编辑器中的呈现**：死代码节点以半透明灰色显示，节点上叠加 "╱ Unused" 标签。这是信息提示而非错误——用户可能暂时断开某些节点进行实验，DCE 确保它们不影响编译结果。

### 公共子表达式消除 (CSE)

当图中存在两个完全相同的子图（相同节点类型、相同参数、相同输入来源），仅生成一次计算，后续引用复用结果：

```
识别条件:
  节点A 和 节点B 属于同一类型
  AND 节点A 的所有输入与节点B 的所有输入相同（值相同或来自同一上游节点）
  AND 节点A 的所有参数属性与节点B 相同
```

CSE 是可选的（编辑器设置中可开关），因为：
- 对于小图收益可忽略
- TAA 可能依赖手动创建重复节点的调试行为
- CSE 需要额外的哈希比较开销

### 类型转换插入

拓扑排序完成后，对每条隐式转换的连线自动插入转换代码：

```glsl
// 示例: float→float3 broadcast
float node_3 = 0.5;
vec3 node_5 = vec3(node_3);  // ← 自动插入的 broadcast

// 示例: float4→float3 truncate
vec4 node_7 = texture(sampler_0, uv);
vec3 node_9 = node_7.rgb;    // ← 自动插入的 truncate
```

显式转换节点（Swizzle、Append 等）作为普通节点参与排序和代码生成，不特殊处理。

### 完整 Shader 模板

生成的 fragment shader 代码嵌入到标准模板中：

```glsl
#version 450
#extension GL_EXT_scalar_block_layout : enable

// === 引擎标准输入 ===
layout(location = 0) in vec3 vWorldPos;
layout(location = 1) in vec3 vWorldNormal;
layout(location = 2) in vec3 vTangent;
layout(location = 3) in vec2 vUV;
layout(location = 4) in vec4 vColor;

// === 材质参数 UBO ===
layout(set = 0, binding = 0) uniform MaterialParams {
    // ... 由 PropertyBag 生成的 uniform 定义
} materialParams;

// === 纹理绑定 ===
// ... 每个 TextureSample 节点生成一个 sampler2D 绑定

// === 材质函数代码 ===
// ... 所有被引用的材质函数的 GLSL 实现

// === 主函数 ===
void main() {
    vec2 uv = vUV;

    // === 生成的节点代码 ===
    vec4 node_0_TextureSample = texture(sampler_brick_albedo, uv);
    vec3 node_1_Constant = vec3(0.5);
    vec3 node_2_Split = node_0_TextureSample.rgb;
    vec3 node_3_Mul = node_2_Split * node_1_Constant;

    // === 输出 ===
    outBaseColor = node_3_Mul;
    outMetallic = 0.0;      // default
    outRoughness = 0.5;     // default
    outAO = 1.0;            // default
    outEmissive = vec3(0.0); // default
    outOpacity = 1.0;       // default
    outNormal = normalize(vWorldNormal);
}
```

未连接的 MaterialOutput 引脚输出模板默认值。vertex shader 使用引擎通用 PBR vertex shader，不需要从材质图生成。

---

## Shader 变体

### 变体来源

如果材质图中有**可分支节点**（如 `StaticSwitch`），生成多个 Shader Variant：

```
StaticSwitch "UseNormalMap" → 
  变体 A: 包含 NormalMap 处理
  变体 B: 跳过 NormalMap
```

### 变体系统完整设计

Shader Variant 系统处理材质图中的编译期分支，生成多个专用的 Shader 版本。变体维度包括：

#### 1. StaticSwitch 变体

用户显式放置的静态分支节点。这是最常见的变体来源。

```
StaticSwitch 节点:
  ┌──────────────────────┐
  │ StaticSwitch          │
  │ Key: UseNormalMap     │
  │                       │
  │ True  ○──────────────→│ NormalMap 处理后的法线
  │ False ○──────────────→│ 顶点法线 (跳过)
  │                       │
  │ Value ○──────────────→│ Switch Key 连接 (通常来自 Parameter bool)
  └──────────────────────┘
```

StaticSwitch 的 Key 值在编译时确定（非运行时动态分支），因此每个可能的 Key 值生成一个独立的 Shader 变体。

#### 2. 质量等级变体

引擎定义的质量等级（Low / Medium / High / Ultra）可影响材质中的某些节点行为：

| 质量等级 | 影响 |
|---------|------|
| Low | Disable parallax mapping, reduce noise octaves, half-res detail textures |
| Medium | 1 octave parallax, standard noise, full-res detail |
| High | Full parallax with soft shadows, full noise, high-quality filtering |
| Ultra | All features max quality, 4x anisotropic sampling where applicable |

QualityLevel 是一个特殊的全局 Parameter，节点的实现根据它选择简化版或完整版代码路径，产生不同的变体。

#### 3. 平台变体

不同目标平台可能需要不同的 Shader 变体：

| 平台 | 差异 |
|------|------|
| Windows (DX12/VK) | SM 6.0 / Vulkan 1.3, full feature set |
| Linux (VK) | Vulkan 1.3, same as Windows VK path |
| macOS (MoltenVK) | Some extensions unavailable, limited MSL translation |
| Consoles (future) | Platform-specific intrinsics, custom extensions |

平台变体主要影响：纹理格式支持、采样指令、Buffer Device Address 可用性等。

#### 4. Feature #define 变体

某些节点可标记为 "Feature"，通过布尔宏控制包含/排除：

```
节点标记:
  Feature: ENABLE_PARALLAX → 包含 ParallaxOffset 节点链
  Feature: ENABLE_CLEARCOAT → 包含 ClearCoat 输出路径
```

### 变体预览

材质编辑器的变体预览面板允许用户实时切换查看不同变体的效果：

```
┌─ Shader Variants ──────────────────────────────────────┐
│                                                        │
│  Active Dimensions:                                     │
│  ┌──────────────────────────────────────────────────┐  │
│  │ UseNormalMap     [ON  ▼]                         │  │
│  │ UseHeightMap     [OFF ▼]                         │  │
│  │ Quality          [High ▼]                        │  │
│  │ Platform         [Windows ▼]                     │  │
│  └──────────────────────────────────────────────────┘  │
│                                                        │
│  Variant Matrix: (2×2×4 = 16 total variants)           │
│  ┌───┬───────┬────────┬────────┬────────┐             │
│  │   │ Norm:Y│ Norm:Y │ Norm:N │ Norm:N │             │
│  │   │ Hgt:Y │ Hgt:N  │ Hgt:Y  │ Hgt:N  │             │
│  ├───┼───────┼────────┼────────┼────────┤             │
│  │Low│  ●    │  ○     │  ○     │  ○     │             │
│  │Med│  ○    │  ○     │  ○     │  ○     │             │
│  │Hi │  ○    │  ○     │  ○     │  ○     │             │
│  │Ult│  ○    │  ○     │  ○     │  ○     │             │
│  └───┴───────┴────────┴────────┴────────┘             │
│                                                        │
│  ● = Current Preview   ○ = Compiled   ✕ = Not Yet     │
│                                                        │
│  [Compile All Variants]  [Compile Current Only]        │
│  Compile All: 12/16 complete, 4 remaining              │
└────────────────────────────────────────────────────────┘
```

变体矩阵以网格形式可视化所有变体组合。点击任意单元格立即切换到该变体的预览（如果已编译）或触发编译（如果未编译）。

**编译模式**：
- `Compile Current Only`：只编译当前预览的这一个变体（快速迭代）
- `Compile All Variants`：编译所有变体组合（适于最终提交前的完整检查）
- `Compile on Save`：保存材质时自动编译所有变体

### StaticSwitch 节点设计

```
StaticSwitch 特点:
  - 有 bool 类型的 Key 输入引脚
  - 有 True 和 False 两个数据输入引脚（类型须一致）
  - 有一个数据输出引脚
  - Key 引脚必须连接到一个编译期可知的源:
    ✓ Parameter (bool)  — 用户手动设置
    ✓ QualityLevel      — 引擎全局质量等级
    ✓ Platform          — 目标平台
    ✗ Runtime 计算结果  — 不允许
```

代码生成时，StaticSwitch 不生成实际分支指令，而是通过预处理器 `#ifdef` 或生成两个独立 shader 源文件来消除分支：

```glsl
// Variant: UseNormalMap=ON, UseHeightMap=OFF
#define USE_NORMAL_MAP 1
#define USE_HEIGHT_MAP 0

// ... 生成的代码中:
#if USE_NORMAL_MAP
    vec3 N = perturbNormal(...);
#else
    vec3 N = normalize(vWorldNormal);
#endif
```

---

## 材质函数与子图

### 材质函数概念

允许将一组节点打包为可复用的**材质函数**（类似 Unreal Material Function）：

```
MaterialFunction "TriplanarMapping":
  输入: BaseColorTexture, NormalTexture, BlendSharpness
  输出: BaseColor, Normal
  实现: 内部节点图（Triplanar 投影逻辑）

在材质中作为节点使用:
  [TriplanarMapping] → MaterialOutput
```

**材质函数库**：引擎预置常用函数（打包为资源），项目也可自定义。

### 材质函数的完整生命周期

#### 1. 创建材质函数

用户在编辑器中创建新材质函数（File → New → Material Function），打开一个简化版的节点图编辑器：

```
┌─ Material Function Editor: TriplanarMapping ──────────────┐
│                                                            │
│  ┌──────────────────────────┐    ┌──────────────────────┐  │
│  │  Function Inputs         │    │  Function Outputs     │  │
│  │                          │    │                       │  │
│  │  Input: BaseColorTexture ○──│    │  ──○ Output: BaseColor│  │
│  │         (sampler2D)    ○──│    │  ──○ Output: Normal   │  │
│  │  Input: NormalTexture  ○──│    │                       │  │
│  │  Input: BlendSharpness ○──│    │                       │  │
│  │         (float)          │    │                       │  │
│  └──────────────────────────┘    └──────────────────────┘  │
│                                                            │
│  ┌─ Internal Graph ────────────────────────────────────┐  │
│  │                                                      │  │
│  │  [BaseColorTexture]─→[TriProj]──→[Lerp]──→ BaseColor   │  │
│  │  [NormalTexture]─→[TriProj]──→[Lerp]──→ Normal      │  │
│  │  [BlendSharpness]───────────────────→┘              │  │
│  │                                                      │  │
│  └──────────────────────────────────────────────────────┘  │
│                                                            │
│  [Test] Description: World-space triplanar projection...   │
│  Category: Mapping                                         │
└────────────────────────────────────────────────────────────┘
```

#### 2. 函数输入/输出定义

函数输入节点（FunctionInput）和函数输出节点（FunctionOutput）定义了函数的签名：

```
FunctionInput 属性:
  - InputName: 在调用方看到的参数名
  - Type: float / float2 / float3 / float4 / sampler2D / samplerCube
  - DefaultValue: 未连接时的默认值（仅标量/向量类型）
  - Description: 工具提示文本
  - bRequired: 是否必须由调用方连接（超类型时默认值忽略）

FunctionOutput 属性:
  - OutputName: 输出名（调用方显示为输出引脚）
  - Type: 输出类型
  - Description: 工具提示文本
```

#### 3. 函数实例化 vs 内联

材质函数有两种使用模式：

| 模式 | 行为 | 适用场景 |
|------|------|---------|
| **Instancing** (实例化) | 函数作为可复用组件，修改函数定义时所有实例同步更新。调用方看到的是一个不透明的节点盒子，内部图不可编辑。 | 团队共享的标准函数，引擎内置函数。 |
| **Inlining** (内联) | 使用时将函数内部图展开到调用方的节点图中，成为普通节点的一部分。可以进一步修改展开后的各个节点。 | 临时复用一段逻辑后需要自定义调整的情况。 |

内联操作在编辑器中通过右键菜单 "Inline Function" 执行。内联后的节点失去与原始函数的关联——函数定义的后续更改不再影响已内联的实例。

#### 4. 嵌套函数支持

材质函数可以调用其他材质函数，形成嵌套结构：

```
Material "ComplexPBR"
  └─→ Function "TriplanarMapping"
        └─→ Function "DetailNormalBlend"
              └─→ Function "NormalUnpack"
```

嵌套深度限制为 8 层（防止无限递归和过深调用栈）。超过限制时编辑器警告并阻止进一步嵌套。

代码生成时，嵌套函数按调用顺序展开，每个函数实例生成唯一的函数名前缀以避免符号冲突：

```glsl
// Material: ComplexPBR → Function: TriplanarMapping → Function: DetailNormalBlend
vec3 f_TriplanarMapping_0_DetailNormalBlend_0_output = detailNormalBlend_impl(...);
```

#### 5. 函数库组织

材质函数作为资源存储在项目中，按命名空间组织：

```
Engine/Content/MaterialFunctions/
├── Mapping/
│   ├── TriplanarMapping.ductmfn         (Triplanar projection)
│   ├── WorldAlignedTexture.ductmfn      (World-space texturing)
│   └── ParallaxOcclusionMapping.ductmfn (POM)
├── Blending/
│   ├── HeightLerp.ductmfn               (Height-based blend)
│   ├── DetailNormalBlend.ductmfn        (Detail normal overlay)
│   └── MaskBlend.ductmfn                (Masked blend)
├── Math/
│   ├── ChannelPacking.ductmfn           (Pack 3 floats into one)
│   ├── RotateUV.ductmfn                 (Rotate UV coordinates)
│   └── Panner.ductmfn                   (Scrolling UV animation)
├── Noise/
│   ├── SimpleNoise3D.ductmfn
│   ├── VoronoiNoise.ductmfn
│   └── SmoothNoise.ductmfn
└── Utility/
    ├── DebugFloat3.ductmfn              (Visualize float3 as color)
    └── SafeNormalize.ductmfn            (Normalize with zero-vector fallback)
```

项目自定义函数存储在 `Game/Content/MaterialFunctions/` 下，在函数库面板中显示为 `Project/` 命名空间。

#### 6. 函数版本与依赖追踪

每个材质函数资源有独立的版本号。使用该函数的材质会记录其依赖的函数及版本：

```json
// Material asset (.ductmat) 中的依赖信息
{
  "dependencies": [
    { "path": "Engine/Content/MaterialFunctions/Mapping/TriplanarMapping.ductmfn", "version": 3 },
    { "path": "Engine/Content/MaterialFunctions/Blending/DetailNormalBlend.ductmfn", "version": 1 }
  ]
}
```

当函数被修改并保存时，编辑器检测所有依赖该函数的材质，弹出 "Recompile Dependent Materials" 提示列出受影响的材质列表，用户可选择立即全部重新编译或稍后处理。

---

## 材质层系统

### 设计目标

材质层系统针对地形和大型环境材质设计，允许在单个材质中混合多层不同的材质属性（类似 Unreal 的 Material Layer 或 Unity 的 Terrain Layers）。

### 层混合节点

#### MatLayerBlend

基础的材质属性混合节点，将两个 MaterialAttributes 按权重混合：

```
MatLayerBlend 节点:
  ┌──────────────────────┐
  │ MatLayerBlend         │
  │                       │
  │ Base     ○───────────→│ 底层材质属性
  │ Layer    ○───────────→│ 上层材质属性
  │ Alpha    ○───────────→│ 混合权重 (float)
  │ Height   ○───────────→│ 高度值 (float, 可选)
  │                       │
  │ BlendMode: [Alpha ▼]  │  Alpha / Height / Mask
  │            Result ○──→│ 混合后的 MaterialAttributes
  └──────────────────────┘
```

**混合模式**：

| 模式 | 行为 | 用途 |
|------|------|------|
| `Alpha` | 按 Alpha 值线性插值所有属性 | 简单叠加 |
| `Height` | 比较 Base 和 Layer 的高度值，高度更高的像素获胜，在过渡区做 dither 混合 | 地形层之间的自然过渡 |
| `HeightBlend` | 类似 Height，但在高度接近的过渡区域做平滑混合 | 更柔和的地形过渡 |
| `Mask` | 按 Alpha 纹理的指定通道做硬混合（threshold） | 基于遮罩的材质分区 |

#### Height-Based Blending 详解

基于高度的混合是地形材质中最关键的技术：

```glsl
// Height blend 代码逻辑
float heightDiff = layerHeight - baseHeight;
float blend = saturate(heightDiff * blendContrast + 0.5);
// 在过渡区加入细微扰动避免锐利边界
blend += (noise(uv) - 0.5) * blendSharpness;
blend = saturate(blend);

vec3 baseColor = mix(base.BaseColor, layer.BaseColor, blend);
float roughness = mix(base.Roughness, layer.Roughness, blend);
// ... 对所有 PBR 属性执行 mix
```

#### MatLayerStack

管理多层材质的有序堆叠：

```
MatLayerStack 节点:
  ┌────────────────────────────┐
  │ MatLayerStack               │
  │                             │
  │ Layer 0: Soil        [∧]   │  可排序、增减层
  │ Layer 1: Grass       [∨]   │  ∧/∨ 按钮调整层级顺序
  │ Layer 2: Rock        [×]   │  × 删除层
  │ Layer 3: Sand        [+]   │  + 添加新层
  │                             │
  │ Result ○──────────────────→│  最终 MaterialAttributes
  └────────────────────────────┘
```

每层包含：
- MaterialAttributes 输入（可来自子图、函数或参数）
- Height 值（用于 height-based blending）
- Alpha Mask 纹理（可选，用于遮罩控制）

### 层堆栈 UI

在编辑器中，材质层堆栈以列表形式显示在专门的 Layer 面板中：

```
┌─ Material Layers ─────────────────────────────┐
│                                                │
│  Layer Stack: "Terrain_Base"                   │
│                                                │
│  ┌─ Layer 3: Cliff ──────────────────────┐    │
│  │  Height: [0.8]  Blend: Height  [∧]    │    │
│  │  ┌──────────────────────────────────┐ │    │
│  │  │ [Cliff_Albedo] [Cliff_Normal]    │ │    │
│  │  │ Roughness: 0.9  Metallic: 0.0   │ │    │
│  │  └──────────────────────────────────┘ │    │
│  └────────────────────────────────────────┘    │
│  ┌─ Layer 2: Grass ──────────────────────┐    │
│  │  Height: [0.5]  Blend: Height  [∧∨]   │    │
│  │  ...                                   │    │
│  └────────────────────────────────────────┘    │
│  ┌─ Layer 1: Dirt ───────────────────────┐    │
│  │  Height: [0.2]  Blend: Height  [∨]    │    │
│  │  ...                                   │    │
│  └────────────────────────────────────────┘    │
│  ┌─ Layer 0: Bedrock ────────────────────┐    │
│  │  Height: [0.0]  Blend: —        [∨]   │    │
│  └────────────────────────────────────────┘    │
│                                                │
│  [+ Add Layer]  [Import Weightmap]             │
│  Total Layers: 4                               │
└────────────────────────────────────────────────┘
```

**层操作**：
- 拖拽层级行改变顺序（影响混合优先级）
- 双击层名重命名
- 右侧眼睛图标切换层可见性（预览时临时隐藏/显示某层）
- `Import Weightmap` 导入外部 splat map 纹理

### 材质属性结构体 (MaterialAttributes)

为了高效传递完整的材质属性集，引入 `MaterialAttributes` 打包类型：

```glsl
struct MaterialAttributes {
    vec3 BaseColor;
    float Metallic;
    float Roughness;
    vec3 Normal;
    float AO;
    vec3 Emissive;
    float Opacity;
};
```

相关节点：
- `MakeMaterialAttributes`：将独立引脚打包为 MaterialAttributes
- `BreakMaterialAttributes`：将 MaterialAttributes 拆分为独立引脚
- `SetMaterialAttributes`：替换 MaterialAttributes 中的某个属性（其他属性保持原值）

这三个节点使层混合变得简洁——层之间传递一个 MaterialAttributes 而非逐个操作 8 个独立属性。

---

## 集成资源系统

### 材质资产格式 (.ductmat)

材质以 JSON 格式（可读性好）序列化，包含完整节点图：

> 本节 JSON 是 editor-source 草图，不是 runtime `.ductmat` 格式。完成度见 [IMPLEMENTATION_STATUS.md](../IMPLEMENTATION_STATUS.md)。
> 当前 runtime `.ductmat` 是 versioned DMAT v4 / schema 2，承载 `MaterialSchemaVersion::Current`、
> `MaterialModelId::StandardPBR`、参数块、texture set schema 和 graph provenance seam。
> Generated shader provenance 必须包含 graph hash，使 RF-08 shader/package cache 不能在图编辑后复用
> stale variant。

```json
{
  "asset": {
    "type": "Material",
    "version": 1,
    "guid": "a1b2c3d4-e5f6-7890-abcd-ef1234567890",
    "name": "BrickWall_PBR"
  },
  "graph": {
    "nodes": [
      {
        "id": 1,
        "type": "TextureSample",
        "position": { "x": 100, "y": 200 },
        "properties": {
          "textureGuid": "t1t2t3t4-...",
          "sampler": "LinearRepeat"
        }
      },
      {
        "id": 2,
        "type": "Mul",
        "position": { "x": 400, "y": 200 }
      },
      {
        "id": 3,
        "type": "MaterialOutput",
        "position": { "x": 700, "y": 200 }
      }
    ],
    "connections": [
      { "from": { "node": 1, "pin": "RGB" }, "to": { "node": 2, "pin": "A" } },
      { "from": { "node": 2, "pin": "Result" }, "to": { "node": 3, "pin": "BaseColor" } }
    ],
    "materialFunctionInstances": [
      {
        "functionPath": "Engine/Content/MaterialFunctions/Mapping/TriplanarMapping.ductmfn",
        "id": 4,
        "position": { "x": 250, "y": 100 }
      }
    ]
  },
  "parameters": {
    "BaseColor": { "type": "float3", "default": [0.77, 0.48, 0.35] },
    "Roughness": { "type": "float", "default": 0.65 }
  },
  "staticSwitches": {
    "UseNormalMap": { "variants": [true, false] },
    "QualityLevel": { "variants": ["Low", "Medium", "High", "Ultra"] }
  },
  "shaderVariants": {
    "variantHashes": ["hash_a1b2", "hash_c3d4", ...],
    "compilationCache": "intermediate/shaders/cache/brickwall_variants.bin"
  },
  "dependencies": [
    { "assetType": "Texture", "guid": "t1t2t3t4-..." },
    { "assetType": "MaterialFunction", "path": "Engine/.../TriplanarMapping.ductmfn", "version": 3 }
  ]
}
```

### 纹理资源引用

材质通过 GUID 引用纹理，而非文件路径。这种间接引用支持资源的移动和重命名，以及引用完整性验证：

```
材质引用链:
  .ductmat → Texture GUID → Resource Registry → 实际纹理文件 (.dds / .ktx)

材质编辑器中的纹理选择器:
  ┌─ Select Texture ───────────────────────────┐
  │  Search: [brick                    ]       │
  │  Filter: All ▼  Sort: Name ▼              │
  │                                            │
  │  ┌────┬─────────┬──────────┬────────┐     │
  │  │    │ Name    │ Type     │ Size   │     │
  │  ├────┼─────────┼──────────┼────────┤     │
  │  │ ■  │ Brick_A │ 2D, BC7  │ 1024²  │     │
  │  │ ■  │ Brick_N │ 2D, BC5  │ 1024²  │     │
  │  │ ■  │ Brick_R │ 2D, BC4  │ 512²   │     │
  │  └────┴─────────┴──────────┴────────┘     │
  │                                            │
  │  Preview:  ┌──────────┐                   │
  │            │  [img]   │  Texture2D        │
  │            │          │  1024×1024 BC7    │
  │            │          │  1 Mip, 0.67 MB   │
  │            └──────────┘                   │
  │                                            │
  │  [OK]  [Cancel]                           │
  └────────────────────────────────────────────┘
```

双击纹理节点可在新标签页打开纹理查看器。

### 材质实例格式 (.ductmatinst)

材质实例仅存储覆盖的参数，不包含完整的节点图：

```json
{
  "asset": {
    "type": "MaterialInstance",
    "version": 1,
    "guid": "inst-0001-...",
    "name": "BrickWall_Rusty"
  },
  "parent": "a1b2c3d4-...",
  "parameterOverrides": {
    "BaseColor": [0.55, 0.27, 0.07],
    "Roughness": 0.80,
    "UseNormalMap": true
  }
}
```

实例文件小巧，加载快速。运行时渲染使用父模板生成的 Shader，参数通过 UBO 覆盖。

### 热重载流程

```
纹理文件变更 (.dds / .ktx)
    │
    ▼
FileWatcher 检测变更
    │
    ▼
Resource System: 重新加载纹理 → 更新 GUID→数据映射
    │
    ▼
通知 Material Editor:
  ┌─────────────────────────────────────────────┐
  │ 检测到以下纹理已更新:                        │
  │  • brick_albedo.dds (14:23:05)              │
  │  • brick_normal.dds (14:23:05)              │
  │                                             │
  │ 受影响材质: BrickWall_PBR                    │
  │ Preview 已自动刷新。                         │
  └─────────────────────────────────────────────┘
    │
    ▼
Preview Viewport: 重新绑定新纹理 → 自动刷新
```

材质函数的热重载更为复杂——需要检测受影响的材质列表并触发重新编译。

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

### 参数覆盖机制

实例可覆盖的参数类型：

| 参数类型 | 覆盖形式 | 编辑控件 |
|---------|---------|---------|
| Scalar (float) | 新值替换 | 滑块或数值输入框 |
| Vector (float2/3/4) | 新值替换 | 颜色选择器（float3）或分量输入 |
| Texture (sampler2D) | 新 GUID 替换 | 纹理选择器 |
| Bool (StaticSwitch key) | True/False | 复选框 |
| Int (Enum parameter) | 新枚举值 | 下拉菜单 |

### 实例层级

支持多级继承：

```
Material Template "PBR_Standard"
    └─ Instance "PBR_Metal"
          └─ Instance "PBR_RustyIron"
                └─ Instance "PBR_RustyIron_Weathered"
```

每级实例只覆盖其关心的参数。查找参数值时，沿继承链从最底层实例向上查找，直到在模板中找到定义。编辑器中的参数显示为灰色（继承自父级）或白色（在当前实例中覆盖）。

### 实例 Inspector 差异

Material Instance 的 Inspector 只显示参数的当前值和状态：

```
┌─ Material Instance Inspector ───────┐
│ Name:    RustyIron                   │
│ Parent:  PBR_Metal                   │
│                                      │
│ ┌─ Parameters ──────────────────┐   │
│ │ BaseColor:  [#8B4513]   ← overridden│
│ │ Normal:     [metal_normal] ← overridden│
│ │ Roughness:  [0.80]     ← overridden│
│ │ Metallic:   [1.0]      ← inherited (greyed out)│
│ │ UseNormal:  [✓]        ← inherited (greyed out)│
│ └────────────────────────────────┘   │
│                                      │
│ [Revert to Parent]  [Open Parent]    │
└──────────────────────────────────────┘
```

右键参数可选择：
- `Override` — 在当前实例中覆盖该参数
- `Revert to Parent` — 取消覆盖，恢复父级值
- `Open Parent` — 在编辑器中打开父级模板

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

### 补充设计决策

| 决策 | 理由 |
|------|------|
| 独立轻量 Preview Renderer | 不加载完整场景管线；材质编辑与场景状态分开 |
| 异步编译 + 缓存 | 复杂材质编译不阻塞 UI；避免重复编译相同图 |
| MaterialAttributes 打包类型 | 减少层混合节点连线数量；层间传递一个结构体而非 8 条独立连线 |
| GUID 引用纹理 | 支持资源重命名/移动；引用完整性可自动验证 |
| 材质函数可嵌套 | 允许构建复杂可复用组件（如 Triplanar→DetailNormal→UnpackNormal 链） |
| StaticSwitch 生成独立变体 | 编译期消除分支，运行时零开销 |
| 拓扑排序 + DCE + CSE | 生成的 Shader 代码质量接近手写；减少无意义的 uniform 和采样器 |
| 内联支持 | 灵活性与标准化兼顾——需要标准行为时用实例化，需要定制时内联展开 |
| 多级材质实例 | 减少参数维护负担；主题变体只需覆盖一两个参数 |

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
