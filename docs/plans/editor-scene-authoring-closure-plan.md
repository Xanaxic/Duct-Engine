# Duct Engine — Editor Scene Authoring Closure 执行计划

> **建议仓库路径**：`docs/plans/editor-scene-authoring-closure-plan.md`  
> **文档类型**：Active macro execution plan  
> **执行基线**：`Xanaxic/Duct-Engine@e4b887b161fd742d59d7a138903e3cd011cb82f9`  
> **基线日期**：2026-09-01  
> **目标阶段**：先收口 Scene Authoring；Asset Browser / AssetDatabase 产品化在本阶段之后执行。  
> **执行原则**：每次只执行一个 Batch。前一 Batch 未通过全部自动与人工 Gate，禁止进入下一 Batch。

---

# 0. 一句话目标

把当前 Editor 从“有壳、有 Hierarchy/Inspector/Gizmo、但 Scene 不能完整生产编辑”收口到以下真实产品闭环：

```text
Create Cube
    ↓
SceneWorld 创建真实 Entity
    ↓
Hierarchy 立即出现
    ↓
Viewport 真实 Forward Renderer 看见
    ↓
Hierarchy 点选 / Viewport 点选
    ↓
EditContext.selection 同步
    ↓
W / E / R Gizmo 操作
    ↓
一次 drag = 一条 Undo Command
    ↓
Inspector 与 Viewport 同步
    ↓
Ctrl+S
    ↓
退出 / 重开
    ↓
Entity、Transform、MeshRenderer 仍正确存在
```

本阶段结束之后，Duct 才进入下一阶段：

```text
Asset Browser
    ↓
Project Asset / AssetId
    ↓
复用本阶段的 CreateMeshEntityCommand
    ↓
Scene
```

**因此，本阶段禁止提前做 Asset Browser → Viewport Drag & Drop。**

---

# 1. 给弱模型的强制执行协议

以下规则不是建议，是本计划的执行合同。

## 1.1 每次只执行一个 Batch

执行者必须：

1. 只执行用户指定的 Batch。
2. 不得“顺手”开始下一个 Batch。
3. 不得因为看到附近代码可以清理，就做无关重构。
4. 不得把未来能力一起补齐。
5. Batch 内如果发现必须修改“允许文件”以外的文件，先停止并报告原因；不要自行扩范围。

## 1.2 每个 Batch 开始前必须重新读

按仓库规则，至少重读：

```text
CLAUDE.md
AGENTS.md
docs/architecture/CODEBASE_REALITY.md
docs/architecture/IMPLEMENTATION_STATUS.md
docs/engineering/agent-coding-guidelines.md
docs/engineering/project-coding-overrides.md
docs/README.md
```

然后再读该 Batch 列出的“必须读取源码”。

**禁止仅凭本计划或之前的聊天记忆直接改代码。**

## 1.3 基线漂移规则

本计划基于：

```text
main@e4b887b161fd742d59d7a138903e3cd011cb82f9
```

执行前：

```powershell
git status
git log -1 --oneline
```

如果 `main` 已前进：

- 重新检查本 Batch 涉及文件；
- 如果 owner、接口、状态机没有变，可以继续；
- 如果真实产品路径发生变化，停止并报告；
- 禁止为了让旧计划“还能套上去”而加兼容胶水。

## 1.4 禁止事项

本阶段一律禁止：

- 新 Renderer feature；
- GPU Picking / Object-ID Pass；
- 新 FrameGraph pass 只为了选择；
- Asset Browser 产品化；
- AssetDatabase 接入 Editor；
- Asset Browser drag/drop；
- Import / Reimport；
- Thumbnail；
- Prefab；
- Play Mode；
- Editor World；
- 新 Dock 行为；
- Transform Tool / Pivot Tool 产品化；
- Box Select / Marquee Select；
- 多选 Picking；
- BVH Picking 优化；
- triangle-level picking；
- snapping 系统扩张；
- Material Editor；
- raw `imgui.h` 产品接线；
- runtime 临时生成 Cube GPU mesh；
- 用 path hash / runtime handle 伪造稳定身份；
- 把 `scene_preview.ductmesh` 改名或冒充正式 Cube；
- 把 Selection 持久化进 `.ductscene`；
- 为了“先跑起来”给 renderer 加 silent fallback。

---

# 2. 当前仓库事实基线

执行者不得重复实现以下已经存在的系统。

## 2.1 Scene 基础

当前 `SceneWorld::CreateEntityWithId()` 已负责创建：

```text
Transform
LocalToWorld
TransformDirty
SceneId
```

因此：

**禁止新增 Editor 专用 Transform 初始化系统。**

新建实体必须继续通过 `SceneWorld` 正式 owner。

---

## 2.2 Command / Undo

当前已经存在：

```text
EditorCommandStack
CreateEntityCommand
DeleteEntityCommand
ReparentEntityCommand
SetTransformCommand
SetTrivialReflectedPropertyCommand
EditorTransaction
```

Gizmo 已经通过：

```text
EditorTransaction
    ↓
Preview
    ↓
Commit
    ↓
SetTransformCommand
```

保证：

```text
一次 gizmo drag = 一条 undo command
```

因此：

**禁止修改 Gizmo transaction 模型来完成本阶段。**

---

## 2.3 Hierarchy Selection

当前 Hierarchy 已经走：

```text
Hierarchy row intent
    ↓
SceneEntityId
    ↓
SceneWorld::FindBySceneId
    ↓
EntityHandle
    ↓
EditContext.selection.SelectSingle()
```

因此：

**Hierarchy 选择不是本阶段新功能，只需要确保新建 Entity 能自然进入现有投影。**

---

## 2.4 Viewport / Renderer

Editor 目前不是“只有 Renderer backend”。

正式路径已经是：

```text
EditorRenderPath
    ↓
RenderRuntimeInstance
    ↓
Forward Render Pipeline
    ↓
同一个 EngineContext
        world
        sceneWorld
        AssetRegistry
        ResourceRegistry
    ↓
ViewportColor
    ↓
Editor Viewport
```

并且已有：

- editor camera；
- Viewport texture；
- analytic grid；
- environment override；
- Forward PBR；
- MeshRenderer scene extraction；
- resource residency；
- Vulkan / D3D12 product path foundation。

