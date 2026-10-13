---
id: camera
layer: 6
title: Camera
status: v0
path: engine/camera/
group: runtime
cmake_targets: [duct_camera]
depends_on: [core, ecs, scene, serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: implements
---

# L6: Camera System

## 职责

提供多种相机类型、相机混合、相机特效（震屏、景深自适应）、以及过场相机支持。相机本质是 ECS Entity + Camera Component。

管理运行时多相机的优先级解析、激活与切换、碰撞检测、遮挡透明、取景构图、FOV 动态效果、以及用于过场序列的 Cinematic Rig 系统。

---

## 依赖

- `04-ecs.md` — Camera Component、Camera System
- `03a-rendering-rhi.md` — 相机参数 Buffer 上传至 GPU（View/Proj 矩阵）
- `05-scene-world.md` — Transform 层级（相机可挂在 Entity 下）
- `02-core-foundation.md` — Math（投影计算）

---

## 核心设计原则

| 原则 | 说明 |
|------|------|
| **相机即 ECS Entity** | 统一数据模型，序列化/Prefab/编辑器选中，与其他 Entity 同等对待 |
| **分类型 Component** | 每种相机模式独立 Component（TPSCamera、FPSCamera、VirtualCamera），可自由组合（如 TPSCamera + CameraShake + CameraRenderFlags） |
| **虚拟相机 + 混合** | 参考 Unity Cinemachine 模型，多虚拟相机通过优先级+混合系统平滑切换 |
| **输出解耦** | Camera System 输出 View/Proj 矩阵 + 投影参数，不关心渲染管线如何消费 |
| **单帧一致快照** | 每帧初解析所有 Camera 状态为不可变快照，帧内所有 System 使用同一切片 |

---

## Camera Component

```
Component Camera:
  projection: Perspective | Orthographic
  fov: float (透视模式，角度)
  nearClip: float
  farClip: float
  orthoSize: float (正交模式)
  aspectRatio: float (默认从 Viewport 获取)
  priority: int (多相机时的优先级)
  clearColor: float4
  clearFlags: Skybox | SolidColor | DepthOnly
  cullingMask: uint32 (哪些层可见)
  viewportRect: float4 (0,0,1,1=全屏; 归一化坐标)
  renderToTexture: RenderTexture? (null = 直接渲染到 Swapchain)

Component CameraRenderFlags:
  renderDepth: bool = true
  renderGBuffer: bool = true
  renderLighting: bool = true
  renderPostProcess: bool = true
  renderUI: bool = false (主相机通常为 true，PiP/Shadow 相机为 false)
  shadowCaster: bool = false (该相机是否投射阴影)
```

**渲染使用**：Rendering System 每帧选择最高优先级的活跃 Camera，读取其 View 和 Projection 矩阵。

**Camera 状态枚举**：

```
CameraState:
  Inactive          // 未激活，不参与渲染
  Activating        // 正在激活（混合入场中）
  Active            // 当前活跃，正在渲染
  Deactivating      // 正在退出（混合出场中）
  Disabled          // 手动禁用
```

### v0 编辑器反射（已实现）

上面的字段表是终态设计。当前真实的 `duct::camera::CameraComponent`（`camera_component.h`）只含
`projection / fovY / nearPlane / farPlane / orthoSize / priority / active` 七个字段，已接入反射供
Inspector 显示/写回使用：

- `CameraComponent` 带 `DUCT_REFLECT()`，在 `camera_component.cpp` 用 `DUCT_REFLECT_BEGIN_STABLE`
  注册全部七字段；`projection`（`ProjectionType` enum）通过 `DUCT_ENUM_PROPERTY` + `DUCT_REGISTER_ENUM`
  注册，stable name `"duct::camera::ProjectionType"`，因此 Inspector 显示 `Perspective`/`Orthographic`
  名称而非裸整数（见 `14-serialization.md` 枚举属性契约）。
- `duct_camera` 提供
  `RegisterReflection(core::TypeRegistry&, ecs::ComponentInspectorRegistry&, ecs::ComponentEditorRegistry&)`：
  一次性把 component + enum metadata 注册进 TypeRegistry，并把只读 accessor 注册进
  ComponentInspectorRegistry、mutable accessor 注册进 ComponentEditorRegistry；幂等，可在编辑器启动时安全调用。
  `duct_camera` 为此依赖 `duct_serialization`。
- editor framework 的 `ReflectionContext` 在启动时调用该 helper（见 `11-editor.md` / `04-ecs.md`）。
- `RegisterSceneSnapshot(scene::World&)` 登记相机的会话快照 codec；Application 的 WorldRuntime
  初始化与 editor DomainSession 均调用它。Play 世界通过 Scene 整体克隆保留全部相机字段；
  Serializer 仍将 CameraComponent 视为 Forbidden，不用持久文件往返克隆。
  RenderSceneSource 按 view 在所选世界执行 CameraSystem，找不到有效游戏相机时发布
  hasActiveCamera=false，不以编辑相机替代。
- `FindActiveCamera(const ecs::World&, InvalidCameraReporter)` 与 CameraSystem 共用有效 active
  相机的选择规则：校验投影参数和世界变换，优先最高 priority；同优先级的 Scene 相机按
  有效 SceneEntityId 的 hi、lo 升序，保证层级克隆或运行时 index 复用不改变胜出者。
  没有持久身份的 runtime 相机仍取最低 entity index；混合时有效持久身份优先。
  查询不构建矩阵、不缓存；默认不记录无效相机日志，只有 CameraSystem 提供回调发出 warning。
  编辑器据此决定 Play 当前视口使用游戏相机还是自己的编辑相机。

---

## 相机类型

### 1. 自由相机（Free Camera）

编辑器默认相机。WASD 移动 + 鼠标旋转。

```
Component FreeCamera:
  moveSpeed: float
  rotateSpeed: float
  sprintMultiplier: float (Shift 加速)

System "FreeCameraControl":
  Input.GetAction("MoveForward") → 前后移动
  Input.GetAction("MoveRight") → 左右移动
  Input.GetAction("MoveUp") → 上下移动
  Input.GetMouseDelta() → 旋转
```

### 2. FPS 相机（第一人称）

```
Component FPSCamera:
  sensitivity: float2 (鼠标灵敏度)
  invertY: bool
  pitchMin: float (-89°)
  pitchMax: float (+89°)
  fov: float

System "FPSCameraControl":
  Mouse delta → 旋转 Pitch/Yaw (Clamp pitch to [-89, 89])
  Camera 挂在 Player Entity 头部位置
```

### 3. TPS 相机（第三人称）

```
Component TPSCamera:
  target: Entity (跟随目标)
  offset: float3 (相对于目标的偏移)
  lookAtOffset: float3 (视线焦点偏移，如目标胸口而非脚底)
  distance: float (相机距离)
  minDistance: float
  maxDistance: float (滚轮调整)
  damping: float (延迟平滑)
  collisionEnabled: bool

System "TPSCameraControl":
  1. 计算理想位置: target.position + offset - forward * distance
  2. 碰撞检测: 从目标向理想位置 Raycast
     如果碰撞 → distance = 碰撞点距离 - margin
  3. 平滑: currentPosition = lerp(current, ideal, damping * deltaTime)
  4. LookAt: target.position + lookAtOffset
```

### 4. 轨道相机（Orbit Camera）

```
Component OrbitCamera:
  target: float3 (围绕中心点)
  yaw: float
  pitch: float
  distance: float
  minDistance / maxDistance
  pitchMin / pitchMax
```

鼠标拖动旋转（Yaw/Pitch），滚轮缩放。

### 5. Cinemachine 式相机

参考 Unity Cinemachine 的概念——相机由多个"虚拟相机"组成，通过混合系统平滑切换。

```
Component VirtualCamera:
  priority: int
  follow: Entity?
  lookAt: Entity?
  body: Transposer | FramingTransposer | HardLockToTarget | DoNothing
  aim: Composer | GroupComposer | HardLookAt | DoNothing
  noise: NoiseSettings? (手持摇晃)
  lens: LensSettings (FOV, near/far, Dutch angle)
```

---

## 相机混合

```
CameraMixer:
  输入: Camera A (ViewA, ProjA), Camera B (ViewB, ProjB), blendWeight
  输出: BlendedCamera (插值后的 View, Proj)

混合方式:
  Linear Blend: lerp(A, B, weight)
  平滑过渡: easeInOutCubic(weight)
```

**混合触发**：
- 切换相机
- 游戏状态变化（如进入对话 → 对话相机）
- Sequencer 控制

```
CameraMixer.BlendTo(targetCamera, duration, easeCurve)
```

### 混合状态机

```
混合状态机:
  [Idle] ──BlendTo(B, t)──→ [Blending]
                                 │
                    ┌────────────┴────────────┐
                    ▼                         ▼
            [BlendComplete]          [BlendInterrupted]
                    │                         │
                    ▼                         ▼
               (A deactivated)         BlendTo(C, t')
               (B becomes output)      (从当前权重反向插值)
```

**混合类型**：

| 类型 | 行为 | 用途 |
|------|------|------|
| `Cut` | 瞬时切换，duration=0 | 快速切镜、剪辑 |
| `EaseInOut` | 三次缓动，对称加速/减速 | 过场切换（推荐） |
| `EaseIn` | 缓慢开始，快速结束 | 离开游戏相机 |
| `EaseOut` | 快速开始，缓慢结束 | 进入过场相机 |
| `Custom` | 用户定义 Curve（AnimationCurve 资源） | 风格化过渡 |

**混合期间的处理**：
- 两个相机同时保持活跃（两者都 Tick，但只有混合后的矩阵用于渲染）
- FOV、near/far、Dutch angle 均参与混合
- 后处理参数：输出相机（B）的参数权重渐增

---

## 相机特效

### Screen Shake（震屏）——概要

```
Component CameraShake:
  intensity: float
  duration: float
  frequency: float

实现: 每帧给 View Matrix 加一个随机偏移:
  offset = PerlinNoise(time * frequency) * intensity * fadeout
```

### Screen Shake ——详细

震屏是相机反馈系统的核心组成部分，向玩家传达冲击、伤害和环境信息。

#### 震屏类型

```
ShakeType 枚举:
  Perlin        // Perlin 噪声连续抖动（行走、引擎振动）
  Recoil        // 后坐力踢腿（单方向脉冲 + 快速回位）
  Explosion     // 爆炸冲击（距离衰减的单次强脉冲）
  Rumble        // 持续低频隆隆（地震、大型机械）
  Bump          // 颠簸（载具在不平路面的随机颠簸）
```

#### Shake Component 完整定义

```
Component CameraShake:
  type: ShakeType
  intensity: float              // 基础强度（世界单位偏移量）
  duration: float               // 总持续时间（秒）
  frequency: float              // 频率（Hz，仅 Perlin/Rumble）
  
  // 衰减
  attenuation: ShakeAttenuation
    mode: None | Linear | Quadratic | Custom
    epicenter: float3?          // 世界空间震源位置（用于距离衰减）
    maxDistance: float          // 最大影响距离
    curve: AnimationCurve?     // 自定义衰减曲线
  
  // Perlin 特有
  perlinOctaves: int = 3
  perlinRoughness: float = 0.5  // 粗糙度（振幅缩放）
  
  // Recoil 特有
  recoilDirection: float3       // 后坐力方向（本地空间）
  recoilStrength: float         // 踢腿幅度
  recoverySpeed: float          // 回位速度（越大越快归零）
  
  // Explosion 特有
  explosionForce: float         // 爆炸力

  // 方向限制
  shakeAxes: float3 = (1,1,0)   // (X=水平, Y=垂直, Z=翻滚) 允许的抖动轴
  
  lifetime: float               // 已存活时间（内部，自动累积）
```

#### Shake Blending（多震屏叠加）

多个 CameraShake 同时存在时的叠加策略：

```
Shake Blending 策略:
  1. 收集所有活跃的 CameraShake Component
  2. 按 type 分组求值:
     - Perlin: 多组 Perlin 取最大强度（避免多层噪声互相抵消）
     - Recoil: 方向向量叠加（多方向后坐力合成）
     - Explosion: 取最大 intensity（只处理最强爆炸）
     - Rumble: 频率取加权平均，强度取和（clamp 到最大值）
  3. 各组结果再加权合成最终偏移:
     finalOffset = perlinOffset + recoilOffset + explosionOffset + rumbleOffset
  4. clamp finalOffset 到最大偏移上限（防止相机飞出场景）
```

#### Shake 生命周期

```
CameraShake 生命周期:
  1. [Created] → SpawnCameraShake(type, params) 创建 Entity + CameraShake Component
  2. [Active] → 每帧累积 lifetime += deltaTime
  3. [Fading] → lifetime > duration * 0.8 时，fadeout = 1 - (lifetime - 0.8*duration) / (0.2*duration)
  4. [Dead] → lifetime >= duration → 自动销毁 Entity
```

**提前终止**：
```
CameraSystem.StopAllShakes()            // 立即停止所有震屏
CameraSystem.StopShakesOfType(Explosion) // 停止指定类型
```

---

### 自适应景深

```
相机自动调节 DOF 参数:
  1. Raycast 从相机到屏幕中心 → 获取焦点距离
  2. focusDistance = 碰撞点距离
  3. aperture = f(story) 或手动
```

### 景深参数详细

```
Component CameraDOF:
  mode: Fixed | AutoFocus | TrackTarget
  focusDistance: float           // Fixed 模式的手动距离
  autoFocusSpeed: float          // AutoFocus 对焦过渡速度
  focusTarget: Entity?           // TrackTarget 模式的对焦实体
  aperture: float                // 光圈大小（f-stop 风格）
  focalLength: float             // 焦距（mm）
  nearBlurStart: float           // 近景模糊起始（距焦点的归一化距离）
  nearBlurEnd: float             // 近景模糊结束
  farBlurStart: float            // 远景模糊起始
  farBlurEnd: float              // 远景模糊结束
  bokehShape: Circle | Hexagon | Custom
```

**AutoFocus 逻辑**：
```
CameraDOFSystem:
  if mode == AutoFocus:
    raycast from camera center → hitPoint
    targetDistance = distance(camera.position, hitPoint)
    focusDistance = lerp(focusDistance, targetDistance, autoFocusSpeed * dt)
  elif mode == TrackTarget:
    focusDistance = distance(camera.position, focusTarget.position)
```

---

### Post-Processing Volume Blend

相机进入不同的 Post-Processing Volume 时，后处理参数平滑混合：
- Bloom 强度
- Color Grading LUT
- Vignette
- Exposure

#### Volume 形状与配置

```
PostProcessVolume Component:
  shape: Box | Sphere | ConvexMesh
  // Box
  boxExtents: float3
  // Sphere
  sphereRadius: float
  // Convex
  convexMesh: MeshRef
  
  priority: float                  // 优先级（越高越优先）
  blendDistance: float             // 边缘混合距离（世界单位）
  blendMode: Override | Additive | Multiply
  
  // 后处理参数（完整集合）
  bloom:
    enabled: bool
    threshold: float
    intensity: float
    scatter: float
    tint: float4
  
  colorGrading:
    enabled: bool
    lut: TextureRef?               // LUT 纹理资源
    contrast: float
    saturation: float
    temperature: float             // 色温 (K)
    tint: float4
  
  vignette:
    enabled: bool
    intensity: float
    smoothness: float
    roundness: float
    color: float4
  
  exposure:
    enabled: bool
    compensationEV: float          // EV 补偿
    minBrightness: float
    maxBrightness: float
    adaptationSpeed: float         // 人眼自适应速度
  
  depthOfField:
    enabled: bool
    overrideFocusDistance: bool
    aperture: float
  
  ambientOcclusion:
    enabled: bool
    intensity: float
    radius: float
  
  motionBlur:
    enabled: bool
    intensity: float
    maxVelocity: float
  
  chromaticAberration:
    enabled: bool
    intensity: float
  
  filmGrain:
    enabled: bool
    intensity: float
    response: float
```

#### Volume 混合策略

```
Volume Blending 流程（每帧）:
  1. 收集所有与当前 Camera 相交的 PostProcessVolume
     - Box: OBB vs Camera Position 包含测试
     - Sphere: 距离 + blendDistance 判定
     - Convex: 点在凸包内判定
  
  2. 计算每个 Volume 的混合权重:
     对每个 Volume:
       distanceToBoundary = 该点到 Volume 边界的最短距离（内部为正）
       if distanceToBoundary <= 0: weight = 0（完全在外部）
       elif distanceToBoundary >= blendDistance: weight = 1（完全在内部）
       else: weight = smoothstep(0, blendDistance, distanceToBoundary)
  
  3. 按优先级排序（priority 降序）
  
  4. 混合参数:
     accumulatedWeight = 0
     blendedParams = DefaultGlobalVolume.params  // 起点：全局默认 Volume
     
     for vol in sortedVolumes:
       effectiveWeight = vol.weight * vol.blendFactor
       if vol.blendMode == Override:
         blendedParams = lerp(blendedParams, vol.params, effectiveWeight)
       elif vol.blendMode == Additive:
         blendedParams += vol.params * effectiveWeight
       
       accumulatedWeight += effectiveWeight
       if accumulatedWeight >= 1.0: break  // 权重饱和，忽略更低优先级 Volume
```

**全局默认 Volume**：Scene 中必须存在一个优先级最低（priority = 0）的 PostProcessVolume 作为全局默认值，其 shape 为无限大球体（或覆盖全场景的 Box），blendDistance = 0。

---

## 相机优先级与激活系统

### 多相机解析

场景中可能同时存在多个合法相机（主相机、过场相机、监控相机等），需要每帧决议"渲染哪个相机"。

```
Camera Priority 解析流程（CameraSystem 中执行）:
  
  1. 收集所有 CameraState != Disabled 的 Camera Entity
  
  2. 过滤：IsCameraActive(camera) → 检查激活条件
     激活条件包括:
       - Camera.activationZone: Entity? → 玩家是否在激活区域内
       - Camera.activationEvent: string → 是否收到指定事件
       - Camera.alwaysActive: bool → 忽略条件，始终参与竞争
  
  3. 按 priority 降序排列（priority 越高越优先）
  
  4. 取 priority 最高的 Camera 作为目标:
     - 若目标与当前活跃 Camera 相同 → 无变化
     - 若目标不同 → 触发混合过渡:
       currentCamera.BlendOut(duration)   // 当前相机出场
       targetCamera.BlendIn(duration)     // 目标相机入场
       CameraMixer.BlendTo(target, duration, easeCurve)

  5. 特殊情况:
     - 若目标 camera 的 CameraState == Inactive → 先设为 Activating
     - 混合完成标志: blendWeight >= 1.0 → 旧 camera 设为 Inactive
```

### 激活触发系统

相机可以通过多种方式被激活：

```
Camera Activation Trigger:
  
  1. Zone Trigger（区域触发器）:
     Component CameraZone:
       bounds: BoxCollider
       targetCamera: Entity           // 进入区域时激活的相机
       transitionDuration: float
       easeCurve: AnimationCurve
  
  2. Gameplay Event（游戏事件）:
     // 通过 EventBus 发送事件触发相机切换
     EventBus.Post(CameraSwitchEvent { cameraEntity, duration, curve })
     
     // 示例:
     // 进入对话 → SwitchCamera(dialogueCamera, 0.5, EaseInOut)
     // 进入战斗 → SwitchCamera(combatCamera, 0.3, EaseOut)
     // 获得道具 → CutTo(closeupCamera) (瞬时切镜)
  
  3. Sequencer 控制:
     // Sequencer Track 直接写入 CameraMixer 的 blend 状态
     // 支持精确到帧的相机切换和混合时长
  
  4. 手动代码:
     CameraSystem.ActivateCamera(entity, duration, curve)
     CameraSystem.DeactivateCamera(entity, duration)
     CameraSystem.CutTo(entity)               // duration = 0 的瞬时切镜
```

### 优先级继承规则

在父子 Entity 层级中，子相机的有效优先级 = 自身 priority + 父级 priority（叠加），允许通过挂载来调整相对优先级。

---

## Cinematic Camera Rigs

用于过场序列的专业相机装配系统。Rig 是特殊的 Entity，包含一组子相机和控制轨道，由 Sequencer 驱动。

### 1. Dolly Track（推轨）

相机沿预定义路径（样条曲线）滑动。

```
Component DollyTrack:
  spline: SplineRef                    // 引用 Spline 资源（Catmull-Rom / Bezier）
  autoOrientation: bool                // 是否自动沿路径切线朝向
  lookAtTarget: Entity?               // 可选：相机始终注视的目标
  positionOnTrack: float              // 0-1 在路径上的位置（由 Sequencer 驱动）
  
  // 运行时输出
  GetPositionAt(t: float) → float3
  GetTangentAt(t: float) → float3
  GetUpAt(t: float) → float3

Spline 资源结构:
  Spline:
    type: CatmullRom | Bezier | Linear
    closed: bool
    controlPoints: SplinePoint[]
    SplinePoint:
      position: float3
      tangentIn: float3   // Bezier 入切线
      tangentOut: float3  // Bezier 出切线
      roll: float         // 在该点的侧滚角
```

**Sequencer 驱动**：Dolly Track 的 `positionOnTrack` 属性由 Sequencer 的 Float Track 写入，支持关键帧插值和缓动曲线。

**Dolly + 其他 Rig 组合**：
```
// 推轨 + 摇臂
Entity "CinematicCamera":
  - DollyTrack { spline: "track_01" }
  - CraneRig { armLength: 5.0, pivotAngle: 30° }
  - Camera { ... }
  // 相机沿轨道移动，同时有摇臂升降
```

### 2. Crane Rig（摇臂）

模拟物理摇臂：绕 pivot 点旋转的臂 + 相机挂在臂末端。

```
Component CraneRig:
  pivot: float3                    // 摇臂底座位置（世界空间）
  armLength: float                 // 臂长
  armAngle: float                  // 臂的俯仰角（水平=0°, 向上为正）
  turretYaw: float                 // 底座的偏航旋转
  cameraRoll: float               // 相机自身侧滚
  heightOffset: float             // 相机从臂末端的额外高度偏移

  // 运行时计算
  GetCameraPosition() → float3:
    // 臂末端位置 = pivot + (turretYaw 方向) * (armLength * cos(armAngle), armLength * sin(armAngle))
    // 相机位置 = 臂末端 + (0, heightOffset, 0)
    // 相机朝向 = (turretYaw 方向) 往下看向 pivot
```

**典型用途**：升降镜头、环绕镜头、从高空俯冲。

### 3. Steadicam Rig（稳定器）

模拟 Steadicam 稳定器——相机跟随目标但带有惯性阻尼和弹簧回位。

```
Component SteadicamRig:
  followTarget: Entity
  springStrength: float            // 弹簧强度（越大跟随越紧）
  damping: float                   // 阻尼系数（越大越稳定）
  mass: float                      // 模拟质量
  maxDisplacement: float          // 最大偏移距离（硬限制）
  
  // 噪声模拟
  handheldNoise: NoiseSettings?   // 手持微颤（可叠加 Cinemachine noise）
  
  // 预测
  predictionTime: float           // 前瞻时间（基于目标速度预测位置）
  
  // 运行时状态（内部）
  currentVelocity: float3         // 当前速度
  currentOffset: float3           // 当前偏移
```

**物理模拟模型**（弹簧-阻尼-质量系统）：

```
SteadicamSystem:
  predictedPos = target.position + target.velocity * predictionTime
  targetOffset = predictedPos - camPosition  // 理想偏移
  
  // 弹簧力：F_spring = -springStrength * (currentOffset - targetOffset)
  // 阻尼力：F_damping = -damping * currentVelocity
  
  acceleration = (F_spring + F_damping) / mass
  currentVelocity += acceleration * dt
  currentOffset += currentVelocity * dt
  
  // 硬限制
  currentOffset = clampLength(currentOffset, 0, maxDisplacement)
  
  camPosition = followTarget.position + currentOffset
```

**Camera Shake 集成**：Steadicam 的 `handheldNoise` 和 CameraShake Component 可以同时存在，两者的偏移量叠加。手持噪声提供持续的低振幅微颤，CameraShake 提供事件驱动的强震动。

**Rig 在 Sequencer 中的创编**：

```
Sequencer 中创编 Rig:
  1. 在 Sequencer 时间线上添加 Camera Track
  2. 在 Camera Track 中创建 Rig 子轨道:
     - 添加 DollyTrack 子轨道 → 关键帧 positionOnTrack
     - 添加 CraneRig 子轨道 → 关键帧 armAngle, turretYaw
     - 添加 SteadicamRig 子轨道 → 关键帧 springStrength, damping
  3. 预览：Sequencer 支持实时预览 Rig 动画
  4. 导出：Rig 参数作为动画曲线烘焙到 Camera Track
```

---

## 相机碰撞

防止相机穿入墙壁/地面——相机被几何体遮挡时，自动推进相机到有效位置。

### 碰撞检测模型

```
CameraCollision Component:
  enabled: bool
  collisionLayers: uint32           // 哪些层视为碰撞体
  probeRadius: float                // 检测球体半径（默认 0.2）
  minCollisionDistance: float       // 相机距碰撞面最小距离（skin width）
  smoothingSpeed: float             // 碰撞响应平滑速度
  recoverySpeed: float              // 离开碰撞区域后的恢复速度
  
  // 多层检测
  multiSample: bool                 // 是否采样多个方向检测
  sampleCount: int = 4             // 采样射线数（均匀分布在相机-目标锥体中）
```

### 碰撞检测流程

```
TPSCameraCollisionSystem:
  1. 计算理想相机位置:
     idealPos = target.position + offset - forward * desiredDistance
  
  2. 碰撞检测（多层策略）:
     a. 主检测: SphereCast(origin=targetPos, direction=toCamera, radius=probeRadius, distance=desiredDistance)
        → 若未碰撞: cameraPos = idealPos, 完成
        → 若碰撞: 记录 hitDistance, 继续
    
     b. 多采样检测 (if multiSample):
        - 在 targetPos→idealPos 的方向周围生成 sampleCount 条射线（锥形分布）
        - 取所有碰撞中的最近距离作为安全距离
    
     c. 计算安全位置:
        safeDistance = min(hitDistance, desiredDistance) - probeRadius - minCollisionDistance
        safePos = targetPos + direction * safeDistance
  
  3. 平滑移动:
     - 推入: currentDistance = lerp(currentDistance, safeDistance, smoothingSpeed * dt)
     - 恢复: if safeDistance > currentDistance:
              currentDistance = lerp(currentDistance, desiredDistance, recoverySpeed * dt)
  
  4. 回退补偿:
     - 若相机穿透了碰撞体（极端情况，如 teleport）→ 立即 snap 到安全距离
```

---

## 遮挡透明度

当目标（如玩家）被前景几何体遮挡时，自动将遮挡物变为半透明/透明，保证目标始终可见。

### 检测与响应

```
Component CameraOcclusion:
  enabled: bool
  transparencyTargets: Entity[]      // 要保证可见的目标实体
  occlusionLayers: uint32            // 哪些层的物体可以变透明
  fadeInSpeed: float                 // 变透明速度
  fadeOutSpeed: float                // 恢复不透明速度
  minAlpha: float                    // 最低透明度（0=完全透明, 0.2=保留一些可见性）
  ditherPattern: DitherType          // 抖动模式（避免硬切，可选）
  useSilhouette: bool                // 是否在透明物体上渲染轮廓线

DitherType:
  None          // 直接 alpha 混合
  Bayer4x4      // 4x4 Bayer 矩阵抖动
  BlueNoise     // 蓝噪声抖动（视觉效果最佳）
```

### 遮挡检测算法

```
CameraOcclusionSystem:
  每帧:
    1. 对每个 transparencyTarget:
       a. 从相机位置向 target 各顶点（或包围盒关键点）做多射线检测
       b. 收集所有与射线相交的 Renderable Entity（排除 target 自身）
       c. 从相机向 target 中心做一次 SphereCast → 收集相交实体
       d. 汇总：取并集，去重
    
    2. 管理遮挡物状态:
       对每个遮挡物 Entity:
         - 若为新遮挡 → 设置 MaterialOverride，targetOpacity = minAlpha，fadeProgress = 0
         - 若持续遮挡 → fadeProgress += fadeInSpeed * dt → opacity 插值到 minAlpha
         - 若不再遮挡 → fadeProgress -= fadeOutSpeed * dt → opacity 插值回 1.0
         - 当 opacity >= 0.99 → 移除 MaterialOverride

    3. 材质覆盖实现:
       occlusionMaterial = 原材质 + alphaBlend(true) + alpha(animatedOpacity)
       应用 DitherPattern（若启用）以避免半透明排序问题
```

---

## 相机取景（Framing）

为对话系统和过场动画提供自动构图能力。定义构图规则，相机自动调整以匹配规则。

### 构图规则

```
FramingRule 枚举:
  RuleOfThirds       // 三分法：主体在交叉点
  Headroom           // 头顶留白：主体在画面上方 1/3
  LookSpace          // 视线空间：主体偏向视线反方向
  CenterFramed       // 居中构图
  TwoShot            // 双人镜头：两人均在画面约束内
```

### Framing Component

```
Component CameraFraming:
  rule: FramingRule
  target: Entity                     // 构图主体
  
  // 三分法 / Headroom / 视线空间共用参数
  screenPosition: float2 = (0.5, 0.33) // 目标在屏幕上的目标位置（归一化坐标）
  framingDamping: float              // 构图调整阻尼
  
  // 约束
  minFOV: float
  maxFOV: float
  minDistance: float
  maxDistance: float
  
  // 双人镜头扩展
  secondaryTarget: Entity?
  groupFramingPadding: float = 0.1  // 屏幕边缘 padding（归一化）
```

### 自动构图算法

```
CameraFramingSystem:
  1. 计算 target 在屏幕上的当前位置:
     screenPos = WorldToScreen(target.position, camera.ViewProj)
  
  2. 计算目标屏幕位置:
     if rule == RuleOfThirds:
       targetScreenPos = (0.33, 0.33) 或 (0.66, 0.33) 取决于 target 朝向
     elif rule == Headroom:
       targetScreenPos = (0.5, 0.3)
     elif rule == LookSpace:
       lookDir = target.forward
       horizontalBias = lookDir.x > 0 ? 0.4 : 0.6  // 视线方向留更多空间
       targetScreenPos = (horizontalBias, 0.4)
     elif rule == CenterFramed:
       targetScreenPos = (0.5, 0.5)
     elif rule == TwoShot:
       // 确保两个 target 都在画面内
       bounds = BoundsFromTargets(target, secondaryTarget)
       // 调整 FOV 和位置使包围盒在屏幕约束内
  
  3. 计算相机调整量:
     screenError = targetScreenPos - screenPos
     worldDelta = ScreenToWorldDelta(screenError, camera, targetDistance)
     
     // 平滑调整相机位置/旋转
     camera.position += worldDelta * framingDamping * dt
     
     // FOV 调整（若 target 太大或太小）
     targetScreenSize = ProjectedSize(target.bounds, camera)
     if targetScreenSize > screenSize * 0.6: FOV 增大
     if targetScreenSize < screenSize * 0.1: FOV 减小
```

**在 Sequencer 中使用**：Framing Rule 可作为 Camera Track 的属性关键帧，在对话序列中自动切换构图。

---

## Field of View 效果

### 动态 FOV

```
FOV Modifier 叠加模型:
  基础 FOV = Camera.fov
  
  叠加源（所有活跃源加权）:
    - 速度 FOV: 角色移动越快，FOV 越大（速度感）
    - ADS FOV: 瞄准时 FOV 减小（放大感，等效于变焦）
    - 过场 FOV: Sequencer 直接控制
    - 伤害 FOV: 受伤瞬间 FOV 短暂突变
  
  最终 FOV = 基础FOV * speedMultiplier * adsMultiplier * cinematicMultiplier + damageKick
```

### FOV 修改器组件

```
Component CameraFOVModifier:
  mode: SpeedBased | ADS | DamageKick | Manual
  
  // SpeedBased
  speedMin: float                   // FOV 开始变化的最低速度
  speedMax: float                   // FOV 达到最大乘数的速度
  maxFOVMultiplier: float = 1.2     // 最大 FOV 乘数（速度最快时）
  
  // ADS
  adsFOVMultiplier: float = 0.5     // 瞄准时 FOV 乘数（0.5 = 2x 放大）
  adsTransitionSpeed: float         // 进入/退出 ADS 的过渡速度
  
  // DamageKick
  kickFOVDelta: float = 5.0         // FOV 突变量（度）
  kickDuration: float = 0.15        // 突变持续时间
  kickRecoveryTime: float = 0.3     // 恢复到正常 FOV 的时间
```

### FOV 插值

```
FOVInterpolationSystem:
  // 所有 FOV 修改器求值后，通过平滑插值应用
  currentFOV = expDecay(currentFOV, targetFOV, transitionSpeed, dt)
  
  // expDecay: 指数衰减插值，保证大范围变化时无 overshoot
  // 公式: current += (target - current) * (1 - exp(-transitionSpeed * dt))
```

### FOV 与投影矩阵的同步

```
当 FOV 变化时:
  1. 更新 Camera.fov
  2. 重新计算 Projection Matrix:
     Perspective: proj = PerspectiveMatrix(fov, aspect, near, far)
  3. 触发 Frustum 重建（供剔除用）
  4. 若 DOF 开启：FOV 变化也影响景深感知，需同步更新
```

---

## 相机堆叠与多相机渲染

### 渲染分类

不同目的的相机，渲染目标和 Flag 配置不同：

| 相机类型 | 渲染目标 | renderToTexture | 用途 |
|----------|----------|-----------------|------|
| Main Camera | Swapchain | null | 主游戏视图 |
| PiP Camera | RenderTexture | 分配的 RT | 画中画（后视镜、监控） |
| Shadow Camera | Shadow Map | 深度纹理 | 方向光 CSM 阴影 |
| Reflection Camera | Reflection Probe RT | 立方体贴图 | 反射探头捕获 |
| Editor Preview | ImGui 窗口 FB | 分配的 RT | 编辑器资产预览 |

### 相机 Render Flags

```
CameraRenderFlags (见 Camera Component 扩展):
  renderDepth: bool = true
  renderGBuffer: bool = true
  renderLighting: bool = true
  renderPostProcess: bool = true
  renderUI: bool = false
  shadowCaster: bool = false
  
  // 组合预设
  static FullRender: CameraRenderFlags   // 主相机默认
  static DepthOnly: CameraRenderFlags    // 阴影相机（depth=true, 其余=false, shadowCaster=true）
  static Preview: CameraRenderFlags      // 资产预览（depth+gbuffer+lighting, 无UI无后处理）
```

### 多相机渲染管线

```
渲染循环（每帧）:
  1. 收集所有活跃相机，分类:
     - ShadowCameras: 先渲染（填充 Shadow Maps）
     - ReflectionCameras: 渲染反射探头
     - SceneCameras: 主视图 + PiP
  
  2. Shadow Pass（对每个 ShadowCamera）:
     SetViewport(shadowMapSize, shadowMapSize)
     BindShadowMap(shadowCamera.renderToTexture)
     RenderDepthOnly(visibleMeshes, shadowCamera.ViewProj)
  
  3. Reflection Pass（对每个 ReflectionCamera）:
     RenderToCubemap(reflectionCamera.renderToTexture, visibleMeshes)
  
  4. Scene Pass（按 priority 排序的 SceneCameras）:
     for each camera:
       if camera.viewportRect != fullscreen: SetViewport
       FrustumCulling(camera.ViewProj)
       if camera.renderDepth: RenderDepthPrepass()
       if camera.renderGBuffer: RenderGBuffer()
       if camera.renderLighting: RenderLighting(shadowMaps)
       if camera.renderPostProcess: RenderPostProcess(blendedVolumeParams)
       if camera.renderToTexture: CopyToTexture(result, camera.renderToTexture)
  
  5. UI Pass（主相机或 UI 专用相机）:
     RenderUI(mainCamera.viewportRect)
  
  6. PiP 合成:
     // PiP 相机的 RenderTexture 作为 UI Image 或 quad 叠加
     for each pipCamera:
       DrawQuad(pipCamera.renderToTexture, pipCamera.viewportRect)
```

### PiP（Picture-in-Picture）

副相机渲染到 RenderTexture，再作为 UI Image 显示。

**PiP 配置**：
```
Component CameraPiP:
  renderTexture: RenderTexture     // 渲染目标纹理
  updateMode: EveryFrame | OnDemand | Throttled
  throttleFPS: float = 15         // Throttled 模式的目标帧率
  uiPosition: float2              // PiP 在屏幕上的归一化位置
  uiSize: float2                  // PiP 在屏幕上的归一化尺寸
  
  // OnDemand: 仅在场景变化或手动请求时重新渲染（节省性能）
```

---

## Debug Camera

开发与调试阶段的相机工具。

### Console Commands

```
camera.list                     // 列出场景中所有相机（名称、优先级、状态、位置）
camera.switch <name>            // 切换到指定相机
camera.switch_index <index>     // 按索引切换
camera.current                  // 显示当前活跃相机信息
camera.free                     // 切换到自由相机（编辑器调试用）
camera.shake <intensity> <duration>  // 测试震屏
camera.shake_list               // 列出所有活跃的震屏实例
camera.occlusion [on|off]       // 切换遮挡透明调试
camera.dof [on|off]             // 切换景深调试
camera.fov <value>              // 临时覆盖 FOV
camera.reset                    // 重置所有相机到默认状态
```

### 相机可视化

```
// 用 CVar 控制
cvar camera.debug_draw = true
cvar camera.debug_colors = {
  active:    (0, 1, 0, 1),   // 绿色 = 当前活跃相机
  inactive:  (1, 1, 0, 1),   // 黄色 = 非活跃相机
  disabled:  (1, 0, 0, 1),   // 红色 = 禁用相机
  blending:  (0, 1, 1, 1),   // 青色 = 正在混合
}

Debug Draw 内容:
  - Frustum 线框（按相机颜色）
  - 相机朝向箭头
  - LookAt 线（相机到目标）
  - Spline 路径预览（Dolly Track）
  - PostProcessVolume 边界框
  - Camera Zone 触发区域

// 过场路径预览
// 在 Sequencer 中选中 DollyTrack 时，在场景视口中绘制完整样条曲线 + 关键帧点
// Playhead 位置绘制当前帧的相机位置和朝向
```

---

## 相机与 Viewport

### 单相机

标准模式：一个 Viewport 绑定一个 Camera。

### 分屏

```
Component SplitScreen:
  mode: TwoPlayerHorizontal | TwoPlayerVertical | ThreePlayer | FourPlayer

每 Player 一个 Camera:
  Camera.viewportRect: (0, 0, 0.5, 1)  // 左半屏
  Camera.viewportRect: (0.5, 0, 1, 1)  // 右半屏
```

---

## 渲染管线的相机集成

```
每帧:
  1. 收集所有活跃 Camera
  2. 按 priority 排序
  3. 对每个 Camera:
     a. Set Viewport (如果分屏)
     b. Frustum Culling (用此 Camera 的 ViewProj)
     c. Render Scene (深度、GBuffer、光照、后处理)
     d. (如果 PiP) Render to Texture
  4. UI Pass (屏幕空间)
```

---

## Component 总结

| Component | 用途 |
|-----------|------|
| `Camera` | 基础相机参数（投影、FOV、剔除、渲染标志、渲染目标） |
| `FreeCamera` | 编辑器自由飞行模式 |
| `FPSCamera` | 第一人称 |
| `TPSCamera` | 第三人称跟随 |
| `OrbitCamera` | 轨道观察 |
| `VirtualCamera` | Cinemachine 式虚拟相机 |
| `CameraShake` | 震屏效果（Perlin/Recoil/Explosion/Rumble/Bump） |
| `CameraDOF` | 景深参数（Fixed / AutoFocus / TrackTarget） |
| `CameraFOVModifier` | FOV 动态修改器（速度/ADS/伤害） |
| `CameraCollision` | 相机碰撞推离 |
| `CameraOcclusion` | 遮挡透明检测与材质覆写 |
| `CameraFraming` | 自动构图（三分法/Headroom/LookSpace/双人镜头） |
| `CameraRenderFlags` | 渲染 Pass 控制标志 |
| `CameraPiP` | 画中画配置 |
| `SplitScreen` | 分屏配置 |
| `CameraZone` | 区域触发切换相机 |
| `PostProcessVolume` | 后处理参数体积（Box/Sphere/Convex） |
| `DollyTrack` | 推轨样条路径 Rig |
| `CraneRig` | 摇臂 Rig（arm + pivot + turret） |
| `SteadicamRig` | 稳定器 Rig（弹簧-阻尼-质量 + 预测） |
| `CameraMixer` | 相机混合控制器 (Singleton) |

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 相机是 ECS Entity | 统一数据模型、支持序列化/Prefab、编辑器中可选中操作 |
| 分相机类型 Component | 每种相机模式独立 Component，可组合（如 TPSCamera + CameraShake + CameraCollision + CameraFraming） |
| Cinemachine 式虚拟相机 | 工业验证的设计模式，灵活且强大 |
| 混合系统 | 平滑过渡提升品质感 |
| 分屏在 Renderer 层支持 | 避免上层复杂化 |
| 相机优先级解析 | 多相机场景（过场 + 游戏 + UI）需统一决议机制，优先级模型直观可预测 |
| Shake 系统独立 Component + 自动 Entity 生命周期 | 震屏是临时效果，自动创建销毁避免手动管理；类型分离（Perlin/Recoil/Explosion）更精准 |
| PostProcessVolume 形状+混合距离 | Box/Sphere/Convex 覆盖常见场景；blendDistance 使 Volume 过渡平滑；全局默认 Volume 保证始终有后处理参数 |
| Dolly/Crane/Steadicam 作为 Rig Component | 过场序列需要可创编的相机装配；分离 Rig 与 Camera 便于组合和重用 |
| 遮挡透明用材质覆写而非修改原资产 | 非破坏性；运行时临时修改；离开遮挡自动恢复，无需持久化 |
| 碰撞多层检测（主 SphereCast + 多采样） | 单条射线可能在薄墙旁漏检；多采样提高稳定性但成本低 |
| Debug Camera 用 CVar + 可视化 | 引擎开发阶段需要快速调试相机行为；运行时可通过 Console 切换相机 |
| FOV 动态修改器分离于 Camera 基础 FOV | 基础 FOV 是相机属性，动态修改（速度/ADS/伤害）是运行时叠加效果，分离避免混淆 |
| Camera Framing 独立 Component | 对话和过场需求驱动；构图规则可复用在不同相机上；Sequencer 可通过关键帧切换规则 |
| CameraRenderFlags 按 Pass 细分 | 不同用途相机（主视图/阴影/反射）需渲染不同 Pass；flag 组合比独立 Camera 类型更灵活 |

---

## 被依赖

- `03c-rendering-scene.md` — 渲染使用相机矩阵（View/Proj）
- `05-scene-world.md` — 剔除使用相机 Frustum
- `22-sequencer.md` — Sequencer 控制相机切换和动画
- `11-editor.md` — 编辑器相机操作
- `04-ecs.md` — ECS System 使用相机做视口剔除
- `13-runtime-ui.md` — PiP 相机的 RenderTexture 作为 UI Image 显示
- `07-physics.md` — 相机碰撞检测使用物理 SphereCast
- `01-platform.md` — 相机控制使用 Input.GetAction() / Input.GetMouseDelta()
