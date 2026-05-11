# L1: Core Foundation

## 职责

引擎的"标准库"——所有上层模块的公共基础设施。提供数学运算、内存管理、多线程调度、文件 I/O、日志、性能分析等通用能力。该模块旨在提供高性能、低开销且跨平台一致的基础组件，确保上层逻辑无需关心底层实现细节。Core Foundation 是 Duct Engine 的基石，其性能直接决定了引擎的整体运行效率。

## 依赖

- `01-platform.md` — 仅 File I/O 和 Threading 部分间接依赖平台抽象（如系统文件句柄、线程句柄、原子操作）。
- `05-infrastructure/error-policy.md` — `Result<T>` 类型定义、`ErrorCode` 枚举、`DUCT_ASSERT`/`DUCT_VERIFY` 宏。Result<T> 作为 L1 基础工具类型供所有上层模块使用。
- **外部库依赖**：
  - **zstd**：用于高效的资源压缩与解压。
  - **Tracy**：用于深度的性能分析与追踪。
  - **fmt**：用于类型安全的日志格式化。
  - **PCG / Xoshiro**：用于高质量的随机数生成。

---

## 模块划分

### 1. Math Library

**设计原则**：全部 `constexpr`、值类型（无虚函数）、列主序（Vulkan/GLSL 友好）、可选 SIMD 加速（SSE / NEON）。

#### 向量与矩阵 (Vectors & Matrices)

| 类型 | 成员 | 备注 |
|------|------|------|
| `float2`, `float3`, `float4` | xyz + w | 支持 Swizzle 操作 (如 `v.xy()`, `v.zzx()`)。`float4` 内存对齐至 16 字节。 |
| `int2`, `int3`, `int4` | xyz | 用于像素坐标、网格索引、体素坐标。 |
| `double2/3/4` | xyz | 用于高精度地理坐标、大世界坐标偏移 (Large World Coordinates)。 |
| `float3x3` | 旋转、法线变换 | 3x3 矩阵，主要用于纯旋转或缩放，节省内存。 |
| `float4x4` | 完整空间变换 | 4x4 矩阵，Model/View/Proj 变换的标准格式。 |

**列主序存储**：实现级约定以 `docs/engineering/math-conventions.md` 为准；当前 C++ 矩阵数组访问为 `m[column][row]`，内存为 `[col0, col1, col2, col3]`。这种布局与 Vulkan/GLSL 保持一致，确保 4×4 矩阵可按列主序直接传递给 GPU，无需在 CPU 端转置。

**基础运算**：
- 标量：`sqrt/invSqrt`、`pow/exp/log`、`sin/cos/tan`、`asin/acos/atan/atan2`、`floor/ceil/round/trunc/fmod`；默认遵循 `<cmath>` 的 domain 行为，安全 clamp 语义使用显式 `Safe*` API。
- 向量：`+ - * /`、`dot`、`cross`、`normalize`、`length`、`lerp`、`reflect`、`refract`、`min/max/clamp`、`abs`、`floor/ceil/round`，并提供常用标量 elementary 函数的逐分量 overload。
- 矩阵：转置 (Transpose)、逆 (Inverse)、行列式 (Determinant)、TRS (Translation, Rotation, Scale) 构造与分解。
- 投影：针对 Vulkan 的 Y-down 坐标系优化的 `lookAt`、`perspective`、`ortho`。

#### 四元数与双四元数 (Quaternions & Dual Quaternions)

- **四元数 (Quaternion)**：
  - **职责**：表示 3D 旋转。相比矩阵更节省空间（4 个 float vs 9/16 个），且插值（SLERP）更平滑。
  - **操作**：支持从轴角、欧拉角、旋转矩阵构造。提供共轭、逆、归一化等基础运算。
- **双四元数 (Dual Quaternion)**：
  - **职责**：表示刚体变换（旋转 + 位移）。
  - **优势**：在骨骼动画蒙皮中，双四元数插值能完美保持体积，避免线性混合蒙皮（LBS）在关节处产生的“糖果包装纸”扭曲。
  - **数学原理**：`DQ = q_real + ε * q_dual`，其中 `ε² = 0`。实部存储旋转，虚部存储位移信息（`q_dual = 0.5 * translation_quat * q_real`）。
  - **蒙皮应用**：在顶点着色器中，使用双四元数进行线性混合 (DLB)，然后将结果转换回矩阵或直接变换顶点位置。

#### 几何基元 (Geometric Primitives)

| 类型 | 职责 | 关键数据 |
|------|------|------|
| `AABB` | 轴对齐包围盒 | `min`, `max` 向量。 |
| `OBB` | 定向包围盒 | `center`, `extents`, `axes[3]`。 |
| `Sphere` | 包围球 | `center`, `radius`。 |
| `Capsule` | 胶囊体 | `LineSegment`, `radius`。常用于角色碰撞体。 |
| `Cylinder` | 圆柱体 | `bottom`, `top`, `radius`。 |
| `Cone` | 圆锥体 | `apex`, `direction`, `angle`, `height`。用于聚光灯裁剪。 |
| `Triangle` | 三角形 | `v[3]` 顶点。 |
| `Frustum` | 视锥体 | 6 个 `Plane` (Near, Far, Left, Right, Top, Bottom)。 |
| `Ray` | 射线 | `origin`, `direction`。 |
| `Plane` | 平面 | `normal`, `distance`。 |