因此本阶段：

**不新造渲染路径。**

只要 Scene Entity 持有合法：

```text
Transform
MeshRenderer
```

并且 Mesh / Material `AssetId` 已注册且资源合法，就应该进入现有 renderer。

---

## 2.5 Select Tool

当前 `SelectTool` 明确是 activation-only：

```cpp
Tick(...) -> Ok
```

源码注释也明确说明：

```text
Picking belongs to a later viewport-selection feature.
```

因此本计划裁决：

**不要把资源解析、Mesh bounds 查询、Raycast 全塞进 `SelectTool`。**

Picking 做成 app-private viewport feature，由 Editor Domain / Workbench 消费。

---

## 2.6 Create UI

Create UI 其实已经存在大量骨架：

```text
EditorSceneTool::Create

Create Category:
- Primitive
- Scene
- Light
- Utility
- Asset

Primitive icons:
- Box
- Plane
- Sphere
- Cylinder

EditorSceneCreateDeckModel
EditorSelectSceneCreateCategoryIntent
EditorSelectSceneCreateTypeIntent
```

但正式 product projection 当前明确：

```text
Create = disabled
Transform = disabled
Pivot = disabled
contextDeckControlsEnabled = false
```

因此：

**禁止再设计第二套 Create 菜单。**

本阶段只接活已有 Create Tool / Context Deck。

---

# 3. 最终 owner 图

本阶段完成后必须保持以下 owner 关系。

```text
┌─────────────────────────────────────────────────────────────┐
│ Editor Product UI                                           │
│                                                             │
│ Tool Rail / Create Deck / Hierarchy / Viewport              │
└──────────────────────┬──────────────────────────────────────┘
                       │ intents / commands
                       ▼
┌─────────────────────────────────────────────────────────────┐
│ editor-app                                                  │
│                                                             │
│ EditorDomainSession                                         │
│ EditorCommandRouter                                         │
│ EditorViewportPicker                                        │
│ product dispatchers                                         │
└──────────────┬──────────────────────────────┬───────────────┘
               │                              │
               │ command                      │ pick result
               ▼                              ▼
┌──────────────────────────────┐   ┌──────────────────────────┐
│ editor_documents             │   │ EditContext.selection    │
│                              │   │ transient only           │
│ CreateMeshEntityCommand      │   └──────────────────────────┘
│ SetTransformCommand          │
│ DeleteEntityCommand          │
└──────────────┬───────────────┘
               │ stable SceneEntityId
               ▼
┌─────────────────────────────────────────────────────────────┐
│ SceneWorld / ECS                                            │
│                                                             │
│ Transform                                                   │
│ MeshRenderer                                                │
│ SceneId                                                     │
│ Name / Parent                                               │
└──────────────┬──────────────────────────────────────────────┘
               │
               ▼
┌─────────────────────────────────────────────────────────────┐
│ Existing Render Runtime / Forward Pipeline                  │
└─────────────────────────────────────────────────────────────┘
```

硬规则：

- **持久身份**：`SceneEntityId` / `AssetId`
- **运行时身份**：`EntityHandle` / `ResourceHandle`
- `EntityHandle` 不进入 command 持久语义；
- `ResourceHandle` 不进入 scene 文件；
- Selection 可以持 `EntityHandle`，但必须在结构变化后 reconcile；
- MeshRenderer 落盘的是 `AssetId`。

---

# 4. Batch 总览

严格执行顺序：

| Batch | 目标 | 用户可见变化 |
|---|---|---|
| SC-0 | Selection mutation safety | 无明显 UI 变化 |
| SC-1 | Generic Mesh Entity Command | 无 UI 变化 |
| SC-2 | Built-in Cube + Default Material | 无 UI 变化 |
| SC-3 | Create Cube 产品闭环 | 可以 Create Cube |
| SC-4 | Viewport CPU Picking | 可以鼠标点 Cube |
| SC-5 | Scene Authoring 最终闭环 | Create → Pick → Gizmo → Save/Reload |

**不得并行执行 SC-0 ~ SC-4。**

原因：每批都给下一批建立可测试不变量。

---

# 5. SC-0 — Selection Mutation Safety

## 5.1 目的

先解决一个潜伏一致性问题：

```text
Create Entity
    ↓
auto select
    ↓
Ctrl+Z
    ↓
Entity 被销毁
    ↓
Selection 仍可能持有旧 EntityHandle
```

当前 `UndoSceneEdit()` / `RedoSceneEdit()` 本身不会统一 prune stale selection。

在加入 Create auto-select 前必须先收口。

---

## 5.2 设计

在：

```text
EditorCommandRouter
```

加入一个**唯一** selection reconciliation helper。

建议私有方法：

```cpp
void PruneInvalidSceneSelection() noexcept;
```

或符合当前类风格的等价命名。

职责只有：

```text
for selected EntityHandle:
    if world.IsEntityValid == false
        remove

    else if SceneWorld::GetSceneId(entity) == null
        remove
```

必须通过现有：

```cpp
EditorSelection::Remove()
```

维护 primary invariant。

不要直接操作：

```cpp
selection.selected.erase(...)
selection.primary = ...
```

除非现有 `EditorSelection` API 无法完成。

---

## 5.3 调用点

成功完成以下结构性操作后统一调用：

```text
UndoSceneEdit()
RedoSceneEdit()
DeleteSceneEdit()
```

未来 `Create` 成功后不需要 prune；它会显式 SelectSingle 新实体。

---

## 5.4 产品策略锁定

Selection 是 Editor UI state，不属于 model command。

因此：

```text
Create Cube → 自动选中新 Cube
Undo Create → selection 清空
Redo Create → Entity 恢复，但不强制自动重新选中
```

**不要让 CreateMeshEntityCommand 操作 Selection。**

Command 只拥有 Scene model。

---

## 5.5 允许修改文件

```text
editor-app/app/workbench/command/editor_command_router.h
editor-app/app/workbench/command/editor_command_router.cpp

tests/unit/editor_app/test_editor_delete_integration.cpp
tests/unit/editor_app/CMakeLists.txt
```

如新增专门测试：

```text
tests/unit/editor_app/test_editor_command_router_selection.cpp
```

