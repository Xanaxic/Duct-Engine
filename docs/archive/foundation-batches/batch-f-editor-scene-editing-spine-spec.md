# batch-f — Editor Scene Editing Spine（可执行 spec）

> 承接 `archive/foundation-batches/batch-b-editor-writeback-and-scene-save-spec.md` 与
> `archive/foundation-batches/batch-e-project-manifest-seam-spec.md`。
> 目标：在做 Gizmo / Asset Browser / 渲染特效之前，先立起编辑器所有后续功能的承重层
> ——**真实场景文档生命周期 + 命令/Undo 栈**。
>
> 本文覆盖五个子阶段 E1–E5；其中 **E1、E2 为可执行细节**，E3–E5 仅锁定顺序与契约，
> 待 E2 落地后再各自展开为执行步骤。完成或废弃后整体移入 `archive/`。

## 0. 为什么是这条线（而不是先做 Gizmo / 特效）

Inspector 现在直接写 ECS、selection 是单选 runtime handle、editor 没有 open-load 生命周期，
也没有命令/Undo 事务层。Gizmo、Hierarchy 编辑、Asset Browser 全都要在"编辑事务"之上才稳。
先立 spine，后面所有编辑入口走同一套命令路径；否则每个功能各自直写 ECS，Undo 永远补不齐。

## 1. 落地前的事实校准（与初版设想的两处偏差）

**事实 A — Project/.ductproj seam 已落地，不是设计稿。**
`.ductproj` 解析、`Project` 结构、`/project` VFS 挂载（priority 100）、`EngineContext.project`、
`ApplicationDesc.projectPath`、editor `--project`、defaultScene **保存**路径解析，全部已实现
（`engine/core/config/project_config.{h,cpp}`、`engine/application/application.cpp:241`、
`editor-app/app/editor_project_paths.cpp`）。
→ 因此 E1 不需要再做 VFS 挂载 / save 路径接线，只需补**加载**侧的不对称缺口。

**事实 B — bootstrap 在 `Create()` 时触发，不是首帧 Tick。**
`RegisterPreviewScene` 在 `engine/application/scene_preview_render_path.cpp:933` 的 `Create()` 内调用。
→ "关闭自动 bootstrap" 的开关**必须是 Create 期参数**，不能在 Tick 里拦。

**事实 C（关键约束）— Scene v4 不序列化 CameraComponent，且 serializer 当前只接受纯 scene World。**
`SceneSerializer` 只存 `Transform / MeshRenderer / DirectionalLight` + 元数据（name/tag/parent）。
当前预览路径默认由 `CameraSystem` 从 `CameraComponent + LocalToWorld` 产出
`scene::SceneCameraView`，`RenderCameraSystem` 再消费这个 view。
同时当前 `Save()` 按 `ForEachEntityWith<const Transform>` 枚举；有 `Transform` 但无 `SceneId`
会硬失败（`Entity missing SceneId during save; create entities through SceneWorld`），不是自动跳过。
当前 `Load()` 也要求底层 `World::GetEntityCount() == 0`，非空 world 直接失败。
→ 若把编辑器相机当**场景实体**建出来，存盘丢 `CameraComponent`，重新加载后 viewport 黑屏；
若把 raw ECS camera entity 塞进同一个 World，Save/Load 又会撞 serializer 守卫。正确解法不是
放宽 serializer，而是让 editor preview path 接受 editor-owned `SceneCameraView` 输入。见 §2 决策。

## 2. 已锁定的设计决策

**D1 — 编辑器相机从 E1 起就不进入 scene World。**
长期合同：编辑器相机是 editor runtime state，不是 scene 数据；不写入 Scene v4，不出现在
Hierarchy，不参与 `SceneEntityId` 身份系统，也不通过 serializer 逃生口跳过。
**否决**"扩 serializer 支持 Camera / 相机作场景实体 / 给 raw editor entity 加 NonSerialized tag"
的替代方案：它们都会把 editor-only 生命周期混进 persistent scene World，削弱现有 Save/Load 守卫。

E1 正式合同：`ScenePreviewRenderPath` 增加明确的相机输入模式：

