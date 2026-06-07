# Spec: Frustum Culling v0 — 可执行任务拆解

> 来源计划：`docs/plans/frustum-culling-parallel-v0.md`（先读它了解 why）。
> 本文件是给执行模型的**逐步施工单**。每个 BATCH 独立可构建、可验证。
> **按 BATCH 顺序执行，不要跳。** 每个 BATCH 末尾必须构建通过才进入下一个。

## 全局规则（每个 BATCH 都适用，违反即错）

1. **不要改本 spec 未点名的文件。** 只动每个 TASK 明确列出的文件。
2. **不要"顺手优化"** 任何现有代码。最小改动，只做 TASK 描述的事。
3. **错误处理一律 `duct::Result<T>`**，禁止 bool/nullptr 表示错误，禁止静默 fallback。
4. **行号是写本 spec 时的快照**，可能因前序 BATCH 漂移。定位用「锚点代码片段」而非纯行号；
   行号只作参考。每次编辑前先 Read 文件确认当前内容。
5. **命名规范**：类型/函数 `PascalCase`，私有成员 `camelCase_`，常量 `kPascalCase`，
   文件 `snake_case`。namespace 用 `duct::<module>`。指针左对齐 `Type* name`。
6. **构建命令**（Windows，必须用 pwsh 7 包裹）：
   ```
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
   ```
   测试：
   ```
   .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
   ```
7. **不要 Fatal/abort/exit**。**不要 `throw`** —— 本 spec 的 ParallelFor body 必须是纯计算、
   `noexcept`。（早期草稿提过"job body 例外"，已作废：body 不抛异常、不传播错误。）
8. 公共头必须自包含（自己 include 自己用到的东西，不靠传递包含）。

## BATCH 总览

| BATCH | 目标 | 主要文件 | 可独立构建 |
|-------|------|----------|-----------|
| 1 | JobSystem 接入 application 生命周期 | application_internal.h, application.cpp, engine_context.{h,cpp}, application/CMakeLists.txt | ✅ |
| 2 | RenderVisibility 组件 | scene/components/render_visibility.h, scene/CMakeLists.txt | ✅ |
| 3 | 共享资源错误策略 helper | scene_renderer/loaded_resource_policy.h, scene_renderer.cpp | ✅ |
| 4 | CullingSystem 本体 | scene_renderer/culling_system.{h,cpp}, scene_renderer/CMakeLists.txt | ✅（不接线） |
| 5 | 接入 ScenePreviewRenderPath + SceneRenderer 消费 | scene_preview_render_path.cpp, scene_renderer.cpp | ✅ |
| 6 | 测试 | tests/unit/rendering/test_culling_system.cpp, tests/unit/rendering/CMakeLists.txt | ✅ |

---
（详细 TASK 见下方各 BATCH 章节）

---

# BATCH 1 — JobSystem 接入 application 生命周期

**目标**：让 `jobs::JobSystem` 由 `ApplicationRuntimeState` 值持有、在 render path 创建前
初始化、在正常退出时显式 Shutdown、并通过 `EngineContext` 暴露给 render path。

**为什么放 ApplicationRuntimeState 而非 Impl**：`CreateRenderPath` 在 `Impl` 构造之前调用
（application.cpp 中 `CreateRenderPath` 早于 `make_unique<Impl>`）。render path 拿到的服务来自
`ApplicationRuntimeState`。放 Impl 会导致配线时拿不到指针。

## TASK 1.1 — ApplicationRuntimeState 加 JobSystem 成员

文件：`engine/application/application_internal.h`

1. 在文件顶部 include 区（现有 `#include "engine/ecs/world.h"` 附近）加：
   ```cpp
   #include "engine/jobs/job_system.h"
   ```
2. 在 `struct ApplicationRuntimeState`（当前约 L32）里，**第一个成员位置**加 JobSystem
   值成员（放在 `io::VFS vfs;` 之前，确保它**先构造、后析构**——析构逆序保证 JobSystem
   在其它服务之后才销毁）：
   ```cpp
   struct ApplicationRuntimeState {
       jobs::JobSystem jobSystem;   // 必须最先声明：最后析构，晚于所有可能提交 job 的服务

       io::VFS vfs;
       resource::AssetRegistry assetRegistry;
       // ... 其余保持不变
   };
   ```

护栏：不要改 `Application::Impl` 结构体。不要给 Impl 加 JobSystem 成员。

## TASK 1.2 — EngineContext 加 jobSystem 字段

文件：`engine/application/engine_context.h`

1. 在文件的 forward declaration 区（现有 `namespace duct::camera { class CameraSystem; }`
   等附近）加：
   ```cpp
   namespace duct::jobs {
   class JobSystem;
   } // namespace duct::jobs
   ```
2. 在 `struct EngineContext`（当前约 L43）里，在 `gpu::GPUResourceBridge* gpuBridge = nullptr;`
   之后加一行：
   ```cpp
   jobs::JobSystem* jobSystem = nullptr;
   ```

护栏：只加 forward decl 和字段，不要 include job_system.h 到这个头（保持轻量）。

## TASK 1.3 — ValidateRenderingContext 校验 jobSystem

文件：`engine/application/engine_context.cpp`

在 `ValidateRenderingContext`（当前 L17-32）的 scene services 校验块（当前 L27-30）**之后、
`return Result<void>::Ok();` 之前**加：
```cpp
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing JobSystem");
    }
```

护栏：**不要动** `ValidateRenderDeviceContext`（L7-15）。jobSystem 只是完整场景渲染的前提，
不是裸三角形 path 的前提。triangle/textured_quad path 只调 ValidateRenderDeviceContext，
不受影响——这是有意的分层。

## TASK 1.4 — Create() 中初始化 + 两处 EngineContext 填字段

文件：`engine/application/application.cpp`