---

## 5.6 禁止

- 不改 `EditorSelection` 数据模型；
- 不把 Selection 改成持久 `SceneEntityId` 容器；
- 不改 Undo Stack；
- 不改 CreateEntityCommand；
- 不做 Redo reselect；
- 不改 Hierarchy。

---

## 5.7 自动测试

必须覆盖：

### Test A — Undo Create Prunes Selection

```text
CreateEntityCommand
→ Execute
→ SelectSingle(created)
→ UndoSceneEdit
→ entity missing
→ selection empty
→ primary empty
```

### Test B — Redo Does Not Produce Stale Selection

```text
after Test A
→ RedoSceneEdit
→ entity exists again
→ selection remains valid
→ no stale EntityHandle
```

### Test C — Transform Undo Keeps Selection

```text
select entity
→ SetTransformCommand
→ undo
→ entity still selected
```

### Test D — Delete Existing Path Regression

已有 Delete selection prune 行为继续通过。

---

## 5.8 Gate

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest `
  --preset debug-msvc-ninja-no-benchmark `
  --output-on-failure `
  --no-tests=error `
  -R "duct_test_editor_delete_integration|duct_test_editor_command_router_selection"
```

只有全部绿，进入 SC-1。

---

# 6. SC-1 — CreateMeshEntityCommand

## 6.1 目的

不要为 Cube 写一个一次性命令。

新增一个以后 Asset Browser 也能复用的正式 Scene authoring command：

```text
CreateMeshEntityCommand
```

它负责：

```text
创建 Scene Entity
+
Name
+
MeshRenderer(mesh AssetId, material AssetId)
+
可选 Parent
```

不负责：

- Selection；
- Resource load；
- Renderer；
- UI；
- Asset Browser；
- viewport placement。

---

## 6.2 建议 API

```cpp
struct CreateMeshEntityDesc {
    std::string initialName{};
    core::AssetId meshAssetId{};
    core::AssetId materialAssetId{};
    std::optional<core::SceneEntityId> parentId{};
};

class CreateMeshEntityCommand final : public editor_framework::IEditorCommand {
public:
    [[nodiscard]] static auto Create(CreateMeshEntityDesc desc)
        -> Result<std::unique_ptr<CreateMeshEntityCommand>>;

    [[nodiscard]] auto Apply(editor_framework::IEditorCommandContext& context)
        -> Result<void> override;

    [[nodiscard]] auto Revert(editor_framework::IEditorCommandContext& context)
        -> Result<void> override;

    [[nodiscard]] auto Label() const noexcept -> std::string_view override;

    [[nodiscard]] auto EntityId() const noexcept -> core::SceneEntityId;
};
```

允许按仓库现有 command 风格调整签名，但语义不得改变。

---

## 6.3 Identity 合同

创建命令构造时只生成一次：

```text
SceneEntityId
```

首次 Apply 与 Redo：

```text
必须使用相同 SceneEntityId
```

Mesh 与 Material：

```text
必须保存 AssetId
```

禁止保存：

```text
EntityHandle
ResourceHandle
RHI Handle
VFS path 作为 identity
```

---

## 6.4 Apply 顺序

固定：

```text
1. preflight desc
2. pre-resolve parent SceneEntityId（如果有）
3. SceneWorld::CreateEntityWithId(entityId)
4. Add MeshRenderer
5. SetName（如果非空）
6. SetParent（如果有）
7. return Ok
```

`CreateEntityWithId` 已自动创建 Transform 等基础组件。

**不要重复 Add Transform。**

---

## 6.5 MeshRenderer

写入：

```cpp
MeshRenderer {
    .meshRef.assetId = meshAssetId,
    .materialRef.assetId = materialAssetId,
    .visible = true
}
```

不要 Resolve resource。

Command 是 authoring model mutation，不是 runtime resource owner。

---

## 6.6 Rollback

任一步在 Entity 创建之后失败：

```text
必须 DestroyEntity(createdEntity)
```

然后返回原始错误。

禁止：

```text
半创建实体留在 world
命令失败但 command stack 变 dirty
silent fallback
```

---

## 6.7 Revert

与 `CreateEntityCommand` 当前行为对齐：

```text
FindBySceneId(entityId)
    ↓
不存在 → Err
有 child → 明确 Err（不要偷偷删 subtree）
无 child → DestroyEntity
```

---

## 6.8 允许修改文件

新增：

```text
engine/ui/editor_documents/create_mesh_entity_command.h
engine/ui/editor_documents/create_mesh_entity_command.cpp
tests/unit/editor_documents/test_create_mesh_entity_command.cpp
```

修改：

```text
engine/ui/editor_documents/editor_documents.h
engine/ui/editor_documents/CMakeLists.txt
tests/unit/editor_documents/CMakeLists.txt
```

---

## 6.9 禁止

- 不扩 `CreateEntityCommand` 成复杂万能 command；
- 不依赖 `editor-app`；
- 不依赖 rendering；
- 不依赖 AssetDatabase；
- 不加载资源；
- 不操作 Selection；
- 不做 initial transform placement；
- 不做 primitive enum。

Primitive → AssetId 映射属于产品层，不属于 command。

---

## 6.10 自动测试

至少：

### A. Apply

验证：

```text
SceneEntityId valid
Transform exists
LocalToWorld exists
MeshRenderer exists
mesh AssetId correct
material AssetId correct
name correct
```

### B. Undo / Redo Identity

```text
Apply
→ capture SceneEntityId
→ Revert
→ entity missing
→ Apply again
→ same SceneEntityId
```

### C. Invalid Parent Rollback

```text
invalid parent
→ Apply Err
→ entity count unchanged
```

### D. Children Guard

创建后给它 child：

```text
Revert
→ Err
→ parent/child 不被破坏
```

### E. Diagnostic assertions

遵守 OVR-006：

- 精确值用 `EXPECT_EQ`；
- float 用 `EXPECT_NEAR`；
- 不写 `EXPECT_TRUE(a == b)`；
- 不写新的 private AlmostEqual helper。

---

## 6.11 Gate

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest `
  --preset debug-msvc-ninja-no-benchmark `
  --output-on-failure `
  --no-tests=error `
  -R "duct_test_create_entity_command|duct_test_create_mesh_entity_command|duct_test_scene_world"
```