- `ScenePreviewCameraSource::EcsWorldCamera`：runtime `"scene"` 模式默认路径，保留现有
  `CameraSystem -> SceneCameraView -> RenderCameraSystem` 数据流与 sample bootstrap。
- `ScenePreviewCameraSource::ExternalSceneCameraView`：editor viewport 路径。`ScenePreviewRenderPath`
  不要求、不调度 `context.cameraSystem`；editor app 每帧从自己的 `EditorViewportCameraState`
  计算 `scene::SceneCameraView`，通过 `SetExternalCameraView()` 写给 preview path，再由现有
  `RenderCameraSystem` 消费。

Serializer 的当前硬守卫保持不动：`Save()` 继续拒绝未走 `SceneWorld` 的 raw `Transform`；
`Load()` 继续要求空 world。editor 打开/保存的 world 因此只包含 persistent scene entities。

**D2 — "scene binding" 只做轻量生命周期持有者，明确不做独立可编辑模型。**
"当前打开的场景 = 文件路径 + dirty 状态 + 绑定的 live SceneWorld"。编辑继续直接打在
`SceneWorld` 上，命令栈操作的就是这个 live world。**不做**与 ECS World 分离的 retained
authoring model（commit/diff 双表示）——那是 prefab override / 多场景 / save-delta 才需要的
Phase-2 之后的东西，现在做只会在双表示同步上耗时且零收益。

**D3 — 命令一律按 `SceneEntityId` 寻址实体，绝不长期持有 `EntityHandle`。**
理由：delete→undo 会重建实体、拿到全新 `EntityHandle` 但同一 `SceneEntityId`。
`SceneWorld` 已备好 `CreateEntityWithId` + `FindBySceneId` 正是为此。

**D4 — dirty 状态由 scene binding + 命令栈 save-point 推导，退役 panel 散设的 latch。**
`dirty = binding.requiresInitialSave || (栈游标 != savePoint 游标)`。undo 回到存档点自动变
not-dirty；缺失 defaultScene 自动生成的最小场景是打开文件后的 baseline，不是可 undo 的用户命令，
但在首次 Save 前 `requiresInitialSave=true`。
现有 `wroteThisFrame → LatchSceneDirty`（`editor_render_path.cpp:367,372`）退役。

**D5 — selection 上提到 `editor_framework`，与命令栈合成 `EditContext`。**
现 `EditorSelection` 在 `editor_panels/hierarchy_panel.h`。上提后 panels 只"读 selection + 发命令"。
selection 暂仍单选 `EntityHandle`（接口留多选余地，多选押后到 E3 之后）。

## 3. 模块边界（不可越界）

| 放哪 | 模块 | 层 | 装什么 |
|------|------|----|--------|
| `engine/ui/editor_framework/` | `duct_editor_framework` | L10 | `EditContext`、`EditorCommandStack`、`IEditorCommand`、`SetTrivialReflectedPropertyCommand`、上提后的 `EditorSelection` |
| `engine/ui/editor_panels/` | `duct_editor_panels` | L11 | Hierarchy / Inspector 改为经 `EditContext` 发命令 |
| `editor-app/app/` | `duct_editor_app` | L12 | `EditorSceneBinding`、editor viewport camera state、project/binding 接线、菜单/快捷键 |

约束：`editor_framework`/`editor_panels` **不得**依赖 `duct_application`（CMake 已强制）；命令栈因此
放 framework（它已依赖 `duct_scene`/`duct_ecs`），不能放 app（太高）也不能放 panels（太低）。

## 4. E1 — Editor Scene Binding v0（可执行）

目标：关掉 editor 路径的 sample bootstrap；有 project 时启动加载 `.ductproj` 的 defaultScene，文件缺失则建最小场景并标 dirty；
无 project 时进入真·空场景（0 实体、loadedFromDisk=false、requiresInitialSave=false、dirty=false、无保存目标）；
编辑器相机由 editor app 持有并以 `SceneCameraView` 形式喂给 preview path，scene World 只包含
persistent scene entities。

