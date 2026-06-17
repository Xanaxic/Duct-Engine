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

**事实 C（关键约束）— Scene v4 不序列化 CameraComponent。**
`SceneSerializer` 只存 `Transform / MeshRenderer / DirectionalLight` + 元数据（name/tag/parent）。
但预览渲染出画面必须有带 `CameraComponent` 的 active 相机（`CameraSystem` 扫的就是它）。
→ 若把相机当**场景实体**建出来，存盘丢 CameraComponent，重新加载后 viewport 黑屏。见 §2 决策。

## 2. 已锁定的设计决策

**D1 — 相机用编辑器自有 viewport rig，不进场景、不序列化（对应事实 C）。**
用 raw `World` 建相机（不走 `SceneWorld::CreateEntity`，故无 `SceneId`、不进 Hierarchy、不被存盘）。
场景文件只装真正内容（root + light + 以后的 mesh）。语义干净、round-trip 正确，且是 E4
"editor camera" 的种子。**否决**了"扩 serializer 支持 Camera / 相机作场景实体"的替代方案
（会扩散到序列化格式 v5 与 runtime，且违背"编辑器相机不是场景数据"的长期设计）。

**D2 — "scene document" 只做轻量生命周期持有者，明确不做独立可编辑模型。**
"当前打开的场景 = 文件路径 + dirty 状态 + 绑定的 live SceneWorld"。编辑继续直接打在
`SceneWorld` 上，命令栈操作的就是这个 live world。**不做**与 ECS World 分离的 retained
authoring model（commit/diff 双表示）——那是 prefab override / 多场景 / save-delta 才需要的
Phase-2 之后的东西，现在做只会在双表示同步上耗时且零收益。

**D3 — 命令一律按 `SceneEntityId` 寻址实体，绝不长期持有 `EntityHandle`。**
理由：delete→undo 会重建实体、拿到全新 `EntityHandle` 但同一 `SceneEntityId`。
`SceneWorld` 已备好 `CreateEntityWithId` + `FindBySceneId` 正是为此。

**D4 — dirty 状态由命令栈 save-point 推导，退役 panel 散设的 latch。**
`dirty = (栈游标 != savePoint 游标)`。undo 回到存档点自动变 not-dirty。
现有 `wroteThisFrame → LatchSceneDirty`（`editor_render_path.cpp:367,372`）退役。

**D5 — selection 上提到 `editor_framework`，与命令栈合成 `EditContext`。**
现 `EditorSelection` 在 `editor_panels/hierarchy_panel.h`。上提后 panels 只"读 selection + 发命令"。
selection 暂仍单选 `EntityHandle`（接口留多选余地，多选押后到 E3 之后）。

## 3. 模块边界（不可越界）

| 放哪 | 模块 | 层 | 装什么 |
|------|------|----|--------|
| `engine/ui/editor_framework/` | `duct_editor_framework` | L10 | `EditContext`、`EditorCommandStack`、`IEditorCommand`、`SetReflectedPropertyCommand`、上提后的 `EditorSelection` |
| `engine/ui/editor_panels/` | `duct_editor_panels` | L11 | Hierarchy / Inspector 改为经 `EditContext` 发命令 |
| `editor-app/app/` | `duct_editor_app` | L12 | `EditorSceneDocument`、project/document 接线、相机 rig、菜单/快捷键 |

约束：`editor_framework`/`editor_panels` **不得**依赖 `duct_application`（CMake 已强制）；命令栈因此
放 framework（它已依赖 `duct_scene`/`duct_ecs`），不能放 app（太高）也不能放 panels（太低）。

## 4. E1 — Editor Scene Document v0（可执行）

目标：关掉 sample bootstrap；启动加载 `.ductproj` 的 defaultScene；文件缺失则建最小场景并标 dirty；
相机用编辑器自有 rig（D1）。

**E1.1 — `scene_preview_render_path.{h,cpp}`：给 `Create()` 加 bootstrap 开关。**
- 签名加参数：`Create(context, shaderDir, output = Swapchain, bool bootstrapSampleScene = true)`。
- `cpp:933` 处 `RegisterPreviewScene` 调用包 `if (bootstrapSampleScene)`。
- runtime "scene" 模式用默认 `true`，行为不变（低风险）。editor 传 `false`。

**E1.2 — 新增 `editor-app/app/editor_scene_document.{h,cpp}`（生命周期持有者，D2）。**
```cpp
struct EditorSceneDocument {
    std::filesystem::path scenePath;  // 解析后的 /project/<defaultScene> 物理路径
    bool loadedFromDisk = false;      // false = 新建最小场景，未落盘
};
// SceneWorld 归 Application；document 只记元信息，不持有 world。

auto OpenProjectDefaultScene(app::EngineContext& engine,
                             const scene::SceneSerializer& serializer,
                             EditorSceneDocument& doc) -> Result<void>;
//  解析 defaultScene 物理路径 →
//    存在: vfs.ReadBinary + serializer.Load(*engine.sceneWorld, bytes); loadedFromDisk=true
//    缺失: BuildMinimalScene(*engine.sceneWorld); loadedFromDisk=false（调用方据此标 dirty）

auto BuildMinimalScene(scene::SceneWorld&) -> Result<void>;
//  SceneWorld::CreateEntity() 建 root（SetName "Root"）+ 一个 DirectionalLight 实体
//  （raw World::AddComponent<DirectionalLight>，会被序列化）。不建相机实体（D1）。
```

