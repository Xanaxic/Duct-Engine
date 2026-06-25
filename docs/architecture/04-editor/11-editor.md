---
id: editor
layer: 11
title: Editor
status: v0
group: tools
cmake_targets: [duct_editor_panels]
depends_on: [core, camera, editor-framework, editor-documents, ecs, scene]
depends_on_planned: [scripting]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L11: Editor

## 职责

提供可视化编辑环境：场景编辑、资源管理、属性检视、游戏运行测试。编辑器本身**也是 ECS World**——编辑器 Entity（Gizmo、选择框、网格）和编辑器 System（相机控制、选中、Undo/Redo）用相同架构。

编辑器是整个引擎的"门面"——它是开发者与 Duct Engine 交互的主要界面。所有引擎子系统（渲染、物理、脚本、音频）通过编辑器暴露可视化操作入口。编辑器的设计目标是：**即时反馈、无摩擦操作、所见即所得**。

## 依赖

### Current v0

`duct_editor_panels`(L11)的真实依赖由 front-matter 记录：`core`、`camera`、
`editor-framework`、`ecs`、`scene`。编辑器地基已落地到 E5:

- ImGui 渲染生命周期(`duct_imgui_backend`,自写 RHI 后端)与 editor app 装配
  (`duct_editor_app` 经 `ApplicationDesc::renderPathFactory` 注入 `EditorRenderPath`)已就位。
- `EditorRenderPath` 帧序:scene→SceneColor(HDR)→tonemap→ViewportColor(LDR)→唯一
  swapchain pass 内画 DockSpace + Viewport 面板。
- `duct_editor_framework` 的 `ViewportPanel` 用 `ImGui::Image` 显示已 tonemap 的
  `ViewportColor`(经 `ImGuiTextureRegistry` 注册为稳定 `UiTextureId`,不暴露 raw handle);
  面板内容尺寸经 `ScenePreviewRenderPath::SetViewportRenderSize` 驱动离屏渲染分辨率。
- Editor viewport camera 是 app-owned runtime state,每帧构造成 `SceneCameraView` 提交给
  `ScenePreviewRenderPath::ExternalSceneCameraView`;不创建 `CameraComponent` scene entity,不进入
  Hierarchy,不参与 SceneSerializer。
- Hierarchy + writeable Inspector 已落地:`EditorReflectionContext`(framework)长期 owning
  `core::TypeRegistry` + `ecs::ComponentInspectorRegistry` + `ecs::ComponentEditorRegistry`,
  启动时一次性注册 Transform 与 CameraComponent(含 ProjectionType enum)。Hierarchy 面板(panels)
  按 SceneId + 父链渲染实体树,点选写入 framework `EditContext::selection`;Inspector 面板经
  ComponentInspectorRegistry 判定组件存在,经 ComponentEditorRegistry 取 mutable frame-local
  borrowed view,交 `duct_editor_ui` 的 `PropertyRenderer` 可写重载绘制。属性修改构造
  `SetTrivialReflectedPropertyCommand` 提交 `EditorCommandStack`,命令以 `SceneEntityId` 寻址并复用
  framework 层 `duct::editor::WriteReflectedProperty`(`PropertyInfo::SetRawValue`; Transform 写回前
  预检 dirty 协议,写回后 `SceneWorld::MarkTransformDirty`)；命令只支持 Bool/Int32/Float32/Float3/Enum
  v0 子集,非平凡属性显式失败。失败返回 `Result` 而非 silent fallback。ECS/Scene 访问只在
  framework/panels/app 边界出现,`duct_editor_ui` 不依赖 ECS/Scene。
- Undo/Redo v0 已接入:Edit 菜单与 Ctrl+Z/Ctrl+Y 走同一 `EditorCommandStack`；Save 成功标记
  save-point,dirty 由 `EditorCommandStack::IsDirty()` 与项目 defaultScene 首次保存要求共同决定。命令合并
  需要显式非零 `EditorCommandMergeKey`; checkbox/combo 等离散编辑默认不合并,快捷键 repeat 会被消费但
  不重复执行 undo/redo。
- 输入路由收口(E5)已落地:经 `IRenderPath::HandleEvent`(在 `Input.ApplyEvent` 之前由
  `RouteEventDecision` 调用)实现优先级 ImGui[0] → Viewport[100] → 全局[200]。ImGui
  `WantCaptureMouse/Keyboard` 为真时消费对应事件(被消费的事件不进 `Input.ApplyEvent`);
  指针在 Viewport 面板内是 viewport-route 占位(v0 无相机/拾取,显式 PassThrough,是相机/拾取的
  唯一接入点);`Quit/WindowClose/WindowFramebufferResize` 系统事件不可被吞;Esc 在未被消费时为
  默认退出,文本输入焦点(ImGui keyboard capture)时被消费,不触发全局快捷键/退出。

v0 闭环完成:能停靠、Viewport 显示已 tonemap 场景且分辨率跟随面板、Hierarchy/writeable Inspector、
Inspector 写回 ECS + Transform dirty、`--project <path>` 最小启动入口、启动加载/创建项目默认场景、
File -> Save 经 `EngineContext::project->defaultScene` 和 `/project` VFS mount 解析项目默认场景、
输入路由优先级正确。无 project 是 0 实体空场景启动模式,Save 不可用且直接调用仍显式返回错误,
不会静默写入仓库固定路径。尚未接入:编辑器 World、资产浏览器、脚本、Platform 多窗口;
这些不得被当作已实现契约。

### Planned full editor

下面条目描述完整编辑器目标形态所需的规划依赖，而不是当前 v0 的链接/运行时事实：

- `03c-rendering-scene.md` — Viewport 渲染
- `04-ecs.md` — 编辑器 World + 编辑器 System + 编辑器 Component
- `05-scene-world.md` — Scene Hierarchy 面板
- `06-resource.md` — Asset Browser
- `10-scripting.md` — Script Editor
- `01-platform.md` — SDL3 多窗口支持、输入系统（Action Map / Context Stack）、剪贴板
- `02-core-foundation.md` — CVar 配置系统、TypeRegistry、Memory Allocators、Profiler (Tracy)

---

## UI 框架：Dear ImGui

- **即时模式 GUI**：开发效率极高，无状态同步问题
- **Docking 分支**：可停靠面板布局
- **自行扩展**：自定义 Widget（如曲线编辑器、颜色分级轮）

### ImGui 与引擎集成深度

ImGui 不是简单的"叠加层"——它深度集成到引擎各子系统中。

#### 初始化与生命周期

```
ImGui 初始化流程:
  1. ImGui::CreateContext() — 创建主上下文
  2. ImGui::StyleColorsDark() 或加载自定义 style
  3. 加载字体（默认 + CJK + Icon 字体合并 Atlas）
  4. 配置 Docking 分支: ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable
  5. 创建 Vulkan 描述符池（用于 ImGui 渲染）
  6. 加载布局配置文件（imgui_layout.ini 或自定义 .ductlayout）
```

#### Docking 布局持久化

ImGui Docking 分支内置 `ImGui::LoadIniSettingsFromMemory()` / `ImGui::SaveIniSettingsToMemory()`，但我们封装一层以支持：

- **项目级布局**：每个项目可保存独立的窗口布局（ProjectRoot/.duct/layout.ini）
- **用户级布局**：用户个人偏好布局（UserConfig/editor/layout.ini）
- **布局预设**：内置 Default / Artist / Programmer / Level Design 四种预设布局
- **热切换**：运行时切换布局不需要重启编辑器

```
EditorLayoutManager:
  LoadLayout(path: string) → Result<void>
  SaveLayout(path: string) → Result<void>
  ResetToPreset(name: string) → void   // "Default" / "Artist" / "Programmer"
  GetAvailablePresets() → string[]
  ExportLayout(path: string) → Result<void>  // 分享给团队
  ImportLayout(path: string) → Result<void>
```

#### 自定义 Widget 库

引擎在 ImGui 之上构建了一套自定义 Widget，统一编辑器的视觉风格和交互模式：

| Widget | 用途 | 说明 |
|--------|------|------|
| `DuctColorPicker` | 颜色选择（RGB/HSV/Hex） | 支持 HDR 颜色、调色板预设 |
| `DuctCurveEditor` | 贝塞尔/样条曲线编辑 | 动画曲线、粒子曲线、颜色分级 |
| `DuctVectorInput` | float2/float3/float4 输入 | 拖拽联动、颜色编码的 X/Y/Z/W 轴 |
| `DuctAssetField` | 资源引用拖放区 | 显示缩略图 + 名称，接受拖放 |
| `DuctEnumCombo` | 枚举下拉选择 | 基于 TypeRegistry 反射的自动枚举列表 |
| `DuctSearchBar` | 搜索/过滤输入框 | 带清除按钮、历史记录、模糊匹配提示 |
| `DuctGradientEditor` | 渐变编辑 | 颜色/alpha 关键帧 |
| `DuctSlider` | 增强滑块 | 支持输入框联动、reset 按钮、范围钳制 |

#### Viewport 内 ImGui 渲染

ImGui 渲染集成到 Vulkan Render Pass 中：

```
帧渲染顺序:
  1. 渲染 3D 场景到 Viewport RenderTarget
  2. 渲染 Gizmo + 编辑器覆盖层（网格、选中高亮）
  3. 在 Viewport RT 的 RenderPass 内，创建子 pass 渲染 ImGui 视口内覆盖
     — 含：Gizmo 操作提示文本、Entity 名称标签、Viewport 右上角覆盖信息
  4. 渲染 ImGui 主面板层（DockSpace），使用独立的 RenderPass（Load=Clear）
```

**关键设计**：Viewport 内部的 ImGui 覆盖（如选中物体的标签、FPS 显示）在 3D RenderPass 内渲染，以复用深度缓冲和避免多余的 RenderPass 切换。主面板层在独立 RenderPass 中渲染。

#### ImGui 多 Viewport 支持

ImGui 的 `ImGuiConfigFlags_ViewportsEnable` 允许面板窗口脱离主窗口成为独立 OS 窗口：

```
多 Viewport 配置:
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_ViewportsEnable
  ImGui::GetIO().ConfigViewportsNoAutoMerge = false   // 允许拖回合并
  ImGui::GetIO().ConfigViewportsNoTaskBarIcon = true   // 不显示额外任务栏图标
```

在 Vulkan 后端的实现：
- **共享 VkDevice**：所有 ImGui Viewport 共享同一个逻辑设备
- **独立 Swapchain**：每个 OS 窗口创建独立的 Swapchain 和 RenderPass
- **独立 Context**：每个 Viewport 有独立的 `ImGuiContext`，通过 `ImGui::GetIO().BackendPlatformUserData` 关联
- **事件分发**：Editor WindowManager 将各窗口的 SDL 事件路由到对应的 ImGui Context

#### 字体管理

