# Phase 2 Batch 9B — Imported Mesh Render E2E Plan

> Created: 2026-05-05
> Revised: 2026-05-05 (R2 — repo-truth pass: reuse existing CLI test target, fix AssetRegistry/API details, CI scope, and GPU labels)
> Baseline: Batch 9A (Mesh Importer Hardening) merged.
> Goal: 证明 Batch 7 (Scene Renderer) 和 Batch 8/9A (Mesh Importer) 的接口真实对接了。不新增渲染功能，不新增导入格式。

---

## 0. Problem

Batch 7 和 Batch 8 都在 main 上，但各自用自己造的 fixture 验证，链路从没通过真实数据路径接通过：

- **Batch 8/9A**：`ImportMesh()` → 检查 vertex/index count → 结束。从不进 ResourceRegistry。
- **Batch 7**：`SceneRenderPath::Create()` 硬编码三角形 mesh → `RegisterLoaded` → 渲染。VFS 创建了但从不 mount，`Load()` 从未被调。

**已有但断裂的链路：**

```
.ductmesh 文件 ──▶ VFS ──▶ ResourceRegistry::Load<MeshResource>()  ← 没人测过
                                          │
                                          ▼
                              ValidateMeshForUpload(mesh)            ← 有单元测试，但从不是 Load 出来的 mesh
                                          │
                                          ▼
                              UploadMeshBuffers(device, bridge, mesh) ← 已有测试，但输入不是 Load 出来的 mesh
                                          │
                                          ▼
                              GpuMeshCache::GetOrUpload()           ← 已有测试，但未覆盖 importer/resource 链路
                                          │
                                          ▼
                              SceneRenderer::OnUpdate()             ← 吃的 mesh 是从 RegisterLoaded 进的，不是从文件进的
                                          │
                                          ▼
                              DrawCommand[] ──▶ FrameGraph pass     ← 已有，但上游是程序化 mesh
```

9B 只做一件事：**用测试把这根链跑通。**

---

## 1. Existing Infrastructure (Post-9A)

### 已有的、不需要改的

| 组件 | 接口 | 来源 |
|------|------|------|
| `.ductmesh` v0 读写 | `WriteMeshToBytes()` / `LoadFromBytes()` | Batch 8 |
| Mesh 导入 | `ImportMesh(path)` → `MeshImportResult` | Batch 9A |
| VFS | `VFS::Mount()` / `VFS::ReadBinary()` | Core L1 |
| ResourceRegistry | `Load<T>(path)` / `FindLoaded<T>(path)` / `Get<T>(handle)` | Resource L4 |
| GPU 上传 | `ValidateMeshForUpload(mesh)` / `UploadMeshBuffers(device, bridge, mesh)` | GPU Upload L2b |
| GPU Buffer 缓存 | `GpuMeshCache::GetOrUpload(handle, mesh)` | Scene Renderer L5 |
| SceneRenderer | `OnUpdate()` → `DrawCommand[]` | Scene Renderer L5 |
| AssetRegistry | `RegisterAsset(assetId, vfsPath, typeHash)` / `GetPath(assetId)` | Resource L4 |

### 已有的、9B 不重复测的

- `tests/unit/rendering/test_gpu_mesh_upload.cpp` — `UploadMeshBuffers` 基础行为
- `tests/unit/rendering/test_gpu_mesh_cache.cpp` — `GpuMeshCache` 基础行为
- `tests/integration/rendering/test_gpu_mesh_upload.cpp` — 多 mesh 上传
- `tests/integration/tools/test_asset_importer_cli.cpp` — 真实 CLI 进程、minimal GLB 生成、CLI 输出 `.ductmesh` 的 `LoadFromBytes()` smoke

9B 的 GPU 测试**只测从 Load 出来的 mesh 上传**，不重复覆盖已有测试的基础行为。
9B 的 importer→resource 验收优先**扩展现有 CLI 集成测试目标**，不再新建一套 GLB/spawn helper。

### 关键约束

