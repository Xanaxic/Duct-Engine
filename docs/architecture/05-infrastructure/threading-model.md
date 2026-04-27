# Threading Model — 多线程模型与所有权矩阵

## 职责

定义 Duct Engine 中所有线程的身份、优先级、所有权域、同步原语和对象迁移规则。本文档是线程相关决策的唯一权威来源——各模块文档中的线程描述均引用此处。

## 依赖

- `02-core-foundation.md` — JobSystem 实现（fiber-based M:N 调度、work-stealing、DAG 同步）
- `03a-rendering-rhi.md` — Vulkan 多队列架构、Timeline Semaphore、命令录制线程模型
- `03b-gpu-resource-bridge.md` — Upload Queue、Descriptor Allocator、Bindless Table 的线程安全策略
- `04-ecs.md` — System DAG 并行调度、ECB 延迟修改、组件组访问控制
- `06-resource.md` — 异步加载线程归属、GPU 资源创建线程约束
- `07-physics.md` — 固定物理步进线程模型
- `09-audio.md` — miniaudio 实时回调线程约束
- `12-application.md` — 游戏循环阶段划分
- `26-networking.md` — 网络线程与包处理

---

## 1. 线程定义 (Thread Definitions)

| Thread | Priority | Core Affinity | Purpose | Owns |
|--------|----------|---------------|---------|-------|
| **Main** | Normal | Core 0 | Game loop 驱动、ECS System 执行（非渲染）、输入处理、脚本 VM、资源回调分发 | ECS World, Input State, Lua State, Asset Registry |
| **Render** | High | Core 1 | Frame Graph 编译与执行、Command Buffer 录制、GPU 提交、Swapchain Present | RHI Device, Frame Graph, Command Pools, Descriptor Pools (frame), Bindless Table |
| **Job Workers (N)** | Normal | Cores 2..N-2 | Fiber-based work-stealing 池。ECS 并行 System、异步资产加载（VFS 读取 + 解压 + 解析）、Mesh 优化、Shader 编译 | Nothing（无状态），消费队列中的工作项 |
| **Transfer** | Normal | Any | 异步 GPU 上传（Staging → Device-Local）、纹理 Mip 生成 | Staging Ring Buffer, Transfer Command Buffers |
| **Audio** | Realtime | Core N-1 | miniaudio 设备回调——绝不阻塞、不加锁、不分配内存 | Audio Device, Audio Buffers |
| **Network** | Normal | Any | ENet 事件处理、包序列化/反序列化 | ENet Host, Packet Queues |
| **Physics (optional)** | Normal | Dedicated TBD | Jolt Physics 固定步进 1/60s。Phase 3 初期可与 Main 共享线程，后期可独立 | Physics World, BodyInterface |

### 线程数量配置

- Job Worker 数量 = `std::thread::hardware_concurrency() - 2`（保留 Main 和 Render 的物理线程），最小值 2
- Audio 线程由 miniaudio 内部管理，引擎不直接创建
- Network 线程在启用网络模块时创建，单机构建中不存在
- Physics 线程为可选，由 CVar `physics.dedicated_thread` 控制

---

## 2. 所有权矩阵 (Ownership Matrix)

每个引擎对象有且仅有一个 Owner 线程。其他线程的访问权限通过下表严格定义。

| Object | Owned By | Read Access | Write Access | Synchronization | ThreadSafetyLevel |
|--------|----------|-------------|--------------|-----------------|-------------------|
| ECS World | Main | Job Workers（read-only Query） | Main only（ECB 延迟至 sync point） | ECB queue + sync point barrier | TS_None |
| ECS component group | Main | Job Workers（concurrent read） | Main only（structural mutation） | Atomic group lock state | TS_ReadOnly |
| RHI Device | Render | Main（resource creation 通过代理队列） | Render only | Command queue submission fence | TS_None |
| Frame Graph | Render | None | Render only | 不共享——Render 线程独占 | TS_None |
| Swapchain | Render | Main（resize event 触发重建） | Render only | Resize flag + fence | TS_None |
| Staging Ring Buffer | Transfer | Render（flush check） | Transfer only | Ring fence per chunk | TS_None |
| Descriptor Pool (Frame) | Render | Render only | Render only | Per-thread sub-pools（无锁） | TS_None |
| Descriptor Pool (Global) | Render | Render only | Render only | Lightweight spinlock | TS_Mutex |
| Bindless Table | Render | Render only | Render only | Generation counter（ABA 保护） | TS_Atomic |
| Asset Registry | Main | Job Workers（async load read）, Render（GPU creation read） | Main（insert/remove） | rwlock（read-dominant） | TS_Mutex |
| Loaded Asset Data | Asset Registry | Job Workers（load writes）, Render（read for GPU creation） | Job Workers | Per-asset state machine: `Loading → Loaded → GPUResident` | TS_Atomic |
| Audio Device | Audio | None | Audio only | Lock-free ring buffer（Main → Audio） | TS_None |
| Input State (ActionMap) | Main | None | Main only | 不共享 | TS_None |
| CVar Store | Core Foundation | All（read via atomic snapshot） | Main（write, applies at frame start） | Snapshot apply at game loop boundary | TS_Atomic |
| Log Ring Buffer | Core Foundation | All（write via lock-free push） | All | Lock-free SPSC per thread → central ring | TS_Atomic |
| Network Host | Network | Main（read replicated state） | Network | Per-connection lock | TS_Mutex |
| Physics World | Physics (or Main) | Main（read transform） | Physics (or Main) | Double-buffer 或 sync point | TS_None |
| Pipeline Cache | Render | None | Render only | Background warmup via Job Worker → Render 提交 | TS_None |

---

## 3. ECS 并行执行 (ECS Parallel Execution)

### 调度模型

System DAG 决定哪些 System 可并发执行。调度器将 DAG 划分为拓扑桶（Topological Buckets），同一桶内的 System 互不冲突，可完全并行。

