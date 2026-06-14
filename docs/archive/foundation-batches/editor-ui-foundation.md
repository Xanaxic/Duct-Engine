# 编辑器 UI 地基实施文档（Editor UI Foundation）

> 文档性质：可分发给次级模型执行的任务计划 + 长线分层架构定义。
> 当前基线：core(L0)、platform/job-system(L1)、rendering-rhi/vulkan/frame_graph(L2)、
> resource/post-processing(L4)、scene/scene_renderer(L5) 均为 🟢/🟡 真实代码，
> `editor-app` 仅 8 行壳，`ui`(L9) 0 行。ImGui 尚未接入。
> 核心目标：把 ImGui 作为**工业级分层 UI 子系统**接入，先交付 editor v0 可运行闭环
> （DockSpace + Viewport 贴图 + 只读 Hierarchy/Inspector + 输入路由），并保证后续 Gizmo/选择/Undo/PIE
> 能在同一分层上逐层叠加，**不需要回头重构地基**。
> 接入 ImGui 前还卡在一组**小而明确**的地基缺口上（目标命名冲突、Application render-path 装配契约、
> Application 事件路由契约、swapchain 单 pass、HDR→LDR viewport 纹理、RHI 固定 64 descriptor 池、
> RHI alpha blending、RHI frame-resource/in-flight 生命周期、ImGui 顶点/索引格式适配与纹理 ID/descriptor 生命周期、
> type-erased 组件访问、reflection context ownership、CameraComponent coverage、platform text/DPI/IME 事件与启停、
> Linux shader validation gate）——已在 §0 缺口表逐条核实，
> 并前置进对应任务包，**不靠任何 shortcut 假设**。
> 约束来源：`AGENTS.md`、`docs/engineering/agent-coding-guidelines.md`、
> `docs/engineering/project-coding-overrides.md`、`docs/architecture/`、`docs/architecture/04-editor/11-editor.md`。

---

## 0. 关键事实核对（来自代码，非文档推断）

下列事实在编码前已逐条核实，是本计划"不会半路卡住"的依据：

**承重件——已是真实代码（可直接依赖）**

| 编辑器 v0 依赖的承重前提 | 代码现状 | 来源 |
|---|---|---|
| 场景渲染到**离屏纹理** | `SceneColor` 已建，usage = `ColorAttachment \| Sampled`，格式 `R16G16B16A16_SFloat`(HDR) | `engine/application/scene_preview_render_path.cpp:71,480` |
| 鼠标拾取数学（ray / AABB / BVH / frustum） | `core/math/bvh.h`、`culling.h` 全有 | `engine/core/math/` |
| 稳定场景实体身份 SceneEntityId | scene v4 已落地（id 表 + 双向 remap + 父链按 id） | `engine/scene/` |
| RHI 绘制面是否足够自写 ImGui 后端 | `RHICommandList` 暴露 `Draw/DrawIndexed/SetVertexBuffer/SetIndexBuffer/BindDescriptorSet/PushConstants/SetViewport/SetScissor/BeginRendering/EndRendering` | `engine/rendering/rhi/rhi_command_list.h` |
| RHI 是否暴露裸 Vulkan 句柄 | **否**。无 `GetVkDevice` 之类逃生口；RHI 是纯抽象 | `engine/rendering/rhi/rhi_device.h` |
| render path 接入缝 | `IRenderPath`：`Tick / BuildFrameGraph / OnFramebufferResized / Shutdown` | `engine/application/render_path.h` |
| 窗口原生句柄 | `platform::Window::GetNativeHandle() -> Result<void*>`（SDL_Window\*） | `engine/platform/window.h:29` |

**承重缺口——v0 必须先补的小地基（不是"已经够用"，编码前已逐条核实）**

| 缺口 | 代码现状（核实） | 影响的任务 | 处置 |
|---|---|---|---|
| 目标名 `duct_editor` 已被占用 + L11/L12 分界 | `editor-app/CMakeLists.txt:1` 已 `add_executable(duct_editor …)`；`IRenderPath` 属 L12 `duct_application`（`render_path.h`），editor 是 L11，archmap 禁止 L11→L12（`checks.py:75`） | E0 | 拆 L11 `duct_editor_panels`(纯面板) + L12 `duct_editor_app`(render path/装配)；可执行 `duct_editor` link app（见 §2.1） |
| Application 无外部 render-path 注入契约 | `ApplicationDesc` 只有 `configPath/enableRendering`；`application.cpp` 内部 `CreateRenderPath()` 只认 `clear/triangle/textured_quad/scene`；`engine/application/internal/application_internal.h` 明确非 public API | E0/E2 | 在 `duct_application` 补 public render-path factory 注入点；editor 只通过 public API 注入 `EditorRenderPath`，禁止 include/copy `engine/application/internal/application_internal.h`（见 §1.8、E0/E2） |
| Application 无事件路由 public contract | `game_loop.cpp:32-46` 在 render path 前直接 `Input.ApplyEvent()` 并处理 Esc；`IRenderPath` 只有 `Tick/BuildFrameGraph/OnFramebufferResized/Shutdown`，无事件入口 | E0/E5 | 在 `duct_application` 补 public event-routing hook，调用点在 `Input.ApplyEvent()` 前；quit/close/resize 为系统事件不可吞，Esc/default shortcut 才受路由影响（见 §1.9、E0/E5） |
| swapchain 只支持单 pass | `vk_command_list.cpp:140-141` swapchain 分支 `oldLayout=UNDEFINED`、`finalLayout=PRESENT_SRC_KHR` 写死；`:199` 强制 swapchain 必须 end in Present | E2 | 不靠 Load=Load 叠加；走"tonemap+ImGui 同一 swapchain scope"或先扩 RHI（见 §1.4、E2） |
| viewport 贴图会显示未 tonemap 的 HDR | SceneColor 是 `R16G16B16A16_SFloat`；tonemap 直接写 swapchain（`tonemap_pass.cpp:252` `finalState=Present`），无 LDR sampled 中间纹理 | E2 | 新增 `ViewportColor`(LDR, `Sampled`) 中间纹理，tonemap 改写它；该 foundation 必须先于 editor render path 使用 viewport texture（见 §1.5、E2） |
| RHI descriptor 仍是固定 64 池 | `vk_device.cpp:2152` `AllocateDescriptorSet` 走同一 lazy 池，`vk_descriptor.cpp:141/154` `maxSets=64` | E1 | v0 明确只占少量固定 descriptor（字体 + viewport），列预算；growable pool 属 RHI 承重缺口，不在本计划扩张（见 §1.1 descriptor 预算） |
| RHI pipeline 无 alpha blending contract | `GraphicsPipelineDesc` 无 blend state；`vk_pipeline.h` 注释 v0 no blending；`vk_pipeline.cpp` 固定 `blendEnable = VK_FALSE` | E1 | 先补最小 `ColorBlendState`/alpha blend preset 并映射 Vulkan；ImGui pipeline 显式启用标准 alpha blend（见 §1.1 blend foundation） |
| RHI frame-resource/in-flight 生命周期不公开 | `RHIDevice` 只有 `BeginFrame/SubmitAndPresent` 与资源 API；`RHISwapchain` 只暴露 query；Vulkan frame slot 是 backend-private；descriptor update/free 立即执行 | E1/E3 | 补最小 `FrameResourceContext`/frame slot public contract；UI 动态 buffer 与 texture descriptor 按 frame slot 管理，不 update/free GPU 可能仍在用的资源（见 §1.1 frame resource contract） |
| ImGui draw data 与当前 RHI vertex/index 格式不完全匹配 | `VertexFormat` 只有 `Float32*`；`SetIndexBuffer`/`DrawIndexed` 当前只支持 `uint32` index | E1 | v0 不扩 RHI 格式；backend CPU repack `ImDrawVert` 到 float 属性，并把 `ImDrawIdx` 转成 `uint32` 上传（见 §1.1 格式适配） |
| 无 type-erased 组件访问 | `ecs/world.h:67-98` 只有模板 `GetComponent<T>`/`TryGetComponent<T>`；`registry_` 私有；`TypeRegistry` 有 `PropertyInfo.offset/size/typeHash`（`type_registry.h:75-91`）但无 `(entity,typeHash)→组件基址` 入口 | E4 | 新增极小 `ComponentInspectorRegistry`（只读 type-erased accessor），见 §1.6、E4 |
| reflection registry owner/lifetime 未定义 | `ApplicationRuntimeState`/`EngineContext` 都没有 `TypeRegistry`；`TypeRegistry` 是显式对象 API，不是全局服务 | E4 | 在 editor framework/app 边界定义 `EditorReflectionContext` owner，启动时注册组件 metadata/accessor；`ComponentInstanceView` 只允许 frame-local borrowed pointer（见 §1.6、E4） |
| 当前真实 preview scene 的 CameraComponent 未纳入 Inspector foundation | `engine/camera/camera_component.h:14` 定义真实 v0 `CameraComponent`；`scene_preview_render_path.cpp:413-423` 会创建 camera entity 并添加该组件；当前 header 无反射注册 | E4 | 在 `duct_camera` 提供正式 reflection/accessor 注册 helper，editor framework 合法依赖并注册；未知组件显式 unsupported，不静默跳过（见 §1.6、E4） |
| platform event 无 text/DPI/IME 启停 | `platform/event.h:11-23` 无 `TextInput`/DPI；`engine/platform/sdl3/sdl3_event_converter.cpp` 只转 key/mouse/wheel；`Window` 无 `StartTextInput/StopTextInput/TextInputActive/SetTextInputArea` 抽象 | E1 | 扩 `EventType`、converter 0..N event contract、Window text-input lifecycle API，见 §1.7、E1 |
| Linux GCC/Clang gate 可在未验证 shader 时通过 | `run_wsl_linux_verification.ps1:119-123` 只跑 configure/build/include-boundary/CTest；Linux presets 未设 `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS`；shader tools 缺失时 test 可 disabled | E0/E1 | E0 硬化 WSL script/presets：强制 shader tools，显式 build/run `duct_validate_shaders`，tools 缺失即阻塞（见 §4 E0） |

