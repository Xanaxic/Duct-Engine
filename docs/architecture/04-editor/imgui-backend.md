---
id: imgui-backend
layer: 7
title: Native UI Backend
status: v1
path: engine/ui/imgui_backend/
group: editor-ui
cmake_targets: [duct_imgui_backend]
depends_on: [core, ui-theme, rendering-rhi, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: Native UI Backend

## 职责

`duct_imgui_backend` 是唯一的 Dear ImGui/native UI owner。它创建和销毁 native context，
接收 platform events，注册字体/icon/纹理，维护 per-frame texture bindings，并把最终
draw data 交给 RHI renderer。editor、Project Manager、widgets、surfaces 和 tests 的产品
代码不得包含 native UI header 或调用 native API。

## Public boundary

`imgui_backend.h` 只暴露 Duct-owned descriptors、`UiTextureHandle`、font resolver、input
capture state 以及 `UiBackendFrameToken` / `UiBackendFinalizedFrameToken`。native context、
draw list、font pointer、ImGui flags 和 RHI binding 细节都留在 `.cpp`/private helpers。

核心顺序是：

1. `Initialize()` 创建 context、platform input、font registry、atlas/texture registry 和 RHI
   renderer；任何一步失败都清理并返回 `Err`。
2. `BeginFrame()` 返回唯一 active token；`ProcessEvent()` 只能在初始化后调用。
3. app 通过 `DguiFrame::Begin()` 进入 semantic UI frame；DGUI 负责窗口、控件、canvas 和
   native draw-list 转换。
4. `EndFrame()` 消费 active backend token，返回 finalized token；`Render()` 只能消费该 token。
5. `Shutdown()` 在无 active frame 后释放 native/GPU state。

## Owned components

| 组件 | 所有权 |
| --- | --- |
| `ImGuiPlatformInput` | platform event → input capture/native IO |
| `ImGuiFontRegistry` | asset-backed fonts，实现 `ui_theme::IUiFontResolver` |
| `ImGuiTextureRegistry` | opaque texture handle、跨 backend rebuild 单调 generation、per-frame binding 和显式 budget |
| `ImGuiRhiRenderer` | native draw data 的 RHI translation/submission |
| `ImGuiBackend` | 上述组件的生命周期 facade |

默认 UI texture budget 是固定值；超限返回显式错误，禁止隐式扩容、每帧 reset descriptor 或
固定 texture ceiling 由初始化描述显式提供；backend 不会静默扩容，也不拥有任何视觉 quality/effect tier。

`UiTextureHandle` 的失效真实性只由 `ImGuiTextureRegistry` 拥有。registry 的 generation allocator
贯穿同一 registry 对象的全部 `Initialize()` / `Shutdown()` 周期，不随 DPI rebuild 重置；逻辑
unregister 立即令旧 handle 失效，slot 复用时分配新 generation。generation 空间耗尽返回
`PoolExhausted`，禁止 wrap、回到 1 或让旧 generation handle 重新解析到新资源。DGUI 只记录 opaque
handle，不能维护第二份 generation tracker。

## 非职责

- 不定义 DGUI 控件语义、主题 palette、Project Manager workflow 或 editor panel composition。
- 不让上层取得 native pointer、raw texture id 或 ImGui draw-list。
- 不提供 default font/blank icon/空纹理 silent fallback；backend-only test 如需 default atlas
  必须在测试 descriptor 中显式声明。

## 验证

backend unit tests 覆盖 token 生命周期、font registry、texture registry 和 error paths；GPU
integration test 覆盖真实 RHI upload/update/render。产品 smoke 必须另外验证 editor 和
Project Manager 通过 DGUI 进入 backend，而不是只验证 backend 单独能画。
