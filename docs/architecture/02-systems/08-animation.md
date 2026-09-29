---
id: animation
layer: 6
title: Animation
status: planned
group: runtime
cmake_targets: []
depends_on: [ecs, rendering-rhi, resource]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: implements
---

# L6: Animation

## 职责

提供骨骼动画系统：动画数据存储、播放控制、混合过渡，以及 GPU 蒙皮。此外还包括动画压缩、反向运动学（IK）、动画重定向、Root Motion 提取、动画事件/通知、叠加动画、动画 LOD、动画流式加载等完整动画管线。

动画系统是角色表现的核心——它不只是一个"播放 Clip"的简单系统，而是一个包含状态机管理、多层混合、程序化后处理、运行时资源调度在内的完整子系统。

## 依赖

- `04-ecs.md` — 动画相关 Component 和 System
- `03a-rendering-rhi.md` — GPU 蒙皮 Compute Shader（输出的蒙皮顶点 Buffer 由 SceneRenderer 通过 RHI 读取；Animation 不直接依赖 SceneRenderer）
- `06-resource.md` — 动画 Clip / Skeleton 作为资源加载
- `05-scene-world.md` — 动画驱动 Transform（可选，仅当骨骼驱动场景物体）

---

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **骨骼动画数据与逻辑分离** | Clip 是纯数据，Skeleton 是纯结构，Animator 是纯状态；不存在相互耦合 |
| **Compute Shader 蒙皮** | 一次计算，多 Pass 复用（Shadow / Z-Prepass / GBuffer），且不受 VS uniform 数量限制 |
| **状态机驱动播放** | 不直接 "Play clip"，而是通过 Graph 参数驱动状态转换和混合 |
| **压缩内建** | 动画数据在导入时即压缩存储，运行时直接使用压缩格式，不保留未压缩副本 |
| **层次化混合** | 支持多层叠加：基础运动层 → 覆盖层（叠加动画）→ IK 后处理 → 物理 Ragdoll 覆盖 |
| **ECS 天然集成** | 动画状态和骨骼姿态是普通 ECS Component，可被任意 System 查询和修改 |
| **骨骼无关的 Clip** | Clip 通过骨骼名称匹配 Skeleton，同一 Clip 可用于不同 Skeleton（需共享骨骼命名） |

---

## 模块划分

### 1. Skeleton

Skeleton 定义角色的骨骼层级结构，是动画数据映射的"坐标系"。它本身不包含动画——只定义骨骼名称、父子关系和初始绑定姿态。

```
Skeleton:
  bones: Bone[]
  rootBoneIndex: uint32
  bindPoseMatrices: float4x4[]   // 绑定姿态下的模型空间矩阵（用于导入验证）

Bone:
  name: string
  parentIndex: int32 (-1 = root)
  inverseBindMatrix: float4x4   // 模型空间 → 骨骼空间
  bindPoseLocal: Transform       // 绑定姿态下的局部 Transform（SRT）
```

**Skeleton 是资源**：多个模型可以共享同一骨架（前提骨骼结构一致）。

**骨骼索引与名称**：骨骼在 Skeleton 中的索引是固定的，动画 Clip 通过骨骼名称匹配索引。骨骼名称是唯一的，不允许重复。

**骨骼层级约束**：
- 每根骨骼最多一个父骨骼（树结构，非 DAG）
- 骨骼数量上限：256（GPU 蒙皮 uniform 友好，可通过 CVar 调整）
- 根骨骼只能有一个（rootBoneIndex 指向唯一根）

**运行时骨骼数据**（区别于资源 Skeleton）：

```
RuntimeBoneState（每帧计算，非组件——由 System 内部维护）:
  localTransform: Transform       // 从动画采样得到的局部 SRT
  globalTransform: float4x4       // 累积到模型空间的变换
  skinningMatrix: float4x4        // globalTransform * inverseBindMatrix（上传 GPU）
```

---

### 2. Animation Clip

动画 Clip 是一个时间序列——定义每个骨骼在采样时刻的局部变换。Clip 通过骨骼名称匹配 Skeleton，因此同一 Clip 可用于骨骼命名相同的不同 Skeleton。

```
AnimationClip:
  name: string
  duration: float               // 秒
  fps: float                    // 采样帧率（如 30fps）
  tracks: BoneTrack[]
  rootMotionTrack: RootMotionTrack?  // 可选：根骨骼运动轨迹
  events: AnimEvent[]           // 时间戳事件
  curves: AnimCurve[]           // 浮点曲线

BoneTrack:
  boneName: string
  translations: (time, float3)[]
  rotations: (time, quat)[]
  scales: (time, float3)[]
```

**关键帧 vs 采样帧**：Clip 使用关键帧存储——只在变换发生变化的时刻记录数据。两个关键帧之间的帧通过插值得到（平移 lerp，旋转 slerp，缩放 lerp）。

**循环动画**：标记 `looping` 的 Clip 在 duration 处自动回到 0，且循环过渡点保证 C0 连续（位置匹配）或 C1 连续（速度匹配，可选）。

**采样规则**：
```
// 给定播放时间 t（秒），获取骨骼的局部 Transform
SampledTransform = Interpolate(keyframe[i], keyframe[i+1], (t - t_i) / (t_{i+1} - t_i))

// 插值函数
translation: lerp(a, b, alpha)
rotation:    slerp(a, b, alpha)     // 最短路径球面线性插值
scale:       lerp(a, b, alpha)
```

---

### 3. Animation Compression

动画数据是运行时内存占用的主要来源之一。一个包含 100 根骨骼、60 个动画、每个 2 秒的角色，未压缩数据可达 15-30 MB。压缩是必需的。

#### 压缩策略层次

动画压缩采用分层策略，从无损到有损，逐级压缩：

```
Level 0: 原始数据（导入时存在，构建后丢弃）
    ↓
Level 1: 常数轨道检测（无损）
    ↓
Level 2: 线性关键帧剔除（有损，误差可控）
    ↓
Level 3: 分量量化（有损）
    ↓
Level 4: 可变比特率分配（有损，全局优化）
```

#### Level 1: 常数轨道检测

如果某骨骼的某分量（如左手食指的缩放）在所有关键帧中值恒定（浮点容差 1e-6），则整个轨道替换为单个常数值。这是无损优化——大量骨骼（尤其是末端骨骼）的 Scale 恒为 (1,1,1)。

```
Constant Track 存储:
  translations: Constant(float3)       // 1 × 12 bytes
  rotations:    Constant(quat)         // 1 × 16 bytes
  scales:       Constant(float3)       // 1 × 12 bytes
```

#### Level 2: 线性关键帧剔除

对于非常量轨道，检查每个内部关键帧是否可以被前后关键帧的线性插值近似。若插值误差小于设定阈值，移除该关键帧。

```
// 对关键帧 k_i，计算线性插值近似误差
predicted = lerp(k_{i-1}.value, k_{i+1}.value, (t_i - t_{i-1}) / (t_{i+1} - t_{i-1}))
error = distance(k_i.value, predicted)

if error < threshold:
    remove(k_i)   // 剔除该关键帧
```

**误差阈值**（可通过 CVar 配置）：

| 轨道类型 | 默认阈值 | 说明 |
|---------|---------|------|
| Translation | 0.5mm | 1mm 以内的位置误差人眼不可见 |
| Rotation | 0.001 rad (≈0.057°) | 极小角度误差不可感知 |
| Scale | 0.001 | 缩放通常恒定，少量非恒定变化极小 |