**结论**：editor v0 的渲染/身份/数学承重件是真实代码；但接入 ImGui 还卡在这些**小而明确**的地基缺口上。本计划把它们全部前置到对应任务包，**不靠任何 shortcut 假设**（不假设 Application 会神奇加载 editor render path、不假设 render path 能事后拦截已消费输入、不假设 Load=Load 可叠加、不假设 RHI 不受池限、不假设无 blend 的 pipeline 能正确画 ImGui、不假设 descriptor/buffer 可以在 in-flight 时随便 update/free、不假设 HDR 纹理能直接当 UI 贴图、不假设 ImDrawVert 原始布局可直接绑定、不把 raw TextureHandle 当稳定 ImTextureID、不把 reflection registry 当隐式全局、不跳过真实 CameraComponent、不把未验证 shader 的 Linux pass 当完成）。

---

## 1. 核心架构决策（已定，长线不回退）

### 1.1 ImGui 渲染走自写 RHI 后端

ImGui 官方 `imgui_impl_vulkan` 需要裸 `VkDevice/VkQueue/VkCommandBuffer/VkRenderPass`。本项目 RHI 是
**纯抽象**（无原生句柄逃生口）。若直接用官方后端，`duct_imgui_backend` 就必须依赖 `duct_vulkan` 具体后端，
或在 RHI 上开 `GetVkDevice()` 逃生口——两者都违反 `AGENTS.md` 的"never introduce reverse dependencies"
与"不要用 shortcut 架构凑里程碑"。

**决策**：自写 ImGui 渲染后端，只消费 `RHIDevice` / `RHICommandList` 抽象面。ImGui 的 draw list（顶点/索引/
裁剪矩形）已是后端无关的 CPU 数据；当前 RHI 的 command surface（`SetVertexBuffer/SetIndexBuffer/SetScissor/
BindDescriptorSet/PushConstants/DrawIndexed`）已经够承载 ImGui draw calls，但 E1 必须先补齐下方明确列出的
blend、font upload、texture-id/descriptor 生命周期小地基。代价是多写约 300–500 行渲染后端，换来：

- `duct_imgui_backend` 干净坐在 `duct_rhi` 之上，零反向依赖，层级纪律不破
- Vulkan/未来任何 RHI 后端无关——换后端不动 UI 层
- 字体 atlas、descriptor、texture id 走 RHI + backend registry；上传走 `WriteBuffer + CopyBufferToTexture`

> ⚠️ **descriptor 预算（已核实）**：`RHIDevice::AllocateDescriptorSet`（`vk_device.cpp:2152`）走的是**同一个** lazy
> 创建的 Vulkan 池，`maxSets = 64`（`vk_descriptor.cpp:141/154`）。自写后端**并不**绕开此限。因此 v0 明确约束
> ImGui 只暴露**固定少量** `UiTextureId`：字体 atlas 1 个 + ViewportColor 贴图 1 个。实际
> `DescriptorSetHandle` 预算是 `FrameResourceContext.framesInFlight * 2`，每个 frame slot 给 font/viewport
> 各一套 descriptor set。asset 缩略图等"按需大量纹理"的需求**排除在 v0 之外**。
> 若后续 UI 纹理种类增长触顶，属 RHI"growable descriptor pool"承重缺口，单独立项，
> **不在本计划内扩张**。

> **draw-data 格式适配（已核实）**：当前 `rhi::VertexFormat` 只有 `Float32/Float32x2/Float32x3/Float32x4`
>（`rhi_types.h:40-45`），Vulkan 映射也只支持这些 float 格式（`vk_common.h:247-258`）；
> `RHICommandList::SetIndexBuffer/DrawIndexed` 当前是 **uint32 index only**（`rhi_command_list.h:117-137`）。
> v0 **不扩 RHI VertexFormat/IndexType**。`duct_imgui_backend` 每帧 CPU repack：
> `ImDrawVert.pos -> Float32x2`、`uv -> Float32x2`、`col(ImU32) -> Float32x4(0..1)`，并把所有
> `ImDrawIdx` 转成 `std::uint32_t` index upload buffer 后再调用 `DrawIndexed`。转换失败、容量溢出或
> 非法 draw command 必须走 `Result` error，不允许静默截断或 fallback。

> **alpha blend foundation（已核实）**：当前 `GraphicsPipelineDesc` 无 blend state，`VulkanGraphicsPipeline`
> v0 注释为 no blending，`vk_pipeline.cpp` 固定 `blendEnable = VK_FALSE`。ImGui 字体边缘、窗口背景 alpha、
> dock UI 都依赖 alpha blending；没有这个 contract，UI 会渲染错误。E1 必须先扩 RHI 最小颜色混合：
> `ColorBlendState`（或等价 preset）支持 disabled 与标准 alpha blend。标准 alpha blend 映射为
> `srcColor=SrcAlpha, dstColor=OneMinusSrcAlpha, colorOp=Add, srcAlpha=One, dstAlpha=OneMinusSrcAlpha,
> alphaOp=Add`，并保持默认 disabled 以不改变现有 pipelines。Vulkan backend 映射到
> `VkPipelineColorBlendAttachmentState`，加 validation/test 覆盖。`duct_imgui_backend` 的 pipeline 必须显式启用。

> **shader artifact contract（已核实）**：repo shader contract 要求 runtime 加载 committed `.spv`，每个
> `.vert.glsl` / `.frag.glsl` 都有同目录 `.spv`，并通过 `duct_validate_shaders`。E1 新增 ImGui shader 时必须
> 提交 `shaders/imgui/imgui.vert.glsl`、`shaders/imgui/imgui.frag.glsl` 及匹配 `.spv`，backend 只加载 committed
> `.spv`，不在运行时编译 shader。

> **字体 atlas 上传 contract（已核实）**：RHI 写纹理不能只 `CreateTexture`。E1 用
> `ImFontAtlas::GetTexDataAsRGBA32` 得到 RGBA8 数据，创建 `rhi::Format::R8G8B8A8_UNorm`、
> usage `Sampled | TransferDst` 的 atlas texture；创建 `CpuToGpu | TransferSrc` staging buffer，
> `WriteBuffer` 后 `CopyBufferToTexture` 上传，再创建/更新 sampler + descriptor set。漏 `TransferDst`、
> 直接把 CPU 指针塞 descriptor、或运行时静默 fallback 都禁止。

> **ImTextureID / descriptor 生命周期 contract（已核实）**：RHI draw bind 的是 `DescriptorSetHandle`，descriptor
> image 写入需要 `TextureHandle + SamplerHandle`；RHI handles 是 generation/index 非 owning 句柄。不能把
> raw `TextureHandle` 直接塞进 `ImTextureID` 当长期 contract。`duct_imgui_backend` 必须拥有一个
> `ImGuiTextureRegistry` / `UiTextureId`：注册 texture+sampler 时创建或更新 descriptor set，记录 texture/sampler
> handle generation，返回稳定 small id 给 `ImTextureID`；draw 时解析 id 并绑定 descriptor set。ViewportColor resize
> 时更新该 id 的 descriptor 或显式释放旧 id；解析失败返回 `Result::Err`，不画错图、不静默 fallback。

> **frame-resource / in-flight 生命周期 contract（已核实）**：当前 RHI public API 没有 frame slot / max-frames
> token；`RHISwapchain` 只暴露 image query，Vulkan frame slot 是 backend-private；descriptor update/free 是立即操作。
> 因此 E1 必须补最小 RHI frame resource contract（命名按代码风格）：`FrameResourceContext`
> 暴露当前 frame slot、frames-in-flight 数量与 frame serial，并保证只在 `BeginFrame()` 成功后到
> `SubmitAndPresent()/AbortFrame()` 前有效。`duct_imgui_backend` 的动态 vertex/index buffer 必须按 frame slot
> 拥有独立 buffer 或 allocation，**只写当前已由 RHI fence 回收的 slot**。`UiTextureId` 对每个 frame slot
> 持有独立 descriptor set；resize 时只更新当前安全 slot，其余 slot 懒更新到下次被 RHI 回收后再写。旧 texture/sampler
> 走既有 RHI deferred destruction；descriptor set v0 因预算固定且数量极少，优先保留到 backend shutdown，
> 不在 in-flight 中 free/update 同一 set。`03h-frame-resources-sync.md` 已明确禁止用 `WaitIdle()` 解决常规
> frame-resource 复用、upload retirement 或 descriptor recycle；因此 E1 **必须**交付 public
> `FrameResourceContext` 与对应测试。若无法交付，E1 是 blocker，不允许用 `WaitIdle()` 替代。
> `WaitIdle()` 只允许 shutdown、swapchain recreate、显式 emergency/debug 路径。

### 1.2 v0 关闭 multi-viewport

ImGui multi-viewport（面板拖出成独立 OS 窗口，`ConfigViewportsEnable`）要求每窗口独立 swapchain，
把 Vulkan 复杂度抬一个量级，且非地基必需。**v0 开 docking、关 multi-viewport**；后者列入 v2+ 路线。

### 1.3 编辑器也是 ECS World

沿用 `docs/architecture/04-editor/11-editor.md` 既定设计：编辑器 Camera/Gizmo/Selection 都是 Entity+Component，
Editor World 与 Scene World 是两个独立 `entt::registry`，ID 空间隔离。v0 先不引入 Editor World，
只做只读面板；但分层与接口需为它预留（见 §2 framework 层）。

### 1.4 帧合成路径（已定）：HDR scene → LDR viewport texture → ImGui swapchain pass

