# 编辑器 UI 地基实施文档（Editor UI Foundation）

> 文档性质：可分发给次级模型执行的任务计划 + 长线分层架构定义。
> 当前基线：L0–L5 实心（platform / rhi / vulkan / resource / scene / scene_renderer 均为 🟢/🟡 真实代码），
> `editor-app` 仅 8 行壳，`ui`(L9) 0 行。ImGui 尚未接入。
> 核心目标：把 ImGui 作为**工业级分层 UI 子系统**接入，先交付 editor v0 可运行闭环
> （DockSpace + Viewport 贴图 + 只读 Hierarchy/Inspector + 输入路由），并保证后续 Gizmo/选择/Undo/PIE
> 能在同一分层上逐层叠加，**不需要回头重构地基**。
> 约束来源：`AGENTS.md`、`docs/engineering/agent-coding-guidelines.md`、
> `docs/engineering/project-coding-overrides.md`、`docs/architecture/`、`docs/architecture/04-editor/11-editor.md`。

---

## 0. 关键事实核对（来自代码，非文档推断）

下列事实在编码前已逐条核实，是本计划"不会半路卡住"的依据：

| 编辑器 v0 依赖的承重前提 | 代码现状 | 来源 |
|---|---|---|
| 场景渲染到**离屏纹理**（viewport 嵌入面板的命门） | `SceneColor` 已建，usage = `ColorAttachment \| Sampled`，格式 `R16G16B16A16_SFloat` | `engine/application/scene_preview_render_path.cpp:480` |
| 鼠标拾取数学（ray / AABB / BVH / frustum） | `core/math/bvh.h`、`culling.h` 全有 | `engine/core/math/` |
| 稳定场景实体身份 SceneEntityId | scene v4 已落地（id 表 + 双向 remap + 父链按 id） | `engine/scene/` |
| RHI 绘制面是否足够自写 ImGui 后端 | `RHICommandList` 暴露 `Draw/DrawIndexed/SetVertexBuffer/SetIndexBuffer/BindDescriptorSet/PushConstants/SetViewport/SetScissor/BeginRendering/EndRendering` | `engine/rendering/rhi/rhi_command_list.h` |
| RHI 是否暴露裸 Vulkan 句柄 | **否**。无 `GetVkDevice` 之类逃生口；RHI 是纯抽象 | `engine/rendering/rhi/rhi_device.h` |
| render path 接入缝 | `IRenderPath`：`Tick / BuildFrameGraph / OnFramebufferResized / Shutdown` | `engine/application/render_path.h` |
| 窗口原生句柄 | `platform::Window::GetNativeHandle() -> Result<void*>`（SDL_Window\*） | `engine/platform/window.h:29` |
| ImGui 描述符 | Vulkan 后端 descriptor pool 固定 64（`kMaxDescriptorSetsV0`），ImGui 自写后端走 RHI，不受此限 | `engine/rendering/vulkan/vk_descriptor.cpp:141` |

**结论**：editor v0 依赖的承重件（身份、离屏 RT、拾取数学、RHI 绘制面）都是真实代码，唯一真缺口是 ImGui 接入本身。

---

## 1. 核心架构决策（已定，长线不回退）

### 1.1 ImGui 渲染走自写 RHI 后端

ImGui 官方 `imgui_impl_vulkan` 需要裸 `VkDevice/VkQueue/VkCommandBuffer/VkRenderPass`。本项目 RHI 是
**纯抽象**（无原生句柄逃生口）。若直接用官方后端，`duct_imgui_backend` 就必须依赖 `duct_vulkan` 具体后端，
或在 RHI 上开 `GetVkDevice()` 逃生口——两者都违反 `AGENTS.md` 的"never introduce reverse dependencies"
与"不要用 shortcut 架构凑里程碑"。