1. **初始化**：定位 `auto runtimeState = std::make_unique<ApplicationRuntimeState>();`
   （当前 L186）。在它之后、`runtimeState->resourceRegistry = ...` 之前插入：
   ```cpp
   auto jobInitResult = runtimeState->jobSystem.Initialize(jobs::JobSystemDesc{});
   if (jobInitResult.IsErr()) {
       return Result<Application>::Err(jobInitResult.GetError(),
                                       "Failed to initialize JobSystem: " +
                                           std::string(jobInitResult.GetMessage()));
   }
   ```
   确保文件顶部已 include `"engine/jobs/job_system.h"`（若没有则加）。

2. **Create 局部 EngineContext**：定位 `EngineContext context{ ... };`（当前 L205-216），
   在 `.gpuBridge = runtimeState->gpuBridge.get(),` 之后加一行：
   ```cpp
   .jobSystem = &runtimeState->jobSystem,
   ```

3. **Impl::BuildEngineContext**：定位该函数返回的 `EngineContext{ ... }`（当前 L44-55），
   在 `.gpuBridge = runtimeState_->gpuBridge.get(),` 之后加一行：
   ```cpp
   .jobSystem = &runtimeState_->jobSystem,
   ```

## TASK 1.5 — 正常退出显式 Shutdown

文件：`engine/application/application.cpp`，`Application::~Application()`（当前 L256-283）。

**关键**：JobSystem 在 TASK 1.4 里是**无条件** Initialize 的（在 `if (rhiDevice)` 之前），
所以显式 Shutdown 也必须**无条件**执行，不能放进析构的 `if (impl_->rhiDevice_)` 分支里——
否则 headless/无 RHI 场景下 JobSystem 被初始化却不走显式 Shutdown（只剩析构器兜底，不对称）。

当前析构的 RHI 分支（当前 L264-274）形如：
```cpp
    if (impl_->rhiDevice_) {
        impl_->rhiDevice_->WaitIdle();
        auto context = impl_->BuildEngineContext();
        if (impl_->renderPath_) {
            impl_->renderPath_->Shutdown(context);
            impl_->renderPath_.reset();
        }
        impl_->runtimeState_->gpuBridge.reset();
        impl_->rhiDevice_.reset();
        DUCT_LOG_INFO(kLogCategory, "RHI device shut down");
    }
```
在**整个 `if (impl_->rhiDevice_) { ... }` 块结束之后**（render path 已销毁、GPU 已 reset），
紧接着插入无条件的 JobSystem Shutdown：
```cpp
    // JobSystem 无条件初始化，故无条件显式 Shutdown（必须晚于 render path / CullingSystem 销毁，
    // 此时无人再提交 job；早于 runtimeState 析构）。
    auto jobShutdownResult = impl_->runtimeState_->jobSystem.Shutdown();
    if (jobShutdownResult.IsErr()) {
        DUCT_LOG_ERROR(kLogCategory, "JobSystem shutdown reported error: %s",
                       std::string(jobShutdownResult.GetMessage()).c_str());
    }
```

为什么在 if 块之后而非块内：render path（含未来 CullingSystem）只在 `rhiDevice_` 存在时
创建并在块内销毁；无论该块是否执行，块结束后都没有任何 render path 存活，此处 Shutdown 对
两种场景（有/无 RHI）都正确。记日志即可，不要 Fatal、不要 return（析构里）。

**不要**在 `Create()` 的早退路径（GPU bridge 失败、render path 失败等 `return Err`）
手动调 Shutdown。`runtimeState` 是局部 unique_ptr，早退析构会触发 JobSystem 析构器在同一
owner 线程跑隐式 Shutdown，且此时未提交任何 job，必返回 Ok。RAII 已正确兜底。

## TASK 1.6 — CMake 链接 duct_jobs

文件：`engine/application/CMakeLists.txt`

定位 `target_link_libraries(duct_application PUBLIC ...)`（当前 L29-43）。在依赖列表里
（如 `duct_ecs` 附近）加一行：
```cmake
    duct_jobs
```

## BATCH 1 验收

- 构建通过（debug-vcpkg-nmake）。
- 运行 runtime-app（若可运行），启动与退出无 Fatal、无 crash。
- 不需要新测试（行为对外无变化，只是 JobSystem 现在被持有）。
- `git diff` 只涉及上述 6 个文件。

---

# BATCH 2 — RenderVisibility 组件

**目标**：新增可见性结果组件。culling 写它，SceneRenderer 读它。

## TASK 2.1 — 新建组件头

文件（新建）：`engine/scene/components/render_visibility.h`

完整内容：
```cpp
#pragma once

namespace duct::scene {

// CullingSystem 每帧写入的可见性结果。与 MeshRenderer.visible（作者/编辑器层开关）
// 是不同概念，二者是 AND 关系：最终渲染要求 MeshRenderer.visible && visibleThisFrame。
// 缺省 true：组件不存在或 CullingSystem 未运行时，物体默认可见（保守正确，不会凭空消失）。
struct RenderVisibility {
    bool visibleThisFrame = true;
};

} // namespace duct::scene
```

护栏：
- 纯数据，无方法、无逻辑、无构造函数。
- **不要**加 `DUCT_REFLECT()`（这是运行时每帧重算的瞬态组件，不序列化）。
- 字段名必须是 `visibleThisFrame`，类型名必须是 `RenderVisibility`。
- **不要**命名为 `Visibility`（会和 `MeshRenderer.visible` 语义混淆）。

## TASK 2.2 — 注册到 scene CMake（两处）

文件：`engine/scene/CMakeLists.txt`

该文件有**两份**文件列表，**都要加**：
1. `add_library(duct_scene STATIC ...)`（当前 L1-20）：在 `components/mesh_renderer.cpp`
   之后加一行 `    components/render_visibility.h`。
2. `source_group(TREE ... FILES ...)`（当前 L49-68）：同样在 `components/mesh_renderer.cpp`
   之后加一行 `    components/render_visibility.h`。

护栏：header-only 组件，**没有** .cpp，只加 .h。不要漏掉第二份列表（漏了 IDE 分组不全，
但仍会编译——所以构建通过不代表做对了，必须人工核对两处都加了）。

## BATCH 2 验收

- 构建通过。
- `git diff engine/scene/CMakeLists.txt` 显示 .h 在两处列表里各出现一次。
- 只涉及 2 个文件。

