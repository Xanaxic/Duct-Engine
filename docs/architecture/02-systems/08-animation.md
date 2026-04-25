# L6: Animation

## 职责

提供骨骼动画系统：动画数据存储、播放控制、混合过渡，以及 GPU 蒙皮。

## 依赖

- `04-ecs.md` — 动画相关 Component 和 System
- `03a-rendering-rhi.md` — GPU 蒙皮 Compute Shader（输出的蒙皮顶点 Buffer 由 SceneRenderer 通过 RHI 读取；Animation 不直接依赖 SceneRenderer）
- `06-resource.md` — 动画 Clip / Skeleton 作为资源加载
- `05-scene-world.md` — 动画驱动 Transform（可选，仅当骨骼驱动场景物体）

---

## 数据模型

### Skeleton

```
Skeleton:
  bones: Bone[]
  rootBoneIndex: uint32

Bone:
  name: string
  parentIndex: int32 (-1 = root)
  inverseBindMatrix: float4x4   // 模型空间 → 骨骼空间
```

**Skeleton 是资源**：多个模型可以共享同一骨架（前提骨骼结构一致）。

### Animation Clip

```
AnimationClip:
  name: string
  duration: float               // 秒
  fps: float                    // 采样帧率
  tracks: BoneTrack[]

BoneTrack:
  boneName: string
  translations: (time, float3)[]
  rotations: (time, quat)[]
  scales: (time, float3)[]
```

**数据压缩**：
- 位置：FP16 → 13 字节/关键帧
- 旋转：最小三分量四元数 → 压缩到 6 字节
- 缩放：FP16 → 13 字节/关键帧

### Animation Graph / State Machine

```
AnimationGraph = 资产

AnimationGraph:
  states: AnimState[]
  transitions: AnimTransition[]
  parameters: AnimParam[]

AnimState:
  name: string
  type: Clip | BlendTree | StateMachine (嵌套)
  clip: ResourceHandle<AnimationClip>   // type=Clip 时
  playbackSpeed: float
  looping: bool

AnimTransition:
  from: string
  to: string
  conditions: TransitionCondition[]
  blendDuration: float          // 过渡混合时间（秒）

TransitionCondition:
  paramName: string
  op: Equals | Greater | Less
  value: float | bool | int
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
```

### SkeletonPose（运行时计算，System 写入）

```
Component SkeletonPose:
  boneMatrices: float4x4[]      // 每帧骨骼变换矩阵（世界空间 × inverseBindMatrix）
```

### SkinnedMesh（GPU 蒙皮用）

```
Component SkinnedMesh:
  skeleton: ResourceHandle<Skeleton>
  mesh: ResourceHandle<Mesh>
  boneMatricesBuffer: BufferHandle  // GPU 端骨骼矩阵 buffer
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
```

### ComputeSkinnedMatrices

```
Stage: PostUpdate
After: EvaluateAnimGraph

逻辑:
  1. 遍历所有 SkeletonPose + SkinnedMesh
  2. 计算每根骨骼的 finalMatrix = bone.localTransform * parent.finalMatrix * bone.inverseBindMatrix
  3. 上传 boneMatrices buffer → GPU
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

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Compute Shader 蒙皮而非 VS 蒙皮 | 避免 Pass 间重复计算，后续可扩展至布料/GPU 粒子 |
| 动画数据在 ECS 中而非单独管理器 | 与 ECS 查询、序列化、脚本访问统一 |
| 压缩关键帧数据 | 内存可控，移动端兼容（即使当前只做 PC） |
| 状态机支持嵌套 | 支持复杂角色行为（如运动状态机内嵌武器状态机） |

---

## 后续扩展

- **IK**（Inverse Kinematics）：CCD / FABRIK 脚部贴地
- **Ragdoll**：动画 + 物理混合
- **Procedural Animation**：程序化生成动画（如 Look-At）

---

## 被依赖

- `07-physics.md` — Ragdoll 切换时需要动画+物理协调
- `10-scripting.md` — 脚本控制动画状态机参数（SetAnimParam）
- `11-editor.md` — 编辑器 Animation Preview、状态机可视化
