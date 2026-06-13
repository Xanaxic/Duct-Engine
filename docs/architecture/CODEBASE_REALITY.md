# Duct Engine — 代码库现状全景（CODEBASE_REALITY）

> 生成日期：2026-06-04
> 局部勘误：2026-06-07 修正 JobSystem v0、Application ownership、Scene Renderer CPU culling 事实；LOC / 文件数仍为原快照。
> 局部勘误：2026-06-13 Batch B1 已落地 allocator domain、allocation record、ReportLeaks；LOC / 文件数仍为原快照。
> **本文件直接从代码、CMake 目标、文件系统枚举得出，不从设计文档推断。**
> 目的：让你（仓库所有者）一眼看清"现在到底有什么、什么是真的、什么是壳子、什么完全不存在"。
> 与 `MAP.md`（给 AI 看的依赖图）不同，本文件是给人看的现状清单。

---

## 一句话总结

引擎有 **33,823 行**自己写的代码、**16 个有真实实现的静态库** + 4 个工具目标 + 2 个可执行入口，
只有 **4 处未完成标记**（其中 2 处还只是 CMake 占位）。**这不是壳子，是有纪律的真实工程**，
只是功能覆盖还停在"能渲染场景"的早期阶段。最大的认知陷阱是：设计文档画了 **26+ 个模块**，
其中 **16 个在 `engine/` 下一行代码都没有**（幽灵目录）。

---

## 图例

| 标记 | 含义 |
|------|------|
| 🟢 真实 | 有完整实现，能用，是当前主力代码 |
| 🟡 v0 | 能用但有明确的有意简化（不是 bug，是"先这样"） |
| 🟠 壳子 | 有编译目标/入口，但实现几乎为空 |
| 🔴 幽灵 | 文档里有，代码里完全不存在（0 行） |

---

## 第一部分：分层全景图（纯文字，不弯绕）

从下往上读。每行 = 一个层。`[名字 LOC]` 是真实代码量。`(幽灵)` = 0 行。

```
L12 应用/基础设施
     🟢 application 2752     🟠 editor-app(8行壳)   🟢 runtime-app(能跑)
     🟢 tools: asset_importer / asset_database / asset_manifest_io
     🔴 networking(幽灵)  🔴 localization(幽灵)  🔴 debugging(幽灵)

L11 编辑器          🔴 editor(幽灵)   🔴 sequencer(幽灵)
L10 蓝图/材质编辑器  🔴 blueprint(幽灵) 🔴 material-editor(幽灵)
L9  运行时UI         🔴 ui(幽灵)   ← ImGui 完全未接入
L8  脚本             🔴 scripting(幽灵)
L7  世界系统         🔴 ai 🔴 terrain 🔴 ocean 🔴 pcg 🔴 weather 🔴 audio (全幽灵)
L6  游戏性系统        🟡 camera 214    🔴 physics 🔴 animation 🔴 save (幽灵)
L5  场景/渲染         🟢 scene 1496    🟢 scene_renderer 1625   🔴 vfx(幽灵)
L4  资源/后处理       🟢 resource 3648  🟡 postprocess 372  🟡 gpu_upload 298
L3  ECS/序列化        🟡 ecs 503       🟢 serialization 1267
L2b GPU桥接          🟡 gpu_bridge 305
L2a 渲染RHI          🟢 rhi 1269 + 🟢 vulkan后端 6477   🟡 frame_graph 362
L1  核心地基         🟢 core 12153    🟡 jobs 1069
L0  平台            🟢 platform 1082 (SDL3)
```

**直观结论**：金字塔的底座（L0-L5）几乎全是 🟢/🟡 实心的；越往上越空，L7 以上基本全红。
你的引擎是"地基扎实、上层未盖"——这对一个还在打地基的引擎是**正确形状**，不是缺陷。

---

## 第二部分：16 个真实模块逐个定性（保证不漏）

按代码量排序。"需要改"列是基于代码/IMPLEMENTATION_STATUS 的已知点，不是凭感觉。