- `CreateRHIDevice(config, window)` 必须传 `Window`，内部创建 surface + swapchain。**没有 headless device 路径。** 9B 不改 `vk_device.cpp`，GPU 测试全部走现有 `integration;vulkan;gpu;window` 模式。
- `SceneRenderer::OnUpdate()` 通过 `FindLoadedMeshResource` 查已加载资源；如果 mesh 没有 submesh（`GetSubMeshes().empty()`），`DrawCommand` 不会生成。9B 的测试 mesh 必须有 submesh。
- `FindLoadedMeshResource` 只做 `FindLoaded`，不 fallback 到 `Load`。9B 测试必须先用 `Load` 或 `RegisterLoaded` 把 mesh 注册进去。

---

## 2. Scope

### 三条核心验收

| # | Acceptance | 标签 | CI | 依赖 |
|---|-----------|------|-----|------|
| A | **generated `.ductmesh` → VFS → `Load<MeshResource>()` → `ValidateMeshForUpload()`** — 验证 .ductmesh 能进 ResourceRegistry 并通过 GPU 上传前的 CPU 验证 | `unit` | 是 | 无 GPU、无外部资产 |
| B | **generated minimal GLB → `duct_asset_importer` CLI → `.ductmesh` → `Load<MeshResource>()`** — 验证 9A 的导入器产出的 `.ductmesh` 能被 ResourceRegistry 加载 | `integration;tools` | 需新增 CI step | CLI 可执行文件，无 GPU |
| C | **loaded mesh + AssetRegistry + SceneRenderer → non-empty `DrawCommand[]`** — 验证从文件加载的 mesh 能进渲染管线，产生有效 draw command | `integration;vulkan;gpu;window` | 否（需 GPU） | GPU + window |

### In Scope

- CPU 链路测试（验收 A）：`tests/unit/resource/`，标签 `unit`，helper 放测试 `.cpp` 内
- 导入器→资源链路测试（验收 B）：扩展 `tests/integration/tools/test_asset_importer_cli.cpp`，复用现有 minimal GLB helper 和 `RunImporter()`，标签仍为 `integration;tools`
- GPU 渲染 E2E 测试（验收 C）：`tests/integration/rendering/`，标签 `integration;vulkan;gpu;window`，默认 disabled
- GPU 上传测试（辅助验收 C）：同一文件，Load mesh → `UploadMeshBuffers`

### Out of Scope

- 改 `vk_device.cpp` 做 headless device
- 改 `SceneRenderPath` 初始化流程
- 改 `.ductmesh` 格式
- 改 Scene Renderer shader
- Material/texture 上传
- 离屏渲染 / Golden image 测试
- 新增 vcpkg 依赖
- `tests/test_helpers/` 共享 fixture 目录 — 所有 helper 放测试文件本地
- 新写 OBJ/glTF/GLB 解析器或绕开现有 `ImportMesh()` / `duct_asset_importer` 的导入逻辑

---

## 3. Design Decisions

### 3.1 GPU 测试：走 integration;vulkan;gpu;window，不做 headless

`CreateRHIDevice(config, window)` 强制要求 swapchain。9B 不改这层。

GPU 测试沿用仓库现有模式：创建最小 SDL window，标签 `integration;vulkan;gpu;window`，`DISABLED` 由 `DUCT_ENABLE_GPU_TESTS` 控制。

```cmake
# 和现有 tests/integration/rendering/test_vulkan_clear.cpp 模式一致
set_tests_properties(duct_test_scene_renderer_e2e PROPERTIES
    LABELS "integration;vulkan;gpu;window"
    DISABLED $<NOT:$<BOOL:${DUCT_ENABLE_GPU_TESTS}>>
)
```

### 3.2 CPU 测试位置：tests/unit/resource/

验收 A 只做 `WriteMeshToBytes → 写文件 → VFS mount → Load → ValidateMeshForUpload`。纯 CPU，不调 CLI，不调 GPU。