**E1.1 — `scene_preview_render_path.{h,cpp}`：新增正式 Create options 与外部相机输入。**
- 用 options struct 取代继续追加 bool 参数；更新 `application.cpp:110`、`editor_render_path.cpp:264`
  与 `tests/integration/rendering/test_scene_renderer.cpp:362` 等调用点。
```cpp
enum class ScenePreviewCameraSource {
    EcsWorldCamera,
    ExternalSceneCameraView,
};

struct ScenePreviewCreateOptions {
    SceneViewportOutput output = SceneViewportOutput::Swapchain;
    bool bootstrapSampleScene = true;
    ScenePreviewCameraSource cameraSource = ScenePreviewCameraSource::EcsWorldCamera;
};

static auto Create(EngineContext& context,
                   const std::string& shaderDir,
                   ScenePreviewCreateOptions options = {})
    -> Result<std::unique_ptr<ScenePreviewRenderPath>>;

auto SetExternalCameraView(const scene::SceneCameraView& view) -> Result<void>;
```
- `bootstrapSampleScene=false` 时跳过 `RegisterPreviewScene`（当前 `cpp:933`）。
- `cameraSource == EcsWorldCamera`：维持现状，要求 `context.cameraSystem`，调度 `CameraSystem`
  与 `RenderCameraSystem`。
- `cameraSource == ExternalSceneCameraView`：
  - 不要求 `context.cameraSystem`，不把 `CameraSystem` 注册进 preview scheduler；
  - scheduler 仍注册 `ComputeWorldTransforms`、`RenderCameraSystem`、`RenderLightingSystem`，但只保留
    `RenderCameraSystem -> RenderLightingSystem` 的显式依赖；
  - `SetExternalCameraView()` 是**每帧输入**，不是持久 fallback；`Impl` 持有
    `std::optional<scene::SceneCameraView> pendingExternalCameraView` 与本帧是否已提交的状态；
  - `SetExternalCameraView()` 仅在该模式有效，其他模式返回 `InvalidData`；
  - `Tick()` 在 scheduler 执行前把本帧提交的 `SceneCameraView` 写入 world singleton，使
    `RenderCameraSystem` 继续沿用现有输入合同；写入后清掉 pending 状态，下一帧必须重新提交；
  - viewport 未就绪时，editor app 也必须在 `Tick()` 前显式提交
    `scene::SceneCameraView{}`（`hasActiveCamera=false`），表示"本帧没有活动相机"；
  - external 模式下如果某帧未调用 `SetExternalCameraView()` 就进入 `Tick()`，这是接线 bug：
    debug build 断言或至少一次性 warning；随后仍写入 `hasActiveCamera=false` 的
    `SceneCameraView`，避免落到 `RenderCameraSystem` 当前"缺 singleton → identity view"的隐式兜底。

**E1.2 — 新增 `editor-app/app/editor_viewport_camera.{h,cpp}`：editor-owned camera state。**
```cpp
struct EditorViewportCameraState {
    math::float3 position{0.0F, 2.0F, -6.0F};
    float yawRadians = 0.0F;
    float pitchRadians = 0.0F;
    float verticalFovRadians = math::DegreesToRadians(60.0F);
    float nearPlane = 0.1F;
    float farPlane = 1000.0F;
};

auto BuildEditorSceneCameraView(const EditorViewportCameraState& camera,
                                std::uint32_t viewportWidth,
                                std::uint32_t viewportHeight)
    -> Result<scene::SceneCameraView>;
```
- 只计算 view/proj 与 camera metadata，不创建 ECS entity，不依赖 `CameraComponent`。
- 用现有 `math::float4x4::TryLookAt` 与 `TryPerspective` 构造矩阵；任一失败都返回 `Err`，不写默认
  camera view 冒充成功。成功时填充 `hasActiveCamera=true`、`viewMatrix`、`projectionMatrix`、
  `viewProjectionMatrix`、`cameraPosition`。
- 视口尺寸为 0 时返回 `InvalidData`；调用方只在有有效尺寸时调用该函数。
- editor app 用 `std::optional<EditorViewportSize>`（或等价显式状态）缓存上一次有效尺寸。
  第一次有效尺寸到来前，不使用任何默认宽高比；直接提交 `hasActiveCamera=false` 的
  `SceneCameraView`。后续短暂 0 尺寸只允许复用已经观测到的真实尺寸，不引入任何固定默认尺寸
  或 magic constant。