---

# BATCH 3 — 共享资源错误策略 helper

**目标**：把"哪些资源错误算可跳过（未加载）vs 硬失败（类型错误）"的判定提成共享 helper，
供 SceneRenderer 和将来的 CullingSystem 共用，避免规则漂移。

## TASK 3.1 — 提取 helper 到共享头

文件（新建）：`engine/rendering/scene_renderer/loaded_resource_policy.h`

当前 `scene_renderer.cpp:28` 有私有 helper：
```cpp
[[nodiscard]] static auto IsOptionalResourceMissing(duct::ErrorCode code) noexcept -> bool {
    return code == duct::ErrorCode::ResourceNotFound || code == duct::ErrorCode::ResourceNotLoaded;
}
```
把它提到新头，完整内容：
```cpp
#pragma once

#include "engine/core/error/error_code.h"

namespace duct::scene_renderer {

// 资源解析失败时的统一分类：已注册资源「未找到 / 未加载」（ResourceNotFound / ResourceNotLoaded）
// 视为"可跳过"——资源还没就绪，不是错误，跳过该物体即可。其它错误（asset 未注册、
// 类型不匹配 ResourceTypeMismatch、数据腐坏等）是硬失败，必须上报。
// 这复刻 SceneRenderer 现有私有 helper 的精确规则（只匹配这两个 code），行为零变化。
// SceneRenderer 与 CullingSystem 共用此判定，避免规则漂移。
[[nodiscard]] inline auto IsOptionalResourceMissing(duct::ErrorCode code) noexcept -> bool {
    return code == duct::ErrorCode::ResourceNotFound ||
           code == duct::ErrorCode::ResourceNotLoaded;
}

} // namespace duct::scene_renderer
```

## TASK 3.2 — SceneRenderer 改用共享 helper

文件：`engine/rendering/scene_renderer/scene_renderer.cpp`

1. 顶部 include 区加 `#include "loaded_resource_policy.h"`（与现有 `#include "draw_command.h"`
   等同组）。
2. 删除当前 L28-30 的 `static auto IsOptionalResourceMissing(...)` 定义。
3. 文件内对 `IsOptionalResourceMissing(...)` 的调用**保持不变**（同名同签名，现在解析到头里的
   inline 版本）。

护栏：
- 这是纯重构，行为零变化。
- 不要改任何调用点逻辑。
- helper 不需要进 CMake（header-only，`#include` 即可；scene_renderer.cpp 已在 target 里）。

## BATCH 3 验收

- 构建通过。
- 现有 render 测试（24 个）全绿——证明重构无行为变化。
- 只涉及 2 个文件。

---

# BATCH 4 — CullingSystem 本体

**目标**：实现 `CullingSystem`，用 JobSystem 的 `ParallelFor` 做 view-frustum culling，
把结果写进 `RenderVisibility` 组件。本 BATCH **不接线**到 render path（BATCH 5 才接），
所以本 BATCH 结束时 CullingSystem 编译通过但还没人调用——这是正常的。

**核心架构约束（违反会数据竞争或永久消失 bug）**：
- EnTT 视图迭代**非线程安全**。遍历 ECS（收集 bounds、reset/写回 visibility）必须全程在
  主线程串行。`ParallelFor` 只能碰 POD 数组（`bounds` / `mask`），绝不在 body 内碰 World。
- `RenderVisibility` 是持久组件，**每帧必须先 reset 成 true**，否则上一帧的 false 会残留。

## TASK 4.1 — CullingSystem 头文件

文件（新建）：`engine/rendering/scene_renderer/culling_system.h`

完整内容：
```cpp
#pragma once

#include "engine/core/error/result.h"

namespace duct::ecs {
class World;
} // namespace duct::ecs
namespace duct::jobs {
class JobSystem;
} // namespace duct::jobs
namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::scene_renderer {

// View-frustum culling 系统。每帧：reset 所有可渲染 entity 的 RenderVisibility=true，
// 收集已加载 mesh 的 world-space AABB，用 JobSystem::ParallelFor 并行剔除，写回 visibility。
// 不继承 ecs::System（基类 OnUpdate 返回 void，无法传播 Result）；与 SceneRenderer 风格一致。
class CullingSystem {
  public:
    CullingSystem(duct::ecs::World& world, const duct::resource::AssetRegistry& assetRegistry,
                  duct::resource::ResourceRegistry& resourceRegistry, duct::jobs::JobSystem& jobSystem);

    CullingSystem(const CullingSystem&) = delete;
    auto operator=(const CullingSystem&) -> CullingSystem& = delete;

    auto Run() -> duct::Result<void>;

  private:
    duct::ecs::World* world_ = nullptr;
    const duct::resource::AssetRegistry* assetRegistry_ = nullptr;
    duct::resource::ResourceRegistry* resourceRegistry_ = nullptr;
    duct::jobs::JobSystem* jobSystem_ = nullptr;
};

} // namespace duct::scene_renderer
```

## TASK 4.2 — CullingSystem 实现

文件（新建）：`engine/rendering/scene_renderer/culling_system.cpp`

**实现要求（严格按此结构，分 5 段）**：

include（按需）：`culling_system.h`、`loaded_mesh_resolver.h`、`loaded_resource_policy.h`、
`render_camera.h`（拿 `RenderViewData`）、
`engine/core/log/log.h`、`engine/core/math/geometry.h`（`Frustum`/`AABB`/`TransformAABB`/
`BuildFrustumFromViewProjection`/`SignedDistance`）、`engine/ecs/world.h`、`engine/jobs/jobs.h`、
`engine/resource/...`（mesh resource、registry）、`engine/scene/components/mesh_renderer.h`、
`engine/scene/components/transform.h`、`engine/scene/components/render_visibility.h`、
`<cstdint>`、`<vector>`。

构造函数：把 4 个引用存成指针成员。

