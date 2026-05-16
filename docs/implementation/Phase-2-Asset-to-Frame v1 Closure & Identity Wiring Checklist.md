# Phase 2 Asset-to-Frame v1 Closure & Identity Wiring Checklist

> Created: 2026-05-13
> Baseline: `main` at `387990a` (`refactor(resource): use project-stable asset identity`).
> Baseline working tree at plan creation: clean. Branch tracked `origin/main`.
> Scope: 收口 `docs/implementation/2026-05-08-asset-to-frame-v1-parallel.md`
> 中尚未完成的 B18 / B21 / B22 / B23，并消化最近一次身份系统
> 重构（`AssetId = core::Guid`、`.ductmanifest` v2、tool-side
> `duct_asset_database`）带来的端到端验证缺口。
> 不引入新功能，不改动渲染算法，不开 Phase 3。

> Completion update (2026-05-16): closure implementation pass landed for the runtime identity wiring path. Slot A/B shared test fixtures were added, the target rendering unit tests now use the shared `MockDevice`, Slot C CPU Asset-to-Frame E2E was registered, Slot D ScenePreview now boots through manifest mount + LoadPlan + synchronous resource load, and Slot E regression/docs gates were refreshed against `debug-nmake` (`127` CTest entries, `120` enabled by default, `7` GPU/window disabled).

---

## 0. Mandatory Pre-Read