```
FontManager:
  LoadDefaultFont() → ImFont*          // JetBrains Mono 14px（代码/控制台）
  LoadUIFont() → ImFont*               // Noto Sans 14px（面板 UI）
  LoadCJKFont() → ImFont*              // 思源黑体（中/日/韩字符）

  文本 FontAtlas 合并策略:
    - 使用 ImGui 的 Glyph Ranges 合并文本字体到单一 Atlas 纹理
    - 代码字体 (ASCII 32-127 + 扩展拉丁) → ~3K glyphs
    - CJK 字体 (常用 6000+ 汉字) → ~8K glyphs，按需加载
    - UI 图标不走字体字形；E7.4 起由独立 raster icon atlas 贴图提供
    - 总计 ~11K 文本 glyphs，Atlas 纹理预算按字体集单独评估

  FontAtlas 生成:
    1. ImGui::GetIO().Fonts->AddFontFromFileTTF(...) 依次添加各字体
    2. ImGui::GetIO().Fonts->Build() → 生成 Atlas 纹理
    3. 将 Atlas 像素数据上传到 GPU
    4. 创建 BindGroup 供 ImGui Shader 采样

  IconAtlas 生成:
    1. 通过 VFS 解析 /engine/ui/icons/duct_editor_icons.png
    2. duct_imgui_backend 使用私有 PNG decoder 解码 RGBA8
    3. 上传并注册为稳定 UI texture id
    4. duct_ui_runtime 将 EditorIconRole 映射为 texture id + UV rect
```

#### 事件优先级与 ImGui

ImGui 在事件分发链中具有最高优先级（priority 0）：

```
事件分发流程:
  SDL Event → EventBus
    → [Priority 0] ImGui 层:
        if ImGui::GetIO().WantCaptureMouse → 消费鼠标事件，停止传播
        if ImGui::GetIO().WantCaptureKeyboard → 消费键盘事件，停止传播
    → [Priority 100] Input System → 转换为设备状态快照
    → [Priority 200] Editor Viewport → 编辑器视口操作
    → [Priority 300] Gameplay Logic → 游戏逻辑

  判定逻辑:
    - 鼠标悬停在 ImGui 窗口上 → WantCaptureMouse = true
    - 鼠标悬停在 ImGui 窗口上 且 该窗口有键盘焦点 → WantCaptureKeyboard = true
    - 鼠标在 Viewport 区域（未被 ImGui 覆盖）→ 传递给编辑器相机控制
```

**编辑器特殊处理**：Viewport 是一个 ImGui 窗口（`ImGui::Begin("Viewport")`），但 3D 交互（旋转、Gizmo）由编辑器接管。ImGui 仅消费 UI 层事件，3D 交互通过 `WantCaptureMouse = false` 时向下传递。

---

## 编辑器架构

### 模式切换

| 模式 | 编辑器 World 激活 | 游戏 World 激活 | 说明 |
|------|:---:|:---:|------|
| **Edit Mode** | ✅ | ❌ | 编辑场景，自由移动相机 |
| **Play Mode** | ❌ | ✅ | 运行游戏，通过 Game 相机观察 |
| **Pause Mode** | ❌ | ✅ | 游戏暂停，可检视 Entity |

**切换流程**：
- 进入 Play Mode→ 拷贝场景到 Game World → 编辑器 World 暂停
- 退出 Play Mode → 销毁 Game World → 编辑器 World 恢复

### 双 World 架构详解

编辑器同时管理两个 ECS World：

```
┌──────────────────────────────────────┐
│        Editor World (始终存在)        │
│  ┌─────────────────────────────────┐ │
│  │ Editor Systems:                 │ │
│  │  EditorCameraControl            │ │
│  │  SelectionSystem                │ │
│  │  GizmoSystem                    │ │
│  │  UndoRedoSystem                 │ │
│  │  EditorRender (Grid, Outline)   │ │
│  ├─────────────────────────────────┤ │
│  │ Editor Entities:                │ │
│  │  EditorCamera (自由视角相机)     │ │
│  │  EditorGrid (网格可视化)         │ │
│  │  Gizmo Entities (平移/旋转/缩放) │ │
│  │  OutlineHighlight Entities      │ │
│  └─────────────────────────────────┘ │
│                                       │
│  Edit Mode: 编辑 Scene World 中的实体 │
│  ┌─────────────────────────────────┐ │
│  │ Scene World (编辑状态的场景)      │ │
│  │  用户创建的 Entity + Component   │ │
│  │  Scene Systems 仅在 Play Mode   │ │
│  │  执行（Physics, AI, Script...） │ │
│  └─────────────────────────────────┘ │
└──────────────────────────────────────┘

Play Mode:
┌──────────────────────────────────────┐
│        Editor World (暂停)            │
│                                       │
│  ┌─────────────────────────────────┐ │
│  │ Game World (Play Mode 场景副本)  │ │
│  │  序列化/反序列化复制自 Scene World│ │
│  │  所有 Game Systems 正常执行      │ │
│  │  Game Camera 作为视口输入        │ │
│  └─────────────────────────────────┘ │
└──────────────────────────────────────┘
```

**关键设计**：编辑器 World 和 Scene/Game World 是两个独立的 `entt::registry` 实例。编辑器的 Entity ID 空间与场景 Entity ID 空间完全隔离，无碰撞风险。

---

## 面板设计

### 1. Viewport

**功能**：
- 渲染编辑器世界的相机视角
- 选中 Entity 高亮（outline / wireframe 覆盖）
- Gizmo（平移 W / 旋转 E / 缩放 R）操作选中 Entity 的 Transform
- 右键菜单：创建 Entity、粘贴、聚焦
- 鼠标操作：
  - 右键拖动 → 旋转相机
  - 滚轮 → 缩放
  - 中键拖动 → 平移相机
  - 左键点击 → 选择 Entity

#### Viewport 交互系统深度展开

##### 鼠标拾取（Mouse Picking）

鼠标拾取通过射线-场景求交实现，流程如下：

```
Pick 流程（每帧，当左键点击时）:
  1. 屏幕坐标 → 世界空间射线
     rayOrigin = Camera.Position
     rayDir    = Unproject(screenX, screenY, Camera.ViewProjInv)

  2. 射线 AABB 粗检测（Broad Phase）
     — 遍历所有带 BoundingBox 组件的 Entity
     — 快速 reject：射线与 AABB 不相交的 Entity
     — 使用 SIMD 加速批量 AABB 检测

  3. 三角形级精检测（Narrow Phase）
     — 对通过粗检测的 Entity，获取其 Mesh 组件的三角形数据
     — 射线-三角形相交测试（Moller-Trumbore 算法）
     — 记录最近的 hit distance 和对应的 Entity

  4. 结果返回
     HitResult { entity, worldPosition, worldNormal, distance, triangleIndex }
```

**拾取过滤**：
- 跳过 `EditorOnly` tag 组件标记的 Entity（Gizmo、网格等编辑器 Entity）
- 跳过 `Invisible` / `Hidden` 组件标记的 Entity
- 跳过不可拾取的 Layer（通过 LayerMask 过滤）

**拾取优先级**：
- 若 Gizmo 处于活跃状态 → 拾取走 Gizmo 的交互检测（轴/平面检测）
- 若 Gizmo 未捕获 → 走场景拾取
- 若场景拾取命中 Entity → 执行选择逻辑
- 若场景拾取未命中 → 取消选择（单击空白处）

##### 选择模式

| 模式 | 操作 | 行为 |
|------|------|------|
| **Replace** | 左键单击 | 取消所有选择，选中新 Entity |
| **Add** | Ctrl + 左键单击 | 添加 Entity 到选择集 |
| **Remove** | Ctrl + 左键单击（已选中） | 从选择集移除 Entity |
| **Toggle** | Shift + 左键单击 | 切换 Entity 的选中状态 |
| **All** | Ctrl + A | 全选场景根级 Entity |

**多选状态管理**：

```
SelectionContext (单例组件，存储在 Editor World):
  selectedEntities: Entity[]
  primaryEntity: Entity              // 最近选中的 Entity（Inspector 的主要显示对象）
  selectionBounds: AABB              // 所有选中 Entity 的包围盒（Gizmo 定位用）
  isMultiSelect: bool                // 是否多选（影响 Inspector 显示）

  GetSelectedEntities() → Entity[]
  GetPrimaryEntity() → Entity
  SetSelection(entities: Entity[])
  AddToSelection(entity: Entity)
  RemoveFromSelection(entity: Entity)
  ClearSelection()
```

##### 框选（Marquee Selection）

```
框选流程:
  1. 鼠标按下左键（未命中任何 Entity）
  2. 开始绘制矩形选框（屏幕空间 2D 矩形）
  3. 鼠标拖动 → 更新选框尺寸
  4. 鼠标释放 → 执行框选检测:
     a. 根据选框矩形构建视锥体（Frustum From ScreenRect）
     b. 对所有带 BoundingBox 的 Entity 做视锥体裁剪检测
     c. 完全在视锥体内的 → 添加到选择集
     d. 与视锥体相交的 → 添加到选择集（若严格模式则排除）

  附加行为:
    - 纯矩形 → Replace 选择
    - Ctrl + 框选 → Add 到选择集
    - Shift + 框选 → Toggle（框内选中的取消，未选中的添加）
```

##### Gizmo 交互深度

Gizmo 的操作优先级高于相机控制。状态机：

```
Gizmo 状态机:
  [Idle] → 鼠标悬停在 Gizmo 轴上 → [Hover]
  [Hover] → 鼠标按下 → [Active]（捕获鼠标）
  [Active] → 鼠标移动 → 计算变换量 → 应用 Transform
  [Active] → 鼠标释放 → [Idle] 或回退到 [Hover]

Gizmo 捕获规则:
  - 当 Gizmo 处于 Active 状态时：
    → 右键拖动不会旋转相机（鼠标被 Gizmo 捕获）
    → 中键拖动不会平移相机
    → 滚轮不会缩放相机
  - 当 Gizmo 处于 Idle 状态时：
    → 右键拖动 → 旋转相机（正常相机控制）
    → 左键点击 → 拾取选择（正常选择逻辑）
```

**Gizmo 类型**：

| 按键 | Gizmo 模式 | 视觉表示 | 操作 |
|------|-----------|----------|------|
| W | **Translate** | 三个彩色箭头（RGB→XYZ） | 沿单轴平移、沿双轴平面平移（点击轴之间的小方块） |
| E | **Rotate** | 三个彩色圆环 | 绕单轴旋转（显示旋转角度文本） |
| R | **Scale** | 三个彩色线段（末端方块） | 沿单轴缩放、均匀缩放（中心三角）、平面缩放 |

**坐标空间切换**：
- `Global`（世界坐标）：Gizmo 方向对齐世界 X/Y/Z 轴
- `Local`（局部坐标）：Gizmo 方向对齐 Entity 自身 Transform 的旋转
- 切换键：`X`（或 Toolbar 按钮）

**Transform Snap 设置**：

```
TransformSnapConfig:
  translateSnap: float3             // 网格吸附步长（默认 1.0, 1.0, 1.0）
  rotateSnap: float                 // 角度吸附步长（默认 15.0 度）
  scaleSnap: float                  // 缩放吸附步长（默认 0.1）
  enableTranslateSnap: bool         // Ctrl 键临时切换
  enableRotateSnap: bool
  enableScaleSnap: bool
```