`Run()` 流程：
```
段0 — reset（主线程）：
  world_->ForEachEntityWith<scene::MeshRenderer>([&](EntityHandle e, MeshRenderer&){
      auto* vis = world_->TryGetComponent<scene::RenderVisibility>(e);
      if (vis == nullptr) {
          auto add = world_->AddComponent<scene::RenderVisibility>(e);
          if (add.IsErr()) { 记录第一个错误，见下 }
          else vis = &add.Unwrap().get();
      }
      if (vis) vis->visibleThisFrame = true;
  });
  // AddComponent 失败极罕见（entity 已失效）。用一个 Result<void> 累加器捕获第一个错误，
  // 段0 结束后若 IsErr 直接 return 该错误。

段1 — 读相机：
  auto viewResult = world_->GetSingleton<RenderViewData>();
  if (viewResult.IsErr()) return Result<void>::Ok();  // 没有相机数据：visibility 已全 reset 成 true，保守可见
  const auto& view = viewResult.Unwrap().get();
  if (!view.hasActiveCamera) return Result<void>::Ok();  // 同上，保守可见

段2 — 建 frustum：
  const auto frustum = duct::math::BuildFrustumFromViewProjection(view.viewProjectionMatrix);

段3 — 收集候选（主线程）：
  std::vector<duct::math::AABB> bounds;
  std::vector<duct::ecs::EntityHandle> entities;
  duct::Result<void> gatherError = duct::Result<void>::Ok();   // 真实 API，勿写 "= Ok"
  world_->ForEachEntityWith<scene::MeshRenderer, scene::LocalToWorld>(
      [&](EntityHandle e, MeshRenderer& mr, LocalToWorld& ltw){
          if (gatherError.IsErr()) return;
          if (mr.meshRef.IsNull()) return;                 // null ref：保持 true，不进数组
          auto meshResolve = FindLoadedMeshResource<resource::MeshResource>(
              mr.meshRef, *assetRegistry_, *resourceRegistry_);
          if (meshResolve.IsErr()) {
              if (IsOptionalResourceMissing(meshResolve.GetError())) return;  // 未加载：保持 true
              gatherError = duct::Result<void>::Err(meshResolve.GetError(),
                                                    std::string(meshResolve.GetMessage()));
              return;                                       // 类型错误等：硬失败
          }
          auto handle = std::move(meshResolve).Unwrap();
          auto meshGet = resourceRegistry_->Get<resource::MeshResource>(handle);
          if (meshGet.IsErr()) {
              if (IsOptionalResourceMissing(meshGet.GetError())) return;
              gatherError = duct::Result<void>::Err(meshGet.GetError(),
                                                    std::string(meshGet.GetMessage()));
              return;
          }
          const auto& mesh = meshGet.Unwrap().get();
          const auto worldAabb = duct::math::TransformAABB(ltw.matrix, mesh.GetBoundingBox());
          bounds.push_back(worldAabb);
          entities.push_back(e);
      });
  if (gatherError.IsErr()) return gatherError;
  if (bounds.empty()) return duct::Result<void>::Ok();

段4 — 并行 cull：
  std::vector<std::uint8_t> mask(bounds.size(), 1);
  jobs::ParallelForDesc desc;
  desc.count = static_cast<std::uint32_t>(bounds.size());
  desc.grainSize = 64;                  // 初值；后续可调
  desc.debugName = "FrustumCull";
  const auto* boundsData = bounds.data();
  auto* maskData = mask.data();
  desc.body = [boundsData, maskData, frustum](jobs::JobContext&, std::uint32_t begin, std::uint32_t end){
      for (std::uint32_t i = begin; i < end; ++i) {
          maskData[i] = AabbVisible(boundsData[i], frustum) ? 1 : 0;   // 见下方自由函数
      }
  };
  auto submit = jobSystem_->ParallelFor(std::move(desc));
  if (submit.IsErr()) return Result<void>::Err(submit.GetError(), std::string(submit.GetMessage()));
  auto waitResult = jobSystem_->Wait(submit.Unwrap());
  if (waitResult.IsErr()) return waitResult;

段5 — 写回（主线程）：
  for (std::size_t i = 0; i < entities.size(); ++i) {
      auto* vis = world_->TryGetComponent<scene::RenderVisibility>(entities[i]);
      if (vis != nullptr) vis->visibleThisFrame = (mask[i] != 0);
      // 段0 已确保组件存在；若 entity 此刻意外失效，跳过即可（不报错）。
  }
  return Result<void>::Ok();
```

**body 内的 cull 自由函数**（放本 cpp 匿名 namespace，纯计算、无 Result、无 throw）：
```cpp
namespace {
[[nodiscard]] auto AabbVisible(const duct::math::AABB& aabb, const duct::math::Frustum& frustum) noexcept
    -> bool {
    for (const auto& plane : frustum.planes) {
        const duct::math::float3 positive{
            plane.normal.x >= 0.0F ? aabb.max.x : aabb.min.x,
            plane.normal.y >= 0.0F ? aabb.max.y : aabb.min.y,
            plane.normal.z >= 0.0F ? aabb.max.z : aabb.min.z,
        };
        if (duct::math::SignedDistance(plane, positive) < 0.0F) {
            return false;   // AABB 完全在某个平面外侧
        }
    }
    return true;
}
} // namespace
```
此逻辑必须与 `engine/core/math/culling.h` 的 `TryCullAABBs`（plane 正向角点测试）**逐位一致**——
BATCH 6 的单测会断言这点。不要自创不同的 cull 算法。

护栏（关键）：
- **绝不**在 `desc.body` 内访问 `world_`、调任何 ECS / resource 方法。body 只读 `boundsData`、
  `frustum`，写 `maskData`。
- **不要**用 `WorkerCount()==1` 分支切换实现。生产路径永远只走 `ParallelFor`；单线程模式它
  自动 inline 跑同一 body。`TryCullAABBs` 不在本文件出现（它只是 BATCH 6 的测试 oracle）。
- body lambda 捕获 `frustum` 按值（它是 POD，48 字节，安全）。捕获 `boundsData`/`maskData`
  裸指针——它们指向的 vector 在 `Wait()` 返回前一直存活（同一函数栈），安全。