#### 空间加速与相交测试 (Acceleration & Intersections)

- **相交测试库**：
  - **Ray vs Triangle**：采用 Möller-Trumbore 算法，无需预计算平面方程。
  - **Ray vs Capsule**：将问题简化为射线与线段的距离计算。
  - **Sphere vs Frustum**：通过计算球心到视锥体 6 个平面的带符号距离进行快速剔除。
  - **Swept AABB**：支持连续碰撞检测（CCD），预测两个移动物体在时间片内是否相交。
- **BVH (Bounding Volume Hierarchy)**：
  - **职责**：对大量几何体进行空间组织。
  - **构建**：支持基于 SAH (Surface Area Heuristic) 的启发式构建。SAH 通过评估分割平面的代价（`Cost = C_traversal + (Area_L/Area_Parent * N_L + Area_R/Area_Parent * N_R) * C_intersection`）来选择最优分割点。
  - **遍历**：非递归栈遍历，针对 SIMD 优化的节点布局（如 4-way 或 8-way BVH）。支持多线程并行构建。
  - **节点布局**：
    ```cpp
    struct BVHNode {
        float3 min;
        uint32_t leftChildOrFirstPrimitive;
        float3 max;
        uint32_t primitiveCount; // 0 表示内部节点
    };
    ```

#### SIMD 加速后端

- **架构**：通过 `duct::math::simd` 命名空间提供统一接口，利用 C++20 的 `std::experimental::simd` (或自定义包装) 实现。
- **支持后端**：
  - **SSE4.1 / AVX2**：针对现代 x86 CPU 优化。
  - **NEON**：针对 ARM 架构（如移动端、Apple Silicon）优化。
  - **Scalar Fallback**：纯 C++ 备选方案，确保在任何平台都能编译运行。
- **覆盖范围**：重点优化 4x4 矩阵乘法、大量向量的批量变换、AABB 批量裁剪、视锥剔除计算。
- **Fast Math**：近似三角函数、近似反平方根等放在显式 `duct::math::fast` 命名空间，不改变默认数学 API 的精确语义。
- **实现细节**：使用 `alignas(16)` 或 `alignas(32)` 确保内存对齐，利用 `_mm_load_ps` 等指令实现极速加载。

#### 随机数与噪声 (RNG & Noise)

- **随机数生成器 (RNG)**：
  - **PCG32**：默认的高质量、高速度随机数算法。其核心是线性同余生成器 (LCG) 配合输出置换函数 (Permutation Function)，具有极佳的统计特性。
  - **Xoshiro256+**：用于需要极长周期的场景，如大型程序化世界生成。
  - **特性**：支持种子设定（Seedable）、线程局部状态（Thread-local state），确保多线程下的确定性。
  - **分布函数**：提供均匀分布、正态分布、半球采样（Hemisphere Sampling）、圆盘采样（Disk Sampling）、余弦加权采样。
  - **低差异采样**：提供 Radical Inverse、Halton、Hammersley 等确定性序列，用于 TAA jitter、环境采样和离线/工具侧采样。
- **噪声函数**：
  - **Perlin Noise**：经典梯度噪声，用于地形生成。
  - **Simplex Noise**：更高性能、更少方向性伪影的噪声，适合实时生成。
  - **Worley (Cellular) Noise**：用于生成细胞状图案、石头缝隙、水面波纹。支持多层分形叠加 (FBM)。
  - **FBM (Fractal Brownian Motion)**：通过叠加不同频率和振幅的噪声，生成具有自相似性的复杂地形或云朵。

#### 曲线与样条 (Curves & Splines)

- **Catmull-Rom**：平滑插值曲线，经过所有控制点，常用于摄像机轨道和角色路径。支持张力 (Tension) 参数调节。
- **Cubic Bezier**：三阶贝塞尔，由起点、终点和两个控制点定义。用于 UI 动画曲线、路径编辑。
- **Hermite**：基于点和切线的插值，适合物理轨迹模拟和动画关键帧插值。支持 TCB (Tension, Continuity, Bias) 控制。

#### 颜色工具 (Color Utilities)

- **空间转换**：`LinearToSRGB()` / `SRGBToLinear()`。
- **色彩模型**：RGB ↔ HSV 转换，亮度 (Luminance) 计算。
- **HDR 支持**：处理超过 1.0 的颜色值，为后处理管线提供基础。支持多种 Tone Mapping 曲线的预计算。

---

### 2. Memory Allocators

**设计**：统一 `Allocator` 基接口，所有子系统通过注入分配器获取内存，便于全局追踪与调优。

#### 分配器 API 详述

- **核心接口**：
  - `Allocate(size, alignment, debugName)`：分配内存。默认对齐为 16 字节。
  - `Free(ptr)`：释放内存。
  - `Realloc(ptr, newSize)`：重新调整大小，尽量原地扩展。
- **内存不足 (OOM) 策略**：
  - **Abort**：默认策略，记录 Fatal 日志并中止程序。
  - **Return Result**：允许上层逻辑通过 `Result<void*>` 显式处理分配失败。
  - **Callback**：触发用户定义的紧急清理回调（如释放缓存）。
- **对齐保证**：所有分配器必须支持 2 的幂次对齐（最高支持 4KB 页面对齐）。

#### 统计与监控 (Allocation Statistics)