Snap 行为：
- 按住 `Ctrl` 键时临时开启吸附（释放后关闭）
- 吸附应用于 Gizmo 拖拽的增量值，而非绝对位置
- 视觉反馈：吸附触发时 Gizmo 轴颜色闪烁

##### 编辑器相机控制

```
EditorCameraControl System:
  激活条件: 鼠标光标位于 Viewport 区域内

  操作映射:
    右键拖动        → 旋转相机（Pitch + Yaw）
    滚轮            → 前后推拉（沿视线方向）
    中键拖动        → 平移上下左右（沿相机局部 XY 平面）
    WASD           → 飞行移动（右键按住时）
    Q/E            → 下降 / 上升
    Shift (按住)    → 2x 速度
    Alt (按住)      → 0.25x 速度（精细调整）

  相机参数 (EditorCamera Component):
    moveSpeed: float = 10.0           // 基础移动速度（单位/秒）
    rotationSpeed: float = 0.003      // 鼠标旋转灵敏度
    zoomSpeed: float = 1.5            // 滚轮缩放倍率
    nearPlane: float = 0.1
    farPlane: float = 10000.0
    fov: float = 60.0                 // 垂直 FOV（度）

  "Focus" 功能 (F 键):
    - 选中一个或多个 Entity 后按 F → 相机飞行到目标位置
    - 计算适合选中 Entity 包围盒的相机位置 + 距离
    - 使用平滑插值动画（ease-out, 0.3 秒）
    - 若未选中任何 Entity → 重置相机到原点
```

##### Viewport 覆盖层（Overlay）

Viewport 上渲染的辅助信息，以 ImGui 覆盖或 GPU 覆盖实现：

| 覆盖元素 | 实现方式 | 位置 | 内容 |
|----------|---------|------|------|
| **Compass** | GPU（线段渲染） | 右上角 | 世界坐标方向指示器（X=红, Y=绿, Z=蓝） |
| **FPS 计数器** | ImGui Text | 右上角（Compass 下方） | `FPS: 144.0 (6.9ms)` |
| **视口分辨率** | ImGui Text | 右上角 | `1920x1080 @ 100%` |
| **Gizmo 模式提示** | ImGui Text | 左上角 | `Translate [W]` / `Rotate [E]` / `Scale [R]` |
| **网格** | GPU（无限网格 Shader） | 世界 Y=0 平面 | 参考网格，带淡出效果 |
| **选中 Entity 标签** | ImGui Text（3D→2D 投影） | Entity 上方 | 名称 + Component 列表（可选） |
| **相机速度指示** | ImGui 进度条 | 底部居中 | 当前相机速度倍率（Shift=2x, Alt=0.25x） |

---

### 2. Scene Hierarchy

**功能**：
- 树形展示所有顶层 Entity + 子 Entity（Hierarchy Component 驱动）
- 搜索/过滤（按名称、Component 类型）
- 右键菜单：创建 Entity、删除、复制、粘贴、禁用
- 拖拽排序父子关系
- 可见性/锁定 toggle（眼睛图标 / 锁图标）

#### Hierarchy 树结构

```
Hierarchy 数据结构:
  Entity 之间的关系由 Hierarchy Component 定义:

  struct Hierarchy {
      Entity parent;            // 父 Entity（NullEntity = 根节点）
      std::vector<Entity> children;  // 子 Entity 列表
      uint32_t depth;           // 深度（0 = 根）
  };

  Hierarchy Tree 维护:
    - 添加子 Entity 时，自动设置 parent 并更新 depth
    - 移除 Entity 时，递归销毁所有子 Entity（可配置：仅解除父子关系）
    - Cycle Detection: 设置 parent 前检查是否形成环路（O(N) 向上遍历）
```

**搜索/过滤**：

```
搜索栏功能:
  输入文本 → 实时过滤 Hierarchy 树
  匹配规则:
    - 按 Entity 名称（Tag/Name Component）匹配（大小写不敏感）
    - 按 Component 类型名匹配（如输入 "RigidBody" 显示所有带 RigidBody 的 Entity）
    - 支持模糊匹配（输入 "player" 匹配 "PlayerCharacter"）
  过滤行为:
    - 若父节点不匹配但子节点匹配 → 父节点仍然显示（灰化），展开显示匹配子节点
    - 若整棵子树无匹配 → 完全隐藏
```

**拖拽操作**：

| 拖拽源 | 拖拽目标 | 行为 |
|--------|---------|------|
| Hierarchy 条目 | Hierarchy 条目 | Reparent（修改 Hierarchy Component） |
| Hierarchy 条目 | Hierarchy 空白区 | Unparent（变为根节点） |
| Asset Browser | Hierarchy | 实例化资源（如拖入一个 Mesh → 创建带 MeshRenderer 的 Entity） |
| Asset Browser | Hierarchy 条目 | 替换/添加 Component（如拖入 Material → 设置 Material 引用） |

**右键上下文菜单**：

```
右键菜单内容（根据选中状态变化）:
  Create Entity
    ├─ Create Empty
    ├─ Create Cube / Sphere / Plane / Cylinder / Capsule (Primitives)
    ├─ Create Camera
    ├─ Create Light (Directional / Point / Spot)
    └─ Create Audio Source
  ──────────────────
  Duplicate (Ctrl+D)
  Copy (Ctrl+C)
  Paste (Ctrl+V)
  ──────────────────
  Delete (Delete)
  ──────────────────
  Enable / Disable (toggle)
  ──────────────────
  Rename (F2)
  ──────────────────
  Select Children
  ──────────────────
  Create Prefab from Selection
  Apply Prefab Overrides
```

---

### 3. Inspector

**功能**：
- 多选 Entity 时合并显示
- 展示选中 Entity 的所有 Component：
  - 每个 Component 的属性按类型渲染编辑器（float 滑块、color 选择器、资源拖放区）
  - Add Component / Remove Component 按钮
- 属性修改 → 通过 ECS SetComponent → 自动触发 Undo/Redo 记录

**自定义编辑器**：
- Transform Component → Gizmo 联动
- Material Component → 纹理预览、颜色选择器
- Script Component → 脚本路径、热重载按钮

#### Inspector 多选行为

当选中多个 Entity 时：

```
多选 Inspector 显示策略:
  - 公共 Component 类型：显示所有选中 Entity 共有的 Component 类型
  - 属性值显示：
    ┌─ 所有 Entity 该属性值相同 → 显示具体值
    └─ 属性值不同 → 显示 "—" (mixed)，用户修改后会设置到所有选中 Entity
  - Component 操作：
    ┌─ Add Component → 添加到所有选中 Entity
    └─ Remove Component → 从所有选中 Entity 移除

Transform 特殊处理:
  - 多选时 Transform 显示所有选中 Entity 的合成包围盒中心
  - 修改 Transform → 以 delta 方式应用到每个选中 Entity（而非设置为相同绝对值）
```

#### Component 属性编辑器注册

每种 Component 类型可以注册自定义的属性编辑器：

```
ComponentEditor<T>:
  OnInspectorGUI(entity: Entity, component: T&) → bool  // 返回 true 表示属性被修改

  注册方式（TypeRegistry 集成）:
    TypeRegistry::RegisterComponentEditor<Transform>(&TransformEditor::OnGUI);
    TypeRegistry::RegisterComponentEditor<Material>(&MaterialEditor::OnGUI);

  若未注册自定义编辑器 → 使用默认反射编辑器:
    - 遍历 Component 的所有注册字段
    - 根据字段类型选择默认 Widget (float→DragFloat, int→DragInt, string→InputText, etc.)
    - Enum 字段 → Combo Box（通过 TypeRegistry 获取枚举值列表）
    - ResourceHandle 字段 → AssetField（拖放目标区域）
```

#### Component 特殊编辑特性

| 特性 | Component 示例 | 行为 |
|------|---------------|------|
| **Gizmo 联动** | Transform | Inspector 修改 ↔ Gizmo 同步更新，修改时实时更新 Gizmo 位置 |
| **资源预览** | Material, Texture | 属性旁显示缩略图预览 |
| **内联编辑器** | Script | 有"Open in Script Editor"按钮、热重载按钮 |
| **只读字段** | 引擎计算的运行时数据 | 灰化显示，不可编辑 |
| **高级/折叠** | 复杂的 Physics 参数 | 默认折叠，点击展开 |
| **Reset 按钮** | 所有数值属性 | 右键菜单 → "Reset to Default" |

---

### 4. Asset Browser

**功能**：
- 浏览 VFS 挂载的资产目录（树形 + 图标网格）
- 文件类型过滤（纹理 / 模型 / 音频 / 脚本）
- 拖拽到 Viewport 或 Inspector → 创建 Entity 或设置资源引用
- 右键：导入、删除、重命名、Reimport（重新导入源文件）
- 缩略图预览（纹理、模型）

---

### 5. Console

**功能**：
- 显示引擎 Log 输出（分级颜色：Error=红、Warn=黄、Info=白）
- 过滤（按 Tag、Level）
- 命令输入行（如 `load_scene "level01"`）
- 自动滚动 / 暂停滚动

#### Console 命令系统

Console 集成了 CVar 系统和轻量级命令解释器：

```
命令输入格式:
  <command_name> [arg1] [arg2] ...

  内置命令:
    load_scene <name>         — 加载场景文件
    unload_scene <name>       — 卸载当前场景
    set <cvar_name> <value>   — 设置 CVar 值（等价于配置面板修改）
    get <cvar_name>           — 查询 CVar 当前值
    list_cvars                — 列出所有 CVar 及其当前值
    stat <category>           — 显示运行时统计（fps, memory, drawcall, physics）
    reimport <asset_path>     — 重新导入指定资产
    profiler_start/stop       — 开始/停止 Tracy 捕获
    help                      — 列出所有可用命令

ConsoleCommand 注册:
  struct ConsoleCommand {
      std::string name;
      std::string description;
      std::vector<std::string> argNames;
      std::function<Result<void>(const std::vector<std::string>&)> execute;
  };

  Console::RegisterCommand(cmd);
```

**命令历史**：
- 上下箭头键浏览历史命令
- 跨会话持久化（保存最近 100 条命令到 UserConfig/editor/console_history.txt）
- Tab 键自动补全命令名和 CVar 名

---

### 6. Profiler

**功能**：
- 帧时间分解（各 System 耗时条形图）
- GPU Pass 时间（Frame Graph 各 Pass）
- 内存使用（各分配器统计）
- Draw Call 计数
- 实时更新，可暂停

#### Profiler 面板详细视图