这是本计划渲染侧的核心决策，直接对应已核实的 swapchain 单 pass 约束（`vk_command_list.cpp:140-141,199`）。
**不依赖 "scene pass 之后再追加一个 Load=Load swapchain pass"**——当前 RHI 的 swapchain target 旧布局写死
`UNDEFINED`、final 写死 `PRESENT_SRC_KHR`，二次 BeginRendering 会丢弃首个 pass 的内容且与实际布局不符，
Vulkan 校验层必报错。

v0 帧序固定为：

```text
1. scene pass        → 渲染到 SceneColor (HDR, 离屏 ColorAttachment|Sampled)
2. tonemap pass      → 采样 SceneColor，写到 ViewportColor (LDR, 离屏 Sampled)   ← §1.5 新增中间纹理
3. swapchain pass    → 唯一一个画到 swapchain 的 pass：DockSpace + 所有面板 +
                       Viewport 面板内 ImGui::Image(ViewportColor) + ImGui draw，finalState=Present
```

关键点：**整个 ImGui 在唯一一个 swapchain rendering scope 内完成**，swapchain 仍是"单 pass、clear→draw→present"，
完全落在现有 RHI contract 内，不需要扩 RHI。若将来要做 "3D 场景直接铺满 swapchain 背景 + ImGui 叠加" 的无面板模式，
才需要扩 RHI 的 swapchain 多 pass load/layout contract——那是 v1+，不在 v0。

### 1.5 新增 `ViewportColor`：tonemap 的 LDR sampled 输出（不把 HDR 当 UI 贴图）

已核实：`SceneColor` 是 `R16G16B16A16_SFloat`(HDR)，现有 tonemap pass 直接写 swapchain
（`tonemap_pass.cpp:252` `finalState=Present`）。若按旧描述把 `SceneColor` 直接 `ImGui::Image`，面板里会显示
**未 tonemap 的 HDR 原始值**（过曝/错色）。

**决策**：在 render path 内新增一张 `ViewportColor` 纹理（`rhi::Format::R8G8B8A8_UNorm`，或需 sRGB 则
`R8G8B8A8_SRGB`；usage = `ColorAttachment | Sampled`），tonemap pass 的输出从"写 swapchain"改为"写 ViewportColor"
（`finalState = rhi::ResourceState::ShaderRead`）。Viewport 面板 `ImGui::Image` 贴的是这张已 tonemap 的 LDR 纹理。
`ViewportColor` 尺寸跟随面板（E3）。

> **tonemap API 真实改造点（已核实）**：当前 `AddTonemapPass`（`tonemap_pass.cpp:247-252`）把 `colorAttachment.target`
> 留默认（`RenderingAttachmentTargetKind::Swapchain`）、`finalState` 写死 `Present`，**忽略了已存在的 `desc.ldrOutput.texture` 字段**
> （`postprocess_types.h:12`）。E2 必须先扩 `AddTonemapPass` 支持 texture target：
> 当 `ldrOutput.texture` 有效时设 `colorAttachment.target.kind = RenderingAttachmentTargetKind::Texture`、
> `target.texture = desc.ldrOutput.texture`、`finalState = rhi::ResourceState::ShaderRead`；
> **保留** swapchain path 现有行为（runtime-app 仍直出 swapchain）。这是一个有行为分支的真实 API 扩展，不是配置改字段。

### 1.6 只读 Inspector 的 type-erased 组件访问（最小 foundation）

已核实：`ecs::World` 只暴露模板 `GetComponent<T>` / `TryGetComponent<T>`（`world.h:74,95`），`registry_` 私有；`TypeRegistry` 提供了
`PropertyInfo.offset/size/typeHash`（`type_registry.h:75-91`），但**没有**从 `(EntityHandle, typeHash)` 拿到组件
实例基址的运行期入口。仅靠 TypeRegistry 无法画出某个实体的属性值。

**决策**：在 `duct_ecs` 一侧加一个极小的只读 foundation `ComponentInspectorRegistry`：
为每个已注册组件登记只读访问函数（实现内部就是现有 `world.GetComponent<T>() const` 的包装）。它是
ECS public foundation，不依赖 editor/ui；如 scene 组件需要批量登记，由 `duct_scene` 提供注册 helper。
接口语义必须拆开：**未注册 accessor / typeHash** 是 contract 错误，返回 `Result::Err`
（例如 `ComponentTypeNotFound`/`ComponentTypeMismatch` 语义）；**实体有效但没有该组件** 才返回 `Ok(nullptr)`
或等价的空 view；实体无效继续透传 `EntityNotFound`。

`duct_editor_ui` **不直接依赖 ECS/Scene/ComponentInspectorRegistry**，只做纯 property renderer：
输入是 `ComponentTypeDesc + const void* instance`（或等价 `ComponentInstanceView`）。ECS/Scene 访问由
`duct_editor_framework`/`duct_editor_panels` 完成，再把实例 view 交给 UI 绘制。v0 **只读、不写、不持久化**。
这避免了"硬编码已知组件列表"的 shortcut，也不破坏 World 的封装。

> **reflection context ownership（已核实）**：`ApplicationRuntimeState` 与 public `EngineContext` 当前都没有
> `TypeRegistry`；`TypeRegistry` 是显式对象 API，不是全局 singleton。E4 必须在 editor 侧定义
> `EditorReflectionContext`（放 `duct_editor_framework` 或 `duct_editor_app` 装配边界，具体按依赖最小化选择），
> 由它长期 owning `core::TypeRegistry + ecs::ComponentInspectorRegistry`。组件 metadata/accessor 在 editor
> 启动时一次性注册：能由 owning module（如 scene/camera）提供的 lower-level helper 就放 owning module；否则由
> `duct_editor_framework` 使用 public component types 组合注册。`CameraComponent` 是当前 preview scene 的真实 v0
> 组件（`scene_preview_render_path.cpp` 会创建 camera entity 并添加它），E4 必须覆盖：在 `duct_camera` 提供
> `RegisterCameraReflection(TypeRegistry&, ComponentInspectorRegistry&)` 或等价 helper，注册
> `projection/fovY/nearPlane/farPlane/orthoSize/priority/active`。未知组件可在 Inspector 显示显式
> `UnsupportedComponent` 状态，但不得静默跳过，也不得在 UI 层硬编码 special-case。Panel draw 只拿 frame-local borrowed
> `ComponentInstanceView`，不得跨帧保存 `const void*`，不得每帧临时重建 registry，也不得用静态全局 registry。
> `projection` 是 `ProjectionType` enum；E4 必须先补 read-only enum reflection/property metadata（或等价稳定 enum metadata contract），
> 不能把它当无标签整数绕过 TypeRegistry。若 enum metadata 未落地，Inspector 必须显示明确 unsupported enum 状态。

### 1.7 platform event 扩展：TextInput + content scale + IME lifecycle（最小必要）

已核实：`platform::EventType`（`event.h:11-23`）无文本输入与 DPI/content-scale 事件，SDL 转换器
（`engine/platform/sdl3/sdl3_event_converter.cpp`）只转 key/mouse/wheel。且 `Event::Data` 是 **union of POD**（`event.h:65`），
**不能塞 `std::string`**。ImGui IO 需要 `AddInputCharacter`(文本) 与 `DisplayFramebufferScale`(逻辑↔像素)。
SDL3 文本输入事件默认关闭，必须用 `SDL_StartTextInput/SDL_StopTextInput` 成对启停；`SDL_SetTextInputArea`
用于 IME 候选框位置。

**决策**：扩展 platform event contract（而非开 raw SDL 逃生口，保持 platform 抽象），用 POD 结构落进现有 union：

```cpp
// 新增到 EventType：
//   TextInput, WindowDisplayScaleChanged
struct TextInputData {
    char utf8[32] = {};      // SDL_EVENT_TEXT_INPUT 单次文本（UTF-8，固定缓冲，非指针）
    std::uint8_t length = 0; // 有效字节数
};
struct WindowDisplayScaleData {
    float scale = 1.0f;      // SDL_GetWindowDisplayScale() / display-scale-changed 事件
};
```

SDL 来源写死：`SDL_EVENT_TEXT_INPUT` → `TextInputData`（拷 `sdlEvent.text.text` 进固定缓冲）；
`SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED`（或初始化时 `SDL_GetWindowDisplayScale()`）→ `WindowDisplayScaleData`。
backend 明确三组尺寸：logical window size、framebuffer size、`DisplayFramebufferScale = framebuffer / logical`。
当前 `ConvertEvent(const SDL_Event&, Event&) -> bool` 一次只能产出一个 event，无法安全拆分长 UTF-8 文本；
E1 必须先把 converter contract 改成可追加 **0..N 个** `platform::Event`（unsupported event = 0 个输出），
返回 `Result<void>` 或等价显式错误。超过单个 `TextInputData` buffer 的 UTF-8 必须按 code point 边界拆成多个
TextInput event；不能拆半个 code point，不能静默截断。
`Platform::PollEvents()` 或等价 event collection API 也必须同步变成可传播 converter/queue-push failure 的显式错误通道；
0..N 转换造成的 event queue overflow 不能 warn-and-drop。

同时给 `platform::Window` 补 text-input lifecycle public API：
`SetTextInputEnabled(bool) -> Result<void>`、`IsTextInputEnabled() -> bool`、
`SetTextInputArea(rect,cursor) -> Result<void>`（命名可按现有风格调整）。fallible SDL 调用
`SDL_StartTextInput/SDL_StopTextInput/SDL_SetTextInputArea` 失败必须映射为 `Result::Err`；`SDL_TextInputActive`
只用于状态查询。IME area 使用 SDL window/logical coordinates，backend 从 ImGui 光标位置和
`DisplayFramebufferScale` 做明确换算；`SDL_GetWindowDisplayScale()` 初始化/查询返回 `0.0f` 时必须走显式错误
或记录可追踪降级策略，不允许静默当作 1.0。`duct_imgui_backend` 只通过 platform API 根据 ImGui 文本输入焦点启停
IME，**不直接 include SDL 头**。

