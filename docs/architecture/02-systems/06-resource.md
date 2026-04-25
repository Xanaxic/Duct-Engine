# L4: Resource Management

## 职责

管理引擎中所有非代码资产（纹理、模型、音频、Shader 等）的全生命周期：导入 → 处理 → 存储 → 加载 → 卸载 → 缓存。

## 依赖

- `02-core-foundation.md` — File I/O（VFS）、Memory、Job System、Logging
- `03b-gpu-resource-bridge.md` — GPU 资源（纹理、Mesh、Material）的实际创建
- `03a-rendering-rhi.md` — RHI 层 Buffer/Texture 创建
- `04-ecs.md` — 资源引用通过 Handle 存于 Component

---

## 核心概念：Asset Pipeline

```
  源文件 (.fbx .png .gltf .wav)
        │
   [Import]  读取源文件 → 引擎中间格式 (.ductasset)
        │
   [Cook]    平台优化 → 运行时格式 (.ductbundle)
        │
   [Runtime]  资源加载、缓存、卸载
```

---

## 资产管线阶段

资产管线分为三个阶段，每个阶段有明确的执行环境和职责边界。**Import 和 Cook 属于离线工具链，不在引擎运行时执行。运行时只消费 .ductbundle。**

### Stage 1 — Import（离线，Editor/CLI 工具）

- **执行环境**：Editor 或 CLI 工具，**不在运行时执行**
- **职责**：将源格式转换为引擎中间格式（`.ductasset`）
- **输入**：源文件（FBX, PNG, WAV, GLTF 等）
- **输出**：`.ductasset` 文件（引擎中间格式，保留人类可读元数据 + 二进制数据）
- **使用的库**：Assimp, stb_image, dr_wav, cgltf 等

| 源格式 | 中间格式 | 导入库 |
|--------|---------|--------|
| `.fbx` / `.gltf` / `.obj` | `.ductmesh` | assimp / cgltf |
| `.png` / `.jpg` / `.hdr` | `.ducttexture` | stb_image |
| `.wav` / `.ogg` / `.mp3` | `.ductaudio` | miniaudio / stb_vorbis |
| `.glsl` / `.hlsl` | `.ductshader` | shaderc / DXC |

**设计要点**：Editor 需要快速预览而不必执行完整 Cook。`.ductasset` 保留元数据供 Editor 检查和修改。

### Stage 2 — Cook（离线，构建工具）

- **执行环境**：CLI 构建工具，**不在运行时执行**
- **职责**：将 `.ductasset` 转换为优化的运行时格式（`.ductbundle`）
- **输入**：`.ductasset` 文件
- **输出**：`.ductbundle` 文件（二进制、压缩、GPU-ready）
- **使用的库**：zstd 压缩、GPU 特定优化工具

| 资源类型 | Cook 处理 |
|---------|----------|
| Texture | BC1-BC7 压缩、Mipmap 生成、Cube/2D Array 打包 |
| Mesh | 顶点去重、索引优化（顶点缓存优化）、Quantization（FP32→FP16）、Meshlet 生成、生成 AABB/Sphere |
| Shader | 变体编译（所有 define 组合）→ SPIR-V 字节码 |
| Audio | 转码为引擎运行时格式（可选压缩）、关键帧动画压缩 |

**设计要点**：`.ductbundle` 是单一二进制 Blob，支持内存映射（mmap），GPU-ready，运行时无需解析开销。

### Stage 3 — Runtime（运行时，Engine）

- **执行环境**：引擎进程（`duct_runtime` / `duct_editor`）
- **职责**：加载 `.ductbundle` 文件，管理资源生命周期
- **核心组件**：`ResourceHandle<T>`、`AssetRegistry`、异步加载系统
- **功能**：
  - 通过 VFS 加载 `.ductbundle` 文件
  - 异步加载 + GPU 资源创建（通过 GPU Resource Bridge）
  - 引用计数、缓存、热重载检测
  - 显式错误返回（加载失败时返回 `Err`，不自动回退；编辑器层可选 `UnwrapOr` 回退）

> **注意**：Import 和 Cook 属于离线工具链，不在引擎运行时执行。运行时只消费 .ductbundle。离线工具链的详细设计见 [待创建] tools/asset-pipeline.md。

---

### 资源标识：GUID

每个资源用 128-bit UUID 标识，**与文件路径解耦**。

```
AssetID = UUID("550e8400-e29b-41d4-a716-446655440000")
```

**为什么不用路径**：
- 路径变化时引用不失效
- 支持重命名/移动
- 多项目共享时无冲突

**路径映射**：
```
AssetRegistry:
  UUID → (sourcePath, cookedPath)
```