```
Profiler 子面板:
  1. Frame Timing
     ┌─ CPU Frame Time:  12.3ms
     ├─ GPU Frame Time:   8.7ms
     ├─ Frame Budget:    16.6ms (60fps target)
     └─ 各 System 耗时条形图（按耗时降序排列）
        PhysicsSystem:       ████████ 4.2ms
        AnimationSystem:     ██████   3.1ms
        CullingSystem:       ████     1.8ms
        RenderSystem:        ████     1.7ms
        AISystem:            ██       1.0ms
        ScriptSystem:        █        0.5ms
        ...

  2. GPU Timing (需要 VK_EXT_calibrated_timestamps)
     ┌─ Geometry Pass:     3.2ms
     ├─ Shadow Pass:       1.8ms
     ├─ Lighting Pass:     2.1ms
     ├─ Post-Process Pass: 1.1ms
     └─ ImGui Pass:        0.5ms

  3. Memory
     ┌─ Total Allocated:   1.2 GB
     ├─ Frame Allocator:   64 MB (current frame)
     ├─ Pool Allocator:    256 MB (ECS components)
     ├─ TLSF Allocator:    512 MB (general purpose)
     ├─ GPU Local (VRAM):  3.8 GB / 8.0 GB
     └─ GPU Host (RAM):    1.2 GB

  4. Draw Call Stats
     ┌─ Total Draw Calls:  2,847
     ├─ Opaque:            1,923
     ├─ Transparent:        412
     ├─ Shadow:             384
     └─ Editor Overlay:     128

  5. ECS Stats
     ┌─ Entity Count:      12,847
     ├─ Component Types:   47
     ├─ Active Systems:    32
     └─ Archetype Count:   156

  操作:
    - 暂停/继续 按钮（冻结当前帧数据显示）
    - 快照按钮（保存当前帧为图片或 CSV 以对比）
    - Tracy 连接按钮（启动 Tracy 捕获）
```

---

### 7. Toolbar

**功能**：
- Play / Pause / Step / Stop 按钮
- 模式指示器（Edit / Play / Pause）
- FPS 显示
- Gizmo 模式切换（Translate / Rotate / Scale / World-Local 坐标）

#### Toolbar 完整布局

```
┌──────────────────────────────────────────────────────────────────────┐
│ [▶ Play] [⏸ Pause] [⏭ Step] [⏹ Stop]  │ Edit Mode │ FPS: 144.0    │
│ [W Translate] [E Rotate] [R Scale]     │ 🌐 Global │ 📐 Snap: 1.0 │
│ [💾 Save] [↩ Undo] [↪ Redo]           │ 📊 Profiler Toggle       │
└──────────────────────────────────────────────────────────────────────┘
```

**按钮状态逻辑**：
- Edit Mode：Play 按钮激活，Pause/Step/Stop 灰化
- Play Mode：Stop 按钮激活，Play 灰化，Pause 可点击
- Pause Mode：Play 按钮变为 "Resume"，Step 激活（执行一帧后回到 Pause）

---

## Content Browser 深度展开

Asset Browser 不仅是文件浏览器——它是资产管线的可视化前端。

### 资产类型注册表（Asset Type Registry）

资产类型与文件扩展名的映射关系：

```
AssetTypeRegistry:
  注册表内容:
    ┌────────────────┬──────────────────────┬─────────────────────┐
    │ AssetType      │ Extensions            │ Default Action      │
    ├────────────────┼──────────────────────┼─────────────────────┤
    │ Texture2D      │ .png .jpg .tga .dds  │ Import → .ductex    │
    │ TextureCube    │ .hdr .exr            │ Import → .ductex    │
    │ StaticMesh     │ .fbx .obj .gltf      │ Import → .ductmesh  │
    │ SkeletalMesh   │ .fbx .gltf           │ Import → .ductskin  │
    │ AnimationClip  │ .fbx .gltf           │ Import → .ductanim  │
    │ Material       │ .ductmat             │ Open in Editor      │
    │ MaterialInstance│ .ductminst           │ Open in Editor      │
    │ Shader         │ .glsl .hlsl .slang   │ Compile             │
    │ Script         │ .lua                 │ Open in Script Ed.  │
    │ Scene          │ .ductscene           │ Load                 │
    │ Prefab         │ .ductprefab          │ Instantiate          │
    │ AudioClip      │ .wav .mp3 .ogg      │ Import → .ductaudio  │
    │ Font           │ .ttf .otf            │ Import → .ductfont   │
    │ PhysicsMaterial│ .ductpmat            │ Open in Editor      │
    │ Skeleton       │ .ductskel            │ Open in Editor      │
    │ ParticleSystem │ .ductvfx             │ Open in Editor      │
    └────────────────┴──────────────────────┴─────────────────────┘

  扩展性:
    - 插件可以注册自定义资产类型
    AssetTypeRegistry::RegisterType("Terrain", {".ductterrain"}, ImportTerrain, OpenTerrainEditor)
```

### 缩略图生成系统

```
ThumbnailManager:
  缓存目录: ProjectRoot/.duct/cache/thumbnails/

  生成策略:
    Texture2D:
      - 异步加载纹理到 CPU → 降采样到 256x256 → 保存为 JPEG 到缓存
      - 之后直接从缓存加载缩略图（< 1ms vs ~50ms 完整加载）
      - 脏检测：比较源文件时间戳，若更新则重新生成

    StaticMesh / SkeletalMesh:
      - 在后台渲染上下文中加载 Mesh
      - 使用预设的相机角度（45° 俯视 + 30° 旋转）渲染到 256x256 RT
      - 保存为 PNG 到缓存

    Material:
      - 使用默认球体 Mesh 渲染材质预览
      - 256x256 RT → PNG 缓存

    Scene / Prefab:
      - 使用场景描述中的"缩略图相机"标记
      - 若无标记，自动计算场景包围盒并设置相机
      - 256x256 RT → PNG 缓存

  异步管线:
    ┌──────────────┐    ┌────────────────┐    ┌──────────────┐
    │ Request      │ →  │ Worker Thread  │ →  │ Cache Write  │
    │ Thumbnail    │    │ (背景渲染上下文) │    │ + UI Update  │
    └──────────────┘    └────────────────┘    └──────────────┘
    主线程 post job      Job System 执行      主线程回调

  未就绪时的占位:
    - 根据资产类型显示不同的彩色占位图标
    - 背景加载缩略图，加载完成后通知 UI 刷新
```

### 视图模式

```
视图切换:
  ┌─ 图标网格视图 (Thumbnail Grid):
  │   ┌──────┐ ┌──────┐ ┌──────┐
  │   │ Thumb│ │ Thumb│ │ Thumb│
  │   │ Name │ │ Name │ │ Name │
  │   └──────┘ └──────┘ └──────┘
  │   可调整缩略图大小（滑块 64px – 256px）
  │
  ├─ 列表视图 (List):
  │   Name          │ Type        │ Size    │ Modified
  │   ─────────────────────────────────────────────
  │   soldier.ductmesh  StaticMesh  4.2 MB  2025-03-15
  │   grass.ductmat    Material    12 KB   2025-03-12
  │
  └─ 双面板视图 (Split):
      ┌ 左侧：文件夹树          ┐  ┌ 右侧：内容区域（网格或列表）┐
```

### 搜索与过滤

```
搜索输入框: [🔍 Search...               ] [Type Filter ▼] [Sort ▼]

  搜索语法:
    - 纯文本：按文件名匹配（大小写不敏感）
    - "type:texture" → 按资产类型过滤
    - "author:john" → 按资产元数据过滤
    - "tag:environment" → 按自定义标签过滤
    - "@recent" → 显示最近使用
    - "@modified" → 显示最近修改

  Type Filter 下拉:
    ☐ All Assets
    ☑ Texture (3,412)
    ☑ Material (892)
    ☑ Static Mesh (1,204)
    ☐ Skeletal Mesh (67)
    ☐ Animation (234)
    ☑ Script (1,045)
    ...

  Sort 选项:
    - Name (A-Z / Z-A)
    - Type
    - Size (Largest / Smallest)
    - Date Modified (Newest / Oldest)
    - Recently Used
```

### 资产操作

#### 右键菜单

```
资产右键菜单:
  Open / Edit                 — 使用关联编辑器打开资产
  ──────────────────
  Import                      — 导入外部文件到当前位置
  Reimport                    — 从源文件重新导入（如 .png → .ductex）
  ──────────────────
  Rename (F2)                 — 重命名资产文件
  Duplicate (Ctrl+D)          — 复制资产
  Delete (Delete)             — 删除资产（含依赖检查）
  Move To...                  — 移动资产到其他目录
  ──────────────────
  Create Material Instance    — 从 Material 创建实例
  Create Prefab Variant       — 从 Prefab 创建变体
  ──────────────────
  Select References           — 在场景中选中引用此资产的所有 Entity
  Show in Explorer            — 在 OS 文件管理器中显示
  ──────────────────
  Copy GUID                   — 复制资产 GUID 到剪贴板
  Copy Path                   — 复制资产路径到剪贴板
```

#### 删除依赖检查

```
资产删除流程:
  1. 用户按下 Delete → 弹出确认对话框
  2. 扫描所有已加载的 Scene World Entity:
     - 查找引用此资产 GUID 的 ResourceHandle Component
     - 查找使用此 Material 的 MeshRenderer
  3. 显示受影响引用列表:
     "以下 Entity 引用了此资产：
      - Entity 'Barrel_01' (MeshRenderer) 引用 'barrel.ductmesh'
      - Entity 'Barrel_02' (MeshRenderer) 引用 'barrel.ductmesh'
      - Scene 'Warehouse.ductscene' 包含以上 Entity
      是否继续删除？"
  4. 用户确认 → 删除文件 + 使所有引用变为空引用（MissingAsset 占位）
  5. 可选：自动搜索并替换引用（如删除旧材质 → 替换为新材质）
```

#### 最近使用列表

```
RecentlyUsedAssets:
  存储: ProjectRoot/.duct/cache/recent_assets.json

  结构:
    {
      "recent": [
        { "guid": "a1b2c3d4-...", "path": "textures/brick_wall.ductex", "timestamp": 1712000000 },
        { "guid": "e5f6a7b8-...", "path": "materials/metal_rusted.ductmat", "timestamp": 1711999500 },
        ...
      ],
      "maxEntries": 50
    }

  UI 入口:
    - Asset Browser 右上角 "Recent" 按钮 → 切换到最近使用视图
    - 右键内容区域空白处 → "Filter by Recent"
```

### 资产拖放

```
拖放 Payload 格式:
  struct AssetDragPayload {
      std::string assetPath;
      UUID assetGuid;
      AssetType assetType;
  };

  拖放目标行为表:
  拖放源           → 目标 Viewport         → 目标 Hierarchy   → 目标 Inspector (AssetField)
  ─────────────────────────────────────────────────────────────────
  StaticMesh       → 在鼠标位置创建 Entity  → 创建 Entity 子项 → 设置 MeshRenderer.mesh
                      (含 MeshRenderer)
  Material         → 应用到鼠标悬停 Entity   → 应用到 Entity   → 设置 Material 引用
  SkeletalMesh     → 创建带 SkinRenderer    → 同左            → 设置 SkinRenderer.mesh
                      的 Entity
  Texture          → 创建 Sprite Entity     → 创建 Sprite     → 设置纹理引用
  Script           → 创建带 ScriptComponent  → 同左            → 设置 ScriptComponent.path
                      的 Entity
  Scene            → 加载子场景             → 加载子场景       → (不适用)
  Prefab           → 实例化 Prefab          → 作为子项实例化   → (不适用)
  AudioClip        → (不适用)              → (不适用)        → 设置 AudioSource.clip

  Viewport 拖放到 Entity 上:
    - 对鼠标下方的 Entity 做拾取检测（实时，仅 AABB 检测，非每帧完整 pick）
    - 若命中 Entity → 高亮该 Entity（蓝色轮廓闪烁），松手后应用到该 Entity
    - 若未命中 Entity → 松手后在场景原点创建 Entity
```