### 1.8 Application render-path 注入契约（最小 app 边界）

已核实：`ApplicationDesc` 目前只有 `configPath/enableRendering`；`application.cpp` 内部 `CreateRenderPath()`
只按 config mode 创建 `clear/triangle/textured_quad/scene`；`engine/application/internal/application_internal.h` 明确是 internal，不能被
`duct_editor_app` include 或复制 owner 状态。

**决策**：在 `duct_application` public API 加一个 render-path factory 注入点，而不是让 application 反向 include
editor，也不让 editor app 使用 `engine/application/internal/application_internal.h`。契约：

- `ApplicationDesc` 增加可选 `RenderPathFactory`（具体类型按代码风格选 `std::function` 或接口对象），输入为
  public `EngineContext` + shader/config 信息，返回 `Result<std::unique_ptr<IRenderPath>>`。
- factory 为空时保留已知 config-driven mode（`clear/triangle/textured_quad/scene`）行为；未知 mode 必须显式错误，
  不得继续 `Ok(nullptr)` silent fallback。clear-only 若仍保留，只能作为明确命名的 explicit runtime mode。
- factory **被设置**时，`Err` 直接作为 `Application::Create`/初始化错误返回；`Ok(nullptr)` 是
  `InvalidData`（或等价显式错误），不得静默落到 clear-only 窗口。clear-only 若仍保留，只能作为明确命名的
  runtime mode/default config 行为，不能作为 editor factory 失败 fallback。
- `duct_editor_app` 通过 public factory 注入 `EditorRenderPath::Create`；`duct_application` 只认识
  `IRenderPath` 抽象，**不得 include editor headers**。
- `duct_editor_app` **不得 include `engine/application/internal/application_internal.h`**，不得复制 `ApplicationRuntimeState`
  ownership；它只组合 public `Application` / `ApplicationDesc` / `IRenderPath` contract。

### 1.9 Application event-routing contract（输入捕获不是 render path 事后补丁）

已核实：`game_loop.cpp:32-46` 当前在 render path `Tick/BuildFrameGraph` 前就对每个事件调用
`input_.ApplyEvent(event)`，并直接把 Esc 作为 shutdown；`IRenderPath` 无事件入口。若 E5 仍只说
"ImGui 优先，WantCapture 停止传播"，实现者只能复制 game loop、include internal，或在 render path 里事后读事件，
都会破坏 Application owner 边界。

**决策**：E0 在 `IRenderPath` public API 增加
`HandleEvent(EngineContext&, const platform::Event&) -> Result<EventRouteResult>`，并由 Application 在
`Input.ApplyEvent()` 之前调用。default render path 基类/adapter 返回 `EventRouteResult::PassThrough`，
保持 runtime-app 现有行为；editor render path 拥有 ImGui backend，因此事件路由 owner 与 backend 生命周期天然一致，
不允许额外引入 `ApplicationDesc::EventRouter` lambda/shared/global 去摸 editor backend。

contract 必须明确：

- `Quit` / `WindowClose` / `WindowFramebufferResize` 是系统事件，Application 直接处理，不传给
  `HandleEvent`；`WindowFramebufferResize` 通过 `IRenderPath::OnFramebufferResized` 通知 render path。
  关闭事件不走 editor routing，不能被 editor/ImGui 捕获。
- `KeyDown(Escape)` 只是默认 runtime shortcut。default router 保留现有 Esc 退出行为；editor router 在
  ImGui `WantCaptureKeyboard` 或文本输入焦点为真时可消费 Esc，避免关闭窗口。
- 对 mouse/key/wheel/text/content-scale 等输入事件，router 在 `Input.ApplyEvent()` 前返回是否 `Consumed`；
  被消费的事件不进入 global input/viewport/gameplay 路由。
- 事件路由错误返回 `Result::Err`，Application 记录并按显式策略处理；不得静默 fallback 到"全部透传"。

---

## 2. 分层架构（长线定义）

自底向上 6 层。每层一个 CMake 静态库目标，**只能依赖下层**（`AGENTS.md` 层级纪律）。
GPT 给的 6 层方向正确，本文据代码现状做了边界收紧：`duct_imgui_backend` 明确坐在 `duct_rhi` 之上而非 vulkan。

```text
L12  duct_editor_app           app 边界(静态库)：editor render path(实现 IRenderPath) + 窗口主循环 + 装配
       │   └── duct_editor      可执行目标(已存在)：仅 main.cpp，link duct_editor_app
       │
L11  duct_editor_panels        编辑器模块(ArchMap id=editor, L11)：Hierarchy/Inspector/AssetBrowser/Viewport 面板
       │
L10  duct_editor_framework     编辑器框架：Panel/Dock 注册、Selection、Command/Undo、Shortcuts、Editor World 桥接
       │
 L9  duct_editor_ui            UI 语义层：Property 反射绘制、Toolbar、Tree、Table、Search、Theme
       │
 L8  duct_editor_widgets       专业控件：Gizmo(ImGuizmo)、Plot(ImPlot)、Node(imnodes)、Curve、CodeEditor
       │
 L7  duct_imgui_backend        ImGui 接入：Context、Fonts(freetype)、Style、platform input、**自写 RHI renderer**
       │
       └── Dear ImGui (v0) / ImGuizmo / ImPlot / imnodes (v1+ 按需加入)
```

> **目标命名 + 层级（已核实冲突并解决）**：
> 1. `duct_editor` 已是 `editor-app/CMakeLists.txt:1` 的 `add_executable`，可执行目标名不动。
> 2. **`IRenderPath` 与现有 render path 属 L12 `duct_application`**（`engine/application/render_path.h`，
>    target 在 `engine/application/CMakeLists.txt:1`）。editor render path 实现 `IRenderPath`、依赖 `duct_application`，
>    因此它是 **L12 app 边界**代码，**不能**挂在 L11 editor 模块下——否则 `archmap` 的 `dep.layer > module.layer`
>    检查（`tools/archmap/archmap/checks.py:75`）会直接报 `layer-not-reversed` error（editor L11 → application L12 是反向依赖）。
> 3. 因此拆两个目标：**L11 `duct_editor_panels`**（ArchMap 既有 `id: editor, layer: 11` 模块的实体，纯面板，
>    只依赖 framework/scene_renderer/scene/ecs/resource/camera，**绝不**依赖 `duct_application`）；
>    **L12 `duct_editor_app`**（app 边界静态库：editor render path + 窗口主循环 + 面板装配，依赖
>    `duct_application`(L12 同层) + `duct_editor_panels`(L11 下层)）。可执行 `duct_editor` 仅 link `duct_editor_app`。
> E0 同步更新 archmap：`editor` 模块 `cmake_targets: [duct_editor_panels]`，并新增 L12 `editor-app` 模块
> `cmake_targets: [duct_editor_app], depends_on: [application, editor]`。同时把当前 `editor` front-matter
> 里的 planned `scripting` 从 active `depends_on` 移到 `depends_on_planned`，并把真实 camera 依赖显式列入；
> 真实 `duct_editor_panels`
> 不得声明依赖尚无 target 的 planned scripting。

> 注：上表 L7–L11 是 UI 子系统内部的相对栈序，不是引擎全局 L0–L12 层号。在引擎全局分层里，
> 整个 UI 子系统挂在 L9(`runtime-ui`)~L11(`editor`) 区间，且只向下依赖 `rendering-rhi`(L2)、
> `platform`(L1)、`scene`/`scene-renderer`(L5)、`camera`(L6)、`resource`/`post-processing`(L4)、`ecs`(L3)、
> `core`(L0) 等当前 ArchMap 全局层。

### 2.1 各层职责与依赖

| 层目标 | 职责 | 依赖（仅下层 + 引擎横向接口） | vcpkg/vendor |
|---|---|---|---|
| `duct_imgui_backend` | ImGui context 生命周期；freetype 字体 atlas → RHI 纹理；DuctStyle；platform 事件→ImGui IO；**自写 RHI 渲染后端**（frame-slot 动态 buffer、per-frame descriptor、scissor、DrawIndexed）；`WantCaptureMouse/Keyboard` 输出 | `duct_rhi`、`duct_platform`、`duct_core` | imgui[freetype,docking-experimental]（**不开** sdl3-binding/vulkan-binding，见 §7） |
| `duct_editor_widgets` | 无引擎语义的可复用专业控件：曲线、Plot、Node、Gizmo 等 v1+ 控件挂点 | `duct_imgui_backend`、`duct_core`(math) | —（v0 不引入 imguizmo/implot/imnodes） |
| `duct_editor_ui` | 引擎语义控件：Property renderer、AssetField、EnumCombo、Tree/Table/Search、Theme 管理。Property renderer 只接收 `ComponentTypeDesc + const void*`，**不直接访问 ECS/Scene** | `duct_editor_widgets`、`duct_core`(TypeRegistry)、`duct_resource` | — |
| `duct_editor_framework` | Panel/DockSpace 注册与持久化、Selection 上下文、Command/Undo 栈、Shortcuts、`EditorReflectionContext` ownership/registration（含 CameraComponent）、ComponentInspectorRegistry 调用、Editor World↔Scene World 桥接 | `duct_editor_ui`、`duct_ecs`、`duct_scene`、`duct_camera`、`duct_core` | — |
| `duct_editor_panels`(L11 editor) | 具体面板（Hierarchy/Inspector/AssetBrowser/Viewport）、菜单/工具栏装配。**纯 L11，绝不依赖 duct_application** | `duct_editor_framework`、`duct_scene_renderer`、`duct_scene`、`duct_ecs`、`duct_resource` | — |
| `duct_editor_app`(L12 app 边界) | editor render path（实现 `IRenderPath`）、窗口主循环、面板装配、ViewportColor/SceneColor 重建驱动 | `duct_application`(同层 L12)、`duct_editor_panels`(下层 L11) | — |
| `duct_editor`(可执行，已存在) | 仅 `main.cpp` 入口 + 资源文件；link `duct_editor_app` | `duct_editor_app` | — |