**关键帧保留策略**：
- 首尾关键帧永不剔除（保证 Clip 时间边界正确）
- 极大值/极小值关键帧提高剔除阈值（峰值保留）
- 循环动画的最后一个关键帧需与第一帧匹配（C0 连续保证）

#### Level 3: 分量量化

##### 平移（Translation）

- 计算轨道的 AABB（每轴 min/max）
- 将每分量量化到 16-bit 无符号整数：`v_uint16 = (v_float - min) / (max - min) * 65535`
- 存储：min(float3, 12B) + max(float3, 12B) + 每帧 6B (3×uint16)
- 未压缩：12B/帧 → 压缩：~6B/帧 + 常量 24B 开销

##### 旋转（Rotation）

使用 **最小三分量四元数**（Smallest-3 Quaternion）编码：

```
// 标准四元数 (x, y, z, w) = 16 字节
// 最小三分量编码 → 6 字节

编码:
  1. 找到绝对值最大的分量 dropIndex（0-3，用 2 bits 存储）
  2. 若该分量为负，其余三分量取反（保证最大分量始终为正）
  3. 丢弃最大分量，存储其余三分量
  4. 每分量量化到 uint16（16-bit 定点）：6 字节总计 + 2 bits dropIndex
  5. 运行时用 x²+y²+z²+w²=1 恢复被丢弃的分量

解码:
  dropped = sqrt(1.0 - (x² + y² + z²))
  // 按 dropIndex 插入到正确位置
```

| 编码方式 | 每旋转大小 | 压缩比 |
|---------|-----------|--------|
| 原始 float4 | 16 字节 | 1:1 |
| 最小三分量 float | 12 字节 | 1.33:1 |
| 最小三分量 uint16 | 6.25 字节（含 dropIndex） | 2.56:1 |
| 最小三分量 uint12 | ~5 字节 | 3.2:1 |

默认使用 uint16 编码（6.25 字节/旋转），提供接近无损的视觉质量。

##### 缩放（Scale）

- 绝大多数骨骼的 Scale 恒定，已由 Level 1 检测覆盖
- 非常量 Scale 使用 FP16：3 × uint16 = 6 字节/帧（对比原始 12 字节）

#### Level 4: 可变比特率分配

不同骨骼对视觉质量的影响不同。根部骨骼（如 Spine）的压缩误差会累积影响所有子骨骼，末端骨骼（如 FingerTip）的误差仅影响自身。

```
骨骼重要性权重:
  Root/Pelvis/Spine:   权重 1.0（每级误差都累积）
  UpperArm/UpperLeg:   权重 0.7
  LowerArm/LowerLeg:   权重 0.5
  Hand/Foot:           权重 0.3
  Finger/Toe:          权重 0.15
  Accessory (披风等):  权重 0.05
```

高权重骨骼使用更低的压缩阈值（或更高量化精度），低权重骨骼可大幅压缩。

#### 压缩比目标

| 场景 | 目标压缩比 | 适用 |
|------|-----------|------|
| PC/Console | 10:1 ~ 15:1 | 默认目标 |
| 移动端 | 15:1 ~ 25:1 | 内存受限时 |
| 过场动画 | 5:1 ~ 8:1 | 高质量要求 |

#### 运行时存储格式

压缩后的动画数据在运行时以紧凑数组存储，直接可用于采样：

```
CompressedBoneTrack:
  translationTrack: ConstantTrack | KeyframeTrack<uint16x3>
  rotationTrack:    ConstantTrack | KeyframeTrack<Smallest3Quat>
  scaleTrack:       ConstantTrack | KeyframeTrack<fp16x3>

KeyframeTrack<T>:
  times: float[]              // 关键帧时间点（float32，精度足够）
  values: T[]                 // 压缩值数组
  rangeMin: float3?           // 仅 Translation：量化范围
  rangeMax: float3?
```

---

### 4. Animation Graph / State Machine

Animation Graph 是动画播放的"大脑"——它定义角色有哪些动画状态、状态之间如何过渡、过渡由哪些参数控制。

```
AnimationGraph = 资产

AnimationGraph:
  states: AnimState[]
  transitions: AnimTransition[]
  parameters: AnimParam[]
  defaultState: string          // 初始状态
  subGraphs: AnimationGraph[]   // 嵌套子状态机

AnimState:
  name: string
  type: Clip | BlendTree | StateMachine (嵌套)
  clip: ResourceHandle<AnimationClip>   // type=Clip 时
  blendTree: BlendTreeDef              // type=BlendTree 时
  subMachine: ResourceHandle<AnimationGraph>  // type=StateMachine 时
  playbackSpeed: float
  looping: bool
  layerWeight: float = 1.0              // 该状态在当前层的权重

AnimTransition:
  from: string
  to: string
  conditions: TransitionCondition[]
  blendDuration: float          // 过渡混合时间（秒）
  blendCurve: BlendCurve        // 过渡曲线（Linear / EaseIn / EaseOut / EaseInOut）
  exitTime: float?              // 可选：指定退出时间（在该状态下至少播放到此时间才能过渡）
  interruptionSource: InterruptionRule = None
  priority: int = 0             // 多个 Transition 同时满足时的优先级

TransitionCondition:
  paramName: string
  op: Equals | NotEquals | Greater | Less | GreaterOrEqual | LessOrEqual
  value: float | bool | int
  threshold: float = 0.0        // 用于浮点数比较的抗抖阈值

AnimParam:
  name: string
  type: Float | Bool | Int | Trigger
  defaultValue: variant
```

#### 参数类型详解

| 参数类型 | 说明 | 典型用途 |
|---------|------|----------|
| `Float` | 连续浮点值 | Speed, Direction, AimPitch |
| `Bool` | 布尔值 | IsGrounded, HasWeapon, IsCrouching |
| `Int` | 整数值 | WeaponType, ComboCount, LaneIndex |
| `Trigger` | 单帧触发（自动 reset） | Jump, Attack, HitReaction |

**Trigger 参数的特殊行为**：Trigger 在 System 检测到为 true 时触发 Transition，随后在本帧末自动重置为 false。这确保了 "按下跳跃键" 这种瞬时动作能正确驱动状态机，而不会在下一帧再次触发过渡。

#### 过渡打断（Transition Interruption）

高优先级过渡可以打断正在进行的过渡，避免动画系统的"迟钝感"：

```
InterruptionRule:
  None              // 不可打断（默认）
  CanInterrupt       // 可以打断当前过渡（从 from 状态强制切出）
  InterruptAtTime    // 仅在当前过渡进行到指定时间后允许打断

// 示例场景
Idle → Walk:       blendDuration=0.2, interruptionSource=None
Walk → Sprint:     blendDuration=0.15, interruptionSource=CanInterrupt
// 如果 Walk→Sprint 过渡中检测到 Idle 条件，Sprint 过渡可被直接打断
```

**打断规则**：
1. 当多个 Transition 同时满足条件时，按 priority 排序，priority 最高的优先
2. priority 相同时，CanInterrupt 的 Transition 优先于 None
3. 被中断的过渡：当前混合状态作为新的"from"，以当前 blendDuration 剩余时间为新过渡时长

#### 子状态机（Sub-State Machine）

状态机的 `type: StateMachine` 允许在一个状态内嵌套完整的子状态机——实现层次化的动画逻辑组织：