---

## Undo/Redo 系统

**设计**：命令模式。

```
Command:
  Execute()
  Undo()

// 示例命令
Command_SetComponent:
  entity, componentType, oldValue, newValue

Command_CreateEntity:
  entityData (序列化的完整 Entity 状态)

Command_DestroyEntity:
  entityData

Command_ReparentEntity:
  entity, oldParent, newParent
```

**命令栈**：
- 两个栈：Undo 栈 + Redo 栈
- 新命令入 Undo 栈 → 清空 Redo 栈
- 最大栈深度（如 256）
- 与 ECS 修改点挂钩：所有 `SetComponent`、`CreateEntity`、`DestroyEntity` 自动记录

### 命令合并（Command Coalescing）

连续的小增量操作需要合并成单个命令，避免 Undo 栈爆炸：

```
合并策略:
  1. 时间窗口合并:
     若同一 Entity 同一 Component 在 500ms 内被连续修改 → 合并为单个 Command_SetComponent

  2. 连续的相同类型命令合并:
     - 拖动 Gizmo 平移 → 每帧生成 Command_SetComponent(Transform)
       → 仅在鼠标释放时提交最终命令（保存拖动前的 oldValue 和释放时的 newValue）
     - Inspector 中持续输入 float 值 → 仅在失去焦点/回车时提交命令

  3. 命令折叠检测:
     执行新命令前，检查 Undo 栈顶命令:
       → 若栈顶命令与新命令类型相同且操作同一 Entity 同一 Component
       → 且时间间隔 < 合并窗口
       → 则覆盖（合并）栈顶命令而非 push 新命令

合并窗口可配置:
  CVar: editor.undo_merge_window_ms = 500
```

### 命名命令（Named Commands）

批量操作的命名包装，使 Undo/Redo 菜单可读：

```
Transaction:
  BeginTransaction("Delete 5 Entities")
    DestroyEntity(e1)  → Command_DestroyEntity
    DestroyEntity(e2)  → Command_DestroyEntity
    ...
  EndTransaction()
    → 包装为 Command_Composite { name: "Delete 5 Entities", commands: [...] }

  在 Edit 菜单中显示:
    Undo "Delete 5 Entities"  (Ctrl+Z)
    Undo "Move Barrel"        (Ctrl+Z)
    Undo "Create Cube"        (Ctrl+Z)
```

### 长操作回滚支持

对于导入资产、大规模修改等操作：

```
LongRunningUndoScope:
  1. 进入 Scope → 创建当前 Editor World 的完整快照（序列化到内存）
  2. 执行长操作（可能涉及多个 ECS 修改、文件写入等）
  3. 操作成功 → 丢弃快照（正常提交各步 Command）
  4. 操作失败 → 从快照恢复整个 Editor World + 回滚文件系统变更
  5. 退出 Scope

  触发条件:
    - 资产导入/Reimport
    - 批量 Prefab Apply
    - 场景合并
    - 插件执行的大规模修改
```

---

## Prefab 编辑工作流

### Prefab 概念

Prefab（预制体）是一组 Entity 的模板。修改 Prefab 资产后，场景中所有 Prefab 实例自动更新。实例可以覆盖模板中的特定属性。

```
Prefab 数据流:
  ┌───────────────────┐
  │ Prefab Asset      │  (.ductprefab 文件, GUID 标识)
  │  (Authoritative)  │
  └────────┬──────────┘
           │ 实例化（Instantiate）
           ▼
  ┌───────────────────┐
  │ Prefab Instance   │  (场景中的 Entity 层级树)
  │  + Override 数据   │  (仅存储与模板不同的属性)
  └───────────────────┘
```

### Prefab 隔离编辑

编辑 Prefab 时，进入独立的 Prefab Mode：

```
Prefab Mode 环境:
  - 创建独立的 Prefab Edit World（与 Editor World + Scene World 隔离）
  - Prefab Edit World 包含:
    ┌─ 所有 Prefab 模板 Entity（根节点 + 子节点完整层级）
    └─ 专用编辑器 Entity（灯光、地面平面用于预览）

  - Viewport 切换到 Prefab Edit World 渲染
  - Scene Hierarchy 仅显示 Prefab Entity 树（无场景其他 Entity）
  - 背景变暗/面包屑导航: "Scene: Level01 > Prefab: Enemy_Soldier"

  进入 Prefab Mode:
    1. 双击 Asset Browser 中的 Prefab 资产
    或
    2. 在 Hierarchy 中右键 Prefab 实例 → "Edit Prefab"
    或
    3. Hierarchy 面包屑导航中点击 Prefab 名称

  退出 Prefab Mode:
    1. 面包屑中的 "Scene: Level01" 按钮
    2. 自动保存 Prefab 修改到 .ductprefab 文件
    3. 所有该 Prefab 的实例接收更新
```

### Override 系统

Override 允许 Prefab 实例修改模板中的属性，而不影响其他实例：

```
Override 记录结构:
  struct PrefabOverride {
      Entity prefabEntityPath;     // Prefab 内 Entity 的相对路径（从根）
      entt::id_type componentType; // 被覆盖的 Component 类型 ID
      uint32_t fieldOffset;        // Component 内字段偏移量
      std::vector<uint8_t> originalValue;   // Prefab 模板原始值
      std::vector<uint8_t> overriddenValue; // 实例修改后的值
  };

  Override 存储位置:
    - 每个 Prefab Instance Entity 有一个 PrefabInstance Component:
      struct PrefabInstance {
          UUID prefabAssetGuid;
          std::vector<PrefabOverride> overrides;
      };
```

**Override 可视化**：

```
Inspector 中的 Override 视觉指示:
  ┌─ 蓝色竖线（左侧）: 该字段已被覆盖
  ├─ 蓝色高亮: 鼠标悬停时显示 originaValue 的 tooltip
  ├─ 右键菜单:
  │   ├─ "Apply to Prefab"     → 将此修改应用到 Prefab 模板（影响所有实例）
  │   ├─ "Revert"              → 丢弃覆盖，恢复 Prefab 模板值
  │   ├─ "Revert Component"    → 丢弃该 Component 所有覆盖
  │   └─ "Revert All"          → 丢弃此实例所有覆盖

Hierarchy 中的 Override 指示:
  - Prefab 根节点名称旁显示蓝色图标和 Override 计数
  - 展开后，有覆盖的子节点名称为蓝色文字
  - 已添加的 Component（模板中没有的）→ 名称旁 "+" 图标，绿色文字
  - 已移除的 Component（模板中有但实例中删除的）→ 父节点上显示 "—" 图标
```

### Nested Prefab（嵌套 Prefab）

支持 Prefab 内部引用其他 Prefab：

```
嵌套 Prefab 实例:
  Prefab "House" 包含:
    ├─ Entity "Structure" (StaticMesh: house_walls.ductmesh)
    ├─ Entity "Door" → PrefabInstance(prefabGuid: "Door_Prefab")
    └─ Entity "Window_01" → PrefabInstance(prefabGuid: "Window_Prefab")
         Entity "Window_02" → PrefabInstance(prefabGuid: "Window_Prefab")

  嵌套规则:
    - 最大嵌套深度: 16（防止循环引用导致无限递归）
    - 循环检测: 实例化时遍历父 Prefab 链，若检测到循环 → 报错并跳过
    - Override 传递: 内部 Prefab 的 Override 可以穿透一层（可配置），但默认禁止
```

### Prefab 生命周期钩子

```
Prefab 相关事件:
  OnPrefabAssetModified:
    1. 标记所有该 Prefab 实例为 "需要刷新"
    2. 下一帧 ECS Tick 中:
       a. 重新序列化 Prefab 模板 → 与应用了 Override 的实例做 diff
       b. 应用未冲突的模板修改（新增 Entity、新增 Component、未覆盖字段的修改）
       c. 冲突字段保留 Override 值
    3. 若有冲突（模板修改了已被 Override 的字段）→ Console Warning + Inspector 中该字段标黄

  OnPrefabInstanceCreated:
    - 注册到 Prefab Manager 的实例列表

  OnPrefabInstanceDestroyed:
    - 从 Prefab Manager 注销
    - Override 数据丢失（除非先 Apply）
```

---

## Play-In-Editor (PIE)

### 世界复制策略（序列化往返）

Simple memory copy of the World is insufficient — it would share GPU resources, Physics bodies, and script states. Instead, we use a **serialization round-trip**:

```
PIE 启动流程:
  1. 将 Scene World 中的所有 Entity 序列化为内存 buffer
     SerializeWorld(sceneWorld) → binary blob

  2. 创建全新的 Game World (entt::registry)
     - 独立的 Physics World (Jolt PhysicsSystem)
     - 独立的 Script Context (Lua VM)
     - 独立的渲染数据（新创建的 GPU 资源）

  3. 将序列化数据反序列化到 Game World
     DeserializeWorld(gameWorld, binaryBlob)
     → 过程中自动创建 GPU 资源（纹理、Mesh、材质）
     → 过程中自动创建 Physics Body（Jolt 刚体/形状）

  4. 启动 Game World 的 System DAG
     - 所有 Game Systems 开始 Tick（Physics, AI, Audio, Script, Animation）
     - Editor World 暂停（Editor Systems 停止 Tick）

  5. 视图切换
     - Viewport 从 Editor Camera 切换到 Game Camera
     - 若场景中有 MainCamera Entity → 使用之
     - 否则 → 使用默认 Game Camera（编辑器相机的当前位置 + 方向）

PIE 退出流程:
  1. 停止 Game World 的 System DAG
  2. 销毁 Game World（释放所有 GPU 资源、Physics Body、Lua 状态）
  3. 恢复 Editor World 的 System DAG
  4. Viewport 切回 Editor Camera
```

### 相机过渡

```
Camera Transition (Editor → Game):
  若场景中有 Camera Entity 标记为 "MainCamera":
    - 编辑器相机平滑过渡到 Game 相机位置
    - 过渡动画: 0.5 秒 ease-in-out
    - 过渡期间显示 "Starting Play Mode..." 提示

  若场景中无 Camera Entity:
    - 编辑器相机直接变为 Game 相机（无过渡）
    - Console Warning: "No MainCamera found in scene, using editor camera"

Camera Transition (Game → Editor):
  停止 → 编辑器相机恢复到 PIE 之前的位置 + 方向
```

### 输入模式切换

