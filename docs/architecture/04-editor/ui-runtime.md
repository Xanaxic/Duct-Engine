---
id: ui-runtime
layer: 7
title: UI Runtime
status: v0
path: engine/ui/ui_runtime/
group: editor-ui
cmake_targets: [duct_ui_runtime]
depends_on: [core, imgui-theme]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: UI Runtime

## 职责

`duct_ui_runtime` 是 editor/lab 共用的 UI runtime owner。它把 `imgui-theme`
的三段式 token API 收口成一个显式初始化边界：

1. 通过调用方注入的 `IEditorFontResolver` 解析字体。
2. 将主题写入当前 ImGui context 的 `ImGuiStyle`。
3. 持有 `EditorThemeRuntimeStore`、raster-atlas `UiIconRegistry`、UI texture policy view 和
   optional effect texture catalog。
4. 为 UI 绘制代码提供只含 borrowed runtime service 的 `UiDrawContext`。

本模块不拥有 ImGui context、RHI device、window 或 frame loop；这些仍由
`duct_imgui_backend` 和 app/lab render path 拥有。它也不拥有 backend texture registry、GPU
texture 生命周期，且不负责加载 noise/shadow/thumbnail/blur 等 effect 资源；noise/shadow 只以
backend 提供的 packed texture id / size 描述进入 runtime catalog。

## 依赖

- `duct_core`：`Result` / `ErrorCode`。
- `duct_imgui_theme`：theme token、font resolver、runtime store。
- `imgui`（PRIVATE）：`BuiltInImGuiFontResolver` 读取当前 ImGui context 中的内置字体。

不依赖 `duct_imgui_backend`、`duct_editor_framework`、`duct_editor_panels`、`duct_application`。

`duct_dgui` 是已落地的上层视觉 facade。`duct_ui_runtime` 仍是 initialized runtime service
owner：它持有 theme store、icon registry、texture policy view 和 effect texture catalog；DGUI 只借用
这些服务形成 per-frame `DguiContext`，不得反向拥有 runtime、backend 或 GPU texture 生命周期。

## 当前 v0

- `EditorUiRuntime::Initialize(desc)` 校验 font resolver、dpi、icon atlas descriptor 与 generated
  icon manifest，解析并应用 `DuctIndustrialGraphite` 主题，初始化 theme store、icon registry 和
  UI texture policy / effect texture catalog。icon atlas 只有在 registry apply 成功后才计入
  `IconAtlas` availability；noise/shadow availability 从实际 effect texture descriptors 派生，不接受
  policy-only 声称可用。
- 产品 editor 和 UI Lab 路径使用 `duct_imgui_backend::ImGuiFontRegistry` 作为 runtime font
  resolver：render path 通过 `/engine/ui/fonts/*.ttf` VFS 解析 Inter / JetBrains Mono，按当前
  window `dpiScale` 注册 scaled `fontAssets`，然后用同一个 `dpiScale` 初始化/解析
  `DuctIndustrialGraphite` runtime tokens。
- `BuiltInImGuiFontResolver` 从 editor-app 迁入 engine UI runtime，仍只接受
  `ImGuiDefault/Regular`，缺当前 context 或空 font atlas 时返回 `Err`。它只服务 backend-only /
  轻量测试路径，不声明支持 Inter、JetBrains Mono 或产品 Graphite 字体。
- `EditorIconRole` 与 runtime atlas mapping 由
  `tools/ui_icon_atlas/build_editor_icon_atlas.py` 从
  `resources/source/design/editor_icons.manifest.json` 生成：
  `engine/ui/imgui_theme/generated/editor_icon_roles.generated.h` 定义语义角色，
  `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h` 定义 atlas virtual path 与
  role→atlas rect manifest。
- `UiIconRegistry::ApplyAtlas(UiIconAtlasDesc, UiIconManifestDesc)` 不再推断固定 grid；它只接受
  后端已上传/register 的 texture id 和 generated manifest。manifest 缺失、role 数量不匹配、重复
  role、越界 role、atlas index 越界、rect 越界、未覆盖全部 role 均返回 `Err`。`Icon(EditorIconRole)`
  返回 neutral packed texture id、UV rect、pixel size。role 越界或未初始化返回 `Err`。