```
Bucket 0:  InputSystem, TimeSystem
Bucket 1:  AISystem, PlayerControllerSystem, GameplayLogicSystem  (并行)
Bucket 2:  PhysicsSystem, AnimationSystem                          (并行)
Bucket 3:  TransformSystem                                         (依赖 Bucket 2)
Bucket 4:  CullingSystem, LODSystem, RenderDataSystem             (并行)
```

### 系统级并行 within Group

- 每个 System 实例处理其 Query 匹配的组件组
- 多个 Job Worker 并发处理同一 System 的不同组件组
- 组件写访问追踪：`[const]` = read-only（N concurrent readers），non-const = exclusive writer
- Group lock：组件组有 atomic lock state → Worker 遇到 locked group 时跳过，尝试下一个

### ECB（Entity Command Buffer）延迟修改

- 结构性变更（Create/Destroy Entity, Add/Remove Component）不在 System 执行期间直接应用
- 所有变更排队到 ECB，在 sync point（所有 System 完成后）统一 Playback
- ECB 使用 thread-local 存储，避免 Worker 间竞争
- Playback 时合并冗余操作（同一帧内 `Add<A>` + `Remove<A>` → 抵消）

**ECB 合并示例**：以下展示同一帧内多个 System 对同一 Entity 产生的冗余 ECB 记录，以及 Playback 时的合并结果。

```cpp
// === 帧中 System 执行（各 Job Worker 写入 thread-local ECB） ===

// System A (Worker 0): 添加物理组件
ecb.AddComponent<PhysicsBody>(entity);       // ECB[0]: +PhysicsBody

// System B (Worker 1): 检测到无效状态，移除此实体
ecb.DestroyEntity(entity);                   // ECB[1]: Destroy(entity)

// System C (Worker 2): 尝试添加渲染组件（System 间通信延迟）
ecb.AddComponent<MeshRenderer>(entity);      // ECB[2]: +MeshRenderer

// === Sync Point: ECB Playback（Main 线程顺序合并） ===

// Merge 阶段：收集所有 thread-local ECB → 按 Entity 分组 → 按 Operation 排序
// Entity #42 的合并队列（原始顺序）：
//   [Worker0] +PhysicsBody
//   [Worker1] Destroy
//   [Worker2] +MeshRenderer

// 规则 1：Destroy 是终结操作——之前的 Add/Remove 全部抵消，之后的操作全部丢弃
// 规则 2：同一 Component 的 Add + Remove（任意顺序）→ 抵消（Net zero）
// 规则 3：同一 Component 的多次 Add → 保留第一个（Component 只添加一次）
// 规则 4：同一 Component 的多次 Remove → 保留第一个（已存在的 Component 可能来自上一帧）

// Playback 结果：
//   Entity #42 → Destroy（Worker1 的 Destroy 终结所有操作）
//   +PhysicsBody → 抵消（Destroy 之前）
//   +MeshRenderer → 丢弃（Destroy 之后）

// 另一个实体示例（无 Destroy）：
//   [Worker0] +Transform, [Worker1] +Transform, [Worker2] -Transform
//   Net result: 空操作（Add+Add+Remove → Remove 抵消 Add → 最终无变更）
```

合并规则总结：

| 操作序列 | 合并结果 | 规则 |
|----------|----------|------|
| `+A, +A` | `+A`（1 次） | 去重：Component 只能添加一次 |
| `+A, -A` | 空 | 抵消：净操作为零 |
| `-A, +A` | 空 | 抵消（Add 之后 Remove，或 Remove 之后 Add） |
| `+A, Destroy` | `Destroy` | Destroy 终结：之前操作全部抵消 |
| `Destroy, +B` | `Destroy` | Destroy 之后的操作全部丢弃 |
| `+A, +B, -A` | `+B` | 部分抵消：+A 和 -A 抵消，保留 +B |

**合并的性能意义**：在最坏情况下（大量粒子生成与销毁），ECB 合并可将 Playback 操作量减少 30-50%，避免对 EnTT registry 的冗余修改。

### 访问冲突规则

| System A | System B | 冲突？ | 调度 |
|----------|----------|--------|------|
| Read<T> | Read<T> | 否 | 并行 |
| Read<T> | Write<T> | 是 | 串行（A before B） |
| Write<T> | Write<T> | 是 | 串行 |
| Read<T> | Write<U> (T≠U) | 否 | 并行 |

---

## 4. 渲染线程同步 (Render Thread Synchronization)

### 时序图

```
Main Thread                         Render Thread
    ├─ PollEvents()                     ├─ (waiting for PreRender sync)
    ├─ BeginFrame()                     │
    ├─ Fixed Physics Step               │
    ├─ ECS Systems (parallel via Job)   │
    ├─ PreRender Stage                  │
    ├─ Flush ECB ──────────────────────→ ├─ Read ECS queries (read-only snapshot)
    │   Signal PreRender complete        ├─ Build Frame Graph
    │                                    ├─ Record command buffers (multi-thread via Secondary CB)
    │                                    ├─ Submit to GPU queues
    │                                    ├─ Signal frame fence
    ├─ (continue next frame logic)      ├─ Present
    ├─ Wait for frame fence (triple-buffered: skip if GPU not done)
    ├─ BeginFrame() ───────────────────→ ├─ BeginFrame() (acquire swapchain image)
```

### 关键决策

| 决策 | 理由 |
|------|------|
| **Triple buffering**：Main 最多领先 GPU 2 帧 | 最大延迟 2 帧（33ms @ 60fps）。CPU 永远不阻塞等待 GPU，吞吐量最大化 |
| **ECS 数据通过 read-only Query 共享** | Render 线程绝不写入 ECS 数据。Main 在 PreRender sync point 刷新 ECB 后，Render 读取一致性快照 |
| **PreRender sync point** | Main 刷新 ECB、应用 pending 变更、然后 signal Render 线程。这是每帧唯一的 Main↔Render 同步点 |
| **Resize 流程** | Main 设置 resize flag，Render 在 BeginFrame() 检测并重建 Swapchain。`vkDeviceWaitIdle` 在 Render 线程执行 |
| **Command Buffer 多线程录制** | 使用 Secondary Command Buffer，每个 Job Worker 录制一个，Main Command Buffer 通过 `vkCmdExecuteCommands` 统一提交 |