- **计数器**：每个分配器实例维护原子计数器（Total, Peak, Count），并通过 Tracy 实时上报。
- **Tracy 集成**：
  - 使用 `TracyAllocN(ptr, size, name)` 标记分配。
  - 在 Tracy 内存图中按分配器名称分组显示，支持实时查看内存波动。

#### TLSF 分配器内部机制 (TLSFAllocator Internals)

- **Two-Level Segregated Fit**：
  - **一级索引 (L1)**：按 2 的幂次划分（如 16B, 32B, 64B...）。
  - **二级索引 (L2)**：在一级区间内进行线性细分（通常为 16 或 32 等分）。
- **空闲块合并 (Coalescing)**：释放块时，检查物理相邻的前后块是否空闲，若是则立即合并，极大减少外部碎片。
- **位图加速**：利用 `__builtin_clz` 指令在 O(1) 时间内定位最合适的空闲区间。
- **查找逻辑**：
  ```cpp
  uint32_t fl, sl;
  mapping_insert(size, &fl, &sl);
  uint32_t sl_map = sl_bitmap[fl] & (~0U << sl);
  if (sl_map == 0) {
      uint32_t fl_map = fl_bitmap & (~0U << (fl + 1));
      fl = __builtin_ctz(fl_map);
      sl_map = sl_bitmap[fl];
  }
  sl = __builtin_ctz(sl_map);
  ```

#### 池分配器与 ECS (PoolAllocator)

- **空闲链表管理**：内部维护一个简单的单向链表，指向下一个空闲块。
- **ECS 组件存储 (EnTT dense storage)**：
  - EnTT 使用稀疏集 (sparse set) 实现组件存储，每个组件类型拥有独立的密集数组 (dense array)。
  - PoolAllocator 可用于 ECS 的组件存储池，确保组件在内存中的高度连续性，最大化 CPU 缓存命中率。

#### 线性分配器与帧重置 (LinearAllocator)

- **帧重置模式 (Frame-Reset Pattern)**：
  - 每一帧开始时，将偏移指针归零。
  - 适合存储仅在本帧有效的临时数据（如渲染实例列表、临时字符串）。
- **溢出检测**：在 Debug 模式下，在分配区域末尾设置 **Guard Page**（利用 OS 内存保护），一旦越界立即触发硬件异常。

#### 追踪分配器 (TrackingAllocator)

- **调用栈记录**：在分配时利用 platform API（如 Windows `CaptureStackBackTrace`）记录当前的调用栈。
- **泄漏报告**：引擎关闭时，遍历所有未释放的分配笔数，打印详细的泄漏报告（含代码行号和调用栈）。
- **Fence 检测**：在分配块的前后填充特定的魔数（如 `0xDEADBEEF`），释放时校验魔数是否被篡改，从而检测内存 write 越界。

#### GPU 内存管理模式 (GPU Memory Patterns)

- **Host Visible / Coherent**：
  - 针对 CPU 频繁写入的数据。
  - 遵循 Vulkan 的 `minMemoryMapAlignment`（通常为 64 或 128 字节）。
- **环形缓冲区 (Ring Buffer)**：
  - 用于每帧更新的常量数据（Uniforms）。
  - 采用“写入尾部，读取头部”模式，配合 GPU Fence 确保 CPU 不会覆盖 GPU 正在使用的区域。
- **暂存缓冲区 (Staging)**：
  - 针对 Device Local 内存的异步传输。
  - 支持批量提交传输请求，并在 Job System 中触发完成回调。

### 2.5 Containers and Engine Data Structures

**设计原则**：Duct Engine 不以“替换标准库”为目标。默认代码优先使用 C++ 标准库容器，只有在热路径、生命周期模型、内存追踪或句柄语义确实需要时，才引入引擎专用容器或第三方高性能容器。容器选择必须服从数据布局、分配次数、缓存局部性和 API 边界，而不是简单以 `std` / 非 `std` 划线。

#### 默认容器策略

- **默认使用标准库**：
  - `std::vector`：普通动态 owning 数组、测试数据、工具链、初始化流程、非热路径批量数据。
  - `std::string`：普通 owning 字符串。
  - `std::unordered_map` / `std::map`：非热路径查找表、注册表、构建期或加载期索引。
  - `std::span` / `std::string_view`：公共 API 的非 owning 视图。
- **禁止全仓库机械替换**：不得为了“性能感”把所有 `std::vector`、`std::string`、`std::unordered_map` 替换为 EASTL 或自研容器。替换必须有热路径、分配行为、缓存布局或 profiling 依据。
- **先优化生命周期和布局**：在替换容器前，优先检查 `reserve`、容量复用、帧内 arena、SoA/AoS 布局、批量访问顺序和所有权边界。

#### Public API 边界

- 公共接口应尽量暴露稳定语义，而不是具体 owning 容器实现：
  - 数组输入/输出优先使用 `std::span<T>` / `std::span<const T>`。
  - 字符串输入优先使用 `std::string_view`。
  - 长生命周期对象引用优先使用引擎 handle / ID / `ResourceRef<T>` / `EntityHandle`。
  - 描述结构 (`*Desc`) 保持纯数据字段，不承诺内部容器存储策略。