绿后进入 SC-2。

---

# 7. SC-2 — Built-in Cube + Default Material

## 7.1 目的

给 Scene authoring 提供一个正式、稳定、可保存、可重载的内置 primitive。

第一阶段只需要：

```text
Cube
```

Plane / Sphere / Cylinder 暂时保持 UI disabled。

---

## 7.2 关键裁决

Cube 不能是：

```text
runtime 临时 MeshResource
editor private mesh cache
GPU-only mesh
scene_preview.ductmesh 的别名
path hash identity
```

必须是正式 engine resource：

```text
stable AssetId
    ↓
/engine/primitives/cube.ductmesh

stable AssetId
    ↓
/engine/primitives/default.ductmat
```

Application 启动时与其他 `/engine` built-ins 一样注册。

---

## 7.3 新建 built-in identity header

建议：

```text
engine/resource/builtin_scene_assets.h
```

namespace：

```cpp
namespace duct::resource::builtin_scene
```

包含：

```cpp
kCubePrimitiveMeshAssetId
kCubePrimitiveMeshVfsPath

kDefaultSurfaceMaterialAssetId
kDefaultSurfaceMaterialVfsPath
```

要求：

- 两个 AssetId 固定；
- 不从路径 hash 派生；
- 不使用 ArtifactId；
- 不复用 Preview AssetId。

---

## 7.4 文件路径

```text
resources/engine/primitives/cube.ductmesh
resources/engine/primitives/default.ductmat
```

更新：

```text
resources/engine/README.md
```

明确它们是 Scene authoring/runtime 可消费的 engine built-in assets，而不是 preview fixture。

---

## 7.5 资产生成方式

禁止手写二进制格式。

新增可重复生成工具：

```text
tools/builtin_assets/
    CMakeLists.txt
    main.cpp
```

target：

```text
duct_builtin_asset_generator
```

只依赖：

```text
duct_core
duct_resource
```

禁止依赖：

```text
editor-app
renderer backend
Assimp
AssetDatabase
imgui
```

---

## 7.6 Generator 行为

至少支持：

```text
duct_builtin_asset_generator --output-root <resources/engine>
duct_builtin_asset_generator --verify --output-root <resources/engine>
```

### generate

使用当前 public resource writer：

```text
WriteMeshToBytes()
WriteMaterialToBytes()
```

写：

```text
primitives/cube.ductmesh
primitives/default.ductmat
```

不要 hardcode `.ductmesh` 二进制 header。

### verify

在内存重新生成期望 bytes，与 checked-in 文件逐 byte 比较。

不同：

```text
return non-zero
打印具体哪个 builtin stale
```

相同：

```text
return 0
```

---

## 7.7 Cube 几何合同

第一版 Cube：

```text
center = (0, 0, 0)
size = 1
AABB = [-0.5, -0.5, -0.5] → [0.5, 0.5, 0.5]
```

建议：

```text
24 vertices
36 indices
```

按当前 `MeshResource` 最新 vertex schema 生成：

- positions；
- normals；
- UV；
- tangent/其他当前 schema 要求字段。

**执行时必须先读当前 `mesh_resource.h`，不能按记忆猜 vertex layout。**

---

## 7.8 Default Material

必须是合法 current StandardPBR material。

建议视觉参数：

```text
baseColor ≈ neutral gray
metallic = 0
roughness ≈ 0.7
```

Texture refs 可以为空，但 Material asset 本身不能为空。

原因：

```text
Renderer 对 optional texture 有正式 fallback；
Renderer 对 missing/null material 本身视为 hard resource error。
```

因此：

**禁止为了 Cube 显示而给 SceneRenderer 加 null-material fallback。**

---

## 7.9 Application 注册

修改：

```text
engine/application/application.cpp
```

在现有：

```text
MountEngineResourcesAndRegisterBuiltinAssets()
```

里正式：

```text
RegisterAsset(cube AssetId, cube VFS path, MeshResource type hash)
RegisterAsset(default material AssetId, path, MaterialResource type hash)
```

不建第二个 builtin registry。

---

## 7.10 允许修改文件

```text
CMakeLists.txt

engine/resource/builtin_scene_assets.h

engine/application/application.cpp

tools/builtin_assets/CMakeLists.txt
tools/builtin_assets/main.cpp

resources/engine/primitives/cube.ductmesh
resources/engine/primitives/default.ductmat
resources/engine/README.md

tests/unit/application/test_engine_builtin_resources.cpp
```

如 tests/CMake 需要注册 generator verify，可修改对应 CMake。

---

## 7.11 自动测试

### A. Generator Verify

```text
checked-in cube == freshly generated cube
checked-in material == freshly generated material
```

### B. Builtin registration

现有 `test_engine_builtin_resources` 增加：

```text
cube AssetId registered
cube type == MeshResource
material AssetId registered
material type == MaterialResource
```

### C. Resource Load

通过真实 `/engine` mount：

```text
Load Cube
→ valid
→ AABB exactly expected

Load Default Material
→ valid StandardPBR
```

### D. Identity

验证：

```text
Cube AssetId != Preview Mesh AssetId
Default Material AssetId != Preview Material AssetId
```

---

## 7.12 Gate

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja

.\build\...\duct_builtin_asset_generator.exe --verify --output-root resources\engine
```

实际 exe 路径按当前 preset 输出位置解析，不猜路径。

然后：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest `
  --preset debug-msvc-ninja-no-benchmark `
  --output-on-failure `
  --no-tests=error `
  -R "duct_test_engine_builtin_resources|duct_test_mesh_resource|duct_test_material_resource"
```

绿后进入 SC-3。

---

# 8. SC-3 — Activate Create Cube Product Path

## 8.1 目的

接活仓库已有：

```text
EditorSceneTool::Create
Create Context Deck
Box icon
```

形成：

```text
Click Create Tool
    ↓
Create Deck
    ↓
Cube
    ↓
Create
    ↓
CreateMeshEntityCommand
    ↓
SceneWorld
    ↓
auto select
```

---

# 8.2 CreateTool

新增：

```text
engine/ui/editor_tools/create_tool.h
```

v1 与 `SelectTool` 类似：