- 后续 E4 的 orbit/fly controls 只修改这个 state，再复用同一个 `BuildEditorSceneCameraView()`。

**E1.3 — 新增 `editor-app/app/editor_scene_binding.{h,cpp}`（生命周期持有者，D2）。**
```cpp
struct EditorSceneBinding {
    std::filesystem::path scenePath;  // 解析后的 /project/<defaultScene> 物理路径
    bool loadedFromDisk = false;      // false = 新建最小场景，未落盘
    bool requiresInitialSave = false; // defaultScene 缺失时为 true，首次 Save 成功后清掉
};
// SceneWorld 归 Application；binding 只记元信息，不持有 world。

auto OpenProjectDefaultScene(app::EngineContext& engine,
                             const scene::SceneSerializer& serializer,
                             EditorSceneBinding& binding) -> Result<void>;
//  解析 defaultScene 物理路径 →
//    存在: vfs.ReadBinary + serializer.Load(*engine.sceneWorld, bytes);
//          loadedFromDisk=true, requiresInitialSave=false
//    缺失: BuildMinimalScene(*engine.sceneWorld);
//          loadedFromDisk=false, requiresInitialSave=true

auto BuildMinimalScene(scene::SceneWorld&) -> Result<void>;
//  SceneWorld::CreateEntity() 建 root（SetName "Root"）+ 一个 DirectionalLight 实体
//  （raw World::AddComponent<DirectionalLight>，会被序列化）。不建相机实体（D1）。
```
- `BuildMinimalScene()` 是打开缺失 scene 文件后的 baseline，不入 undo 栈。
- 如果目标文件存在但 `serializer.Load()` 失败，不得 fallback 到最小场景；必须返回原错误。
- `OpenProjectDefaultScene()` 的前置条件保持硬：`engine.project == nullptr` 或缺少 VFS/SceneWorld 时返回
  `Err`。no-project 行为在调用方分支处理，不在该函数里放软前置条件。
- no-project 启动是预先声明的 editor 空场景模式，不是打开 project 失败后的替代路径；不得调用
  `OpenProjectDefaultScene()`、不得调用 `BuildMinimalScene()`、不得开启 sample bootstrap。

**E1.4 — `editor_render_path.cpp`：接线（在 `Create()` 内）。**
- `ScenePreviewRenderPath::Create(context, shaderDir, {.output = SceneViewportOutput::ViewportTexture,
  .bootstrapSampleScene = false,
  .cameraSource = ScenePreviewCameraSource::ExternalSceneCameraView})`。
- 在任何 editor camera view 写入前按 project 状态分支：
  - 有 project：调 `OpenProjectDefaultScene(context, *impl->sceneSerializer, impl->binding)`；world 仍为空，
    满足当前 `SceneSerializer::Load()` 守卫。
  - 无 project：不调 `OpenProjectDefaultScene()`；保持 world 真·空场景，`binding.loadedFromDisk=false`、
    `binding.requiresInitialSave=false`、dirty=false。Save 菜单 disabled；如果绕过 UI 调 Save，仍沿现有
    no-project 路径返回显式 `Err`。
- `Impl` 增加 `EditorSceneBinding binding;`、`EditorViewportCameraState viewportCamera;` 与
  `std::optional<EditorViewportSize> lastValidCameraSize;`（初值为空）。
- 每帧在 scene preview `Tick()` 前：
  - panel 尺寸有效：更新 `lastValidCameraSize`，调用 `BuildEditorSceneCameraView()`，再调用
    `scene->SetExternalCameraView(activeView)`；
  - panel 尺寸无效但已有 `lastValidCameraSize`：复用上一次真实尺寸构造并提交 active view；
  - panel 尺寸无效且尚无缓存：调用 `scene->SetExternalCameraView(scene::SceneCameraView{})`，
    本帧明确无活动相机，不用默认尺寸、不创建 camera entity。