- 除非模块契约本身要求调用方拥有容器，否则避免在跨模块 public API 中直接暴露 `std::vector<T>` 或第三方容器类型。这样后续可以把内部实现切换到 EASTL、自研容器或 allocator-aware 容器，而不破坏 API。

#### 引擎专用数据结构候选

以下结构属于“按需求实现/引入”，不是 Phase 0/1 必须一次性补齐：

| 数据结构 | 典型用途 | 触发条件 |
|----------|----------|----------|
| `SlotMap<T>` / `HandlePool<T>` | Resource、Scene、Editor 对象表；generation handle 防悬空引用 | 需要稳定 handle、可复用槽位、检测过期引用 |
| `FixedVector<T, N>` | 小固定上限数组，如少量 attachments、pass handles、局部批处理 | 上限明确，避免堆分配有实际收益 |
| `SmallVector<T, N>` | 常见小尺寸、偶发溢出的数组 | profiling 显示小数组堆分配频繁 |
| `RingBuffer<T>` | 日志缓冲、事件队列、上传队列、frame history | FIFO/环形复用语义清晰 |
| `FrameVector<T>` / arena-backed array | 每帧临时列表，如 visible instances、render items、临时排序结果 | 数据生命周期严格不跨帧 |
| `ObjectPool<T>` / `FreeList<T>` | 高频创建/销毁对象，如命令、任务、临时节点 | 分配 churn 成为瓶颈，且对象大小稳定 |

#### EASTL / 第三方容器策略

- EASTL 可以作为未来的候选容器库，但不得作为当前默认全局依赖引入。
- 若引入 EASTL，必须先完成 `duct::memory::Allocator` 到 EASTL allocator 的 adapter，并保证统计、debugName、profiling 能进入引擎内存追踪体系。
- EASTL 类型应优先隐藏在 `duct::container` 或 `duct::core` 的别名/薄封装之后，例如 `duct::Vector<T>`、`duct::String`。业务模块不应到处直接写 `eastl::vector`，避免未来替换成本扩散。
- EASTL 的使用范围应优先限制在：
  - 渲染命令、Frame Graph 编译结果、GPU upload 批处理等每帧热路径。
  - Job System 队列、日志 ring buffer、事件分发等低延迟基础设施。
  - Resource/Scene/Editor 中经 profiling 证明标准容器分配行为不合适的内部表。
- 未经 profiling 或明确生命周期需求证明，标准库容器是默认选择。

---

### 3. Job System

**设计**：Fiber-based（M:N 协程调度），与 ECS 系统调度器紧密结合。

#### 纤程机制 (Fiber-based Architecture)

- **纤程 (Fiber)**：用户态协程。上下文切换开销极低（10-20ns），远低于物理线程切换（1-5μs）。
- **栈管理**：每个纤程分配固定大小栈（默认 64KB），并在栈底设置 Guard Page 监控溢出。
- **非阻塞等待**：当 Job 调用 `WaitForCounter` 时，当前纤程挂起，Worker 线程立即切换到另一个就绪纤程执行新 Job，确保物理线程始终满载。
- **纤程池**：预先分配固定数量的纤程对象，避免运行时频繁申请内存。

#### 任务调度与优先级

- **优先级级别**：
  - **Critical**：必须在本帧完成（如输入采样、物理步进）。
  - **High**：渲染命令生成、关键逻辑更新。
  - **Normal**：默认优先级。一般 AI、非关键逻辑。
  - **Low**：后台任务（资源预加载、日志落地、数据统计）。
- **工作窃取 (Work Stealing)**：Worker 优先处理私有高优先级队列，空闲时从其他 Worker 的 Chase-Lev Deque 中窃取任务。采用无锁双端队列实现。

#### 任务依赖与 DAG

- **计数器同步**：每个 JobGroup 关联原子计数器，子任务完成后递减，归零时唤醒父纤程。
- **延续模式 (Continuation)**：支持 `Then()` 语法，在任务 A 完成后自动将任务 B 投入队列，避免纤程挂起开销。
- **内存模型**：严格遵循 C++20 原子操作语义，使用 `std::memory_order_acquire/release` 确保跨线程数据可见性。

#### 并行模式与调试

- **ParallelFor**：支持静态拆分和动态工作窃取。粒度自动启发式计算：`grainSize = max(1, totalCount / (workerCount * 4))`。
- **ParallelReduce**：采用“局部累加 -> 全局合并”两阶段策略，最小化原子竞争。
- **Tracy 集成**：在 Tracy Timeline 中显示每个 Worker 的 Job 执行情况及依赖连线，实时监控 Worker 利用率。
- **主线程集成**：主线程在等待同步点时自动转为 Worker 角色，确保帧边界同步。

---

### 4. File I/O (VFS)

#### 虚拟文件系统 (VFS) 架构

- **职责**：抽象物理存储（磁盘、Pak 包、网络流），提供统一的虚拟路径访问接口。
- **路径规范化**：
  - 统一使用正斜杠 `/`，不区分大小写（内部统一转大写）。
  - 自动处理 `.` 和 `..`，移除末尾斜杠。
- **挂载系统**：支持物理目录和 Pak 包挂载。按挂载顺序逆序查找（后挂载优先级高），支持无损补丁覆盖。
- **路径解析逻辑**：
  ```cpp
  string ResolvePath(string virtualPath) {
      for (auto it = mounts.rbegin(); it != mounts.rend(); ++it) {
          if (virtualPath.starts_with(it->virtualPrefix)) {
              return it->physicalRoot + virtualPath.substr(it->virtualPrefix.length());
          }
      }
      return "";
  }
  ```

