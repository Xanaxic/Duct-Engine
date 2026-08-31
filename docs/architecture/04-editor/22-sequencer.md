---
id: sequencer
layer: 11
title: Sequencer
status: planned
group: tools
cmake_targets: []
depends_on: [ecs, camera, animation, audio, scripting]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L11: Sequencer (Cinematic & Timeline)

> **状态：** docs-only / `planned`。无 CMake target，无实现代码。本文是规划文档，不是现行实现说明。

## 职责

提供过场动画和时序编辑系统：相机动画、物体运动、属性变化、事件触发、与蓝图交互。基于时间轴（Timeline）编辑，支持多轨道并行。

类比 Unreal Sequencer / Unity Timeline。

## 依赖

- `04-ecs.md` — 通过 ECS API 控制 Entity 属性
- `24-camera.md` — 相机混合、过场相机
- `08-animation.md` — 动画 Clip 播放轨道
- `09-audio.md` — 音频轨道
- `10-scripting.md` — 蓝图/Action 事件触发
- `11-editor.md` — Sequencer Editor 面板

---

## 架构

```
┌──────────────────────────────────────────────────┐
│              Sequencer Editor                     │
│                                                   │
│  ┌─────────────────────────────────────────────┐ │
│  │          Viewport (Cinematic Preview)        │ │
│  └─────────────────────────────────────────────┘ │
│                                                   │
│  ┌─────────────────────────────────────────────┐ │
│  │          Timeline (时间轴)                    │ │
│  │  ═══╦═══════╦═══════╦═══════╦═══════╗       │ │
│  │  0s ║  2s   ║  4s   ║  6s   ║  8s   ║       │ │
│  │  ═══╩═══════╩═══════╩═══════╩═══════╝       │ │
│  │  [Playhead ▲ 4.5s]                           │ │
│  │                                              │ │
│  │  Tracks:                                     │ │
│  │  ├─ Camera 1 ────[●──●──●]──                │ │
│  │  ├─ Actor: Hero ─[●────●]────────            │ │
│  │  ├─ Audio: Music ───[██████████]─            │ │
│  │  ├─ Event: Explosion ───[!]─                 │ │
│  │  └─ Animation: Hero [██████████]             │ │
│  └─────────────────────────────────────────────┘ │
│                                                   │
│  ┌─────────────────────────────────────────────┐ │
│  │          Curve Editor (曲线编辑器)            │ │
│  │  Value                                       │ │
│  │  1┤     ╭──╮                                │ │
│  │  0┤─────╯  ╰────                            │ │
│  │   └────────────────── Time                   │ │
│  └─────────────────────────────────────────────┘ │
└──────────────────────────────────────────────────┘
```

---

## 核心概念

### Sequence

```
Sequence = 一个过场动画序列（资源）
  ├─ duration: float (秒)
  ├─ frameRate: float (如 30fps)
  ├─ tracks: Track[]
  └─ bindings: Binding[] (轨道绑定到的 Entity/资源)
```

### Track（轨道）

```
Track:
  name: string
  type: TrackType
  sections: Section[]

TrackType:
  TransformTrack     // 位置/旋转/缩放
  CameraTrack        // 相机切换
  AnimationTrack     // 骨骼动画
  AudioTrack         // 音频
  EventTrack         // 事件/蓝图调用
  MaterialTrack      // 材质参数
  FloatTrack         // 浮点参数（自定义属性）
  SubSequenceTrack   // 嵌套 Sequence
```

### Section（片段）

```
Section:
  startTime: float
  endTime: float
  data: variant // 依 Track 类型而定

// 示例
TransformSection:
  keyframes: TransformKeyframe[]
  interpolation: Linear | Cubic | Constant

AnimationSection:
  animationClip: ResourceHandle<AnimationClip>
  startOffset: float (从 Clip 的哪个时间点开始)
  playbackSpeed: float

AudioSection:
  audioClip: ResourceHandle<AudioClip>
  volume: float
  fadeIn: float
  fadeOut: float

EventSection:
  eventName: string
  payload: variant (传递给蓝图/Lua)
```

### Keyframe（关键帧）

```
TransformKeyframe:
  time: float
  position: float3
  rotation: quat
  scale: float3
  tangentIn: float3 (贝塞尔切线)
  tangentOut: float3
```

---

## 轨道类型详解

### Transform Track

控制 Entity 的位置、旋转、缩放随时间变化。

```
Transform Track "Camera 1":
  [Keyframe 0s]: pos(0, 10, 0), rot(0, 0, 0)
  [Keyframe 3s]: pos(0, 5, 10), rot(0, 90, 0)
  [Keyframe 6s]: pos(5, 2, 5), rot(0, 180, 0)

插值: 贝塞尔曲线（可调切线）
```

### Camera Track

特殊轨道——控制当前活跃相机。

```
Camera Track:
  Sections:
    [0s - 3s]: Camera_CloseUp (特写)
    [3s - 6s]: Camera_Wide (广角)
    [6s - 8s]: Camera_Follow (跟随)
  Blend: Cut | EaseInOut 0.5s | CrossFade 0.3s
```

### Animation Track

控制 Entity 的 Animation Graph / Clip 播放。

```
Animation Track "Hero_Actions":
  [0s - 2s]: Clip "Idle"
  [2s - 2.5s]: Clip "DrawWeapon" (transition blend 0.2s)
  [2.5s - 5s]: Clip "Attack_01"
  [5s - 7s]: Clip "Attack_02"
```

### Audio Track

```
Audio Track "Music":
  [0s - 8s]: Clip "cinematic_theme.ogg" (fadeIn 1s, fadeOut 2s)

Audio Track "SFX":
  [2.3s]: OneShot "sword_draw.wav"
  [3.0s]: OneShot "explosion.wav"
```

### Event Track

触发蓝图事件或执行脚本。

```
Event Track "Gameplay Events":
  [0.5s]: Event "ScreenShake" {intensity: 0.5}
  [2.0s]: Event "EnablePlayerInput" (false)
  [7.0s]: Event "LoadNextLevel"
  [8.0s]: Event "EnablePlayerInput" (true)
```

---

## 曲线编辑器

### 曲线类型

| 曲线 | 用途 |
|------|------|
| Float Curve | 单一浮点（透明度、速度、强度） |
| Color Curve | RGBA 颜色过渡 |
| Vector Curve | float3 位置/缩放 |

### 插值模式

| 模式 | 说明 |
|------|------|
| Constant | 保持上一个值，跳变 |
| Linear | 线性插值 |
| Cubic (Auto) | 自动计算贝塞尔切线（平滑） |
| Cubic (Manual) | 手动调整切线 |

---

## 曲线插值数学

### 曲线键类型与基础插值

每条曲线由一组有序的键（Key）定义。键根据其插值类型定义了在到达该键时的行为：

**Step (Constant)**
到达键时刻立即跳变到新值，在下一键之前保持不变。数学上等价于 `value(t) = value_of_previous_key`。无插值计算，性能最高。

```
// 伪代码
float EvaluateStep(const Key& a, const Key& b, float t) {
    return a.value;  // t < b.time 时始终返回 a 的值
}
```

**Linear**
在两个键之间进行线性插值。参数 `t` 从 0 到 1 映射键间进度。