```text
activation state only
Tick() = Ok
Name() = "create"
```

明确注释：

```text
CreateTool v1 owns product activation only.
Actual create execution is explicit deck intent → product command.
Viewport placement is future work.
```

不要在 Tick 里创建东西。

---

## 8.3 Tool 注册

在：

```text
EditorDomainSession::RegisterDefaultTools()
```

注册：

```text
CreateTool
```

不新增快捷键。

不改：

```text
ResolveToolActionIds
```

因为当前 builtin action ids 只对应：

```text
select
translate
rotate
scale
```

Create 由 Tool Rail 点击进入即可。

---

## 8.4 Product mapping

修改：

```text
EditorSceneToolFromProductName("create") → Create
EditorProductToolName(Create) → "create"
```

仍保持：

```text
Transform = disabled
Pivot = disabled
```

tool enabled：

```text
Select     true
Move       true
Rotate     true
Scale      true
Transform  false
Pivot      false
Create     true
```

---

## 8.5 Create UI capability

不要让未实现的按钮看起来可用。

扩 `EditorSceneCreateDeckModel` 为明确 capability：

建议：

```cpp
std::array<bool, 5> categoryEnabled{
    true, false, false, false, false
};

std::array<bool, 4> typeEnabled{
    true, false, false, false
};

bool executeEnabled = true;
```

对应：

```text
Primitive    enabled

Scene        disabled
Light        disabled
Utility      disabled
Asset        disabled

Box          enabled
Plane        disabled
Sphere       disabled
Cylinder     disabled
```

这不是未来功能实现，只是产品能力诚实表达。

---

## 8.6 Create state

扩：

```cpp
EditorSceneControlsUiState
```

至少保存：

```text
createCategory
createType
```

Projection 不再每帧把用户选择强行重置为硬编码默认。

但 SC-3 实际有效值只允许：

```text
Primitive
Box
```

---

## 8.7 Execute intent

新增：

```cpp
struct EditorExecuteSceneCreateIntent {};
```

加入：

```text
EditorSceneContextDeckIntent
```

在 Create Deck 中使用已有 `editor_widgets::DuctButton` 或现有合法 recipe 绘制：

```text
Create
```

按钮。

语义必须分离：

```text
点击 Box = 选择类型
点击 Create = 真正创建
```

**禁止点击 Box 图标立即创建。**

---

## 8.8 Product command

在 `EditorCommandRouter` 注册：

```text
duct.command.scene.create_cube
```

无默认快捷键。

handler：

```text
1. require active SceneWorld
2. CreateMeshEntityCommand::Create(...)
3. 在 Execute 前读取 command.EntityId()
4. commandStack.Execute(...)
5. 成功后 FindBySceneId(EntityId)
6. editContext.selection.SelectSingle(entity)
7. return Ok
```

参数：

```text
name = "Cube"
mesh = kCubePrimitiveMeshAssetId
material = kDefaultSurfaceMaterialAssetId
parent = none
```

Selection 必须只在 Execute 成功以后改变。

---

## 8.9 UI → Command routing

建议新增 app-private dispatcher：

```text
editor-app/app/product/dispatch/editor_scene_create_intent_dispatcher.h
editor-app/app/product/dispatch/editor_scene_create_intent_dispatcher.cpp
```

职责：

```text
select category → update UI state
select type → update UI state
execute → validate current create state
        → call EditorCommandRouter::ExecuteByName("duct.command.scene.create_cube")
```

它不直接改 SceneWorld。

这样 UI intent 与 model command 分层清楚。

---

## 8.10 允许修改文件

新增：

```text
engine/ui/editor_tools/create_tool.h

editor-app/app/product/dispatch/editor_scene_create_intent_dispatcher.h
editor-app/app/product/dispatch/editor_scene_create_intent_dispatcher.cpp
```

修改：

```text
engine/ui/editor_tools/editor_tools.h
engine/ui/editor_tools/CMakeLists.txt

editor-app/app/product/editor_domain_session.cpp

editor-app/app/product/projection/editor_scene_controls_projector.h
editor-app/app/product/projection/editor_scene_controls_projector.cpp

engine/ui/editor_surfaces/editor_scene_context_deck_surface.h
engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp

editor-app/app/workbench/command/editor_command_router.h
editor-app/app/workbench/command/editor_command_router.cpp

editor-app/app/product/editor_product_surface.cpp

对应 tests / CMake
```

如果真正接线证明不需要其中某文件，不要为了照清单而修改。

---

## 8.11 自动测试

### A. CreateTool registry

```text
register
activate "create"
active == create
```

### B. projection capability

```text
Create enabled
Transform/Pivot remain disabled

Primitive enabled
Box enabled
others disabled
```

### C. intent separation

```text
Select Box
→ no entity created

Execute Create
→ exactly one entity created
```

### D. create product integration

```text
Execute command
→ entity exists
→ name Cube
→ MeshRenderer refs correct
→ selection primary == Cube
→ hierarchy projector contains Cube
```

### E. Undo

```text
Create
→ selected
→ Undo
→ Cube destroyed
→ selection empty
```

### F. Redo

```text
Redo
→ same SceneEntityId restored
→ valid MeshRenderer
→ no stale selection
```

---

## 8.12 人工 Gate

启动正式 Editor，不是 visual review fixture。

必须人工确认：

```text
1. Create Tool 可点击
2. Create Deck 可见
3. Box 可用
4. Plane/Sphere/Cylinder 明确 disabled
5. 点击 Create
6. Hierarchy 出现 Cube
7. Cube 自动 selected
8. Inspector 显示 Cube Transform / MeshRenderer
9. Viewport 看见真实 Cube
10. 没有 console hard resource error
```

如果第 9 步失败：

**不要改 renderer fallback。**

先查：

```text
AssetRegistry
ResourceRegistry
Cube mesh
Default material
MeshRenderer refs
```

---

# 9. SC-4 — Viewport CPU Picking

## 9.1 目的

完成：

```text
Viewport 左键点击 Cube
    ↓
EditorSelection
    ↓
Hierarchy / Inspector 同步
```

v1 只做：

```text
single-select
MeshRenderer entities
world-space AABB
nearest hit
```

---

## 9.2 Architecture decision

新增 app-private：