```
例：角色运动图
  Locomotion (StateMachine):
    states:
      Idle → Walk → Run → Sprint
    transitions:
      Idle ↔ Walk ↔ Run ↔ Sprint（按 Speed 参数）
    parameters: [Speed(float), Direction(float)]

  主图:
    states:
      - Locomotion (嵌套)
      - Jump
      - Fall
      - Land
    transitions:
      Locomotion → Jump (IsGrounded=false 且 JumpTrigger)
      Jump → Fall (velocity.y < 0)
      Fall → Land (IsGrounded=true)
```

子状态机对父图是透明的——父图只看到子状态机当前活跃的叶子状态名称（如 "Locomotion.Run"）。

---

### 5. Blend Space

Blend Space 是多维参数驱动的动画混合——比简单的状态过渡更细腻，适合连续参数驱动的运动。

#### 1D Blend Space

按单一参数（如 Speed）在一维轴上排列动画：

```
1D Blend Space "MoveSpeed":
  axis: Speed (0.0 ~ 10.0)
  clips:
    - { name: "Idle",  position: 0.0 }      // Speed=0
    - { name: "Walk",  position: 4.0 }      // Speed=4
    - { name: "Run",   position: 7.0 }      // Speed=7
    - { name: "Sprint", position: 10.0 }    // Speed=10

采样:
  输入 Speed = 5.5
  → 在 Walk(4.0) 和 Run(7.0) 之间插值
  → alpha = (5.5 - 4.0) / (7.0 - 4.0) = 0.5
  → result = Blend(Walk, Run, 0.5)
```

**阈值区间（Threshold Range）**：每个 Clip 可定义覆盖区间而非单点位置，使采样更平滑：

```
clips:
  - { name: "Idle",  threshold: [0.0, 0.5] }
  - { name: "Walk",  threshold: [0.5, 5.0] }
  - { name: "Run",   threshold: [5.0, 8.0] }
  - { name: "Sprint", threshold: [8.0, 10.0] }
```

#### 2D Blend Space

按两个参数（如 Speed + Direction）在二维平面上排列动画：

```
2D Blend Space "Movement":
  axes: { x: Direction (-180° ~ 180°), y: Speed (0 ~ 10) }
  clips:
    - { name: "Idle",        pos: (0, 0) }
    - { name: "Walk_Forward", pos: (0, 4) }
    - { name: "Walk_Left",   pos: (-90, 4) }
    - { name: "Walk_Right",  pos: (90, 4) }
    - { name: "Walk_Back",   pos: (180, 4) }
    - { name: "Run_Forward", pos: (0, 7) }
    - { name: "Run_Left",    pos: (-90, 7) }
    - { name: "Run_Right",   pos: (90, 7) }
    - ...（共 9-16 个方向 × 2-3 个速度 = 18-48 个 Clip）

采样:
  输入 (Direction=30°, Speed=5.5)
  → 三角剖分（Delaunay Triangulation）确定围绕该点的三个最近 Clip
  → 按重心坐标（barycentric）混合三个 Clip
```

**三角剖分混合**：2D Blend Space 使用 Delaunay 三角剖分将 Clip 采样点连成三角形网格。运行时输入参数落在一个三角形内，用重心坐标决定三个顶点 Clip 的混合权重。三角剖分在资产构建时完成，运行时只需查三角形+算重心坐标——O(log n) 查询。

**两种 2D 采样模式**：

| 模式 | 说明 | 适用 |
|------|------|------|
| `SimpleQuadrant` | 手工指定 4 个边界 Clip，按双线性插值 | 简单四方向移动（上/下/左/右） |
| `Triangulated` | 自动 Delaunay 三角剖分 | 复杂多方向移动（8 向或更多） |

---

### 6. Animation Notifies & Curves

#### 动画通知（Notifies）

动画通知是嵌入在 Clip 时间轴上的标记点，用于在特定时间触发游戏逻辑（而无需在脚本中硬编码时间）。

```
AnimNotify:
  time: float                     // 触发时间（秒）
  type: Sound | Particle | Damage | Footstep | Custom
  payload: string                 // 类型相关的数据

// 示例
{ time: 0.3,  type: Sound,    payload: "footstep_concrete_left" }
{ time: 0.55, type: Sound,    payload: "footstep_concrete_right" }
{ time: 1.2,  type: Damage,   payload: "damage_window_open" }
{ time: 1.5,  type: Damage,   payload: "damage_window_close" }
{ time: 1.8,  type: Particle, payload: "slash_vfx_01" }
```

**事件类型定义**：

| 类型 | Payload 含义 | 触发行为 |
|------|-------------|----------|
| `Sound` | 音频事件名 | 调用 Audio System 播放对应音效 |
| `Particle` | VFX 资源路径 | 在骨骼挂点生成粒子效果 |
| `Damage` | 伤害窗口状态 | 通知战斗系统开启/关闭伤害判定 |
| `Footstep` | 地面材质标记 | 触发脚步声 + 地面粒子 |
| `Custom` | 任意字符串 | 通过回调分发到脚本层自定义处理 |

**通知触发机制**：

```
EvaluateAnimGraph 中的通知检测:
  1. 每帧推进 stateTime
  2. 检查当前帧的时间区间 [prevTime, currentTime] 是否跨越了任何 Notify 的时间点
  3. 若跨越（包括 stateTime 回绕到 0 的循环情况），触发通知
  4. 通知放入 AnimNotifyEvent 队列，交由 AnimEventDispatcher 分发

  // 循环动画特殊处理
  if looping && prevTime > currentTime:
      // 处理循环回绕，检查 [prevTime, duration] 和 [0, currentTime] 两段
      CheckRange(prevTime, duration)
      CheckRange(0, currentTime)
```

**通知监听**：

```
AnimationEventDispatcher:
  RegisterListener(notifyType: AnimNotifyType, callback: (AnimNotifyEvent) → void)
  UnregisterListener(notifyType, callbackId)
  DispatchEvents()  // 每帧在 EvaluateAnimGraph 后调用
```

#### 动画曲线（AnimCurve）

动画曲线是嵌入在 Clip 中的浮点曲线，随时间连续变化。与 Notify 不同，曲线不触发事件而是提供连续值——用于驱动 Material 参数、混合权重等。

```
AnimCurve:
  name: string                    // 曲线名称（如 "Wrinkle_Anger", "BlendWeight_Aim"）
  keyframes: (time, float)[]      // 关键帧（线性或 Catmull-Rom 插值）
  interpolation: Linear | Cubic   // 插值方式

// 常见用途
"Material_Wrinkle"     → 驱动面部表情材质参数（皱纹强度）
"BlendWeight_UpperBody" → 控制上半身叠加动画的混合权重
"Material_Dissolve"    → 驱动溶解特效的 Shader 参数
"Physics_GravityScale" → 驱动布料/头发物理参数
```

**曲线采样**：

```
// 在 EvaluateAnimGraph 中，采样当前时间的所有曲线值
for each curve in currentClip.curves:
    float value = SampleCurve(curve, stateTime)
    Animator.curveValues[curve.name] = value
```

曲线值写入 Animator Component 的 `curveValues` map，供其他 System（Rendering、VFX、Physics）在帧内读取。

---

### 7. Animation Events / Markers

区别于 Notify（动画师嵌入的固定事件），Animation Events 是运行时动态标记点，用于脚本和游戏逻辑：