```
float EvaluateLinear(const Key& a, const Key& b, float t) {
    float alpha = (t - a.time) / (b.time - a.time);
    return lerp(a.value, b.value, alpha);
}
```

**Smooth (Cubic)**
使用三次插值确保 C1 连续性（值和一阶导数均连续）。支持 Auto 和 Manual 两种切线模式。

### 三次 Hermite 插值

Hermite 曲线由两个端点及其切线定义——这是 Sequencer 曲线系统的核心数学原语。给定端点 `P0`, `P1` 和切线 `T0`, `T1`，Hermite 基函数为：

```
H00(t) =  2t³ - 3t² + 1    // P0 的权重
H10(t) =  t³ - 2t² + t     // T0 的权重
H01(t) = -2t³ + 3t²        // P1 的权重
H11(t) =  t³ -  t²         // T1 的权重

value(t) = H00(t)*P0 + H10(t)*T0 + H01(t)*P1 + H11(t)*T1
```

其中 `t` 在 [0, 1] 范围内归一化（即 `t = (currentTime - keyTime) / (nextKeyTime - keyTime)`）。

### 三次 Bezier 与 Hermite 的等价关系

虽然 Hermite 形式对求值更直接，但编辑器中通常以 Bezier 控制点表示切线手柄（更直观的美术交互）。两者之间存在精确的数学等价：

```
给定 Bezier 控制多边形 [P0, C_out, C_in, P1]:
  Hermite P0 = P0
  Hermite P1 = P1
  Hermite T0 = 3 * (C_out - P0)      // 出切线 = Bezier 右控制点
  Hermite T1 = 3 * (P1 - C_in)       // 入切线 = Bezier 左控制点

反向转换:
  Bezier C_out = P0 + T0 / 3
  Bezier C_in  = P1 - T1 / 3
```

编辑器内部存储 Bezier 控制点位置用于可视化拖拽，运行时求值使用 Hermite 形式以减少计算量。

### 自动切线模式

用户可选择手动拖拽切线手柄，或让系统自动计算切线。自动切线有以下策略：

**Catmull-Rom (Smooth Auto)**
使用相邻键的位置自动计算切线，确保曲线通过所有键且视觉平滑：

```
对于键 K_i (在 K_{i-1} 和 K_{i+1} 之间):
  T_i = (K_{i+1}.value - K_{i-1}.value) / (K_{i+1}.time - K_{i-1}.time)

边界处理（首键和尾键）:
  首键: T_0 = (K_1.value - K_0.value) / (K_1.time - K_0.time)
  尾键: T_n = (K_n.value - K_{n-1}.value) / (K_n.time - K_{n-1}.time)
```

**Flat Auto (Zero Tangent)**
切线的值和方向均为零，产生水平进出效果（类似 ease-in-out 的极值点）：

```
T_in = 0, T_out = 0
```

**Linear Auto**
切线方向指向相邻键，大小等于两端差值的平均值：

```
T_i = 0.5 * ((K_i.value - K_{i-1}.value) / (K_i.time - K_{i-1}.time)
           + (K_{i+1}.value - K_i.value) / (K_{i+1}.time - K_i.time))
```

### 加权切线

标准三次 Hermite 插值只允许调整切线方向，切线长度固定由键间距决定。加权切线（Weighted Tangents）允许独立调整切线手柄的长度，提供更丰富的曲线形状控制：

```
// 加权模式下存储独立的入/出权重
KeyframeWeighted:
  time: float
  value: T
  tangentIn: T       // 方向
  tangentOut: T      // 方向
  weightIn: float    // 入权重 (默认 1.0)
  weightOut: float   // 出权重 (默认 1.0)

// 加权 Hermite 求值
T0_weighted = T0 * weightOut_of_P0   // 出切线缩放
T1_weighted = T1 * weightIn_of_P1    // 入切线缩放

value(t) = H00(t)*P0 + H10(t)*T0_weighted + H01(t)*P1 + H11(t)*T1_weighted
```

启用加权切线后，同一个 Hermite 曲线可以表达更陡峭的过渡或更平缓的缓出。警告：极端权重值可导致曲线超出 [P0, P1] 范围（overshoot），编辑器应在检测到 overshoot 时对相关键进行视觉高亮。

### 曲线求值性能策略

曲线求值是 Sequencer 运行时最频繁的操作之一。对于包含数百个键的复杂曲线，每次查询都执行 Hermite 求值可能成为瓶颈。引擎提供三种求值策略，由曲线上设置的标志选择：

**策略 1: 直接求值 (Direct Evaluation)**
每次查询时二分查找定位键区间，然后执行 Hermite/Bézier 公式。适用于键数较少的曲线（< 50 个键）。实现简单，内存开销为零。

```
template<typename T>
T EvaluateDirect(const Curve<T>& curve, float time) {
    auto [k0, k1] = curve.FindKeys(time);  // 二分查找 O(log N)
    float t = (time - k0.time) / (k1.time - k0.time);
    return EvaluateHermite(k0, k1, t);
}
```

**策略 2: 采样缓存 (Sampled Cache)**
对于频繁查询的曲线，在编辑时预计算等间隔样本到查找表。运行时查询变为 O(1) 的线性插值（或在样本点之间再做一次 Hermite）。

```
struct CurveSampleCache {
    std::vector<float> samples;     // 等间隔采样值
    float sampleInterval;           // 采样间隔（秒）
    float startTime, endTime;

    float Evaluate(float time) const {
        float idx = (time - startTime) / sampleInterval;
        size_t i = static_cast<size_t>(idx);
        float frac = idx - i;
        return lerp(samples[i], samples[i + 1], frac);
    }
};
```

采样间隔默认为 `1.0 / frameRate / 2`（每帧 2 个样本），在精度和内存之间取平衡。对于 10 分钟的 Float 曲线 @ 30fps，采样缓存约占用 `10 * 60 * 30 * 2 * 4 = 144 KB`。

**策略 3: 自适应求值 (Adaptive Evaluation)**
对于长序列中大部分时间无变化的稀疏曲线，使用分段常数标记：将曲线时间轴划分为若干段，标记每段是否需要重新求值（仅当该段内包含键时）。非键段直接返回缓存值，跳过二分查找。

运行时预检逻辑：
```
if (currentTime 在上一帧的同一求值段内 && 该段无键) {
    return cachedValue;  // 跳过查找
}
```

### 旋转插值特化

旋转（quat）的插值不使用 Hermite 多项式（会产生非单位四元数），而是使用 `slerp`（球面线性插值）或 `squad`（球面四边形插值，等价于四元数空间的 Cubic Bezier）：

```
// 线性旋转插值
quat EvaluateRotationLinear(const Key& a, const Key& b, float t) {
    return slerp(a.rotation, b.rotation, t);
}

// 光滑旋转插值 (Squad - 四元数 Hermite 等价)
quat EvaluateRotationSmooth(const Key& a, const Key& b,
                             const Key& aPrev, const Key& bNext, float t) {
    quat s0 = squadIntermediate(aPrev.rotation, a.rotation, b.rotation);
    quat s1 = squadIntermediate(a.rotation, b.rotation, bNext.rotation);
    return squad(a.rotation, s0, s1, b.rotation, t);
}
```

---

## Shot Tracks

### Shot 概念