- dirty 初值读 `impl->binding.requiresInitialSave`；E2 后 dirty 显示改为
  `impl->binding.requiresInitialSave || impl->editContext.commands.IsDirty()`。
- 注意：`context.sceneWorld` 此刻已就绪（`application.cpp:262` 在 render-path factory 之前创建）。

**E1.5 — `editor_project_paths.{h,cpp}`：加 load 侧解析。**
复用现有 `ResolveEditorDefaultSceneSavePath` 的路径解析逻辑（或抽公共 helper），load 侧加 `exists` 判定。

**E1 验收**：
- `SceneSerializer` 单测落 `tests/unit/scene/test_scene_serializer.cpp`：
  - raw `Transform` 无 `SceneId` → Save 失败，错误仍包含 `missing SceneId`。
  - 非空 world 调 `Load()` → 失败，错误仍包含 `requires an empty world`。
- `ScenePreviewRenderPath` 单测 / 集成测试覆盖：
  - `ExternalSceneCameraView` 模式不需要 `context.cameraSystem`，且不会调度 `CameraSystem`；
  - `SetExternalCameraView()` 后 `Tick()` 会让 `RenderCameraSystem` 读到 active view；
  - external 模式某帧漏调 `SetExternalCameraView()` 必须可观测（debug assert 或一次性 warning），
    且不会让 `RenderCameraSystem` 走缺 `SceneCameraView` singleton 的 identity fallback；
  - 第一次真实 viewport 尺寸到来前没有任何固定默认尺寸或默认宽高比；提交的是
    `hasActiveCamera=false` view。
  - `EcsWorldCamera` 默认模式仍 bootstrap sample scene，runtime `"scene"` 行为不变。
- 给临时 `.ductproj` + 已存在 defaultScene 文件 → Open 后 `World::GetEntityCount()` 与文件实体数一致，
  没有额外 editor camera entity。
- defaultScene 缺失 → 得到最小场景（root + light），dirty=true，Save 后文件被创建。
- 无 `--project` 启动 → editor 起得来，进入真·空场景，`World::GetEntityCount()==0`、dirty=false、
  Save 不可用；不调用 `OpenProjectDefaultScene()`，不出现 sample bootstrap entity。
- Save/reload 到空 world 后只出现 persistent root/light，不出现 editor camera。
- runtime "scene" 模式仍 bootstrap 出 sample 三角形（回归不破）。
- editor integration 落 `tests/integration/editor/`（需临时项目目录夹具）。

**E1 停止条件**：
- 不新增 `RuntimeOnly` / `EditorOnly` / `NonSerialized` 之类的 serializer escape hatch。
- 不把 editor camera 做成 `CameraComponent` 实体塞进 scene World。
- 不放宽 `SceneSerializer::Save()` 的 missing `SceneId` 守卫，也不放宽 `Load()` 的空 world 守卫。
- 不放宽 `OpenProjectDefaultScene()` 的 project/VFS/SceneWorld 前置条件；no-project 只能在调用方变成
  真·空场景模式。
- 不把 no-project 真·空场景和“有 project 但 defaultScene 缺失”的最小场景合并；前者 dirty=false 且无保存目标，
  后者 requiresInitialSave=true 且有保存目标。
- 如果 `ExternalSceneCameraView` 需要反向依赖 editor app 或 panels，停止；相机输入合同只能在
  `duct_application` 暴露为通用 preview path 能力。

## 5. E2 — Editor Command Stack / Undo-Redo（可执行）

目标：在 `editor_framework` 立命令事务层；Inspector 写回改走命令；dirty 由 save-point 推导。

**E2.1 — `editor_command.h`：命令接口。**
```cpp
class IEditorCommand {
public:
    virtual ~IEditorCommand() = default;
    virtual auto Apply(scene::SceneWorld&)  -> Result<void> = 0;   // 首次执行 / redo
    virtual auto Revert(scene::SceneWorld&) -> Result<void> = 0;   // undo
    virtual auto MergeWith(const IEditorCommand&) -> bool { return false; }
    [[nodiscard]] virtual auto Label() const -> std::string_view = 0;
};
```