### 2.2 关键边界规则

- `duct_imgui_backend` **绝不** include 任何 `engine/rendering/vulkan/*` 头，也不 include vcpkg 的 vulkan/SDL binding 头，只认 `engine/rendering/rhi/*`。这是本分层最重要的一条纪律，由 `tools/check_include_boundaries.py` 加规则强制（见 E0），CI/review 必须守住。
- `duct_editor_widgets` 不依赖 ECS/Scene/Resource——它是"纯 UI 控件库"，可被任何上层复用，不绑引擎语义。
- 引擎语义中的 UI 绘制（TypeRegistry 属性、资源句柄）从 `duct_editor_ui` 起向上出现；ECS/Scene 实例访问
  只能从 `duct_editor_framework`/`duct_editor_panels` 起向上出现，`duct_editor_ui` 不 include `engine/ecs/*`
  或 `engine/scene/*`。
- **L11/L12 分界**：`duct_editor_panels`(L11) **绝不**依赖 `duct_application`(L12)——面板拿渲染数据走
  framework/scene_renderer 抽象，不碰 render path/app 装配。只有 `duct_editor_app`(L12) 能同时见到
  "render path + 面板 + app"，对应 `11-editor.md` 的双 World 装配点。这条由 archmap 层级检查兜底。

---

## 3. v0 交付范围（最小可用闭环）

v0 **只做地基**，不碰 PIE / Prefab / 插件 / 多窗口 / 自动保存 / Gizmo / Undo。目标是一个能停靠、
能看到场景、能只读检视实体的真编辑器骨架。完成判据：

1. `duct_editor` 启动 → 一个开了 docking 的主窗口 + DockSpace。
2. "Viewport" 面板用 `ImGui::Image` 显示 `ViewportColor`（已 tonemap 的 LDR 离屏纹理，§1.5）——场景实时渲染进面板，颜色正确。
3. 只读 "Scene Hierarchy" 面板：读 SceneWorld + SceneEntityId，树形展示实体。
4. 只读 "Inspector" 面板：选中实体后显示其 Component（经 ComponentInspectorRegistry + TypeRegistry 反射，只读）。
5. 输入路由：`WantCaptureMouse/Keyboard` 优先级正确——鼠标在面板上时不触发相机/拾取；文本输入到 Inspector 不触发全局快捷键。
6. 关闭窗口稳定退出，无 Vulkan 校验层报错、无泄漏告警。

v0 **明确不做**（防止次级模型自作主张扩张）：Gizmo、选择命令化、Undo/Redo、框选、拾取、
Play 模式、Prefab、Asset Browser 缩略图、主题编辑、多窗口、自动保存、命令行项目系统。

---

## 4. 任务包（按依赖顺序，逐包可交付）

每个任务包必须交付：**变更清单 + API 清单 + 验证命令 + 未完成项**（沿用 `post-math-roadmap.md` 协议）。
强生命周期链路（imgui_backend / render path 接入）**不可多模型并行抢改**。

> **验证协议（所有任务包统一，repo foundation 硬门槛）**：当前 Windows PowerShell shell 中，构建/测试一律走
> watchdog + msvc env：
> `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`，
> `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`，
> `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure`。
> 每包收尾还需 `git diff --check`；E0 必须先硬化 Linux verification gate：Linux GCC/Clang presets 或
> `tools/run_wsl_linux_verification.ps1` 必须强制 `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON`，并显式 build/run
> `duct_validate_shaders`。完成该硬化后，E0、E1 与 v0 收口包必须跑
> `.\tools\run_wsl_linux_verification.ps1 -Compiler both` 覆盖 Linux GCC/Clang configure/build/include-boundary/tests/shader
> validation；shader tools 缺失时该 gate 必须阻塞，而不是 disabled pass。若本地 WSL 不可用，必须在交付说明里
> 把 CI 等价 Linux gate 标为 blocking caveat，不能声称跨平台完成。
> 动 archmap 的包跑
> `archmap check` + `archmap check --generated`。GPU smoke（实际开窗）只在 E2 起、且属可视确认，不替代上述自动门槛。
> 任何 public API、module front-matter、CMake target、vcpkg dependency 或 architecture-visible contract 改动，
> 必须在同一任务包更新对应 `docs/architecture/**` 与 generated ArchMap 输出。

### E0 — 依赖、目标骨架、边界纪律（不写功能实现）

- 单独成任务修改 `vcpkg.json`：只加入 v0 实际使用的 `imgui`（features：`freetype`、`docking-experimental`）。
  **v0 暂不加** `imguizmo`/`implot`/`imnodes`（等 Gizmo/Plot/Node 任务真正落地再加）。
  > **不开** `sdl3-binding` / `vulkan-binding`（见 §7）：自写 RHI 后端不用 `imgui_impl_vulkan`，
  > 自写 platform→IO 桥不用 `imgui_impl_sdl3`，这两个 feature 只会把 SDL/Vulkan binding 头拉进 backend，
  > 与"backend 不得 include SDL/Vulkan 头"的边界规则直接冲突。若日后要做隔离对照 target 再单独评估。
  `duct_imgui_backend` 的 owning CMake 必须 `find_package(imgui CONFIG REQUIRED)` 并
  `target_link_libraries(duct_imgui_backend PUBLIC imgui::imgui)`：Dear ImGui 是 editor-ui 栈的
  public UI substrate，widgets/ui/panels 未来可以直接编写 ImGui 控件；但 SDL/Vulkan official
  backend 仍然禁止，不得依赖隐式 include/link。
- **目标命名 + L11/L12 拆分（先解决冲突）**：
  - 建 L11 静态库 `duct_editor_panels`（ArchMap 既有 `editor` 模块的实体，纯面板，**不**依赖 `duct_application`）。
  - 建 L12 静态库 `duct_editor_app`（editor render path + 主循环 + 装配，依赖 `duct_application` + `duct_editor_panels`）。
  - 把现有 `editor-app/CMakeLists.txt` 的 `add_executable(duct_editor …)` 改为只编 `main.cpp` + 资源，并
    `target_link_libraries(duct_editor PRIVATE duct_editor_app)`。**不改可执行目标名 `duct_editor`**。
- **Application/render-path 装配契约（§1.8，先补 public API，不碰 editor 功能）**：
  - 在 `ApplicationDesc` 增加可选 public `RenderPathFactory` 注入点，默认 factory 保留已知 config-driven
    `clear/triangle/textured_quad/scene` 行为；未知 mode 必须显式错误，clear-only 只能作为明确命名的 explicit mode；
  - factory 被设置时，`Err` 透传为初始化失败，`Ok(nullptr)` 视为 `InvalidData`/显式错误；不得 silent fallback
    到 clear-only 窗口；
  - `duct_editor_app` 后续只能通过这个 factory 注入 `EditorRenderPath`；
  - `duct_application` 不 include editor headers，`duct_editor_app` 不 include/copy `engine/application/internal/application_internal.h`。
- **Application event-routing contract（§1.9，先补 public API，不接 ImGui）**：
  - 在 `IRenderPath` public API 增加
    `HandleEvent(EngineContext&, const platform::Event&) -> Result<EventRouteResult>`；
  - 调用点必须在 `Input.ApplyEvent()` 之前；default router 保留 runtime-app 现有事件行为；
  - 禁止另设 `ApplicationDesc::EventRouter` lambda/shared/global 去访问 editor backend；事件路由 owner 就是
    render path，跟 `Application::Impl::renderPath_` 生命周期一致；
  - `Quit/WindowClose/WindowFramebufferResize` 不可被吞；Esc 作为 default shortcut 可被 editor router
    在 ImGui keyboard capture 时消费；
  - 为 render-path factory 写 application 单元/集成测试：factory `Err` 透传失败，factory `Ok(nullptr)`
    返回 `InvalidData`/显式错误，factory 为空时已知 runtime config-driven mode（含 `clear`）行为保持不变，未知 mode 不再
    silent fallback 到 clear-only；
  - 为 event routing 写 application 单元/集成测试：验证 consumed input 不进入 `Input.ApplyEvent()`，
    resize/close 仍被 Application 处理，default runtime Esc 行为不变。
- 建其余 4 个空 CMake 静态库目标：`duct_imgui_backend`、`duct_editor_widgets`、`duct_editor_ui`、
  `duct_editor_framework`，按 §2.1 连好 `target_link_libraries` 依赖方向，每个只放一个占位 `.h/.cpp`，能编译过。
- **Linux verification gate hardening（先补脚本/预设，不假设当前脚本已覆盖 shader）**：
  - 更新 `tools/run_wsl_linux_verification.ps1` 和/或 Linux CMake presets，使 GCC/Clang configure 显式启用
    `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON`；
  - 脚本必须在 Linux build 中显式 `cmake --build ... --target duct_validate_shaders`，并确保
    `ctest` 运行 `duct_validate_shaders`；shader tools 缺失时该 gate 失败，不允许 disabled pass；
  - 同步 `docs/architecture/05-infrastructure/15-build-system.md`，让 CI/WSL Linux shader validation gate 与脚本一致。
- **include 边界纪律（本计划最重要的一条）**：在 `tools/check_include_boundaries.py` 新增规则——
  scope `engine/ui/imgui_backend/**` 禁止 include `engine/rendering/vulkan/`、`<vulkan/`、`"vulkan/`、SDL 头；
  scope `editor-app/**` 禁止 include `engine/application/internal/application_internal.h`（以及旧错路径
  `engine/application/application_internal.h` 若出现）；
  scope `engine/application/**` 禁止 include `engine/ui/editor_*` 与 `editor-app/**`；
  scope `engine/ui/editor_panels/**`（duct_editor_panels）禁止 include `engine/application/`；
  并为 widgets/editor_ui 加对应反向依赖禁止规则。把该脚本接进 E0 验证。