```
输入上下文切换:
  PIE Start:
    InputContextManager.Replace("Editor", "Gameplay")
    → 编辑器快捷键（W/E/R Gizmo 切换等）不再生效
    → 游戏输入绑定生效（WASD 移动、Space 跳跃等）

  PIE Pause:
    InputContextManager.Push("Editor")
    → 游戏输入停止
    → 编辑器快捷键恢复（用于暂停时检视场景）

  PIE Stop:
    InputContextManager.Replace("Gameplay", "Editor")
    → 完全恢复编辑器输入上下文
```

### Pause 模式深度

Pause 模式下，编辑器可以检视和修改 Game World：

```
Pause 模式功能:
  1. Hierarchy 切换为 Game World 的实体树
     - 标记: 面板标题变为 "Scene Hierarchy (Paused)"
     - 实体列表为 Game World 的实际运行时状态

  2. Inspector 读取 Game World 的 Component
     - 所有 Component 值均为运行时实际值
     - 允许修改（用于调试，如改变 AI 参数观察行为）
     - 修改后的值在 Resume 时立即生效

  3. Viewport 显示
     - Game Camera 视角（冻结在暂停时的位置）
     - 支持使用编辑器相机自由移动（按住 Alt 临时切换编辑器相机）

  4. Console 命令可用
     - 可以查询运行时 CVar
     - 可以调用 Lua 调试命令（如打印 AI 状态）

  5. Profiler 可用
     - 显示暂停前最后一帧的性能数据
```

### PIE 会话管理

```
PIESessionManager:
  state: PIEState 枚举
    EditMode    → 编辑模式（默认）
    Starting    → 正在启动 PIE（过渡中）
    Playing     → PIE 运行中
    Paused      → PIE 已暂停
    Stopping    → 正在停止 PIE（过渡中）

  StartPIE() → Result<void>
    预检查:
      - 当前是否有未保存的场景修改？
        → 弹出 "Save before Play?" 对话框
        → 选项: Save & Play / Play without Saving / Cancel
      - 场景是否为空？（无任何 Entity）
        → 提示 "Empty scene — nothing to play"
      - 是否有编译错误的脚本？
        → 警告但允许继续（错误脚本的 Entity 将不执行）

  PausePIE() → Result<void>
    前置条件: state == Playing

  ResumePIE() → Result<void>
    前置条件: state == Paused

  StepPIE() → void
    前置条件: state == Paused
    行为: 执行一帧 Game World Tick → 回到 Paused

  StopPIE() → Result<void>
    前置条件: state == Playing || Paused
    后置条件: state == EditMode
```

---

## Scene Serialization Integration

### 场景文件格式

编辑器读写 `.ductscene` 文件，这是场景序列化的主要载体：

```
.ductscene 文件结构:
  ┌─ Header (16 bytes)
  │   magic: "DUCTSCENE" (8 bytes)
  │   version: uint32 (当前: 1)
  │   flags: uint32 (bigEndian, compressionType, etc.)
  ├─ Scene Metadata
  │   sceneName: string
  │   sceneGuid: UUID
  │   lastModifiedTimestamp: uint64
  │   engineVersion: "0.1.0"
  ├─ Entity Data
  │   entityCount: uint32
  │   for each entity:
  │       entityGuid: UUID
  │       parentGuid: UUID (NullGuid = root)
  │       name: string
  │       componentCount: uint16
  │       for each component:
  │           componentTypeHash: uint64
  │           componentVersion: uint32
  │           componentDataSize: uint32
  │           componentData: binary blob (由 TypeRegistry 序列化/反序列化)
  ├─ Prefab Instance Data
  │   prefabInstanceCount: uint32
  │   for each instance:
  │       entityGuid: UUID
  │       prefabAssetGuid: UUID
  │       overrideCount: uint32
  │       overrides: PrefabOverride[]
  └─ Footer (8 bytes)
      crc64: uint64 (整个文件校验)
```

### Diff 检测与脏标记

编辑器追踪场景是否被修改，以避免不必要的保存：

```
SceneDirtyTracker:
  脏标记触发条件:
    - ECS 组件修改（on_update 回调 → 设置 dirty flag）
    - Entity 创建/销毁（on_construct/on_destroy 回调）
    - Hierarchy 变化（ReparentEntity 命令）
    - Prefab Override 修改

  脏标记清除条件:
    - 成功保存（Save Scene → dirty = false）
    - 新建场景（未关联文件，始终标记为 dirty 除非已保存）

  标题栏指示:
    场景文件名后显示 "*" 如果 dirty:
      "Level01.ductscene* - Duct Editor"
    无修改:
      "Level01.ductscene - Duct Editor"

   Diff 检测（用于判断是否可以跳过保存）:
     保存前对比:
       - 序列化当前 Editor World 到临时 buffer
       - 与文件系统上的 .ductscene 文件字节对比
       - 若完全一致 → 跳过写入（但更新 access time）
       - 若不一致 → 执行写入
```

### 自动保存系统

```
AutoSaveManager:
  配置 CVars:
    editor.autosave_enabled: bool = true
    editor.autosave_interval_seconds: float = 300.0  // 5 分钟
    editor.autosave_max_count: int = 10              // 保留最近 10 个自动保存

  保存位置:
    ProjectRoot/.duct/autosave/
    └─ SceneName_YYYY-MM-DD_HH-MM-SS_autosave.ductscene

  自动保存条件:
    - 场景有未保存修改（dirty flag == true）
    - 距上次保存（手动或自动）超过 autosave_interval_seconds
    - 编辑器不是 PIE 状态（Playing/Paused 时不自动保存）
    - 编辑器窗口有焦点（不在后台）

  自动保存流程（异步）:
    1. 触发条件满足 → 在后台线程序列化 World
    2. 写入文件（带 .tmp 后缀，完成后再 rename → 防止写入中断损坏）
    3. 完成后在主线程通知: "Auto-saved: 'Level01' at 14:35:22"（Console Info）
    4. 清理旧自动保存文件（超过 autosave_max_count 的删除最旧的）
```

### 崩溃恢复

```
CrashRecovery:
  编辑器启动时:
    1. 扫描 ProjectRoot/.duct/autosave/ 目录
    2. 按时间戳排序找到最新的自动保存文件
    3. 比较自动保存时间戳与 .ductscene 文件时间戳
       - 若自动保存更新 → 弹出恢复对话框:
         "检测到未保存的场景修改（2025-03-15 14:35:22）。
          最后修改的场景: Level01
          操作:
          [恢复自动保存] [忽略（可能丢失修改）] [查看文件]"

  恢复操作:
    - "恢复自动保存" → 将自动保存文件复制为场景文件 + 打开它
    - "忽略" → 删除该自动保存文件，继续正常启动
    - "查看文件" → 在 OS 文件管理器中打开 autosave 目录

  自动清理:
    - 手动保存成功 → 删除对应场景的所有自动保存文件
```

---

## Editor Settings & Preferences

### 编辑器 CVars

编辑器行为通过 CVar 系统管理，支持运行时调整和持久化：

```
编辑器 CVar 分类:

  [Viewport]
  editor.viewport.vsync_mode          = "mailbox"   // off | on | mailbox | adaptive
  editor.viewport.anti_aliasing       = "taa"       // none | fxaa | taa | msaa4x
  editor.viewport.render_scale        = 1.0          // 0.5 ~ 2.0 (降低以提升性能)
  editor.viewport.grid_size           = 10.0         // 参考网格单元大小
  editor.viewport.grid_opacity        = 0.3          // 网格透明度

  [Camera]
  editor.camera.move_speed            = 10.0         // 基础移动速度 (unit/s)
  editor.camera.rotation_speed        = 0.003        // 鼠标旋转灵敏度
  editor.camera.zoom_speed            = 1.5           // 滚轮缩放倍率
  editor.camera.speed_boost_mult      = 2.0           // Shift 加速倍率
  editor.camera.speed_slow_mult       = 0.25          // Alt 减速倍率
  editor.camera.fov                   = 60.0          // 编辑器相机 FOV（度）
  editor.camera.near_plane            = 0.1
  editor.camera.far_plane             = 10000.0
  editor.camera.invert_y              = false        // 反转 Y 轴旋转

  [UI]
  editor.ui.scale                     = 1.0           // 全局 UI 缩放（0.75 ~ 2.0）
  editor.ui.theme                     = "dark"        // dark | light | custom
  editor.ui.font_size                 = 14            // 基础字体大小（像素）
  editor.ui.icon_size                 = 64            // Asset Browser 默认缩略图大小
  editor.ui.show_fps                  = true          // Viewport 中显示 FPS
  editor.ui.language                  = "en"          // en | zh | ja (预留)

  [AutoSave]
  editor.autosave.enabled             = true
  editor.autosave.interval_seconds    = 300.0        // 5 分钟
  editor.autosave.max_count           = 10

  [Undo]
  editor.undo.max_stack_depth         = 256
  editor.undo.merge_window_ms         = 500

  [Snap]
  editor.snap.translate               = [1.0, 1.0, 1.0]
  editor.snap.rotate                  = 15.0          // 角度（度）
  editor.snap.scale                   = 0.1

  [Performance]
  editor.perf.max_viewport_fps        = 144           // Viewport 最大帧率（非焦点时降低）
  editor.perf.idle_fps                = 10            // 窗口无焦点时的帧率
  editor.perf.thumbnail_threads       = 2             // 缩略图生成线程数

  [PIE]
  editor.pie.auto_save_before_play    = true          // Play 前自动保存
  editor.pie.camera_transition_time   = 0.5           // 编辑器↔游戏相机过渡时间
```

### 设置持久化

```
Settings 文件位置:
  - 默认: EngineDir/config/editor_defaults.toml (引擎内置默认值)
  - 用户: UserConfig/editor/preferences.toml (用户个人偏好，覆盖默认值)
  - 项目: ProjectRoot/.duct/editor_settings.toml (项目级设置，最高优先级)

  加载优先级（后加载的覆盖先加载的）:
    1. 引擎内置默认值 (hardcoded + editor_defaults.toml)
    2. 用户偏好 (preferences.toml)
    3. 项目设置 (editor_settings.toml)

  加载时机:
    - 编辑器启动时一次性加载所有层
    - 运行时可通过 Preferences 面板修改并即时生效
    - 修改后标记对应文件为 dirty，退出时提示保存

  Preferences 面板:
    - 通过 Edit → Preferences 打开
    - 搜索/过滤 CVar 名称
    - 每个 CVar 显示: 名称 | 当前值 | 默认值 | 描述 | Reset 按钮
    - 修改即时生效（无需重启）
    - 可导出/导入 .toml 文件
```

### 主题/配色系统