| 模块 | 状态 | LOC | 测试 | 它真正做了什么 | 已知简化 / 需要改 |
|------|------|----:|----:|----------------|-------------------|
| **core** | 🟢 | 12153 | 14+45math | 数学库(自研,SIMD)、内存分配器、Result错误、日志、CVar、VFS、类型注册、身份(Guid/AssetId/ArtifactId)、SHA256 | 持久化反射类型可用 stable literal；parser type name 仅适合 transient/test 路径 |
| **rendering/vulkan** | 🟢 | 6477 | 2+GPU | Vulkan 1.3 后端:device、swapchain、command list、pipeline、descriptor、buffer/texture、Sync2 | 描述符池固定上限(64);GPU上传每次同步submit+wait,无staging ring;无pipeline cache |
| **resource** | 🟢 | 3648 | 17 | 资源加载、AssetRegistry、ResourceRegistry、handle、mesh/material/texture 资源类型 | 同步加载为主;无热重载、无异步、无依赖卸载追踪 |
| **application** | 🟢 | 2752 | — | 主循环(能跑)、game loop、EngineContext、render path、服务装配、Application-owned JobSystem | 无 phase guard、无完整服务生命周期矩阵;ECS Scheduler 未接 |
| **rendering/scene_renderer** | 🟢 v1 | 1625 | 24render | ECS驱动收集 draw command、PBR光照v0、GPU mesh/texture/material cache、CPU AABB 视锥剔除 v0 | 无 Scene-owned VisibilityState/LOD、无 instancing、无 GPU culling |
| **scene** | 🟢 | 1496 | 7 | Transform 层级、SceneWorld、SceneSerializer、稳定 SceneEntityId | **SceneEntityId 已落地**(v4 格式:id 表 + 父链按 id;SceneWorld 持双向 remap);prefab/override/save-delta 仍 planned |
| **rendering/rhi** | 🟢 | 1269 | 24 | RHI 接口抽象(device/resource/handle 描述符) | 部分 Vk* 概念可能漏到接口;无 shader reflection |
| **serialization** | 🟢 | 1267 | 6 | 二进制读写(format v2)、反射注册、CRC-32、类型表 | 已有 `DUCT_REFLECT_BEGIN_STABLE`、stored name/hash 交叉校验、property accessor/enum metadata 基础；无 v1→v2 迁移 reader |
| **platform** | 🟢 | 1082 | 4 | SDL3 窗口、事件、输入、计时 | — (相对完整) |
| **jobs** | 🟡 v0 | 1069 | 3 | enkiTS-backed JobSystem facade、job counters、ParallelFor、main-thread pinned jobs、显式 shutdown | 已由 Application 拥有，scene renderer culling 已消费；ECS Scheduler/resource async 未接 |
| **ecs** | 🟡 | 503 | 5 | EnTT 封装的 World、System::OnUpdate、ECB v0、组件 trait | **无 scheduler/DAG、无 job 集成、无线程所有权守卫**;ECB 是简单顺序队列 |
| **rendering/postprocess** | 🟡 | 372 | 含render | 仅 Reinhard tonemap pass | 无 bloom、SSAO、TAA |
| **rendering/frame_graph** | 🟡 | 362 | 含render | 按声明顺序执行 passes,名称/依赖校验 | **无自动 barrier、无资源 aliasing、无 pass 剔除**(不是真正的图编译器) |
| **rendering/gpu_bridge** | 🟡 | 305 | 含render | CPU资源→GPU 的类型化桥接基础 | v0 基础,功能有限 |
| **rendering/gpu_upload** | 🟡 | 298 | 1 | CPU资源→GPU buffer 上传胶水 | 依赖同步上传(见 vulkan) |
| **camera** | 🟡 | 214 | 1 | CameraComponent(透视/正交)、CameraSystem | 无 camera stack、无 render target 绑定、无 viewport 管理 |

**4 个工具目标（真实）**：`duct_asset_importer`(可执行,glTF/GLB 导入)、`duct_asset_database`、
`duct_asset_manifest_io`、`duct_asset_importer_core`。这些是离线工具链,不进 shipping runtime。

---

## 第三部分：缺什么（保证不漏 — 枚举所有"文档有、代码无"）

### 3a. 壳子（有入口/目标，实现几乎为空）

| 名字 | 现状 | 说明 |
|------|------|------|
| **editor-app** | 🟠 8 行 main | 只打印版本号。`duct_editor` 能编译能运行,但 editor 功能零实现。ImGui 未接入。 |

### 3b. 幽灵模块（`engine/` 下 0 行代码，但文档/MAP 里像存在）