```
// 运行时标记
Animator.MarkEvent("HitReact_End")    // 脚本调用，在当前位置标记
Animator.QueryEvent("HitReact_End")   // 查询事件是否在当前帧被触发

// 事件记录
Animator:
  pendingEvents: AnimEvent[]          // 本帧待处理事件
  eventHistory: CircularBuffer<AnimEvent>  // 最近 N 个事件（调试用）
```

**运行时事件的典型用途**：
- 脚本通过 Mark/Query 实现 Combo 窗口判定（"该帧是否在攻击动画的 0.3-0.6 秒之间？"）
- 网络同步时标记关键帧（Remote Player 需要知道攻击何时生效）
- 过场动画中标记摄像机切换点

---

### 8. Additive Animation

叠加动画（Additive Animation）对基础动画做"差值叠加"——用于在不破坏基础动画的前提下添加细节动作。典型场景：呼吸起伏、受伤倾斜、瞄准偏移、疲劳状态等。

#### 叠加动画的数学

叠加动画存储的不是绝对 Transform，而是相对于参考姿态（Reference Pose / Base Pose）的差值：

```
// 导入时生成叠加 Clip
AdditiveClip = Clip_A - ReferencePose

// 对于每骨骼每关键帧：
additiveTranslation = clipTranslation - refPoseTranslation
additiveRotation    = refPoseRotation⁻¹ * clipRotation    // 旋转差值
additiveScale       = clipScale / refPoseScale            // 缩放差值
```

**叠加混合公式**：

```
// 将叠加动画应用到基础姿态
resultTranslation = baseTranslation + (additiveTranslation * weight)
resultRotation    = slerp(identity, additiveRotation, weight) * baseRotation
resultScale       = baseScale * lerp(1.0, additiveScale, weight)

// weight = 0: 仅基础姿态
// weight = 1: 基础姿态 + 完整叠加差值
```

**为什么旋转用 slerp 而非直接乘**：直接乘以叠加旋转差值在 weight=0 时得到 baseRotation，weight=1 时得到 clipRotation。但 weight 在 0~1 之间时，slrep 提供自然的过渡——避免直接乘法在 weight 不精确时产生的累积误差。

#### 叠加动画层

Animator 支持多层叠加，按顺序从上到下混合：

```
Animator 混合层:
  Layer 0: 基础运动层 (Base: Idle/Walk/Run, 权重固定 1.0)
  Layer 1: 上半身叠加 (Additive: AimOffset, 权重 = AimWeight)
  Layer 2: 呼吸叠加 (Additive: Breathing, 权重 = 1.0)
  Layer 3: 受伤叠加 (Additive: InjuryLean, 权重 = HealthRatio)

混合顺序:
  result = Layer0
  result = AdditiveBlend(result, Layer1, Layer1.weight)
  result = AdditiveBlend(result, Layer2, Layer2.weight)
  result = AdditiveBlend(result, Layer3, Layer3.weight)
```

**骨骼掩码（Bone Mask）**：叠加动画通常只影响部分骨骼。例如瞄准偏移只影响上半身（Spine → Head），不影响下半身。

```
BoneMask:
  mask: bitset<256>           // 每骨骼 1 bit，1 = 受影响
  weightPerBone: float[256]?  // 可选：每骨骼独立权重

// 瞄准叠加只用上半身骨骼
AimMask: Spine, Spine1, Spine2, Neck, Head, LeftShoulder, LeftArm, ..., RightHand
// 下半身骨骼（Hips, LeftLeg, RightLeg 等）mask bit = 0
```

#### 叠加动画生成

叠加 Clip 的生成方式：

| 方式 | 说明 |
|------|------|
| **离线差值** | 导入时，将原始动画减去参考姿态，存储差值。运行时直接使用 |
| **运行时差值** | 存储完整动画，运行时减去当前 Clip 的参考帧。开销较大 |
| **Frame 0 参考** | 以 Clip 的第 0 帧作为参考姿态（最常见方式） |

默认使用离线差值方式——压缩后的差值数据更小（差值通常接近零，量化后占用更少比特）。

---

### 9. IK System — Inverse Kinematics

IK（反向运动学）根据末端效应器（End Effector）的目标位置反向求解关节链中各骨骼的旋转。动画系统先通过 FK（正向运动学）采样 Clip 得到基础姿态，再对指定骨骼链施加 IK 修正。

#### IK 在管线中的位置

```
EvaluateAnimGraph (FK 采样) → Additive Layers → IK Solver → ComputeSkinnedMatrices
                                                ↑
                                          IK 在 FK 之后、蒙皮之前执行
```

#### CCD (Cyclic Coordinate Descent)

CCD 是迭代式 IK 算法——从末端向根部逐关节旋转，使末端向目标靠近：

```
CCD 算法（单次迭代）:
  for bone in chain (从末端到根):
      // 计算当前末端位置和根关节到末端/目标的向量
      endPos = chain.endEffector.worldPosition
      jointPos = bone.worldPosition
      toEnd = normalize(endPos - jointPos)
      toTarget = normalize(target - jointPos)

      // 计算使 toEnd 转向 toTarget 的旋转
      correction = RotationFromTo(toEnd, toTarget)

      // 在角度限制内应用旋转
      bone.localRotation = ClampRotation(bone.localRotation * correction, bone.limits)

      // 更新链下所有骨骼的世界变换
      UpdateChain(bone)
```

**CCD 特点**：
- 计算简单，每关节仅需一个 from-to 旋转
- 收敛速度中等——末端关节贡献最大，根部关节贡献小
- 易产生"肘部内弯"不自然姿态（缺乏对中间关节朝向的控制）
- 适合：单目标末端定位（手部够取物体、脚部触地）

#### FABRIK (Forward And Backward Reaching Inverse Kinematics)

FABRIK 是全链迭代算法，通过正向+反向两次遍历更新所有关节位置，姿态更自然：

```
FABRIK 算法（单次迭代）:
  // Backward Pass——从末端向根部
  chain[end].position = target  // 末端拉到目标位置
  for i = end-1 down to 0:
      dir = normalize(chain[i].position - chain[i+1].position)
      chain[i].position = chain[i+1].position + dir * boneLength[i]

  // Forward Pass——从根部向末端
  chain[0].position = rootJoint.position  // 根关节回到原位
  for i = 0 to end-1:
      dir = normalize(chain[i+1].position - chain[i].position)
      chain[i+1].position = chain[i].position + dir * boneLength[i]

  // 从新位置反推关节旋转
  for i = 0 to end:
      bone.localRotation = RotationFromDirection(boneDirection_new, boneDirection_rest)
```

**FABRIK 特点**：
- 收敛速度快（通常 5-10 次迭代即可）
- 产生的姿态比 CCD 更自然（全链均匀分担调整量）
- 关节长度保持不变（骨骼不拉伸，除非指定容差）
- 适合：多关节链（如脊柱、尾巴、触手）、脚部 IK

#### CCD vs FABRIK 选择

| 场景 | 推荐算法 | 理由 |
|------|---------|------|
| 2 关节臂 (上臂+前臂) | CCD | 简单高效，CCD 够用 |
| 3+ 关节链 (脚部 4 关节) | FABRIK | 姿态更自然 |
| 脊柱/尾巴 (5+ 关节) | FABRIK | CCD 会产生不自然的"逐步弯曲" |
| 手指抓取 | CCD | 每指独立求解，CCD 计算量小 |
| 全局全身 IK | FABRIK + 分层 | 每条链单独求解，再分层组合 |