**决策**：自写 ImGui 渲染后端，只消费 `RHIDevice` / `RHICommandList` 抽象面。ImGui 的 draw list（顶点/索引/
裁剪矩形）已是后端无关的 CPU 数据，用现有 RHI 绘制面（`SetVertexBuffer/SetIndexBuffer/SetScissor/
BindDescriptorSet/PushConstants/DrawIndexed`）完全可渲染。代价是多写约 300–500 行渲染后端，换来：

- `duct_imgui_backend` 干净坐在 `duct_rhi` 之上，零反向依赖，层级纪律不破
- Vulkan/未来任何 RHI 后端无关——换后端不动 UI 层
- 字体 atlas、描述符走 RHI 的 `CreateTexture/CreateSampler/AllocateDescriptorSet`，不受 vulkan v0 的固定 64 池限制约束

### 1.2 v0 关闭 multi-viewport

ImGui multi-viewport（面板拖出成独立 OS 窗口，`ConfigViewportsEnable`）要求每窗口独立 swapchain，
把 Vulkan 复杂度抬一个量级，且非地基必需。**v0 开 docking、关 multi-viewport**；后者列入 v2+ 路线。

### 1.3 编辑器也是 ECS World

沿用 `docs/architecture/04-editor/11-editor.md` 既定设计：编辑器 Camera/Gizmo/Selection 都是 Entity+Component，
Editor World 与 Scene World 是两个独立 `entt::registry`，ID 空间隔离。v0 先不引入 Editor World，
只做只读面板；但分层与接口需为它预留（见 §2 framework 层）。

---

## 2. 分层架构（长线定义）

自底向上 6 层。每层一个 CMake 静态库目标，**只能依赖下层**（`AGENTS.md` 层级纪律）。
GPT 给的 6 层方向正确，本文据代码现状做了边界收紧：`duct_imgui_backend` 明确坐在 `duct_rhi` 之上而非 vulkan。

```text
L11  duct_editor               产品层：Hierarchy / Inspector / AssetBrowser / Viewport 面板装配 + 编辑器主循环
       │
L10  duct_editor_framework     编辑器框架：Panel/Dock 注册、Selection、Command/Undo、Shortcuts、Editor World 桥接
       │
 L9  duct_editor_ui            UI 语义层：Property 反射绘制、Toolbar、Tree、Table、Search、Theme
       │
 L8  duct_editor_widgets       专业控件：Gizmo(ImGuizmo)、Plot(ImPlot)、Node(imnodes)、Curve、CodeEditor
       │
 L7  duct_imgui_backend        ImGui 接入：Context、Fonts(freetype)、Style、SDL3 input、**自写 RHI renderer**
       │
       └── Dear ImGui / ImGuizmo / ImPlot / imnodes  (vcpkg / vendor)
```

> 注：上表 L7–L11 是 UI 子系统内部的相对栈序，不是引擎全局 L0–L12 层号。在引擎全局分层里，
> 整个 UI 子系统挂在 L9(`ui`)~L11(`editor`) 区间，且只向下依赖 `duct_rhi`(L2a)、`duct_platform`(L0)、
> `duct_scene`/`duct_scene_renderer`(L5)、`duct_resource`(L4)、`duct_core`(L1)。

### 2.1 各层职责与依赖

| 层目标 | 职责 | 依赖（仅下层 + 引擎横向接口） | vcpkg/vendor |
|---|---|---|---|
| `duct_imgui_backend` | ImGui context 生命周期；freetype 字体 atlas → RHI 纹理；DuctStyle；SDL3 事件→ImGui IO；**自写 RHI 渲染后端**（顶点/索引上传、scissor、DrawIndexed）；`WantCaptureMouse/Keyboard` 输出 | `duct_rhi`、`duct_platform`、`duct_core` | imgui[freetype,docking-experimental,sdl3-binding] |
| `duct_editor_widgets` | 无引擎语义的可复用专业控件：Gizmo、曲线、Plot、Node | `duct_imgui_backend`、`duct_core`(math) | imguizmo、implot、imnodes |
| `duct_editor_ui` | 引擎语义控件：基于 TypeRegistry 的 Property 反射绘制、AssetField、EnumCombo、Tree/Table/Search、Theme 管理 | `duct_editor_widgets`、`duct_core`(TypeRegistry)、`duct_resource` | — |
| `duct_editor_framework` | Panel/DockSpace 注册与持久化、Selection 上下文、Command/Undo 栈、Shortcuts、Editor World↔Scene World 桥接 | `duct_editor_ui`、`duct_ecs`、`duct_scene` | — |
| `duct_editor`(产品层) | 具体面板（Hierarchy/Inspector/AssetBrowser/Viewport）、编辑器主循环、菜单/工具栏装配 | `duct_editor_framework`、`duct_scene_renderer`、`duct_application` | — |