Shot（镜头）是 Sequencer 中的容器轨道，代表过场动画中的一个"镜头"片段。每个 Shot 封装了一个时间段内的所有轨道，是组织大型过场的核心抽象。

```
Shot Track "Intro Sequence":
  ├─ Shot "Opening" (0s - 4s):
  │   ├─ Camera Track → Camera_Wide
  │   ├─ Transform Track → Hero
  │   └─ Audio Track → BGM_Intro
  │
  ├─ Shot "CloseUp" (4s - 7s):
  │   ├─ Camera Track → Camera_CloseUp
  │   ├─ Animation Track → Hero_Dialogue
  │   └─ Audio Track → Dialogue_01
  │
  ├─ Shot "Action" (7s - 12s):
  │   ├─ Camera Track → Camera_Action
  │   ├─ Transform Track → Hero, Enemy
  │   ├─ Animation Track → Hero_Fight
  │   ├─ Event Track → SFX Triggers
  │   └─ Audio Track → BGM_Fight
  │
  └─ Shot "Closing" (12s - 15s):
      ├─ Camera Track → Camera_FadeOut
      └─ Audio Track → BGM_Stinger
```

### Shot 属性

```
Shot:
  name: string
  startTime: float              // 在父 Sequence 中的起始时间
  duration: float               // Shot 时长
  blendInDuration: float        // 从前一个 Shot 混合进入的时间
  blendOutDuration: float       // 混合到下一个 Shot 的时间
  blendEaseCurve: EaseCurve     // 混合缓动曲线类型
  cameraEntity: Entity          // 此 Shot 绑定的默认相机
  description: string           // 美术备注
  color: uint32                 // 时间轴上的颜色标签（便于视觉识别）
  previewThumbnail: TextureHandle // 缩略图（自动捕获或手动设置）
  enabled: bool                 // 是否启用此 Shot
```

### Shot 缩略图

每个 Shot 可在时间轴上显示缩略图，便于美术快速识别内容：

- **自动捕获**: 在编辑器中 Scrubbing 到 Shot 中点时自动截取视口画面
- **手动设置**: 支持从资源浏览器拖入自定义缩略图
- **存储格式**: 缩略图编码为小尺寸 JPEG（256x144），嵌入 Sequence 资源的元数据区域
- **失效检测**: 当 Shot 内的轨道发生修改时，标记缩略图为脏，提示更新

### Shot 组织与重排序

- **拖拽重排**: 在时间轴上拖拽 Shot 调整其 `startTime`，后续 Shot 可选择连锁推移或保持原位
- **波纹编辑 (Ripple Edit)**: 移动 Shot 边界时，后续所有 Shot 自动偏移，保持相对间距
- **滚动编辑 (Roll Edit)**: 调整相邻 Shot 的边界点，一个变短另一个变长，Sequence 总时长不变
- **分割 (Split)**: 在 Playhead 位置将 Shot 切成两个独立 Shot，当前轨道内容分割到对应 Shot
- **合并 (Merge)**: 选中相邻 Shot 合并为一个，轨道内容拼接

### Shot 之间的混合

参见下一节"混合系统详解"。

---

## 混合系统详解

### Shot 跨段混合 (Cross-Shot Blending)

当两个相邻 Shot 的 `blendInDuration` / `blendOutDuration` 不为零时，在重叠区域产生混合。混合区域中两个 Shot 的轨道值按权重计算最终输出：

```
// 混合区域计算
float BlendWeight(float time, float blendStart, float blendDuration, EaseCurve curve) {
    if (time < blendStart) return 0.0f;
    if (time >= blendStart + blendDuration) return 1.0f;
    float t = (time - blendStart) / blendDuration;
    return EvaluateEase(curve, t);
}

// 混合求值
OutputValue = Evaluate(prevShot, time) * (1 - weight)
            + Evaluate(nextShot, time) * weight;
```

### 缓动曲线库 (Ease Curve Library)

混合权重（以及 Section 的首尾过渡）使用标准缓动曲线。系统内置以下曲线族：

| 曲线名称 | 数学形式 | 描述 |
|----------|----------|------|
| `EaseLinear` | `t` | 线性过渡 |
| `EaseInQuad` | `t²` | 二次缓入 |
| `EaseOutQuad` | `t*(2-t)` | 二次缓出 |
| `EaseInOutQuad` | `t<0.5 ? 2t² : -1+(4-2t)*t` | 二次缓入缓出 |
| `EaseInCubic` | `t³` | 三次缓入 |
| `EaseOutCubic` | `1-(1-t)³` | 三次缓出 |
| `EaseInOutCubic` | `t<0.5 ? 4t³ : (t-1)*(2t-2)²+1` | 三次缓入缓出 |
| `EaseInElastic` | 弹性缓入（弹簧物理） | 超过目标值后回弹 |
| `EaseOutElastic` | 弹性缓出 | 超过目标值后回弹 |
| `EaseOutBounce` | 弹跳缓出 | 模拟弹跳衰减 |

用户可注册自定义缓动曲线（通过 Lua 或 C++ 注册回调）。

### 自定义缓动曲线

对于无法用标准公式表达的混合需求，可在 Curve Editor 中绘制自定义缓动曲线：

```
CustomEaseCurve:
  type: Curve<float>     // 复用 Float Curve 数据结构
  domain: [0, 1]         // 输入 t ∈ [0,1]
  range: [0, 1]          // 输出 weight ∈ [0,1]
```

自定义缓动曲线存储为 Sequence 资源的一部分（而非独立资源），避免碎片化。

### 叠加混合 (Additive Blending)

除了替换混合（跨 Shot），Sequencer 支持叠加混合模式：一个 Sequence 在另一个 Sequence 的结果上叠加增量。适用于以下场景：

- **基础过场 + 手部动画**: 过场 Sequence 控制全身，附加动画 Sequence 只控制手部（叠加旋转偏移）
- **基础运镜 + 震动**: 过场 Sequence 控制相机路径，震动 Sequence 叠加抖动偏移
- **表情叠加**: 基础表情动画 + 微表情叠加层

```
// 叠加混合实现
struct BlendLayer {
    ResourceHandle<Sequence> sequence;
    float weight;               // 0-1
    BlendMode mode;             // Replace | Additive
    int priority;               // 数值越大优先级越高
};

// Additive 模式下: output = base + (additive - additiveNeutralPose) * weight
```

### 混合预览与时间轴可视化

编辑器中混合区域以视觉方式呈现：

- **混合带**: 重叠时间段在时间轴上以渐变条带显示，颜色从 Shot A 渐变到 Shot B
- **权重曲线**: 混合区域下方显示权重曲线，可直接在时间轴上拖拽控制点调整缓动
- **实时预览**: 在 Viewport 中拖动 Playhead 经过混合区域时，实时渲染混合结果
- **混合诊断**: 打开诊断叠加层查看每帧的混合权重、参与混合的轨道数量、每轨贡献值

### 轨道级混合粒度

混合不仅发生在 Shot 级别，单条轨道内的 Section 重叠也可混合：

```
Transform Track:
  [Section A: pos 0→10] ████████░░░░░░
  [Section B: pos 5→15] ░░░░████████░░
                          ↑   ↑
                    混合区域 A→B

混合区域内: pos = lerp(Evaluate(A,t), Evaluate(B,t), blendWeight(t))
```