#### Pak 文件格式与构建 (Pak Format)

- **二进制布局**：
  ```
  [Header] Magic('DUCT'), Version(1), FileTableOffset, FileTableSize
  [Data Blobs] Zstd 压缩的数据块，支持分块压缩以实现随机访问。
  [File Table] 按 NameHash 排序的条目数组：
    - NameHash: uint64 (CityHash64)
    - Offset, Size, CompressedSize, Flags (Compressed, Encrypted)
  ```
- **PakBuilder 工具**：扫描资源目录，计算依赖，执行 zstd 多线程压缩，并进行内容去重（SHA-256 校验）。支持设置不同的压缩级别（1-22）。

#### 异步 I/O 与流式访问

- **异步架构**：请求进入全局优先级队列，由独立 I/O 线程池处理阻塞调用，完成后通过 Job System 触发回调。支持请求取消。
- **Stream API**：提供 `Seek/Tell/Read/Write` 接口。支持缓冲流减少系统调用。
- **内存映射 (mmap)**：针对地形高度图、超大纹理等只读资源，直接映射到进程地址空间，由 OS 负责按需加载页面，实现零拷贝。

#### 文件监控与 Cook 管线

- **文件监控**：Windows (IOCP + ReadDirectoryChangesW) / Linux (inotify)。检测到 Shader 或脚本变动时自动触发热重载。
- **Cook 管线集成**：Raw Assets (.fbx, .png) -> Cooked Assets (.mesh, .dds) -> Pak 打包。Cook 过程针对运行时性能进行数据重组。

---

### 5. Logging

**设计**：高性能、异步、分级、多渠道。

#### 日志分类与过滤

- **层级化标签**：支持 `Rendering.Vulkan.Pipeline` 等层级。内部使用 64 位哈希或位掩码快速匹配。
- **运行时过滤**：可动态设置每个标签的最低显示级别。
- **日志级别**：`Verbose`, `Debug`, `Info`, `Warn`, `Error`, `Fatal`。

#### 格式化与宏

- **fmt 集成**：类型安全且高性能。利用 C++20 `consteval` 在编译期检查格式字符串与参数类型是否匹配。
- **自定义格式器**：支持为 `float3`, `Entity` 等自定义类型编写输出逻辑。
- **条件日志宏**：
  - `DUCT_LOG_IF(condition, level, tag, fmt, ...)`：条件满足才记录，Release 模式下零开销。
  - `DUCT_LOG_ONCE`：仅记录一次，防止循环内日志泛滥。

#### 崩溃处理与断言

- **Fatal 处理**：记录 Fatal 时立即刷新所有 Sink，捕获符号化调用栈，生成 Minidump (Windows) 或 Core Dump (Linux)，并弹出报告。
- **断言系统**：
  - `DUCT_ASSERT(cond, msg)`：仅 Debug/Development 生效，触发断点。
  - `DUCT_VERIFY(cond, msg)`：全模式生效，失败记录 Warning 但不中断。

#### 环形缓冲查看器

- **编辑器集成**：提供 Console 面板，支持按关键字、级别、标签实时搜索过滤。
- **历史回溯**：保留最近 2000 条记录，方便在非调试环境下分析运行轨迹。

---

### 6. Profiler

**设计**：深度集成 Tracy，提供 CPU/GPU/内存全方位分析。

#### 性能追踪核心

- **Tracy 集成**：引擎启动时初始化 Tracy Client，通过 TCP 连接远程 GUI。
- **编译控制**：`DUCT_ENABLE_PROFILING` 宏控制。关闭时所有 Profiling 宏替换为空，实现零运行时开销。
- **作用域标记**：`PROFILE_SCOPE("Name")` 记录函数或代码块耗时，支持嵌套和颜色标记。

#### 高级分析功能

- **GPU Profiling**：利用 `VK_EXT_calibrated_timestamps` 校准 CPU/GPU 时间轴。在 Render Pass 边界插入查询，自动对齐显示 CPU 提交与 GPU 执行延迟。
- **自定义指标**：`PROFILE_PLOT("Name", value)` 记录 FPS、三角形数等，支持分组显示。
- **内存追踪**：监控各分配器的实时占用，在 Tracy 内存图中显示每一笔分配的生命周期及调用栈。
- **锁竞争分析**：通过 `TracyLockable` 包装同步原语，生成竞争热图，识别等待时间最长的路径。

---

### 7. Configuration (CVar System)

**设计**：基于控制台变量 (CVar) 的动态配置系统。

#### CVar 体系结构

- **类型层次**：支持 `bool`, `int32`, `float`, `string` 及枚举类型（字符串映射）。
- **注册机制**：支持静态宏注册和运行时动态注册。包含变量描述、默认值及取值范围限制。
- **响应式回调**：支持 `OnChanged` 回调，变量修改时立即触发逻辑（如分辨率切换）。

#### 配置管理与持久化

- **TOML 格式**：配置文件结构化且易读。标记为 `Archive` 的变量修改后自动保存至 `user.toml`。
- **分层覆盖 (Layering)**：
  1. `engine.toml` (引擎默认)
  2. `project.toml` (项目设置)
  3. `user.toml` (用户本地覆盖)
  4. 命令行参数 (最高优先级)