### GPU 队列同步

| Queue | 用途 | 同步机制 |
|-------|------|----------|
| Graphics | 渲染 Pass、后处理 | Timeline Semaphore 与 Compute/Transfer 同步 |
| Compute | 异步计算（遮挡剔除、光照剔除） | Timeline Semaphore → Graphics Queue wait |
| Transfer | 资源上传、Mip 生成 | Fence per upload chunk → Graphics Queue acquire |

### 4.1 Frame Fence Protocol（帧栅栏协议）

Triple buffering 使用三个栅栏循环使用，确保 Main 线程最多领先 GPU 2 帧，且永不阻塞等待。

```
Frame N:
    fenceIndex = N % 3
    WaitForFence(fence[fenceIndex])        // 等待 N-3 帧的 GPU 工作完成（若尚未完成）
    ResetFence(fence[fenceIndex])          // 回收该栅栏供当前帧使用
    AcquireSwapchainImage()                // 获取新的 swapchain image
    RecordCommandBuffers()                 // 录制本帧渲染命令
    Submit()                               // 提交到 GPU 队列
    SignalFence(fence[fenceIndex])         // 标记本帧 GPU 工作
    Present()                              // 呈现

Frame N+1:
    fenceIndex = (N+1) % 3
    WaitForFence(fence[fenceIndex])        // 等待 N-2 帧完成
    // ... Record, Submit, Signal, Present

Frame N+2:
    fenceIndex = (N+2) % 3
    WaitForFence(fence[fenceIndex])        // 等待 N-1 帧完成
    // ... Record, Submit, Signal, Present
```

关键属性：
- **最多 2 帧领先**：Main 线程在提交 Frame N+2 时，GPU 至少已完成 Frame N，因此 fence[N%3] 已就绪
- **零阻塞**：正常情况下 `WaitForFence` 立即返回（GPU 已完成 3 帧前的工作）
- **背压**：若 GPU 落后超过 2 帧，`WaitForFence` 阻塞直至追赶

---

## 5. 资源加载线程模型 (Asset Loading Thread Model)

### 流程图

```
Main Thread                    Job Workers              Render Thread
    ├─ RequestLoad(guid)
    │   └─ priority queue push
    ├─ (continue game update)
    │                              ├─ Pick from priority queue
    │                              ├─ Read file (VFS, I/O blocking — runs on fiber, not OS thread!)
    │                              ├─ Decompress (zstd)
    │                              ├─ Parse header → create CPU-side data
    │                              ├─ Signal "ReadyForGPU"
    │                                                 ├─ (next BeginFrame)
    │                                                 ├─ Process upload queue
    │                                                 ├─ Create GPU resources (texture, buffer via GPU Bridge)
    │                                                 ├─ Register Bindless slots
    │                                                 ├─ Signal "GPUResident"
    ├─ (next frame: asset is GPUResident, can be used)
    ├─ Resources.ProcessCallbacks()  ← 最多 32 个回调/帧
```

### 线程归属

| 步骤 | 线程 | 说明 |
|------|------|------|
| Cache 查找 | Main | 快速哈希查找，无锁 |
| LoadRequest 创建 | Main | 分配请求结构，入优先级队列 |
| VFS 读取 + 解压 | Job Worker | 在 fiber 上执行阻塞 I/O，不占用物理线程 |
| 格式解析 | Job Worker | CPU 数据解析，无 GPU 交互 |
| GPU 资源创建 | Render | 通过 Transfer Queue 提交到 GPU，遵循 Vulkan 线程安全模型 |
| 回调分发 | Main | `Resources.ProcessCallbacks()` 每帧最多 32 个 |

### 关键约束

- **GPU 资源创建仅在 Render 线程**：Worker 线程绝不直接调用 `vkCreate*` 或 `RHIDevice::Create*`。Worker 完成数据准备后，将 GPU 创建请求提交到 Render 线程的命令队列
- **每帧最多 32 个 GPU 资源创建回调**：防止批量加载时的帧率尖峰。超出部分延迟到后续帧
- **取消协议**：请求包含 atomic cancel flag。队列中的请求可立即移除；执行中的请求不可中断——完成后结果被丢弃
- **优先级**：LoadRequest 优先级 [0, 255]，Higher = sooner。相机可见资产获得优先级提升

#### 5.1 优先级队列调度算法

每个 LoadRequest 的基础优先级由资产类型和调用方指定。调度器在每帧取出请求前，根据相机位置动态调整可见资产的优先级：

```cpp
// 每帧在 Main 线程执行，Job Workers 取请求前
void AssetLoadQueue::BoostVisibleRequests(const Camera& camera, float deltaTime) {
    for (auto& request : pendingRequests) {
        // 阶段 1：计算资产 AABB 到相机视锥体的距离
        float dist = camera.FrustumDistanceToAABB(request.aabb);

        if (dist < 0.0f) {
            // 视锥体内：最大提升
            request.effectivePriority = std::min(255, request.basePriority + kFrustumBoost);
        } else if (dist < camera.farPlane * 0.3f) {
            // 近视野（远平面 30% 内）：线性提升
            float t = 1.0f - (dist / (camera.farPlane * 0.3f));
            request.effectivePriority = std::min(255,
                request.basePriority + static_cast<int>(kNearBoost * t));
        } else {
            // 远距离或不可见：使用基础优先级
            request.effectivePriority = request.basePriority;
        }

        // 阶段 2：紧急提升——已等待超过 2 秒的请求获得额外提升
        request.waitTime += deltaTime;
        if (request.waitTime > 2.0f) {
            request.effectivePriority = std::min(255,
                request.effectivePriority + kStarvationBoost);
        }
    }

    // 阶段 3：按 effectivePriority 降序排列
    std::sort(pendingRequests.begin(), pendingRequests.end(),
        [](const auto& a, const auto& b) {
            return a.effectivePriority > b.effectivePriority;
        });
}
```