Section 级别混合使用与 Shot 混合相同的缓动曲线库。

---

## 属性绑定 (Property Binding)

### 绑定架构

Sequencer 通过反射系统将轨道绑定到 Entity 的具体属性。绑定路径（Property Path）描述了从 Entity 到目标属性的完整路径：

```
PropertyPath = "Entity:Component:Property[.SubProperty]*"

示例:
  "Actor_Hero:TransformComponent:position"
  "Camera_Main:CameraComponent:fov"
  "Light_Key:PointLightComponent:intensity"
  "Material_Wall:MaterialComponent:parameters.dissolve_amount"
```

### 绑定解析流程

```
1. 由 Entity 名称（或 UUID）查找 Entity
2. 由 Component 类型名查找目标 Component（通过 TypeRegistry）
3. 在 Component 上查找目标 Property（通过反射元数据）
4. 验证 Property 类型的可动画性（isAnimatable 标志）
5. 创建 Binding 对象，缓存 Property 偏移和类型信息
```

### 支持的属性类型

| 属性类型 | 对应曲线类型 | 插值方式 |
|----------|-------------|----------|
| `float` | Float Curve | Hermite/Lerp |
| `double` | Float Curve (高精度) | Hermite/Lerp |
| `int32` | 整数轨道（阶梯） | Step only |
| `bool` | 布尔轨道（阶梯） | Step only |
| `float2` | Vector2 Curve | 分量独立 Hermite/Lerp |
| `float3` | Vector Curve | 分量独立 Hermite/Lerp |
| `float4` | Vector4 Curve | 分量独立 Hermite/Lerp |
| `quat` | Rotation Curve | Slerp/Squad |
| `Color` (RGBA) | Color Curve | 分量独立 Hermite (HDR) |
| `LinearColor` (HDR) | Color Curve (HDR) | 分量独立 Hermite |

整数和布尔类型不支持曲线插值——它们的轨道只接受 Step 模式。当需要平滑过渡时，建议使用底层 Float 属性并做后续取整。

### 绑定缓存

绑定在首次解析后进行缓存，避免每帧查找 Entity/Component：

```
struct CachedBinding {
    Entity entity;              // 直接句柄（非名称查找）
    ComponentTypeId componentId;
    size_t propertyOffset;      // 从 Component 基址到属性的字节偏移
    PropertyType propertyType;   // float, float3, quat, etc.
    CurveHandle curve;           // 关联的曲线资源
};
```

当 Entity 被销毁或 Component 被移除时，绑定失效，Sequencer 在该帧输出警告并跳过该轨道的求值。

### 自动关键帧模式 (Auto-Key)

编辑器支持自动关键帧（Auto-Key）模式：当 Playhead 处于某个时间点且用户修改了已绑定的属性值时，自动在当前时间创建/更新关键帧。

```
Auto-Key 工作流:
  1. 启用 Auto-Key 开关（工具栏按钮）
  2. 将 Playhead 定位到目标时间
  3. 在 Viewport 中拖拽/Gizmo 操作 Entity
  4. Sequencer 检测属性变化 → 在 currentTime 创建/更新 Keyframe
  5. 如果该属性还没有轨道 → 自动创建 Transform Track + Binding

检测机制:
  - 编辑器在每帧 Tick 中对比当前属性值与上一帧的 Sequencer 输出值
  - 差值超过阈值（如 position delta > 0.001）时触发记录
  - 阈值可配置，防止浮点噪声产生多余关键帧
```

Auto-Key 模式下，如果当前时间已有关键帧，则更新该帧的值；否则创建新关键帧。如果 Playhead 恰好处于两个已有帧之间且 Auto-Key 创建了新帧，切线自动重算以保持曲线形状。

---

## 序列播放控制

### Sequence Player Component

`SequencePlayer` 是驱动 Sequence 运行时播放的 ECS Component：

```
Component SequencePlayer:
  sequence: ResourceHandle<Sequence>
  state: SequenceState (Stopped | Playing | Paused)
  currentTime: float
  playbackSpeed: float          // 1.0 = 正常, -1.0 = 倒放, 0.5 = 半速
  loopMode: LoopMode            // None | Loop | PingPong
  frameRange: (float, float)    // 播放范围 (默认 0 ~ duration)
  autoPlay: bool                // 创建时自动开始播放
  playOnLoad: bool              // 关卡加载时自动播放
  restoreState: bool             // 停止时恢复 Entity 到初始状态
  weight: float                 // 此 Player 的输出权重
  blendMode: BlendMode          // Replace | Additive
  priority: int                 // 多个 Player 的求值顺序
```

### 播放 API

```cpp
// 控制
duct::Result<void> SequencePlayerPlay(Entity entity);
duct::Result<void> SequencePlayerPause(Entity entity);
duct::Result<void> SequencePlayerStop(Entity entity, bool restoreState = true);
duct::Result<void> SequencePlayerTogglePlayPause(Entity entity);

// 定位
duct::Result<void> SequencePlayerSeek(Entity entity, float time);
duct::Result<void> SequencePlayerSeekFrame(Entity entity, int frame);
duct::Result<void> SequencePlayerStepForward(Entity entity);   // 前进一帧
duct::Result<void> SequencePlayerStepBackward(Entity entity);  // 后退一帧

// 配置
void SequencePlayerSetPlaybackSpeed(Entity entity, float speed);
void SequencePlayerSetLoopMode(Entity entity, LoopMode mode);
void SequencePlayerSetFrameRange(Entity entity, float start, float end);

// 查询
float SequencePlayerGetCurrentTime(Entity entity);
float SequencePlayerGetDuration(Entity entity);
float SequencePlayerGetProgress(Entity entity);  // 0-1 normalized
SequenceState SequencePlayerGetState(Entity entity);
```

### 循环模式

| 模式 | 行为 |
|------|------|
| `None` | 播放到 `frameRange.end` 后停止，触发 `OnFinished` |
| `Loop` | 播放到末尾后跳回 `frameRange.start`，无缝循环 |
| `PingPong` | 到末尾后反向播放，到开头后再正向播放，交替往复 |

PingPong 模式下的 `playbackSpeed` 符号自动翻转，用户设置的 speed 用作绝对值。每次方向翻转时触发 `OnLoopDirectionChanged` 回调。

### Scrubbing 与预览

Scrubbing（拖动 Playhead 手动预览）与播放态互斥：

- **编辑 Scrubbing**: 鼠标拖动时间轴标尺上的 Playhead 时，实时更新 Viewport 显示当前帧结果。不触发 Event Track 事件（避免在编辑时意外执行游戏逻辑）。
- **预览 Scrubbing**: 按住 Alt 键拖动时触发完整评估（包括事件和音频），模拟实际播放行为。
- **音频 Scrubbing**: 按住 Ctrl 拖动时以低速播放音频样本（类似磁带机 Scrubbing），音调随拖动速度变化。

### 帧步进

帧步进模式下，每按一次键播放头前进或后退一帧（基于 `frameRate`），停留足够时间供美术检查单帧细节。帧步进时始终触发完整评估（包括事件和音频），以便逐帧检查时序。

### 播放同步

多个 SequencePlayer 可通过共享的 `PlaybackGroup` 句柄实现同步播放：