```
编辑器配色方案:
  DuctStyle 结构:
    - 基于 ImGuiStyle 扩展
    - 额外颜色定义:

    colors:
      viewport_background:     #1A1A1A
      grid_color:              #333333
      grid_axis_x:             #FF4444 (红色 X 轴)
      grid_axis_y:             #44FF44 (绿色 Y 轴)
      grid_axis_z:             #4444FF (蓝色 Z 轴)
      selection_outline:       #FF8C00 (橙色选中高亮)
      gizmo_axis_x:            #FF0000
      gizmo_axis_y:            #00FF00
      gizmo_axis_z:            #0000FF
      gizmo_hover:             #FFFF00 (黄色悬停轴)
      prefab_override:         #4488FF (蓝色 Override 指示)
      prefab_added_component:  #44FF44 (绿色新增 Component)
      prefab_removed_component:#FF4444 (红色移除 Component)
      log_error:               #FF4444
      log_warning:             #FFAA00
      log_info:                #CCCCCC

  内置主题:
    - Dark (默认): 深灰色背景 + 亮色文字，适合长时间工作
    - Light: 浅色背景 + 深色文字，适合明亮环境
    - High Contrast: 高对比度，适合视力障碍用户

  自定义主题:
    - 用户可通过 Preferences 面板可视化编辑主题
    - 导出为 .ducttheme JSON 文件
    - 放置于 UserConfig/editor/themes/ 目录
```

---

## 多窗口支持

### 分离面板窗口

编辑器支持将任何面板拖出主窗口成为独立 OS 窗口：

```
Multi-Window 行为:
  - 拖拽面板 Tab 到主窗口外 → 创建新 SDL_Window
  - 新窗口的标题 = 面板名称
  - 新窗口关闭 → 面板回到主窗口的 DockSpace
  - 窗口最小化/最大化 → 面板内容正常渲染
  - 窗口状态持久化: 保存到布局配置中

  窗口层级:
    mainWindow: SDL_Window             // 主编辑器窗口
    auxWindows: SDL_Window[]           // 分离面板窗口

   每个窗口维护:
    - 独立的 ImGui Viewport 上下文
    - 独立的 Vulkan Swapchain
    - 共享的 VkDevice（所有窗口共用）
    - 独立的 RenderPass（每个 Swapchain 的格式可能不同，如 HDR vs SDR）

  Vulkan 多窗口资源管理:
    ┌────────────────────────────────────────────┐
    │ VkInstance                                 │
    ├────────────────────────────────────────────┤
    │ VkDevice (shared)                          │
    ├───────────────┬───────────────┬────────────┤
    │ MainWindow    │ AuxWindow 1   │ AuxWindow 2│
    │ VkSurfaceKHR  │ VkSurfaceKHR  │VkSurfaceKHR│
    │ Swapchain (3) │ Swapchain (3) │Swapchain(3)│
    │ RenderPass    │ RenderPass    │ RenderPass │
    │ Framebuffers  │ Framebuffers  │Framebuffers│
    ├───────────────┴───────────────┴────────────┤
    │ Shared Resources:                          │
    │  BindGroup pools/layouts                   │
    │  PipelineCache, Samplers                    │
    │  ImGui Font Atlas (单份纹理)               │
    └────────────────────────────────────────────┘

  窗口关闭策略:
    - 主窗口关闭 → 保存所有 → 退出编辑器（正常退出流程）
    - 辅助窗口关闭 → 仅该面板回到主 DockSpace（不退出编辑器）
```

### 多 Viewport（4-View 布局）

为关卡设计师提供的经典四视图布局：

```
4-View 布局:
  ┌───────────────┬───────────────┐
  │               │               │
  │  Perspective  │  Top (正交)    │
  │  (透视)       │  (俯视)       │
  │               │               │
  ├───────────────┼───────────────┤
  │               │               │
  │  Front (正交) │  Right (正交)  │
  │  (前视)       │  (右视)       │
  │               │               │
  └───────────────┴───────────────┘

  每个 Viewport 独立:
    - 独立的相机位置/方向
    - 独立的渲染设置（正交/透视、线框/实体）
    - 独立的 Gizmo 操作（在任一视图中移动 Gizmo）
    - 独立的 Viewport 覆盖层

  同步选项:
    - 可选 "同步相机": 透视相机旋转时，三个正交视图不跟随
    - 可选 "同步选择": 任选一个视图中的 Entity → 所有视图高亮

  切换:
    - 快捷键: Alt+1 (Perspective), Alt+2 (Top), Alt+3 (Front), Alt+4 (Right)
    - 工具栏按钮: "1-View" / "2-View" / "4-View"
```

### 窗口管理集成

```
EditorWindowManager:
  维护所有编辑器窗口的状态:
    - mainWindow: 主编辑器窗口
    - auxWindows: Map<WindowID, EditorWindowInfo>

    EditorWindowInfo:
      id: WindowID
      type: Main | AuxPanel | SecondViewport | FourView_Sub1...4
      sdlWindow: SDL_Window*
      imGuiContext: ImGuiContext*
      swapchain: Vulkan Swapchain handle

  SDL 事件路由:
    - 主线程 poll 所有窗口的 SDL 事件
    - 根据事件中的 windowId 路由到对应的 ImGui Context
    - 对每个窗口独立调用 ImGui::NewFrame() / ImGui::Render()

  DPI 变化处理 (多窗口场景):
    - 每个窗口可能在不同 DPI 的显示器上
    - DPI 变化时 → 重建该窗口的 Swapchain
    - 通知 ImGui 重建该窗口的字体 Atlas（如果 DPI 变化较大）
```

---

## Editor Startup & Project System

### 编辑器启动流程（原有内容，补充扩展）

```
1. 创建 Editor World（独立 ECS 实例）
2. 初始化 ImGui（Docking 分支）
3. 创建 Editor Entity（Camera、Grid、默认光源）
4. 注册 Editor Systems
5. 加载默认布局（面板位置/大小配置）
6. 进入主循环（Editor 特殊 Game Loop）：
   ┌─ 处理 SDL 事件
   ├─ 更新 Editor World（EditorCameraControl、Selection...）
   ├─ 更新游戏 World（仅在 Play Mode）
   ├─ 渲染 Editor Viewport
   ├─ 渲染 ImGui 面板
   └─ Swap buffers
```

### 项目发现与加载

编辑器以"项目"为工作单元。启动时进行项目发现：

```
Project Discovery 流程:
  1. 检查命令行参数:
     duct_editor.exe --project "D:/MyGame/MyGame.ductproj"
     → 直接加载指定项目

  2. 检查最近项目列表:
     UserConfig/editor/recent_projects.json
     → 若无命令行指定，加载最近使用的项目
     → 若最近项目已不存在，弹出 Project Browser

  3. 若以上都没有:
     → 弹出 Project Browser 对话框

Project Browser:
  ┌─ Recent Projects 列表（最近 10 个）
  ├─ Browse... 按钮（手动选择 .ductproj 文件）
  ├─ New Project... 按钮 → Project Creation Wizard
  └─ Open Empty (no project) 按钮 → 创建无项目的临时编辑环境

.ductproj v1 最小文件格式（当前已实现）:
  [project]
  version = 1
  id = "a1b2c3d4-..."
  name = "MyGame"
  content_root = "assets"
  default_scene = "scenes/main_menu.scene"
  engine_config = "engine.toml"
```

### 项目创建向导

```
Project Creation Wizard:
  Step 1 — 基本信息:
    - Project Name: [_____________]
    - Project Path: [D:/Projects/___] [Browse...]
    - (自动生成 ProjectId)

  Step 2 — 模板选择:
    - Empty Project (空项目，无初始资产)
    - First-Person Template (FPS 角色控制器 + 基础关卡)
    - Third-Person Template (TPS 角色控制器 + 基础关卡)
    - Blank Scene (空场景 + 默认光照)

  Step 3 — 渲染设置:
    - Render API: Vulkan (强制)
    - Antialiasing: TAA / MSAA 4x / None
    - Target FPS: 30 / 60 / 120 / 144 / Uncapped
    - Shadow Quality: Low / Medium / High / Ultra

  Step 4 — 确认与创建:
    显示汇总 → [Create Project]

  创建后:
    - 引擎版本/格式版本写入 .ductproj
    - 创建目录结构:
      ProjectRoot/
      ├─ MyGame.ductproj
      ├─ assets/
      │   ├─ scenes/
      │   ├─ textures/
      │   ├─ materials/
      │   ├─ meshes/
      │   ├─ scripts/
      │   ├─ audio/
      │   └─ prefabs/
      ├─ config/
      │   └─ engine.toml (项目级 CVar 覆盖)
      ├─ plugins/
      │   └─ (空，供插件 DLL 放置)
      └─ .duct/
          ├─ cache/
          ├─ autosave/
          └─ editor_layout.ini
```

### 引擎版本检查

```
版本兼容性:
  .ductproj 中的 engineVersion/manifest version 与当前引擎版本对比:
    - 完全匹配 (e.g., "0.1.0" == "0.1.0") → 正常加载
    - 次版本号不同 (e.g., "0.1.0" vs "0.2.0") → 警告但不阻止:
      "项目 MyGame 创建于 Duct Engine v0.1.0，当前为 v0.2.0。
       项目将自动升级。建议备份项目文件。"
    - 主版本号不同 (e.g., "0.x" vs "1.x") → 阻止加载:
      "项目 MyGame 需要 Duct Engine v0.x (当前为 v1.0.0)。
       请使用匹配的引擎版本或手动升级项目。"
```

### 最近项目列表

```
recent_projects.json:
  {
    "projects": [
      {
        "name": "MyGame",
        "path": "D:/Projects/MyGame/MyGame.ductproj",
        "lastOpened": "2025-03-15T14:30:00Z",
        "engineVersion": "0.1.0"
      },
      ...
    ],
    "maxEntries": 10
  }

  管理:
    - 每次打开项目 → 更新/添加到列表顶部
    - 项目路径不可访问 → 灰化显示 + "Missing" 标记（不自动删除）
    - 右键列表项 → "Remove from list" / "Open file location"
```

---

## Editor Extension / Plugin API

### 插件加载机制

```
Plugin 系统:
  插件格式: 动态链接库 (.dll / .so)
  加载位置: ProjectRoot/plugins/ 目录

  加载流程:
    1. 编辑器启动 → 扫描 .ductproj 中声明的 plugins 列表
    2. 对每个插件:
       a. 加载 DLL (dlopen / LoadLibrary)
       b. 查找导出函数: "duct_plugin_load" (必需)
       c. 查找导出函数: "duct_plugin_get_version" → 检查 API 版本兼容性
       d. 调用 duct_plugin_load(editorAPI) → 插件初始化

  API 版本检查:
    struct PluginVersion {
        uint32_t apiMajor;       // 主版本（不兼容的变更时递增）
        uint32_t apiMinor;       // 次版本（新增功能时递增）
        uint32_t engineMajor;    // 引擎主版本
        uint32_t engineMinor;    // 引擎次版本
    };

    兼容性规则:
      - apiMajor 必须完全匹配 → 否则拒绝加载
      - apiMinor 插件需求 <= 编辑器提供 → 否则警告但尝试加载
      - engineMajor/Minor 仅供参考（插件自行判断引擎特性可用性）

  卸载流程:
    1. 调用 duct_plugin_unload()（插件清理资源）
    2. 注销所有注册的扩展点
    3. 卸载 DLL
```

### 编辑器 API 接口

插件通过 `EditorAPI` 访问编辑器功能：

