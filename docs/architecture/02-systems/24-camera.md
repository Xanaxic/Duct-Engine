# L6: Camera System

## 职责

提供多种相机类型、相机混合、相机特效（震屏、景深自适应）、以及过场相机支持。相机本质是 ECS Entity + Camera Component。

## 依赖

- `04-ecs.md` — Camera Component、Camera System
- `03c-rendering-scene.md` — 渲染使用相机矩阵（View/Proj）
- `05-scene-world.md` — Transform 层级（相机可挂在 Entity 下）
- `02-core-foundation.md` — Math（投影计算）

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
```

**渲染使用**：Rendering System 每帧选择最高优先级的活跃 Camera，读取其 View 和 Projection 矩阵。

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

---

## 相机特效

### Screen Shake（震屏）

```
Component CameraShake:
  intensity: float
  duration: float
  frequency: float

实现: 每帧给 View Matrix 加一个随机偏移:
  offset = PerlinNoise(time * frequency) * intensity * fadeout
```

### 自适应景深

```
相机自动调节 DOF 参数:
  1. Raycast 从相机到屏幕中心 → 获取焦点距离
  2. focusDistance = 碰撞点距离
  3. aperture = f(story) 或手动
```

### Post-Processing Volume Blend

相机进入不同的 Post-Processing Volume 时，后处理参数平滑混合：
- Bloom 强度
- Color Grading LUT
- Vignette
- Exposure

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

### Picture-in-Picture (PiP)

副相机渲染到 RenderTexture，再作为 UI Image 显示。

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
| `Camera` | 基础相机参数（投影、FOV、剔除） |
| `FreeCamera` | 编辑器自由飞行模式 |
| `FPSCamera` | 第一人称 |
| `TPSCamera` | 第三人称跟随 |
| `OrbitCamera` | 轨道观察 |
| `VirtualCamera` | Cinemachine 式虚拟相机 |
| `CameraShake` | 震屏效果 |
| `SplitScreen` | 分屏配置 |
| `CameraMixer` | 相机混合控制器 (Singleton) |

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 相机是 ECS Entity | 统一数据模型、支持序列化/Prefab、编辑器中可选中操作 |
| 分相机类型 Component | 每种相机模式独立 Component，可组合（如 TPSCamera + CameraShake） |
| Cinemachine 式虚拟相机 | 工业验证的设计模式，灵活且强大 |
| 混合系统 | 平滑过渡提升品质感 |
| 分屏在 Renderer 层支持 | 避免上层复杂化 |

---

## 被依赖

- `03c-rendering-scene.md` — 渲染使用相机矩阵
- `05-scene-world.md` — 剔除使用相机 Frustum
- `22-sequencer.md` — Sequencer 控制相机切换和动画
- `11-editor.md` — 编辑器相机操作