**E1.3 — `editor_render_path.cpp`：接线（在 `Create()` 内）。**
- `ScenePreviewRenderPath::Create(..., ViewportTexture, /*bootstrapSampleScene=*/false)`。
- 建相机 rig：raw `World::CreateEntity` + `Transform`/`LocalToWorld`/`TransformDirty` +
  active `CameraComponent`，handle 存进 `Impl`（随 editor 销毁，见 Shutdown）。
- 调 `OpenProjectDefaultScene(context, *impl->sceneSerializer, impl->doc)`；
  `loadedFromDisk == false` 时把 dirty 初值置真（经 E2 命令栈则改为：最小场景的建场动作本身入栈）。
- 注意：`context.sceneWorld` 此刻已就绪（`application.cpp:262` 在 render-path factory 之前创建）。
- `Impl` 增加 `EditorSceneDocument doc;` 与相机 rig handle 字段。

**E1.4 — `editor_project_paths.{h,cpp}`：加 load 侧解析。**
复用现有 `ResolveEditorDefaultSceneSavePath` 的路径解析逻辑（或抽公共 helper），load 侧加 `exists` 判定。

**E1 验收**：
- 给临时 `.ductproj` + 已存在 defaultScene 文件 → Open 后 SceneWorld 实体数/身份与文件一致。
- defaultScene 缺失 → 得到最小场景（root + light），dirty=true，Save 后文件被创建。
- runtime "scene" 模式仍 bootstrap 出 sample 三角形（回归不破）。
- 测试落 `tests/.../editor` 下的 integration（需临时项目目录夹具）。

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
    auto Execute(std::unique_ptr<IEditorCommand>, scene::SceneWorld&) -> Result<void>; // apply+push, 清 redo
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
- 连续合并：Execute 时若新命令 `MergeWith` 栈顶成功，则不新增条目（只更新栈顶 new 值）。

**E2.3 — `set_reflected_property_command.{h,cpp}`：第一个命令。**
- 按 `SceneEntityId` 寻址（D3）。Apply/Revert 时 `FindBySceneId` → 取 mutable instance →
  复用现有 `WriteReflectedProperty`（它顺带处理 Transform dirty）。
- 构造捕获 old/new 原始字节（用 `PropertyInfo` 读访问器，按属性类型尺寸开 buffer）。
- `MergeWith`：同一 `(sceneId, typeHash, propertyKey)` 在一次拖拽手势内合并 —— 保留最初 old、
  更新 new。给 E4 gizmo 拖拽复用。

**E2.4 — selection 上提 + `EditContext`（D5）。**
- `EditorSelection` 从 `editor_panels/hierarchy_panel.h` 移到 `editor_framework`。
- `EditContext` 持有 `scene::SceneWorld*` + `EditorCommandStack` + `EditorSelection`。
- panels 改 include；`hierarchy_panel`/`inspector_panel` 签名从直传 selection/`bool*` 改为接 `EditContext&`。

**E2.5 — Inspector 改走命令。**
`InspectorPanel::Draw` 的 `onWrite` 不再直调 `WriteReflectedProperty`，改为构造
`SetReflectedPropertyCommand` 提交 `EditContext` 栈。拖拽中（ImGui active item）连续写合并为一条。

**E2.6 — 菜单 + 快捷键（`editor_render_path.cpp`）。**
- `DrawMainMenuBar` 加 `Edit → Undo/Redo`，enabled 绑 `CanUndo/CanRedo`。
- `HandleEvent` 绑 `Ctrl+Z`/`Ctrl+Y`：仅在 `!WantCaptureKeyboard()`（不在文本框输入时）触发。
- Save 成功后调 `MarkSavePoint()`；dirty 显示改读 `stack.IsDirty()`，退役 `LatchSceneDirty`（D4）。

**E2 验收**：
- 单元测试（`unit/editor_framework`）：Execute/Undo/Redo 游标、redo 清空、MergeWith 合并、
  save-point dirty 翻转（含 undo 回存档点→not-dirty）。
- Inspector 改一个 Transform 属性 → Undo 还原 → Redo 重放，值字节一致。
- 连续拖动一个 drag float 只产生一条可 Undo 命令。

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

1. E1.1（bootstrap 开关，最小、可独立验证）→ E1.2/E1.3/E1.4（加载链路）。
2. E2.1/E2.2/E2.3（栈 + 首命令，纯 framework，单测先行）→ E2.4（selection 上提，触面广，
   一次性改 panels include）→ E2.5（Inspector 切命令）→ E2.6（菜单/快捷键/dirty 切换）。

主要风险：E2.4 selection 上提会改动 `hierarchy_panel.h`/`inspector_panel.h` 的公开签名，
牵动 panels 单测与 `editor_render_path.cpp` 调用点；建议单独一个 commit 完成，便于回退。