- `desc.body` 不要 `throw`。AabbVisible 是 noexcept。
- 段0 和段3 是两次独立遍历（reset 用 `<MeshRenderer>`，收集用 `<MeshRenderer, LocalToWorld>`）。
  没有 LocalToWorld 的 entity 仍被段0 reset 成可见，但不参与 cull——正确（没变换信息不剔除）。

## TASK 4.3 — CMake：新增源文件 + 链接 duct_jobs

文件：`engine/rendering/scene_renderer/CMakeLists.txt`

1. 在 `add_library(duct_scene_renderer STATIC ...)` 的源文件列表里加：
   ```cmake
       culling_system.h
       culling_system.cpp
       loaded_resource_policy.h
   ```
   （`loaded_resource_policy.h` 是 BATCH 3 新建的，若该文件列表是显式列举则一并加；
   若用 GLOB 则只需确认 culling_system 被纳入。先 Read 文件确认它用哪种方式。）
2. 在 `target_link_libraries(duct_scene_renderer PUBLIC ...)`（当前 L28-37）加：
   ```cmake
       duct_jobs
   ```

## BATCH 4 验收

- 构建通过（CullingSystem 编译进 duct_scene_renderer，但尚无调用者——正常）。
- 无新测试（BATCH 6 才测）。
- `git diff` 只涉及 culling_system.{h,cpp} + scene_renderer/CMakeLists.txt。

---

# BATCH 5 — 接入 RenderPath + SceneRenderer 消费

**目标**：让 CullingSystem 在 system 链里跑起来写 visibility，再让 SceneRenderer 读它。
**顺序很重要**：先做 TASK 5.1-5.4（接入 + 跑 + 销毁对称），最后做 TASK 5.5（消费）。这样中间态
不会出现"组件没人写、SceneRenderer 已开始读"的窗口（虽然缺省 true 兜底不会崩，但顺序对更干净）。

## TASK 5.1 — Impl 加 jobSystem 指针 + CullingSystem 成员

文件：`engine/application/scene_preview_render_path.cpp`

1. 顶部 include 区加：
   ```cpp
   #include "engine/rendering/scene_renderer/culling_system.h"
   #include "engine/jobs/job_system.h"
   ```
2. Impl 结构体成员区（当前 L118-120 有 `world` / `assetRegistry` / `resourceRegistry`
   裸指针）加一个 jobSystem 指针，紧邻它们：
   ```cpp
   jobs::JobSystem* jobSystem = nullptr;
   ```
3. Impl 的 system 成员区（当前 L139-144，`renderCameraSystem` / `sceneRenderer` 等
   `std::unique_ptr` 并列处）加：
   ```cpp
   std::unique_ptr<scene_renderer::CullingSystem> cullingSystem;
   ```

## TASK 5.2 — Create() 里赋 jobSystem 指针 + 构造 CullingSystem

文件：`engine/application/scene_preview_render_path.cpp`，`ScenePreviewRenderPath::Create`
（当前约 L559 起）。

1. 定位赋指针段（当前 L572-574）：
   ```cpp
   impl->world = context.world;
   impl->assetRegistry = context.assetRegistry;
   impl->resourceRegistry = context.resourceRegistry;
   ```
   在其后加：
   ```cpp
   impl->jobSystem = context.jobSystem;
   ```
   注：`Create` 入口已调 `ValidateRenderingContext`（当前 L561），BATCH 1 已让它保证
   `context.jobSystem != nullptr`，所以这里直接用，无需再判空。

2. 定位 `impl->sceneRenderer = std::make_unique<...>(...)`（当前 L787-789）。
   在它**之后**加 CullingSystem 构造：
   ```cpp
   impl->cullingSystem = std::make_unique<scene_renderer::CullingSystem>(
       *impl->world, *impl->assetRegistry, *impl->resourceRegistry, *impl->jobSystem);
   ```

## TASK 5.3 — Tick 里编排：cull 在 camera 之后、sceneRenderer 之前

文件：`engine/application/scene_preview_render_path.cpp`，Tick（当前 system 链 L943-951）。

定位：
```cpp
    impl_->renderCameraSystem->OnUpdate();
    impl_->renderLightingSystem->OnUpdate();

    auto renderResult = impl_->sceneRenderer->OnUpdate();
```
在 `renderLightingSystem->OnUpdate();` 之后、`auto renderResult = ...sceneRenderer...` 之前插入：
```cpp
    auto cullResult = impl_->cullingSystem->Run();
    if (cullResult.IsErr()) {
        return Result<void>::Err(cullResult.GetError(), std::string(cullResult.GetMessage()));
    }
```

护栏：必须在 `renderCameraSystem->OnUpdate()`（它写 RenderViewData）之后——cull 依赖
RenderViewData。必须在 sceneRenderer 之前——sceneRenderer 要读 cull 写的 visibility。

## TASK 5.4 — DestroyImpl 里显式 reset CullingSystem

文件：`engine/application/scene_preview_render_path.cpp`，`DestroyImpl()`（当前 L809 起）。

当前 `DestroyImpl()` 显式按序 reset 各 system / cache（当前 L816-821）：
```cpp
    impl_->sceneRenderer.reset();
    impl_->renderLightingSystem.reset();
    impl_->renderCameraSystem.reset();
    impl_->materialCache.reset();
    impl_->meshCache.reset();
    impl_->textureCache.reset();
    DestroyPreviewSceneEntities(*impl_);
    // ... 随后 Unload resource ...
```
在 `impl_->sceneRenderer.reset();` 之后、`impl_->renderLightingSystem.reset();` 之前插入：
```cpp
    impl_->cullingSystem.reset();
```

为什么：CullingSystem 持有 world / assetRegistry / resourceRegistry / jobSystem 裸指针。
虽然它不持有 GPU 资源，但必须在 `DestroyPreviewSceneEntities()` 与 resource Unload **之前**
显式销毁，避免它（理论上）活到所依赖的 world entity / resource 卸载之后。位置与 sceneRenderer
相邻即可（cull 在渲染前跑，销毁顺序上和 sceneRenderer 同档）。

## TASK 5.5 — SceneRenderer 读取 RenderVisibility