```
PlaybackGroup:
  groupId: uint32
  masterTime: float          // 组内所有 Player 使用此时间
  masterState: SequenceState // 组内所有 Player 的状态同步

// 将 Player 加入同步组
SequencePlayerSetPlaybackGroup(entity, groupId);
```

同步组内的所有 SequencePlayer 共享同一个 `masterTime` 和 `masterState`。任意成员调用 Play/Pause/Stop/Seek 时，操作作用于整个组。

---

## 求值优化 (Evaluation Optimization)

### 增量求值与脏标记

Sequencer 求值系统的核心优化是增量求值：只重新计算自上一帧以来发生变化的轨道。

```
// 轨道脏标记机制
struct TrackEvaluationState {
    uint64_t lastEvaluatedFrame;    // 上次求值的帧号
    bool dirty;                     // 是否需要重新求值
};

// 以下操作标记轨道为脏:
// - Playhead 时间变化
// - 用户修改关键帧值或切线
// - 绑定属性被外部修改（在 Auto-Key 模式下）
// - 混合权重变化
```

当 Playhead 未移动且轨道值未被外部修改时（例如游戏暂停或帧冻结），整个 Sequencer 求值完全跳过。对于 100+ 轨道的复杂序列，在 Playhead 静止时 CPU 开销降至零。

### 并行轨道求值

独立轨道之间无数据依赖，可以并行求值。引擎利用任务系统将轨道分发给工作线程：

```
// 并行求值流程
void EvaluateSequence(Sequence& seq, float time) {
    // 1. 收集所有脏轨道
    std::vector<Track*> dirtyTracks = seq.CollectDirtyTracks();

    // 2. 按优先级分批
    //    Batch 0: Camera Track (影响后续渲染)
    //    Batch 1: Transform, Animation, Material (独立)
    //    Batch 2: Audio, Event (可延迟到下一帧)

    // 3. 批次内并行求值
    for (auto& batch : batches) {
        parallel_for(batch, [time](Track* track) {
            track->Evaluate(time);
        });
    }
}
```

求值结果的写入（写回 ECS Component）在并行阶段之后串行执行，避免数据竞争。写入开销极小（memcpy 操作），不计入并行收益。

### 序列 LOD

对于远离玩家或不可见的 Sequence（如远处城市的过场动画），按 LOD 级别降低求值频率：

| LOD 级别 | 条件 | 求值频率 | 说明 |
|----------|------|----------|------|
| LOD 0 (Full) | 可见 + 距离 < 50m | 每帧 | 完整精度 |
| LOD 1 (Reduced) | 可见 + 50m < 距离 < 200m | 每 2 帧 | 跳帧求值，线性外推中间帧 |
| LOD 2 (Coarse) | 可见 + 距离 > 200m | 每 4 帧 | 大幅跳帧 |
| LOD 3 (Culled) | 不可见 / 遮挡剔除 | 停止求值 | 保留 Playhead 推进，不更新 ECS |

LOD 切换有 0.5 秒的迟滞（hysteresis），防止边界抖动导致频繁切换。

### 求值状态内存

每个 SequencePlayer 的运行时状态使用紧凑内存布局：

```
// 每 SequencePlayer 约 128 bytes + 每轨道 64 bytes
SequenceRuntimeState:
  currentTime: float                    // 4 bytes
  playbackSpeed: float                  // 4 bytes
  state: uint8_t                        // 1 byte
  loopCount: uint16_t                   // 2 bytes (PingPong 方向)
  frameRangeStart/End: float            // 8 bytes
  weight: float                         // 4 bytes
  lastEvaluatedTime: float              // 4 bytes (增量求值判断)
  dirtyFlags: uint32_t                  // 4 bytes
  padding                                   // ~94 bytes reserved

PerTrackRuntimeState:
  lastKeyIndex: uint16_t               // 2 bytes (加速二分查找)
  cachedValue: variant (max 16 bytes)  // 16 bytes (增量求值缓存)
  dirtyFrame: uint64_t                 // 8 bytes
  reserved                                 // ~38 bytes reserved
```

对于典型过场（20 条轨道），运行时状态约 `128 + 20*64 = 1408 bytes`，可忽略不计。

### 二分查找加速

曲线求值需要二分查找定位当前时间所在的键区间。利用时间单调递增的特性（Playhead 通常只前进），使用记录上一帧键索引的 hint 加速：

```
size_t FindKeyInterval(const Curve& curve, float time, size_t hint) {
    // 先检查 hint 是否仍然有效
    if (hint + 1 < curve.keys.size() &&
        curve.keys[hint].time <= time &&
        time <= curve.keys[hint + 1].time) {
        return hint;  // 命中缓存, O(1)
    }
    // 从 hint 开始线性探测 4 个键（覆盖大部分前后小幅移动）
    for (size_t i = 0; i < 4 && hint + i + 1 < curve.keys.size(); ++i) {
        if (curve.keys[hint + i].time <= time &&
            time <= curve.keys[hint + i + 1].time) {
            return hint + i;
        }
    }
    // Fallback: 标准二分查找 O(log N)
    return BinarySearch(curve.keys, time);
}
```

在正常前向播放场景中，hint 命中率 > 99%，二分查找回退极少发生。

---

## Sequence Events & Markers

### 时间轴标记 (Timeline Markers)

标记是时间轴上的带标签锚点，用于组织、导航和文档说明：

```
TimelineMarker:
  time: float               // 标记位置（秒）
  label: string             // 显示文本
  color: uint32             // 标记颜色
  markerType: MarkerType    // Default | Section | Loop | Jump
```

| 标记类型 | 用途 |
|----------|------|
| `Default` | 通用注释标记（"Hero enters", "Explosion"） |
| `Section` | 段落分隔标记，可折叠轨道组 |
| `Loop` | 循环区域边界标记（与 FrameRange 配合） |
| `Jump` | 跳转标记，到达时 Seek 到另一个时间 |

标记在时间轴标尺上方显示为彩色菱形/旗帜图标。段落标记可折叠之间的所有轨道以节省屏幕空间。

### Event Track 详解

Event Track 在指定时间点触发事件。与 Marker 不同，Event 具有运行时行为（执行逻辑），而 Marker 是纯编辑器注释。

```
EventKey:
  time: float
  eventName: string          // 事件标识符
  payload: EventPayload      // 携带的数据
  fireCondition: FireCondition  // 触发条件

EventPayload (variant):
  intPayload: int32
  floatPayload: float
  stringPayload: string
  objectPayload: Entity      // 关联的 Entity
  tablePayload: sol::table   // Lua table (仅脚本上下文)

FireCondition:
  Always              // 每次 Playhead 经过都触发
  ForwardOnly         // 仅正向播放时触发
  BackwardOnly        // 仅倒放时触发
  OncePerPlay         // 每次播放周期只触发一次
  OnScrub             // 是否在 Scrubbing 时也触发
```

### 事件排队与分发

事件在 Sequencer 求值阶段收集，在帧末尾统一分发，避免事件处理过程中的重入问题：