- `UiTexturePolicy` 暴露只读 diagnostics view：`maxTextures`、reserved slot 总数、role count，以及
  每个 `UiTextureRole` 的 configured / required / available 状态。默认 policy 为
  `IconAtlas/Permanent/1/required`、`NoiseAtlas/Permanent/1/optional`、
  `ShadowAtlas/Permanent/1/optional`、`ThumbnailCache/Session/0/optional`、
  `BlurTransient/Transient/0/optional`。
- texture policy 初始化校验 `maxTextures > 0`、role/availability role 在枚举范围内、role 不重复、
  availability 不重复、reserved slots 不超过 budget。required role 的 `availableSlots` 必须至少满足
  `reservedSlots`；未知或未配置 role 查询返回 `Err`。
- `UiEffectTextureCatalog` 接受 `NoiseAtlas` / `ShadowAtlas` descriptor，校验 role、非零 packed
  texture id、非零 size 和重复 role；缺 descriptor 是合法 absent 状态，Product-tier DGUI helper 使用时会
  返回可诊断 `Err`。
- `CreateDrawContext()` 返回 frame 可借用的 theme/icon service、texture policy 和 effect texture
  catalog 指针；runtime 未初始化时返回 `Err`，调用方不得从未初始化 runtime 借出裸指针。
- `EditorUiRuntime::Reset()` 清空 initialized flag、theme store、icon registry、texture policy view 和
  effect texture catalog，使 app/lab render path 可以在 backend teardown 后显式重初始化；它不销毁
  ImGui context、font atlas 或 backend texture registry。

## 设计决策

- **runtime 只接管 owner，不接管 backend**：ImGui context 和 GPU 渲染生命周期仍属于
  `duct_imgui_backend`。runtime 在 context 已创建、font atlas 可解析、icon atlas 已由 backend
  upload/register 后初始化。
- **产品字体解析来自 backend registry**：UI runtime 不直接读字体文件，也不拥有 atlas。产品/lab
  render path 必须在 backend 初始化时提供真实 `fontAssets`，随后把 backend registry 作为
  `IEditorFontResolver` 传入。缺字体、重复字体或 dpiScale 不匹配应显式 `Err`，不能回退到
  BuiltIn resolver。
- **icon 语义 API 稳定，资源布局可变**：调用方只依赖 `EditorIconRole`；atlas 尺寸、packing
  方式、role→rect 映射由 generated manifest 隔离。当前 checked-in atlas 由
  `resources/source/design/{brand,icons/<size>}/*.svg`（`class` 只有 `brand`/`icon` 两种）与 manifest
  生成，runtime 不再把 4x3 grid、
  whole-atlas `sourceRect` 或 enum ordinal 顺序当作 ABI。
- **不提供 icon fallback**：缺 atlas、缺 manifest、缺 role、越界 role、零 texture id 都显式 `Err`。
  产品面不能用文字、空白、默认图标或 fake success 代替 raster atlas。
- **texture policy 只描述预算与可用性，不扩容 backend**：`duct_ui_runtime` 不扩大
  `duct_imgui_backend` 的 texture registry，不上传 texture，不实现 thumbnail cache、LRU 或 blur
  pass。调用方必须显式提供 effect descriptors；runtime 根据 descriptors 推导 noise/shadow availability
  并暴露只读 view。
- **required permanent texture 缺失即失败**：例如 `IconAtlas` 或被产品 tier 明确要求的 permanent
  texture role，如果 availability 小于 reserved slots，初始化返回 `Err`。Product/Cinematic 质量层使用的
  optional texture（如 noise/shadow atlas）可以 absent；Product helper 使用 absent texture 时返回
  可诊断 `Err`，runtime 不能静默替换成 blank/fake texture。
- **draw context 是 borrowed view**：它不延长 runtime 生命周期，不缓存 app/engine services，
  只把主题、icon registry、texture policy 和 effect texture catalog 暴露给 gallery/widget 绘制。
- **Reset 只重置 runtime owner 状态**：backend teardown、GPU texture/sampler 销毁、ImGui context
  生命周期仍属于调用方。Reset 后 `CreateDrawContext()` 必须返回 `Err`，直到调用方用新的 backend/font/icon/effect
  descriptors 重新 `Initialize()`。
- **DGUI 消费 runtime，不接管 runtime**：DGUI primitives 必须通过 `UiDrawContext`
  读取 theme/icon/texture policy/effect catalog。缺 runtime 初始化、缺 required texture role、缺 Product
  effect texture 或预算不足要显式 `Err` / downgrade reason，不能在 DGUI 层静默替换成空白、文字或默认贴图。