关键常数（可通过 CVar 调整）：
| 常数 | 默认值 | 说明 |
|------|--------|------|
| `kFrustumBoost` | 80 | 视锥体内资产的优先级提升量 |
| `kNearBoost` | 50 | 近视野资产的最高优先级提升量 |
| `kStarvationBoost` | 30 | 长时间等待资产的紧急提升量 |
| 饥饿阈值 | 2.0s | 触发紧急提升的等待时间 |

### 资产状态机

```
Empty → Loading → Loaded → GPUResident
                   ↑         ↓
                   └─ (GPU creation queued, waiting for Render thread)
```

- `Loading`：Job Worker 正在读取/解压/解析
- `Loaded`：CPU 侧数据就绪，等待 GPU 资源创建
- `GPUResident`：GPU 资源已创建并注册到 Bindless Table，可正常使用

---

## 6. 物理线程模型 (Physics Thread Model)

### 固定步进与游戏循环集成

```
while (accumulator >= fixedTimestep) {
    World.Tick(fixedTimestep, Stage::PrePhysics);   // Main thread
    Physics.Step(fixedTimestep);                      // Main or dedicated Physics thread
    World.Tick(fixedTimestep, Stage::PostPhysics);   // Main thread
    accumulator -= fixedTimestep;
}
```

### 线程策略

| 模式 | 说明 | 适用阶段 |
|------|------|----------|
| **Inline（默认）** | Physics.Step() 在 Main 线程的固定步进循环内同步执行 | Phase 3 初期，简单可靠 |
| **Dedicated** | Physics 线程独立运行固定步进，Main 线程通过 double-buffer 读取结果 | Phase 3 后期，物理负载重时 |

### Jolt 内部线程模型

- Jolt 的 `BodyInterface` 是线程安全的，支持多线程并行查询
- Jolt 内部使用 Job System（可替换为 Duct JobSystem），碰撞检测和约束求解自动并行
- 物理步进本身是同步的——`Jolt::PhysicsSystem::Update()` 调用返回后结果才可用

### 数据同步

- **ECS → Jolt**：PrePhysics Stage 读取 ECS Transform/RigidBody，写入 Jolt Body 速度/力
- **Jolt → ECS**：PostPhysics Stage 读取 Jolt Body Transform，写回 ECS Transform Component
- **碰撞事件**：Jolt 回调 → 生成瞬态 `CollisionEvent` Component（一帧后清除）

---

## 7. 音频线程模型 (Audio Thread Model)

### 线程约束

miniaudio 设备回调运行在**操作系统管理的实时音频线程**上。此线程有严格约束：

| 约束 | 理由 |
|------|------|
| **绝不阻塞**（无 mutex、无 I/O） | 音频缓冲欠载导致可听见的爆音/卡顿 |
| **绝不分配内存** | 分配可能触发系统调用，延迟不可控 |
| **绝不调用引擎 API** | 避免锁竞争和重入问题 |

### 数据流

```
Main Thread                          Audio Thread (realtime)
    ├─ Audio.Play(clip)                  ├─ (callback: request N samples)
    ├─ Write to lock-free ring buffer ──→ ├─ Read from ring buffer
    ├─ Update spatial parameters         ├─ Apply volume/pan/distance attenuation
    ├─ Submit decoded PCM chunks         ├─ Mix into output buffer
    │                                    ├─ Return
```

### 流式播放

- 长音乐（> 5s）使用流式解码：Job Worker 解码 PCM 块 → 写入 lock-free ring buffer → Audio 线程读取
- 短音效（< 5s）完整加载为 PCM 缓冲，Audio 线程直接读取，无需 ring buffer

#### 7.1 环形缓冲区布局与尺寸

每个活跃语音（Active Voice）使用一个 lock-free SPSC 环形缓冲区，Main 线程写入、Audio 线程读取。

```
┌─────────────────────────────────────────────────────────┐
│ chunk 0 (256 samples) │ chunk 1 │ chunk 2 │ chunk 3 │   │  ← 4 × 256-sample 块
│ [L0][R0]...[L255][R255]│  ...    │  ...    │  ...    │   │  ← 立体声 interleaved
└─────────────────────────────────────────────────────────┘
   ↑ write cursor (Main)          ↑ read cursor (Audio)
```

**布局参数：**

| 参数 | 值 | 说明 |
|------|-----|------|
| 块大小 | 256 samples | 48kHz 下约 5.3ms 音频，平衡延迟与效率 |
| 块数量 | 4 | 4 块提供 ~21ms 缓冲，足以吸收调度抖动 |
| 每块字节数 | 2048 (256×2ch×4bytes) | 立体声 32-bit float PCM |
| 每语音总大小 | 8192 bytes (2048×4) | 4 块 × 2KB |
| 64 语音总内存 | ~512 KB | 典型场景最大并发语音数 |

**写入伪代码（Main 线程）：**

```cpp
// 写入一个 PCM 块到语音的环形缓冲区
bool WriteToVoiceRing(VoiceRingBuffer& ring, const float* pcm, int numSamples) {
    int writePos = ring.writeCursor.load(std::memory_order_relaxed);
    int readPos = ring.readCursor.load(std::memory_order_acquire);

    // 检查可用空间（未读的块数 < 4）
    int usedChunks = (writePos - readPos) / kChunkSize;
    if (usedChunks >= 4) return false;  // 缓冲区满，丢弃（避免阻塞 Audio 线程）

    // 写入数据（环形寻址）
    int ringOffset = (writePos % (kChunkSize * 4));
    std::memcpy(ring.data + ringOffset, pcm, numSamples * sizeof(float) * 2);

    // 推进写指针
    ring.writeCursor.store(writePos + numSamples * 2, std::memory_order_release);
    return true;
}
```

**读取伪代码（Audio 线程，miniaudio 回调中调用）：**

