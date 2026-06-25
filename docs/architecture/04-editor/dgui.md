---
id: dgui
layer: 8
title: DGUI
status: planned
group: editor-ui
cmake_targets: []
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

`duct_dgui` 是 planned 的 Duct-owned editor UI visual foundation。它建立在 Dear ImGui
即时模式 substrate 之上，但把产品 UI 需要的视觉语言、布局指标、绘制 primitive、质量层级和
视觉预算合同收口到 Duct 自己的 API。

本文件是 Batch 0 架构契约，不表示 `duct_dgui` target、头文件、实现或测试已经存在。Batch 4
创建真实 target 后，front matter 的 `cmake_targets` 才能从空列表更新为 `[duct_dgui]`。

## 依赖

计划中的 `duct_dgui` target 依赖：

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
- 不定义 Project Launcher、Content Browser、Console、Profiler、Settings 等产品流程。
- 不作为 runtime game UI 系统；`runtime-ui` 仍是独立 planned 模块。
- 不提供 silent fallback：缺 theme、缺 icon、缺 font、缺 effect texture 或预算不足都必须显式
  返回 `Err` 或通过声明的 resolved quality / downgrade reason 暴露。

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
  owns Duct visual facade, layout metrics, draw primitives, quality policy, frame stats
        |
        v
duct_editor_widgets
  owns certified editor-specific widgets; may compose DGUI primitives after DGUI exists
        |
        v
product editor surfaces
  own product behavior only
```

`duct_editor_widgets` 当前不依赖 `duct_dgui` because DGUI is not implemented yet. 后续 certified
widgets 可以在保持现有 public contract 的前提下组合 DGUI primitives；迁移完成前不得宣称现有
widgets 已经由 DGUI 承载。

## 生命周期 Owner

启动顺序的目标合同：

1. app/lab 创建 window、RHI device、VFS 和 editor/lab render path。
2. `duct_imgui_backend` 初始化 ImGui context、platform input、texture registry、font atlas、
   icon/effect texture upload/register 和 RHI renderer。
3. `duct_ui_runtime` 在 backend context 和 atlas 可用后解析 theme/font/icon runtime state。
4. 每帧 `EditorUiRuntime::CreateDrawContext()` 借出 `UiDrawContext`。
5. `dgui::BeginDguiFrame()` 校验 draw context、theme store、visual budget 和 previous frame stats，
   返回 per-frame borrowed `DguiContext`。
6. UI Lab、editor shell 或 certified widgets 通过 DGUI / certified widget API 绘制。
7. `duct_imgui_backend` 结束帧并渲染 draw data；DGUI frame stats 在 `ImGui::Render()` 后收集。

所有 DGUI context 都是 per-frame borrowed facade，不延长 backend、runtime、theme、icon registry
或 texture 的生命周期。

## 公共 API 边界

DGUI public headers 必须自包含，并默认暴露 Duct-owned geometry / style / budget 类型。公共头文件
不得暴露 Dear ImGui internal 类型，尤其不得出现 `ImRect`。实现文件可以局部转换为 `ImVec2` 或
ImGui internal helper，但该转换不能进入 public contract。

允许 public API 依赖 Dear ImGui stable public 类型只应作为明确设计决策；默认选择是
`DguiVec2`、`DguiRect`、`DguiStyle`、`DguiVisualBudget`、`DguiResolvedQuality` 等 Duct-owned
类型。

## Backend Texture Budget 合同

现有 E7 backend 默认预算仍是 3 个 UI texture：font atlas、viewport texture、icon atlas。Batch 0
不改变代码行为。

DGUI Product / Cinematic 路径需要更多 UI texture（noise atlas、shadow atlas、thumbnail cache、
future offscreen/effect textures）时，必须通过 backend descriptor 显式请求更大预算。目标行为是：

- 默认路径保持 3，不破坏现有 editor/backend-only tests。
- UI Lab / editor DGUI 产品路径显式传入更大的 budget。
- budget 超限继续返回 `DescriptorPoolExhausted` 或通过 DGUI resolved quality 暴露降级原因。
- 禁止 hidden dynamic growth、普通帧 `WaitIdle()` fallback、per-frame descriptor reset 或假成功。

## 设计决策

| 决策 | 理由 |
|------|------|
| DGUI 作为 `ui-runtime` 与 `editor-widgets` 之间的 facade | Runtime service ownership 已在 `duct_ui_runtime`；editor-specific composition 应留在 `duct_editor_widgets`。DGUI 只承载通用视觉合同。 |
| `status: planned` 且 `cmake_targets: []` | 当前仓库没有 `duct_dgui` target；front matter 不能声明不存在的 CMake target，否则 archmap 会把计划误报为实现。 |
| public headers 禁止 `ImRect` | `ImRect` 是 ImGui internal helper，不是 Duct 长期 public ABI。DGUI API 必须由 Duct-owned geometry 表达。 |
| 纹理预算显式扩大，不 silent growth | DGUI 视觉质量需要更多 texture，但资源预算必须可诊断、可测试、可降级，不能隐藏在 backend 内部增长。 |
| 产品面必须等 UI Lab 认证后消费 | DGUI 是 foundation，不是 Project Launcher / Content Browser 等产品 flow 的捷径入口。 |