---

### Resource Handle

```
template<typename T>
ResourceHandle<T> {
    uint64_t id;  // 内部索引
}

// 使用
ResourceHandle<Texture> brickTexture = resources.Load<Texture>("brick_albedo");
```

**特性**：
- 类型安全（`Handle<Texture>` 和 `Handle<Mesh>` 不可混淆）
- 引用计数：内部追踪，资源无引用时自动卸载
- Debug 名称：`brick_albedo`（方便识别）
- 显式错误：`Get<T>(handle)` 返回 `Result<T&>`，失败时返回 `Err(AssetNotFound)` / `Err(AssetCorrupted)` / `Err(AssetNotReady)`，不自动回退

---

## 加载失败处理

按照 error-policy.md 的统一错误策略，资源加载失败返回显式错误：

```cpp
// 引擎底层 — 返回 Err
auto result = registry.Get<Texture>(handle);  // Result<Texture&>
if (!result) {
    // result.GetError() == ErrorCode::AssetNotFound
    // 或 ErrorCode::AssetCorrupted
    // 或 ErrorCode::AssetNotReady
    return result.GetError();
}
```

**引擎核心不自动回退** — `Get<T>()` 失败就是失败。不提供默认贴图、默认模型。

**编辑器层可选回退** — 编辑器或 Debug 视图可以显式调用：
```cpp
auto texture = registry.Get<Texture>(handle).UnwrapOr(EditorResources::ErrorTexture());
auto mesh    = registry.Get<Mesh>(handle).UnwrapOr(EditorResources::DefaultCube());
```

这些回退资源（ErrorTexture, DefaultCube）在 Editor 模块中定义，引擎核心不依赖它们。

**设计理由**:
- 静默回退掩盖真实问题，使资产管线 bug 难以发现
- 编辑器需要可视化缺失资源（粉红贴图），但引擎核心不应耦合编辑器资源
- 脚本调用 Get<T>() 失败时，Lua 层可以根据 error code 决定是否 fallback

---

## 异步加载（Stage 3 — Runtime）

以下异步加载机制属于 **Stage 3（Runtime）**，仅在引擎运行时执行。Import 和 Cook 阶段不使用此系统。

### 加载流程

```
LoadAsync<Texture>(path):
  1. 检查 Cache（已加载 → 立即返回 Handle）
  2. 创建 LoadRequest → 放入队列
  3. Job System 后台线程：
     a. VFS 读取文件 → 解压
     b. 解析格式 → 生成引擎中间数据
     c. 创建 GPU 资源（Upload Buffer → GPU Texture）
  4. 主线程回调 → 返回 Handle
```

### 线程模型

加载流程中各步骤的线程归属：

| 步骤 | 线程 | 说明 |
|------|------|------|
| 1. 检查 Cache | 主线程 | 快速哈希查找，无锁 |
| 2. 创建 LoadRequest | 主线程 | 分配请求结构，入队 |
| 3a. VFS 读取 + 解压 | Worker 线程 | Job System 后台执行 |
| 3b. 解析格式 | Worker 线程 | CPU 数据解析（无 GPU 交互） |
| 3c. GPU 资源创建 | 渲染线程 | 通过 Command Buffer 提交到 GPU |
| 4. 回调 | 主线程 | 返回 ResourceHandle，触发依赖资源加载 |

**设计要点**：
- GPU 资源创建在**渲染线程**执行（通过专门的 Transfer Queue），不阻塞主线程
- Worker 线程完成 CPU 处理后，将 GPU 创建任务提交到渲染线程的命令队列
- 主线程每帧处理固定数量的回调（默认 32 个），防止单帧回调过多导致卡顿

### 优先级系统

| 优先级 | 用途 |
|--------|------|
| Critical | 当前帧立即需要的（如玩家角色） |
| High | 近景物体、UI |
| Medium | 中景物体 |
| Low | 远景、预加载 |

**距离优先级**：离相机越近，优先级越高。

### 请求取消

每个 LoadRequest 包含一个原子取消标志。取消流程：
1. 调用 `CancelLoad(handle)` 设置取消标志
2. 如果请求尚未开始执行 → 立即从队列移除
3. 如果请求正在 Worker 线程执行 → 线程在下一个检查点中断
4. 如果 GPU 资源已创建 → 标记为"待释放"，下一帧由渲染线程回收
5. 已完成的请求不可取消

### 流式加载

大型世界分区域动态加载。**流式加载由 ECS 模块的 `WorldStreamingSystem` 驱动**（见 `04-ecs.md` "World Streaming 所有权" 章节），Resource 模块仅提供加载/卸载 API。