- **热变量控制**：区分即时生效变量与 `RequiresRestart` 变量。

#### 控制台交互

- **控制台命令**：支持在编辑器控制台中查询和修改变量。
- **命名空间**：采用 `模块.子模块.变量名` 规范（如 `r.vulkan.debug_layers`）。
- **自动补全**：支持 Tab 键对变量名和命令进行模糊匹配补全。

---

### 8. TypeRegistry (Component Type Registry)

#### 职责
TypeRegistry 是 Core Foundation (L1) 拥有的组件类型元数据注册表。它提供运行时的组件类型信息，解决 ECS 和 Serialization 之间的循环依赖问题。

ECS 在注册 Component 时向 TypeRegistry 写入元数据（组件唯一 ID、属性布局、序列化回调）。Serialization 从 TypeRegistry 读取这些信息来序列化/反序列化组件。

#### 为什么放在 Core Foundation？
- ECS 和 Serialization 互相需要，但都是 L3 层 —— 如果直接相互依赖形成循环
- TypeRegistry 作为共享接口放在 L1 Core Foundation，ECS 和 Serialization 都依赖它
- TypeRegistry 本身是无依赖的纯数据结构 —— 不依赖 ECS，不依赖 Serialization

#### 接口

```cpp
namespace duct::core {

struct PropertyInfo {
    std::string_view name;
    size_t offset;
    size_t size;
    uint32_t typeHash;
    // ...
};

struct ComponentTypeDesc {
    uint64_t typeHash;           // xxHash64 of component type name
    std::string_view typeName;
    size_t size;
    size_t alignment;
    std::function<void(void*, void*)> moveConstruct;
    std::function<void(void*)> destruct;
    std::vector<PropertyInfo> properties;
};

class TypeRegistry {
public:
    static auto Instance() -> TypeRegistry&;

    // Registration (called by ECS during Component::Register<T>())
    template<typename T>
    auto RegisterComponent(ComponentTypeDesc desc) -> void;

    // Lookup (called by Serialization)
    auto GetComponentType(uint64_t typeHash) -> const ComponentTypeDesc*;
    auto GetComponentType(std::string_view typeName) -> const ComponentTypeDesc*;
    auto ForEachComponent(std::function<void(const ComponentTypeDesc&)> callback) -> void;

private:
    std::unordered_map<uint64_t, ComponentTypeDesc> typeMap_;
    std::unordered_map<std::string, uint64_t> nameMap_;
};

} // namespace duct::core
```

#### 数据流
```
ECS::RegisterComponent<T>()
  → TypeRegistry::RegisterComponent(desc)
  → 存储 typeHash → ComponentTypeDesc

Serialization::DeserializeComponent(chunk, typeHash)
  → TypeRegistry::GetComponentType(typeHash)
  → 获取 size/alignment 分配内存
  → 使用 property info 逐字段反序列化
```

#### 设计决策
| 决策 | 理由 |
|------|------|
| TypeRegistry 放在 L1 Core Foundation | ECS 和 Serialization 共享依赖，不形成循环。TypeRegistry 本身无依赖 |
| 使用 xxHash64 作为类型标识 | 与 Serialization 文档中的 type hash 一致，避免字符串比较开销 |
| 模板注册通过 ECS 宏自动完成 | 减少用户手动注册的错误可能；ECS COMPONENT_REGISTER 宏自动调用 |
| Instance() 单例模式 | 引擎全局只有一个 TypeRegistry。无需注入，无需生命周期管理 |
| ComponentTypeDesc 包含 moveConstruct/destruct | 支持 Serialization 在未知类型上安全地构造/析构组件数据 |

---

## 接口

### 1. Math API

```cpp
namespace duct::math {
    // 向量运算
    struct float3 {
        float x, y, z;
        constexpr float length() const;
        static constexpr float dot(float3 a, float3 b);
        static constexpr float3 cross(float3 a, float3 b);
        float3 normalized() const;
    };

    // 矩阵运算
    struct float4x4 {
        float m[4][4]; // 列主序存储
        static float4x4 LookAt(float3 eye, float3 center, float3 up);
        static float4x4 Perspective(float fovY, float aspect, float zNear, float zFar);
        float4x4 inverse() const;
        float4x4 transposed() const;
    };

    // 双四元数
    struct DualQuat {
        Quat real; // 旋转
        Quat dual; // 位移信息
        static DualQuat FromTRS(float3 t, Quat r, float3 s);
        DualQuat normalized() const;
    };

    // 相交测试
    struct HitResult {
        bool hit;
        float distance;
        float3 position;
        float3 normal;
    };
    bool Intersect(const Ray& ray, const AABB& aabb, HitResult& outResult);
    bool Intersect(const Sphere& sphere, const Frustum& frustum);

    // 随机数与噪声
    class Random {
    public:
        Random(uint64_t seed);
        float NextFloat(float min, float max);
        float3 NextOnHemisphere(float3 normal);
    };
    float Perlin(float x, float y, float z);
    float FBM(float x, float y, int octaves, float persistence);
}
```

### 2. Memory API