这 16 个是你"黑箱感"的最大来源 —— 文档让你以为有，其实完全没写：

| 层 | 幽灵模块 |
|----|----------|
| L6 | physics、animation、save |
| L7 | audio、ai(navigation)、terrain、ocean、pcg、weather |
| L8 | scripting |
| L9 | ui (runtime UI / ImGui) |
| L10 | blueprint、material-editor |
| L11 | editor、sequencer |
| L12 | networking、localization、debugging |

> 注：其中一些在 MAP.md 里标了 `planned`（诚实），但 build-system 文档的目录树把它们画成
> 实体目录（误导）。**判断标准只认一个：`engine/<模块>/` 下有没有 .cpp。没有就是幽灵。**

### 3c. 已实现但"会在将来咬你"的承重缺口（最该关注的）

这些不是幽灵，是真实代码里**有意留下的简化**，且属于"承重地基"——将来做相关功能时**必然**要回来补，
补的时候往往要改已有代码（这就是你说的"推进到一半卡住、重构"的根源）：

| 缺口 | 在哪 | 什么信号出现时必须补 |
|------|------|---------------------|
| **稳定场景实体身份 SceneEntityId** | ✅ 已补(scene v4:SceneEntityId + 双向 remap + 父链按 id) | ~~prefab/save/跨场景引用~~ → 上层 prefab/override/save-delta 仍 planned |
| **ECS 调度器 / 线程所有权** | ecs 只有 OnUpdate | system 变多且有读写冲突、或要并行时 |
| **ECS Scheduler / JobSystem 广泛接入** | jobs v0 已有且 Application-owned；ECS 仍只有 OnUpdate | system 变多且有读写冲突、或要把资源/物理/粒子接入 workers 时 |
| **Frame Graph 真正的图编译器** | frame_graph 只顺序执行 | 要自动 barrier、资源复用、多 pass 时 |
| **GPU 内存分配器(VMA边界)** | vulkan 裸分配 | 资源量大、要 aliasing/residency 时 |
| **跨编译器稳定 type hash** | ✅ 持久化 scene 反射类型已用 `DUCT_REFLECT_BEGIN_STABLE`; parser path 保留给 transient/test | 新增 persisted 类型时必须声明 stable literal；B4 继续补 schema gate |
| **描述符池增长** | vulkan 固定 64 | 资源种类超限时 |

---

## 第四部分：数据快照（客观，可复核）

- 引擎自写代码：**33,823 LOC**，261 个 .h/.cpp 文件
- 真实静态库：**16 个** + 4 个工具目标 + 2 个可执行
- 测试文件：**163 个**（测试/源码 ≈ 0.62，远高于典型 vibe-coding 项目）
- 未完成标记：**4 处**（2 处是 CMake 占位文件，2 处是 scene serializer 真实简化）
- 幽灵目录：**16 个**（文档有、代码 0 行）
- 代码量 Top3：core(12153) / vulkan(6477) / resource(3648) —— 占全引擎 67%

### 怎么自己复核这份报告（不依赖 AI）

```bash
# 每个模块代码量
for f in $(git ls-files 'engine/**/*.h' 'engine/**/*.cpp'); do echo "$(wc -l < "$f") $f"; done

# 所有真实编译目标
grep -rh -E 'add_library|add_executable' --include=CMakeLists.txt engine runtime-app editor-app tools

# 某个模块是不是幽灵（无输出=幽灵）
git ls-files 'engine/physics/'
```

---

## 第五部分：你该怎么用这份报告

1. **它是"是什么"，不是"该做什么"。** 不推进任何功能；只用来消除黑箱感。
2. **判断任何 AI 计划是否靠谱**：计划依赖的模块，在第二部分是 🟢/🟡（真实）还是第三部分 🔴（幽灵）？
   依赖幽灵 = 计划会在半路卡住。这是你"plan 当时觉得行、后来觉得不对"的可检测信号。
3. **焦虑只投给第 3c 节那 7 个承重缺口。** 功能模块（physics/audio…）不会"突然缺"，
   要做才做，不阻塞别人。会半路咬你的几乎只有 3c 里的身份/调度/生命周期类。
4. **过期保护**：本文件是 2026-06-04 快照。代码改了就用第四部分的命令重新核对，别盲信旧快照。