```
// 事件收集阶段 (在 Sequencer 求值中)
for (auto& eventTrack : eventTracks) {
    auto events = eventTrack.EvaluateAndCollect(currentTime, prevTime);
    pendingEvents.insert(pendingEvents.end(), events.begin(), events.end());
}

// 事件分发阶段 (在帧末尾)
for (auto& event : pendingEvents) {
    EventDispatcher::Fire(event.eventName, event.payload);
}
pendingEvents.clear();
```

### 线程安全

事件分发发生在主线程（游戏线程）。Event Track 的求值与分发是同步的——不跨线程。如果事件需要触发异步操作（如资源加载），由事件处理器内部自行调度，Sequencer 不关心。

### 触发器体积 (Trigger Volumes)

Sequence 可通过关卡中的触发器体积自动启动：

```
Component SequenceTrigger:
  sequence: ResourceHandle<Sequence>   // 要播放的 Sequence
  triggerType: TriggerType             // OnEnter | OnExit | OnStay
  targetTag: string                    // 仅对特定 Tag 的 Entity 触发
  playMode: PlayMode                   // PlayOnce | PlayEveryTime | PlayWhileInside
  cooldown: float                      // 最小触发间隔（秒），防重复触发
  delay: float                         // 触发延迟（秒）
```

`PlayWhileInside` 模式下，Player 进入体积时播放，离开时停止并恢复状态。常用于环境叙事（玩家靠近篝火时触发过场）。

### 蓝图事件接收

Event Track 发出的事件可被蓝图脚本接收：

```
// Lua 端
function OnSequenceEvent(eventName, payload)
    if eventName == "EnablePlayerInput" then
        PlayerInput:SetEnabled(payload:AsBool())
    elseif eventName == "ScreenShake" then
        Camera:PlayShake(payload.table.intensity, payload.table.duration)
    elseif eventName == "LoadNextLevel" then
        LevelManager:LoadNext()
    end
end
```

事件名到处理函数的映射使用哈希表实现 O(1) 分发。

---

## Camera Rig Integration

### Sequencer 驱动 CameraRig

Sequencer 可直接控制 CameraRig Component（见 `24-camera.md`）以创建复杂的相机运动。相机轨道不是简单地设置 Transform，而是驱动 Rig 的参数：

```
CameraRigBinding:
  rigEntity: Entity          // 带有 CameraRig Component 的 Entity
  rigType: RigType           // DollyTrack | CraneRig | Steadicam | Handheld

// DollyTrack Rig 参数
CameraTrack → DollyRigParams:
  trackPosition: float       // 在轨道上的位置 (0-1)
  dollySpeed: float          // 移动速度
  lookAtTarget: Entity       // 注视目标

// CraneRig 参数
CameraTrack → CraneRigParams:
  armLength: float           // 吊臂长度
  armAngle: float            // 吊臂角度
  rotationSpeed: float       // 旋转速度
  pedestalHeight: float      // 基座高度
```

### 相机抖动集成 (Camera Shake)

Sequencer 可通过 Event Track 触发相机抖动，也在 Camera Track 上直接支持抖动自动化：

```
CameraShakeSection:
  startTime: float
  endTime: float
  shakePattern: ResourceHandle<CameraShakePattern>  // 抖动配置文件
  intensity: FloatCurve                             // 抖动强度曲线（可随时间变化）
  blendIn: float
  blendOut: float
```

相机抖动在 Sequencer 中的特殊性在于它是叠加效果——基础相机运动（由 Rig 或 Transform 控制）加上抖动偏移。求值顺序为：

```
1. 求值基础相机 Transform（Rig + Track）
2. 求值抖动偏移量
3. 最终 Transform = 基础 * 抖动
```

### 景深自动化 (Depth of Field Automation)

Camera Track 支持关键帧化控制景深参数：

```
DoFKeyframe:
  time: float
  aperture: float            // 光圈 f-stop
  focalDistance: float       // 对焦距离（米）
  focalRegion: float         // 清晰区域深度（米）
  autoFocusTarget: Entity    // 自动对焦目标（可选，覆盖手动 focalDistance）
```

DOF 曲线与 Camera Track 关联，编辑器中的曲线视图提供视觉化的景深范围预览条。

### 相机剪切轨道 (Camera Cut Track)

Camera Cut Track 定义活跃渲染相机的切换点。它在概念上是一个特殊的 Camera Track，但没有混合——剪切是即时切换：

```
CameraCutTrack:
  cuts: CameraCut[]

CameraCut:
  time: float
  cameraEntity: Entity       // 切换到哪个相机
```

Cut Track 求值逻辑：
```
ActiveCamera = cuts[FindIndex(cuts, currentTime)].cameraEntity;
```

单帧内只存在一个活跃相机。如果有 Camera Cut Track，它的输出覆盖所有其他 Camera Track（高优先级）。

### 相机预览

在编辑器中，选中 Camera Cut Track 的某个 Section 后，Viewport 自动切换到该相机视角。用户可在 Split View（分屏）模式下同时看到：
- **左侧**: 当前选中相机的视角
- **右侧**: 场景总览（编辑器自由相机）

---

## 动画轨道详解

### 动画 Clip 重叠与混合

Animation Track 上的 Section 可以重叠。重叠区域使用混合权重在两个动画之间平滑过渡：

```
// 单 Animation Track 上的重叠混合
Animation Section A: [0s ———— 5s]  Clip "Walk"
Animation Section B:          [4s ———— 8s]  Clip "Run"
                          混合区域 [4s-5s]

// 混合求值
PoseAtTime(t) = Blend(
    EvaluateClip("Walk", t),
    EvaluateClip("Run", t),
    weight = (t - 4.0) / 1.0   // 线性过渡，或用缓动曲线
);
```

混合权重使用缓动曲线库中的曲线，默认 `EaseInOutCubic`。用户可在 Section 属性中单独设置混合曲线。

### 分层动画叠加

Animation Track 支持分层机制，类似 Animation Graph 的 Layer Blend：

```
Animation Track "FullBody" (Layer 0, 全骨骼):
  Section: "Walk" [0s - 5s]

Animation Track "UpperBody" (Layer 1, 上肢骨骼 Mask):
  Section: "Aim" [2s - 5s]

// 求值结果: 下肢用 Walk, 上肢用 Aim
FinalPose = BlendByBoneMask(WalkPose, AimPose, upperBodyMask);
```

层次由 Track 的 `layerIndex` 和 `boneMask` 属性控制：
```
AnimationTrack:
  layerIndex: int             // 层索引 (0 = 基础层)
  boneMask: BoneMask          // 受影响的骨骼集合
  blendMode: BlendMode        // Override | Additive
```

### 根运动提取 (Root Motion Extraction)

动画 Clip 中的根骨骼运动可在 Sequencer 中提取并应用到 Entity 的 Transform：

```
AnimationSection:
  rootMotionMode: RootMotionMode

RootMotionMode:
  None              // 忽略根运动，Entity 位置由 Transform Track 控制
  ApplyToEntity     // 根运动写入 Entity Transform
  ExtractToCurve    // 根运动烘焙为 Transform Track 关键帧（编辑用）
```

`ExtractToCurve` 模式在编辑时将根运动烘焙为可编辑的关键帧，烘焙后动画 Section 不再驱动 Transform。此模式用于"先让动画驱动运动，再微调曲线"的工作流。