```cpp
namespace duct::memory {
    class Allocator {
    public:
        virtual ~Allocator() = default;
        // Low-level allocation primitive. Callers must check for allocation failure.
        virtual Result<void*> Allocate(size_t size, size_t alignment, const char* debugName = nullptr) = 0;
        virtual void Free(void* ptr) = 0;
        virtual size_t GetAllocatedSize(void* ptr) const = 0;
    };

    Allocator& GetDefaultAllocator();
    Allocator& GetFrameAllocator(); // LinearAllocator, 每帧重置

    // Object lifetime helpers are RAII factories. Do not expose macro-wrapped raw allocation.
    template <typename T, typename... Args>
    Result<UniqueObject<T>> MakeObject(Allocator& allocator, Args&&... args);
}
```

### 2.5 Container API

容器 API 以“稳定语义 + 可替换实现”为目标。当前阶段不要求立刻实现完整自研容器库；如后续引入 EASTL 或自研容器，必须先通过 Core Foundation 的容器封装层和 allocator adapter 进入工程。

```cpp
namespace duct::container {
    // Implementation may be std::vector, EASTL, or a custom vector.
    // Public module APIs should still prefer std::span for borrowed array views.
    template <typename T>
    using Vector = /* implementation-defined */;

    template <typename T, size_t InlineCapacity>
    class SmallVector;

    template <typename T, size_t Capacity>
    class FixedVector;

    template <typename T>
    class RingBuffer;

    template <typename T>
    class SlotMap;

    template <typename T>
    class ObjectPool;
}
```

**使用规则**：

- 新代码默认使用标准库容器，除非该模块已经有明确的 `duct::container` 约定。
- `duct::container::*` 类型优先用于模块内部热路径，不作为跨层 ABI 承诺。
- 跨模块数组视图仍优先使用 `std::span`，字符串输入仍优先使用 `std::string_view`。
- 第三方容器不得绕过 `duct::memory` 分配器体系直接进入热路径。

### 3. Job System API

```cpp
namespace duct::job {
    enum class Priority { Critical, High, Normal, Low };
    
    Counter* Dispatch(std::function<void()> work, Priority p = Priority::Normal);
    void ParallelFor(uint32_t count, uint32_t grainSize, std::function<void(uint32_t)> func);
    
    template<typename T>
    T ParallelReduce(uint32_t count, uint32_t grainSize, T init, std::function<T(uint32_t)> func, std::function<T(T, T)> merge);
    
    void WaitForCounter(Counter* counter);
    void WaitForCounterAndFree(Counter* counter);
}
```

### 4. VFS API

```cpp
namespace duct::vfs {
    bool Mount(const char* physicalPath, const char* virtualPath, int priority = 0);
    
    struct FileHandle {
        bool IsValid() const;
        size_t Read(void* buffer, size_t size);
        void Seek(size_t offset);
        void Close();
    };
    
    FileHandle OpenRead(const char* virtualPath);
    void ReadFileAsync(const char* path, std::function<void(Buffer)> callback);
}
```

### 5. Logging API

```cpp
namespace duct::log {
    enum class Level { Verbose, Debug, Info, Warn, Error, Fatal };
    struct Category { const char* name; Level minLevel; };
    
    void Write(Level level, const Category& category, const char* fmt, ...);
}

#define DUCT_LOG_INFO(category, fmt, ...) duct::log::Write(duct::log::Level::Info, category, fmt, ##__VA_ARGS__)
#define DUCT_ASSERT_MSG(expr, msg, ...) if(!(expr)) { DUCT_LOG_FATAL(Core, "Assertion failed: %s. " msg, #expr, ##__VA_ARGS__); DUCT_BREAK(); }
```

### 6. Profiler API

```cpp
namespace duct::profiler {
    // 初始化 / 关闭（Application 调用；多次调用安全）
    [[nodiscard]] Result<void> Init();
    void Shutdown();

    // 帧标记（游戏循环每帧末尾调用）
    void FrameMark();

    // 编译期查询
    [[nodiscard]] bool IsEnabled() noexcept;
}

// 宏接口（禁用时自动退化为 no-op）
#define DUCT_PROFILE_SCOPE(name)   // Tracy ZoneScopedN(name)
#define DUCT_PROFILE_FUNCTION()    // Tracy ZoneScoped
#define DUCT_PROFILE_FRAME()       // 调用 profiler::FrameMark()
```

**使用规则**：代码中只允许使用 `DUCT_PROFILE_*` 宏和 `profiler::` 命名空间函数，禁止直接调用 Tracy 原生 API（`ZoneScoped`、`FrameMark` 等），以确保在禁用 Tracy 时零开销。

### 7. Configuration API

```cpp
namespace duct::config {
    enum class Flags { None = 0, Archive = 1, ReadOnly = 2, RequiresRestart = 4 };
    
    template<typename T>
    class CVar {
    public:
        CVar(const char* name, T defaultValue, const char* description, Flags flags = Flags::None);
        T Get() const;
        Result<void> Set(T value);
    };
}
```

### 8. Error Handling — Result<T>

`Result<T>` 类型、`ErrorCode` 枚举、`DUCT_ASSERT`/`DUCT_VERIFY` 宏的完整定义参见 `05-infrastructure/error-policy.md`。

`Result<T>` 是 Core Foundation (L1) 提供的基础工具类型，所有上层模块的可失败操作统一使用。核心规则：