放在 `tests/unit/resource/`（和现有 `test_mesh_resource.cpp` 同目录），标签 `unit`。helper 函数（temp dir、VFS 创建、WriteMeshToBytes 的 mesh 构造）全部用匿名 namespace 放在测试 `.cpp` 内，不引入共享 fixture 文件。

### 3.3 导入器→资源链路测试：扩展现有 CLI 测试

验收 B 需要调 `duct_asset_importer` CLI 导入 GLB，然后通过 VFS + ResourceRegistry Load 产出的 `.ductmesh`。

不要新增 `test_importer_to_load.cpp`，优先扩展现有 `tests/integration/tools/test_asset_importer_cli.cpp`：
1. 复用现有 `WriteMinimalGlb()` 写 minimal GLB 到临时目录
2. `_spawnv` CLI：`duct_asset_importer --input tmp/test.glb --output tmp/out.ductmesh`
3. ResourceRegistry + VFS → `Load("tmp/out.ductmesh")`
4. `ValidateMeshForUpload(loadedMesh)` 通过
5. 验证 vertex/index count、submesh、AABB 合法

不用 `WriteMeshToBytes` 生成 `.ductmesh`，也不写任何源格式解析器。这一步验证的是 **CLI 产出的 .ductmesh 能被 ResourceRegistry 接受**。
如果需要 `ValidateMeshForUpload()`，只给现有 `duct_test_asset_importer_cli` target 增加 `duct_gpu_upload` 测试依赖，不创建新的 production 依赖。

### 3.4 SceneRenderer E2E：必须有 submesh

`SceneRenderer::OnUpdate()` 只遍历 `mesh.GetSubMeshes()` 生成 draw command。如果 mesh 没有 submesh，上传成功但 draw command 为空。

测试构造 mesh 时必须确保含至少一个 submesh（覆盖全部 index 范围）。同时需要：
- `AssetRegistry::RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash())` 注册 mesh 的 `AssetId` → path/type 映射
- **`path` 必须与 `ResourceRegistry::Load<MeshResource>(path)` 使用的 path 完全一致**（推荐用同一个字符串常量，避免 `"/test/foo.ductmesh"` vs `"test/foo.ductmesh"` 这类不一致）
- `MeshRenderer` component 的 `meshRef` 指向正确的 `AssetId`
- Active camera（`RenderCamera{.active=true}` + `LocalToWorld`）
- `ComputeWorldTransforms cwt(world); cwt.OnUpdate();` 和 `RenderCameraSystem cameraSystem(world); cameraSystem.OnUpdate();`，不要写成带 `world` 参数的静态调用

### 3.5 测试资产策略

验收 A — 不依赖外部资产：测试代码内直接用 `WriteMeshToBytes` 生成 `.ductmesh`。

验收 B — 不依赖外部资产：复用 `test_asset_importer_cli.cpp` 已有的 minimal GLB helper。

验收 C — GPU 测试用 `WriteMeshToBytes` 生成带 submesh 的 `.ductmesh`，不依赖 `DUCT_FETCH_TEST_ASSETS`，也不在 GPU 测试里 spawn CLI。验收 B 已证明 importer 输出可被 ResourceRegistry 消费，验收 C 只验证 loaded mesh 能进 GPU/SceneRenderer。

---

## 4. File Changes

### New Files

| File | Purpose |
|------|---------|
| `tests/unit/resource/test_ductmesh_load.cpp` | 验收 A：`.ductmesh` → VFS → Load → Validate |
| `tests/integration/rendering/test_scene_renderer_e2e.cpp` | 验收 C：Load → Upload → SceneRenderer → DrawCommands |

### Modified Files

