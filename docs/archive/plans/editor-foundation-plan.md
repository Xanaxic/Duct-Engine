# 编辑器地基计划（建模前置）

> Status: 已完成（2026-09-29，F1–F6 验收并提交）。仅作历史记录，现行合同以源码和架构文档为准。
>
> 来源：[ADR-0006](../../adr/0006-modeling-editor-architecture.md) 决定 4。本文件是**执行合同**，按
> [维护规则 §3](../../engineering/code-maintenance.md#3-执行交接与日常交付) 编写。
> 事实于 2026-09-29 在 `main` 上逐条读源码核实。**行号只是提示，会漂移；一律以符号名定位**
> （`rg -n "<符号>"` 或 CodeGraph）。行号对不上不算冲突，符号不存在或语义不同才算。

## 0 通用合同（每一项都适用，先读完）

### 0.1 起点与范围

- 分支 `main`，不新建分支。工作区里已有未提交文件：`docs/adr/0006-*`、`docs/reference/modeling-editor/`、
  本文件。**不改、不删、不提交它们**（它们归判断者维护）。
- 每次只做**被指派的那一项**。做完交付，等验收；不顺手开始下一项。
- 顺序：F1 → F2 → F3 → F4a → F4b → F4c → F5 → F6。后项依赖前项的结果。

### 0.2 固定决定（不可改）

- 持久格式**不兼容、不迁移**（ADR-0006 决定 3）：格式变了就升版本，旧文件读失败是预期行为；
  不写迁移代码、不保留旧字段、不写“读旧格式”分支、不为旧文件加测试。
- 错误处理按 [错误策略](../../architecture/01-core/error-policy.md)：运行时失败返回 `Result`；
  不吞错误；不把错误改成日志后继续（本文明确写“记诊断、不失败”的地方除外）。
- 命名按 [命名规则](../../engineering/naming-contract.md) 和 AGENTS.md：类型/函数 PascalCase，
  私有成员 `camelCase_`，常量 `kPascalCase`，文件 `snake_case`。标识符、注释、测试名里不写
  `V2/New/Old/Legacy/Compat/Temp` 这类代际词。
- 不新增 Registry/Manager/Service 层，不为只有一个调用方的东西加接口或虚基类。
- 被替换的旧实现要删干净：旧函数、旧字段、旧测试名、注释、文档里的旧说法。

### 0.3 构建与测试命令（唯一构建树）

在仓库根目录、PowerShell 下执行：

```powershell
# 构建某个目标（<target> 用下文给出的名字；先用 ctest -N 或 CMake 文件确认存在）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target <target>

# 确认测试能被发现（数量必须 > 0）
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark -N -R <pattern>

# 运行测试
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark -R <pattern> --output-on-failure
```

- 不用其他 preset，不新建构建目录，不同时启动两个对同一构建树的构建。
- 每项最后都要构建 `duct_editor`（编辑器可执行文件），确认产品代码能编译。
- 带 `gpu` label 的测试：本机能跑就跑并报告结果；不能跑就写明“未运行 + 原因”，不能说“通过”。

### 0.4 每项交付前的自审清单

逐条执行，结果写进交付：

1. `git diff --stat` 与 `git diff`：只包含本项允许范围内的文件。
2. `python tools/check_clang_format.py`（参数用法先看 `--help`），改动文件无格式问题。
3. `python tools/check_include_boundaries.py` 通过。
4. `python tools/check_ui_architecture_boundaries.py` 通过（改了 editor-app 时）。
5. `python tools/check_error_policy.py` 通过（改了返回 `Result` 的代码时）。
6. `git diff --check` 无空白错误。
7. 本项“残留检查”里列的 `rg` 命令结果为空或只剩允许的位置。
8. 新测试先在未修复的代码上想清楚会失败（能实际验证就验证），再看修复后通过。

### 0.5 通用停止条件

遇到以下情况，**停下这一处**，报告“位置 + 冲突 + 需要判断的最小问题”，本项里不依赖它的部分继续：

- 本文写的符号不存在，或语义与描述不同，且会改变方案。
- 需要修改本项“允许修改的文件”之外的模块，或需要新的跨模块依赖方向。
- 需要改 `docs/architecture/` 的 front-matter、archmap 生成物，或新增模块。
- 需要新 UI 控件、新持久格式（本文已指定的除外）、异步加载。
- 同一种样板代码在本项里第三次复制出现（按 AGENTS.md“规则被机械套用时”写进摩擦项）。

### 0.6 不提交

只改工作区，**不 `git add`、不 commit、不 push**，等维护者明确吩咐。

### 0.7 交付格式

```text
## Fx 交付
- 改动摘要：每个文件一行，说明做了什么
- 执行的命令与结果：构建、ctest -N 数量、ctest 通过/失败数、自审清单 1-8 的结果
- 新增/修改的测试：测试名 → 验证什么
- 未完成 / 未验证：没跑的测试、没做的人工验收，写原因
- 偏离本文的地方：没有就写“无”
- 摩擦/缺口：一行；没有就写“无”
```

---

## F1 保存前取消进行中的交互

### 问题

用户拖动 gizmo 或在 Inspector 里拖数值时（交互进行中，world 里是预览值）触发保存，
预览值会被写进场景文件。弹窗路径已经会取消交互（`SceneEditCoordinator::NotifyModalOpening`
已有调用方），保存路径没有。

### 已核实的事实

- 所有产品保存最终只经过两个函数（`editor-app/app/workbench/document/editor_scene_document_controller.cpp`）：
  - `SceneDocumentController::SaveActiveScene()`（约 137 行），内部调 `document->SaveScene()`。
  - `SceneDocumentController::SaveActiveSceneAs(selectedPath)`（约 151 行），内部调 `activeValue.document->SaveAs(selectedPath)`。
- 它们的调用方都在 `editor_document_controller.cpp`：`SaveSceneNow`、`RequestOperatingSystemShutdown`、
  `CompletePendingClose`（SaveAndClose）、`CompletePendingDocumentAction`（SaveAndContinue）、
  `AdvancePendingNativeDialog`（SaveAs 回执分支）。不需要改这些调用方。
- 打开“另存为”原生对话框只经过 `DocumentController::BeginSaveSceneAsDialog`（约 319 行）。
- `SceneDocumentControllerDesc::sceneEdit`（`SceneEditCoordinator*`）已在 `Validate()` 里要求非空；
  `DocumentController` 通过 `desc_.sceneEdit` 也能拿到它。
- `SceneEditCoordinator::CancelActive(InteractionCancelReason) -> Result<void>`（`editor_scene_edit_coordinator.h`）；
  `NotifyModalOpening()` 就是 `CancelActive(ModalOpening)`。无交互时两者都返回 Ok。
- `CancelActive` 在目标实体已被删除时返回 Err，但**仍会释放交互**（测试
  `EditorSceneEditOwnership.CancelErrorStillReleasesGizmoSession`）。
- `enum class InteractionCancelReason` 在 `editor-app/app/product/interaction/editor_scene_interaction_session.h`；
  唯一 switch 是同目录 `.cpp` 里的 `CancelContext(reason)`。

### 允许修改的文件

- `editor-app/app/product/interaction/editor_scene_interaction_session.h/.cpp`
- `editor-app/app/workbench/document/editor_scene_document_controller.cpp`
- `editor-app/app/workbench/document/editor_document_controller.cpp`
- `tests/unit/editor_app/test_editor_scene_document_controller.cpp`
- `tests/unit/editor_app/CMakeLists.txt`（仅当测试需要补链接依赖）

### 步骤

1. 在 `InteractionCancelReason` 里、`DocumentChanging` 之后加成员 `DocumentSaving`。
   在 `CancelContext` 里加对应分支，文案：
   `"SceneInteractionSession cancelled the interaction because the document is saving"`。
2. `SceneDocumentController::SaveActiveScene()`：在拿到 `document` 之后、`document->SaveScene()` 之前加
   `DUCT_TRY(desc_.sceneEdit->CancelActive(InteractionCancelReason::DocumentSaving));`。
3. `SceneDocumentController::SaveActiveSceneAs()`：在 `selectedPath` 为空的早返回**之后**、
   `activeValue.document->SaveAs(...)` **之前**加同样的取消。取消失败 → 返回错误，不调用 `SaveAs`。
4. `DocumentController::BeginSaveSceneAsDialog()`：在“已有对话框”和“`ownerWindow` 为空”两个检查之后、
   `BuildSaveSceneDialogDesc` 之前加 `DUCT_TRY(desc_.sceneEdit->NotifyModalOpening());`。
5. 不改其他调用方；不在 `DocumentController` 里再加一层 helper。

### 已定的写法

- 三处都直接 `DUCT_TRY(...)`：`SaveActiveSceneAs` 已有 `DUCT_TRY(desc_.documents->RefreshDocumentIdentity(...))`，
  返回 `Result<SaveSceneDocumentStatus>` 的函数可以直接用。
- 测试 harness：给 `ControllerHarness` 加 `ToolManager`、`SceneInteractionSession` 等成员，照抄 `OwnershipHarness`。

### 执行者不可以

- 取消失败后继续保存。
- 用 `ModalOpening` 代替 `DocumentSaving` 作为保存理由（对话框那一处用 `NotifyModalOpening` 是对的）。
- 改 `SceneInteractionSession::Cancel` 的语义。

### 测试（加到 `tests/unit/editor_app/test_editor_scene_document_controller.cpp`）

制造“进行中的 gizmo 交互”的写法照抄 `tests/unit/editor_app/test_editor_scene_edit_ownership.cpp`：
`OwnershipHarness`（`SetToolManager`、注册 `SelectTool`/`TranslateTool`、`Activate("select")`、
`SetActiveDocument`）+ `MakeGizmoObservation(id, before, preview, true, true)` + `ObserveGizmo`。
在 `ControllerHarness` 里补齐这些，`SetActiveDocument` 传当前注册的 `SceneDocument`。

| 测试名 | 步骤 | 断言 |
|---|---|---|
| `EditorSceneDocumentController.SaveCancelsActiveGizmoAndWritesPreDragValue` | 项目场景、一个实体 x=0；ObserveGizmo 预览 x=7；`SaveActiveScene()` | 返回 Saved；`HasActiveInteraction()==false`；world 里 x==0；把写出的文件用 `serializer.Load` 读进新 world，x==0 |
| `EditorSceneDocumentController.SaveAsCancelsActiveGizmo` | 未保存文档；预览 x=7；`SaveActiveSceneAs(target)` | Saved；交互已结束；读回文件 x==0 |
| `EditorSceneDocumentController.SaveAbortsWhenCancelFails` | 预览后删除实体（同 ownership 测试）；`SaveActiveScene()` | 返回 Err；文件不存在；`HasActiveInteraction()==false` |
| `EditorDocumentController.SaveAndCloseCancelsActiveGizmo` | 仿 `SaveAndCloseQuitsOnlyAfterCommittedSave`，关闭前先开始预览 | `quit.quit==true`；读回 x==0 |

- 构建/运行：target `duct_test_editor_scene_document_controller`、`duct_test_editor_scene_edit_ownership`、
  `duct_test_editor_scene_editing_closure_contracts`，最后 `duct_editor`。
- `-R` 用 `duct_test_editor_scene_document_controller|duct_test_editor_scene_edit_ownership|duct_test_editor_scene_editing_closure_contracts`。

### 残留检查

- `rg -n "DocumentSaving" editor-app tests`：只出现在枚举、`CancelContext`、两个 Save 函数和测试里。

### 人工验收（执行者不做，写进“未验证”）

编辑器里拖动物体不松手按 Ctrl+S，重开场景后位置是拖动前的。

---

## F2 视口拾取改用共享的已加载资源解析

### 问题

渲染（`scene_renderer.cpp`）与包围盒（`render_scene_source.cpp`）都用
`scene_renderer::FindLoadedMeshResource`；拾取的 `ResolveLoadedMesh`
（`editor-app/app/workbench/viewport/editor_viewport_picker.cpp`，约 65–108 行）把同样的检查手写了一遍：
不走 `Ref` 的 cachedHandle，也不区分“还没加载”和“真正的错误”。

### 已核实的事实

- `engine/rendering/scene_renderer/loaded_mesh_resolver.h`：
  - `FindLoadedResourceRef<T>(const Ref<T>&, const AssetRegistry&, Registry&) -> Result<Handle<T>>`
    依次检查 null → cachedHandle 有效就返回 → 注册类型 → 路径 → `FindLoaded`，命中后 `CacheHandle`。
  - `FindLoadedMeshResource<T>` 是它的同义转发。
  - null ref 返回 `InvalidData`。
- `engine/rendering/scene_renderer/loaded_resource_policy.h`：`IsOptionalResourceMissing(ErrorCode)` 对
  `ResourceNotFound`、`ResourceNotLoaded` 返回 true。渲染对这类错误是“跳过，不算错误”。
- editor-app 已经 include `engine/rendering/scene_renderer/builtin_assets.h`，
  测试 `test_editor_project_assets.cpp` 已经 include `loaded_mesh_resolver.h`。
- `FindLoadedResourceRef` 签名是 `(const Ref<T>&, const AssetRegistry&, Registry&)`，picker 手里的引用可以直接传。
- `FindLoadedMeshResource<T>` 只是 `FindLoadedResourceRef<T>` 的同义转发，调用方只有 `scene_renderer.cpp`、
  `render_scene_source.cpp`；文件名 `loaded_mesh_resolver.h` 也名不副实（内容是通用的已加载资源借用）。
  同目录 `loaded_resource_policy.h` 只有 `IsOptionalResourceMissing` 一个函数，它的两个使用者都同时 include 了
  `loaded_mesh_resolver.h`。
- `loaded_mesh_resolver.h` 的 include 方：`forward_material_bindings.cpp`、`render_scene_source.cpp`、`scene_renderer.cpp`、
  `tests/integration/rendering/test_gpu_real_model_e2e.cpp`、`tests/unit/editor_app/test_editor_project_assets.cpp`；
  `engine/rendering/scene_renderer/CMakeLists.txt` 两处列出这两个头；`docs/architecture/02-systems/06-resource.md`
  的 Resolve 行提到 `FindLoadedMeshResource`。
- `ViewportPickResult::unresolvedMesh` 由 `DomainSession`（`editor_domain_session.cpp` 约 639 行）记成错误日志。
- 现有测试 `EditorViewportPicker.UnresolvedMeshIsNotAHitAndReportsOneError` 用“注册了但没加载”的资产，
  期望记录 `ResourceNotFound`——**改完后这是“未加载 → 静默跳过”，这个测试的期望要改**（见下）。

### 允许修改的文件

- `editor-app/app/workbench/viewport/editor_viewport_picker.cpp`
- `tests/unit/editor_app/test_editor_viewport_picker.cpp`
- 第 0 步：`engine/rendering/scene_renderer/loaded_mesh_resolver.h`（改名）、`loaded_resource_policy.h`（删除）、
  `CMakeLists.txt`，上面列出的全部 include 方，`06-resource.md` 的 Resolve 行

### 步骤

0. 先收拢共享解析头（只改名和搬移，不改行为）：
   - `loaded_mesh_resolver.h` 改名为 `loaded_resource_resolver.h`（普通重命名，不用 `git mv`，不暂存），
     把 `IsOptionalResourceMissing` 连同注释搬进来，删除 `loaded_resource_policy.h`；CMakeLists 两处同步。
   - 删除 `FindLoadedMeshResource`，两个调用方改调 `FindLoadedResourceRef`。
   - 所有 include 方改用新文件名；`06-resource.md` 那一行删掉 `FindLoadedMeshResource`、改文件名。
   - 构建 `duct_test_scene_renderer_unit`、`duct_test_forward_pipeline` 通过后再做第 1 步。
1. 在 picker cpp 里 include `engine/rendering/scene_renderer/loaded_resource_resolver.h`；
   删掉不再需要的 include（`resource_traits.h`）。
2. 重写 `ResolveLoadedMesh`，逻辑固定为：
   1. `meshRef.IsNull()` → 返回 `std::nullopt`（不记录，保持现状）。
   2. `auto handle = scene_renderer::FindLoadedResourceRef(meshRenderer.meshRef, assets, resources);`
   3. 失败且 `IsOptionalResourceMissing(code)` → 返回 `std::nullopt`，**不记录**。
   4. 失败且是其他错误 → `RecordUnresolved(..., error.WithContext("Viewport pick skipped an unresolved mesh asset"))`，返回 `std::nullopt`。
   5. `resources.Get<MeshResource>(handle)`：失败时按第 3/4 条同样分类处理。
   6. 成功 → 返回 `std::cref(mesh)`。
3. 删除原来手写的类型/路径/FindLoaded 检查。`RecordUnresolved` 保留。
4. 第 3/4/5 条的分类写成 `ResolveLoadedMesh` 里一个局部 lambda（参数 `Error`：缺失就静默，否则 `RecordUnresolved`），
   解析失败和 `Get` 失败都调它，不写两遍。

### 执行者不可以

- 除第 0 步外改共享解析头，或把 helper 挪到别的模块。
- `check_include_boundaries.py` 报 editor-app 不能 include 这两个头时自行绕开——**停下报告**。

### 测试（`tests/unit/editor_app/test_editor_viewport_picker.cpp`）

| 测试名 | 做法 | 断言 |
|---|---|---|
| 把 `UnresolvedMeshIsNotAHitAndReportsOneError` **改名**为 `UnloadedMeshIsSkippedWithoutError` | 保留原步骤（注册 `/meshes/missing` 但不加载） | 无命中；`unresolvedMesh` **没有值** |
| 新增 `TypeMismatchedMeshReportsOneError` | 注册一个资产，路径指向已加载的 cube，但类型哈希用 `Traits<resource::MaterialResource>::GetTypeHash()` | 无命中；`unresolvedMesh` 有值且 `Code()==ErrorCode::ResourceTypeMismatch` |
| 新增 `PickCachesResolvedMeshHandle` | 正常拾取一次 | 命中；该实体 `meshRef.GetCachedHandle()` 非 null |

其余现有 picker 测试必须照常通过。

- target：`duct_test_editor_viewport_picker`、`duct_test_scene_renderer_unit`、`duct_test_forward_pipeline`、
  `duct_test_editor_utility_pane_integration`（改了 include）；`duct_test_gpu_real_model_e2e` 至少编译通过（gpu 规则见 0.3）；
  最后 `duct_editor`。
- 自审第 3 条（include 边界）必须通过。

### 残留检查

- `rg -n "GetRegisteredTypeHash|FindLoaded<" editor-app/app/workbench/viewport/editor_viewport_picker.cpp`：空。
- `rg -n "FindLoadedMeshResource|loaded_mesh_resolver|loaded_resource_policy" engine editor-app tests docs/architecture`：空。

---

## F3 场景打开时加载引用的资源，场景替换/会话结束时释放

### 问题

打开场景（启动时的默认场景，和“打开场景”对话框）只解码 ECS，不加载资源；渲染只借用已加载的资源
（`loaded_resource_resolver.h`，F2 前名为 `loaded_mesh_resolver.h`，注释 “Borrow only”）。结果：除了编辑器 Box 和本次会话里拖进来的资产，
重开项目后场景里的模型全都不显示。这是 `docs/architecture/02-systems/06-resource.md`
（约 169–171 行）登记的缺口。

### 已核实的事实

- 场景进入 world 的产品入口只有两个：
  1. 启动：`DomainSession::Initialize` 里 `OpenStartupScene(...)`（`editor_domain_session.cpp` 约 245 行），
     之后才 `documentController.Initialize(...)`（约 315 行）。
  2. 打开对话框回执：`DocumentController::AdvancePendingNativeDialog` 的 else 分支调用
     `SceneDocumentController::OpenScene`，成功后 `LogSceneLoadReport`（约 743–754 行）。
- `resource::LoadResourceNow<T>(Registry&, const AssetRegistry&, const LoadRequest&) -> Result<Handle<T>>`
  （`engine/resource/resource_load_request.h`）；`LoadRequest::For<T>(assetId)`。
- `Registry::Load` 对同一路径再次加载只增加引用计数、返回同一 handle；`Unload` 减计数，归零才销毁。
  所以场景持有的引用与 Box 预加载、拖放放置持有的引用互不影响。
- 加载 `MaterialResource` **不会**加载它的贴图；渲染对四张贴图要求已加载
  （`scene_renderer.cpp` 的 `requireLoadedTexture`）。拖放放置在
  `editor_asset_placement.cpp` 里手动加载了贴图（`GetBaseColorMap/GetNormalMap/GetMetallicRoughnessMap/GetEmissiveMap`）。
- 环境贴图 `EnvironmentComponent` **不用管**：`render_scene_source.cpp` 自己加载并持有（`EnvironmentLease`）。
- 已有的引用持有者 `PlacementResourceLease`（`editor-app/app/product/editor_placement_resource_lease.h/.cpp`）：
  move-only，`Hold(Handle<Mesh/Material/Texture>)`，同一 handle 只保留一份引用（重复的立即 Unload），
  `Release()`/析构时逐个 Unload。它正好是场景需要的语义，只是名字只说了“放置”。
- `DocumentControllerDesc` 目前没有 `resource::Registry*` / `resource::AssetRegistry*`。
- `editor-app/app/workbench/document/` 已经 include `product/editor_project_assets.h`，UI 边界检查允许 workbench → product。
- 场景进入 world 的入口只有上面两个（`rg -n "OpenStartupScene\(|\.OpenScene\(" editor-app` 已核实）。
- 测试夹具：`Registry::RegisterLoaded(path, resource)` 注册已加载资源，再
  `AssetRegistry::RegisterAsset(id, path, Traits<T>::GetTypeHash())`；之后对同一路径 `Load` 命中已有槽位、只加引用，
  所以 `LoadResourceNow` 能直接用这种夹具。`TextureResource` 有公开构造函数。
- 材质四张贴图的枚举目前手写在 `editor_asset_placement.cpp`、`editor_asset_references.cpp`、
  `scene_renderer.cpp`（`requireLoadedTexture` ×4）；本项和 F4c 还会各写一遍，所以第 1 步先收拢。
- `PlacementResourceLease::Hold` 在未绑定 registry 时直接 `return`，调用方已 AddRef 的引用就此泄漏
  （头注释 “Hold on an unbound lease drops the handle”）。本项让 `DocumentController` 默认构造一个 lease 成员，
  这个陷阱会多一个使用者。

### 第 1 步：材质贴图引用只列一次（先做，单独构建验证）

- `engine/resource/resource_types/material_resource.h/.cpp` 新增：

  ```cpp
  struct MaterialTextureRef {
      MaterialTextureSlot slot;
      const Ref<TextureResource>* ref;
  };
  // MaterialResource member; four entries in MaterialTextureSlot order.
  [[nodiscard]] auto TextureRefs() const noexcept -> std::array<MaterialTextureRef, 4>;
  // Free function for diagnostics: "Base color" / "Normal" / "Metallic-roughness" / "Emissive".
  [[nodiscard]] auto MaterialTextureSlotName(MaterialTextureSlot slot) noexcept -> std::string_view;
  ```

  四个 `Get*Map()` 访问器保留（测试和 Forward 按名字读）。
- 改用 `TextureRefs()`：
  - `scene_renderer.cpp`：四次 `requireLoadedTexture` 改成一个循环；参数 `role` 改成 `MaterialTextureSlot`，
    错误上下文用 `MaterialTextureSlotName(slot)`（没有测试匹配这些文案，已 `rg` 核实）。
  - `editor_asset_placement.cpp`：`maps`/`usages` 两个平行数组改成遍历 `TextureRefs()`；slot → `ManifestDependencyUsage`
    用一个局部 `constexpr std::array` 按 slot 下标取（四个 usage 与四个 slot 一一对应）。
  - `editor_asset_references.cpp`：初始化列表改成遍历 `TextureRefs()`。
- 不改，交付里写明原因：`forward_material_bindings.cpp`（每个槽有各自的 fallback，并按位置传给
  `render_residency::Manager::GetOrUploadMaterial` 的四个参数，改成循环要改常驻层 API）；`WriteMaterialToBytes`
  （按文件格式字段顺序写）。
- 验证：`duct_test_material_resource`、`duct_test_scene_renderer_unit`、`duct_test_editor_utility_pane_integration`、
  `duct_test_editor_box_placement` 通过，已有测试不改。

### 第 2 步：`ResourceLease` 与场景资源（固定设计）

- **改名**：`PlacementResourceLease` → `ResourceLease`，文件改为
  `editor-app/app/product/editor_resource_lease.h/.cpp`，类注释改成“编辑器持有的资源引用集合”，
  不再只说 placement。所有使用处（`editor_project_assets.h` 的 `MeshPlacementAssets::lease`、
  `editor_asset_placement.cpp`、`editor_domain_session.cpp` 的 `placementLease` 成员、`editor-app/app/CMakeLists.txt`）同步。
  `DomainSession::Impl::placementLease` 这个成员名保留（它仍然只装放置的资源）。
- **修掉未绑定陷阱**：`Hold(Entry)` 开头 `DUCT_ASSERT(resources_ != nullptr, "ResourceLease::Hold requires a bound registry");`
  （内部前置条件，按错误策略用断言）；头注释改成“默认构造只作成员占位，`Hold` 前必须经构造或移动赋值绑定 registry”，
  删掉 “drops the handle” 的说法。
- **所有者**：`DocumentController` 新增私有成员 `ResourceLease sceneResources_;`，表示“当前场景引用的资源”。
- **新公共函数**：`void DocumentController::AcquireSceneResources(scene::World& world)`：
  - 场景世界由调用方传入。`editContext->sceneWorld` 只在帧内绑定，启动时为空，不能用。
  1. `DUCT_ASSERT` registry 已绑定（内部前置条件，不返回 `Result`），新建局部 `ResourceLease next(*desc_.resources);`
  2. 遍历 `world` 中所有 `scene::MeshRenderer`：
     - `meshRef` 非 null → `LoadResourceNow<MeshResource>` → 成功 `next.Hold(handle)`。
     - `materials` 里每个非 null → `LoadResourceNow<MaterialResource>` → 成功 `Hold`，再 `Get` 出材质，
       遍历 `TextureRefs()`，非 null 的各 `LoadResourceNow<TextureResource>` → 成功 `Hold`。
     - 任何一次加载失败：`DUCT_LOG_ERROR_OBJECT(kLogCategory, error.WithContext("Scene resource was not loaded"))`，
       继续下一个。**函数没有失败结果。**
  3. 全部遍历完后 `sceneResources_ = std::move(next);`（先持有新的、再释放旧的，共享资源不会掉到 0）。
- `DocumentControllerDesc` 新增 `resource::Registry* resources = nullptr;` 和
  `const resource::AssetRegistry* assets = nullptr;`，`Validate()` 要求两者非空。
- **接线**：
  - `DomainSession::Initialize`：给 `DocumentControllerDesc` 填 `.resources = next->resources, .assets = next->assets`；
    `documentController.Initialize(...)` 成功后立刻 `next->documentController.AcquireSceneResources(*next->sceneWorld);`
    （不临时绑定 `editContext.sceneWorld`）。
  - `AdvancePendingNativeDialog`：`OpenScene` 成功、`LogSceneLoadReport` 之后
    `DUCT_ASSERT(engine.sceneWorld != nullptr, ...)`，再 `AcquireSceneResources(*engine.sceneWorld)`
    （与同分支 `OpenScene` 用的是同一个指针）。
- 释放：`DomainSession::Shutdown` → `impl_.reset()` 析构 `DocumentController` → `sceneResources_` 自动释放。
  不需要额外的 close 路径（编辑器没有单独的“关闭场景”入口）。
- 编辑中新增的引用（放置、撤销/重做）不归 `sceneResources_` 管，维持现状。

### 允许修改的文件

- `editor-app/app/product/editor_placement_resource_lease.h/.cpp` → 改名为 `editor_resource_lease.h/.cpp`
- 第 1 步：`engine/resource/resource_types/material_resource.h/.cpp`、`engine/rendering/scene_renderer/scene_renderer.cpp`、
  `editor-app/app/product/editor_asset_references.cpp`
- `editor-app/app/product/editor_project_assets.h`、`editor_asset_placement.cpp`、`editor_domain_session.cpp`
- `editor-app/app/workbench/document/editor_document_controller.h/.cpp`
- `editor-app/app/CMakeLists.txt`
- `tests/unit/editor_app/` 下使用 `DocumentControllerDesc` 或 `PlacementResourceLease` 的测试
  （已知：`test_editor_scene_document_controller.cpp`、`test_editor_delete_integration.cpp`、`test_editor_project_assets.cpp`）及其 CMakeLists
- `docs/architecture/02-systems/06-resource.md` 的“放置引用合同”段落：类名改 `ResourceLease`；
  “场景替换暂不释放……登记为后续缺口”改成现在的场景加载/释放合同

### 已定的写法

- 遍历写成 `editor_document_controller.cpp` 匿名命名空间里的自由函数
  `CollectSceneResources(scene::World&, resource::Registry&, const resource::AssetRegistry&, ResourceLease&)`；
  `AcquireSceneResources` 只做前置断言、调用它、交换 lease。mesh/材质/贴图共用一个
  “加载 → 失败记日志 → 成功持有”的模板 lambda，不写三遍。
- 测试用 `BoxResourceHarness`（`editor_box_resource_test_support.h`）提供 VFS/Registry/AssetRegistry，
  被测资源按“已核实的事实”里的 `RegisterLoaded` + `RegisterAsset` 构造。

### 执行者不可以

- 让单个资源加载失败导致打开场景失败。
- 在渲染路径里加 `Load`（渲染必须保持只借用）。
- 为此新增 Manager/Service 类或接口。
- 改 Box 预加载或 `placementLease` 的所有权。

### 停止条件（本项特有）

- 第 1 步发现产品代码里还有别处手写四张贴图（`rg -n "GetEmissiveMap\(\)" engine editor-app` 结果多于上面列的文件）。

### 测试

加到 `tests/unit/editor_app/test_editor_scene_document_controller.cpp`。用 `Registry::GetHeldRefCountTotal()` 观察引用。

| 测试名 | 做法 | 断言 |
|---|---|---|
| `EditorDocumentController.AcquireSceneResourcesLoadsMeshMaterialAndTextures` | 场景里一个 MeshRenderer 引用已注册的 mesh、material（材质带至少一张贴图）；调用 `AcquireSceneResources(world)` | 三者 `FindLoadedResourceRef` 都成功；引用总数增加量 = 不同资源数 |
| `EditorDocumentController.AcquireSceneResourcesSkipsMissingAssetWithoutFailing` | 引用一个未注册的 AssetId | 不崩溃、记日志；其余资源照常加载 |
| `EditorDocumentController.ReplacingSceneReleasesOnlyPreviousSceneResources` | 场景 A 引用 mesh X；Acquire；换成空场景 B 再 Acquire | X 的引用回到 Acquire 前的数值；Box 资源仍 `IsValid` |
| `EditorDocumentController.SharedResourceSurvivesSceneReplacement` | A、B 都引用 X；A Acquire → 换 B Acquire | 过程中 X 一直 `IsValid` |
| （已有）`PlacedMeshUndoRedoSaveAndStartupReopenKeepPersistentReferences` | 扩展：重开后对 `reopenedRenderer` 的 mesh 做 `FindLoadedResourceRef` | 成功（证明启动路径已加载） |

- target：`duct_test_editor_scene_document_controller`、`duct_test_editor_utility_pane_integration`
  （`test_editor_project_assets.cpp` 编在这个 target 里）、`duct_test_editor_delete_integration`、
  `duct_test_editor_box_placement`、`duct_test_material_resource`、`duct_test_scene_renderer_unit`，最后 `duct_editor`。

### 残留检查

- `rg -n "PlacementResourceLease|editor_placement_resource_lease" editor-app tests docs`：空
  （`docs/archive/` 里的历史记录不改）。
- `rg -n "drops the handle|unbound lease" editor-app`：空。
- `rg -n "GetEmissiveMap\(\)" engine editor-app`：只剩 `material_resource.*` 和 `forward_material_bindings.cpp`。

### 人工验收（写进“未验证”）

打开一个含导入模型的项目，重启编辑器后模型可见、材质贴图正确。

---

## F4a 反射与二进制序列化支持资源引用数组

### 问题

反射 `PropertyType`（`engine/core/reflection/type_registry.h`）没有数组；`BinaryWriter/Reader` 无数组编解码。
F4b 需要 `std::vector<Ref<MaterialResource>>`。以后 M0 的字节数据也走这里（那时再加 `Uint8` 元素）。

### 已核实的事实

- 单个 `Ref<T>` 的做法：`engine/scene/serialization/asset_reflection_bridge.h` 的 `DUCT_ASSET_REF_REFLECT(T)`
  特化 `DeducePropertyType` 和 `PropertyReflectionTraits`，对外暴露成 `PropertyType::AssetId`，
  `Callback` 访问器读写 `core::AssetId`，写入时 `InvalidateCache()`。
- `DUCT_PROPERTY_WITH_HINTS`（`engine/serialization/reflection_macros.h`）从 `PropertyReflectionTraits<Field>`
  取 `Type()`、`Size()`、`MakeAccessor()` 填 `PropertyInfo`。
- 可变长类型的先例是 `String`：`PropertyInfo::size == sizeof(std::string)`，Callback 访问器拷贝整个值；
  `SerializedCodecWidth(String)` 返回 0，`BinaryReader::SkipPropertyValue` 显式处理长度前缀。
- `PropertyType` 的 switch 分两类（`rg -n "PropertyType::Double4|PT::Double4" engine editor-app` 可列出全部穷举 switch）：
  - **穷举、无 `default`**（加枚举值必须改）：`serialization_schema.cpp` 的 `DecodedValueStorageWidth`、
    `IsBinaryCodecAvailable`、`IsOffsetTrivialCopyAllowed`、`PropertyTypeName`、`SerializedCodecWidth`（5 个，
    每个都把 25 个枚举值列一遍，彼此描述的是同一张“每种类型的编解码事实”表）；
    `editor_inspector_projector.cpp` `PropertyTypeLabel`（UI 文案，与序列化无关）。
  - **有 `default` → 不支持**（加枚举值不用改）：`binary_writer.cpp` `WritePropertyValue`、`binary_reader.cpp`
    `ReadPropertyValue`（每种类型的编解码代码确实不同，保留 switch）；`editor_scene_edit_coordinator.cpp`
    `ValidateInspectorValue`；`set_trivial_reflected_property_command.cpp`（4 处）；`replication_value_codec.cpp`（3 处）；
    `editor_inspector_projector.cpp` 的投影 switch。
- `binary_reader.cpp` `SkipPropertyValue` 特判 `String`（u32 长度）和 `Enum`（`prop.size`），其余用
  `SerializedCodecWidth`，宽度为 0 返回错误。`SerializedCodecWidth` 是 `serialization_schema.h` 唯一公开的
  类型事实函数，只有 `SkipPropertyValue` 调用。
- 组件注册入口 `TypeRegistry::RegisterComponent`（`type_registry.cpp`）对 `enumHash` 做了结构不变量检查
  （Enum 必须非 0、非 Enum 必须为 0），`elementType` 需要同样的检查。
- `resource_ref.h` 的注释说 reader 会 memset 整个 `Ref` 再写回 AssetId，并用 `kResourceRefSerializableLayout`
  约束布局；实际 reader 只走 Callback 访问器（`binary_reader.cpp` 没有 memset），布局从来不是序列化依据。
  这个常量只被 `environment.cpp`、`mesh_renderer.cpp`、`test_resource_ref.cpp` 的 `static_assert` 使用。
- `docs/architecture/01-core/14-serialization.md` 的 `PropertyInfo` 代码块已与源码不一致（缺 `typeHash`、默认值）。

### 第 1 步：收拢 `PropertyType` 编解码事实（先做，单独验证后再做第 2 步）

目的：`serialization_schema.cpp` 的 5 个穷举 switch 合成一张表，以后加类型（本项的 `Array`、M0 的字节数组）
只加一行，不再改 5 处。**本步不改任何行为**。

- 在 `serialization_schema.cpp` 匿名命名空间新增：

  ```cpp
  /// Which schema kinds may use a capability for one property type.
  enum class SchemaSupport : std::uint8_t { Never, NonPersistent, Always };

  /// Per-type facts shared by schema validation and the binary reader. One row per PropertyType.
  struct PropertyCodecTraits {
      std::string_view name;
      std::size_t decodedStorageWidth = 0; // bytes of the decoded C++ value; 0 = checked elsewhere or no codec
      std::size_t wireWidth = 0;           // fixed wire bytes; 0 = variable length, size-dependent, or no codec
      SchemaSupport codec = SchemaSupport::Never;
      SchemaSupport offsetTrivialCopy = SchemaSupport::Never;
      bool runtimeHandle = false;
  };

  [[nodiscard]] constexpr auto CodecTraits(duct::core::PropertyType type) noexcept -> PropertyCodecTraits;
  ```

  `CodecTraits` 内是**唯一的穷举 switch**（不写 `default`，每个 `case` 返回一行），`switch` 后
  `return {"Invalid"};`。每行的值逐项照搬现有 5 个函数的返回值，注释（EntityHandle 的 u64 布局、
  String 长度前缀、Enum 宽度跟 `PropertyInfo::size`）搬到对应行。
- 私有的 `DecodedValueStorageWidth`、`IsBinaryCodecAvailable`、`IsOffsetTrivialCopyAllowed`、`PropertyTypeName`、
  `IsRuntimeHandleType` **全部删除**，调用点（都在 `ValidateSerializablePropertyImpl` 里）直接读表：
  - 函数开头取一次 `const auto traits = CodecTraits(property.type);`
  - 能力判断用新增的 `IsSupported(SchemaSupport, SchemaKind)`（`NonPersistent` 等价于现在的 `!IsPersistentSchema(k)`）。
  - 错误消息里的类型名用 `traits.name`。
- 公开的 `SerializedCodecWidth(t)` 保留，函数体改成 `return CodecTraits(t).wireWidth;`；签名和 `.h` 注释不变，
  `binary_reader.cpp` 不改。
- `DecodedValueStorageWidth` 上方那段区分内存宽度与线宽度的注释移到 `PropertyCodecTraits` 两个字段上。
- 不动：writer/reader 的编解码 switch、`PropertyTypeLabel`、所有带 `default` 的 switch、`ValidateEnumProperty`。
- 新增测试 `SerializationSchema.SerializedCodecWidthMatchesWireLayout`（放 `test_persistent_schema_gate.cpp`，
  不新建 target）：逐个断言 25 种类型的 `SerializedCodecWidth` 返回值等于**改动前**的值
  （先在未改的代码上跑通，再重构）。
- 验证：`duct_test_persistent_schema_gate`、`duct_test_binary_writer`、`duct_test_binary_reader`、
  `duct_test_scene_serializer` 在**不修改任何已有测试**的前提下全部通过；错误消息文本不变
  （`UnsupportedPersistentSchemaReturnsErr` 依赖 `"no binary serialization codec"`）。
- 残留检查：`rg -n "PropertyType::Double4" engine/serialization` 只剩 `CodecTraits` 里一处。

### 固定设计（第 2 步：加 `Array`）

- `PropertyType` 末尾新增 `Array`。
- `PropertyInfo` 新增 `PropertyType elementType = PropertyType::Unknown;`，只对 `Array` 有意义。
- `CodecTraits` 加一行：`{"Array", sizeof(std::vector<core::AssetId>), 0, SchemaSupport::Always, SchemaSupport::Never, false}`。
  这是 schema 侧唯一要加的类型事实。
- **本项只支持 `elementType == AssetId`**（即 `std::vector<Ref<T>>`）。其他元素类型在
  `ValidateSerializablePropertyImpl` 里、紧跟 codec 可用性检查之后拒绝（`InvalidData`，消息写明
  “Array element type ... is not supported”），不写它们的编解码。
- 逻辑值（访问器读写的类型）是 `std::vector<core::AssetId>`；`PropertyInfo::size == sizeof(std::vector<core::AssetId>)`；
  访问器必须是 `Callback`（表里 `offsetTrivialCopy = Never` 已保证）。
- 线格式：`u32 count` + `count` 个 `AssetId`（每个 `u64 hi, u64 lo`，与单个 AssetId 相同）。
- 读取校验：`count * 16` 不得超过当前 payload cursor 剩余字节（注意乘法溢出，先比较 `count > remaining / 16`），
  否则返回 `ErrorCode::InvalidData`，`ErrorSubsystem::Serialization`。
- `SerializedCodecWidth(Array)` 返回 0（表里 `wireWidth = 0`）；`SkipPropertyValue` 像 `String` 一样显式读 count 并跳过。
- `WritePropertyValue` / `ReadPropertyValue` 各加一个 `Array` 分支。
- 反射注册：
  - `PropertyReflectionTraits` 默认模板新增 `static constexpr auto ElementType() -> PropertyType { return Unknown; }`；
    `DUCT_PROPERTY_WITH_HINTS` 增加一行 `_ductProperty.elementType = PropertyReflectionTraits<_DuctField>::ElementType();`。
    `DUCT_ASSET_REF_REFLECT` 里的特化也补上 `ElementType()` 返回 `Unknown`。
  - 在 `asset_reflection_bridge.h` 新增宏 `DUCT_ASSET_REF_ARRAY_REFLECT(ConcreteResourceType)`：特化
    `DeducePropertyType<std::vector<Ref<T>>>` → `Array`，`PropertyReflectionTraits<std::vector<Ref<T>>>`：
    `Type()=Array`，`ElementType()=AssetId`，`Size()=sizeof(std::vector<core::AssetId>)`，
    getter 把每个 `ref.assetId` 拷进 `std::vector<AssetId>`，setter 反过来构造 `Ref` 并 `InvalidateCache()`。
    getter/setter 的空指针检查照抄单个 Ref 的写法。
- 其他 switch：`PropertyTypeLabel` 加 `case PT::Array: return "Asset List";`，Inspector 投影走现有 `default`
  （Unsupported、只读）。带 `default` 的 switch（`set_trivial_reflected_property_command`、`replication_value_codec`、
  `editor_scene_edit_coordinator`）**不改**，交付里说明已确认 `Array` 落到它们的“不支持”分支。
  `PropertyTypeLabel` 保留为独立 switch：它把多种整数归成 “Integer” 这类用户可读分组，与序列化事实不是同一张表。
- 注册不变量（`type_registry.cpp` `RegisterComponent`，写法照 `enumHash`）：`type == Array` 时 `elementType`
  不得是 `Unknown` 或 `Array`；`type != Array` 时 `elementType` 必须是 `Unknown`。“只支持 AssetId”是当前能力限制，
  放在 serialization schema，不放 core。
- 清掉 `Ref` 布局残留：删除 `kResourceRefSerializableLayout` 和它的三处 `static_assert`（含 `mesh_renderer.cpp`、
  `environment.cpp` 里配套的注释块）；`resource_ref.h` 注释改成“`cachedHandle` 不落盘：反射 bridge 只读写 `assetId`，
  写入时 `InvalidateCache()`”。
- 文档：`14-serialization.md` 的 `PropertyInfo` 代码块照源码同步并加 `elementType`；Callback 列表加
  “`std::vector<resource::Ref<T>>` 数组 bridge（`PropertyType::Array`，元素 AssetId）”；“未来容器”那句改成 `Array`。

### 允许修改的文件

- `engine/core/reflection/type_registry.h`
- `engine/serialization/reflection_registry.h`、`reflection_macros.h`、`binary_writer.cpp/.h`、`binary_reader.cpp/.h`、
  `serialization_schema.cpp/.h`
- `engine/scene/serialization/asset_reflection_bridge.h`
- `editor-app/app/product/projection/editor_inspector_projector.cpp`（只加 `PropertyTypeLabel` 一行）
- `tests/unit/serialization/` 下的测试与 CMakeLists
- `engine/core/reflection/type_registry.cpp`、`tests/unit/core/test_type_registry.cpp`
- `engine/resource/resource_ref.h`、`engine/scene/components/environment.cpp`、`engine/scene/components/mesh_renderer.cpp`
  （只删 layout `static_assert` 与配套注释）、`tests/unit/resource/test_resource_ref.cpp`
- `tests/unit/scene/test_mesh_renderer_serialization.cpp`
- `docs/architecture/01-core/14-serialization.md`

### 执行者不可以

- 支持嵌套数组、map、`std::array`、String/Enum 元素。
- 第 1 步里改行为、改错误消息、改已有测试，或把 writer/reader 的编解码 switch 也塞进表（它们是真正按类型不同的代码）。
- 为收拢新增头文件、公开 `CodecTraits`，或把表挪到 `engine/core`（目前只有 serialization 用它）。
- 修改 `kBinaryFormatVersion` 或类型表格式。如果发现类型表里编码了属性类型码、必须升格式版本，**停下报告**。
- 改 `MeshRenderer` 的字段或属性注册（那是 F4b）。

### 测试

数组 bridge 在 scene 层，所以往返用例放 `tests/unit/scene/test_mesh_renderer_serialization.cpp`
（target `duct_test_mesh_renderer_serialization`，已链接 `duct_scene`），套件名 `AssetRefArraySerialization`，
用该 cpp 里的**测试专用**组件（`DUCT_REFLECT_BEGIN`、非 STABLE，含 `std::vector<Ref<MeshResource>>`，
同文件里 `DUCT_ASSET_REF_ARRAY_REFLECT(duct::resource::MeshResource)`）。schema gate 用例手工构造 desc，
放 `test_persistent_schema_gate.cpp`；注册不变量用例放 `tests/unit/core/test_type_registry.cpp`：

| 测试名 | 断言 |
|---|---|
| `...ArrayRoundTripEmpty` | 0 个元素写读后仍为空 |
| `...ArrayRoundTripOne` / `...ArrayRoundTripMany` | 1 个、5 个元素 assetId 顺序和值不变；读回的每个 ref `GetCachedHandle().IsNull()` |
| `...ArrayTruncatedPayloadReturnsError` | 手工把 count 改大（大于剩余字节）→ `ReadObject` 返回 `InvalidData`，不崩溃 |
| `...ArrayCountOverflowReturnsError` | count = `0xFFFFFFFF` → 返回错误 |
| `PersistentSchemaGate.ArrayRejectsUnsupportedElementType` | 手工构造 `Array` + `elementType=Float32` 的 `ComponentTypeDesc` → `ValidateSchema` 返回错误 |
| `TypeRegistry.ArrayPropertyRequiresElementType` | `Array` + `elementType=Unknown` → `RegisterComponent` 返回 `InvalidData` |
| `TypeRegistry.NonArrayPropertyRejectsElementType` | `Int32` + `elementType=AssetId` → `RegisterComponent` 返回 `InvalidData` |

- target：`duct_test_binary_writer`、`duct_test_binary_reader`、`duct_test_persistent_schema_gate`、
  `duct_test_mesh_renderer_serialization`、`duct_test_scene_serializer`、`duct_test_type_registry`、
  `duct_test_resource_ref`、`duct_test_environment_component`；最后 `duct_editor`。

### 残留检查

- `rg -n "PropertyType::Double4" engine/serialization`：只剩 `CodecTraits` 一处。
- `rg -n "kResourceRefSerializableLayout|memset" engine tests/unit/resource`：`kResourceRefSerializableLayout` 为空；
  `resource_ref.h` 里不再出现 memset 说法。

---

## F4b `MeshRenderer` 按材质槽多材质

### 问题

`MeshRenderer`（`engine/scene/components/mesh_renderer.h`）只有一个 `materialRef`；导入器按子网格写了
`SubMesh::materialSlot`，但 `SceneRenderer::OnUpdate` 对所有子网格用同一个材质（`materialSlot` 只用于透明排序）。

### 已核实的事实

- 组件：`struct MeshRenderer { Ref<MeshResource> meshRef; Ref<MaterialResource> materialRef; bool visible = true; DUCT_REFLECT(); }`。
  反射在 `mesh_renderer.cpp`：`DUCT_ASSET_REF_REFLECT(...)` ×2 + `DUCT_REFLECT_BEGIN_STABLE` + 三个 `DUCT_PROPERTY`。
  `schemaVersion` = 属性里最大的 `DUCT_VERSION`，当前为 1。
- 旧场景文件的实际结果（已读 `scene_serializer.cpp`）：每条组件记录带 `schemaVersion`，与注册版本不一致的记录
  **不解码**，作为未知组件原样保留（`UnknownComponentStore`，`LoadReport` 逐条报告），加载成功。所以升到 2 以后，
  旧场景里的实体没有 `MeshRenderer`、不渲染，保存时旧记录原样写回。这符合“不迁移”：不写任何处理旧记录的代码，
  也不为此加测试。（单独用 `BinaryReader::ReadObject` 读旧 payload 会因长度不符报错，但场景路径走不到那里。）
- `SceneRenderer::OnUpdate`（`scene_renderer.cpp`）：先对整个实体解析一次材质（null → 硬错误
  “MeshRenderer materialRef is null…”），查四张贴图、算 `renderQueue`，然后遍历子网格生成 `RenderItem`，
  `item.materialAssetId`、`item.resolvedMaterial` 都用这一个材质。
- 全仓 `materialRef` 使用处（`rg -n "materialRef" engine editor-app tests` 列全，排除 `docs/archive`）：
  - engine：`mesh_renderer.h/.cpp`、`scene_renderer.cpp`、`render_scene_source.cpp`（`candidate.materialRef = ...`）、
    `render_scene_frame.h`（`RenderSceneCandidate::materialRef`）、`scene_subtree_snapshot.cpp`
    （`MeshRendererSnapshot::materialAssetId` 编解码）、`engine/ui/editor_documents/create_mesh_entity_command.cpp`。
  - editor-app：无直接使用（放置经 `CreateMeshEntityCommand`）。F3 新加的 `AcquireSceneResources` 会用到。
  - tests：约 20 个文件（scene、rendering、editor_app、editor_documents、integration、benchmark、`tests/shared/rendering/preview_sample_scene.h`）。
- 文档：`docs/architecture/02-systems/05-scene-world.md`（约 156 行）、`docs/architecture/01-core/03l-render-assets.md`（约 35 行）。

### 固定设计

- 字段：删除 `materialRef`，新增 `std::vector<duct::resource::Ref<duct::resource::MaterialResource>> materials;`
  下标就是 `SubMesh::materialSlot`。
- 反射：`mesh_renderer.cpp` 删 `DUCT_PROPERTY(materialRef, ...)` 和 `DUCT_ASSET_REF_REFLECT(duct::resource::MaterialResource)`
  （单个材质 Ref 的特化只有这里用，删掉），加
  `DUCT_ASSET_REF_ARRAY_REFLECT(duct::resource::MaterialResource)`，并用
  `DUCT_VERSION(2)` 后接 `DUCT_PROPERTY(materials, "Materials")`，使 `schemaVersion == 2`。
  注意 `DUCT_VERSION` 会影响其后所有属性：`visible` 放在 `DUCT_VERSION(2)` **之前**注册（属性最终按 offset 排序，注册顺序不影响布局）。
  （layout `static_assert` 已在 F4a 删除。）
- `SceneRenderer::OnUpdate`：
  - 实体级：删掉“一次解析材质”的代码。`materials` 为空 → 硬错误，文案
    `"MeshRenderer has no materials; renderer requires one material per submesh slot"`，其余处理（计数、visibility）同原 null 分支。
  - 子网格级：`slot = subMesh.materialSlot`；`slot >= materials.size()` → 硬错误
    `"MeshRenderer has no material for submesh material slot"`；`materials[slot].IsNull()` → 同一文案的硬错误。
  - 解析、`Get`、四张贴图检查、`RenderQueueFromAlphaMode` 都对 `materials[slot]` 做，结果写进该子网格的
    `item.queue`、`item.materialAssetId`、`item.resolvedMaterial`。
  - 把“解析一个材质槽”写成 `OnUpdate` 里的一个局部 lambda，返回解析结果或写入 `extractError`；不新增类成员。
- `RenderSceneCandidate::materialRef`（`render_scene_frame.h`）：全仓只有 `render_scene_source.cpp` 一处赋值，没有读取者
  （已 `rg` 核实）。**删掉字段和赋值**，不改成 `materials`。
- 快照编解码（`scene_subtree_snapshot.cpp`）：`MeshRendererSnapshot::materialAssetId` 改为
  `std::vector<core::AssetId> materialAssetIds`，编码/解码对应修改，解码时每个 ref `InvalidateCache()`。
  `ComponentSnapshotRegistry::Register` 把快照按值存进类型擦除的 `Model<T>`，不要求 trivially copyable
  （含 `std::string` 的 `Name` 已在用），可以直接放 `std::vector`。
- `CreateMeshEntityCommand`（`engine/ui/editor_documents/`）：`CreateMeshEntityDesc::materialAssetId` →
  `std::vector<core::AssetId> materialAssetIds`，成员与访问器同步（`MaterialAssetIds()`）；`Create` 校验改为
  “列表非空且没有 null 元素”；`Apply` 写 `renderer.materials`。
- editor-app：`MeshPlacementRequest::materialId` → `materialIds`（`std::vector<core::AssetId>`）；
  `SceneEditCoordinator::PlaceBox` 传 `{kEditorBoxMaterialAssetId}`；`DomainSession::PlaceAsset` 暂时传
  `{assets.materialId}`（F4c 再改成多材质）。F3 的 `AcquireSceneResources` 改为遍历 `materials`。
- Inspector：不加新控件；`materials` 显示为只读 “Asset List” 行（F4a 已处理），与现在 `materialRef` 显示为只读 “Asset” 行对等。

### 允许修改的文件

上面“全仓 `materialRef` 使用处”列出的所有文件，加上 `editor-app/app/product/interaction/editor_scene_edit_coordinator.h/.cpp`、
`editor-app/app/product/editor_domain_session.cpp`、`editor-app/app/workbench/document/editor_document_controller.cpp`，
以及两篇 architecture 文档的对应行。不改 `docs/archive/`、`docs/adr/`、`docs/reference/modeling-editor/`。

### 执行者不可以

- 保留 `materialRef` 做兼容，或写“只有一个材质时退回 materialRef”。
- 在渲染器里对缺材质做回退（fallback 白材质之类）。
- 改导入器或 `SubMesh` 结构。

### 测试

- 所有使用 `materialRef` 的测试改成 `materials = {ref}` 或 `materials.push_back(...)`。
  测试名里带 `MaterialRef` 的改成描述新语义的名字（如 `SceneRenderer.MissingMaterialRefReturnsError` →
  `SceneRenderer.EmptyMaterialsReturnsError`；集成测试 `TestNullMaterialRefReturnsError` 同理）。
- 新增：

| 测试名 | 断言 |
|---|---|
| `SceneRenderer.EachSubmeshUsesItsSlotMaterial` | 两个子网格 slot 0/1，两个不同材质 → 两个 RenderItem 的 `materialAssetId` 分别对应 |
| `SceneRenderer.MaterialSlotOutOfRangeReturnsError` | 子网格 slot=1，`materials` 只有 1 个 → `OnUpdate` 返回错误 |
| `SceneRenderer.NullMaterialInSlotReturnsError` | `materials[0]` 为 null → 错误 |
| `MeshRendererSerialization.MaterialsRoundTrip` | 0/1/3 个材质往返；读回的 cachedHandle 为 null |
| `PersistentSchemaGate.MeshRendererSchemaVersionIsTwo` | 注册后 `schemaVersion == 2`，`materials` 属性 `type==Array`、`elementType==AssetId`（替换原 `MeshRendererResourceRefsValidateAsAssetIdOnly` 中对 materialRef 的断言） |
| `SceneSubtreeSnapshot`（现有 MeshRenderer 快照用例） | 改为多材质，恢复后顺序与值不变 |

- target（均已在 CMake 里核实）：
  - CPU：`duct_test_mesh_renderer_component`、`duct_test_mesh_renderer_serialization`、`duct_test_scene_serializer`、
    `duct_test_scene_subtree_snapshot`、`duct_test_persistent_schema_gate`、`duct_test_scene_renderer_unit`、
    `duct_test_scene_renderer_visibility`、`duct_test_render_residency_unit`、`duct_test_forward_pipeline`、
    `duct_test_render_runtime`、`duct_test_create_mesh_entity_command`、`duct_test_editor_box_placement`、
    `duct_test_editor_utility_pane_integration`、`duct_test_editor_scene_document_controller`。
  - GPU/integration（按 0.3 的 gpu 规则）：`duct_test_scene_renderer_integration`、`duct_test_scene_renderer_e2e`、
    `duct_test_textured_material_draw`、`duct_test_forward_transparency`、`duct_test_asset_to_frame_e2e`、
    `duct_test_gpu_real_model_e2e`、`duct_test_forward_real_model_golden`（D3D12 开启时还有 `duct_test_d3d12_real_model_e2e`）。
  - benchmark 只编译：`duct_bench_scene_capture`。最后 `duct_editor`。

### 残留检查

- `rg -n "materialRef|MaterialRef\b|materialAssetId_\b" engine editor-app tests docs/architecture`：
  只允许剩 `RenderItem::materialAssetId`（渲染项字段，不是组件字段）及其排序使用；其余为空。
- `rg -n "MeshRenderer materialRef is null"`：空。

---

## F4c 拖放放置支持多材质模型

### 问题

`ProjectAssets::PrepareMeshPlacement`（`editor-app/app/product/editor_asset_placement.cpp`）在子网格数 ≠ 1 时直接报错
“Scene placement supports one mesh submesh; this asset requires a multi-material scene binding”。
F4b 之后组件已经能表达多材质，这个限制是 F4 的真实产品消费者。

### 固定设计

- `MeshPlacementAssets::materialId` → `std::vector<core::AssetId> materialIds`（下标 = 材质槽）。
- 删除“子网格数必须为 1”的检查。
- `materialIds` 长度 = 所有子网格 `materialSlot` 的最大值 + 1。对每个槽：在 `manifest.assets` 里找
  `kind == Material && slot == 该槽` 的条目；找不到 → 返回现有错误 “Mesh material slot has no imported material identity”。
  没有任何子网格引用的中间槽也必须能找到材质，否则同样报错（不留 null）。
- 每个材质都执行现有的“加载材质 → `ValidateMaterial` → 校验并加载四张贴图 → `lease.Hold`”流程；
  这段代码提成匿名命名空间函数 `LoadPlacementMaterial(...)`，每个槽调一次；贴图遍历用 F3 第 1 步的 `TextureRefs()`。
- `DomainSession::PlaceAsset` 传 `assets.materialIds`。

### 允许修改的文件

- `editor-app/app/product/editor_asset_placement.cpp`、`editor_project_assets.h`、`editor_domain_session.cpp`
- `tests/unit/editor_app/test_editor_project_assets.cpp` 及其夹具

### 测试

| 测试名 | 断言 |
|---|---|
| 现有放置测试 | 单材质模型行为不变，`materials.size()==1` |
| `EditorProjectAssetsTest.PlacesMultiMaterialMeshWithOneMaterialPerSlot` | 两个子网格、两个材质的导入源 → 放置后 `materials.size()==2`，各自是 manifest 里对应槽的 AssetId；lease 持有两个材质 |
| `EditorProjectAssetsTest.PlacementRejectsMissingSlotMaterial` | manifest 缺某个槽的材质 → 返回错误，不创建实体 |

夹具（`tests/data/` 里没有 glTF，现有测试都在夹具里内联写源文件）：

- 在 `EditorProjectAssetsTest` 里加 `WriteTwoMaterialMeshSource()`，照 `WriteMeshSource()` 写
  `two_material.gltf` + `two_material.bin`：同一个 mesh 两个 primitive，共用 POSITION accessor 0 和 indices accessor 1，
  `material` 分别为 0 和 1，`"materials":[{"name":"First"},{"name":"Second"}]`。导入后先断言网格有 2 个子网格、
  `materialSlot` 为 0 和 1；导入结果不是这样就**停下报告**。
- `PlacementRejectsMissingSlotMaterial`：导入双材质源后，读出该网格的 manifest（路径
  `asset_importer::MakeManifestOutputPath(projectRoot / latestOutputPath)`），`ParseManifestFromJson` 解析、删掉
  `kind == Material && slot == 1` 的条目、`WriteManifestToJson` 写回，再放置。断言错误消息包含
  “Mesh material slot has no imported material identity”；若先被别的校验拦下（消息不同），**停下报告**。

- target：`duct_test_editor_utility_pane_integration`（`test_editor_project_assets.cpp` 编在这里）、
  `duct_test_editor_box_placement`，最后 `duct_editor`。

### 残留检查

- `rg -n "supports one mesh submesh|multi-material scene binding" editor-app`：空。

### 人工验收（写进“未验证”）

导入一个多材质 glTF 拖进场景，各部分材质正确；保存、重启后仍正确（依赖 F3）。

---

## F5 重导入后网格是否刷新（只复现、不改代码）

### 已知

- `ProjectAssets::Reimport`（`editor_project_assets.cpp` 约 548–559 行）→ `ImportSource`；
  同路径同类型挂载是幂等的，同路径再 `Load` 返回同一 handle；整条路径没有 `Registry::Unload`。
- GPU 常驻层 `RenderResidencyManager`（`engine/rendering/render_residency/render_residency_manager.h/.cpp`）
  的 `meshes_` 按 handle 缓存，命中就返回旧记录；公开 API 没有按 handle 失效的入口（`DestroyMeshRecord` 是私有的），
  只有内存压力 + 空闲帧才淘汰。
- 推测：重导入后视口继续显示旧网格。**这是推测，需要复现确认。**

### 要做的事

1. 写一个**临时**复现测试（放 `test_editor_project_assets.cpp`，target `duct_test_editor_utility_pane_integration`）；
   跑完把代码贴进交付，然后从工作区删掉，不保留：导入网格 → 取 `Handle` 和顶点数 → 改源文件使顶点数明显变化 →
   `Reimport` → 再次 `FindLoadedResourceRef`，比较 handle 与 CPU 侧顶点数。
2. 读代码回答：CPU 侧 `MeshResource` 会不会更新；GPU 侧 `RenderResidencyManager` 会不会重新上传；
   各自的调用链（函数名 + 文件）。
3. 能跑编辑器就人工试一次：导入 → 放进场景 → 改源 → 重导入 → 视口是否变化。

### 交付

- 实际观察到的行为（CPU / GPU 分开写），调用链，复现代码或步骤。
- **不改产品代码**，不提修复方案的实现；候选方向（常驻层按 handle 失效并延迟销毁 / 缓存键加资源 revision）
  由判断者选。

---

## F6 重导入后 CPU 资源与 GPU 常驻记录刷新

### 问题

改了源文件再重导入，视口和拖放都停在旧版本，只有重开项目才接纳新产物。三层各有一个断点：

1. **资产注册**：内容变化 → 产物进新目录 `.duct/artifacts/<新 cacheGuid>/`（AssetId 不变，旧文件保留）。
   `ProjectAssets::AdoptCatalog` 用 `MountAssetManifest` 挂载，预检遇到“同 id、不同路径”返回
   `AlreadyExists`，于是整组标 `ReloadRequired`，注册表继续指向旧路径；`PrepareMeshPlacement`
   因“注册路径 ≠ catalog 最新路径”拒绝放置（“reopen the project”）。
2. **CPU**：即使注册表换到新路径，`DocumentController::sceneResources_` 和
   `DomainSession::Impl::placementLease` 仍持有旧 handle；`FindLoadedResourceRef` 在 cachedHandle
   有效时直接返回它 → 继续渲染旧资源。
3. **GPU**：`render_residency::Manager` 按 CPU `Handle` 做键。新 handle 自然未命中、会重新上传；
   但旧记录只有 `ApplyMemoryPressure`（Warning 以上、闲置 ≥300 帧）才淘汰，Normal 下永远不删 → 泄漏到关闭。
   CPU 侧也没有“有资源被卸载”的可查计数，常驻层无从得知何时该清。

### 已核实的事实

- `AssetRegistry`（`engine/resource/asset_registry.h/.cpp`）：`RegisterAsset` 对已存在的 id 或 path 返回
  `AlreadyExists`；`Unregister(id)` 同时删 `pathIndex_`；没有换绑操作。`GetPath` 返回的 `string_view`
  在条目被修改/删除后失效。
- `MountAssetManifest`（`engine/resource/asset_manifest_mount.cpp`）：先对全部条目预检、再写注册表；
  `ManifestMountDesc{virtualRoot, allowIdempotent=true}`；结果 `ManifestMountedAsset::newlyRegistered`（bool）。
  `newlyRegistered` 字段的读写方：`asset_manifest_mount.cpp`、`editor_project_assets.cpp`（`AdoptCatalog`）、
  `tests/unit/resource/test_asset_manifest_mount.cpp`、`test_load_plan.cpp`、`test_resource_load_request.cpp`。
  `RegisterManifestAssets` 里同名的是局部计数变量，不是这个字段。
- `ProjectAssets::Poll` 发布新 snapshot（`revision = ++revision_`）后调 `AdoptCatalog`；`DomainSession::BeginFrame`
  先 `projectAssets.Poll()`（错误只记日志），再 `SyncBindingFromActiveDocument`。产品里 Poll 只从这里调用。
- `Reimport` 只接受 `.gltf/.glb`；产物只有 mesh/material/texture，没有 environment。
- `ResourceLease`（`editor-app/app/product/editor_resource_lease.h/.cpp`）：`Entry` 是三种 `Handle` 的 variant，
  不记 AssetId；`Hold` ×3、`Adopt`、`Release`。使用方：`CollectSceneResources`（`editor_document_controller.cpp`）、
  `LoadPlacementMaterial` 与 `PrepareMeshPlacement`（`editor_asset_placement.cpp`）。
- `Registry::Unload`（`engine/resource/resource_registry.h`）引用计数归零时销毁对象、`++generation`、槽位进 free list；
  所以旧 handle 失效后 `IsValid` 返回 false，`FindLoadedResourceRef` 走路径重新解析。
  `Registry` 的移动构造/赋值在 `resource_registry.cpp` 里逐个成员搬运。
- `render_residency::Manager`：`meshes_`（键 mesh handle）、`textures_`（键 `{texture handle, policy}`）、
  `materials_`（键 `{material handle, 四个常驻 TextureHandle}`）、`explicitTextures_`/`explicitMaterials_`（按字符串键，
  fallback，不受本项影响）、`environments_`。私有 `Destroy*Record` 走 `RetireOrFatal` 延迟销毁。
  `ApplyMemoryPressure` 的“先材质、后贴图、材质引用中的贴图不删”顺序可照抄。
  `duct_render_residency` 已 PUBLIC 链接 `duct_resource`。
- `PipelineInstance::BeginFrame`（`forward_render_pipeline.cpp`）在帧开头调 `ApplyMemoryPressure`；此时没有进行中的
  upload transaction。`device_.resourceRegistry` 在创建时已校验非空。
- `ReloadRequired` 的读写方（产品）：`ProjectAssetSnapshot::reloadRequired`（`editor_project_assets.h`）、
  `AdoptCatalog`、`editor_product_surface.cpp`（传给 `FromCatalog`）、`editor_asset_browser_projector.h/.cpp`
  （`FromCatalog` 参数、`appendState("ReloadRequired")`、拖拽 payload 条件）、`editor_asset_placement.cpp` 两处文案。

### 固定设计

**1. CPU 注册表的卸载计数（`engine/resource/resource_registry.h/.cpp`）**

- 新增私有 `std::uint64_t unloadedCount_ = 0;`，在 `Unload` 引用计数归零、销毁对象的分支里 `++`。
- 新增公开 `[[nodiscard]] auto GetUnloadedCount() const noexcept -> std::uint64_t;`，注释一行：
  “Lifetime count of resources destroyed by Unload; consumers compare it to skip work when nothing was unloaded.”
- 移动构造/赋值搬运该成员，源对象置 0（与 `loadedCount_` 同样处理）。

**2. 挂载支持换绑（`engine/resource/asset_manifest.h`、`asset_manifest_mount.cpp`）**

- `ManifestMountDesc` 末尾加 `bool rebindChangedPaths = false;`。
- `ManifestMountedAsset::newlyRegistered` 删除，换成
  `enum class ManifestMountAction : std::uint8_t { Registered, AlreadyPresent, Rebound };` 字段 `action`。
  `ManifestMountResult` 加 `std::size_t reboundCount = 0;`。
- 预检（只在这里决定，不改注册表）：已注册的 id
  - 路径、类型都相同 → 维持现有 `allowIdempotent` 规则（`AlreadyPresent` 或报错）。
  - 类型不同 → 维持现有错误。
  - 类型相同、路径不同：`rebindChangedPaths == false` → 维持现有错误；`true` → 新路径若已被**另一个** id 占用则返回
    `AlreadyExists "VFS path is already registered for a different AssetId"`，否则计划 `Rebound`。
- 写入阶段：先对所有 `Rebound` 条目 `Unregister`，再按顺序 `RegisterAsset` 所有 `Registered`/`Rebound` 条目。
- `RegisterManifestAssets` 行为不改，只把同名局部计数 `newlyRegistered` 改名为 `registeredCount`
  （含 `++` 与 `return` 两处），让残留检查能清空。

**3. 编辑器接纳换绑（`editor_project_assets.h/.cpp`、`editor_asset_placement.cpp`）**

- `ProjectAssetSnapshot::reloadRequired` 删除，新增 `std::vector<core::AssetId> reboundAssets;`（本 revision 换绑的 id）。
- `AdoptCatalog` 挂载参数改为 `{virtualRoot_, true, true}`；成功时 `Registered` → `registeredAssets_`，
  `Rebound` → `snapshot.reboundAssets`（它已在 `registeredAssets_` 里，`Close` 照常注销）。
  失败分支只保留 `"Runtime registration failed: " + msg` 诊断，删掉 `bound` 判断和 `ReloadRequired` 前缀。
- `PrepareMeshPlacement` 两处路径比对保留（现在是不变量检查），文案改为
  `"Asset runtime registration does not match the catalog"` 和
  `"Asset dependency runtime registration does not match the catalog"`。
- Browser 投影：`AssetBrowserCatalog::FromCatalog` 删掉 `reloadRequired` 参数（签名变为
  `(catalog, projectId = {}, sessionEpoch = 0)`），删除 `appendState("ReloadRequired")` 和拖拽条件里的那一项；
  `editor_product_surface.cpp` 调用同步。

**4. `ResourceLease` 记 AssetId 并能换代（`editor_resource_lease.h/.cpp`）**

- `Hold` 三个重载改为 `Hold(core::AssetId assetId, Handle<T> handle)`；内部 `Entry` 变成
  `struct Entry { core::AssetId assetId; std::variant<...> handle; };`。去重规则仍按 handle。
- 新增 `void ReloadAssets(std::span<const core::AssetId> assetIds, const resource::AssetRegistry& assets) noexcept;`：
  对 `assetId` 在列表里的每个条目，按条目类型 `LoadResourceNow<T>(*resources_, assets, LoadRequest::For<T>(assetId))`；
  成功 → 条目换成新 handle，再 `Unload` 旧 handle；失败 → `DUCT_LOG_ERROR_OBJECT`（上下文
  `"Leased resource was not reloaded"`），保留旧 handle。若新 handle 已被本 lease 其他条目持有，按 `Hold` 的去重规则
  立即 `Unload` 多余引用。**先持有新的、再释放旧的。**
- 调用方同步：`CollectSceneResources` 的模板 lambda 已有 `ref.assetId`；`editor_asset_placement.cpp` 三处传对应 id
  （mesh 用 `payload.assetId`，材质用 `materialId`，贴图用 `map`）。

**5. 会话在帧边界刷新（`editor_domain_session.cpp`）**

- `DomainSession::Impl` 加 `std::uint64_t adoptedAssetRevision = 0;`。
- `BeginFrame` 在 `projectAssets.Poll()` 之后、`SyncBindingFromActiveDocument` 之前：
  取 `projectAssets.Snapshot()`；非空、`revision != adoptedAssetRevision` 时记下 revision，若 `reboundAssets` 非空：
  1. `impl_->placementLease.ReloadAssets(snapshot->reboundAssets, *impl_->assets);`
  2. `impl_->documentController.AcquireSceneResources(sceneWorld);`（整份重收，覆盖新材质引用的新贴图）
  3. `DUCT_LOG_INFO` 一行：换绑数量、revision。
- 写成 `BeginFrame` 里的内联代码块，不新增函数（只有一个调用点）。
- 旧 handle 在两份 lease 都释放后归零 → `generation` 变化 → 渲染/拾取的 cachedHandle 自动失效，按新路径解析。

**6. GPU 常驻层清理已卸载资源的记录（`render_residency_manager.h/.cpp`）**

- `render::ResidencyMetrics::Counters`（`engine/rendering/render_core/residency_metrics.h`）加
  `std::uint64_t unloadedResourceReleases = 0;`，表示因 CPU 资源已卸载而释放的记录累计数。
- `Manager` 加私有 `std::uint64_t observedUnloadedCount_ = 0;`，加公开
  `[[nodiscard]] auto ReleaseUnloadedResources(const resource::Registry& resources) -> std::uint32_t;`
  （头文件 include `engine/resource/resource_registry.h`）：
  1. `AbandonGenerationIfDeviceLost()`；`!DeviceAvailable()` 或有进行中的 upload transaction → 返回 0，**不更新**观察值。
  2. `resources.GetUnloadedCount() == observedUnloadedCount_` → 返回 0（常见路径，不扫描）。
  3. 否则记下新值并扫描：
     - 收集 `textures_` 中 `!resources.IsValid(record.resourceHandle)` 的记录的 `TextureHandle`（失效贴图集合）。
     - 删除 `materials_` 中 CPU handle 失效、**或**四个贴图 handle 任一在失效集合里的记录（`DestroyMaterialRecord`）。
     - 删除 `meshes_` 中 CPU handle 失效的记录。
     - 删除失效贴图集合里的 `textures_` 记录。
     - `environments_`、`explicit*`、inert 环境**不动**（环境由 `RenderSceneSource` 管、重导入不产出；fallback 无 CPU handle）。
  4. 每删一条 `++metrics_.cumulative.unloadedResourceReleases`；有删除时 `RecomputeMetrics()` 并 `DUCT_LOG_INFO`
     记数量；返回删除条数。
  - 删除与 `ApplyMemoryPressure` 一样用 `(this->*destroy)(record)` + `map.erase(it)`；把“按条件删除一张表”写成一个
    局部泛型 lambda，三张表共用，不写三个循环。
- `PipelineInstance::BeginFrame`：在 `ApplyMemoryPressure` **之前**加
  `(void)residency_->ReleaseUnloadedResources(*device_.resourceRegistry);`。
- 头文件对该函数写两行注释：帧边界、owner 线程调用；靠 `Registry::GetUnloadedCount()` 跳过无卸载的帧。

**7. 文档（ReloadRequired 概念整体退场）**

- `docs/adr/0004-asset-publication-and-render-resolution-boundaries.md` §7：删掉“显示 `ReloadRequired`…第一版不要求实现
  无缝热更新”，改为：“重导入发布后，owner 线程在 domain BeginFrame 换绑 AssetId 到新产物路径，编辑器持有的引用换代，
  旧 CPU 资源归零卸载，GPU 常驻层在下一帧边界释放对应记录。worker 仍不修改 ResourceRegistry。”并在该节末尾加
  “2026-09-29 修订：见 editor-foundation-plan F6。”
- `docs/architecture/05-infrastructure/editor-app.md`：“重导入保留旧绑定并显示 ReloadRequired，重开项目接纳最新产物”
  改为“重导入在下一帧换绑并刷新场景与放置引用”；删掉“ReloadRequired 是 snapshot 运行时状态…”半句。
- `docs/architecture/IMPLEMENTATION_STATUS.md`：同一处说法同步。
- `docs/architecture/02-systems/06-resource.md` 引用合同段落：补一句 `ResourceLease` 记 AssetId、`ReloadAssets` 先持新后放旧，
  `DomainSession::BeginFrame` 在有换绑的 revision 刷新两份 lease；补一句 `Registry::GetUnloadedCount()` 的用途。
- `docs/architecture/02-systems/06d-runtime-resource-resolution.md`：`MountAssetManifest()` 那行补“`rebindChangedPaths`
  允许同 id 同类型换路径”。
- `docs/architecture/01-core/03l-render-assets.md`：`ApplyMemoryPressure` 条目后加一条 `ReleaseUnloadedResources` 的说明
  （触发条件、删除顺序、不碰环境与 fallback、计数 `unloadedResourceReleases`）。
- `docs/reference/rendering/asset-rendering-review.md` A7 行、`docs/plans/asset-browser-architecture-correction-plan.md`
  （§2 表格那行与 C-3）、`docs/reference/rendering/duct-asset-browser-architecture.svg` 三处文字：改成换绑语义。
- `docs/plans/asset-browser-product-closure-plan.md` 是历史合同：**不改正文**，只在顶部 Status 下加一行
  “ReloadRequired 已由 editor-foundation-plan F6 的重导入换绑取代。”

### 允许修改的文件

- `engine/resource/resource_registry.h/.cpp`、`asset_manifest.h`、`asset_manifest_mount.cpp`
- `engine/rendering/render_core/residency_metrics.h`、`engine/rendering/render_residency/render_residency_manager.h/.cpp`、
  `engine/rendering/pipelines/forward/forward_render_pipeline.cpp`
- `editor-app/app/product/editor_resource_lease.h/.cpp`、`editor_project_assets.h/.cpp`、`editor_asset_placement.cpp`、
  `editor_domain_session.cpp`、`editor_product_surface.cpp`、`projection/editor_asset_browser_projector.h/.cpp`
- `editor-app/app/workbench/document/editor_document_controller.cpp`（只改 `Hold` 调用）
- 测试：`tests/unit/resource/test_resource_registry.cpp`、`test_asset_manifest_mount.cpp`、`test_load_plan.cpp`、
  `test_resource_load_request.cpp`、`tests/unit/rendering/test_render_residency.cpp`、`test_forward_pipeline.cpp`、
  `tests/unit/editor_app/test_editor_project_assets.cpp`，以及因 `newlyRegistered` / `FromCatalog` / `Hold` 签名变化
  编译失败的其他测试（只做机械同步）
- 上面第 7 条列出的文档

### 执行者不可以

- 在渲染路径加 `Load`，或让渲染器检查资源 revision。
- 为此新增 Manager/Service/观察者接口或回调；刷新只在 `DomainSession::BeginFrame` 一处发生。
- 保留 `ReloadRequired` 作为别名、隐藏状态或测试名。
- 在 `ReleaseUnloadedResources` 里立即销毁 GPU 对象（必须走现有 `Destroy*Record` 延迟 retire）。
- 删除旧产物文件或改导入器的产物路径规则。
- 改 `ApplyMemoryPressure` 的策略。

### 停止条件（本项特有）

- 内容变化后重导入，产物路径**没有**变化（说明第 1 层判断不成立）。
- 同一产物路径在一次重导入里被两个 AssetId 交换（预检会报错，说明导入器身份映射有问题）。
- `DestroyMaterialRecord` 或 `DestroyTextureRecord` 会连带销毁 explicit/fallback 记录。
- `Registry` 除 `Unload` 外还有销毁已发出 handle 的路径。已核实：`freeList_.push_back` 另一处是 `Load` 失败时的
  `rollbackLoadingSlot`，该槽从未发出 handle，**不计数**；再出现第三处就停下报告。

### 测试

| 测试名（文件） | 做法 | 断言 |
|---|---|---|
| `ResourceRegistry.UnloadedCountAdvancesOnlyOnLastRelease`（`test_resource_registry.cpp`） | `RegisterLoaded` 一个 mesh，再 `Load` 同路径一次；`Unload` 两次 | 第一次后计数不变；第二次后 +1；移动构造后新对象计数相同、源为 0 |
| `AssetManifestMount.RebindReplacesChangedPathForSameIdentity` | 挂载 manifest A；同 id 改路径的 manifest B 用 `rebindChangedPaths=true` 挂载 | Ok；`action==Rebound`、`reboundCount==全部条目数`；`GetPath` 是新路径；旧路径 `GetAssetIdForPath` 返回 `AssetNotFound` |
| `AssetManifestMount.RebindRejectsTypeChange` | 同 id 换类型 + 换路径，允许换绑 | Err；注册表不变 |
| `AssetManifestMount.RebindRejectsPathOwnedByAnotherAsset` | 新路径已被别的 id 注册 | Err；注册表不变 |
| 现有 `ConflictDifferentPath` | 不开换绑 | 仍 Err（默认值不变） |
| 现有 `ResultContainsMountedAssetSummary` 等 | `newlyRegistered` 断言改为 `action` | 语义不变 |
| `RenderResidencyManager.ReleaseUnloadedResourcesDropsRecordsOfUnloadedHandles`（`test_render_residency.cpp`） | 本地 `io::VFS` + `resource::Registry`；`RegisterLoaded` 两个 mesh；两者上传；`Unload` 其一；调用 | 返回 1；`GetMesh(卸载的)==nullptr`，另一个仍在；其 vertex/index buffer 在 `Shutdown` 前后按现有测试方式确认已 retire；`Metrics().cumulative.unloadedResourceReleases==1` |
| `RenderResidencyManager.ReleaseUnloadedResourcesSkipsWhenNothingWasUnloaded` | 上传后直接调两次 | 都返回 0；记录数不变 |
| `RenderResidencyManager.ReleaseUnloadedResourcesDropsMaterialsUsingUnloadedTexture` | 贴图 + 引用它的材质都上传；只 `Unload` 贴图 CPU 资源 | 材质记录与贴图记录都删掉；fallback explicit 贴图仍在 |
| `ForwardRenderPipeline.BeginFrameReleasesResidencyOfUnloadedMesh`（`test_forward_pipeline.cpp`） | 照 `BeginFrameAdvancesResidencyFrameClock`；第一帧后用 `resources.FindLoaded<MeshResource>(preview mesh 路径)` 取 handle，`Unload` 到归零；第二次 `BeginFrame` | `meshCount` 减 1；`unloadedResourceReleases>=1` |
| 改写 `MeshPlacementValidatesSessionSourceAndRuntimeGeneration` → 改名 `MeshPlacementFollowsContentReimportWithoutReopen` | 原步骤；内容变化 + `Reimport` + `Complete()` 后 | `registry.GetPath(id)` ≠ `boundPath`；`Snapshot()->reboundAssets` 含 id；同一 payload 的 `PrepareMeshPlacement` **成功**；其余（epoch/项目错配、重开、源文件改坏）断言保留 |
| 改 `UnchangedReimportRetainsBindingsAcrossReopen` | 删 `reloadRequired` 与 “ReloadRequired” 状态断言 | `reboundAssets.empty()`；路径不变 |
| `EditorProjectAssetsTest.ContentReimportRefreshesSceneAndPlacementResources` | 仿 `PlacedMeshUndoRedoSave…` 建 `DomainSession`，放置网格；记下渲染器 `meshRef` 解析出的 handle、顶点数（3）、`GetUnloadedCount()`；`EndFrame`。把 `mesh.gltf/.bin` 改写为 4 顶点 6 索引（POSITION count 4 = 48 字节，indices u32 count 6 = 24 字节，buffer 72 字节）；`ProjectAssets().Reimport(id)`；`jobs.PumpMainThreadJobs()`；`BeginFrame` | 旧 handle `IsValid==false`；重新 `FindLoadedResourceRef` 得到新 handle，顶点数 4；材质 handle 也换了；`GetUnloadedCount()` 增加；再放置一次成功 |

- target（均已在 CMake 里核实）：`duct_test_resource_registry`、`duct_test_asset_manifest_mount`、`duct_test_load_plan`、
  `duct_test_resource_load_request`、`duct_test_render_residency_unit`、`duct_test_forward_pipeline`、
  `duct_test_render_runtime`、`duct_test_editor_utility_pane_integration`、`duct_test_editor_scene_document_controller`、
  `duct_test_editor_box_placement`；`duct_test_asset_to_frame_e2e`、`duct_test_gpu_real_model_e2e` 至少编译
  （按 0.3 的 gpu 规则）；最后 `duct_editor`。

### 残留检查

- `rg -n "reloadRequired|ReloadRequired|requires project reload|reopen the project|newlyRegistered" engine editor-app tests tools docs -g "!docs/archive/**" -g "!docs/plans/editor-foundation-plan.md" -g "!docs/plans/asset-browser-product-closure-plan.md"`：空。
- `rg -n "ReleaseUnloadedResources" engine`：定义 + `forward_render_pipeline.cpp` 一处调用。
- `rg -n "GetUnloadedCount" engine editor-app`：定义 + `render_residency_manager.cpp`。

### 人工验收（写进“未验证”）

导入 glTF 拖进场景 → 改源文件（改形状和贴图）→ Browser 里 Reimport → 不重开项目，视口在下一帧显示新形状和新贴图；
再拖一次也是新版本；保存、重启后仍是新版本。