**E2.2 — `editor_command_stack.{h,cpp}`。**
```cpp
class EditorCommandStack {
public:
    auto Execute(std::unique_ptr<IEditorCommand>, scene::SceneWorld&) -> Result<void>; // apply+push, 清 redo, 不合并
    auto Execute(std::unique_ptr<IEditorCommand>, scene::SceneWorld&,
                 EditorCommandMergeKey) -> Result<void>;
    auto Undo(scene::SceneWorld&) -> Result<void>;
    auto Redo(scene::SceneWorld&) -> Result<void>;
    [[nodiscard]] auto CanUndo() const -> bool;
    [[nodiscard]] auto CanRedo() const -> bool;
    void MarkSavePoint();                       // 保存成功时调用
    [[nodiscard]] auto IsDirty() const -> bool; // 游标 != savePoint 游标（D4）
};
```
- Execute 成功才 push；失败不改栈、原样返回 Err。
- redo 栈在 Execute 时清空。
- 连续合并必须有显式 gesture 边界：
  `EditorCommandMergeKey{.gestureId = 0}` 表示不参与合并；只有 `gestureId != 0` 且栈顶命令的
  merge key 相同，才允许调用 `MergeWith` 并不新增条目（只更新栈顶 new 值）。这避免两次独立编辑
  同一属性、checkbox/combo 离散操作、或后续 gizmo 事务被误合成一个 Undo。

**E2.3 — `set_trivial_reflected_property_command.{h,cpp}`：第一个命令。**
- 前置：`WriteReflectedProperty` 需先从 `editor_panels` 下沉到 `editor_framework`，只迁移反射属性写回策略；
  `WriteBinaryFileAtomic` 放到 `editor-app/app/editor_scene_file_io.{h,cpp}`，避免把磁盘保存职责牵进
  framework，也不再让 panels 暴露误导性的 property writeback 文件名。默认场景 Save 必须写同目录
  temp 文件并在写入/flush/close 成功后原子替换目标，失败时保留原 scene 文件并返回显式 Err。
  该合同只承诺 atomic replace，防止普通保存失败截断旧文件；断电/进程崩溃级 durability 需后续
  单独设计 fsync / `FlushFileBuffers` / directory sync 策略。
- 按 `SceneEntityId` 寻址（D3）。Apply/Revert 时 `FindBySceneId` → 取 mutable instance →
  复用现有 `WriteReflectedProperty`（它顺带处理 Transform dirty）。
- v0 契约只支持当前 Inspector 可写 UI 覆盖的 trivial property：`Bool`、`Int32`、`Float32`、`Float3`、
  `Enum`。`String`、`ResourceHandle`、`AssetId`、`SceneEntityId` 等非平凡/引用型属性必须返回显式
  `Err(InvalidData)`，不得用 raw byte buffer 假装通用 value model。
- 构造捕获 old/new typed value；不要把 `std::string` 等非平凡类型或 callback property 当普通字节保存。
- `MergeWith`：同一 `(sceneId, typeHash, propertyKey)` 在一次拖拽手势内合并 —— 保留最初 old、
  更新 new。是否处于同一手势由 `EditorCommandStack::Execute(..., EditorCommandMergeKey)` 判定，命令自身
  不猜测时间窗口或 active item。

**E2.4 — selection 上提 + `EditContext`（D5）。**
- `EditorSelection` 从 `editor_panels/hierarchy_panel.h` 移到 `editor_framework`。
- `EditContext` 持有 `scene::SceneWorld*` + `EditorCommandStack` + `EditorSelection`。
- panels 改 include；`hierarchy_panel`/`inspector_panel` 签名从直传 selection/`bool*` 改为接 `EditContext&`。

**E2.5 — Inspector 改走命令。**
`InspectorPanel::Draw` 的 `onWrite` 不再直调 `WriteReflectedProperty`，改为构造
`SetTrivialReflectedPropertyCommand` 提交 `EditContext` 栈。数值 Drag/Input active item 期间生成同一
`EditorCommandMergeKey`，连续写合并为一条；checkbox、combo、普通一次提交默认不传 merge key，
保持独立 Undo 粒度。