```
// ECS WorldStreamingSystem → 调用 Resource 加载区域资源
Resource::LoadRegion(RegionDesc) → Future<std::vector<ResourceHandle>>
Resource::UnloadRegion(RegionDesc) → void
```

ECS 通过 `LoadRegion` 加载每个 Sector 的资产列表，并通过 `UnloadRegion` 释放离开范围的资源。Resource 本身不做距离判断、不维护加载队列——这些由 ECS 管理。

---

## 资源缓存

### 两级缓存

| 级别 | 位置 | 内容 |
|------|------|------|
| L1 (Hot) | 内存 + GPU | 当前活跃使用的资源 |
| L2 (Warm) | 内存（CPU） | 最近使用过的，保留在内存 |
| L3 (Cold) | 磁盘（Cooked Bundle） | 未加载 |

### 淘汰策略

- LRU（Least Recently Used）
- 内存预算：超过上限时淘汰 L2 中最久未访问的资源
- GPU 资源：特殊处理——延迟 2-3 帧释放（确保 GPU 完成使用）

---

## Bundle 格式

Cook 后的运行时打包格式：

```
Bundle (.ductbundle):
┌─────────────────────────────────┐
│  Header                         │
│    magic: "DUBD"                │
│    version: uint32              │
│    resourceCount: uint32        │
│    resourceTableOffset: uint64  │
├─────────────────────────────────┤
│  Resource Table                 │
│    ResourceEntry[]:             │
│      guid: UUID                 │
│      type: ResourceType enum    │
│      offset: uint64             │
│      size: uint64               │
│      compressedSize: uint64     │
│      flags: uint32              │
├─────────────────────────────────┤
│  Resource Blobs                 │
│    per-resource compressed data │
│    (zstd compressed)            │
└─────────────────────────────────┘
```

压缩：默认 zstd（快速解压 + 好压缩比），纹理单独压缩（BCn 不再二次压缩）。

---

## VFS 集成

资源加载不直接访问文件系统，而是通过 VFS：

```
VFS:
  Mount("/assets/", "cooked/textures.bundle")
  Mount("/assets/", "cooked/meshes.bundle")
  Mount("/assets/", "cooked/shaders.bundle")
  Mount("/assets/", "cooked/audio.bundle")

// 资源系统
resources.Load<Texture>("/assets/textures/brick_albedo")  // VFS 自动查找
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 128-bit UUID 标识资源（非路径） | 路径变化时引用不失效；支持重命名和移动；多项目共享无冲突 |
| 两级缓存（L1 GPU + L2 CPU 内存） | L1 零延迟（已在 VRAM），L2 快速回退（内存热缓存），L3 磁盘兜底 |
| zstd 压缩（非 LZ4） | zstd 压缩比显著优于 LZ4（~2x），解压速度可接受；纹理 BCn 不再二次压缩 |
| 异步加载 + 优先级队列 | 主线程不被 I/O 阻塞；距离优先级确保近景资源优先加载 |
| GPU 资源在渲染线程创建 | 遵循 Vulkan 线程安全模型；避免 Worker 线程直接操作 VkDevice |
| 引用计数自动卸载 | 无手动释放，无悬垂指针；延迟 2-3 帧释放 GPU 资源确保 GPU 完成使用 |
| 显式错误返回（不自动回退） | 引擎核心 `Get<T>()` 失败返回 `Err`，不提供默认贴图/模型；编辑器层可显式 `UnwrapOr(ErrorTexture)` 做可视化回退。静默回退掩盖真实问题，使资产管线 bug 难以发现 |
| 三阶段管线（Import→Cook→Runtime） | 职责分离：Import 处理格式多样性，Cook 处理平台优化，Runtime 只负责加载。Import/Cook 永远不触碰运行时内存 |
| .ductasset 作为中间格式 | Editor 需要快速预览而不必执行完整 Cook。.ductasset 保留元数据供 Editor 检查 |
| .ductbundle 作为运行时唯一格式 | 单一二进制 Blob，支持内存映射，GPU-ready。运行时无解析开销 |
| Import/Cook 作为离线工具运行，不在引擎进程内 | 避免在运行时中附带重型库（Assimp、压缩器等）。安全性：不受信的源资产永远不触碰引擎运行时内存 |

---

## 被依赖

- `03c-rendering-scene.md` — 渲染通过 Resource Handle 引用纹理/Mesh
- `05-scene-world.md` — 场景 Component 持有 Resource Handle
- `07-physics.md` — 物理碰撞 mesh 作为资源
- `08-animation.md` — 动画数据作为资源
- `09-audio.md` — 音频作为资源
- `11-editor.md` — 编辑器 Asset Browser 管理资源
