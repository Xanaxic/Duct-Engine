# L4: Resource Management

## 职责

管理引擎中所有非代码资产（纹理、模型、音频、Shader 等）的全生命周期：导入 → 处理 → 存储 → 加载 → 卸载 → 缓存。

## 依赖

- `02-core-foundation.md` — File I/O（VFS）、Memory、Job System、Logging
- `03-rendering.md` — GPU 资源（纹理、Mesh、Material）的实际创建
- `04-ecs.md` — 资源引用通过 Handle 存于 Component

---

## 核心概念：Asset Pipeline

```
  源文件 (.fbx .png .gltf .wav)
        │
   [Import]  读取源文件 → 引擎中间格式
        │
   [Cook]    平台优化 → 运行时格式（纹理压缩、Mesh 优化、Shader 编译）
        │
   [Runtime]  资源加载、缓存、卸载
```

---

### Import 阶段

| 源格式 | 中间格式 | 导入库 |
|--------|---------|--------|
| `.fbx` / `.gltf` / `.obj` | Engine Mesh Format | assimp / cgltf |
| `.png` / `.jpg` / `.hdr` | Engine Texture Format | stb_image |
| `.wav` / `.ogg` / `.mp3` | Engine Audio Format | miniaudio / stb_vorbis |
| `.glsl` / `.hlsl` | SPIR-V | shaderc / DXC |

### Cook 阶段

对中间格式进行平台优化处理：

| 资源类型 | Cook 处理 |
|---------|----------|
| Texture | BC1-BC7 压缩、Mipmap 生成、Cube/2D Array 打包 |
| Mesh | 顶点去重、索引优化（顶点缓存优化）、Quantization（FP32→FP16）、生成 AABB/Sphere |
| Shader | 变体编译（所有 define 组合）→ SPIR-V 字节码 |
| Audio | 转码为引擎运行时格式（可选压缩） |

**Cook 输出**：运行时 Bundle 文件。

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
- Fallback 资源：加载失败时返回默认（粉色棋盘格/默认 cube）

---

## 异步加载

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

### 优先级系统

| 优先级 | 用途 |
|--------|------|
| Critical | 当前帧立即需要的（如玩家角色） |
| High | 近景物体、UI |
| Medium | 中景物体 |
| Low | 远景、预加载 |

**距离优先级**：离相机越近，优先级越高。

### 流式加载

大型世界分区域动态加载：

```
WorldStreamer:
  └─ 跟踪所有 LoadRegion（每个区域关联资源列表）
  └─ 根据相机位置决定加载/卸载
  └─ 维护加载队列（距离排序）
```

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

## 被依赖

- `03-rendering.md` — 渲染通过 Resource Handle 引用纹理/Mesh
- `05-scene-world.md` — 场景 Component 持有 Resource Handle
- `07-physics.md` — 物理碰撞 mesh 作为资源
- `08-animation.md` — 动画数据作为资源
- `09-audio.md` — 音频作为资源
- `11-editor.md` — 编辑器 Asset Browser 管理资源
