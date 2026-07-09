---
id: dgui
layer: 8
title: DGUI
status: v0
path: engine/ui/dgui/
group: editor-ui
cmake_targets: [duct_dgui]
depends_on: [core, imgui-theme, ui-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L8: DGUI

## 职责

`duct_dgui` 是 Duct-owned editor UI visual foundation。它建立在 Dear ImGui 即时模式 substrate
之上，但把产品 UI 需要的视觉语言、布局指标、frame 统计和后续绘制 primitive / 质量层级 /
视觉预算合同收口到 Duct 自己的 API。

Batch 4 已创建真实 `duct_dgui` target、public Duct-owned geometry types、per-frame
`DguiContext`、style resolver、layout helpers、pixel snapping 和 frame stats collection。Batch 5
已新增 visual budget、quality resolver、effects policy 基础和 blur request 数据模型。Batch 6
已新增 draw primitives、cheap shadow 和 simple gradient drawing。Batch 7 已新增第一批 certified
base widgets 与 virtual list helper。Batch 9 已接入 Product-tier texture shadow / noise overlay
的真实 texture path。Batch 10 已新增 Cinematic blur request gate 与 one-request-per-frame contract；
真实 offscreen blur pass 和更完整产品控件仍属后续批次。

## 依赖

`duct_dgui` target 依赖：

- `duct_core`：`Result<T>` / `ErrorCode`、基础 math 类型和轻量数据结构。
- `duct_imgui_theme`：theme runtime tokens、font role、color/spacing/font token 语义。
- `duct_ui_runtime`：已初始化的 `UiDrawContext`、theme store、icon registry 和后续 UI texture
  policy view。
- `imgui`（PRIVATE）：仅在实现文件中调用 Dear ImGui draw list / item API。

`duct_dgui` 不依赖 `duct_imgui_backend`。backend 拥有 ImGui context、platform input、font atlas、
UI texture registry、RHI renderer 和 GPU-backed texture 生命周期；DGUI 只消费 `ui-runtime`
暴露的 borrowed runtime services，并在实现内部向当前 ImGui context 发出绘制命令。

## 非职责

- 不拥有 ImGui context、RHI device、window、swapchain、command list 或 frame loop。
- 不加载或注册 GPU texture；texture 注册与预算仍属于 `duct_imgui_backend`，策略视图属于
  `duct_ui_runtime`。
- 不直接访问 ECS、Scene、Resource、Application、editor framework、editor panels、editor app、
  runtime app 或 labs。
- 不定义 Project Manager、Content Browser、Console、Profiler、Settings 等产品流程；Project
  Launcher v0 由 `editor-app` 拥有，只作为上层 consumer 使用 DGUI/certified widgets。
- 不作为 runtime game UI 系统；`runtime-ui` 仍是独立 planned 模块。
- 不提供 silent fallback：缺 theme、缺 icon、缺 font、缺 effect texture、invalid budget 或预算不足都
  必须显式返回 `Err` 或通过声明的 resolved quality / downgrade reason 暴露。
- 不实现真实 blur/offscreen render pass，不执行 blur pass，也不伪造 blur 视觉效果。Batch 10 只收集
  Cinematic blur request，并把请求是否被 resolved quality / offscreen pass budget 接受显式暴露。
- 不加载或注册 texture shadow / noise GPU 资源；Batch 9 的 effect texture 生命周期仍由
  `duct_imgui_backend` 拥有，`duct_ui_runtime` 只暴露 borrowed catalog。DGUI 只在 Product/Cinematic
  quality 显式允许且对应 catalog texture 可用时绘制。
- 不实现 rounded gradient fill 或 offscreen blur；Batch 6 的 cheap shadow 仍是低成本
  `AddRectFilled` 多层 effect，gradient 仍是 `AddRectFilledMultiColor` simple gradient。
- 不提供 Project Manager / Content Browser 等产品 workflow；Batch 7 widgets 仅是可复用基础控件与
  foundation shell。已接入的 Project Manager 仍归 `editor-app` 产品入口所有，不归 DGUI 所有。

## 分层关系

目标依赖形状：

```text
duct_imgui_backend
  owns ImGui context, input bridge, font/icon/effect texture registration, RHI renderer
        |
        v
duct_imgui_theme
  defines source/runtime design tokens and font role specs
        |
        v
duct_ui_runtime
  owns initialized theme store, icon registry, and UI texture policy view
        |
        v
duct_dgui
  owns Duct visual facade, layout metrics, draw primitives, base widgets, quality policy, frame stats
        |
        v
duct_editor_widgets
  owns editor-specific compatibility widgets; composes DGUI where the public contract is certified
        |
        v
product editor surfaces
  own product behavior only
```

`duct_editor_widgets` 当前以 PRIVATE 依赖消费 `duct_dgui`，button / status 兼容 API 内部组合 DGUI
style/widgets/primitives。editor-specific gizmo / viewport adapter 仍由 `duct_editor_widgets` 拥有，不迁入 DGUI。

## 生命周期 Owner

启动顺序的目标合同：

1. app/lab 创建 window、RHI device、VFS 和 editor/lab render path。
2. `duct_imgui_backend` 初始化 ImGui context、platform input、texture registry、font atlas、
   icon/effect texture upload/register 和 RHI renderer。
3. `duct_ui_runtime` 在 backend context 和 atlas 可用后解析 theme/font/icon runtime state，并以
   backend 返回的 packed texture id / size 初始化 optional effect texture catalog。
4. 每帧 `EditorUiRuntime::CreateDrawContext()` 借出 `UiDrawContext`，其中包含只读 texture policy 与
   effect texture catalog。
5. `dgui::BeginDguiFrame()` 校验 draw context、theme store、icon registry 和 texture policy，
   解析 `DguiStyle`，返回 per-frame borrowed `DguiContext`。
6. `dgui_lab` DGUI QA surface、editor shell、Project Manager 或 certified widgets 通过 DGUI /
   certified widget API 绘制。Batch 5 的
   `ResolveDguiQuality()` 根据 declared budget 与上一帧 stats 生成 deterministic quality policy；
   Batch 6 的 cheap shadow / gradient draw API 显式接收 resolved quality，quality disabled 时
   不绘制但返回 `Ok`；Batch 9 的 texture shadow / noise overlay 在 Product/Cinematic quality
   打开时读取 `UiEffectTextureCatalog` 并发出 `AddImageQuad` / `AddImage`；invalid input 和缺 effect
   texture 仍返回 `Err`，不能局部 silent fallback。Batch 10 的 `DguiEffectsFrame` 收集 Cinematic
   blur request：Basic / Refined / Product quality 不接受 blur，Cinematic quality 仅在
   `maxOffscreenPasses > 0` 时接受一条 request；重复 request 或 invalid request 返回 `Err`。
7. `duct_imgui_backend` 结束帧并渲染 draw data；`CollectDguiFrameStats()` 在 `ImGui::Render()`
   后读取 current draw data，统计 cmd lists、draw commands、vertices、indices 和 texture
   switches。当前没有真实 offscreen pass owner，因此 `CollectDguiFrameStats()` 的
   `offscreenPasses` 仍来自外部/未来 integration；`dgui_lab` QA surface 只展示 Batch 10 blur request gate 的
   accepted request count，不把 request 伪装成已执行 render pass。

所有 DGUI context 都是 per-frame borrowed facade，不延长 backend、runtime、theme、icon registry
或 texture 的生命周期。

## 公共 API 边界

DGUI public headers 必须自包含，并默认暴露 Duct-owned geometry / style / layout / stats / visual
budget / effects request 类型。公共头文件不得暴露 Dear ImGui internal 类型，尤其不得出现 `ImRect`。
实现文件可以局部转换为 `ImVec2` 或 ImGui internal helper，但该转换不能进入 public contract。

允许 public API 依赖 Dear ImGui stable public 类型只应作为明确设计决策；默认选择是
`DguiVec2`、`DguiRect`、`DguiStyle`、`DguiSplit3`、`DguiRowColumns`、`DguiFrameStats`、
后续 `DguiVisualBudget`、`DguiResolvedQuality` 等 Duct-owned 类型。

## 当前 v0

- `duct_dgui` static library 已接入 `engine/ui/CMakeLists.txt`，PUBLIC 依赖 `duct_core`、
  `duct_imgui_theme`、`duct_ui_runtime`，PRIVATE 依赖 `imgui::imgui`。
- `DguiVec2` / `DguiRect` 是 public geometry 边界；public headers 不暴露 `ImRect` 或 Dear ImGui
  internal 类型。
- `BeginDguiFrame(const ui_runtime::UiDrawContext&)` 校验 theme store、icon registry、
  texture policy，并通过 `ResolveDguiStyle` 创建 per-frame borrowed `DguiContext`。
- `ResolveDguiStyle` 通过 `imgui_theme::TryColor` / `TrySpacing` 读取 theme runtime store；空 store
  或缺失 role 返回 `Err`，不生成零值 fallback。
- `DguiMetrics` 从 theme runtime spacing / rounding / border 派生，随 dpi-scaled runtime tokens
  确定性缩放。
- `Split3`、`RowColumns` 和 pixel snapping helpers 使用 `DguiRect`。`RowColumns` 固定表达
  product row 的 `icon` / `main` / `version` / `status` / `chevron` 分栏契约，供 Project list、
  Content Browser list 和 certified dense rows 复用。负宽度、负 gap、反向 rect 或超出可用宽度的布局描述
  返回 `Err`，不静默 clamp。
- `CollectDguiFrameStats()` 仅读取当前 ImGui draw data；无 current context 或未渲染 draw data 返回
  `Err`。
- `DguiVisualTier`、`DguiVisualBudget`、`DguiResolvedQuality` 和默认预算常量已落地：
  `kDguiFoundationGalleryBudget`、`kEditorDefaultBudget`、`kProductSurfaceBudget`、
  `kCinematicBudget`。
- `ResolveDguiQuality()` 对 Basic / Refined / Product / Cinematic 四档做确定性能力映射；invalid
  budget 确定性返回 Basic，并通过 `downgradeReason` 暴露 `"invalid visual budget"`。请求 Cinematic
  但 `maxOffscreenPasses == 0` 时会确定性降到 Product，并通过 `"offscreen pass budget unavailable"`
  暴露静态预算不足。
- `adaptiveQuality=true` 时，上一帧 draw commands、vertices、indices、texture switches 或 offscreen
  passes 超出预算会降一级 quality，并给出显式 `downgradeReason`；`adaptiveQuality=false` 时不因上一帧
  stats 超预算降级，但 invalid budget 仍按 invalid 处理。
- `DguiBlurRequest`、`ValidateDguiBlurRequest()`、`DguiEffectsFrame` 和
  `DguiEffectsFrameStats` 已落地。`DguiEffectsFrame::Begin()` 接收 resolved quality 与
  `maxOffscreenPasses`；`RequestBlur()` 先验证 request，随后强制每帧最多一次 blur request。Basic /
  Refined / Product quality 返回可诊断 disabled result；Cinematic quality 且 offscreen budget 可用时接受
  1 个 request；budget 不可用时返回可诊断 unavailable result；未 Begin、重复 request、invalid request
  返回 `Err`。
- `DrawSurface`、`DrawBorder`、`DrawVerticalAccent`、`MeasureText`、`DrawTextClipped`、`DrawIcon`、
  `DrawCheapShadow`、`DrawGradientSurface`、`DrawTextureShadow` 和 `DrawNoiseOverlay` 已落地。所有
  draw API 返回 `Result<void>`，验证
  `DguiContext`、当前 ImGui context/window、Duct-owned rect finite/non-empty、role range 和
  thickness/width/radius/layers/opacity 等输入。
- `MeasureText` 与 `DrawTextClipped` 接受独立的 `imgui_theme::EditorFontRole`，默认 `Ui`。
  `DguiTextRole` 仍只表达文本颜色/状态，不承担 typography 语义。文本测量和绘制都会从
  `UiDrawContext.theme->Current()->fonts[fontRole]` 取真实 `ImFont*` 与 `sizePx`，校验缺 theme、
  越界 role、null font 或非正字号并返回 `Err`，不会静默退回当前 ImGui font stack。
- `DrawIcon` 只通过 `ui_runtime::UiIconRegistry::Icon(role)` 查找 raster icon；缺 icon registry、
  缺 role 或 out-of-range role 返回 `Err`，不会假成功或退回文本/占位图标。
- `DrawCheapShadow` 和 `DrawGradientSurface` 显式消费 `DguiResolvedQuality`。`cheapShadow=false`
  或 `gradient=false` 时是 declared-quality no-op；输入无效仍先返回 `Err`。
- `DrawTextureShadow` 和 `DrawNoiseOverlay` 显式消费 `DguiResolvedQuality` 与
  `ui_runtime::UiEffectTextureCatalog`。`textureShadow=false` / `noiseTexture=false` 时是
  declared-quality no-op；Product/Cinematic quality 打开但缺 shadow/noise atlas 时返回 `Err`，不回退到
  cheap shadow、flat color 或空白 fake success。
- `Button` / `IconButton`、`StatusBadge`、`DenseRow`、`Card`、`SidebarItem` 和 `SearchBox` 已落地为
 第一批 certified base widgets。Button variant 覆盖 Primary / Secondary / Danger / Ghost；
  interaction state 覆盖 Idle / Hovered / Pressed / Disabled / Selected；disabled button 不产生
  click。StatusBadge 覆盖 Neutral / Success / Warning / Error。DenseRow / Card / SidebarItem /
  SearchBox 当前是 foundation shell，但都有真实 ImGui item、输入校验和可测试状态。
- `DguiVirtualList` 封装 Dear ImGui list clipper，public header 只暴露 Duct-owned desc/range/step 与
  RAII helper，不暴露 `ImGuiListClipper` 或 ImGui internal 类型。invalid count、invalid item
  height、缺 live ImGui context/window、Begin/Step/End 顺序错误均返回 `Err`。
- Batch 6+ draw/widgets implementation 仅在 `.cpp` 内把 `DguiRect` / `DguiVec2` / role colors 转换为 ImGui
  draw-list 调用；public headers 不暴露 `ImRect`、`ImDrawList` 或 `ImTextureID`。

## Backend Texture Budget 合同

backend 默认预算仍保持 3 个 UI texture，覆盖 font atlas、viewport texture、icon atlas 的轻量路径。
Product-tier DGUI effect path 必须由调用方在 `ImGuiBackendDesc::textureBudget.maxTextures` 中显式请求
更大预算；`dgui_lab` QA path 当前使用 `kDguiFoundationGalleryBudget.maxUiTextures`，并在 Initialize 阶段加载/register
noise atlas 与 shadow atlas。

DGUI Product / Cinematic 路径需要更多 UI texture（noise atlas、shadow atlas、thumbnail cache、
future offscreen/effect textures）时，必须通过 backend descriptor 显式请求更大预算。目标行为是：

- 默认路径保持 3，不破坏现有 editor/backend-only tests。
- `dgui_lab` QA path / editor DGUI 产品路径显式传入更大的 budget。
- budget 超限继续返回 `DescriptorPoolExhausted` 或通过 DGUI resolved quality 暴露降级原因。
- 禁止 hidden dynamic growth、普通帧 `WaitIdle()` fallback、per-frame descriptor reset 或假成功。

## 设计决策

| 决策 | 理由 |
|------|------|
| DGUI 作为 `ui-runtime` 与 `editor-widgets` 之间的 facade | Runtime service ownership 已在 `duct_ui_runtime`；editor-specific composition 应留在 `duct_editor_widgets`。DGUI 只承载通用视觉合同。 |
| `status: v0` 且 `cmake_targets: [duct_dgui]` | Batch 4 已落地可构建 target、context/style/layout/stats 和单测；后续 draw/effects/widgets 仍不能按已实现处理。 |
| public headers 禁止 `ImRect` | `ImRect` 是 ImGui internal helper，不是 Duct 长期 public ABI。DGUI API 必须由 Duct-owned geometry 表达。 |
| 纹理预算显式扩大，不 silent growth | DGUI 视觉质量需要更多 texture，但资源预算必须可诊断、可测试、可降级，不能隐藏在 backend 内部增长。 |
| quality resolver 只产出策略，不伪造视觉能力 | Batch 5 只闭合 visual budget/effects policy contract；Batch 6/9 已分别为 cheap shadow/gradient 与 Product texture shadow/noise 提供真实 draw-list implementation；Batch 10 只接受/拒绝 Cinematic blur request，真实 blur 仍必须由后续 offscreen owner 实现或显式降级。 |
| effect texture ownership 留在 backend/runtime | Batch 9 的 noise/shadow atlas 由 `duct_imgui_backend` Initialize 阶段加载/register，`duct_ui_runtime` 暴露 catalog，DGUI 只消费 borrowed texture id/size 并绘制；没有 per-frame upload。 |
| cheap effects 先落地低成本 draw-list 实现 | Batch 6 的 cheap shadow 用最多 4 层 `AddRectFilled`，simple gradient 用 `AddRectFilledMultiColor`；Batch 9 texture shadow/noise 使用 Product-tier atlas，不引入 rounded gradient fill、blur 或 offscreen pass owner。 |
| blur request 先做 gate，不执行 pass | 当前还没有 offscreen render pass owner；因此 Batch 10 只落地 request 数据、输入验证、resolved-quality/budget gate 和 one-request-per-frame contract，避免让调用方误以为 blur 已可见执行。 |
| 第一批 widgets 组合 DGUI primitive 而非产品 workflow | Batch 7 的 Button、StatusBadge、DenseRow、Card、SidebarItem、SearchBox 只闭合视觉/交互 foundation；产品流程仍必须由上层 editor surfaces 拥有。 |
| virtual list public API 隐藏 ImGui clipper | 产品层只看到 Duct-owned range contract；`ImGuiListClipper` 生命周期和调用顺序封装在 DGUI 实现中。 |
| DGUI QA、工具参考壳与产品面分离 | DGUI 是 foundation，不拥有 Project Manager / Content Browser 等产品 flow；`dgui_lab` 只保留 DGUI QA surface。`labs/ui/tool_shell_reference` 只服务未来 workbench 工具壳视觉 brief，不是 Duct Engine 产品 UI、editor-app UI 或 DGUI runtime 风格规范。当前产品主线是 DGUI → certified widgets → `editor-app` 手搓产品面；不得把 `dgui_lab` QA router/app state 当作产品壳。 |
| `ResolveDguiStyle` 只映射 role，不改色彩空间 | DGUI surfaces/strokes/texts 直接借用 theme runtime 的 linear `float4`。作者采 sRGB hex，转换只发生在 `imgui_theme` source factory；DGUI 不做 sRGB↔linear，也不做提亮补偿。调试回采用 `LinearColorToSrgb8()`。 |
