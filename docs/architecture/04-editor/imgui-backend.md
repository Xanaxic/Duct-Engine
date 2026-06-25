---
id: imgui-backend
layer: 7
title: ImGui Backend
status: v0
path: engine/ui/imgui_backend/
group: editor-ui
cmake_targets: [duct_imgui_backend]
depends_on: [core, imgui-theme, rendering-rhi, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: ImGui Backend

## 职责

通过平台抽象层消费事件和窗口信息、通过 RHI 抽象层渲染，将 Dear ImGui 集成进引擎。
绝不直接包含 SDL3 或 Vulkan 头文件。
提供 ImGui 上下文初始化、每帧 NewFrame/Render 调用以及 asset-backed font registry、字体 Atlas、
编辑器 raster icon atlas 和 DGUI Product-tier effect atlas 上传/register。

`duct_imgui_backend` public header 暴露 `ImGuiFontRegistry`，该 registry 实现
`imgui_theme::IEditorFontResolver`。因此 backend 对 `duct_imgui_theme` 是显式 public 依赖，
不是由 app/lab 消费者偶然补链。

## 约束

- 禁止包含 `engine/rendering/vulkan/` 内部头文件
- 禁止包含 SDL3 平台实现头文件（`engine/platform/sdl3/`）
- 禁止调用 sdl3-binding 或 vulkan-binding ImGui 后端
- Dear ImGui 本体是 editor-ui 栈的 public UI substrate；SDL/Vulkan official backend 头
  (`imgui_impl_*` / `backends/imgui_impl_*`) 仍然禁止

## 组成模块

| 模块 | 职责 |
|------|------|
| `ImGuiContextOwner` | ImGui 上下文唯一生命周期所有者；启用 docking，显式禁用 multi-viewport；保持 legacy font-atlas 路径（不设 `RendererHasTextures`） |
| `ImGuiPlatformInput` | `platform::Event` → ImGui IO（鼠标/键盘/滚轮/文本/焦点）；高 DPI IME 坐标换算；OS cursor request 同步；capture flags |
| `ImGuiFontRegistry` | `ImGuiBackendDesc::fontAssets` → `AddFontFromFileTTF`；按 `family/style/sizePx` 精确解析 `IEditorFontResolver` 请求；无默认字体 fallback |
| `ImGuiFontAtlas` | `GetTexDataAsRGBA32` → RHI 纹理（staging buffer + `CopyBufferToTexture`） |
| `ImGuiTextureAsset` | backend-private stb PNG decode → RGBA8 RHI texture/sampler；服务初始化期注册的 icon/noise/shadow UI texture asset |
| `ImGuiIconAtlas` | 兼容 wrapper；内部复用 `ImGuiTextureAsset` 加载 `/engine/ui/icons/duct_editor_icons.png` 这类 editor raster atlas |
| `ImGuiTextureRegistry` | 稳定 `UiTextureId`（index+generation）→ per-frame-slot bind group；in-flight-safe resize；由 `ImGuiBackendDesc::textureBudget.maxTextures` 提供的显式固定预算 |
| `ImGuiRhiRenderer` | draw-data CPU 重打包 + 自写 RHI 渲染路径 + `DrawIndexed` |
| `ImGuiBackend` | facade，组合以上模块，驱动 BeginFrame/EndFrame/Render，并在提供 icon/noise/shadow atlas path 时公开稳定 `UiTextureId` + pixel size |

## E1 状态

已实现：
- `ImGuiContextOwner`
- `ImGuiPlatformInput`
- `ImGuiFontRegistry`（Batch 3）：从调用方提供的真实 TTF asset path 注册 editor 字体，作为
  `imgui_theme::IEditorFontResolver` 注入 UI runtime。
- `ImGuiFontAtlas`
- `ImGuiTextureRegistry`
- `ImGuiTextureAsset`：从调用方传入的 repo PNG path 解码/upload/register 初始化期 UI texture asset；
  缺文件、空文件、非法 PNG、零尺寸或重复加载全部返回 `Err`。
- `ImGuiIconAtlas`（E7.4 compatibility wrapper）：复用 `ImGuiTextureAsset` 上传 editor icon atlas。
- optional Product-tier effect atlas path：`ImGuiBackendDesc::noiseAtlasPath` /
  `shadowAtlasPath` 非空时，Initialize 阶段加载/register noise atlas 与 shadow atlas，并通过
  `GetNoiseAtlasInfo()` / `GetShadowAtlasInfo()` 暴露 packed texture id + pixel size；缺失或注册超预算
  显式 `Err`，不伪造 blank texture。
- `ImGuiRhiRenderer`
- `ImGuiBackend` facade
- 自写 RHI 渲染路径（不经 imgui_impl_* 官方后端）
- committed SPIR-V shader 运行时加载（`shaders/imgui/imgui.{vert,frag}.spv`，不在运行时编译）
- platform mouse cursor request 支持：初始化时启用 `ImGuiBackendFlags_HasMouseCursors`；
  `ImGuiBackend::EndFrame(platform::Window&)` 在 UI 提交后、`ImGui::Render()` 前读取
  `ImGui::GetMouseCursor()` 并通过 `platform::Window` 同步 OS cursor。尊重
  `ImGuiConfigFlags_NoMouseCursorChange`（不调用窗口 cursor API）；`io.MouseDrawCursor` 或
  `ImGuiMouseCursor_None` 会隐藏 OS cursor。当前 ImGui cursor closure 映射为
  `Arrow/TextInput/ResizeAll/ResizeNS/ResizeEW/ResizeNESW/ResizeNWSE/Hand/Wait/Progress/NotAllowed`；
  `platform::CursorShape::Crosshair` 是平台能力，不属于 ImGui 映射闭包。
  Cursor request 构造逻辑仅保留在 backend internal detail seam 供单元测试覆盖；产品入口只通过
  `ImGuiPlatformInput::UpdateMouseCursor(platform::Window&)`。
- GPU smoke gate：`duct_test_imgui_backend_gpu` 在 `DUCT_ENABLE_GPU_TESTS` 下创建真实 Vulkan
  window/device/swapchain，初始化 `ImGuiBackend`，注册并更新一个额外 UI texture，然后在
  swapchain render pass 中执行 `ImGuiBackend::Render()`。该测试只钉住不崩溃和 Result-Ok 的
  真实 GPU draw/descriptor 路径，不声明 pixel correctness。

Batch 3 font registry 固定约束：
- 初始化顺序为 `Create ImGui context -> AddFontAssets(ctx, fontAssets) -> Build font atlas ->
  upload/register font atlas -> optional icon atlas -> optional effect atlases -> renderer`。`fontAssets` 为空时保留
  backend-only 测试路径，继续允许 ImGui default atlas。
- `ImGuiFontRegistry::AddFontAssets` 对空 context、空 family/style、非正 size、缺失或非 regular
  file 的 path、重复 `family/style/sizePx`、`AddFontFromFileTTF` 失败全部返回 `Err`。backend
  初始化期间发生这些错误必须清理 context/input/registry，不进入半初始化状态。
- `ResolveFont` 只做 exact `family/style` + 约 0.01px epsilon 的 size 匹配；未知字体或空
  `ImFont*` 返回 `Err`。不回退到 ImGui default。

固定约束（E1 anti-shortcut gate）：
- `ImGuiBackendDesc::textureBudget.maxTextures` 是 backend UI texture registry 的唯一预算入口。
  默认值保持 E7 行为：font + viewport + icon atlas，默认最多 3 个 `UiTextureId`。现有调用方
  不设置该字段时行为不变；显式传 `0` 会由 registry 初始化校验返回 `Err`。
- 预算是固定上限而不是增长策略。超出显式预算继续返回 `DescriptorPoolExhausted`，不静默扩容。
  DGUI Product / Cinematic 路径加载 noise atlas、shadow atlas、thumbnail cache 或后续 effect
  textures 时，必须通过 backend 初始化描述显式请求更大的 UI texture budget；这不是 hidden dynamic
  growth，也不能通过普通帧 `WaitIdle()`、per-frame descriptor reset 或假成功绕过预算。
- icon atlas path 可为空以支持 backend-only/non-icon 单测；editor/lab 产品集成必须传入
  `/engine/ui/icons/duct_editor_icons.png` 经 VFS 解析后的真实路径，并把 `GetIconAtlasInfo()`
  结果传给 `duct_ui_runtime`。
- noise/shadow atlas path 可为空以保持 Basic/Refined/editor-light path；DGUI Product/Cinematic
  helper 使用对应 texture 时，如果 runtime catalog 缺 descriptor，会返回显式 diagnostic `Err`。
- 不扩展 RHI `VertexFormat` / index 类型：顶点在 CPU 端重打包为浮点格式，索引加宽为 `uint32`。
- 不直连 SDL：cursor shape/visibility 只能通过 `platform::Window` 抽象同步，禁止包含 SDL
  头文件或调用 official SDL ImGui backend。