### 2.2 关键边界规则

- `duct_imgui_backend` **绝不** include 任何 `engine/rendering/vulkan/*` 头，只认 `engine/rendering/rhi/*`。这是本分层最重要的一条纪律，CI/review 必须守住。
- `duct_editor_widgets` 不依赖 ECS/Scene/Resource——它是"纯 UI 控件库"，可被任何上层复用，不绑引擎语义。
- 引擎语义（TypeRegistry 反射、资源句柄、ECS）只能从 `duct_editor_ui` 起向上出现。
- 产品层 `duct_editor` 是唯一可同时见到"渲染 + ECS + UI"的层，对应 `11-editor.md` 的双 World 装配点。

---

## 3. v0 交付范围（最小可用闭环）

v0 **只做地基**，不碰 PIE / Prefab / 插件 / 多窗口 / 自动保存 / Gizmo / Undo。目标是一个能停靠、
能看到场景、能只读检视实体的真编辑器骨架。完成判据：

1. `duct_editor` 启动 → 一个开了 docking 的主窗口 + DockSpace。
2. "Viewport" 面板用 `ImGui::Image` 显示现有 `SceneColor` 离屏纹理（场景实时渲染进面板）。
3. 只读 "Scene Hierarchy" 面板：读 SceneWorld + SceneEntityId，树形展示实体。
4. 只读 "Inspector" 面板：选中实体后显示其 Component（基于 TypeRegistry 反射，只读）。
5. 输入路由：`WantCaptureMouse/Keyboard` 优先级正确——鼠标在面板上时不触发相机/拾取。
6. 关闭窗口稳定退出，无 Vulkan 校验层报错、无泄漏告警。

v0 **明确不做**（防止次级模型自作主张扩张）：Gizmo、选择命令化、Undo/Redo、框选、拾取、
Play 模式、Prefab、Asset Browser 缩略图、主题编辑、多窗口、自动保存、命令行项目系统。

---

## 4. 任务包（按依赖顺序，逐包可交付）

每个任务包必须交付：**变更清单 + API 清单 + 验证命令 + 未完成项**（沿用 `post-math-roadmap.md` 协议）。
强生命周期链路（imgui_backend / render path 接入）**不可多模型并行抢改**。

### E0 — 依赖与目标骨架（不写实现）

- 单独成任务修改 `vcpkg.json`：加入 `imgui`（features：`freetype`、`docking-experimental`、
  `sdl3-binding`、`vulkan-binding`）、`imguizmo`。**v0 暂不加** `implot`、`imnodes`（等 widgets 层用到再加）。
  > 注：虽然走自写 RHI 后端，仍勾 `vulkan-binding`/`sdl3-binding` 以备对照与 SDL 输入辅助；
  > 但 `duct_imgui_backend` 的渲染实现不得 include vulkan binding 头。
- 建 5 个空 CMake 静态库目标（`duct_imgui_backend` … `duct_editor`），按 §2.1 连好 `target_link_libraries`
  依赖方向，每个只放一个占位 `.h/.cpp`，能编译过。
- archmap：在 `docs/architecture/` 为新模块补/改 front-matter（layer、depends_on、cmake_targets、standards），
  跑 `archmap check`、`archmap generate`、`archmap check --generated`、`pytest tools/archmap/tests`。