| File | Change |
|------|--------|
| `tests/unit/resource/CMakeLists.txt` | 注册 `duct_test_ductmesh_load`（标签 `unit`） |
| `tests/integration/tools/test_asset_importer_cli.cpp` | 增加 ResourceRegistry Load + Validate 验收，复用现有 CLI helper |
| `tests/integration/tools/CMakeLists.txt` | 如新增 Validate 调用，给 `duct_test_asset_importer_cli` 补 `duct_gpu_upload` 测试依赖；不新增 target |
| `tests/integration/rendering/CMakeLists.txt` | 注册 `duct_test_scene_renderer_e2e`（标签 `integration;vulkan;gpu;window`，默认 disabled） |
| `tests/integration/CMakeLists.txt` | 无变更（`rendering` 和 `tools` 子目录已存在） |
| `.github/workflows/ci.yml` | 若验收 B 要进入 CI，新增非 GPU integration step：`ctest --preset ci -L integration -LE "gpu|window|vulkan" --output-on-failure` |
| `docs/architecture/05-infrastructure/28-testing.md` | CTest 计数更新 |
| `docs/architecture/05-infrastructure/module-registry.md` | 无新 target，无需更新 |

### NOT Modified

- 所有 `engine/` 代码
- 所有 `tools/asset_importer/` 代码
- `vcpkg.json`
- `tests/test_helpers/` — 不创建此目录

---

## 5. Test Specifications

### 5.1 验收 A — `tests/unit/resource/test_ductmesh_load.cpp`

**标签：** `unit`（CI 默认运行）
**链接：** `duct_resource` + `duct_gpu_upload`（运行纯 CPU 验证；不创建 RHI device）
**依赖：** 无 GPU、无外部资产、无 CLI

**说明：** 这是“链路补测”。不重复 `tests/unit/resource/test_mesh_resource.cpp` 里已经覆盖的 `.ductmesh` roundtrip 与细分错误用例。

| # | Test | Steps | Assertions |
|---|------|-------|------------|
| A1 | `TestLoadFromVfsThenValidateForUpload` | 1. 构造含显式 single submesh 的 mesh<br>2. `WriteMeshToBytes(mesh)` → 写入 temp 文件<br>3. VFS mount temp dir<br>4. `ResourceRegistry::Load<MeshResource>("/test/mesh.ductmesh")`<br>5. `ValidateMeshForUpload(loadedMesh)` | Load `IsOk()`, vertexCount/indexCount > 0, submeshCount > 0, `ValidateMeshForUpload()` 返回 `Ok()` |

**构造 mesh 的 helper 放匿名 namespace，不引入共享文件。**

### 5.2 验收 B — 扩展 `tests/integration/tools/test_asset_importer_cli.cpp`

**标签：** `integration;tools`（进入当前 GitHub CI 需要同步 workflow）
**链接：** 已有 `duct_asset_importer_core`；若调用 `ValidateMeshForUpload()`，额外链接 `duct_gpu_upload`
**依赖：** `duct_asset_importer` CLI executable（通过 `$<TARGET_FILE:duct_asset_importer>` 传入）

| # | Test | Steps | Assertions |
|---|------|-------|------------|
| B1 | `TestCliImportedDuctMeshLoadsThroughResourceRegistry` | 1. 复用现有 `WriteMinimalGlb()` 写 GLB<br>2. 复用现有 `RunImporter()` 调 CLI 生成 `.ductmesh`<br>3. VFS mount temp dir<br>4. `ResourceRegistry::Load<MeshResource>("/test/out.ductmesh")` | CLI exit=0, Load `IsOk()`, vertexCount>0, indexCount>0, submeshCount>0, AABB 有效 |
| B2 | `TestCliImportedMeshPassesValidateForUpload` | B1 的结果 → `ValidateMeshForUpload(mesh)` | `IsOk()` |

**和现有 CLI smoke 的区别：** 现有测试已经验证 CLI exit code、错误信息、`LoadFromBytes()` smoke；验收 B 补的是 VFS + ResourceRegistry 消费路径。不要复制 `WriteMinimalGlb()` / `RunImporter()` 到新文件。

### 5.3 验收 C — `tests/integration/rendering/test_scene_renderer_e2e.cpp`

**标签：** `integration;vulkan;gpu;window`（默认 disabled）
**链接：** `duct_platform` + `duct_scene_renderer`（`duct_scene_renderer` 已包含 `duct_resource`/`duct_gpu_upload`/`duct_rhi`/`duct_gpu_bridge` 等依赖）
**依赖：** GPU + SDL window