```cpp
// miniaudio 回调中调用，必须无锁无分配
void AudioCallback(ma_device* device, void* output, const void* input, ma_uint32 frameCount) {
    for (int voiceIdx = 0; voiceIdx < activeVoiceCount; ++voiceIdx) {
        VoiceRingBuffer& ring = activeVoices[voiceIdx];
        int readPos = ring.readCursor.load(std::memory_order_relaxed);
        int writePos = ring.writeCursor.load(std::memory_order_acquire);

        int available = writePos - readPos;
        int toRead = std::min(available, static_cast<int>(frameCount * 2));

        // 从环形缓冲区混合到输出（环形寻址）
        MixSamples(output, ring.data + (readPos % (kChunkSize * 4)), toRead, voiceGain[voiceIdx]);

        ring.readCursor.store(readPos + toRead, std::memory_order_release);
    }
}
```

---

## 8. 网络线程模型 (Network Thread Model)

### 线程职责

Network 线程独立运行 ENet 事件循环，处理连接管理、包收发和序列化。

```
Network Thread                      Main Thread
    ├─ ENet host service loop          ├─ (game logic)
    ├─ Process incoming events          │
    ├─ Deserialize → replicated state   │
    ├─ Serialize outgoing RPCs ←───────┤─ Game logic enqueues RPC
    ├─ Apply delta updates ───────────→ ├─ Read replicated state (next frame)
    ├─ Send packets                     │
```

### 同步机制

| 数据 | 方向 | 同步 |
|------|------|------|
| Incoming replicated state | Network → Main | Per-connection lock（写入端 Network，读取端 Main） |
| Outgoing RPC / state | Main → Network | Lock-free MPSC queue |
| Connection events (connect/disconnect) | Network → Main | Event queue（Main 在每帧 PollEvents 后处理） |

### 带宽预算

- 每帧带宽预算由 CVar `net.bandwidth_budget` 控制（默认 256 KB/s）
- Network 线程按 priority 排序待复制 Entity，超出预算的低优先级 Entity 跳过

---

## 9. 线程安全等级 (Thread Safety Levels)

所有引擎类型必须标注以下安全等级之一。Debug 构建中使用 `DUCT_ASSERT` 验证访问线程。

| Level | Name | Description | Example |
|-------|------|-------------|---------|
| `TS_None` | Thread-unsafe | 仅 Owner 线程可使用。Debug 模式下错误线程访问触发断言 | Swapchain, Input State, Frame Graph |
| `TS_ReadOnly` | Read-only sharing | 任何线程可读。Owner 线程在 sync point 可写 | ECS Component data（System 执行期间） |
| `TS_Atomic` | Lock-free atomic | 任何线程通过 atomic 操作读写 | CVar store, log counters, cancel flags |
| `TS_Mutex` | Mutex-protected | 持有 mutex 的线程可访问 | Asset Registry, ECB queue, Network connection |
| `TS_Immutable` | Immutable after construction | 构造完成后任何线程可读，永不修改 | Config data, static mesh vertex data（upload 后）, cooked asset blobs |

### 标注方式

```cpp
// 通过 concept 或 trait 在类型上标注
template<typename T>
struct ThreadSafety { static constexpr ThreadSafetyLevel value = TS_None; };

template<> struct ThreadSafety<ECSWorld>       { static constexpr ThreadSafetyLevel value = TS_None; };
template<> struct ThreadSafety<CVarStore>      { static constexpr ThreadSafetyLevel value = TS_Atomic; };
template<> struct ThreadSafety<AssetRegistry>  { static constexpr ThreadSafetyLevel value = TS_Mutex; };
```

#### 9.1 Debug 断言示例

每种安全等级在 Debug 构建中通过 `DUCT_ASSERT` 验证线程访问合法性。以下示例展示各等级的典型检查实现：

**TS_None** — 仅 Owner 线程可访问：

```cpp
template<typename T>
class Guarded<T, TS_None> {
    std::thread::id ownerThread;

public:
    void CheckAccess() const {
        DUCT_ASSERT_MSG(std::this_thread::get_id() == ownerThread,
            "TS_None violation: {} accessed from non-owner thread", typeid(T).name());
    }
};

// 使用示例
swapchain.AcquireNextImage();  // Debug: 断言调用线程 == Render 线程
```

**TS_ReadOnly** — 任何线程可读，仅 Owner 在 sync point 可写：

```cpp
template<typename T>
class Guarded<T, TS_ReadOnly> {
    std::atomic<int> readerCount{0};
    std::thread::id ownerThread;
    bool syncPointActive{false};  // 仅在 sync point 期间为 true

public:
    void BeginSyncPoint() { syncPointActive = true; }
    void EndSyncPoint()   { syncPointActive = false; }

    void CheckRead() const {
        // 任何线程可读，无需断言
        readerCount.fetch_add(1, std::memory_order_relaxed);
    }
    void CheckWrite() const {
        DUCT_ASSERT_MSG(std::this_thread::get_id() == ownerThread && syncPointActive,
            "TS_ReadOnly write violation: {} written outside sync point or by non-owner",
            typeid(T).name());
    }
};

// 使用示例
// System 执行期间：Workers 调用 componentData.Read() — OK
// PreRender sync point：Main 调用 componentData.Write() — OK
// 其他时间 Main 调用 componentData.Write() — ASSERT（不在 sync point）
```

**TS_Atomic** — 仅允许 `std::atomic` 成员访问：

```cpp
// TS_Atomic 类型的成员必须是 std::atomic<T>
// 编译期通过 concept 强制约束：
template<typename T>
concept AtomicMember = requires {
    typename T::value_type;  // std::atomic<T> 才有 value_type
};

// Debug 检查：验证所有成员字段都满足 AtomicMember concept
template<typename T>
constexpr bool all_members_are_atomic_v = /* 编译期自省所有成员 */;

static_assert(all_members_are_atomic_v<CVarStore>,
    "TS_Atomic type must contain only std::atomic members");

// 使用示例
cvarStore.values[hash].load(std::memory_order_acquire);  // OK — atomic 操作
cvarStore.values[hash] = 42;  // COMPILE ERROR — 非 atomic 赋值被 concept 阻止
```

**TS_Mutex** — 访问前必须持有 mutex：