#### Foot IK（脚部地面适应）

Foot IK 是最常见的 IK 应用——自动调整脚部使角色在不平地面上保持脚部贴地：

```
FootIK Solver:
  参数:
    pelvisBone: string
    leftFootBone: string
    rightFootBone: string
    footTipOffset: float3       // 脚踝到脚底中心的偏移
    maxStepHeight: float        // 最大可适应台阶高度
    maxSlopeAngle: float        // 最大可适应坡度

  每帧求解:
    1. 从 FK 姿态获取左脚和右脚的世界位置
    2. 向下做 SphereCast，获取地面高度和法线
    3. 计算脚部目标位置: targetPos = footPos（水平保持）+ groundHeight（垂直修正）
    4. 若 groundHeight - footPos.y > maxStepHeight: 保持 FK 位置（台阶太高，不强行贴地）
    5. 用 FABRIK 求解 IK（髋→膝→踝→脚底），目标 = targetPos
    6. 调整脚部旋转使脚底与地面法线对齐

  骨盆调整:
    // 当脚需要向下延伸时，骨盆跟随下移，保持腿部不会过度拉伸
    footDisplacement = max(0, targetLeftFoot.y - leftFootFK.y, targetRightFoot.y - rightFootFK.y)
    pelvis.targetY -= footDisplacement * pelvisAdjustRatio
```

#### Look-At IK

使角色头部/眼睛/上半身朝向目标点（如注视感兴趣的物体或另一个角色）：

```
LookAt IK:
  参数:
    chainBones: string[]         // 参与骨骼链（如 [Spine2, Neck, Head]）
    eyeBones: string[]           // 眼球骨骼（独立控制）
    target: float3               // 世界空间注视目标
    weight: float                // 全局权重
    chainWeightDistribution: float[]   // 每骨骼的权重分配（如 [0.3, 0.3, 0.4]）
    clampAngle: float            // 每骨骼最大旋转角度限制
    bodyAlignWeight: float       // 身体朝向对齐权重（上半身整体旋转）

  求解:
    1. 计算头部看向目标所需的朝向
    2. 按 weightDistribution 分配给链中每根骨骼
    3. 通过 angleClamp 限制旋转角度（防止 Exorcist 式反自然旋转）
    4. 眼球独立旋转（更大角度限制，因为眼球本身运动范围大）
```

#### IK/FK 混合

动画师可通过 Blend Weight 控制某骨骼链的 IK 影响程度：

```
IK/FK Blend:
  blendAlpha: float (0.0 = 纯 FK, 1.0 = 纯 IK)

  resultBoneRotation = slerp(fkRotation, ikRotation, blendAlpha)

  // 典型用法:
  // 1.0 = 脚部完全跟随地面（站姿/行走）
  // 0.3 = 脚部部分跟随（跑步—速度太快不适合完全贴地）
  // 0.0 = 纯动画数据（跳跃/空中状态）
```

**IK 约束**：

```
JointLimit:
  minAngle: float3               // 欧拉角最小限制（相对父骨骼）
  maxAngle: float3               // 欧拉角最大限制
  useSoftLimit: bool             // 软限制（接近极限时渐变阻尼）vs 硬限制（硬夹）
  stiffness: float               // 软限制刚度
```

---

### 10. Animation Retargeting

动画重定向允许将为一个骨架制作的动画应用到另一副骨架上——前提是两副骨架具有相同的语义结构（如都是人形骨架），但骨骼比例不同。

#### 重定向流程

```
Retargeting Pipeline:
  1. 建立骨骼映射表: SourceBone → TargetBone
  2. 对每帧动画:
     a. 采样 Source Clip → Source 骨骼局部 Transform
     b. 映射到 Target 骨骼
     c. 根据骨骼比例差异调整 Translation（可选）
     d. 应用重定向约束（如保持脚部不穿透地面）
     e. 输出 Target Skeleton 的 Pose
```

#### 骨骼映射表

```
BoneMapping:
  sourceSkeleton: ResourceHandle<Skeleton>
  targetSkeleton: ResourceHandle<Skeleton>
  bonePairs: BonePair[]

BonePair:
  sourceBoneName: string
  targetBoneName: string
  retargetMode: Exact | Proportional | Constrained
```

**映射模式**：

| 模式 | 行为 | 适用 |
|------|------|------|
| `Exact` | 直接复制局部 Transform | 同名同结构骨骼（如 Bip001 → Bip001） |
| `Proportional` | Rotation 直接复制，Translation 按骨骼长度比例缩放 | 比例不同的人形骨骼 |
| `Constrained` | 应用重定向约束（如保持脚部世界位置） | 需要精确接触点保持的骨骼 |

#### 重定向约束

最简单的重定向——直接复制局部 Transform——在两个骨架比例差异大时会出问题：高个子角色的动画重定向到矮个子角色时，脚可能穿透地面或悬空。

```
Retargeting Constraint "KeepFootOnGround":
  1. 记录 source 动画中脚部在世界空间的高度
  2. 重定向后，若 target 脚部世界高度 != source 脚部世界高度:
     a. 调整腿部骨骼 Translation（主要是 Hips 垂直偏移）
     b. 或通过 IK 修正脚部姿态
```

#### 运行时 vs 离线重定向

| 方式 | 说明 | 适用场景 |
|------|------|----------|
| **离线重定向** | 导入/构建时完成，生成针对 Target Skeleton 的新 Clip | PC/Console，动画数量有限 |
| **运行时重定向** | 播放时动态映射 | 大量不同骨架的角色（如 NPC 多样化）、UGC 内容 |

默认使用离线重定向——导入时生成新 Clip，运行时零开销。Phase 0 不实现运行时重定向。

#### 人形骨架标准（Humanoid）

为简化跨骨架重定向，引擎定义一套标准人形骨骼集合（类似 Unity Mecanim 的 Humanoid Avatar）：

```
HumanoidBoneSet:
  Hips, Spine, Chest, UpperChest, Neck, Head,
  LeftUpperLeg, LeftLowerLeg, LeftFoot, LeftToes,
  RightUpperLeg, RightLowerLeg, RightFoot, RightToes,
  LeftUpperArm, LeftLowerArm, LeftHand,
  RightUpperArm, RightLowerArm, RightHand,
  LeftThumb*, LeftIndex*, LeftMiddle*, LeftRing*, LeftPinky*,  // 可选手指
  RightThumb*, RightIndex*, RightMiddle*, RightRing*, RightPinky*
```

Skeleton 资源可标记为 Humanoid，并提供每个标准骨骼对应哪个实际骨骼的映射。重定向时通过标准骨骼作为中介：`SourceBone → HumanoidBone → TargetBone`。

---

### 11. Root Motion

Root Motion 是从动画中提取角色根骨骼的运动增量，用于驱动 Character Controller 的实际位移——而不是让动画"滑步"（脚在原地移动但角色不走）。

#### Root Motion 提取

```
RootMotionTrack（嵌入在 AnimationClip 中）:
  rootBoneIndex: uint32
  samples: (time, RootTransform)[]

RootTransform:
  translation: float3           // 相对 Clip 起始位置的累积位移
  rotation: quat                // 相对 Clip 起始朝向的累积旋转（绕 Y 轴）

// 每帧提取
prevRoot = SampleRootMotion(prevTime)
currRoot = SampleRootMotion(currentTime)
deltaTranslation = currRoot.translation - prevRoot.translation    // 本帧位移增量
deltaRotation = currRoot.rotation * inverse(prevRoot.rotation)    // 本帧旋转增量
```