| # | Test | Steps | Assertions |
|---|------|-------|------------|
| C1 | `TestUploadFromLoadedMesh` | 1. `WriteMeshToBytes` 生成临时 `.ductmesh`<br>2. VFS mount → `Load<MeshResource>()` → ResourceRegistry<br>3. 创建 SDL window + RHIDevice + GPUResourceBridge<br>4. `UploadMeshBuffers(device, bridge, mesh)` | vertexBuffer/indexBuffer handle != null, vertexCount/indexCount 匹配 |
| C2 | `TestSceneRendererFromLoadedMesh` | 1. `Load<MeshResource>()` 拿到 handle<br>2. `AssetRegistry::RegisterAsset(assetId, path, ResourceTraits<MeshResource>::GetTypeHash())`<br>3. 创建 renderable entity + `Transform`/`TransformDirty` + `MeshRenderer`，设置 `meshRef.assetId = assetId`<br>4. 创建 camera entity + `Transform`/`TransformDirty` + active `RenderCamera`<br>5. `ComputeWorldTransforms cwt(world); cwt.OnUpdate();`<br>6. `RenderCameraSystem cameraSystem(world); cameraSystem.OnUpdate();`<br>7. `SceneRenderer::OnUpdate()` | `GetDrawCommands()` 非空，每个 cmd 的 vertexBuffer/indexBuffer handle 有效，`indexCount % 3 == 0` |
| C3 | `TestDrawCommandMaterialSlot` | 同 C2，但 mesh 含 2 个 submesh（不同 materialSlot） | draw commands 数量 = submesh count，各自的 materialSlot 匹配 |

**关键前提：**
- Mesh 必须有 submesh（`GetSubMeshes()` 非空），否则 `SceneRenderer::OnUpdate()` 不生成 draw command
- `AssetRegistry` 必须有 mesh 的注册项，`MeshRenderer::meshRef` 的 AssetId 必须可解析
- 必须有 active camera（`RenderCamera::active == true` + `LocalToWorld`）

---

## 6. Task Breakdown

### Task 1 — CPU 链路测试（验收 A）

**Files:** `tests/unit/resource/test_ductmesh_load.cpp`, `tests/unit/resource/CMakeLists.txt`

**Acceptance:**
- 新增 1 个 `duct_test_ductmesh_load` 可执行文件（label `unit`，CI 默认运行），内部至少 1 个链路子测试
- 链接 `duct_resource` + `duct_gpu_upload`，但不创建 RHI device，不依赖 GPU/CLI/外部资产

### Task 2 — 导入器→资源链路测试（验收 B）

**Files:** `tests/integration/tools/test_asset_importer_cli.cpp`, `tests/integration/tools/CMakeLists.txt`

**Acceptance:**
- 现有 `duct_test_asset_importer_cli` target 增加 ResourceRegistry Load 验收
- 正确复用已有 `add_dependencies` + `$<TARGET_FILE:duct_asset_importer>` CLI 路径
- spawn CLI 子进程，验证 exit code + 产出 `.ductmesh` 可被 VFS + ResourceRegistry + Validate 消费
- 如果要求 GitHub CI 覆盖，补 `.github/workflows/ci.yml` 的非 GPU integration step

### Task 3 — GPU + SceneRenderer E2E（验收 C）

**Files:** `tests/integration/rendering/test_scene_renderer_e2e.cpp`, `tests/integration/rendering/CMakeLists.txt`

**Acceptance:**
- 新增 1 个 `duct_test_scene_renderer_e2e` 可执行文件（label `integration;vulkan;gpu;window`），默认 disabled
- `DUCT_ENABLE_GPU_TESTS=ON` 时编译通过且测试通过
- 创建完整最小 ECS world + ResourceRegistry + GPU device

### Task 4 — 全量验证 + 文档