**E2.6 — 菜单 + 快捷键（`editor_render_path.cpp`）。**
- `DrawMainMenuBar` 加 `Edit → Undo/Redo`，enabled 绑 `CanUndo/CanRedo`。
- `HandleEvent` 绑 `Ctrl+Z`/`Ctrl+Y`：仅在 `!WantCaptureKeyboard()`（不在文本框输入时）触发。
- Save 成功后调 `MarkSavePoint()`；dirty 显示改读 `stack.IsDirty()`，退役 `LatchSceneDirty`（D4）。

**E2 验收**：
- 单元测试（`unit/editor_framework`）：Execute/Undo/Redo 游标、redo 清空、MergeWith 合并、
  save-point dirty 翻转（含 undo 回存档点→not-dirty）、同属性不同 gesture 不合并、checkbox 连续切换
  不合并。
- Inspector 改一个 Transform 属性 → Undo 还原 → Redo 重放，值字节一致。
- 连续拖动一个 drag float 只产生一条可 Undo 命令。
- Transform 写回 dirty preflight 失败时，属性值保持旧值，命令栈不入栈且仍 clean。
- 非 trivial 反射属性创建命令必须显式 Err，不允许 raw byte fallback。

## 6. E3–E5 — 顺序与契约（待 E2 落地后展开）

**E3 — 基础场景编辑（在有 Undo 之后）。** 全部经 E2 命令路径：
- Create Empty Entity / Rename / Reparent —— 用现有 `SceneWorld` 原语，皆可逆。
  注意：Create 的 undo 是 delete、redo 须用 `CreateEntityWithId` **复用同一 `SceneEntityId`**，
  否则 redo 后身份漂移、后续 undo 错位。
- **Delete 押后**：当前**无 subtree snapshot 能力**（serializer 只能整场景存）。delete 的 undo
  需先设计"子树快照/还原"原语，避免野路子 undo。
- 多选 selection 可在此阶段开（E2 已留接口余地）。

**E4 — Viewport 交互。** editor camera（E1 的 rig 长成可操作相机）、picking、translate gizmo。
gizmo 改 Transform **必须复用 E2 命令路径**（含 E2.3 的拖拽合并），不得再直写 ECS。
E4 开始前先抽出可单测的 `EditorGestureMergeTracker`（或等价 framework 小类型），让 gizmo drag
和 Inspector numeric input 共用同一套 gesture merge 边界，而不是各自直接猜 ImGui active item 生命周期。

**E5 — 基础渲染场景补强。** 能编辑真实 scene 后再做：glTF 材质/纹理 e2e、简单 sample project
scene、Asset Browser。此阶段才显著提升"看起来像真实场景"。不得早于 spine 立起来之前做。

## 7. 与现状文档的同步

落地后需更新 `docs/architecture/CODEBASE_REALITY.md`：
- L11 editor 行的 "无 undo/redo / 多选" 缺口随 E2/E3 推进。
- "Editor 写回与保存" 行：从 "直写 ECS" 演进为 "经命令栈"。
- `editor_framework` 行：新增 `EditContext`/命令栈职责。

## 8. 不在本 batch 范围

- 独立可编辑 scene document（双表示 / commit-diff）—— Phase-2 之后（D2）。
- 序列化 CameraComponent / 相机作场景实体（D1 已否决）。
- 多场景 tab / Open / Save As / file picker、prefab、save-delta、Asset Browser（E5 仅起步）。

## 9. 落地顺序与风险

1. E1.1（preview path options + 外部相机输入）→ E1.2（editor viewport camera state）→
   E1.3/E1.4/E1.5（加载链路 + editor camera view 接线）。
2. E2.1/E2.2/E2.3（栈 + 首命令，纯 framework，单测先行）→ E2.4（selection 上提，触面广，
   一次性改 panels include）→ E2.5（Inspector 切命令）→ E2.6（菜单/快捷键/dirty 切换）。

主要风险：E2.4 selection 上提会改动 `hierarchy_panel.h`/`inspector_panel.h` 的公开签名，
牵动 panels 单测与 `editor_render_path.cpp` 调用点；建议单独一个 commit 完成，便于回退。