**提取时机**：Root Motion delta 在 EvaluateAnimGraph 中计算，写入 Animator Component：

```
Animator:
  rootMotionDelta: RootTransform          // 本帧的根运动增量（每帧重置）
  rootMotionAccumulated: RootTransform    // 自进入当前状态以来的累积根运动
  applyRootMotion: bool                   // 是否将该增量应用到 Character Controller
```

#### 根运动应用

```
MovementSystem (PostUpdate，在 EvaluateAnimGraph 之后):
  for each entity with Animator + CharacterController:
      if animator.applyRootMotion:
          // 将动画驱动位移应用到角色控制器
          delta = animator.rootMotionDelta
          controller.Move(delta.translation)
          controller.Rotate(delta.rotation)
          animator.rootMotionDelta.Reset()  // 消耗后清空
```

#### Root Motion vs 物理驱动

| 模式 | 位移来源 | 适用 |
|------|---------|------|
| **纯 Root Motion** | 100% 动画决定位移 | 过场动画、精确位移技能 |
| **物理驱动 + Root Motion 辅助** | 物理速度为主，动画为速度提供视觉匹配 | 标准角色移动 |
| **混合模式** | Root Motion 的 XY 平面位移 + 物理的重力/碰撞 | 推荐默认——动画控制水平移动，物理控制垂直（重力+跳跃） |

**混合模式实现**：

```
// XY 位移来自 Root Motion，Z 由物理控制
delta = animator.rootMotionDelta
deltaXY = float3(delta.translation.x, 0, delta.translation.z)  // 水平
controller.MoveHorizontal(deltaXY)
// 重力和跳跃由 Physics System 单独处理（不在此处覆盖）
```

#### 累积 Root Motion 与动画同步

累积 Root Motion 用于判断动画播放进度（如"角色是否已经移动到目标位置"）：

```
// 检查动画是否已完成其预期的移动
if animator.rootMotionAccumulated.translation.length >= expectedDistance:
    animator.SetParam("Arrived", true)  // 触发到达动画过渡
```

---

### 12. Animation LOD

动画 LOD 通过降低远处角色的动画精度来节省 CPU 和 GPU 开销。

#### LOD 级别定义

```
AnimationLODConfig（每个 Skeleton 一份）:
  levels: AnimationLODLevel[]

AnimationLODLevel:
  distance: float                    // 距摄像机的距离阈值
  boneMask: BoneMask                 // 该级别包含哪些骨骼（低级别丢弃次要骨骼）
  animationRateScale: float          // 动画采样率缩放（1.0=全采样，0.5=半采样）
  maxBones: uint32                   // 最大骨骼数
  skipIK: bool                       // 是否跳过 IK 求解
  skipAdditive: bool                 // 是否跳过叠加动画层
```

**典型 LOD 配置**：

| LOD | 距离 | 骨骼数 | 采样率 | IK | 说明 |
|-----|------|--------|--------|----|------|
| LOD0 | 0-15m | 全部 (256) | 100% | 全部 | 近景角色 |
| LOD1 | 15-40m | 128 | 100% | Foot IK only | 中景，移除手指/面部骨骼 |
| LOD2 | 40-80m | 64 | 50% | 跳过 | 远景，仅主要肢体 |
| LOD3 | 80m+ | 32 | 25% | 跳过 | 极远景，仅躯干+四肢 |

#### 骨骼丢弃策略

低 LOD 级别丢弃的骨骼需要正确桥接——不能简单地把手指骨骼的父骨骼连到手腕：

```
Bone Drop LOD 算法:
  1. 从 LOD0 的全骨骼集开始
  2. 按重要性排序（手指<脚趾<面部<手掌<脚掌<前臂<小腿<上臂<大腿<躯干<根）
  3. 标记要丢弃的骨骼
  4. 对于每根被丢弃的骨骼 B：
     a. 找到 B 的最近未丢弃祖先 A（向上遍历所有未丢弃祖先）
     b. 移除 B 的子孙与 B 的 Transform 关联（丢弃骨骼不影响未丢弃骨骼的最终蒙皮矩阵）
     c. 骨骼的蒙皮权重：将原本绑定到 B 的顶点权重重分布到 A

  权重重分布:
    // 被丢弃骨骼的蒙皮权重合并到其未丢弃祖先
    for each vertex v where v.boneWeight[B] > 0:
        v.boneWeight[A] += v.boneWeight[B]
        v.boneWeight[B] = 0
```

权重重分布是离线完成的（构建时生成每 LOD 的 SkinningData），运行时直接切换。

#### 采样率降低

动画采样率降低是最直接的 CPU 节省——LOD2 角色每 2 帧采样一次动画，LOD3 每 4 帧采样一次：

```
采样率降低实现:
  // 在 EvaluateAnimGraph 中
  effectiveDt = deltaTime * lodConfig.animationRateScale
  // lowestScale 时跳过完整姿态评估，仅在需要时做插值
  if skipFrame:
      // 不重新采样 Clip，保持上一帧的 Pose
      // 但 stateTime 仍需推进以确保状态机逻辑正确
      animator.stateTime += deltaTime
      return  // 跳过 Pose 计算
```

---

### 13. Animation Streaming

大型项目中动画数据总量可能达到 GB 级别——不可能全部加载到内存。Animation Streaming 按需加载和卸载 Clip 数据。

#### 流式架构

```
AnimationStreamingManager:
  memoryBudget: size_t               // 最大动画内存预算（MB）
  residentClips: LRUCache<ClipID, AnimationClip>  // 驻留缓存
  preloadQueue: PriorityQueue<ClipID>             // 预加载队列
  pendingLoads: AsyncLoad[]                        // 进行中的异步加载

  // 流式策略
  streamPolicy: StreamPolicy
```

#### 驻留策略

**持久驻留（Pinned）**：标记为 Always Loaded 的 Clip（玩家角色的核心动画、UI 动画）始终在内存中。

**按需加载（On-Demand）**：当状态机可能过渡到包含某 Clip 的状态时，提前加载该 Clip。

**LRU 淘汰**：当内存超出预算时，淘汰最久未使用的 Clip。

```
StreamPolicy:
  preloadDistance: float           // 预加载距离（状态机图上的跳数）
  maxResidentClips: uint32         // 最大驻留 Clip 数
  pinTags: string[]                // 标记为 Always Loaded 的 Clip 标签
```

#### 优先级计算

```
Clip 加载优先级:
  Priority = 0

  // 1. 当前播放中的 Clip — 最高优先级
  if clip == currentState.clip: Priority += 1000

  // 2. 当前过渡目标的 Clip
  if clip == transitionTarget.clip: Priority += 800

  // 3. 图中距当前状态 N 跳可达的 Clip（N <= preloadDistance）
  if graphDistance <= preloadDistance: Priority += max(0, 500 - graphDistance * 100)

  // 4. Pinned 标记
  if clip.isPinned: Priority += 2000

  // 5. 上次使用时间（LRU 偏向）
  Priority -= secondsSinceLastUse * 10
```

#### 内存预算与统计