文件：`engine/rendering/scene_renderer/scene_renderer.cpp`

1. 顶部 include 区加 `#include "engine/scene/components/render_visibility.h"`。
2. 定位 `OnUpdate` 里的 `world_->ForEachEntityWith<...MeshRenderer, ...LocalToWorld>(...)`
   （当前 L145-147）。**保持查询签名不变**（仍是 `MeshRenderer, LocalToWorld`）。
3. 在该 lambda body 开头、现有 `if (gpuError.IsErr()) return;`（当前 L148-149）之后，
   `if (!meshRenderer.visible) return;`（当前 L151-152）**附近**，加可见性检查：
   ```cpp
   auto* visibility = world_->TryGetComponent<duct::scene::RenderVisibility>(entity);
   if (visibility != nullptr && !visibility->visibleThisFrame) {
       return;
   }
   ```
   注意：现有 lambda 第一个参数当前写的是 `duct::ecs::EntityHandle /*entity*/`（被注释掉了，
   因为没用到）。需要把它改成有名参数 `duct::ecs::EntityHandle entity` 才能传给
   `TryGetComponent`。只改这个参数名，别动其它。

护栏：
- 用 `TryGetComponent` 读，**不要**把 `RenderVisibility` 加进 `ForEachEntityWith` 查询签名。
  原因：缺组件的 entity 必须默认渲染（CullingSystem 未接入、或单测单跑 SceneRenderer 时）。
  加进签名会让缺组件的 entity 被 EnTT 过滤掉、直接不渲染——错误。
- 现有 `MeshRenderer.visible` 检查保留。两者是 AND：`visible == false` 跳过、
  `visibleThisFrame == false` 也跳过。

## BATCH 5 验收

- 构建通过。
- 运行场景预览：相机转向时，背后物体的 draw command 减少（可临时加日志数 drawCommands_.size()
  验证，验证后删掉日志）。
- 现有 render 测试不回归。
- `git diff` 只涉及 scene_preview_render_path.cpp + scene_renderer.cpp。

---

# BATCH 6 — 测试

**目标**：两层测试。CullingSystem 单元测试锁定 cull 正确性与 stale-false 修复；
SceneRenderer 集成测试锁定消费逻辑。

**已核实的测试设施（直接用，不要再猜）**：
- 框架：**gtest**（`#include <gtest/gtest.h>`，`TEST(Suite, Name){...}`）。
- scene_renderer 的测试**都在 `tests/unit/rendering/`**（不存在 `tests/unit/scene_renderer/`）。
- CMake 注册用宏 `duct_add_gtest(<target> SOURCES <file> LIBS <...> LABELS unit)`，
  见 `tests/unit/rendering/CMakeLists.txt`。
- World/资源搭建模式（来自 `test_scene_renderer.cpp` 与 `test_render_camera_system.cpp`）：
  - `duct::ecs::World world;` 直接栈上建。
  - mesh 注册：`resources.RegisterLoaded<MeshResource>(path, std::move(mesh))` +
    `assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash())`。
  - entity：`world.CreateEntity()` → `AddComponent<Transform>` →
    `AddComponent<TransformDirty>` → `AddComponent<MeshRenderer>`（设 `mr.meshRef.assetId`）→
    `ComputeWorldTransforms(world).OnUpdate()` 算出 LocalToWorld。
  - 相机：`world.SetSingleton<RenderViewData>(RenderViewData{.hasActiveCamera=true, ...})`。
  - 矩阵：`float4x4::TryLookAt(eye, target, up)` 和 `float4x4::TryPerspective(fovY, aspect, near, far)`
    都返回 Result，`.Unwrap()` 取值。
- **MeshResource 的 boundingBox 自动算**：三参构造 `MeshResource(verts, indices, submeshes)`
  内部 `ComputeAABB(vertices)`，所以 AABB = 顶点包围盒。控制顶点位置即可控制 world AABB。
- JobSystem 搭建（来自 `tests/unit/jobs/parallel_for_test.cpp`）：
  `jobs::JobSystem system; system.Initialize(JobSystemDesc{.workerCount=2}); ...; system.Shutdown();`
  单线程：`JobSystemDesc{.singleThread=true}`。

## TASK 6.1 — CullingSystem 单元测试

文件（新建）：`tests/unit/rendering/test_culling_system.cpp`

下面是**完整可粘贴**的测试文件骨架。helper 与前 3 个用例已写全；其余用例按同样模式补全
（注释里标了要点）。所有断言用 gtest 宏。