烘焙算法：
```
void BakeRootMotion(AnimationSection& section, TransformTrack& targetTrack) {
    float step = 1.0f / targetTrack.frameRate;
    for (float t = section.startTime; t <= section.endTime; t += step) {
        Pose pose = EvaluateClip(section.clip, t);
        float3 rootDelta = ExtractRootDelta(pose);
        targetTrack.AddKeyframe(t, accumulatedRoot);
        accumulatedRoot += rootDelta;
    }
}
```

### 动画通知事件 (Animation Notify)

动画 Clip 中嵌入的通知在 Sequencer 播放期间正常触发：

```
// 通知传递链
Animation Clip → AnimationGraph → NotifyQueue → Sequencer Event System

// Sequencer 接收通知后的处理
OnAnimationNotify(notifyName, notifyTime, notifyPayload):
  1. 记录到 Sequencer 日志（编辑器用）
  2. 如果 Event Track 绑定了同名事件，触发对应 payload
  3. 转发给绑定的蓝图/Lua 脚本
```

编辑器时间轴上的 Animation Section 下方显示嵌入通知的标记（小菱形图标），表明该时间点将触发通知。

---

## Sequence Serialization

### 资产格式

Sequence 存储为独立的引擎资产文件，扩展名 `.ductseq`。内部使用自定义二进制格式，以人类可读的资产头加上二进制数据体组成：

```
.ductseq 文件结构:

┌──────────────────────────────────────┐
│  Header (ASCII, 512 bytes fixed)     │
│  ┌──────────────────────────────────┐│
│  │ magic: "DUCTSEQ" (8 bytes)       ││
│  │ version: uint32 (4 bytes)        ││
│  │ flags: uint32 (4 bytes)          ││
│  │ assetUUID: UUID (16 bytes)       ││
│  │ createdTimestamp: uint64         ││
│  │ modifiedTimestamp: uint64        ││
│  │ dataOffset: uint64               ││
│  │ dataSize: uint64                 ││
│  │ metadataSize: uint64             ││
│  │ crc32: uint32                    ││
│  │ reserved: 336 bytes              ││
│  └──────────────────────────────────┘│
├──────────────────────────────────────┤
│  Metadata Section (TOML, variable)   │
│  ┌──────────────────────────────────┐│
│  │ [asset]                          ││
│  │ name = "IntroSequence"           ││
│  │ description = "Opening cinematic"││
│  │                                  ││
│  │ [thumbnails]                     ││
│  │ ... (shot thumbnail base64)      ││
│  └──────────────────────────────────┘│
├──────────────────────────────────────┤
│  Binary Data Section (variable)      │
│  ┌──────────────────────────────────┐│
│  │ Sequence binary blob:            ││
│  │  - Bindings table                ││
│  │  - Tracks array                  ││
│  │  - Sections array                ││
│  │  - Keyframes (all curves)        ││
│  │  - Marker table                  ││
│  │  - Shot hierarchy                ││
│  └──────────────────────────────────┘│
└──────────────────────────────────────┘
```

### 设计理由：Header + Metadata + Binary 三层分离

| 层 | 格式 | 用途 |
|----|------|------|
| Header | 固定长度二进制 | 快速验证、版本检查、无需解析全文即可读取元信息 |
| Metadata | TOML | 人类可读的资产描述、缩略图等非性能关键数据 |
| Binary Data | 紧凑二进制 | 运行时热路径数据，零解析开销直接 mmap |

**选择二进制而非纯 TOML 的理由:**
- 复杂序列可能包含数千个关键帧，TOML 的解析开销不可忽略
- 二进制格式支持直接内存映射（mmap），大文件加载时零拷贝
- 曲线数据在二进制中的连续性对缓存友好
- Header 层提供快速验证和版本检查（无需解析整个文件）

**保留 Metadata TOML 层的理由:**
- 缩略图、作者、描述等元数据不需要二进制性能
- TOML 可手工编辑（调试/修复损坏资产）
- 版本控制友好（diff 可读）

### 序列化二进制格式详解

```
Binary Data Section Layout (小端序):

┌─ Bindings Table ─────────────────────┐
│ bindingCount: uint32                 │
│ for each binding:                    │
│   entityUUID: UUID (16 bytes)        │
│   componentTypeHash: uint64          │
│   propertyPathHash: uint64           │
│   propertyType: uint8                │
│   padding: 7 bytes                   │
├─ Tracks Array ───────────────────────┤
│ trackCount: uint32                   │
│ for each track:                      │
│   nameHash: uint64                   │
│   trackType: uint8                   │
│   bindingIndex: uint32               │
│   flags: uint8                       │
│   sectionCount: uint32               │
│   sectionIndices: uint32[]           │
├─ Sections Array ─────────────────────┤
│ sectionCount: uint32                 │
│ for each section:                    │
│   startTime: float                   │
│   endTime: float                     │
│   typeSpecificData: variant (union)  │
├─ Curve Data Block ───────────────────┤
│ totalKeyCount: uint32                │
│ for each curve:                      │
│   keyCount: uint32                   │
│   interpolationType: uint8           │
│   weightedTangents: uint8 (bool)     │
│   for each key:                      │
│     time: float                      │
│     value: T (4-16 bytes)            │
│     tangentIn: T (if cubic)          │
│     tangentOut: T (if cubic)         │
│     weightIn: float (if weighted)    │
│     weightOut: float (if weighted)   │
├─ Marker Table ───────────────────────┤
│ markerCount: uint32                  │
│ for each marker:                     │
│   time: float                        │
│   labelHash: uint64                  │
│   color: uint32                      │
│   markerType: uint8                  │
├─ Shot Hierarchy ─────────────────────┤
│ shotCount: uint32                    │
│ for each shot:                       │
│   nameHash: uint64                   │
│   startTime: float                   │
│   duration: float                    │
│   blendInDuration: float             │
│   blendOutDuration: float            │
│   easeCurveType: uint8               │
│   parentShotIndex: int32 (-1 = root) │
│   childTrackCount: uint32            │
│   childTrackIndices: uint32[]        │
└──────────────────────────────────────┘
```

### 版本化与迁移

Sequence 资产格式具有版本号。当格式发生不兼容变化时，资产加载器执行自动迁移：

```
当前格式版本: 1

版本历史:
  Version 1 (初始): 上述完整格式

未来迁移示例（Version 1 → 2 假设）:
  - 新增字段自动初始化为默认值
  - 重命名字段通过映射表转换
  - 废弃字段在迁移时删除，空间回收延迟到下一次保存
```

迁移逻辑：
```
Result<Sequence> LoadSequence(const Path& path) {
    auto header = ReadHeader(path);
    if (header.version < kCurrentVersion) {
        // 逐版本升级: v1 → v2 → v3 → ...
        auto data = ReadBinaryData(path);
        for (uint32_t v = header.version; v < kCurrentVersion; ++v) {
            data = MigrateSequence(data, v, v + 1);
        }
        header.version = kCurrentVersion;  // 不写回磁盘，留在内存
    }
    return Deserialize(header, data);
}
```

### 资产依赖

Sequence 引用外部资产（AnimationClips、AudioClips、关联 Entity 等），这些依赖以 UUID 形式存储。加载 Sequence 时，依赖异步解析：