```text
editor-app/app/workbench/viewport/editor_viewport_picker.h
editor-app/app/workbench/viewport/editor_viewport_picker.cpp
```

不要放：

```text
engine/ui/editor_tools/
```

原因：

Picker 需要：

```text
SceneWorld
AssetRegistry
ResourceRegistry
MeshResource
LocalToWorld
```

`editor_tools` 当前没有 resource dependency，也不应该为了 picking 把依赖泥球扩进去。

---

## 9.3 API 建议

```cpp
struct EditorViewportPickRequest {
    dgui::DguiVec2 pointerInImage{};
    float viewportWidth = 0.0F;
    float viewportHeight = 0.0F;
    scene::SceneCameraView camera{};
};

struct EditorViewportPickHit {
    core::SceneEntityId entityId{};
    float distance = 0.0F;
};

class EditorViewportPicker {
public:
    [[nodiscard]] auto Pick(const EditorViewportPickRequest& request)
        -> Result<std::optional<EditorViewportPickHit>>;
};
```

构造时借用：

```text
SceneWorld
AssetRegistry
ResourceRegistry
```

不拥有这些服务。

---

## 9.4 Picking math

禁止重写数学。

必须复用：

```text
math::TryBuildPickingRay
float4x4::Inverse
math::TransformAABB
math::IntersectRayAABB
```

view-projection 顺序与当前 math tests 一致：

```cpp
viewProjection = projection * view;
inverseViewProjection = viewProjection.Inverse();
```

---

## 9.5 坐标

事件使用 viewport image 对应的 logical coordinate。

转换：

```text
localX = pointerX - imageRect.min.x
localY = pointerY - imageRect.min.y
```

然后：

```text
TryBuildPickingRay(
    localX,
    localY,
    invViewProj,
    imageRect.Width(),
    imageRect.Height()
)
```

**不要只给 width/height 乘 DPI 而不同比例处理 pointer。**

第一版最安全：

```text
pointer 与 viewport size 都保持 logical space
```

NDC 比例一致。

Renderer physical render extent 与 Picking ray 不要求使用同一 pixel count，只要求 normalized position 一致。

---

## 9.6 Candidate gather

只遍历：

```text
MeshRenderer + LocalToWorld
```

过滤：

```text
MeshRenderer.visible == false → skip
meshRef null → skip
```

资源解析规则必须与 scene renderer 的 loaded-resource 语义一致。

第一版：

```text
只 pick 已经 loaded 的 mesh
```

原因：

```text
一个正在 Viewport 可见的 mesh 理论上已经 loaded；
点击操作不应该触发同步磁盘加载。
```

**硬性实现要求：Picker 禁止调用 `resource::ResolveRef()`。**
当前 `ResolveRef()` 在 `FindLoaded()` miss 后会继续执行同步 `ResourceRegistry::Load()`；
这会让一次鼠标点击变成磁盘 / VFS 资源加载入口，不符合 viewport picking 的职责。

Picker 必须按以下顺序只读查询：

```text
meshRef null
    → skip

AssetRegistry::GetRegisteredTypeHash(mesh AssetId)
    → missing asset: skip
    → wrong type: Err

AssetRegistry::GetPath(mesh AssetId)
    → real error: Err

ResourceRegistry::FindLoaded<MeshResource>(path)
    → ResourceNotFound: skip
    → other error: Err

ResourceRegistry::Get<MeshResource>(handle)
    → error: Err

mesh.GetBoundingBox()
```

不要直接依赖 rendering-private `scene_renderer::FindLoadedMeshResource()` 来省几行代码；
Picker 是 editor-app owner，应使用 public `AssetRegistry` / `ResourceRegistry` contract，
避免 editor-app 对 scene-renderer 私有 helper 形成反向耦合。

optional resource missing：

```text
skip
```

type mismatch / corrupted / real hard error：

```text
Result Err
```

禁止吞掉。

---

## 9.7 Bounds

取得：

```text
mesh.GetBoundingBox()
```

然后：

```text
worldAabb = TransformAABB(localToWorld.matrix, localAabb)
```

Ray：

```text
IntersectRayAABB
```

所有 hit 里选择：

```text
最小非负 distance
```

禁止：

```text
“第一个 ECS iteration hit 就选”
```

ECS iteration order 不是 picking priority。

---

## 9.8 返回 stable identity

Picker 返回：

```text
SceneEntityId
```

而不是：

```text
EntityHandle
```

调用方：

```text
FindBySceneId
    ↓
EntityHandle
    ↓
EditContext.selection.SelectSingle()
```

这样 picking service 与 Selection runtime handle lifetime 解耦一层。

---

## 9.9 输入归属

必须复用现有：

```text
EditorViewportInputRouter
ResolveEditorSceneViewportEventTarget
```

不要建第二套 viewport input owner。

Pick 触发条件固定：

```text
Event = MouseButtonDown
button = Left
target = viewport Pointer
active tool = "select"
viewport navigation capture = false
```

不在 Move / Rotate / Scale 时 pick。

这样第一版天然不会与 gizmo drag 冲突。

用户路径：

```text
Q / Select
→ click object
→ W
→ drag gizmo
```

足够完成当前 Scene closure。

---

## 9.10 Empty click

在合法 viewport image 上左键：

```text
no hit
→ EditContext.selection.Clear()
```

但仅在：

```text
Select Tool active
```

时执行。

---

## 9.11 不做

- GPU ID buffer；
- Readback；
- triangle raycast；
- BVH；
- physics query；
- hidden object pick；
- multi-select；
- Shift selection；
- marquee；
- pick-through；
- gizmo-active picking。

---

## 9.12 允许修改文件

新增：

```text
editor-app/app/workbench/viewport/editor_viewport_picker.h
editor-app/app/workbench/viewport/editor_viewport_picker.cpp

tests/unit/editor_app/test_editor_viewport_picker.cpp
```

修改：

```text
editor-app/app/CMakeLists.txt 或所属现有 CMake

editor-app/app/product/editor_domain_session.h
editor-app/app/product/editor_domain_session.cpp

editor-app/app/workbench/editor_workbench.cpp

tests/unit/editor_app/CMakeLists.txt
```

如果当前 CMake ownership 有更具体子目录，按现状最小修改。