按顺序读完再下手：

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/00-overview.md`
5. `docs/architecture/02-systems/06-resource.md`
6. `docs/architecture/01-core/03c-rendering-scene.md`
7. `docs/architecture/02-systems/24-camera.md`
8. `docs/architecture/05-infrastructure/12-application.md`
9. `docs/architecture/05-infrastructure/module-registry.md`
10. `docs/implementation/phase-2-pre-b14-architecture-boundary-closure-plan.md`
11. `docs/implementation/2026-05-08-asset-to-frame-v1-parallel.md`（B18 / B21 / B22 / B23 章节）
12. `docs/implementation/phase-2-batch-12-resource-manifest-consumption-loading-v0-plan.md`
13. `tools/check_include_boundaries.py`

---

## 1. Verdict — 当前实现状态对账

### 已落地（不要重做）

| 区域 | 已落地内容 | 关键 commit |
|------|-----------|-------------|
| Pre-B14 边界收口 | `EngineContext` / `IRenderPath` / `ScenePreviewRenderPath` / `duct_rhi_vulkan` 拆分 / 含 `engine/rendering/vulkan/CMakeLists.txt` | `3cc59d1`、`b251a92` |
| B14 LoadPlan | `engine/resource/load_plan.{h,cpp}` + `tests/unit/resource/test_load_plan.cpp` | `f4f74ab` |
| B15 Async Loading Contract v0 | `resource_load_status.h`、`resource_load_queue.{h,cpp}` + `test_resource_load_queue.cpp` | `f4f74ab` |
| B16 Camera Contract & System | `engine/camera/**`、`scene::SceneCameraView` / `SceneViewport` 共享契约、`RenderViewData.hasActiveCamera` | `b956ad4` |
| B17 Postprocess Skeleton | `duct_postprocess` target、`AddTonemapPass()`、`test_postprocess.cpp` | `6f0931d` |
| B19 MaterialResource v1 | `ValidateMaterial()`、`.ductmaterial` v0/v1 双版本读取、v1 写出（含全部 4 个 texture AssetId） | `558c3bd`、`e1830b2` |
| B20 SceneRenderer Material GPU v1 | `GpuMaterialCache` 五绑定布局、独立 fallback texture、`DrawCommand` PBR 字段 | `558c3bd`、`36ce904`、`e1830b2` |
| Identity Refactor | `core::Guid` (UUIDv4)、`AssetId` 别名、`tools/asset_database/`、`.ductmanifest` v2 canonical UUID 串 | `387990a` |

### 仍欠（本计划负责收口）

| 缺口 | 原计划批次 | 现状 |
|------|------------|------|
| 共享 mock RHI 设备 fixture（`tests/shared/rendering/mock_rhi_device.h`） | B18 | 7 个 rendering 测试各自复制 `MockDevice`：`test_frame_graph` / `test_gpu_bridge_types` / `test_gpu_mesh_cache` / `test_gpu_mesh_upload` / `test_gpu_texture_cache` / `test_gpu_material_cache` / `test_scene_renderer` |
| 共享临时目录助手（`tests/shared/temp_dir.h`） | B21 前置 | 文件不存在；`test_importer_manifest.cpp` / `test_manifest_e2e_load.cpp` 仍在本地写 `CreateTempDir()` |
| Asset-to-Frame CPU E2E 集成测试（`tests/integration/asset_to_frame/test_asset_to_frame_e2e.cpp`） | B21 | 文件不存在；这是跨 Resource/Scene/Camera/SceneRenderer 的 CPU/mock-device 集成门，不能放入 `tests/unit/resource/**`，也不能用 GPU/window 集成测试替代 |
| ScenePreview sample 走 manifest + LoadPlan | B22 | `engine/application/scene_preview_render_path.cpp` 仍走程序化 fallback 资源；未消费 `MountAssetManifest` / `BuildLoadPlan` |
| 回归门 + 文档同步 | B23 | `docs/architecture/05-infrastructure/module-registry.md`、`00-overview.md`、`AGENTS.md` 未反映 `duct_postprocess` / `duct_camera` / `duct_rhi_vulkan` / `duct_asset_database` 全集 |
| AssetDatabase 端到端验证 | identity refactor 后续 | `tests/unit/tools/test_asset_database.cpp` 已存在，但 importer → `.ductproject/asset_db.json` → manifest v2 → engine load 的 round-trip 整链路尚未在测试中拼起来 |

---

## 2. Non-Negotiable Guardrails

1. Runtime 与非工具测试（`engine/**` + `runtime-app` + `editor-app` + `tests/unit/**` + `tests/integration/rendering/**` + `tests/integration/asset_to_frame/**`）不得 include `<nlohmann/json.hpp>`，不得链接 `duct_asset_manifest_io` / `duct_asset_database`。
2. `duct_scene_renderer` 不得 include `engine/camera/**`，不得 include `engine/rendering/vulkan/**`，不得 include 任何 application 头。
3. `duct_resource` 不得新增对 rendering / application / 工具侧 JSON 的依赖。
4. 不允许引入路径 hash、临时映射、test-only AssetId 当真 ID 用——所有 AssetId 必须经 `core::GenerateGuidV4()` 或 `tools/asset_database` 分配；测试可使用 `ParseGuid("…")` 写常量 UUID，但不得拼装 `Guid{n, m}` 整数字面量当“可读 ID”。
5. 同步加载语义不变；任何看起来需要 worker thread 的改动，停下并写新 plan，不要在本计划落地。
6. 任何文档更新只覆盖确实变化的小节；禁止顺手大段重写无关章节。
7. 单提交单意图，遵循 `type(scope): subject` Conventional Commits。

---

## 3. Execution Slots

按顺序合，每 slot 独立可构建可测。SlotA 是其他 slot 的前置（共享 fixture），SlotE 是最后的 docs+gate。

- SlotA Shared Mock RHI device fixture extraction ← B18
- SlotB Shared temp_dir helper ← B21 前置（也用于 importer/manifest 集成测试）
- SlotC Asset-to-Frame CPU E2E integration test ← B21
- SlotD ScenePreview sample wiring through manifest+LoadPlan ← B22
- SlotE Regression gate + docs sync ← B23

---

### Slot A — Shared `mock_rhi_device.h` Extraction（B18 收口）

**Goal**：消除 7 份重复 `MockDevice`，把行为最完整的版本抽到共享 header；不改任何渲染行为，不新增断言。

**Write Scope**

- 新增：`tests/shared/CMakeLists.txt`（INTERFACE library `duct_test_shared`，如果尚不存在）
- 新增：`tests/shared/rendering/mock_rhi_device.h`
- 修改：`tests/CMakeLists.txt`（`add_subdirectory(shared)`，如果尚不存在）
- 修改：`tests/unit/rendering/test_frame_graph.cpp`、`test_gpu_bridge_types.cpp`、`test_gpu_mesh_cache.cpp`、`test_gpu_mesh_upload.cpp`、`test_gpu_texture_cache.cpp`、`test_gpu_material_cache.cpp`、`test_scene_renderer.cpp`
- 修改：`tests/unit/rendering/CMakeLists.txt`（让需要 shared include path 的 test target 链接 `duct_test_shared`，只做必要 target）

**抽取规则**

1. 以 `test_scene_renderer.cpp` / `test_gpu_material_cache.cpp` / `test_gpu_texture_cache.cpp` 三份合并出最完整的 mock：
   - buffers + textures + samplers + descriptor set / layout + shader module + pipeline 创建 stub。
   - 缺哪个 path 哪个测试就 union 哪个分支，不要砍接口。
2. 命名空间：`duct::tests::rendering`，类型保留 `MockDevice`、`MockBuffer`、`MockTexture` 等已用名，便于无差异替换。
3. 不写 `.cpp`：mock 是只用于测试的 shared header，全 inline / `static inline`。多 TU include 不得违反 ODR——所有自由函数加 `inline`，所有静态状态封装到类内成员而非 TU 全局。
4. 每个 `MockDevice` 在测试里被 new 出来的字段（如 `buffers_.emplace_back()` 占 0 号 sentinel）必须保留行为。

**禁止**

- 在抽取 PR 里改任何 `assert(...)` 条件、添加新测试、修 mock 行为。
- 在 mock 里包含 `engine/application/**`、`engine/camera/**`、JSON 工具链、Vulkan 后端头。
- 把 mock 暴露到非测试代码路径（不进 `engine/`、不进 `runtime-app/`）。
- 从 `tests/integration/**` 直接 include `tests/unit/rendering/**`；跨测试套件复用只能走 `tests/shared/**`。

**Tests / Acceptance**

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake `
  --target duct_test_frame_graph duct_test_gpu_bridge_types duct_test_gpu_mesh_cache `
           duct_test_gpu_mesh_upload duct_test_gpu_texture_cache duct_test_gpu_material_cache `
           duct_test_scene_renderer_unit
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit `
  -R "duct_test_(frame_graph|gpu_bridge_types|gpu_mesh_cache|gpu_mesh_upload|gpu_texture_cache|gpu_material_cache|scene_renderer_unit)$" --output-on-failure
python tools\check_include_boundaries.py --root .
```

**Stop Conditions**

- mock 被任何非 tests/** 文件 include → 立即停。
- 抽取后任何上述测试出现行为差异（assert 触发 / 失败计数变化）→ 立即停，回退、查 union 漏的分支。
- mock 引入 ODR 警告或 link 重复符号 → 立即停。
- 为了让 shared mock 可见而把 application/platform/Vulkan/backend include 拉进 unit rendering 测试 → 停。

**Commit**

`test(rendering): extract shared MockDevice fixture`

---

### Slot B — `tests/shared/temp_dir.h`（B21 前置）

**Goal**：把目前散落在多处的 `CreateTempDir()` / `RemoveTempDir()` 收敛到一份 RAII 助手，供 SlotC 与现有 importer / manifest 集成测试复用。

**Write Scope**

- 新增：`tests/shared/temp_dir.h`
- 修改：`tests/shared/CMakeLists.txt`（若 SlotA 已创建 `duct_test_shared`，只补 include path / header 归属；若 SlotA 未单独落地，则在本 slot 创建）
- 修改：`tests/CMakeLists.txt`（如果尚未 `add_subdirectory(shared)`）
- 修改：`tests/integration/tools/test_importer_manifest.cpp`、`test_manifest_e2e_load.cpp` —— 替换内部 CreateTempDir/RemoveTempDir 为共享助手；其它没用到的不动。

**Contract**

```cpp
namespace duct::tests {
class TempDir {
public:
    // 在 std::filesystem::temp_directory_path() 下创建唯一目录。
    // 名称包含 PID + 单调计数器以避免并发碰撞。
    [[nodiscard]] static auto Create(std::string_view label) -> Result<TempDir>;
    ~TempDir();                                  // RAII 删除
    TempDir(const TempDir&) = delete;
    auto operator=(const TempDir&) -> TempDir& = delete;
    TempDir(TempDir&&) noexcept;
    auto operator=(TempDir&&) noexcept -> TempDir&;
    [[nodiscard]] auto Path() const noexcept -> const std::filesystem::path&;
    [[nodiscard]] auto Subpath(std::string_view rel) const -> std::filesystem::path;
private:
    explicit TempDir(std::filesystem::path p) noexcept;
    std::filesystem::path path_;
};
} // namespace duct::tests
```

- 析构使用 `std::filesystem::remove_all` + `error_code` 重载，吞错但写 stderr 警告，禁止抛异常。
- 移动后的源对象必须把 `path_` 置空，不再二次删除。
- 全 inline header（与 mock 一样不引入 `.cpp`，目标是 INTERFACE 即可）。

**Tests / Acceptance**

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake `
  --target duct_test_importer_manifest duct_test_manifest_e2e_load
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake `
  -R "duct_test_(importer_manifest|manifest_e2e_load)$" --output-on-failure
```

**Stop Conditions**

- 进 runtime / engine / editor 任何 target 的 include 路径 → 停。
- 为迁移 TempDir 顺手重写所有临时目录测试 → 停；本 slot 只迁移后续 SlotC 必需和已经点名的 integration tools 测试。
- 析构在测试失败路径下泄漏目录 → 停（必须 RAII，即使 assert 失败也清理）。

**Commit**

`test(shared): add TempDir RAII helper`

---

### Slot C — Asset-to-Frame CPU E2E 集成测试（B21 收口）

**Goal**：在不依赖 GPU/window 的前提下，把 manifest → mount → load_plan → load → SceneWorld → Camera → SceneRenderer → DrawCommand 整条 CPU 路径串起来一次性证明。同时验证身份系统重构后的 AssetId（UUIDv4）端到端贯通。

**Write Scope**

- 新增：`tests/integration/asset_to_frame/test_asset_to_frame_e2e.cpp`
- 新增：`tests/integration/asset_to_frame/CMakeLists.txt`
- 修改：`tests/integration/CMakeLists.txt`（`add_subdirectory(asset_to_frame)`）
- 注册：`duct_test_asset_to_frame_e2e`，label 为 `integration;asset_to_frame`，**不得**加 `gpu` / `window` / `vulkan` / `tools`
- 链接：`duct_core` `duct_resource` `duct_ecs` `duct_scene` `duct_camera` `duct_scene_renderer` `duct_gpu_bridge` `duct_gpu_upload` + `duct_test_shared`

**测试流程（单文件、单测试 binary、多个 case）**

- `TempDir::Create("a2f")` → mount 到 VFS `/asset_to_frame`。
- 用 `core::GenerateGuidV4()` 产生 mesh / texture / material 三个 AssetId。
- 用 `WriteMeshToBytes()` / `WriteTextureToBytes()` / `WriteMaterialToBytes()` 写出 `.ductmesh` / `.ducttexture` / `.ductmaterial` 到 temp dir。
- 在代码里手搭 `AssetManifest{ manifestVersion=2, rootMeshAssetId=mesh, assets={mesh,texture,material}, dependencies={ material→texture, usage=Albedo } }`。
- `ValidateAssetManifest` → `MountAssetManifest` → `BuildLoadPlan`。
- 按 `LoadPlan.batches` 顺序对每个 node 调用 `LoadResourceNow<T>`（dispatch by `node.kind` → MeshResource / TextureResource / MaterialResource）。
- 建 `ecs::World`、`SceneWorld`、`ComputeWorldTransforms`。
- 创建 entity：`Transform` + `LocalToWorld` + `MeshRenderer{meshRef, materialRef}`；并创建相机 entity：`Transform` + `camera::CameraComponent{ active=true }`。
- 写 `scene::SceneViewport{ aspectRatio=16/9 }` 单例。
- Run：`ComputeWorldTransforms` → `camera::CameraSystem` → `scene_renderer::RenderCameraSystem` → `SceneRenderer::OnUpdate`（接 mock device，借 SlotA 的 `tests/shared/rendering/mock_rhi_device.h`）。
- 断言：见下。

**Assertions**

| # | 内容 |
|---|------|
| AF1 | `MountAssetManifest` 返回 Ok，`registeredCount == 3`，`rootMeshAssetId == mesh` |
| AF2 | `BuildLoadPlan` 返回 Ok，`plan.nodes.size() == 3`，`plan.batches.size() >= 2`，且 texture 所在 batch 的下标严格小于 material 所在 batch 的下标 |
| AF3 | 三个 `LoadResourceNow<T>` 全部 Ok，`ResourceTraits<T>::GetTypeHash()` 与 `LoadNode.request.expectedTypeHash` 完全一致 |
| AF4 | Loaded `MaterialResource` 的 `GetAlbedoMap().assetId == texture` |
| AF5 | `CameraSystem` 写出的 `SceneCameraView::hasActiveCamera == true`，`viewProjectionMatrix` 所有元素均为有限浮点 |
| AF6 | `SceneRenderer::OnUpdate` 后恰好 1 条 `DrawCommand`，其 `indexCount == loaded mesh.GetIndexCount()`，`material.baseColorFactor` 与 loaded material 一致 |
| AF7 | 把 `CameraComponent.active = false` 重跑后，`SceneCameraView::hasActiveCamera == false` 且 `DrawCommand` 数量为 0 |
| AF8 | 用同一 manifest 重新 `MountAssetManifest`（默认 `allowIdempotent=true`）→ `alreadyPresentCount == 3`，`registeredCount == 0`；再次 `LoadResourceNow` 同 AssetId → 返回的 `ResourceHandle` 仍指向已加载资源（refcount 增加，资源数据相等） |

**禁止**

- 不解析 JSON（不 link `duct_asset_manifest_io`）。手搭 `AssetManifest` 即可。
- 不依赖 importer 二进制；测试必须能在没有 `duct_asset_importer.exe` 的环境跑。
- 不读 repo 内的固定二进制 fixture。
- 不放入 `tests/unit/resource/**`，不为它放宽 resource unit boundary checker。该测试是跨模块 CPU integration。
- 不从 integration 测试 include `tests/unit/rendering/**`；mock 必须来自 `tests/shared/rendering/**`。

**Tests / Acceptance**

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake `
  --target duct_test_asset_to_frame_e2e
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake `
  -R duct_test_asset_to_frame_e2e$ --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake `
  -L integration -LE "gpu|window|vulkan" -R duct_test_asset_to_frame_e2e$ --output-on-failure
python tools\check_include_boundaries.py --root .
```

**Stop Conditions**

- 测试需要真实 GPU/window → 停，必须用 SlotA 的 mock device。
- 出现 `Guid{0xAAAA, 0xBBBB}` 这类伪 UUID 字面量 → 停，使用 `GenerateGuidV4()` 或 `ParseGuid("…")`。
- 测试链接 `duct_asset_manifest_io` 或 `nlohmann_json` → 停。
- 为了让测试落在 `tests/unit/resource/**` 而放宽 checker → 停；改测试位置。

**Commit**

`test(asset-to-frame): add CPU asset-to-frame e2e integration test`

---

### Slot D — ScenePreview Sample Wiring 升级（B22 收口）

**Goal**：让 "scene" 渲染模式不再用程序化 `RegisterLoaded` 资源作为默认路径，而是走 `MountAssetManifest` + `BuildLoadPlan` + `LoadResourceNow` 这条与 SlotC 同构的路径，证明真实 app 入口能跑通同一条契约。保留的 fallback 只能是 app-private sample bootstrap 的显式降级，不得成为项目资产加载语义。

**Write Scope**

- 修改：`engine/application/scene_preview_render_path.{h,cpp}`
- 新增（如果有必要拆分）：`engine/application/scene_preview_bootstrap.{h,cpp}` —— 仅放入 manifest 构建/写盘/挂载逻辑
- 修改：`engine/application/CMakeLists.txt`（按需加 `duct_resource`、`duct_camera` 的链接 —— 大概率已经在 EngineContext 引入时就有了，确认即可）
- 修改：`docs/architecture/05-infrastructure/12-application.md` 的 sample 路径描述（一段，不大改）
- 不动：`engine/rendering/scene_renderer/**`、`engine/camera/**`、`duct_runtime` / `duct_editor` 的链接关系。

**Required Direction**

- `ScenePreviewRenderPath::Create` 内部：
  - 用 `core::GenerateGuidV4()` 分配 mesh / texture / material 的 AssetId（一次性，存到 Impl）；这些 GUID 只代表本进程内生成的 sample 资产，不写入 repo、不写入持久 scene/material/manifest 文件、不进入 public runtime/project contract；
  - 把 sample 网格、纹理、材质 `Write*ToBytes()` 后写到一个 app-private process-local 临时目录（`std::filesystem::temp_directory_path()` 子目录）；禁止写 `resources/sample/` 或任何 repo 内目录；
  - 在 `EngineContext::vfs` 上 `Mount(...)` 该目录到 `/sample`；
  - 构建 in-code `AssetManifest{ version=2, ... }`，调用 `MountAssetManifest` + `BuildLoadPlan` + `LoadResourceNow<T>`；
  - 用真正的 `ResourceRef<T>` 接到 `MeshRenderer`，不要再手 `RegisterLoaded`。
- fallback 只能覆盖 app-private sample 生成失败场景，并且必须命名/注释为 `sample fallback` 或等价语义；项目资产 manifest/load 失败必须返回 `Err`，不得自动替换默认 mesh/material/texture。
- 如果保留 fallback，必须满足：不注册进 `AssetRegistry` 作为项目资产、不序列化、不暴露为 `ScenePreviewRenderPath` 外部 API、不被 docs 描述为 runtime 资源恢复策略；日志 Warn 之外，创建路径应保留结构化错误上下文。
- 相机依旧通过 `camera::CameraComponent` + `camera::CameraSystem` 写 `SceneCameraView`，不得回到 `BuildBootstrapSceneCameraView` 直写。
- `ScenePreviewRenderPath::Shutdown` 必须确保：渲染器侧 GPU cache → GPUResourceBridge → resource handles 释放顺序正确；temp dir 在进程退出时清理（用 RAII，不要 `atexit`）。
- 不得让 `duct_application` 链 `duct_asset_manifest_io`：manifest 是手搭的 `AssetManifest`，不写 JSON。

**禁止**

- 把 sample 资源 commit 到 repo（保持 process-local 生成）。
- 把 `nlohmann_json` 拉进 `duct_application`。
- 在本 slot 顺手扩 `ManifestAssetKind` / `ManifestDependencyUsage`。Normal / MR / Emissive 仍然只在 CPU 材质里跑，manifest 依赖只声明 albedo（v1 schema 限定）。
- 用硬编码 `Guid{...}`、路径 hash、输出文件名 hash、runtime handle 或 magic constant 当 sample/project AssetId。
- 因 sample 生成失败而静默继续渲染；必须可观测、可定位，且不污染项目资产 contract。

**Tests / Acceptance**

现有非 GPU 测试仍 pass：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L integration -LE "gpu|window|vulkan" --output-on-failure
```

若本机有 GPU/window，跑可视烟雾验证（不强制 CI）：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake `
  -L "gpu|window|vulkan" -R "duct_test_scene_renderer_e2e$" --output-on-failure
```

`tools\check_include_boundaries.py --root .` 必须仍 pass。

**Stop Conditions**

- `engine/application/**` 出现 `nlohmann/json.hpp` → 停。
- `duct_scene_renderer` 出现对 `engine/camera/**` 的 include → 停。
- sample 文件被写到 repo 里（非 `temp_directory_path()` 子目录）→ 停。
- `ScenePreviewRenderPath` 又开始直接构造 `SceneCameraView` → 停。
- `ScenePreviewRenderPath` 的 fallback 逻辑开始处理项目资产加载失败，或进入 public API / 持久格式 / 架构文档主路径 → 停。
- `RegisterLoaded<T>()` 仍是 scene preview 默认 sample 资源路径 → 停；默认必须是 manifest + load-plan + load。

**Commit**

`feat(application): wire scene preview through manifest+load-plan path`

---

### Slot E — Regression Gate + Docs Sync（B23 收口）

**Goal**：把上面四个 slot 落定后的真实状态写进文档与边界检查，确保 main 的“说明”和“代码”一致；锁定 v1 范围的依赖语义；为下一阶段开新 plan 留干净起点。

**Write Scope**

- 修改：`docs/architecture/00-overview.md`（更新 phase 2 状态注脚 + module list）
- 修改：`docs/architecture/AGENTS.md`（更新当前真实 target 数量与列表）
- 修改：`docs/architecture/05-infrastructure/module-registry.md`（确保列出 `duct_camera` `duct_postprocess` `duct_rhi_vulkan` `duct_asset_database` `duct_asset_manifest_io` `duct_asset_importer_core` 的依赖矩阵；移除任何提到 `scene_render_path` 在 `duct_scene_renderer` 的描述）
- 修改：`docs/architecture/02-systems/06-resource.md`（追加“Asset-to-Frame v1 收尾后状态：manifest v2 / LoadPlan / LoadResourceNow / sample 路径”一段）
- 修改：`docs/architecture/01-core/03c-rendering-scene.md`（SceneRenderer 的输入契约现状，删除 sample bootstrap 描述）
- 修改：`docs/architecture/02-systems/24-camera.md`（确认 `SceneCameraView` / `SceneViewport` 在 `duct_scene` 的归属表述）
- 修改：`docs/architecture/05-infrastructure/28-testing.md`（更新当前测试总数 + label 矩阵）
- 修改：`tools/check_include_boundaries.py`（按需加规则；至少必须显式禁止 `engine/**` 与 `runtime-app/**` 引入 `nlohmann/json.hpp` 与 `duct_asset_manifest_io` 头）

**Required Checks（写成静态 grep + 现有 ctest 即可，不引入新 framework）**

| # | 检查 | 实现方式 |
|---|------|----------|
| G1 | runtime / engine 不链接 `duct_asset_manifest_io` / `duct_asset_database` | `rg -n "duct_asset_manifest_io|duct_asset_database" engine runtime-app editor-app -g "CMakeLists.txt" -g "*.cmake"` 必须为空 |
| G2 | runtime 与非工具测试不 include `<nlohmann/json.hpp>` | `rg -n "nlohmann/json.hpp" engine runtime-app editor-app tests/unit tests/integration/rendering tests/integration/asset_to_frame` 应为空 |
| G3 | `engine/rendering/scene_renderer/**` 不 include `engine/camera/**` 或 `engine/application/**` 或 `engine/rendering/vulkan/**` | `tools/check_include_boundaries.py` 已覆盖；本 slot 复跑确认 |
| G4 | `engine/rendering/postprocess/**` 不 include ECS / Scene / Resource / Camera | `rg -n "engine/(ecs|scene|resource|camera)/" engine/rendering/postprocess` → 空 |
| G5 | LoadPlan 在 1k+ 节点上仍线性 | 在 `test_load_plan.cpp` 增加一个 1024 节点 + 链式依赖 case，断言耗时 < 50ms 或仅断言 batches 数量与节点数量关系（CI 友好，先选后者） |
| G6 | manifest 依赖语义只覆盖 albedo | 在 `test_asset_manifest.cpp` 增加一条断言：枚举值集等于 `{ Unknown, Albedo }`，新增枚举必须显式过 review |
| G7 | 所有新增 public result-returning API `[[nodiscard]]` | `rg -n "auto.*->\s*Result<" engine/resource engine/camera engine/rendering/postprocess` 人工抽查；本 slot 不动代码，仅记录差异 |
| G8 | 全量 NMake 配置 / 构建 / ctest 通过 | 见下方 Full Gate |
| G9 | Asset-to-Frame E2E 不绕过测试边界 | `test_asset_to_frame_e2e.cpp` 必须位于 `tests/integration/asset_to_frame/**` 或等价跨模块测试目录，label 不含 `gpu/window/vulkan/tools`，且不 include `tests/unit/**` |
| G10 | ScenePreview sample identity 不外溢 | `engine/application/scene_preview_render_path.*` 不出现 `Guid{...}` 伪 ID、path-hash ID、repo 内 sample 写盘路径；sample GUID 只由 `GenerateGuidV4()` 生成 |

**Full Gate**

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L integration -LE "gpu|window|vulkan" --output-on-failure
python tools\check_include_boundaries.py --root .
rg -n "nlohmann/json.hpp" engine runtime-app editor-app tests/unit tests/integration/rendering tests/integration/asset_to_frame
rg -n "duct_asset_manifest_io|duct_asset_database" engine runtime-app editor-app -g "CMakeLists.txt" -g "*.cmake"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -N
```

最后一条 `-N` 用来更新文档里的“当前注册测试数量”。

**Stop Conditions**

- 文档描述未来架构而非已落地代码 → 停，删未来描述或推到下一份 plan。
- 为消 boundary 警告把 checker 规则放宽 → 停，要么修代码要么开新 plan。
- CI 以“跳过测试”绕过失败 → 停。

**Commit**

`docs: close phase 2 asset-to-frame v1 with regression gate`

---

## 4. Identity-Refactor Aftermath（贯穿 Slot C / D / E，不单列 slot）

`387990a` 改动很大，需要在做 SlotC / SlotD 的同时顺便完成下面的最小验证，避免遗留洞：

- **AssetId UUID 字面量约定**：测试中如需稳定 UUID，统一用 `core::ParseGuid("01234567-89ab-4cde-8f01-23456789abcd").Unwrap()` 风格写法；禁止在 runtime 代码或 manifest 默认值里写硬编码字面量。
- **ScenePreview sample GUID 约定**：`engine/application/scene_preview_render_path.*` 中的 process-local sample 资产必须使用 `core::GenerateGuidV4()` 生成并保存在 path impl 状态中；这些 GUID 只用于当前进程临时 sample，不得写入持久文件、docs 主契约或对外 API。真实 project asset identity 只能由 importer/tool 侧 `duct_asset_database` 分配。
- **AssetDatabase round-trip**：SlotE 顺手新增一条 `tests/unit/tools/test_asset_database.cpp` 已有 case 不够覆盖时的补充—— `FindOrCreateAsset(sourceA, …)` 两次返回同一 AssetId、不同 `(sourcePath, kind, slot, outputPath)` 返回不同 AssetId、`WriteAssetDatabaseToJson` → `ParseAssetDatabaseFromJson` 完全往返；如已有则跳过。
- **manifest v2 拒绝 v0/v1**：`engine/resource/asset_manifest.cpp:24` 已 hardcode `manifestVersion != 2` → `InvalidData`，SlotC 在 `test_asset_manifest.cpp` 加一条断言锁定该错误信息，避免回退。
- **importer → asset_db.json → manifest v2 → engine load** 的端到端集成已在 `tests/integration/tools/test_manifest_e2e_load.cpp` 覆盖，本计划不重复——但 SlotE 的 G1/G2 grep 必须确认它仍在 integration label 下且 runtime 不依赖该路径。

---

## 5. Out of Scope（明确不做）

| 项 | 原因 | 后续归处 |
|---|------|----------|
| Worker thread 化 ResourceLoadQueue | B15 明确写过 v0 同步；要落地异步必须配合 GPU upload 线程模型 | 单开 async loading plan |
| `.ductbundle` 运行时读取 / cook pipeline | 与 manifest v2 schema、Asset DB 持久化绑定 | 单开 cook & bundle plan |
| Manifest 扩 normal / MR / emissive 依赖 | 影响 importer JSON、validator、tests，与渲染 PBR 视觉同时改更合理 | 单开 manifest schema v3 plan |
| 视觉 PBR / Bloom / TAA / DOF / SSAO | 与 shader pipeline、HDR 资源管线一并 | 单开 postprocess visuals plan |
| Editor asset browser UI | 编辑器层尚未启动 | Phase 4 |
| Hot reload | 需要文件监视 + 资源 invalidate 协议 | Phase 4 |
| Physics / Animation / Audio / Save | Phase 3 | 各自模块 plan |

---

## 6. Final Stop / Go Gate（合并到 main 前必须全 true）

- SlotA / SlotB / SlotC / SlotD / SlotE 顺序合入 main，每提交单独可 build。
- `python tools\check_include_boundaries.py --root .` pass。
- `ctest --preset debug-nmake -L unit` pass。
- `ctest --preset debug-nmake -L integration -LE "gpu|window|vulkan"` pass。
- `rg -n "nlohmann/json.hpp" engine runtime-app editor-app tests/unit tests/integration/rendering tests/integration/asset_to_frame` 输出空。
- `rg -n "duct_asset_manifest_io|duct_asset_database" engine runtime-app editor-app -g "CMakeLists.txt" -g "*.cmake"` 输出空。
- `tests/integration/asset_to_frame/test_asset_to_frame_e2e.cpp` 存在，label 为 `integration;asset_to_frame`，不含 `gpu/window/vulkan/tools`，不 include `tests/unit/**`。
- 文档里关于 `scene_render_path` 在 `duct_scene_renderer` 的描述全部删除。
- `docs/architecture/05-infrastructure/module-registry.md` 的 target 列表与实际 CMake 一致。
- 没有引入新公开 API 走捷径用 path hash / runtime handle / 临时映射当 AssetId（OVR-000）。

任一不满足就停，不要进 Phase 3，也不要开新功能 plan。

---

## 7. Commit Strategy（5 个原子提交）

1. `test(rendering): extract shared MockDevice fixture`
2. `test(shared): add TempDir RAII helper`
3. `test(asset-to-frame): add CPU asset-to-frame e2e integration test`
4. `feat(application): wire scene preview through manifest+load-plan path`
5. `docs: close phase 2 asset-to-frame v1 with regression gate`

每个提交独立 build & test 通过；除 `docs:` 提交外不混排无关风格修改。

---

## 8. Change Log

| Date | Change |
|------|--------|
| 2026-05-13 | Initial closure checklist for Asset-to-Frame v1（B18/B21/B22/B23）+ identity refactor 端到端验证 |

---

> Review correction（2026-05-13）：本 checklist 已把跨模块 Asset-to-Frame E2E 从
> `tests/unit/resource/**` 修正为 CPU integration gate，并把 reusable mock RHI
> 移到 `tests/shared/rendering/**`，避免为达成测试目标放宽 resource unit boundary。