- 跑 `ctest --preset debug -L unit --output-on-failure` + 非 GPU integration（`ctest --preset debug -L integration -LE "gpu|window|vulkan" --output-on-failure`）
- 跑 `python tools/check_include_boundaries.py --root .`
- 更新 `docs/architecture/05-infrastructure/28-testing.md` 的 CTest 计数
- 如果新增 CI step，确认它排除 `gpu|window|vulkan` 标签，避免 CI runner 尝试跑窗口/GPU 测试
- 手动 smoke：真实 `.gltf` → CLI → `.ductmesh`，再用验收 B 的 VFS + ResourceRegistry 路径确认可加载；验收 C 仍使用测试内生成的带 submesh `.ductmesh`

---

## 7. Execution Order

1. Task 1 — CPU 链路（纯代码，可最先完成）
2. Task 2 — 导入器链路（依赖 Task 1 的 VFS+Load 经验）
3. Task 3 — GPU E2E（依赖 Task 2 的 CLI→Load 流程确认）
4. Task 4 — 全量验证

---

## 8. Stop Conditions

- 如果 CPU 链路测试发现 `LoadFromBytes` 行为不一致：停止，先修 Bug（属于 Batch 8 缺陷）
- 如果 `UploadMeshBuffers` 在从文件 load 的 mesh 上失败但从 `RegisterLoaded` 的 mesh 上成功：停止，排查 MeshResource 构造差异
- 如果 `SceneRenderer::OnUpdate()` 在有 submesh + active camera 时仍然产出空 DrawCommand：停止，打印所有内部状态后决定方向
- 如果 Task 3 需要改 `vk_device.cpp` 超过 5 行：停止，缩小 scope
- 如果实现需要新写 OBJ/glTF/GLB 解析器，停止；9B 只能使用现有 `ImportMesh()` / `duct_asset_importer` 和测试内已有 minimal GLB fixture
- 如果为了验收 B 必须修改 `tools/asset_importer/**` 生产代码，停止并把问题归类为 9A importer 缺陷，而不是在 9B 偷修
- 不新增 vcpkg 依赖

---

## 9. Verification Commands

```powershell
# 预计超过 30s 或 no-output 时，用 watchdog（符合 docs/engineering/agent-coding-guidelines.md）
# 例：.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg

# 全量构建
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg

# CPU 链路（CI，必过）
.\tools\with_msvc_env.ps1 ctest --preset debug -R duct_test_ductmesh_load --output-on-failure

# 导入器链路（若 workflow 增加非 GPU integration step，则 CI 必过）
.\tools\with_msvc_env.ps1 ctest --preset debug -R duct_test_asset_importer_cli --output-on-failure

# GPU 链路（本地，需 GPU）
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg -DDUCT_ENABLE_GPU_TESTS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug -R duct_test_scene_renderer_e2e --output-on-failure

# CI 非 GPU integration（如果本批次同步 workflow）
.\tools\with_msvc_env.ps1 ctest --preset debug -L integration -LE "gpu|window|vulkan" --output-on-failure

# 边界检查
python tools\check_include_boundaries.py --root .

# 手动 smoke
.\build\debug\tools\asset_importer\duct_asset_importer.exe --input BoxTextured.gltf --output BoxTextured.ductmesh
# 跑验收 C 的测试，验证加载+上传+render
```

---

## 10. Change Log

| Date | Change |
|------|--------|
| 2026-05-05 | Initial 9B plan |
| 2026-05-05 | R1 — 确认 headless 不可行，删除 headless 方案；CPU 测试移到 tests/unit/resource；删除 shared fixture 文件；修正 GPU upload 测试覆盖描述；明确三条核心验收；补 SceneRenderer submesh/AssetRegistry 前提 |
| 2026-05-05 | R2 — 三轮 review 后修正 repo API：`AssetRegistry::RegisterAsset(assetId, path, typeHash)`；验收 B 改为扩展现有 CLI test target；明确不写源格式解析器；补 CI workflow 条件、GPU 标签、系统调用形态和测试链接依赖 |
