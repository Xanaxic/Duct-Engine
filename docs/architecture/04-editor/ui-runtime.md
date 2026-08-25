---
id: ui-runtime
layer: 7
title: UI Runtime
status: v1
path: engine/ui/ui_runtime/
group: editor-ui
cmake_targets: [duct_ui_runtime]
depends_on: [core, ui-theme]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: UI Runtime

## 职责

`duct_ui_runtime` 是每帧 UI service view 的 owner。它初始化并持有 `UiThemeRuntimeStore`、
raster `UiIconRegistry`、UI texture policy 和 backend-owned icon/texture snapshots，
然后借出 `UiDrawContext`。draw context 只暴露只读 theme/icon/texture service 与一份不可变的
`UiScaleEnvironment`；它不暴露字体 resolver。所有 product surface 必须消费 theme 已解析的
`UiFontBinding` role，不能自行请求字号或接触 native atlas。runtime 不创建 native context、不运行
frame loop、不拥有 GPU texture 生命周期，也不决定产品页面或 workflow。

DGUI 始终使用 binding 携带的逻辑字号绘制；surface 传入的 expected size 只做一致性校验。局部常量
与主题 role 尺寸不一致时必须显式失败，禁止通过 native font resampling 隐藏合同漂移。

## 依赖

- `duct_core`：`Result`、错误码和数据类型。
- `duct_ui_theme`：主题 source/runtime token、字体 resolver 和 icon role。

不依赖 `duct_imgui_backend`、editor framework/panels 或 application。backend 通过
`IUiFontResolver` 和 `UiIconAtlasDesc` 注入已准备好的 atlas；runtime 只保存借用描述。

## 当前合同

- `EditorUiRuntime::Initialize()` 要求 resolver、scale environment、icon atlas 和 generated manifest 有效，
  解析正式 `EditorGraphite` tokens，并初始化 texture policy。缺 required role、非法 manifest、
  重复 role、零纹理句柄或不一致的预算返回 `Err`。
- `CreateDrawContext()` 在 runtime 未初始化时返回 `Err`；成功值只借用 theme/icon/policy/
  icon/texture snapshot 与当前 scale environment，不能跨 frame 或跨 runtime 保存。
- `UiScaleEnvironment` 同时记录由 Platform 单次查询的 window pixel density、用户/accessibility scale 和二者乘积
  font raster scale。逻辑布局与字体 binding size 只使用 user scale；backend font source 以独立
  rasterizer density 消费 framebuffer scale，图标 registry 使用 composite font raster scale，并从
  manifest 的 1x / 2x SVG raster variants 中选择不低于目标密度的资源。
  Display/content scale 不是 framebuffer scale，不能替代 pixel density 参与字体或图标采样；调用方也不得
  通过两次独立的 logical/framebuffer extent 查询拼接 scale snapshot。
- `UiUserScale` 是 Manager、Workspace、settings schema 与产品 window policy 共用的离散语义值，
  当前闭合集合为 100% / 125% / 150%；`ResolveUiUserScaleMultiplier()` 是该语义到 logical scale 的
  唯一转换。surface 只能消费 frame 中已解析的 user scale，不得保存另一套比例枚举。
- `UiLayoutScale` 是布局、surface 与 widget 公共合同唯一允许携带的 logical scale 类型。它不能默认
  构造，也不能从裸 `float` 构造；只能通过经过验证的 `UiScaleEnvironment` 或 `UiUserScale` 解析。
  读取数值必须显式调用 `Value()`；该类型不提供到 `float` 的隐式转换或算术便利运算符。
  Workspace、Project Manager、future page 和共享 widget 的描述对象不得把 `1.0F` 作为局部默认值。
  已进入活动 DGUI frame 的页面必须从 `DguiContext::LayoutScale()` 取得同一份只读值；产品 projection
  不保存 DPI 副本。这样漏传 scale 会成为编译错误，非法环境会返回 `Err`，不会静默退回 100%。
- `BuildDguiContext()` 在建立活动 DGUI frame/context 前统一调用 `ValidateUiScaleEnvironment()`；
  不一致、非有限或越界 scale 在此边界显式失败，失败路径不留下 active frame。
- `Reset()` 清空 runtime-owned 状态，不销毁 backend/native context、atlas 或 sampler。
- `UiTextureHandle` 是 Duct-owned opaque packed handle；public runtime API 不暴露 `ImTextureID`。
- `UiIconRegistry::Icon(EditorIconRole, rasterScale)` 只返回语义 role 对应密度档的 texture handle、
  UV 和像素尺寸；无 scale 参数的 overload 固定表示 1x 查询，不得用于实际产品绘制。缺 role、越界 role、
  未初始化 registry 均显式失败，没有文字或空白 fallback。

## 生命周期

```text
EditorProductUiHost 解析 UiScaleEnvironment
        ↓
backend 创建 context/atlas/纹理
        ↓
EditorUiRuntime.Initialize(resolver + atlas + policy)
        ↓
每帧 CreateDrawContext()
        ↓
DguiFrame::Begin(UiDrawContext)
        ↓
app/widget/surface 使用 DGUI
```

backend teardown 或 scale generation rebuild 前必须结束所有借用的 draw context；字体 binding
与 scale environment 只在当前 runtime generation 内有效，DGUI 和 product surface 不得反向拥有
runtime 或 backend。正式 Editor 与 Project Manager 共用 `EditorProductUiHost` 这一个 scale/font
generation owner；render path 只在 primary window 的 `WindowDisplayScaleChanged` 携带了与当前
generation 不同的 scale，或用户/accessibility scale 改变时请求 rebuild。最小化、恢复、resize 期间的
裸 pixel-density 轮询值不得触发 generation 变化；workbench、pane 和 surface 禁止再次查询 display scale。

## Multi-host 目标合同（planned）

正式 Editor 启用 Workspace/Tool auxiliary hosts 后，UI runtime 仍只是同一产品 UI generation 的
theme/icon/font/texture service owner，不升级为 Window Host 或 dock owner。每个 host/pane frame snapshot
借用当前 generation 的 opaque bindings，并使用 typed platform viewport 提供的 host-local DPI/focus facts。

跨 monitor scale rebuild 会使旧 generation 的 font/icon/texture binding 对所有 host 一并失效；产品必须在
下一份 owning frame snapshot 中重新解析，不能让 auxiliary host 继续使用主窗口 scale 或 stale binding。
host 创建/关闭、supplemental presentation、dock persistence 与 fault recovery 分别属于
Application/backend、DGUI dock runtime 和 Editor product runtime，均不得塞进 `EditorUiRuntime`。

## 设计决策

主题写入和 native style 应用不属于 runtime；DGUI 自己从 `ui_theme` runtime tokens 解析
`DguiStyle`。这样 UI runtime 是 service owner，DGUI 是绘制/输入 facade，backend 是唯一
native/GPU owner，三者可独立替换。