```cpp
#include "engine/rendering/scene_renderer/culling_system.h"

#include "engine/core/math/culling.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/render_visibility.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/core/io/vfs.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <random>
#include <vector>

namespace {

using duct::math::float3;
using duct::math::float4x4;
using duct::resource::MeshResource;
using duct::resource::ResourceTraits;
using duct::resource::StaticMeshVertex;

// 造一个 AABB 大致等于 [center-half, center+half] 的单三角 mesh（顶点位置决定 boundingBox）。
[[nodiscard]] auto MakeMeshAt(float3 center, float half) -> MeshResource {
    return MeshResource(
        std::vector<StaticMeshVertex>{
            {{center.x - half, center.y - half, center.z - half}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
            {{center.x + half, center.y - half, center.z + half}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
            {{center.x, center.y + half, center.z}, {0, 0, 1}, {0.5F, 1}, {1, 0, 0, 1}},
        },
        std::vector<std::uint32_t>{0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 3, 0}});
}

// 标准透视相机：位于原点，看向 -Z（右手系），写 RenderViewData singleton。
void SetForwardCamera(duct::ecs::World& world) {
    auto view = float4x4::TryLookAt(float3{0, 0, 0}, float3{0, 0, -1}, float3{0, 1, 0}).Unwrap();
    auto proj = float4x4::TryPerspective(duct::math::kPi / 4.0F, 16.0F / 9.0F, 0.1F, 1000.0F).Unwrap();
    world.SetSingleton<duct::scene_renderer::RenderViewData>(
        duct::scene_renderer::RenderViewData{.hasActiveCamera = true,
                                             .viewMatrix = view,
                                             .projectionMatrix = proj,
                                             .viewProjectionMatrix = proj * view,
                                             .cameraPosition = float3{0, 0, 0}});
}

// 注册一个已加载 mesh + 一个挂了 MeshRenderer/Transform/LocalToWorld 的 entity，返回 handle。
[[nodiscard]] auto SpawnMeshEntity(duct::ecs::World& world, duct::resource::ResourceRegistry& res,
                                   duct::resource::AssetRegistry& assets, const std::string& path,
                                   duct::core::AssetId assetId, float3 position, float half)
    -> duct::ecs::EntityHandle {
    res.RegisterLoaded<MeshResource>(path, MakeMeshAt(float3{0, 0, 0}, half));
    assets.RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash());
    auto e = world.CreateEntity();
    world.AddComponent<duct::scene::Transform>(e).Unwrap().get().position = position;
    world.AddComponent<duct::scene::TransformDirty>(e);
    auto& mr = world.AddComponent<duct::scene::MeshRenderer>(e).Unwrap().get();
    mr.visible = true;
    mr.meshRef.assetId = assetId;
    return e;
}

// 跑一遍 ComputeWorldTransforms 让 LocalToWorld 就绪。
void UpdateTransforms(duct::ecs::World& world) {
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();
}

[[nodiscard]] auto VisibilityOf(duct::ecs::World& world, duct::ecs::EntityHandle e) -> bool {
    auto* vis = world.TryGetComponent<duct::scene::RenderVisibility>(e);
    return vis != nullptr && vis->visibleThisFrame;
}

// ---------------------------------------------------------------------------

TEST(CullingSystem, FrontObjectVisible) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    auto e = SpawnMeshEntity(world, res, assets, "/m/front", {1, 0}, float3{0, 0, -10}, 1.0F);
    UpdateTransforms(world);
    SetForwardCamera(world);

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_TRUE(VisibilityOf(world, e));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, BehindObjectCulled) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    // 相机看向 -Z，所以 +Z 在背后。
    auto e = SpawnMeshEntity(world, res, assets, "/m/back", {1, 0}, float3{0, 0, 10}, 1.0F);
    UpdateTransforms(world);
    SetForwardCamera(world);

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_FALSE(VisibilityOf(world, e));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, NoActiveCameraKeepsAllVisible) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    auto e = SpawnMeshEntity(world, res, assets, "/m/x", {1, 0}, float3{0, 0, 10}, 1.0F);
    UpdateTransforms(world);
    // 不设相机（无 RenderViewData，或 hasActiveCamera=false）。

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());
    EXPECT_TRUE(VisibilityOf(world, e)); // 段0 reset 成 true，未剔除
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

// TODO 用例 4：null meshRef —— SpawnMeshEntity 后把 mr.meshRef 清空（默认 assetId {0,0}），
//   或直接建只挂 MeshRenderer 不设 meshRef 的 entity；Run() 后 VisibilityOf == true。
// TODO 用例 5：未加载 mesh —— 注册 asset 但不 RegisterLoaded；Run() 后 == true。
// TODO 用例 6（stale-false 回归，关键）：
//   - SetForwardCamera + 背后物体 → Run() → EXPECT_FALSE(VisibilityOf)。
//   - 再 world.SetSingleton<RenderViewData>(RenderViewData{.hasActiveCamera=false}) →
//     Run() → EXPECT_TRUE(VisibilityOf)。证明段0 reset 生效。
// TODO 用例 7（并行 vs oracle，核心）：见下方独立 TEST。
// TODO 用例 8（单线程一致）：见下方独立 TEST。

// 并行 cull 与 TryCullAABBs oracle 必须逐位一致。
TEST(CullingSystem, ParallelMatchesOracle) {
    duct::ecs::World world;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry res(vfs);
    duct::resource::AssetRegistry assets;

    SetForwardCamera(world);
    auto viewResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    ASSERT_TRUE(viewResult.IsOk());
    const auto frustum =
        duct::math::BuildFrustumFromViewProjection(viewResult.Unwrap().get().viewProjectionMatrix);

    // 随机散布 N 个 entity，记录每个的 world AABB 供 oracle 用。
    constexpr int kN = 1000;
    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> dist(-50.0F, 50.0F);
    std::vector<duct::ecs::EntityHandle> entities;
    std::vector<duct::math::AABB> oracleBounds;
    for (int i = 0; i < kN; ++i) {
        const float3 pos{dist(rng), dist(rng), dist(rng)};
        auto e = SpawnMeshEntity(world, res, assets, "/m/n" + std::to_string(i),
                                 {static_cast<std::uint32_t>(i + 1), 0}, pos, 0.5F);
        entities.push_back(e);
    }
    UpdateTransforms(world);
    // 收集 oracle bounds（与 CullingSystem 段3 同样的 TransformAABB）。
    for (auto e : entities) {
        const auto& ltw = world.GetComponent<duct::scene::LocalToWorld>(e).Unwrap().get();
        const auto& mr = world.GetComponent<duct::scene::MeshRenderer>(e).Unwrap().get();
        // 解析 mesh（测试里直接按已知 path 取）：
        auto handle = duct::scene_renderer::FindLoadedMeshResource<MeshResource>(
                          mr.meshRef, assets, res).Unwrap();
        const auto& mesh = res.Get<MeshResource>(handle).Unwrap().get();
        oracleBounds.push_back(duct::math::TransformAABB(ltw.matrix, mesh.GetBoundingBox()));
    }
    std::vector<std::uint8_t> oracleMask(oracleBounds.size(), 0);
    duct::math::CullAABBs(oracleBounds, frustum, oracleMask);

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 4}).IsOk());
    duct::scene_renderer::CullingSystem culling(world, assets, res, jobs);
    EXPECT_TRUE(culling.Run().IsOk());

    for (std::size_t i = 0; i < entities.size(); ++i) {
        EXPECT_EQ(VisibilityOf(world, entities[i]), oracleMask[i] != 0)
            << "mismatch at entity index " << i;
    }
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

// 单线程 JobSystem 结果必须与多线程一致（验证 inline 路径跑同一 body）。
TEST(CullingSystem, SingleThreadMatchesMultiThread) {
    // 同 ParallelMatchesOracle 的布景，但跑两次：一次 singleThread，一次 workerCount=4，
    // 断言每个 entity 的 visibility 相同。提示：把布景抽成 lambda，建两个 World 各跑一次，
    // 或对同一 World 先后用两个 JobSystem 跑（Run 前重置无所谓，段0 会 reset）。
    // 实现时复用上面的 SpawnMeshEntity / SetForwardCamera。
    SUCCEED() << "按注释实现：singleThread 与 workerCount=4 的 visibility 必须逐个相同";
}

} // namespace
```