```
AnimationStreamingManager:
  GetResidentSize() → size_t              // 当前驻留 Clip 总大小
  GetRequestedSize() → size_t             // 当前请求中（加载中）的总大小
  GetBudgetUsage() → float                // 0.0 ~ 1.0，预算使用率
  EvictToBudget(targetUsage: float)       // 手动淘汰到指定使用率

  // 统计（Tracy 可视化）
  streamStats:
    cacheHits: uint64
    cacheMisses: uint64
    totalLoaded: size_t
    totalEvicted: size_t
    averageLoadTime: float
```

#### 构建时准备

动画流式加载需要 Clip 数据在磁盘上以流式友好的格式存储：

```
StreamingClipData（区别于完整 AnimationClip 结构）:
  header: ClipHeader               // 元数据（duration, fps, 骨骼计数）
  boneTrackOffsets: uint32[]       // 每骨骼轨道的文件偏移
  compressedTracks: byte[]         // 压缩后的轨道数据块（每骨骼独立）

// 流式加载流程:
// 1. 先加载 header（小，O(1)）
// 2. 按需加载特定骨骼的轨道数据（可分批）
// 3. 数据到达后，解压并填充到 BoneTrack 结构
```

---

## Component 定义

### Animator

```
Component Animator:
  graph: ResourceHandle<AnimationGraph>
  currentState: string
  stateTime: float
  playbackSpeed: float (默认 1.0)
  paramValues: Dict<string, variant>     // Float | Bool | Int | Trigger
  curveValues: Dict<string, float>       // 动画曲线采样值
  rootMotionDelta: RootTransform         // 本帧根运动增量（每帧重置）
  rootMotionAccumulated: RootTransform   // 累积根运动
  applyRootMotion: bool
  layerWeights: float[4]                 // 每层混合权重
  lodLevel: uint32                       // 当前 LOD 级别（由 AnimationLODSystem 更新）
  pendingNotifies: AnimNotifyEvent[]     // 本帧触发的通知
```

### SkeletonPose（运行时计算，System 写入）

```
Component SkeletonPose:
  boneMatrices: float4x4[]      // 每帧骨骼变换矩阵（世界空间 × inverseBindMatrix）
  boneTransforms: Transform[]   // 每骨骼局部 Transform（IK 修正后，调试用）
  ikTargets: IKTarget[]         // 当前活跃的 IK 目标（脚部、手部等）
```

### SkinnedMesh（GPU 蒙皮用）

```
Component SkinnedMesh:
  skeleton: ResourceHandle<Skeleton>
  mesh: ResourceHandle<Mesh>
  boneMatricesBuffer: BufferHandle  // GPU 端骨骼矩阵 buffer
  lodSkinningData: SkinningData[4]  // 每 LOD 级别的蒙皮数据（含权重重分布）
```

### IKComponent（可选，启用 IK 的实体）

```
Component IKComponent:
  chains: IKChain[]              // IK 链定义
  active: bool                   // 是否启用 IK 求解

IKChain:
  name: string
  bones: string[]                // 骨骼名称（从根到末端）
  target: float3                 // 目标位置（世界空间）
  algorithm: CCD | FABRIK
  iterations: uint32 = 10        // 迭代次数
  tolerance: float = 0.001       // 收敛容差（米）
  blendAlpha: float = 1.0        // IK/FK 混合权重
  boneConstraints: JointLimit[]  // 每骨骼角度限制
```

---

## System 设计

### EvaluateAnimGraph

```
Stage: Update
After: (none — 依赖用户输入 System 设置 AnimParam)

逻辑:
  1. 遍历所有 Animator Component
  2. 根据 AnimationGraph 状态机：
     a. 检查 TransitionCondition → 决定是否切换状态
     b. 如果过渡中：混合 from 和 to 状态
     c. 采样当前 Clip：根据 stateTime 插值关键帧
     d. 写入 SkeletonPose
  3. 更新 stateTime
  4. 检测并触发 AnimNotify（时间区间跨越通知点）
  5. 采样 AnimCurve 并写入 curveValues
  6. 提取 Root Motion delta 并写入 rootMotionDelta
  7. 应用叠加动画层（按骨骼掩码混合）
```

### SolveIK

```
Stage: PostUpdate
After: EvaluateAnimGraph

逻辑:
  1. 遍历所有 SkeletonPose + IKComponent
  2. 对每根 IK 链：
     a. 根据算法类型（CCD/FABRIK）执行迭代求解
     b. 应用关节角度限制
     c. 按 blendAlpha 混合 IK 和 FK 结果
     d. 更新 SkeletonPose 中受影响骨骼的 Transform
```

### AnimationLODSystem

```
Stage: Update
Before: EvaluateAnimGraph

逻辑:
  1. 遍历所有 Animator + Transform（世界位置）
  2. 计算与主摄像机的距离
  3. 根据 Skeleton 的 LOD 配置确定 LOD 级别
  4. 更新 Animator.lodLevel
  5. 若 LOD 级别变化：
     a. 切换 SkinnedMesh 的蒙皮数据（使用对应 LOD 的 skinningData）
     b. 更新骨骼掩码（低 LOD 级别跳过被丢弃骨骼的姿态计算）
```

### ComputeSkinnedMatrices

```
Stage: PostUpdate
After: EvaluateAnimGraph, SolveIK

逻辑:
  1. 遍历所有 SkeletonPose + SkinnedMesh
  2. 计算每根骨骼的 finalMatrix = bone.localTransform * parent.finalMatrix * bone.inverseBindMatrix
  3. 上传 boneMatrices buffer → GPU
  4. 被 LOD 丢弃的骨骼：直接使用绑定姿态矩阵（不参与动画计算）
```

### GPUSkinning（Compute Shader）

```
GPU Compute Dispatch:
  输入:
    - 原始 Mesh Vertex Buffer (position, normal, tangent)
    - BoneMatrices Buffer (每骨骼 1 个 float4x4)
    - SkinningData (每顶点的 boneIndex[4] + boneWeight[4])
  输出:
    - Skinned Vertex Buffer (变换后的 position, normal, tangent)

  每顶点:
    skinnedPosition = sum(weight[i] * boneMatrices[boneIndex[i]] * originalPosition)
    // normal 和 tangent 同理
```

**为什么用 Compute Shader 而不是 Vertex Shader 蒙皮**：
- 蒙皮结果可同时用于 Shadow Pass、Z-Prepass，不需要重复计算
- Vertex Shader uniform 数量限制（骨骼数多时）

---

## 动画混合

### Blend Tree 类型

| 类型 | 说明 |
|------|------|
| 1D Blend | 单一参数驱动（如速度 → Idle/Walk/Run） |
| 2D Blend | 两个参数驱动（如速度+方向 → 8方向移动） |
| Linear Blend | 按权重平均混合多个 Clip |

### 混合算法

```
PoseBlend(poseA, poseB, alpha):
  for each bone:
    blendedTranslation = lerp(poseA.translation, poseB.translation, alpha)
    blendedRotation = slerp(poseA.rotation, poseB.rotation, alpha)
    blendedScale = lerp(poseA.scale, poseB.scale, alpha)
```

### 过渡混合曲线

过渡的 `blendCurve` 参数控制混合权重随时间的变化：

| 曲线 | 行为 | 视觉效果 |
|------|------|----------|
| `Linear` | alpha = t / duration | 匀速过渡 |
| `EaseIn` | alpha = t² / duration² | 缓慢开始，快速结束 |
| `EaseOut` | alpha = 1 - (1-t)² / duration² | 快速开始，缓慢结束 |
| `EaseInOut` | smoothstep(t/duration) | 两端缓入缓出（最平滑） |