```cpp
template<typename T>
class Guarded<T, TS_Mutex> {
    std::mutex mtx;
    std::thread::id currentHolder;  // Debug only: 追踪当前持有者

public:
    [[nodiscard]] auto Lock() {
        mtx.lock();
        DUCT_ASSERT_MSG(currentHolder == std::thread::id{},
            "TS_Mutex deadlock: {} already locked by another thread", typeid(T).name());
        currentHolder = std::this_thread::get_id();
        return std::unique_lock<std::mutex>(mtx, std::adopt_lock);
    }

    void CheckAccess() const {
        DUCT_ASSERT_MSG(currentHolder == std::this_thread::get_id(),
            "TS_Mutex violation: {} accessed without holding lock", typeid(T).name());
    }
};

// 使用示例
auto lock = assetRegistry.Lock();  // 获取互斥锁
assetRegistry.Insert(guid, asset); // OK — 持有锁
// lock 析构时自动释放
```

**TS_Immutable** — 仅在构造期间可写，之后只读：

```cpp
template<typename T>
class Guarded<T, TS_Immutable> {
    std::atomic<bool> finalized{false};

public:
    void CheckWrite() const {
        DUCT_ASSERT_MSG(!finalized.load(std::memory_order_acquire),
            "TS_Immutable violation: {} written after finalization", typeid(T).name());
    }
    void Finalize() {
        finalized.store(true, std::memory_order_release);
    }
    void CheckRead() const {
        DUCT_ASSERT_MSG(finalized.load(std::memory_order_acquire),
            "TS_Immutable violation: {} read before finalization", typeid(T).name());
    }
};

// 使用示例
config.LoadFromFile(path);  // 构造期间写入 — OK
config.Finalize();          // 锁定为只读
config.Get("key");          // 任何线程读取 — OK
config.Set("key", value);   // ASSERT — finalized 后不可写
```

---

## 10. 同步原语使用规范 (Synchronization Primitives)

| 原语 | 使用场景 | 所有权重 |
|------|----------|----------|
| **Atomic** (relaxed/acquire/release) | 计数器、状态标志、cancel flag、generation counter | 最轻——无内核参与 |
| **Spinlock** (with backoff) | 短临界区（< 100 cycles）：Descriptor GlobalPool、Bindless Table 更新 | 轻——用户态自旋 |
| **Mutex** (std::mutex / TracyLockable) | 长临界区：Asset Registry 写入、Network connection state | 中——可能内核调度 |
| **RWLock** (shared_mutex) | 读多写少：Asset Registry 读取 | 中——读者并发 |
| **Lock-free SPSC ring** | Audio buffer、Log buffer | 最轻——无锁 |
| **Lock-free MPSC queue** | Main → Network RPC queue、ECB per-thread → central merge | 轻——无锁 |
| **Fence** (RHIFence) | GPU → CPU 同步：upload chunk 回收、帧完成检测 | GPU 侧 |
| **Timeline Semaphore** | GPU ↔ GPU 同步：跨队列依赖、帧提交信号 | GPU 侧 |
| **Job Counter** | Job System 内部：WaitForCounter、DAG 依赖 | Job System |

### 选择原则

1. **优先使用 Atomic**——如果可以用 atomic flag/counter 表达，不用锁
2. **短临界区用 Spinlock**——持有时间 < 100 cycles，避免 mutex 的内核开销
3. **长临界区用 Mutex**——持有时间不确定，让 OS 调度其他线程
4. **读多写少用 RWLock**——读者并发，写者独占
5. **跨线程数据流用 lock-free queue**——生产者-消费者模式，避免锁
6. **GPU 同步只用 Fence / Timeline Semaphore**——CPU 侧原语对 GPU 无效

---

## 11. 游戏循环中的线程交互 (Game Loop Thread Interaction)

```
Frame N:
  Main Thread                              Render Thread              Job Workers
  ├─ PollEvents()                          ├─ (executing Frame N-2)   ├─ (idle or working)
  ├─ BeginFrame()                          │                          │
  │   └─ CVar snapshot apply               │                          │
  │   └─ Frame allocator reset             │                          │
  ├─ Fixed Physics (accumulator)           │                          │
  │   └─ Physics.Step() [inline mode]      │                          │
  ├─ World.Tick(PreUpdate)                 │                          │
  ├─ World.Tick(Update) ─────────────────────────────────────────────→ ├─ Parallel ECS systems
  ├─ World.Tick(PostUpdate)                │                          │
  ├─ World.Tick(PreRender)                 │                          │
  │   └─ Flush ECB                         │                          │
  │   └─ Signal PreRender complete ────────→ ├─ Read ECS snapshot     │
  │                                        ├─ Build Frame Graph      │
  │                                        ├─ Record cmd buffers ───→ ├─ Secondary CB recording
  │                                        ├─ Submit + Present       │
  │                                        ├─ Process upload queue   │
  │                                        ├─ GPU resource creation (≤32/frame)
  ├─ EndFrame()                            │                          │
  ├─ Resources.ProcessCallbacks()          │                          │
  └─ (frame N complete)                    └─ (frame N-2 GPU complete)
```

### 帧边界同步点

| Sync Point | 位置 | 作用 |
|------------|------|------|
| **BeginFrame** | 帧开始 | CVar snapshot 生效、Frame allocator 重置、Swapchain image acquire |
| **PreRender** | ECS 系统执行完毕 | ECB flush → Render 线程读取一致性快照 |
| **EndFrame** | 帧逻辑结束 | GPU fence check（triple-buffered，非阻塞）、资源回调处理 |

---

## 12. 反模式 (Anti-Patterns)