- archmap：`editor` 模块（L11）设 `cmake_targets: [duct_editor_panels]`；新增 L12 `editor-app` 模块
  `cmake_targets: [duct_editor_app], depends_on: [application, editor]`；`editor` 的 active `depends_on`
  改成 `[scene-renderer, ecs, scene, resource, camera]`，把当前 planned `scripting` 移到 `depends_on_planned`
  （不能让真实 `duct_editor_panels` 依赖无 target 的 planned 模块）；为 imgui_backend/widgets/editor_ui/
  editor_framework 补 front-matter（layer、depends_on、cmake_targets、standards，层号按当前 ArchMap：core L0、
  platform L1、rendering-rhi L2、ecs L3、resource/post-processing L4、scene/scene-renderer L5、camera L6、runtime-ui L9、
  editor L11、application/editor-app L12）。
  跑 `archmap check`、`archmap generate`、`archmap check --generated`、`pytest tools/archmap/tests`。
- **文档同步**：
  - `ApplicationDesc` public API / render-path factory / event-routing contract 更新
    `docs/architecture/05-infrastructure/12-application.md`；
  - `vcpkg.json` 新增 `imgui` 后，同步 `docs/architecture/05-infrastructure/15-build-system.md`
    中实际 manifest/dependency responsibility 相关表述，避免 dependency source of truth 过期。