```
Sequence Dependencies:
  ├─ AnimationClip UUIDs (AnimationSection)
  ├─ AudioClip UUIDs (AudioSection)
  ├─ CameraShakePattern UUIDs (CameraShakeSection)
  ├─ Material UUIDs (MaterialTrack)
  └─ Entity UUIDs (Bindings)

加载流程:
  1. 解析 .ductseq → 提取所有 UUID 依赖
  2. 向 AssetManager 发起批量异步加载请求
  3. 依赖加载完成后，Sequence 进入 Ready 状态
  4. 未就绪的依赖不阻塞播放——对应轨道静默跳过，依赖就绪后自动激活
```

### 增量保存

编辑器中的修改仅写入差异部分而非完整重写资产。通过维护"上次保存的快照"实现：

```
// 脏数据追踪
struct SequenceDirtyState {
    std::unordered_set<uint32_t> dirtyTrackIndices;
    std::unordered_set<uint32_t> dirtySectionIndices;
    std::unordered_set<uint64_t> dirtyKeyHashes;
    bool bindingsDirty;
    bool markersDirty;
    bool shotsDirty;
    bool metadataDirty;
};

// Ctrl+S 时仅写回脏数据
SaveSequence(path, sequence, dirtyState);
```

此机制对用户透明——从用户角度看只是"保存"，但从实现角度避免了大型序列的全量序列化开销。

---

## 运行时

### Sequence Player

```
Component SequencePlayer:
  sequence: ResourceHandle<Sequence>
  state: Stopped | Playing | Paused
  currentTime: float
  playbackSpeed: float (默认 1.0, 可倒放 -1.0)
  loop: bool
  autoPlay: bool
```

每帧 System "UpdateSequences" 推进 `currentTime` 并应用当前时间的轨道值。

### 执行模型

```
每帧:
  对所有 Playing 的 SequencePlayer:
    1. currentTime += deltaTime * playbackSpeed
    2. 遍历所有 Track:
       a. 找到 currentTime 所在的 Section
       b. 插值 Keyframe 获取当前值
       c. 应用: 写 ECS Component / 设置相机 / 播放音频 / 触发事件
    3. 如果 currentTime >= duration:
       if loop: currentTime = 0
       else: state = Stopped → 触发 OnFinished 事件
```

### 混合

多个 SequencePlayer 可并行（如：一个控制过场，一个控制 UI 动画），通过 Layer 和 Weight 控制优先级。

### 求值系统 (Evaluation System)

`UpdateSequences` 系统在帧的特定阶段执行，确保求值顺序正确：

```
帧内 Sequencer 求值阶段:
  PrePhysics 阶段:
    - Sequencer 求值 Transform Track → 更新 ECS Transform
    - 物理系统使用更新后的 Transform 做碰撞检测

  PostPhysics 阶段:
    - Sequencer 求值 Camera Track → 更新活跃相机
    - Sequencer 求值 Animation Track → 推进动画状态
    - Sequencer 求值 Material Track → 更新材质参数

  PostRender 阶段:
    - Sequencer 求值 Audio Track → 提交音频命令
    - Sequencer 求值 Event Track → 收集并分发事件
```

阶段分离确保物理和渲染使用一致的 Sequencer 输出。

---

## Sequence 编辑流程

```
1. 创建 Sequence 资源
2. 拖入 Entity (Actor) 到 Sequencer → 自动创建 Binding
3. 添加 Track → 添加 Section → 设置 Keyframe
4. 在 Viewport 中直接操作对象 → 自动记录到当前时间
5. 播放预览 → 调整
6. 保存 Sequence 资源
7. 在蓝图/脚本中: Sequencer.Play("IntroSequence")
```

---

## Sub-Sequence（嵌套）

一个 Sequence 可以包含另一个 Sequence 作为轨道：

```
MainSequence (0-10s):
  ├─ Camera Track
  ├─ Audio Track
  └─ SubSequence Track "Intro_Explosion" (2s-4s):
      └─ Transform Track (多个 Entity)
      └─ VFX Track (粒子特效)
```

支持复用、组合。

### Sub-Sequence 求值细节

Sub-Sequence Track 求值时，子序列的时间被映射到父序列的时间域：

```
// 时间重映射
float SubSequenceLocalTime(float parentTime, const SubSequenceSection& section) {
    float localT = (parentTime - section.startTime) * section.playbackSpeed;
    // Clamp to sub-sequence duration
    return clamp(localT, 0.0f, section.subSequence->duration);
}

// 子序列可能以不同速度播放
SubSequenceSection:
  subSequence: ResourceHandle<Sequence>
  startTime: float
  playbackSpeed: float       // 独立播放速度
  numLoops: int              // 循环播放次数 (-1 = 无限)
```

### Sub-Sequence 中的绑定重定向

子序列中的 Binding 引用相对于主序列解析。子序列内的 Entity 绑定可使用两种策略：

- **Inherit (默认)**: 使用父序列的绑定上下文——如果父序列中 "Hero" 绑定到 Entity A，子序列中的 "Hero" 也解析到 Entity A
- **Override**: 子序列明确指定自己的绑定映射，允许同一个子序列在主序列的不同位置绑定到不同 Entity

```
SubSequenceTrack "Intro_Explosion":
  subSequence: "GenericExplosion"  // 通用爆炸子序列
  bindingOverrides:
    "Source" → Entity_ExplosionBarrel_A   // 第一次使用
    "Target" → Entity_Door

// 另一个位置复用
SubSequenceTrack "Final_Explosion":
  subSequence: "GenericExplosion"  // 同一个资产
  bindingOverrides:
    "Source" → Entity_ExplosionBarrel_B   // 不同绑定
    "Target" → Entity_Boss
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 基于时间轴而非录制式 | 精准控制，非破坏性编辑 |
| Keyframe + 曲线 | 标准动画范式，美术/TA 熟悉 |
| ECS 驱动（通过 Component 控制） | 与引擎其他系统统一，序列化一致 |
| Sub-Sequence 嵌套 | 模块化复用，复杂过场可组合 |
| Section 模型 | 比纯 Keyframe 更适合离散资源（音频/动画） |
| Hermite 存储 + Bezier 编辑 | 运行时性能与编辑器直观性的最佳平衡 |
| 二进制数据 + TOML 元数据混合格式 | 大文件性能与小数据可读性兼顾 |
| Auto-Key 检测而非自动提交 | 给美术完全的 Keyframe 控制权 |
| 增量求值 + 脏标记 | 静止帧零开销，复杂序列不浪费 CPU |
| Weighted Tangents 可选 | 默认不启用（避免性能开销），高级用户可按需开启 |

---

## 后续扩展

- **录制模式**：在编辑器 Viewport 中直接操作→自动创建 Keyframe
- **轨道约束**：LookAt Constraint、Parent Constraint
- **镜头语言工具**：自动生成对话场景（正反打、过肩）
- **虚拟摄影机**：游戏手柄控制相机录制
- **Audio Waveform**：在 Audio Track 上叠加音频波形显示，辅助音频对齐
- **Sequence Diff**：版本间 Sequence 差异对比工具
- **Crowd Track**：群体动画轨道，驱动多个 Entity 的 AI 行为

---

## 被依赖

- `11-editor.md` — Sequencer Editor 面板由编辑器框架承载
- `21-blueprint.md` — 蓝图触发 Sequence 播放 / 接收 Event Track 事件