---

## 9.13 自动测试

### A. Center hit

```text
camera
cube at origin
click projected center
→ Cube SceneEntityId
```

### B. Miss

```text
click empty
→ nullopt
```

### C. Nearest

```text
two boxes on same ray
→ nearest selected
```

### D. transformed bounds

```text
translated/scaled cube
→ hit follows world Transform
```

### E. hidden mesh

```text
visible=false
→ not hit
```

### F. null mesh

```text
meshRef null
→ skip
```

### G. hard resource error

```text
wrong registered type
→ Err
```

不能静默 miss。

### H. logical scaling

测试至少两个 viewport logical size，ray 仍正确。

---

## 9.14 Input integration test

扩现有 viewport tests：

```text
right click navigation
→ 不 pick

left click outside viewport
→ 不 pick

left click in viewport + select tool
→ pick

left click + move tool
→ 不执行 picker
```

---

# 10. SC-5 — Scene Authoring Final Closure

SC-5 原则：

**不加新 subsystem。**

只做：

- 缺陷修复；
- end-to-end tests；
- 文档 reality 同步；
- manual gate。

如果 SC-5 需要一个新大模块，说明 SC-0~4 的边界设计错了，停止回审。

---

# 10.1 最终用户路径

必须全部成立：

```text
A. Create
Create Tool
→ Box
→ Create

B. Observe
Viewport 看见
Hierarchy 看见
Inspector 看见

C. Select
Hierarchy 点选
→ Inspector 同步

Select Tool
→ Viewport 点选
→ Hierarchy / Inspector 同步

D. Transform
W
→ gizmo drag
→ Cube 跟着移动

E. Undo
Ctrl+Z
→ 一次 drag 一次撤销

Ctrl+Z Create
→ Cube 消失
→ selection 不 stale

Ctrl+Y
→ Cube 恢复

F. Delete
选中 Cube
→ Delete
→ Cube 消失
→ selection 清理
→ Undo 恢复

G. Save
移动 Cube
→ Ctrl+S
→ 退出 Editor
→ 重启
→ Cube / Transform / MeshRenderer 保持
```

---

# 10.2 Save / Reload 自动 Gate

增加一个产品级 integration test：

```text
CreateMeshEntityCommand
    ↓
Cube refs
    ↓
SetTransformCommand
    ↓
SceneDocument Save
    ↓
load into fresh SceneWorld
```

验证：

```text
same SceneEntityId
same name
same Transform
same cube mesh AssetId
same default material AssetId
visible == true
```

不改 Scene schema。

如果保存失败：

**先修当前 component persistence path。**

禁止为 Cube 新建特殊 scene section。

---

# 10.3 Renderer Gate

运行当前 GPU gate，确认没有因为新增 built-in resource / Scene authoring 破坏 Forward。

至少保留：

```text
existing real model E2E
existing scene renderer tests
existing D3D12/Vulkan gates
```

本阶段不要求新增 screenshot golden。

---

# 10.4 人工交互矩阵

至少人工跑：

| 场景 | 100% | 125% | 150% |
|---|---:|---:|---:|
| Create Cube | ✓ | ✓ | ✓ |
| Hierarchy select | ✓ | ✓ | ✓ |
| Viewport pick | ✓ | ✓ | ✓ |
| Empty click clear | ✓ | ✓ | ✓ |
| W gizmo drag | ✓ | ✓ | ✓ |
| Rotate | ✓ | ✓ | ✓ |
| Scale | ✓ | ✓ | ✓ |
| Undo drag | ✓ | ✓ | ✓ |
| Save / restart | ✓ | ✓ | ✓ |

另外：

```text
windowed
maximized
viewport resize
```

至少各跑一次 picking。

这是为了抓：

```text
logical / physical / DPI coordinate mismatch
```

---

# 11. 全阶段测试 Gate

每个 Batch 自己的 targeted tests 先过。

SC-5 最终：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest `
  --preset debug-msvc-ninja-no-benchmark `
  --output-on-failure
```

然后：

```powershell
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

如本阶段没有修改 architecture front-matter，`archmap generate` 不应该制造无关巨大 diff。

最后 strict GPU gate：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake `
  --preset debug-msvc-vcpkg-ninja-gpu-assets

.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- `
  .\tools\with_msvc_env.ps1 cmake --build `
  --preset debug-msvc-vcpkg-ninja-gpu `
  --target duct_fetch_gltf_samples

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build `
  --preset debug-msvc-vcpkg-ninja-gpu

python tools\ci\run_gpu_rendering_gate.py `
  --preset debug-gpu `
  --manifest tools\ci\rendering_gpu_gate_manifest.json `
  --strict-no-skips