- 所有可能失败的操作返回 `Result<T>`，禁止使用 `bool` 返回值或 `nullptr` 表示错误
- `[[nodiscard]]` 强制调用方检查返回值
- `Unwrap()` 仅在逻辑上不可能失败时使用；降级场景使用 `UnwrapOr()` / `UnwrapOrElse()`
- 状态查询类 API（如 `IsKeyDown()`、`IsMinimized()`）保留 `bool` 返回类型

---

## 设计决策

### 1. 数学库决策

| 决策 | 理由 |
|------|------|
| **列主序 (Column-Major)** | 与 Vulkan/GLSL 标准一致，确保数据可以直接传递给 GPU 而无需转置。 |
| **双四元数蒙皮** | 解决线性混合蒙皮在关节处的体积塌陷问题，提供更高质量的角色动画。 |
| **SAH 启发式 BVH** | 在构建时间和查询效率之间取得最佳平衡，适合静态和半动态场景。 |
| **PCG32 随机数** | 兼顾极高的生成速度和优秀的统计学质量，适合大规模游戏逻辑使用。 |
| **SIMD 抽象层** | 确保数学库在不同硬件架构（x86, ARM）上都能发挥最大性能。 |

### 2. 内存管理决策

| 决策 | 理由 |
|------|------|
| **TLSF 分配器** | 兼顾 O(1) 时间复杂度和极低的内存碎片，是高性能引擎的最佳选择。 |
| **线性分配器 (Linear)** | 极速分配，适合处理每帧产生的海量临时数据，通过整体 Reset 消除释放开销。 |
| **保护带 (Guard Bands)** | 在 Debug 模式下有效检测堆溢出，提升开发效率。 |
| **GPU 环形缓冲区** | 解决 CPU-GPU 同步瓶颈，实现常量数据的无锁更新。 |
| **分配器注入** | 强制所有子系统通过接口获取内存，实现 100% 的内存可追踪性。 |

### 2.5 容器与数据结构决策

| 决策 | 理由 |
|------|------|
| **标准库作为默认容器** | `std::vector` 等连续容器在普通路径足够可靠，默认使用可降低依赖、调试和维护成本。 |
| **性能容器按证据引入** | 容器替换必须基于热路径、分配 churn、缓存布局或 profiling 证据，避免把工程成本花在非瓶颈处。 |
| **公共 API 暴露视图而非容器** | `std::span` / `std::string_view` / handle 能表达调用契约，同时允许内部在 `std`、EASTL、自研容器之间切换。 |
| **EASTL 需经过封装层和 allocator adapter** | 保证内存统计、profiling、debugName 与未来替换能力，不让第三方类型扩散成全仓库 ABI。 |
| **引擎专用结构聚焦语义** | `SlotMap`、`RingBuffer`、`FrameVector` 等用于 handle 稳定性、帧生命周期、队列复用等标准库不直接表达的场景。 |

### 3. 任务系统决策

| 决策 | 理由 |
|------|------|
| **Fiber-based** | 解决传统线程池在任务等待时的阻塞问题，最大化多核利用率，适合 ECS 的高并发场景。 |
| **工作窃取 (Work Stealing)** | 自动平衡各核心负载，避免“长尾任务”拖慢整帧进度。 |
| **无锁任务队列** | 最小化 Worker 线程间的同步开销，提升高并发下的吞吐量。 |
| **M:N 调度模型** | 将大量轻量级任务映射到少量物理线程，减少内核上下文切换开销。 |

### 4. 文件系统与 I/O 决策

| 决策 | 理由 |
|------|------|
| **zstd 压缩** | 在压缩比和解压速度之间取得最佳平衡，解压速度接近内存拷贝，适合运行时加载。 |
| **虚拟文件系统 (VFS)** | 统一资源访问路径，支持无缝的热更新、补丁机制和多平台路径抽象。 |
| **内存映射 (mmap)** | 针对超大型只读资源（如地形数据）提供极速访问，减少内存占用。 |
| **异步 I/O 线程池** | 避免磁盘寻道导致的阻塞影响主线程帧率，支持高并发资源加载。 |

### 5. 日志与分析决策

| 决策 | 理由 |
|------|------|
| **异步日志** | 确保日志记录不会成为性能瓶颈，即使在高频输出时也能保持帧率稳定。 |
| **C++20 std::format** | 提供类型安全且高性能的字符串格式化，避免传统 printf 的类型安全隐患。 |
| **Tracy 集成** | 业界领先的开源 Profiler，支持 CPU/GPU/内存/锁的全方位同步分析，集成成本低。 |
| **环形缓冲日志** | 在程序崩溃时保留最后的运行轨迹，极大方便事后调试。 |

### 6. 配置系统决策

| 决策 | 理由 |
|------|------|
| **TOML 格式** | 相比 JSON 更易于人类阅读和编辑，支持注释，非常适合作为配置文件。 |
| **分层覆盖机制** | 灵活管理不同环境下的配置需求（开发、测试、发布）。 |
| **CVar 响应式回调** | 实现配置修改的即时生效，提升开发调试效率。 |

---

## 被依赖

- **L0: Platform** (间接被依赖，用于获取系统资源)
- **L2: Rendering** (依赖 Math, Memory, Profiler, Job System)
- **L3: ECS Core** (依赖 Memory, Job System, Logging, Math)
- **L4: Resource Management** (依赖 VFS, Memory, Job System, Logging)
- **所有上层模块** (均依赖 Core Foundation 提供的基础能力)
