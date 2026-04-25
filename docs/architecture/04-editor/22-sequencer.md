# L11: Sequencer (Cinematic & Timeline)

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

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 基于时间轴而非录制式 | 精准控制，非破坏性编辑 |
| Keyframe + 曲线 | 标准动画范式，美术/TA 熟悉 |
| ECS 驱动（通过 Component 控制） | 与引擎其他系统统一，序列化一致 |
| Sub-Sequence 嵌套 | 模块化复用，复杂过场可组合 |
| Section 模型 | 比纯 Keyframe 更适合离散资源（音频/动画） |

---

## 后续扩展

- **录制模式**：在编辑器 Viewport 中直接操作→自动创建 Keyframe
- **轨道约束**：LookAt Constraint、Parent Constraint
- **镜头语言工具**：自动生成对话场景（正反打、过肩）
- **虚拟摄影机**：游戏手柄控制相机录制

---

## 被依赖

- `11-editor.md` — Sequencer Editor 面板
- `21-blueprint.md` — 蓝图触发 Sequence / 接收 Event Track 事件
- `24-camera.md` — 过场相机控制
