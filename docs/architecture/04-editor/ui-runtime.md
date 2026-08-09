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
然后借出 `UiDrawContext`。draw context 除只读 theme/icon/texture service 外，还借出当前
generation 的字体 resolver 与 DPI scale；app adapter 可据此解析额外已烘焙字号的 opaque
`UiFontBinding`，shared surface 和 DGUI 只消费该 binding，不接触 native atlas。正式产品 surface
仍优先通过 theme font role 消费字体。runtime 不创建 native context、不运行
frame loop、不拥有 GPU texture 生命周期，也不决定产品页面或 workflow。

## 依赖

- `duct_core`：`Result`、错误码和数据类型。
- `duct_ui_theme`：主题 source/runtime token、字体 resolver 和 icon role。

不依赖 `duct_imgui_backend`、editor framework/panels 或 application。backend 通过
`IUiFontResolver` 和 `UiIconAtlasDesc` 注入已准备好的 atlas；runtime 只保存借用描述。

## 当前合同

- `EditorUiRuntime::Initialize()` 要求 resolver、dpi、icon atlas 和 generated manifest 有效，
  解析正式 `EditorGraphite` tokens，并初始化 texture policy。缺 required role、非法 manifest、
  重复 role、零纹理句柄或不一致的预算返回 `Err`。
- `CreateDrawContext()` 在 runtime 未初始化时返回 `Err`；成功值只借用 theme/icon/policy/
  icon/texture snapshot，不能跨 frame 或跨 runtime 保存。
- `Reset()` 清空 runtime-owned 状态，不销毁 backend/native context、atlas 或 sampler。
- `UiTextureHandle` 是 Duct-owned opaque packed handle；public runtime API 不暴露 `ImTextureID`。
- `UiIconRegistry::Icon(EditorIconRole)` 只返回语义 role 对应的 texture handle、UV 和像素尺寸。
  缺 role、越界 role、未初始化 registry 均显式失败，没有文字或空白 fallback。

## 生命周期

```text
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

backend teardown 或 DPI generation rebuild 前必须结束所有借用的 draw context；字体 resolver
和 DPI scale 只在当前 runtime generation 内有效，DGUI 和 product surface 不得反向拥有 runtime
或 backend。

## Multi-host 目标合同（planned）

正式 Editor 启用 Workspace/Tool auxiliary hosts 后，UI runtime 仍只是同一产品 UI generation 的
theme/icon/font/texture service owner，不升级为 Window Host 或 dock owner。每个 host/pane frame snapshot
借用当前 generation 的 opaque bindings，并使用 typed platform viewport 提供的 host-local DPI/focus facts。

跨 monitor DPI rebuild 会使旧 generation 的 font/icon/texture binding 对所有 host 一并失效；产品必须在
下一份 owning frame snapshot 中重新解析，不能让 auxiliary host 继续使用主窗口 scale 或 stale binding。
host 创建/关闭、supplemental presentation、dock persistence 与 fault recovery 分别属于
Application/backend、DGUI dock runtime 和 Editor product runtime，均不得塞进 `EditorUiRuntime`。

## 设计决策

主题写入和 native style 应用不属于 runtime；DGUI 自己从 `ui_theme` runtime tokens 解析
`DguiStyle`。这样 UI runtime 是 service owner，DGUI 是绘制/输入 facade，backend 是唯一
native/GPU owner，三者可独立替换。