| ❌ 反模式 | 理由 | 正确做法 |
|-----------|------|----------|
| 在 Job 提交边界持有 mutex | 死锁风险——Worker fiber 挂起时持有锁，其他 Worker 无法获取 | 在 Job 提交前释放所有锁；或使用 lock-free 数据结构 |
| 在 Audio 实时线程分配内存 | 分配可能触发系统调用，延迟不可控 | 预分配所有 buffer，使用 lock-free ring 传递数据 |
| 从 Job Worker 调用 Vulkan 函数 | Vulkan per-device 操作非线程安全（无外部同步时） | 将 GPU 操作提交到 Render 线程的命令队列 |
| Render 线程写入 ECS 数据 | 破坏 ECS 所有权模型，导致数据竞争 | Render 线程仅通过 read-only Query 读取 |
| Main 线程阻塞等待 Render 线程 | 浪费 CPU 时间，增加帧延迟 | 使用 triple buffering，Main 不等待 GPU |
| 在非 Render/Transfer 线程创建 GPU 资源 | 违反 Vulkan 线程安全模型 | 通过代理队列提交到 Render 线程 |
| 跨帧持有 Spinlock | Spinlock 不让出 CPU，长时间自旋浪费核心 | Spinlock 仅用于 < 100 cycles 的短临界区，否则用 Mutex |
| 在 System 执行期间直接修改 ECS 结构 | 破坏迭代器安全，导致数据竞争 | 使用 ECB 延迟修改，在 sync point 统一 Playback |
| Physics 线程直接写 ECS Component | 跨线程写入破坏所有权模型 | Physics 写入 double-buffer，Main 在 PostPhysics Stage 同步到 ECS |
| Network 线程直接修改游戏状态 | 与 Main 线程逻辑竞争 | Network 写入 replicated state buffer，Main 每帧读取并应用 |

---

## 13. 常见并发模式 (Common Concurrency Patterns)

以下模式在 Duct Engine 中多处使用，形成并发设计的基础构件。

### 13.1 Double Buffering（双缓冲）— 物理 Transform 同步

**场景**：Physics 线程写入刚体 Transform，Main 线程读取用于渲染。两个线程以不同频率运行（Physics: 固定 60Hz，Main: 可变帧率）。

**模式**：维护两个 Transform 缓冲（Front/Back），Physics 写入 Back，Main 读取 Front。在同步点原子交换指针。

```
        Physics Thread (60Hz)              Main Thread (variable)
        ┌─────────────────┐                ┌─────────────────┐
Frame:  │ Write Back[0..N] │                │ Read Front[0..N] │
        │ Step 1/60s       │                │ Render entities  │
        │ Step 2/60s       │                │                  │
        │ Step 3/60s       │                │                  │
Sync:   │ ──Swap()──────── │ ──────────────→│ Front ↔ Back     │
        │ Write Back[0..N] │                │ Read Front[0..N] │
        └─────────────────┘                └─────────────────┘
```

```cpp
template<typename T>
class DoubleBuffer {
    T buffers[2];
    std::atomic<int> frontIndex{0};

public:
    // Physics 线程调用：获取写入缓冲
    T& GetWriteBuffer() {
        return buffers[1 - frontIndex.load(std::memory_order_acquire)];
    }

    // Main 线程调用：获取读取缓冲
    const T& GetReadBuffer() const {
        return buffers[frontIndex.load(std::memory_order_acquire)];
    }

    // Sync point（在 PreRender 或 PostPhysics Stage）调用：交换前后缓冲
    void Swap() {
        frontIndex.store(1 - frontIndex.load(std::memory_order_relaxed),
                         std::memory_order_release);
    }
};
```

**关键属性**：
- 写入端和读取端永不阻塞对方
- 交换是单条 atomic store，延迟 < 1ns
- 读取端总是看到一致的快照（不会读到半写入的数据）

### 13.2 Lock-free SPSC Ring（无锁单生产者单消费者环形缓冲区）— Audio → Main 事件

**场景**：Audio 线程产生事件（播放完成、缓冲区欠载警告），Main 线程消费。Audio 线程不能加锁、不能阻塞。

**模式**：固定大小的环形缓冲区，单生产者（Audio）在尾部写入，单消费者（Main）在头部读取。仅在 SPSC（单生产者单消费者）假设下无锁。

```cpp
template<typename T, size_t Capacity>
class SPSCRingBuffer {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be power of 2");
    static constexpr size_t kMask = Capacity - 1;

    T buffer[Capacity];
    alignas(64) std::atomic<size_t> writePos{0};  // 生产者推进，避免 false sharing
    alignas(64) std::atomic<size_t> readPos{0};   // 消费者推进，避免 false sharing

public:
    // Audio 线程调用（生产者）—— 无锁、无分配
    bool Push(const T& item) {
        size_t w = writePos.load(std::memory_order_relaxed);
        size_t r = readPos.load(std::memory_order_acquire);
        if (w - r >= Capacity) return false;  // 满
        buffer[w & kMask] = item;
        writePos.store(w + 1, std::memory_order_release);
        return true;
    }

    // Main 线程调用（消费者）—— 无锁、无分配
    bool Pop(T& item) {
        size_t r = readPos.load(std::memory_order_relaxed);
        size_t w = writePos.load(std::memory_order_acquire);
        if (r >= w) return false;  // 空
        item = buffer[r & kMask];
        readPos.store(r + 1, std::memory_order_release);
        return true;
    }
};
```

**关键属性**：
- 无锁、无内存分配、无限等待
- 64 字节对齐（`alignas(64)`）避免 false sharing
- 容量为 2 的幂次，使用位掩码代替取模运算
- Push/Pop 各只有 2 条 atomic 操作

### 13.3 Per-thread Pool + Global Merge（线程本地池 + 全局合并）— Descriptor 分配

**场景**：每个 Render 录制线程（Secondary CB）频繁分配 Descriptor，全局池的 spinlock 会成为瓶颈。

**模式**：每个 Worker 线程维护本地 Descriptor 子池，无锁分配。帧结束时将空闲 Descriptor 归并到全局池。

```
Frame N recording:
  Worker 0: [local pool 0] ── allocate/free (lock-free)
  Worker 1: [local pool 1] ── allocate/free (lock-free)
  Worker 2: [local pool 2] ── allocate/free (lock-free)

Frame N End:
  Merge free sets ──→ Global Pool  ←── 线程安全合并（轻量 spinlock）
```