- **验证（按 repo foundation 规则，硬门槛）**：
  - watchdog NMake configure + build：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake` 与
    `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`，新目标全部编过；
  - `python tools/check_include_boundaries.py` 通过；
  - Linux gate hardening 后，确认脚本/presets 在 shader tools 缺失时会失败，且正常环境显式执行
    `duct_validate_shaders`；
  - `archmap check` + `archmap check --generated` + `pytest tools/archmap/tests` 通过；
  - `.\tools\run_wsl_linux_verification.ps1 -Compiler both` 通过（或记录 CI 等价 Linux gate 为 blocking caveat）；
  - `git diff --check`（无行尾/冲突标记）。
- **不做**：任何 ImGui 调用、任何渲染。

### E1 — `duct_imgui_backend`：context + 字体 + 自写 RHI 渲染后端 ← 强生命周期，单模型

- **前置 foundation（§1.7）**：扩展 `platform::EventType` 加 `TextInput`(POD `TextInputData`) 与
  `WindowDisplayScaleChanged`(POD `WindowDisplayScaleData`)；把 SDL converter 从单 event `bool` 改为可追加
  0..N 个 `platform::Event` 的 `Result` contract；在 `engine/platform/sdl3/sdl3_event_converter.cpp` 转
  `SDL_EVENT_TEXT_INPUT`、`SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED`；同步更新 `Platform::PollEvents()` 或等价
  collection API，使 converter failure 和 event queue overflow 作为显式错误返回，不能 warn-and-drop。
  此项独立小变更，先于 backend 主体。
- **Text input lifecycle（§1.7）**：给 `platform::Window` 增加 text-input 启停/状态/输入区域 API，
  签名钉死为 fallible public contract：`SetTextInputEnabled(bool) -> Result<void>`、
  `SetTextInputArea(rect,cursor) -> Result<void>`，`IsTextInputEnabled() -> bool`。SDL
  `Start/Stop/SetTextInputArea` 失败必须返回 `Result::Err`；IME area 使用 SDL window/logical coordinates，
  high-DPI 换算由 backend/platform contract 明确；display/content scale 查询失败必须是显式错误，不得静默按
  `1.0f` 处理。backend 只走 platform API 控制 IME，不直接 include SDL。
- ImGui context 生命周期（Create/Destroy），`ConfigFlags |= DockingEnable`，**不开** ViewportsEnable。
- **RHI blend foundation（§1.1）**：扩 `GraphicsPipelineDesc` 加最小 `ColorBlendState` / alpha blend preset，
  Vulkan backend 映射到 `VkPipelineColorBlendAttachmentState`；默认保持 disabled，ImGui pipeline 显式启用标准 alpha blend。
- **RHI frame resource foundation（§1.1）**：扩 RHI public contract 暴露当前 `FrameResourceContext`
  （frame slot、frames-in-flight、frame serial；仅 BeginFrame 成功后到 Submit/Abort 前有效）。`duct_imgui_backend`
  不得读取 backend-private Vulkan frame slot，也不得自建同步原语。
- **shader artifacts（§1.1）**：新增 `shaders/imgui/imgui.vert.glsl`、`shaders/imgui/imgui.frag.glsl`
  及匹配 committed `.spv`；backend 只加载 committed `.spv`。
- freetype 字体 atlas → `GetTexDataAsRGBA32`，创建 `R8G8B8A8_UNorm` + `Sampled|TransferDst` texture，
  通过 `CpuToGpu|TransferSrc` staging buffer + `WriteBuffer` + `CopyBufferToTexture` 上传，再创建 sampler
  和 descriptor set。
  **descriptor 预算（§1.1）**：明确 v0 ImGui 只暴露 2 个 `UiTextureId`（字体 + viewport），实际
  `DescriptorSetHandle` 数量为 `FrameResourceContext.framesInFlight * 2`；不动态增长纹理种类。
- **UiTextureId registry（§1.1）**：`duct_imgui_backend` 拥有 `ImGuiTextureRegistry`/`UiTextureId`，
  `ImTextureID` 只存 backend small id；registry 维护 texture/sampler/per-frame descriptor set/generation，draw 时解析 id
  并绑定当前 frame slot 的 descriptor set，失败返回 `Result::Err`。resize/update 不得写入 GPU 仍可能使用的 descriptor set。
- 自写渲染后端：每帧把 ImGui draw data 的顶点/索引写入当前 frame slot 的 RHI buffer
  （`CreateBuffer`/`WriteBuffer`，按 frame slot 独立 buffer 或 allocation；增长只替换当前安全 slot），
  先按 §1.1 CPU repack：`pos`/`uv` 走 `Float32x2`，`col(ImU32)` 转 `Float32x4`，`ImDrawIdx`
  转 `std::uint32_t`。遍历 cmd list：`SetScissor` + `BindDescriptorSet`(字体/纹理) +
  `PushConstants`(投影矩阵) + `DrawIndexed`。专用 graphics pipeline 使用当前 RHI 已支持的 float 顶点格式，
  **不在 E1 扩 VertexFormat/IndexType**。
- platform 事件 → ImGui IO（鼠标/键盘/滚轮/文本/DPI），明确三组尺寸 logical/framebuffer/`DisplayFramebufferScale`。
  暴露 `WantCaptureMouse()/WantCaptureKeyboard()`。
- 错误全走 `Result<T>`，无静默回退。**绝不 include `engine/rendering/vulkan/*` 或 SDL/Vulkan binding 头。**
- **文档同步**：更新 `docs/architecture/01-core/01-platform.md`，把 TextInput、content-scale、text-input lifecycle
  从 planned intent 固化为当前 public platform contract；更新 `docs/architecture/01-core/03a-rendering-rhi.md`
  记录 `ColorBlendState` public pipeline contract；更新 `docs/architecture/01-core/03h-frame-resources-sync.md`
  记录 current v0 `FrameResourceContext` / frame-slot ownership contract；更新
  `docs/architecture/01-core/03e-descriptor-bindless.md` 记录 UI texture registry 的 per-frame descriptor set 语义
  与 v0 descriptor budget。若这些 front-matter/status 变化，同包跑 `archmap generate/check`。
- **验证**：
  - **单元测试（新增）**：platform event converter 测试——喂构造的 SDL `text`/`display-scale` 事件，
    断言转出的 `TextInputData.utf8/length`、`WindowDisplayScaleData.scale` 正确；长 UTF-8 文本拆成多个
    TextInput event 且不拆半个 code point；Window text-input lifecycle API 调用 SDL fake/mock 正确
    （接 CTest `debug-nmake`）；SDL Start/Stop/SetTextInputArea 失败映射为 `Result::Err`；display scale 查询失败
    不静默当作 1.0；IME area high-DPI/window-logical 坐标换算正确；
  - **RHI/Vulkan 单元测试（新增）**：pipeline desc 默认 blend disabled；alpha blend preset 映射到 Vulkan
    `blendEnable=VK_TRUE` 与正确 factors；ImGui pipeline descriptor 明确启用 alpha blend；
  - **frame resource 单元测试（新增）**：BeginFrame 成功后能查询当前 frame slot/max frames/frame serial；
    Submit/Abort 后 frame context 失效；UI backend 写 buffer/descriptor 时只使用当前 slot；`FrameResourceContext`
    无法实现时 E1 直接阻塞，不允许用 `WaitIdle()` 替代常规 descriptor/buffer lifecycle；
  - **texture registry 单元测试（新增）**：注册 font/viewport texture 得到 stable `UiTextureId`，resize 更新 descriptor，
    stale id / generation mismatch 返回错误，并覆盖 in-flight resize：font/viewport 都按 frame slot 拥有 descriptor set，
    不得 update/free 仍可能被旧 command list 使用的 descriptor set；
  - `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_validate_shaders`；
  - watchdog NMake build + 上述 CTest 通过；`check_include_boundaries.py` 通过；
    `.\tools\run_wsl_linux_verification.ps1 -Compiler both` 通过（或记录 CI 等价 Linux gate 为 blocking caveat）；
    `git diff --check`；
- **未完成项预留**：multi-viewport、CJK/Icon 字体合并 atlas（v0 先单字体）。

### E2 — `ViewportColor` foundation + editor render path ← 强生命周期，单模型

- **前置 foundation（§1.5，必须先做）**：扩 `AddTonemapPass` 支持 texture target——当
  `desc.ldrOutput.texture` 有效时设 `colorAttachment.target.kind = RenderingAttachmentTargetKind::Texture`、
  `target.texture = desc.ldrOutput.texture`、`finalState = rhi::ResourceState::ShaderRead`；**保留**
  swapchain path（`finalState=Present`）现有行为。render path 内新增 `ViewportColor` 纹理
  （`rhi::Format::R8G8B8A8_UNorm`，usage `ColorAttachment|Sampled`）。这一步不放到 E3，避免 E2
  先声明 `scene→tonemap→ViewportColor` 但缺真实 texture-output contract。
- 在 `duct_editor_app`(L12) 新增 "editor render path"（实现 `IRenderPath`），并通过 §1.8 的
  `ApplicationDesc::RenderPathFactory` public contract 注入到 `Application`；不修改 application 内部
  `CreateRenderPath()` 去认识 editor mode，不 include/copy `engine/application/internal/application_internal.h`。帧序按 §1.4 固定：
  scene→SceneColor(HDR) → tonemap→ViewportColor(LDR) → **唯一的 swapchain pass** 内画 DockSpace + 面板 +
  ImGui draw，`finalState=Present`。
- **不追加 Load=Load 的二次 swapchain pass**（已核实当前 RHI swapchain target 旧布局写死 `UNDEFINED`，
  二次 pass 会丢内容 + 校验层报错，`vk_command_list.cpp:140-141,199`）。ImGui 全部在该单 pass 内完成。
- `OnFramebufferResized` 正确转发给 ImGui display size 与 swapchain；frame-resource 访问只走 E1 public
  `FrameResourceContext`，不读取 Vulkan private frame slot。
- **文档同步**：更新 `docs/architecture/02-systems/16-post-processing.md` 的 tonemap 输出 contract；
  若 `docs/architecture/01-core/03c-rendering-scene.md` 仍写死 tonemap 只能输出 swapchain，同步改成 runtime 默认
  swapchain、editor 可走 texture target。
- **验证**：
  - **单元测试（新增）**：tonemap texture-output 测试——以 texture target 调 `AddTonemapPass`，
    断言录制的 `RenderingInfo` 走 `Texture` kind + `target.texture` 正确 + `finalState=ShaderRead`，
    且 swapchain path 行为不变（接 CTest `debug-nmake`）；
  - watchdog NMake build + CTest(`debug-nmake`) 通过；`git diff --check`；
  - GPU smoke：`editor-app` 跑起来，在 E2 的唯一 swapchain pass 内画 `ImGui::ShowDemoWindow`；
    DockSpace + demo window 能停靠、能拖动；resize 窗口不崩、无校验层报错。

### E3 — Viewport 面板贴图与 resize

- 把 `ViewportColor` 通过 `duct_imgui_backend` 的 `ImGuiTextureRegistry` 注册/更新为 stable `UiTextureId`，
  在 "Viewport" 面板用 `ImGui::Image` 显示；不得把 raw `TextureHandle` 直接作为 `ImTextureID`。
- 面板尺寸变化 → 通知 render path 重建 `SceneColor`/`ViewportColor` 到**面板分辨率**（而非 swapchain 分辨率）。
  （`EnsureSceneColor` 已是按尺寸惰性重建，改驱动来源即可。）ViewportColor 重建后必须更新同一个
  `UiTextureId` 当前 frame slot 的 descriptor，其余 slot 按 §1.1 懒更新；不得 free/update GPU 仍可能使用的
  descriptor set，避免 stale descriptor/handle。
- viewport 区域内的鼠标才视为"可能交给相机/拾取"（v0 仅占位，不实际接相机）。
- **验证**：
  - **texture registry resize 测试**：ViewportColor resize 后当前安全 frame slot 的 descriptor 指向新 texture
    generation；其他 frame slot 懒更新；旧 handle 不再被新的 draw 使用，旧 command list 不被 descriptor update 破坏；
  - watchdog NMake build + CTest 通过；`git diff --check`；
  - GPU smoke：面板里能看到颜色正确（已 tonemap）的实时场景；缩放面板分辨率跟随。

### E4 — 只读 Hierarchy + Inspector（`duct_editor_ui` + `duct_editor_panels`）

- **前置 foundation（§1.6）**：在 `duct_ecs` 加极小只读 `ComponentInspectorRegistry` public foundation——
  为每个组件登记只读访问函数（内部调用现有 `World::GetComponent<T>() const`）；scene 组件批量登记 helper
  如需要则放在 `duct_scene`。未注册 accessor/typeHash 必须返回 `Result::Err`；实体有效但没有该组件才可返回空 view/null。
- **EditorReflectionContext ownership（§1.6）**：新增 editor 侧 context（推荐放 `duct_editor_framework`，
  若构造/注入需要 app 边界则由 `duct_editor_app` owning 后传入 framework），长期拥有
  `core::TypeRegistry + ecs::ComponentInspectorRegistry`；启动时一次性注册 scene/editor 需要展示的组件 metadata/accessor。
  禁止每帧临时构造 registry、禁止静态全局 registry。
- **CameraComponent coverage（当前真实 preview scene 必须覆盖）**：在 `duct_camera` 新增
  `RegisterCameraReflection(...)` 或等价 helper，正式注册 `CameraComponent` metadata/accessor（projection/fovY/
  nearPlane/farPlane/orthoSize/priority/active）。`projection` 必须通过 read-only enum metadata（或等价稳定 enum contract）
  表达，不能作为无标签整数硬塞进 Inspector。`duct_editor_framework` 合法依赖 `duct_camera` 并在
  `EditorReflectionContext` 启动注册时调用。未知组件显示显式 unsupported 状态，不能静默跳过。
- `duct_editor_ui`：基于 `TypeRegistry`（offset/type）写纯 property renderer（float/int/bool/string/枚举 metadata/float3 等），
  输入为 `ComponentTypeDesc + const void* instance`，**只读模式**，不 include ECS/Scene/ComponentInspectorRegistry。
- `duct_editor_panels`：Hierarchy 面板读 SceneWorld，按 SceneEntityId + 父链渲染树；点击设置"当前选中"
  （纯 UI 态，不进 ECS）；framework/panels 通过 ComponentInspectorRegistry 取选中实体的 Component instance view，
  再交给 `duct_editor_ui` 反射绘制。`ComponentInstanceView`/`const void*` 是 frame-local borrowed view，
  panel 和 UI 都不得跨帧保存。
- **文档同步**：更新 `docs/architecture/01-core/04-ecs.md` 记录 `ComponentInspectorRegistry` 的只读 type-erased
  accessor contract；更新 `docs/architecture/04-editor/11-editor.md` 记录 Inspector 的 ECS access ownership
  在 framework/panels，`duct_editor_ui` 仅做 property rendering；若新增 enum metadata，同步更新 reflection/type registry 文档；
  更新 `docs/architecture/02-systems/24-camera.md`
  记录 `CameraComponent` 的 editor reflection registration helper 与只读 Inspector coverage。
- **验证**：
  - **单元测试（新增）**：`ComponentInspectorRegistry` 测试——注册组件后按 typeHash 取实例基址，
    断言返回非空且字段值正确；未注册 typeHash 返回错误；实体有效但组件不存在返回空 view/null；
    实体无效透传 `EntityNotFound`（接 CTest `debug-nmake`）；
  - **reflection context 单元测试（新增）**：`EditorReflectionContext` 构造后 registry 长期存在且只注册一次；
    panel 获取的 `ComponentInstanceView` 标记为 frame-local borrowed，不能被 Selection/Inspector state 持久保存；
  - **CameraComponent reflection 测试（新增）**：调用 `RegisterCameraReflection(...)` 后，按 typeHash 能取到
    preview camera entity 的 `CameraComponent`，并能通过 TypeRegistry 读取 projection/fovY/nearPlane/farPlane/
    orthoSize/priority/active，且 projection enum name/value 走 enum metadata；未知组件显示 explicit unsupported，不静默跳过；
  - watchdog NMake build + CTest 通过；`git diff --check`；
  - GPU smoke：加载已有测试场景，Hierarchy 显示实体树，点选 preview camera entity 后 Inspector 列出
    `CameraComponent` 字段和值。
- **未完成项预留**：可编辑属性 → 走 Command（E5+，本 v0 不做）。

### E5 — 输入路由收口

- 通过 §1.9 的 Application event-routing hook 做事件分发，而不是 render path 事后读取事件：
  ImGui/backend 优先（priority 0）；对 mouse/key/wheel/text 事件，`WantCaptureMouse/Keyboard` 或文本输入焦点为真时
  返回 `Consumed`，Application 不再调用 global `Input.ApplyEvent()` / viewport route；否则才进 viewport 区域逻辑。
  对齐 `11-editor.md` 的事件优先级表（仅 ImGui + viewport 两级，Input System/Gameplay 留空位）。
- system event policy 固化：`Quit` / `WindowClose` / `WindowFramebufferResize` 不可被 panel 吞掉；Esc 在 runtime
  default router 下仍退出，在 editor router 下只有未被 ImGui keyboard capture 时才触发默认退出/快捷键。
- **验证**：
  - **application event-routing 测试（新增）**：构造 consumed mouse/key/text 事件，断言不会进入 `Input.ApplyEvent()`；
    构造 resize/close 事件，断言 Application 仍处理 RHI resize/quit；runtime default Esc 行为不变，editor capture Esc 不退出；
  - watchdog NMake build + CTest 通过；`git diff --check`；
  - GPU smoke：鼠标在面板上点击不"穿透"到 viewport；焦点在 Inspector 输入框时键盘/文本不触发全局快捷键。

---

## 5. 目录与命名约定

沿用项目既有约定（`AGENTS.md` Code Conventions）：

```text
engine/ui/                          # L9 引擎全局层目录；UI 子系统根
  imgui_backend/                    # → duct_imgui_backend
    imgui_context.h/.cpp
    imgui_font_atlas.h/.cpp
    imgui_rhi_renderer.h/.cpp        # 自写 RHI 渲染后端（核心）
    imgui_platform_input.h/.cpp      # platform::Event → ImGui IO（不直连 SDL）
    CMakeLists.txt
  editor_widgets/                   # → duct_editor_widgets
  editor_ui/                        # → duct_editor_ui
  editor_framework/                 # → duct_editor_framework
  editor_panels/                    # → duct_editor_panels（L11 editor：纯面板，不依赖 duct_application）
editor-app/                         # 可执行 duct_editor（已存在 8 行壳；改为 main.cpp + link duct_editor_app）
  app/                              # → duct_editor_app（L12 app 边界：editor render path + 主循环 + 装配）
                                    #   落 editor-app/ 树或 engine/application 邻域，不进 engine/ui/(L9)
```

- 命名空间：`duct::imgui_backend`、`duct::editor_widgets`、`duct::editor_ui`、`duct::editor_framework`、`duct::editor`。
  （`duct_editor_panels`、`duct_editor_app` 与可执行 `duct_editor` 同属 `duct::editor` 命名空间。）
- 文件 `snake_case.h/.cpp`；类型 `PascalCase`；私有状态 `camelCase_`；常量 `kPascalCase`。
- 所有 fallible 操作返回 `Result<T>`；公共头自包含。
- 具体目录落点（`engine/ui/` 下还是平铺）以编码时 `module-registry` 与现有 `engine/` 结构为准，
  E0 任务确认后写回本节。

## 6. 风险与承重缺口对照

| 风险 | 触发信号 | 处置 |
|---|---|---|
| 目标名冲突 + L11→L12 反向依赖 | E0 建目标时 | 拆 L11 `duct_editor_panels` + L12 `duct_editor_app`，可执行 `duct_editor` link app（§2.1；已核实 `editor-app/CMakeLists.txt:1`、`IRenderPath`∈L12 application、`archmap checks.py:75`） |
| Application 无 editor render-path 装配 public contract | E2 想把 editor render path 挂进 game loop | E0 先补 `ApplicationDesc` render-path factory 注入点；editor 只走 public API；禁止 `engine/application/internal/application_internal.h` 泄漏到 editor-app（§1.8） |
| Application 无事件路由 public contract | E5 想让 ImGui capture 阻止输入穿透 | E0 先补 event-routing hook，调用点在 `Input.ApplyEvent()` 前；system events 不可吞，Esc/default shortcut 受 editor capture 策略控制（§1.9） |
| swapchain 只支持单 pass | E2 想叠 ImGui pass 时 | 单 swapchain pass 内合成（§1.4），不靠 Load=Load；多 pass 留 v1+ 扩 RHI（已核实 `vk_command_list.cpp:140-141,199`） |
| viewport 贴 HDR 显示错色 + tonemap 仍写 swapchain | E2/E3 直接贴 SceneColor | E2 先扩 `AddTonemapPass` 支持 texture target（`ShaderRead`）+ 新增 LDR `ViewportColor`，E3 再贴面板（§1.5，已核实 `tonemap_pass.cpp:247-252` 忽略 `ldrOutput.texture`） |
| RHI pipeline 无 alpha blending | E1 创建 ImGui pipeline | 先补 `ColorBlendState` / alpha blend preset；默认 disabled 保持现有行为，ImGui pipeline 显式启用标准 alpha blend（§1.1） |
| ImGui shader artifact 缺失 | E1 创建 pipeline 时 | 新增 `shaders/imgui/*.glsl` + committed `.spv`，跑 `duct_validate_shaders`，runtime 不编译 shader（§1.1） |
| 字体 atlas 只建 texture 不上传 | E1 字体显示为空/白块 | `GetTexDataAsRGBA32` + `Sampled|TransferDst` texture + staging `TransferSrc` buffer + `WriteBuffer/CopyBufferToTexture`（§1.1） |
| `ImTextureID` / descriptor 生命周期不清 | ViewportColor resize 或 UI 纹理增长 | backend-owned `ImGuiTextureRegistry` / `UiTextureId` 管理 per-frame descriptor set、sampler、generation；resize 只更新安全 frame slot，stale id 返回错误（§1.1） |
| 自写 RHI 后端的 ImGui vertex/index 格式 | 直接上传 `ImDrawVert` / `ImDrawIdx` | v0 不扩 RHI 格式；CPU repack 到现有 float vertex attributes，并把 index 转 `uint32` 后上传（§1.1） |
| RHI frame-resource/in-flight 生命周期不公开 | UI buffer 增长、descriptor resize/update | E1 必须补 public `FrameResourceContext`；UI buffer/per-frame descriptor 只写当前安全 frame slot；无法补即 E1 blocker，禁止用 `WaitIdle()` 常规替代（§1.1） |
| `SceneColor` 当前绑定 swapchain 尺寸 | viewport 面板分辨率 ≠ 窗口 | E3 让 `SceneColor`/`ViewportColor` 跟随面板尺寸重建（`EnsureSceneColor` 已是按尺寸惰性重建，改驱动来源即可） |
| RHI descriptor 固定 64 池 | UI 纹理种类增多 | 已核实 RHI `AllocateDescriptorSet` 走同一 64 池（`vk_device.cpp:2152`/`vk_descriptor.cpp:141`）。v0 只暴露 2 个 `UiTextureId`，实际 set 数为 `framesInFlight * 2`；缩略图等排除；growable pool 属 RHI 承重缺口，单独立项，不在本计划扩张 |
| Linux gate 未强制 shader validation | E0/E1 声称 Linux GCC/Clang 通过 | 先硬化 `run_wsl_linux_verification.ps1`/Linux presets：`DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON`，显式 build/run `duct_validate_shaders`，tools 缺失阻塞（§4 E0） |
| 无 type-erased 组件访问 | E4 画 Inspector 属性 | 新增 `duct_ecs` 只读 `ComponentInspectorRegistry`；`duct_editor_ui` 保持纯 property renderer，不直接依赖 ECS/Scene（§1.6） |
| reflection owner/lifetime 不清 | E4 Inspector 注册/绘制组件 | `EditorReflectionContext` 长期 owning `TypeRegistry + ComponentInspectorRegistry`；启动时注册；`ComponentInstanceView` frame-local，不跨帧保存（§1.6） |
| 真实 CameraComponent 未进入 Inspector foundation | E4 smoke 加载 preview scene | `duct_camera` 提供 `RegisterCameraReflection(...)`；editor framework 合法依赖并注册；Inspector 必须显示 CameraComponent 字段；`projection` 走 enum metadata 或 explicit unsupported enum state；未知组件显式 unsupported（§1.6/E4） |
| platform event 无 text/DPI/IME lifecycle | E1 接 ImGui IO | 扩 `EventType::TextInput` + content-scale；converter 支持 0..N 输出，converter failure/queue overflow 从 polling collection 显式返回；Window 增 text-input 启停/区域 API（§1.7） |
| 跨编译器 type hash（反射绘制依赖 TypeRegistry） | 换编译器 / 长期保存 | 属已知 3c 承重缺口；v0 反射绘制只读、不持久化，暂不触发 |
| 多模型抢改强生命周期链路 | E1/E2 或 E3/E4 并行抢同一聚合点 | imgui_backend 与 render path 接入串行单模型推进；E3/E4 默认串行，除非 E2 已落地稳定 panel registration seam 且双方只追加独立 panel 文件 |

## 7. 不在本计划内（明确边界）

以下属 `docs/architecture/04-editor/11-editor.md` 的终态设计，**不在 UI 地基范围**，待地基稳定后单独立计划：
PIE / Prefab 工作流 / 插件 DLL API / 多窗口与 4-View / 自动保存与崩溃恢复 / 命令行项目系统 /
缩略图异步管线 / 主题可视化编辑 / Sequencer / Blueprint / Material Editor（L10）。

`imguizmo` / `implot` / `imnodes` 仅在 `duct_editor_widgets` 实际需要 Gizmo/Plot/Node 控件时再加入
`vcpkg.json`，不提前引入。

**imgui binding feature 明确不开**：`sdl3-binding`、`vulkan-binding` 只为官方 `imgui_impl_sdl3`/`imgui_impl_vulkan`
服务——本计划自写 platform→IO 桥与 RHI 渲染后端，两者都不用，且开了会把 SDL/Vulkan binding 头拉进
`duct_imgui_backend`，与"backend 不得 include SDL/Vulkan 头"的边界规则正面冲突。仅当将来要建**隔离的对照/测试
target**（直接对比官方后端）时，才在那个独立 target 上单独评估开启，主 backend 永不开。

---

## 8. 推进顺序总览

```text
E0 依赖 + 目标骨架（Application factory + event routing + 拆 L11/L12 + include 边界 + archmap/docs 同步）
  -> E1 duct_imgui_backend：platform text/DPI/IME + RHI blend/frame resource + 字体 + 自写 RHI 后端 ← 强生命周期，单模型
  -> E2 AddTonemapPass texture target + ViewportColor(LDR) + editor render path 单 swapchain pass      ← 强生命周期，单模型
  -> E3 Viewport 面板贴图 + resize/frame-slot descriptor 生命周期（跟随面板尺寸）
  -> E4 EditorReflectionContext + ComponentInspectorRegistry + 只读 Hierarchy/Inspector（反射绘制）
  -> E5 通过 Application event routing 收口输入穿透
  => editor v0 闭环：能停靠 / 能看场景(颜色正确) / 能只读检视实体
```

> **每个任务包内已内置对应的承重缺口前置**（§0 缺口表 → §1.1、§1.4–1.9 决策 → E0–E5 前置步骤），
> 不存在"先按旧方案 E0 开工、半路撞墙再回头补"的情况。慢一点、逐缺口落实，但不留 shortcut 债。

完成 v0 后的下一台阶（非本计划）：Editor World + Selection 命令化 + Gizmo（届时再引入 ImGuizmo）
+ 拾取（core 数学已就位）+ Undo/Redo。这些都在本分层之上叠加，不回改地基。