- **验证**：`cmake --preset debug-vcpkg` 配置通过，新目标全部能编译。
- **不做**：任何 ImGui 调用、任何渲染。

### E1 — `duct_imgui_backend`：context + 字体 + 自写 RHI 渲染后端

- ImGui context 生命周期（Create/Destroy），`ConfigFlags |= DockingEnable`，**不开** ViewportsEnable。
- freetype 字体 atlas → 通过 `RHIDevice::CreateTexture` 上传为 RHI 纹理 + `CreateSampler` + `AllocateDescriptorSet`。
- 自写渲染后端：每帧把 ImGui draw data 的顶点/索引写入 RHI buffer（`CreateBuffer`/`WriteBuffer`，可增长），
  遍历 cmd list：`SetScissor` + `BindDescriptorSet`(字体/纹理) + `PushConstants`(投影矩阵) + `DrawIndexed`。
  专用 graphics pipeline（ImGui 顶点格式：pos/uv/col）。
- SDL3 事件 → ImGui IO（鼠标/键盘/滚轮/文本/DPI）。暴露 `WantCaptureMouse()/WantCaptureKeyboard()`。
- 错误全走 `Result<T>`，无静默回退。**绝不 include `engine/rendering/vulkan/*`。**
- **验证**：新增最小测试或在 `editor-app` 临时画一个 `ImGui::ShowDemoWindow`，肉眼确认无校验层报错；
  关窗无泄漏。
- **未完成项预留**：multi-viewport、CJK/Icon 字体合并 atlas（v0 先单字体）。

### E2 — render path 接入：ImGui pass 挂进帧

- 在 `engine/application` 侧新增"editor render path"或扩展现有 path：实现 `IRenderPath`，
  在 `BuildFrameGraph` 里于场景 pass 之后追加一个 ImGui pass（Load=Load，画到 swapchain）。
- 帧序：场景渲染到 `SceneColor`(离屏) → swapchain pass 内 DockSpace + 面板 → ImGui draw。
- `OnFramebufferResized` 正确转发给 ImGui display size。
- **验证**：`editor-app` 跑起来，DockSpace + demo window 能停靠、能拖动；resize 窗口不崩。

### E3 — Viewport 面板贴图

- 把 `SceneColor`（`Sampled` 已就绪）的 RHI 纹理句柄注册成 ImGui 纹理 ID，在 "Viewport" 面板用 `ImGui::Image` 显示。
- 面板尺寸变化 → 通知 render path 重建 `SceneColor` 到面板分辨率（而非 swapchain 分辨率）。
- viewport 区域内的鼠标才视为"可能交给相机/拾取"（v0 仅占位，不实际接相机）。
- **验证**：面板里能看到实时渲染的场景；缩放面板分辨率跟随。

### E4 — 只读 Hierarchy + Inspector（`duct_editor_ui` + `duct_editor`）

- `duct_editor_ui`：基于 `core/TypeRegistry` 写默认反射属性绘制（float/int/bool/string/枚举/float3 等），**只读模式**。
- `duct_editor`：Hierarchy 面板读 SceneWorld，按 SceneEntityId + 父链渲染树；点击设置"当前选中"（纯 UI 态，
  不进 ECS）；Inspector 读选中实体的 Component 走反射绘制。
- **验证**：加载一个已有测试场景，Hierarchy 显示实体树，点选后 Inspector 列出 Component 值。
- **未完成项预留**：可编辑属性 → 走 Command（E5+，本 v0 不做）。

### E5 — 输入路由收口

- 事件分发：ImGui 优先（priority 0）；`WantCaptureMouse/Keyboard` 为真时停止向下传播；
  否则才进 viewport 区域逻辑。对齐 `11-editor.md` 的事件优先级表（仅 ImGui + viewport 两级，
  Input System/Gameplay 留空位）。
- **验证**：鼠标在面板上点击不会"穿透"到 viewport；焦点在 Inspector 输入框时键盘不触发全局快捷键。

---

## 5. 目录与命名约定