```cpp
class DescriptorAllocator {
    struct LocalPool {
        std::vector<Descriptor> freeList;
        uint32_t allocCount = 0;
    };

    std::array<LocalPool, kMaxWorkerThreads> localPools;  // 按线程索引
    LocalPool globalFreeList;                               // 全局空闲列表
    SpinLock globalLock;

public:
    // Worker 线程调用（热路径：无锁）
    Descriptor Allocate(int workerIndex) {
        auto& pool = localPools[workerIndex];
        if (!pool.freeList.empty()) {
            auto desc = pool.freeList.back();
            pool.freeList.pop_back();
            return desc;
        }
        // 本地池空：从全局池批量获取（加轻量 spinlock，频率极低）
        return RefillFromGlobal(pool);
    }

    // Worker 线程调用（热路径：无锁）
    void Free(int workerIndex, Descriptor desc) {
        localPools[workerIndex].freeList.push_back(desc);
    }

    // 帧结束时 Render 线程调用（冷路径：加锁）
    void MergeAll() {
        std::lock_guard<SpinLock> lock(globalLock);
        for (auto& pool : localPools) {
            globalFreeList.freeList.insert(
                globalFreeList.freeList.end(),
                pool.freeList.begin(), pool.freeList.end());
            pool.freeList.clear();
        }
    }
};
```

**关键属性**：
- 热路径（Allocate/Free）完全无锁
- 仅 RefillFromGlobal 和 MergeAll 涉及锁，频率极低（每帧一次）
- 本地池大小可通过 CVar 调整：`rendering.descriptor_local_pool_size`

### 13.4 Read-Copy-Update（RCU）— CVar 快照

**场景**：CVar 值在游戏循环中被所有线程高频读取，但仅在帧边界写入。传统 RWLock 在读取极高频时成为瓶颈。

**模式**：维护两份 CVar 存储（Active / Pending）。所有读者无锁读取 Active 副本。写者修改 Pending 副本，在 BeginFrame 时原子地交换指针。

```cpp
class CVarStore {
    struct Snapshot {
        std::unordered_map<uint64_t, CVarValue> values;
    };

    Snapshot storage[2];
    std::atomic<Snapshot*> activeSnapshot;   // 所有读者通过此指针读取
    //                                   Pending = storage[1 - indexOf(active)]

public:
    CVarStore() {
        activeSnapshot.store(&storage[0], std::memory_order_release);
    }

    // 任何线程调用（无锁读取）
    CVarValue Get(uint64_t hash) const {
        Snapshot* snap = activeSnapshot.load(std::memory_order_acquire);
        auto it = snap->values.find(hash);
        return (it != snap->values.end()) ? it->second : CVarValue{};
    }

    // Main 线程在帧中任意时间调用（修改 Pending 副本）
    void Set(uint64_t hash, CVarValue value) {
        Snapshot* active = activeSnapshot.load(std::memory_order_acquire);
        Snapshot* pending = (active == &storage[0]) ? &storage[1] : &storage[0];
        pending->values[hash] = value;  // 在 pending 副本上修改，不影响读者
    }

    // BeginFrame 时 Main 线程调用（原子切换）
    void ApplyPendingChanges() {
        Snapshot* active = activeSnapshot.load(std::memory_order_relaxed);
        Snapshot* pending = (active == &storage[0]) ? &storage[1] : &storage[0];
        activeSnapshot.store(pending, std::memory_order_release);
        // 旧 active 副本现在变成新的 pending，下一帧可安全修改
    }
};
```

**关键属性**：
- 读取路径：单条 atomic load，延迟 < 1ns，完全无锁
- 写入路径：修改非活跃副本，不影响读者
- 切换代价：单条 atomic store
- 内存开销：双倍存储（CVar 数量通常 < 1000，开销可忽略）
- 缺点：写入不是即时可见，延迟到下一帧边界——这对 CVar 语义是合理的

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Main + Render 双线程架构 | 渲染与逻辑解耦，CPU 和 GPU 可并行工作。Triple buffering 消除等待 |
| Fiber-based Job System (M:N) | 大量轻量任务映射到少量物理线程，减少内核上下文切换。Fiber 挂起不阻塞物理线程 |
| ECS 所有权模型（Main owns, Workers read） | 避免细粒度锁，ECB 延迟修改保证迭代器安全，sync point 统一应用变更 |
| GPU 资源创建仅在 Render 线程 | Vulkan per-device 操作需要外部同步。集中创建避免多线程 Vulkan 调用的复杂性 |
| Audio 线程零锁零分配 | 实时音频线程的延迟要求（< 10ms buffer）不允许任何不可控延迟 |
| Network 线程独立 | 网络事件处理不应影响帧率。MPSC queue 解耦 Main 和 Network |
| Physics 可选独立线程 | Phase 3 初期物理负载低，inline 模式简单可靠。后期负载增加时可切换为 dedicated 模式 |
| 每帧 32 个 GPU 资源创建上限 | 防止批量加载时 GPU 创建命令堆积导致帧率尖峰。超出部分延迟到后续帧 |
| CVar snapshot at frame boundary | 避免运行中配置变更导致不一致行为。所有线程读取同一帧的 snapshot |
| Lock-free SPSC/MPSC 优先于 Mutex | 生产者-消费者模式是引擎中最常见的跨线程通信，lock-free 避免内核调度开销 |

---

## 被依赖

- **所有模块** — 线程安全标注和同步策略引用本文档
- `02-core-foundation.md` — JobSystem 实现遵循本文档定义的 Worker 线程模型
- `03a-rendering-rhi.md` — Render 线程和 GPU 队列同步遵循本文档
- `03b-gpu-resource-bridge.md` — Upload Queue 和 Descriptor 分配的线程策略遵循本文档
- `04-ecs.md` — ECS 并行调度和 ECB 模型遵循本文档
- `06-resource.md` — 异步加载线程归属遵循本文档
- `07-physics.md` — Physics 线程策略遵循本文档
- `09-audio.md` — Audio 实时线程约束遵循本文档
- `26-networking.md` — Network 线程模型遵循本文档