```

---

# 12. 文档同步

完成 SC-5 后更新：

```text
docs/architecture/IMPLEMENTATION_STATUS.md
docs/architecture/CODEBASE_REALITY.md
docs/architecture/04-editor/11-editor.md
docs/architecture/04-editor/editor-tools.md
```

只陈述 current contract。

不要写：

```text
“我们终于不用旧方案了”
“之前是假的”
“临时实现”
```

按 Durable Product Vocabulary 写：

```text
Viewport single-object selection uses app-owned CPU ray/AABB picking.
Create Tool supports built-in Cube authoring through command stack.
```

完成计划以后：

```text
docs/plans/editor-scene-authoring-closure-plan.md
```

必须按 docs governance 移入：

```text
docs/archive/
```

具体 archive 子目录按当时现有归档分类选择，不新建顶层目录。

---

# 13. 六轮对抗性审计结果

## Audit 1 — 重复建设风险

### 攻击问题

“弱模型会不会看到 Create Primitive，就重新写 Transform、Hierarchy、Selection、Gizmo？”

### 结果

高风险。

### 防线

本计划明确：

```text
Transform base components → SceneWorld 已有
Hierarchy selection → 已有
Gizmo → 已有
Undo → 已有
Renderer → 已有
```

只补断点。

**PASS。**

---

## Audit 2 — Layer / Ownership 风险

### 攻击问题

“会不会把 Picker 塞进 SelectTool，导致 editor_tools 依赖 resource/rendering？”

### 结果

如果这么做，会污染 L11 tool layer。

### 裁决

Picker：

```text
editor-app/app/workbench/viewport/
```

SelectTool：

```text
继续 activation-only
```

**PASS。**

---

## Audit 3 — Undo / Selection 风险

### 攻击问题

“Create auto-select 后 Undo，EntityHandle 会不会 stale？”

### 结果

当前存在真实风险。

### 修正

SC-0 先统一：

```text
PruneInvalidSceneSelection()
```

Undo/Redo/Delete 后 reconcile。

Command 不拥有 Selection。

**PASS after SC-0。**

---

## Audit 4 — Persistence / Identity 风险

### 攻击问题

“弱模型会不会把 runtime EntityHandle / ResourceHandle 存下来？”

### 裁决

持久：

```text
SceneEntityId
AssetId
```

运行时：

```text
EntityHandle
ResourceHandle
```

CreateMeshEntityCommand 只存 stable IDs。

Scene Serializer 继续按现有 MeshRenderer contract 保存 AssetId。

**PASS。**

---

## Audit 5 — Renderer Shortcut 风险

### 攻击问题

“Cube 显示不了时，会不会加一个 renderer default material fallback？”

### 结果

这是最危险的短期捷径之一。

### 裁决

必须有：

```text
正式 default material asset
stable AssetId
/engine registration
```

optional texture 可以 fallback。

material asset 本身不能缺。

**PASS。**

---

## Audit 6 — Picking 正确性 / DPI 风险

### 攻击问题

“会不会把 physical render size 与 logical pointer 混用，125%/150% 后点歪？”

### 裁决

Picking v1：

```text
pointer local logical coords
+
logical image width/height
```

成对使用。

人工 Gate 强制：

```text
100%
125%
150%
windowed
maximized
resize
```

**PASS。**

---

# 14. Composer 2.5 执行模板

每次把下面模板和“某一个 Batch”一起给执行模型。

```text
你正在修改 Duct Engine。

只执行：SC-X。
禁止开始任何后续 Batch。

开始前必须：
1. 阅读 CLAUDE.md。
2. 阅读 AGENTS.md。
3. 阅读 CODEBASE_REALITY.md。
4. 阅读 IMPLEMENTATION_STATUS.md。
5. 阅读 agent-coding-guidelines.md。
6. 阅读 project-coding-overrides.md。
7. 阅读本 Batch 指定的源码。
8. 输出你确认的 real product entry path、owner、hard invariants。
9. 确认当前 main SHA；如果计划涉及的 contract 已漂移，停止报告，不自行兼容。

实现规则：
- 只修改 Batch allowlist 文件。
- 不做无关 refactor。
- 不新增 silent fallback。
- 不重复实现已有 subsystem。
- 所有 fallible operation 用 Result。
- 稳定 identity 只用 SceneEntityId / AssetId。
- 不把 runtime handle 落盘。
- 不引入反向依赖。
- 不增加 raw ImGui 产品依赖。
- 不改变 Dock。
- 不提前做 Asset Browser。
- 不提前做后续 Batch。

完成前：
1. clang-format 所有修改的 C++ 文件。
2. 跑 Batch targeted tests。
3. 跑 git diff --check。
4. 检查 changed files 是否都在 allowlist。
5. 对 diff 做一次反向审查：
   - 是否重复实现已有能力？
   - 是否有 direct world mutation 绕过 command？
   - 是否有 stale selection？
   - 是否有 runtime handle 泄漏？
   - 是否有 silent fallback？
   - 是否扩大 dependency？
   - 是否把未来功能一起做了？
6. 只有所有 Gate 通过才能声明完成。

最终只报告：
- 当前 SHA
- 修改文件
- 实现的真实产品路径
- 测试命令及结果
- 未执行的后续 Batch
- 剩余已知风险
```

---

# 15. 每个 Batch 的结束报告格式

执行者必须按这个格式报告，禁止“完成了，应该可以”。

```text
Batch:
Baseline SHA:
Final working-tree base SHA:

Changed files:
- ...

Real path now proven:
User action
→ ...
→ observable result

Tests:
- command
  result: PASS / FAIL

Architecture checks:
- reverse dependency: PASS
- persistent identity: PASS
- command-stack ownership: PASS
- selection validity: PASS
- silent fallback: NONE
- out-of-scope changes: NONE

Manual gates:
- ...

Not implemented:
- ...

Stop conditions encountered:
- NONE / ...
```

---

# 16. Definition of Done

本计划只有同时满足以下条件才算完成：

```text
[ ] Create Cube 是正式产品路径
[ ] Cube 是真实 Scene Entity
[ ] Cube 使用 stable Mesh/Material AssetId
[ ] Hierarchy 可选
[ ] Viewport 可点选
[ ] Hierarchy / Viewport 共用 EditContext.selection
[ ] Move / Rotate / Scale Gizmo 工作
[ ] 一次 gizmo drag = 一条 undo
[ ] Undo Create 不产生 stale selection
[ ] Delete 不产生 stale selection
[ ] Ctrl+S 后 Scene 正确落盘
[ ] Restart 后 Cube 保留
[ ] MeshRenderer refs 保留
[ ] Transform 保留
[ ] CPU picking 100/125/150% UI scale 正常
[ ] 没有新 renderer feature
[ ] 没有 Asset Browser 产品化
[ ] 没有 GPU Picking
[ ] 没有 reverse dependency
[ ] 没有 silent fallback
[ ] default non-GPU tests 全绿
[ ] include boundary / archmap / diff checks 全绿
[ ] strict GPU gate 全绿
```

---

# 17. 本阶段完成后的下一步

只有 Scene Authoring Closure 全部完成后，再开：

```text
Asset Browser / Project Asset Catalog
```

下一阶段的核心入口：

```text
Asset Browser Mesh Asset
    ↓
AssetId
    ↓
CreateMeshEntityCommand
    ↓
SceneWorld
```

因此 SC-1 的 `CreateMeshEntityCommand` 是本阶段与下一阶段之间最重要的复用边界。

到那时：

```text
Browser drag asset into Scene
```

只是新增一个**创建入口**，

而不是再重新解决：

```text
Entity creation
Selection
Hierarchy
Picking
Gizmo
Undo
Save
Renderer
```

这就是本执行路径最重要的长期维护价值。