### 多状态混合（过渡中 + 过渡打断）

```
过渡权重计算:
  if transitioning:
      transitionProgress = transitionTime / transitionDuration
      alpha = BlendCurve(transitionProgress)

      if interruptionSource == CanInterrupt && newTransitionTriggered:
          // 当前混合结果作为新的 fromPose
          fromPose = BlendedPose(from, to, alpha)
          toPose = newState.clip.Sample(0)
          // 重置过渡计时器
          transitionTime = 0
          alpha = 0

      result = PoseBlend(fromPose, toPose, alpha)
```

### 层次化混合

完整的一帧动画混合管线：

```
完整的 Pose 混合管线:
  1. Base Layer (Layer 0):
     - 状态机驱动的基础运动 Clip 采样
     - 或 Blend Space 采样（1D/2D 参数驱动）
     - 若有过渡：混合 from + to

  2. Additive Layers (Layer 1-N):
     for each additiveLayer (按 layerWeight 排序):
         result = AdditiveBlend(result, additiveLayer.pose, layerWeight, boneMask)

  3. IK Post-Processing:
     for each active IKChain:
         result = SolveIK(result, ikChain.target, ikChain.blendAlpha)

  4. Finalize:
     ComputeSkinnedMatrices —— 将最终局部 Transform 转换为蒙皮矩阵
```

---

## 接口（供上层调用的完整 API 摘要）

```
// ═══════════════════════════════════════════
// Animator 运行时控制
// ═══════════════════════════════════════════

AnimatorComponent:
  // 参数设置
  SetFloat(name: string, value: float)
  SetBool(name: string, value: bool)
  SetInt(name: string, value: int)
  SetTrigger(name: string)              // 触发单帧 Trigger

  // 播放控制
  GetCurrentState() → string
  GetStateTime() → float
  SetPlaybackSpeed(speed: float)
  Pause() / Resume()

  // 曲线查询
  GetCurveValue(name: string) → float
  HasCurve(name: string) → bool

  // Root Motion
  GetRootMotionDelta() → RootTransform
  GetAccumulatedRootMotion() → RootTransform
  EnableRootMotion(bool)

  // 通知
  GetPendingNotifies() → AnimNotifyEvent[]

// ═══════════════════════════════════════════
// IK 控制
// ═══════════════════════════════════════════

IKComponent:
  SetIKTarget(chainName: string, target: float3)
  SetIKBlendWeight(chainName: string, weight: float)
  EnableIKChain(chainName: string, enabled: bool)
  GetIKChainState(chainName: string) → IKChainState

// ═══════════════════════════════════════════
// 动画事件监听
// ═══════════════════════════════════════════

AnimationEventDispatcher:
  RegisterNotifyListener(type: AnimNotifyType, callback: (entity, event) → void) → ListenerID
  UnregisterNotifyListener(listenerID: ListenerID)
  RegisterCurveListener(curveName: string, callback: (entity, value: float) → void) → ListenerID

// ═══════════════════════════════════════════
// 动画流式管理
// ═══════════════════════════════════════════

AnimationStreamingManager:
  SetMemoryBudget(mb: size_t)
  GetBudgetUsage() → float
  PreloadClip(clipID: ResourceHandle<AnimationClip>)
  PinClip(clipID: ResourceHandle<AnimationClip>)       // 标记永久驻留
  UnpinClip(clipID: ResourceHandle<AnimationClip>)
  EvictToBudget(targetUsage: float)

// ═══════════════════════════════════════════
// 重定向（构建时）
// ═══════════════════════════════════════════

AnimationRetargeter:
  CreateBoneMapping(source: Skeleton, target: Skeleton) → Result<BoneMapping>
  RetargetClip(clip: AnimationClip, mapping: BoneMapping) → Result<AnimationClip>
  ValidateRetarget(sourceClip, targetSkeleton, mapping) → Result<void>
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Compute Shader 蒙皮而非 VS 蒙皮 | 避免 Pass 间重复计算，后续可扩展至布料/GPU 粒子 |
| 动画数据在 ECS 中而非单独管理器 | 与 ECS 查询、序列化、脚本访问统一 |
| 压缩关键帧数据 | 内存可控，移动端兼容（即使当前只做 PC） |
| 状态机支持嵌套 | 支持复杂角色行为（如运动状态机内嵌武器状态机） |
| 离线重定向优于运行时 | 运行时零开销；人物骨架在构建时已知；复杂映射只需做一次 |
| FABRIK 作为默认 IK 算法 | 多关节链用 FABRIK；CCD 只用于 2 关节链 |
| Root Motion 默认混合模式（XY 动画 + Z 物理） | 动画师控制水平位移（走跑跳）体验最好；重力/跳跃由物理保证物理正确 |
| 最小三分量四元数压缩 (uint16) | 2.56:1 压缩比，视觉质量接近无损；比 ACL 简单但效果好 |
| 动画曲线通过 Component map 传递 | 避免 System 间硬耦合——Rendering/VFX 直接从 Animator.curveValues 读取 |
| 分层 IK（每链独立求解） | 全身 IK 过于复杂且不必要；脚部、手部、头部独立求解可覆盖 95% 需求 |
| 动画 LOD 的骨骼权重重分布离线完成 | 运行时只需切换预计算的 SkinningData，零开销切换 |
| Trigger 参数单帧自动 reset | 避免"按下跳跃→永远跳跃"的典型 BUG；动画师不需要手动管理 Trigger 生命周期 |
| 动画流式按骨骼轨道独立存储 | 可分批加载：先加载躯干轨道让角色开始播放，手指/面部轨道异步补充 |
| Bone Mask 用 bitset 而非字符串数组 | 256 骨骼仅需 32 字节，内存和 cache 效率极高 |

---

## 后续扩展

- **Ragdoll**：动画 + 物理混合（死亡、击飞时切换到物理模拟）
- **Procedural Animation**：程序化生成动画（如看向目标、避障步伐）
- **Motion Matching**：基于 Pose 数据库的搜索式动画选择（比状态机更细腻，但需要大量动画数据和离线预处理）
- **Animation Blueprint**：编辑器可视化动画逻辑编辑（节点图式、类 UE Animation Blueprint）
- **Cloth/Physics-Driven Bones**：部分骨骼由物理驱动（披风、头发、尾巴），与 FK 动画混合

---

## 被依赖

- `07-physics.md` — Ragdoll 切换时需要动画+物理协调；Physics System 读取 Root Motion delta 用于 Character Controller 移动
- `10-scripting.md` — 脚本控制动画状态机参数（SetAnimParam）、注册动画事件监听、查询曲线值
- `11-editor.md` — 编辑器 Animation Preview、状态机可视化编辑、Blend Space 编辑、IK 调试绘制
- `04-ecs.md` — ECS 提供 Component 存储和 System 调度基础设施
- `06-resource.md` — 动画 Clip/Skeleton/AnimationGraph 作为资源的加载、卸载、热重载
- `09-audio.md` — Animation Notify (Sound 类型) 触发音频事件
- `vfx-particles.md` — Animation Notify (Particle 类型) 在骨骼挂点生成粒子效果
- `13-runtime-ui.md` — 运行时 UI 可能受动画曲线驱动（如血条通过 Material_Dissolve 曲线做溶解效果）