护栏：
- `FindLoadedMeshResource` 在 `loaded_mesh_resolver.h`，oracle 测试里 include 它即可
  （`#include "engine/rendering/scene_renderer/loaded_mesh_resolver.h"`）。
- 不要在测试里直接调 CullingSystem 的私有方法——只通过 `Run()` + 读组件断言。
- 每个 TEST 自己 Initialize/Shutdown JobSystem，且在同一测试线程（owner 线程）Shutdown。
- 上面留 `TODO` 的用例（4/5/6/8）必须真正补全，不能留 `SUCCEED()` 占位（用例 8 的
  SUCCEED 是示意，最终要换成真实双跑断言）。



## TASK 6.2 — SceneRenderer 集成测试（visibility 消费）

文件（新建）：`tests/unit/rendering/test_scene_renderer_visibility.cpp`

照搬 `test_scene_renderer.cpp` 的布景（MockDevice + bridge + 三个 cache + 注册 mesh/asset），
只在 entity 上额外加/不加 `RenderVisibility`，断言 `GetDrawCommands().size()`。三个用例：

```cpp
// include 区照抄 test_scene_renderer.cpp，并加：
// #include "engine/scene/components/render_visibility.h"

// 复用 test_scene_renderer.cpp 里的 MakeSingleSubmeshMesh()（可复制过来，或抽到 shared header）。
// 下面只示意每个 TEST 的差异点；完整布景照抄 VisibleMeshEmitsDrawCommands。

TEST(SceneRendererVisibility, RenderVisibilityFalseSkipsDrawCommand) {
    // ...标准布景：注册 mesh、建 entity（Transform+TransformDirty+MeshRenderer，visible=true，
    //    meshRef.assetId 设好）、ComputeWorldTransforms、SetSingleton<RenderViewData>{true}...
    // 关键差异：
    world.AddComponent<duct::scene::RenderVisibility>(entity).Unwrap().get().visibleThisFrame = false;
    // ...建 renderer、OnUpdate()...
    EXPECT_TRUE(renderer.GetDrawCommands().size() == 0); // 被 culling 标记不可见 → 跳过
}

TEST(SceneRendererVisibility, MissingRenderVisibilityRendersByDefault) {
    // 标准布景，但【不】加 RenderVisibility 组件。
    // ...OnUpdate()...
    EXPECT_TRUE(renderer.GetDrawCommands().size() == 1); // 缺组件 → 缺省可见 → 正常渲染
}

TEST(SceneRendererVisibility, MeshRendererVisibleFalseStillSkips) {
    // 标准布景，但 mr.visible = false，且 RenderVisibility.visibleThisFrame = true。
    // ...OnUpdate()...
    EXPECT_TRUE(renderer.GetDrawCommands().size() == 0); // 作者开关 false → 仍跳过（AND 关系）
}
```

护栏：
- 这三个用例验证的是 **SceneRenderer 的消费逻辑**（BATCH 5 TASK 5.4），不是 culling 算法。
- 不要在这里跑 CullingSystem——直接手设 RenderVisibility 值，隔离测消费侧。

## TASK 6.3 — 注册测试到 CMake

文件：`tests/unit/rendering/CMakeLists.txt`

在文件末尾追加两个 `duct_add_gtest`（照抄现有 `duct_test_render_camera_system` 的格式）：
```cmake
duct_add_gtest(duct_test_culling_system
    SOURCES test_culling_system.cpp
    LIBS
        duct_core
        duct_ecs
        duct_scene
        duct_scene_renderer
        duct_resource
        duct_jobs
    LABELS unit
)

duct_add_gtest(duct_test_scene_renderer_visibility
    SOURCES test_scene_renderer_visibility.cpp
    LIBS
        duct_core
        duct_resource
        duct_rhi
        duct_gpu_bridge
        duct_gpu_upload
        duct_ecs
        duct_scene
        duct_scene_renderer
    LABELS unit
)
```
注：`test_scene_renderer_visibility` 用 MockDevice，需要和 `duct_test_scene_renderer_unit`
相同的 LIBS（含 rhi/gpu_bridge/gpu_upload）。`test_culling_system` 不碰 GPU，但需要 `duct_jobs`。
MockDevice 来自 `tests/shared/rendering/mock_rhi_device.h`（已被现有 render 测试使用，无需额外 LIBS）。

## BATCH 6 验收

- 新测试通过：
  ```
  .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure -R "culling|visibility"
  ```
- 全套测试不回归。
- **必须真实通过的两个核心锁**：`CullingSystem.ParallelMatchesOracle`（并行结果 == CullAABBs
  oracle）和 stale-false 回归用例（补全的用例 6）。这两个绿了，feature 才算正确。
- 用例 8（单线程 vs 多线程）的 `SUCCEED()` 占位必须替换成真实断言。

---

# 完成后的收尾

1. 跑全套测试，确认无回归。
2. 删除 BATCH 5 验收时临时加的调试日志（若有）。
3. 更新 `docs/architecture/IMPLEMENTATION_STATUS.md`：Scene Renderer PBR 行的"无 frustum culling"
   改为已实现 v0，并注明 JobSystem 已有首个消费者。
4. 按 Conventional Commits 提交（建议按 BATCH 分多个 commit，或一个
   `feat(rendering): add parallel frustum culling via JobSystem`）。
5. 不要自行 push 或建 PR，除非用户明确要求。