```
EditorAPI (传递给插件的接口指针):
  struct EditorAPI {
      // 版本
      uint32_t apiVersion;

      // ECS 访问
      World* (*GetEditorWorld)();
      World* (*GetSceneWorld)();

      // 面板注册
      void (*RegisterPanel)(const char* name, PanelCreateFunc createFunc, PanelDestroyFunc destroyFunc);
      void (*UnregisterPanel)(const char* name);

      // 菜单扩展
      void (*AddMenuItem)(const char* menuPath, const char* label, MenuCallback callback);
      void (*AddToolbarButton)(const char* label, const char* icon, ToolbarCallback callback);

      // 资产类型注册
      void (*RegisterAssetType)(const AssetTypeRegistration& reg);

      // Viewport 工具注册
      void (*RegisterViewportTool)(const ViewportToolRegistration& reg);

      // CVar 注册
      void (*RegisterCVar)(const CVarDesc& desc);

      // Undo/Redo
      void (*PushCommand)(std::unique_ptr<Command> cmd);

      // 日志
      void (*Log)(LogLevel level, const char* tag, const char* message);

      // 资产操作
      void (*ImportAsset)(const char* sourcePath, const char* targetPath);
      void (*ReimportAsset)(const char* assetPath);

      // VFS 访问
      VFS* (*GetVFS)();
  };
```

### 扩展点详解

#### 1. 自定义 ImGui 面板

```
面板注册:
  EditorAPI::RegisterPanel("My Custom Tool", MyPanelCreate, MyPanelDestroy);

  PanelCreateFunc:
    void* MyPanelCreate(EditorAPI* api) {
        auto panel = std::make_unique<MyPanelState>();
        // 订阅事件、注册资源等
        return panel.release(); // 所有权转交给 Editor，Destroy 回调负责回收
    }

  PanelDestroyFunc:
    void MyPanelDestroy(void* state) {
        std::unique_ptr<MyPanelState> panel(static_cast<MyPanelState*>(state));
        // 自动退订事件、释放资源
    }

  Panel 生命周期回调:
    void MyPanelRender(void* state) {
        auto* s = static_cast<MyPanelState*>(state);
        ImGui::Begin("My Custom Tool");
        // ImGui 绘制代码
        ImGui::End();
    }

  注册后的面板:
    - 出现在 Window 菜单中
    - 可停靠到 DockSpace 任何位置
    - 布局中的位置被持久化
    - 可分离为独立 OS 窗口
```

#### 2. 自定义资产类型处理器

```
AssetTypeRegistration:
  struct AssetTypeRegistration {
      const char* typeName;                    // "Terrain"
      const char** extensions;                 // {".ductterrain", nullptr}
      AssetImportFunc importFunc;              // .raw → .ductterrain
      AssetOpenFunc openFunc;                  // 自定义编辑器打开
      AssetThumbnailFunc thumbnailFunc;        // 缩略图生成
      const char* defaultIcon;                 // 占位图标名称
  };

  注册后:
    - Asset Browser 显示该类型
    - 拖放目标处理已注册的资产类型
    - 双击资产 → 调用 openFunc
    - 右键菜单 → 自定义选项
```

#### 3. 自定义 Viewport 工具

```
ViewportToolRegistration:
  struct ViewportToolRegistration {
      const char* name;                        // "Terrain Sculpt"
      const char* shortcut;                    // "Ctrl+T"
      void (*onActivate)(EditorAPI*);           // 工具激活时
      void (*onDeactivate)(EditorAPI*);         // 工具取消时
      void (*onViewportInput)(EditorAPI*, const ViewportEvent&);  // 鼠标/键盘事件
      void (*onViewportRender)(EditorAPI*);     // 自定义 GPU 渲染
  };

  ViewportEvent:
    - MouseMove, MouseDown, MouseUp, MouseWheel
    - KeyDown, KeyUp
    - 含 viewport 坐标 + 世界空间射线
```

#### 4. 菜单/工具栏扩展

```
扩展菜单:
  EditorAPI::AddMenuItem("File/Export", "Export as OBJ...", ExportOBJCallback);
  EditorAPI::AddMenuItem("Edit/My Plugin", "Do Something", DoSomethingCallback);
  EditorAPI::AddMenuItem("Window", "My Custom Panel", ToggleMyPanelCallback);

  → 出现在编辑器菜单栏的对应位置
  → 若菜单路径不存在，自动创建

扩展工具栏:
  EditorAPI::AddToolbarButton("Terrain Sculpt", "icon_terrain", ActivateTerrainTool);
  → 出现在 Toolbar 的自定义工具区域
```

---

## 编辑器 ECS 设计

编辑器本身是一个 ECS World，包含专用 Component 和 System：

### Editor Component

| Component | 用途 |
|-----------|------|
| `EditorCamera` | 编辑器自由相机参数（速度、灵敏度） |
| `Selected` | 当前选中标记（Tag Component） |
| `Gizmo` | Gizmo 类型 + 操作状态 |
| `EditorGrid` | 网格可视化参数 |
| `OutlineHighlight` | 选中物体高亮参数 |

### Editor System

| System | 职责 |
|--------|------|
| `EditorCameraControl` | 鼠标/键盘控制相机移动 |
| `SelectionSystem` | 处理点击选择、框选 |
| `GizmoSystem` | 渲染 + 处理 Gizmo 交互 |
| `UndoRedoSystem` | 监听 ECS 修改，自动记录 Command |
| `EditorRender` | 编辑器叠加层（网格、Gizmo、选中高亮） |

### Editor World 与 Scene World 的桥接

```
桥接机制:
  Editor System 需要访问 Scene World 中的 Entity 和 Component:

  1. Editor System 持有对 Scene World (entt::registry) 的引用
  2. SelectionSystem 查询 Scene World 的 Entity → 设置 Selected tag
  3. GizmoSystem 修改 Scene World Entity 的 Transform Component
  4. EditorRender 从 Scene World 读取 Mesh 数据渲染选中高亮

  两个 World 保持严格隔离:
    - Editor Entity (camera, grid, gizmo) 仅存在于 Editor World
    - Scene Entity (用户创建的) 仅存在于 Scene World
    - Editor System 运行在 Editor World 的 Tick 中
    - 但通过引用读写 Scene World 的数据
```

---

## 编辑器启动流程

```
1. 创建 Editor World（独立 ECS 实例）
2. 初始化 ImGui（Docking 分支）
3. 创建 Editor Entity（Camera、Grid、默认光源）
4. 注册 Editor Systems
5. 加载默认布局（面板位置/大小配置）
6. 进入主循环（Editor 特殊 Game Loop）：
   ┌─ 处理 SDL 事件
   ├─ 更新 Editor World（EditorCameraControl、Selection...）
   ├─ 更新游戏 World（仅在 Play Mode）
   ├─ 渲染 Editor Viewport
   ├─ 渲染 ImGui 面板
   └─ Swap buffers
```

### 主循环详细展开

```
Editor Game Loop (单帧详细):

  Input Phase:
    1. Timer.Tick() → 获取本帧 deltaTime
    2. EventBus.PollEvents() → 收集所有待处理事件
    3. 分发事件（按优先级）:
       a. ImGui 层 (priority 0) → 消费 UI 事件
       b. Input System (priority 100) → 更新设备状态快照
       c. Editor Hotkey System (priority 150) → 处理全局快捷键
       d. Editor Viewport (priority 200) → 处理 3D 交互

  Update Phase:
    4. 更新 Editor World:
       EditorCameraControl.System → 更新相机位置
       SelectionSystem → 处理拾取/框选
       GizmoSystem → 处理 Gizmo 交互
       UndoRedoSystem → 执行 ECB 中的命令

    5. 若处于 Play Mode:
       更新 Game World (PhysicsSystem, AISystem, ScriptSystem, ...)
       若处于 Pause Mode → 跳过此步

    6. 处理资产管线事件:
       - 缩略图加载完成回调
       - 资产导入完成回调
       - 脚本编译完成回调

  Render Phase:
    7. 开始 ImGui 帧:
       ImGui::NewFrame()
       DockSpace 渲染
       各面板的 ImGui 绘制

    8. 渲染 Viewport:
       a. EditorWorld::EditorRender.System → 渲染场景（Scene World Entity）
       b. 渲染 Gizmo 和选中高亮
       c. 渲染 Viewport 内 ImGui 覆盖层

    9. 渲染 ImGui 主面板层:
       ImGui::Render()
       提交 ImGui Draw Data 到 Vulkan

    10. Present:
        VkQueuePresentKHR()

  Post-Frame:
    11. FrameCleanupSystem → 清理帧分配器、释放临时的 GPU 资源
    12. Plugin::OnPostFrame() → 调用各插件的帧末回调
    13. 检查退出条件 (WindowClose 事件)
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 编辑器也是 ECS World | 复用 ECS 架构；编辑器 Camera、Gizmo 都是 Entity+Component |
| ImGui 而非 Qt/Web | 即时模式开发效率极高，与引擎紧密集成，无 IPC 开销 |
| 命令模式 Undo/Redo | 标准化、易扩展、与 ECS 修改天然契合 |
| Edit/Play 双 World 隔离 | 防止编辑中的修改污染运行状态，安全退出 |
| PIE 用序列化往返而非内存拷贝 | 确保 Play Mode 获得完全独立的 GPU 资源、Physics World 和 Lua VM；避免共享状态导致的非确定性行为 |
| 缩略图异步生成 + 磁盘缓存 | 避免阻塞主线程；缓存避免重复渲染（纹理缩略图成本 ~1ms vs ~50ms） |
| Prefab Override 而非直接修改模板 | 支持"一个模板、多个变体"的工作流；覆盖数据最小化存储 |
| DLL 插件 + 版本检查 | 支持第三方工具扩展；版本检查防止 ABI 不兼容的崩溃 |
| Scene Diff 检测避免不必要保存 | 减少 SSD 写入；避免 Git 中无实质变更的 diff |
| 资产删除依赖性检查 | 防止误删导致场景中 Entity 引用丢失；MissingAsset 占位比静默崩溃更好 |
| 编辑器 CVar 三层覆盖 | 引擎默认 < 用户偏好 < 项目设置，平衡团队协作与个人定制 |
| 多窗口共享 VkDevice | 避免多设备同步的复杂性；Vulkan 规范允许单设备多 Swapchain |
| 崩溃自动保存恢复 | 编辑器稳定性是生产力关键——丢失 5 分钟的工作意味着信心降低 |
| 面板分离为独立 OS 窗口 | 多显示器工作流的基础（如主视口在 4K 显示器、Inspector 在副屏） |
| ImGui 事件优先级最高 (0) | UI 必须优先消费输入——否则点击面板按钮可能同时触发 3D 选择或相机移动 |

---

## 被依赖

- `12-application.md` — 编辑器模式下的特殊 Game Loop（PIE 支持）
- `21-blueprint.md` — Blueprint Editor 面板由编辑器框架承载
- `20-material-editor.md` — 材质编辑器面板由编辑器框架承载
- `22-sequencer.md` — Sequencer 编辑器面板由编辑器框架承载
- `30-debugging.md` — 编辑器 Console 面板共享 Debugging 的 Console 后端