沿用项目既有约定（`AGENTS.md` Code Conventions）：

```text
engine/ui/                          # L9 引擎全局层目录；UI 子系统根
  imgui_backend/                    # → duct_imgui_backend
    imgui_context.h/.cpp
    imgui_font_atlas.h/.cpp
    imgui_rhi_renderer.h/.cpp        # 自写 RHI 渲染后端（核心）
    imgui_sdl_input.h/.cpp
    CMakeLists.txt
  editor_widgets/                   # → duct_editor_widgets
  editor_ui/                        # → duct_editor_ui
  editor_framework/                 # → duct_editor_framework
editor-app/                         # → duct_editor（产品层，已存在 8 行壳，在此扩展）
```

- 命名空间：`duct::imgui_backend`、`duct::editor_widgets`、`duct::editor_ui`、`duct::editor_framework`、`duct::editor`。
- 文件 `snake_case.h/.cpp`；类型 `PascalCase`；私有状态 `camelCase_`；常量 `kPascalCase`。
- 所有 fallible 操作返回 `Result<T>`；公共头自包含。
- 具体目录落点（`engine/ui/` 下还是平铺）以编码时 `module-registry` 与现有 `engine/` 结构为准，
  E0 任务确认后写回本节。

## 6. 风险与承重缺口对照

| 风险 | 触发信号 | 处置 |
|---|---|---|
| 自写 RHI 后端的 buffer 增长/帧间同步 | 顶点数超初始容量、多帧 in-flight 改同一 buffer | 后端内部按帧 ring 或重建增长；复用 vulkan 已有 in-flight 机制，**不**在 UI 层重造同步原语 |
| `SceneColor` 当前绑定 swapchain 尺寸 | viewport 面板分辨率 ≠ 窗口 | E3 让 `SceneColor` 跟随面板尺寸重建（`EnsureSceneColor` 已是按尺寸惰性重建，改驱动来源即可） |
| ImGui 描述符与 vulkan 固定 64 池 | 纹理种类增多 | UI 走 RHI `AllocateDescriptorSet`，不共享 vulkan v0 的 64 池；若 RHI 层也受限，列入 RHI 描述符增长任务（属 3c 承重缺口，不在本计划扩张） |
| 跨编译器 type hash（反射绘制依赖 TypeRegistry） | 换编译器 / 长期保存 | 属已知 3c 承重缺口；v0 反射绘制只读、不持久化，暂不触发 |
| 多模型抢改强生命周期链路 | E1/E2 并行 | imgui_backend 与 render path 接入串行单模型推进 |

## 7. 不在本计划内（明确边界）

以下属 `docs/architecture/04-editor/11-editor.md` 的终态设计，**不在 UI 地基范围**，待地基稳定后单独立计划：
PIE / Prefab 工作流 / 插件 DLL API / 多窗口与 4-View / 自动保存与崩溃恢复 / 命令行项目系统 /
缩略图异步管线 / 主题可视化编辑 / Sequencer / Blueprint / Material Editor（L10）。

`implot` / `imnodes` 仅在 `duct_editor_widgets` 实际需要 Plot/Node 控件时再加入 `vcpkg.json`，不提前引入。

---

## 8. 推进顺序总览

```text
E0 依赖+目标骨架（archmap 同步）
  -> E1 duct_imgui_backend：context + 字体 + 自写 RHI 渲染后端   ← 强生命周期，单模型
  -> E2 render path 接入 ImGui pass                              ← 强生命周期，单模型
  -> E3 Viewport 面板贴 SceneColor
  -> E4 只读 Hierarchy + Inspector（反射绘制）
  -> E5 输入路由收口
  => editor v0 闭环：能停靠 / 能看场景 / 能只读检视实体
```

完成 v0 后的下一台阶（非本计划）：Editor World + Selection 命令化 + Gizmo（ImGuizmo，widgets 层已就位）
+ 拾取（core 数学已就位）+ Undo/Redo。这些都在本分层之上叠加，不回改地基。

