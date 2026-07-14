# Duct Engine UI Refactor Industrial Remediation Implementation Plan

**Status:** Active / Blocking Remediation
**Review baseline:** `493d598e..51329d2a`
**Plan path:** `docs/plans/ui-refactor-industrial-remediation-implementation.md`
**Blocks:** UI0 completion and PM2 production migration

**Goal:** 修复 UI0 重构中已经进入真实产品路径的生命周期、资源、交互、布局与架构闭合问题，使 DGUI、Workbench 与 Project Manager 具备可长期维护、可验证、可继续产品化迁移的工业级基础。

**Architecture:** Editor 与 Project Manager 通过统一的 Product UI Host 管理 backend、runtime、DGUI frame、interactive-resize resources 和 UI GPU generation。DGUI 是唯一 native UI 边界；editor framework 只负责产品策略、registry、layout source priority 和 persistence。本期明确保留 Project Manager 的 normal composition route 与受保护 visual-preview composition route；两条 route 共用同一 Product UI Host、DGUI native boundary 和 GPU lifecycle，但不在本期合并组件树，也不删除 approved preview renderer。

**Tech Stack:** C++20、Dear ImGui docking、ImGuizmo、Duct RHI、Duct FrameGraph、SDL3、CMake、GoogleTest、Python architecture checkers。

---

# 1. Global Constraints

## 1.1 Architecture

* `duct_imgui_backend` 只负责 native context、platform input、font/texture native registry、draw-data finalization 和 RHI command recording。
* `duct_dgui` 是唯一允许调用 Dear ImGui、ImDrawList、ImGui docking internal API 和 ImGuizmo 的层。
* `editor_widgets`、`editor_surfaces`、`editor_framework`、`editor_panels`、`editor_tools` 和 `editor-app` 不得 include 或调用 native UI API。
* DGUI 不得依赖 editor framework、editor widgets、editor surfaces 或 editor app。
* Product UI Host 是 editor-app 中 backend、runtime、DGUI runtime、resize controller 和 UI generation 的唯一 owner。
* EditorRenderPath 与 ProjectManagerRenderPath 不得保存、借出或直接调用 `ImGuiBackend`。
* EditorRenderPath 与 ProjectManagerRenderPath 不得保存 `UiBackendFinalizedFrameToken`。
* app/framework 不得保存 native dock ID、`ImFont*`、`ImTextureID` 或其他 ImGui-native value。
* visible label 与 stable identity 必须分离。
* fake/mock state 必须由 app 显式拥有和选择。
* normal Project Manager 初始化失败不得 fallback 到 visual preview route。
* 一个产品行为只能存在一个正式 owner 和一条真实执行路径。
* 不得新增未经批准的 parallel renderer、parallel modal abstraction 或 compatibility UI tree；受保护的 Project Manager visual-preview route 是本期明确保留的视觉真值边界。

## 1.2 Error handling

* 可失败操作返回 `Result<T>`。
* stale handle、generation mismatch、scope imbalance、非法 frame ordering、错误的 finalized-token consumption 和损坏 layout blob 必须返回明确错误。
* 禁止 silent fallback、默认字体 fallback、默认 DPI fallback、无效资源后继续绘制。
* 不得通过 `bool`、`nullptr`、空尺寸或 `0` ID 混淆正常状态与 contract failure。
* 不得在 `noexcept` UI helper 中调用 fallible API 后直接 `Unwrap()`。
* 析构函数不得吞掉 lifecycle failure。
* debug scope violation 可以 terminate，但正常控制流必须提前返回错误。
* finalized UI frame 无论成功 render、明确 discard，还是 render failure，必须进入唯一且可观测的终态。
* 不得让 finalized token 因 FrameGraph build failure 永久滞留，阻塞下一帧。

## 1.3 GPU lifetime

* GPU-backed UI 资源只能在最后引用它们的 render frame retired 后物理释放。
* texture logical invalidation 与 descriptor/RHI resource physical destruction必须分离。
* texture 的 in-flight serial 集只能由真实 backend draw resolve 路径记录。
* `RequestUnregister()` 不得接受调用者提供的 last-use serial。
* DPI rebuild 和 shutdown 固定采用 Policy A：停止新 UI frame，drain 全部 in-flight frame，然后销毁旧 generation。
* 本计划不允许执行者在 Policy A 与 deferred generation destruction 之间自行选择。
* texture 单资源回收通过真实 frame-retirement notification 执行，不建立第二套 frame completion tracker；registry 只缓存 lifecycle 已发布的 retirement frontier，不等待 fence、不自行判定 completion。
* render lifecycle 是 single-queue retirement frontier 的唯一 owner：`MarkGpuFenceRetired()` 只能退休当前 oldest in-flight serial，并在通知 subscriber 前更新该 frontier；任何 out-of-order retirement 都返回显式错误。
* `RequestUnregister()` 仅在 entry 的 in-flight serial 集为空时物理释放；GPU retirement 删除不晚于 frontier 的引用，cancellation 只删除被取消的精确 serial。
* interactive resize snapshot replacement 在旧资源销毁前必须进入 quiescent commit。
* 禁止将 `device idle` 作为永久产品设计。
* 一个 UI generation 的 backend、pipeline、layout、descriptor、font、icon、DGUI/runtime state 和 resize resources 必须作为同一生命周期单元管理。

## 1.4 Preview and theme

* Preview 不是第二套 native/GPU renderer；它是共用 Product UI Host/DGUI boundary 的受保护 composition route。
* `project_manager_visual_preview_*` 的 renderer、字体、布局、style、chrome、弹窗和交互结果是 approved visual truth，本期不可修改或删除。
* normal Project Manager 不得 fallback 到 preview；preview 不得读取真实项目 IO；失败必须显式返回 `Err`。
* 本期禁止 graduation、禁止合并 old/new component tree、禁止以修改 baseline 或放宽像素容差掩盖差异。
* 正式迁移必须另立下一期计划，且删除旧 renderer 前仍须用户视觉批准。

## 1.5 Execution

* UI0 在所有 final gates 通过前保持 `in progress`。
* R1–R6 完成前冻结 PM2 正式迁移。
* 每个任务必须独立构建、测试、review、提交。
* R1、R3、R4A、R4B 构成一个不可拆分的 production-safety merge group：允许保留独立 commits 和 review checkpoints，但 R4A/R4B 未通过前，不得把该组的一部分合入稳定主分支。
* 不得删除失败测试以维持绿色状态。
* 不得顺手重构 UI 之外的 rendering、scene、asset、serialization 或 document subsystem。
* 文档不得在真实产品入口和验证门禁完成前宣称 complete。

---

# 2. Corrections Applied to Previous Plan Versions

本版本已修正此前全部已确认问题：

1. DGUI 不再使用 `EditorDockSlot`。DGUI 定义 `DguiDockPlacement`，framework 负责单向映射。
2. 原 R2 拆为 R2A 和 R4B。R2A 只处理 logical identity/generation；texture physical release 在 retirement contract 建立后实施。
3. Host lifecycle、UI frame lifecycle、render frame lifecycle 和 resource-generation lifecycle 分离。
4. `Finalized` 是 UI frame token phase，不是 Product UI Host state。
5. `Retired` 是 render frame/resource condition，不是 Product UI Host state。
6. 不新增 `DguiModalScope`；扩展现有 `DguiPopupScope::BeginModal`。
7. 删除“`CurrentFramebufferScale()` 返回 `1.0F` fallback”的过期修复项。
8. 不把所有 `ItemHovered()`、`ItemId()` 一刀切改为 `Result`。
9. 正式 control/widget 必须直接返回 typed interaction result。
10. ArchMap 命令修正为 `python -m archmap.cli ...`。
11. Checker 仅校验可稳定词法证明的边界，不承担 semantic type analysis。
12. “第三套主题系统”修正为“正式 theme 上的 preview-specific projection 和平行 UI composition”。
13. Product UI Host 补齐 `ProcessEvent`、frame finalize、frame discard、FrameGraph preparation、render、resize 和 shutdown contract。
14. Render path 不得继续持有 backend 或 finalized token。
15. Generation rebuild/shutdown 固定采用 Policy A，不保留两种执行策略。
16. Policy A 通过 `RenderFrameLifecycle::DrainInFlightFrames()` 统一等待和标记 retirement，而不是直接操作 waiter 的 private pending list。
17. Texture last-use serial 在 `ImGuiRhiRenderer -> ImGuiTextureRegistry::ResolveForFrame` 真实绘制路径记录。
18. `RequestUnregister()` 不再相信外部 serial。
19. R3 明确定义 `EditorLayoutSnapshot` 捕获和恢复 contract。
20. Rebuild 顺序固定为 reset old runtime 后，再 initialize new generation。
21. Resize controller 明确属于 Product UI generation，不使用未定义的资源交接结构。
22. Resize controller 的旧 snapshot 只能在 lifecycle drain 后销毁。
23. R6 文件范围纳入真实 PM action owner。
24. 原 R7/R8 graduation 已从本期执行范围撤销；visual preview renderer 保持冻结。
25. R10 增加带 watchdog 的 GPU/D3D12 命令。
26. R10 增加下游 public consumer compile targets，锁定 CMake PUBLIC usage requirement。
27. Render lifecycle 明确拥有并发布 single-queue retirement frontier；`MarkGpuFenceRetired()` 拒绝 out-of-order serial，R4B 不建立第二套 completion tracker。
28. R4B 覆盖“frame 已 retired、随后才 unregister”的正常时序，已退休资源立即释放并复用 slot。
29. R6 固定为无 modal stack：同一 stable ID 的 open request 幂等，不同 active modal 的替换显式拒绝。
30. R10 除 consumer compile 外，配置期直接断言 `INTERFACE_LINK_LIBRARIES` 包含非 `LINK_ONLY` 的 `duct_dgui`。

---

# 3. Target Architecture

```text id="43v2mx"
EditorRenderPath / ProjectManagerRenderPath
    |
    +-- RenderFrameLifecycle
    |     +-- owns render frame serial/slot state
    |     +-- owns in-flight frame state
    |     +-- uses RhiFrameRetirementWaiter
    |     +-- emits IFrameRetirementSubscriber notifications
    |
    +-- EditorProductUiHost
    |     +-- ImGuiBackend
    |     +-- EditorUiRuntime
    |     +-- DguiRuntime
    |     +-- EditorInteractiveResizeController
    |     +-- finalized UI frame token
    |     +-- current UI generation
    |     +-- UI texture logical/physical retirement
    |
    +-- Product state
    |     +-- EditorWorkbench
    |     +-- ProjectManagerController
    |     +-- ProjectManagerUiState
    |     +-- RealDataSource
    |     +-- ExplicitPreviewMockDataSource
    |
    +-- editor_surfaces
    |     +-- view-model validation
    |     +-- responsive page layout
    |     +-- typed action aggregation
    |
    +-- editor_widgets
    |     +-- semantic components
    |     +-- component metrics
    |     +-- typed interaction results
    |
    +-- DGUI
          +-- frame/window/scope
          +-- stable ID
          +-- popup/modal
          +-- docking
          +-- controls
          +-- virtual list
          +-- image/canvas/gizmo
          +-- private native bridge
```

---

# 4. Lifecycle and Ownership Contracts

## 4.1 Product UI Host lifecycle

```cpp id="a7y4cz"
enum class EditorUiHostState : std::uint8_t {
    Cold,
    Ready,
    FrameActive,
    RebuildPending,
    Failed,
    Destroyed,
};
```

```text id="kt1ppl"
Cold
  -> InitializeGeneration
Ready
  -> BeginFrame
FrameActive
  -> FinalizeFrame / AbortFrame
Ready
  -> RequestRebuild
RebuildPending
  -> RebuildAfterDrain
Ready
Ready/RebuildPending/Failed
  -> ShutdownAfterDrain
Destroyed
```

Host state只表示 Host 本身。

Host 另外保存：

```cpp id="y1z7vp"
std::optional<imgui_backend::UiBackendFinalizedFrameToken>
    finalizedFrame_;
```

硬约束：

* `Ready + finalizedFrame_ == nullopt` 才允许 `BeginFrame()`。
* `FrameActive` 时不得 rebuild 或 shutdown。
* `Ready + finalizedFrame_.has_value()` 表示 UI frame 已 finalize、尚未 render/discard。
* finalized pending 是 UI frame phase，不新增到 Host enum。
* `RenderFinalizedFrame()` 或 `DiscardFinalizedFrame()` 必须消费该 token。
* render failure 后 Host 进入 `Failed`，不得重试同一个 finalized token。

## 4.2 UI frame lifecycle

```text id="mxj5l5"
NoUiFrame
  -> UiHostFrameToken
  -> UiBackendFinalizedFrameToken
  -> Rendered or ExplicitlyDiscarded
```

要求：

* Active token 不能直接提交。
* Finalized token 不能重复 finalize。
* Abort 不产生 finalized token。
* DGUI scope 泄漏阻止 finalize。
* finalized token 由 Host 保存，render path 不可见。
* FrameGraph build failure 必须调用 `DiscardFinalizedFrame()`。
* command recording failure后 finalized token被消费，Host进入 `Failed`。

## 4.3 Render frame lifecycle

```text id="whvlwy"
RenderFrameLifecycle
  -> BeginFrame
  -> AcquireOutputs
  -> BeginGraphBuild
  -> Submit
  -> Present
  -> RetireFrame
  -> TrackSubmittedFrame
  -> WaitForFrameRetirement
  -> MarkGpuFenceRetired
```

新增正式接口：

```cpp id="4ycvzk"
[[nodiscard]] auto DrainInFlightFrames()
    -> Result<void>;

[[nodiscard]] auto InFlightCount() const noexcept
    -> std::uint32_t;

[[nodiscard]] auto LastRetiredSerial() const noexcept
    -> RenderFrameSerial;
```

`DrainInFlightFrames()` contract：

* 只允许在 lifecycle state 为 `Idle` 时调用。
* 循环选择 `OldestInFlightSerial()`。
* 对每个 serial 调用现有 `WaitAndRetire()`。
* waiter 负责阻塞等待并删除 tracked RHI context。
* lifecycle 负责 `MarkGpuFenceRetired()`、slot state 和 subscriber notification。
* lifecycle 维护唯一 `lastRetiredSerial_` frontier；它只在 `MarkGpuFenceRetired()` 成功完成后推进。
* `MarkGpuFenceRetired(completedSerial)` 只能接受当前 `OldestInFlightSerial()`；若存在更早 in-flight serial，必须返回 `InvalidData` 且不改变 slot、frontier 或 subscriber state。
* subscriber 收到通知时，slot state 和 `LastRetiredSerial()` 都已经提交；这份已发布 frontier 是 registry 可观察的唯一 retirement 事实源。
* drain 成功后 `InFlightCount() == 0`。
* drain 失败时保留失败 serial 和尚未等待的 serial。
* 禁止用 `RhiFrameRetirementWaiter::Reset()` 代替 drain。

## 4.4 Generation rebuild policy

本计划固定采用：

```text id="ukqdqm"
Policy A — Drain Before Destroy/Rebuild
```

不允许 deferred old-generation destruction。

DPI rebuild：

```text id="2lv9aj"
detect DPI change
  -> reject new UI BeginFrame
  -> ensure no active render frame
  -> ensure finalized UI frame rendered or discarded
  -> capture EditorLayoutSnapshot
  -> RenderFrameLifecycle::DrainInFlightFrames
  -> ProductUiHost::DestroyGenerationAfterDrain
  -> reset DguiRuntime
  -> reset EditorUiRuntime
  -> initialize backend at new DPI
  -> resolve font/icon/theme handles
  -> initialize EditorUiRuntime
  -> initialize DguiRuntime
  -> initialize resize controller
  -> restore EditorLayoutSnapshot
  -> Ready
```

Shutdown：

```text id="o6k6oz"
stop new frames
  -> finalize/discard active UI frame
  -> lifecycle Idle
  -> DrainInFlightFrames
  -> unregister retirement subscriber
  -> ProductUiHost::ShutdownAfterDrain
  -> Destroyed
```

## 4.5 Texture last-use and retirement

真实事实源：

```text id="55svtl"
EditorProductUiHost::RenderFinalizedFrame(renderSerial)
  -> ImGuiBackend::Render(renderSerial.value)
  -> ImGuiRhiRenderer::Render(renderSerial.value)
  -> ImGuiTextureRegistry::ResolveForFrame(
         texture,
         frameSlot,
         renderSerial.value)
  -> entry.lastReferencedRenderSerial = max(...)
```

`RequestUnregister()`：

```cpp id="cy1v9l"
[[nodiscard]] auto RequestUnregister(
    ui_runtime::UiTextureHandle handle)
    -> Result<void>;
```

不得接收 external serial。

逻辑释放：

```text id="ysj6xm"
RequestUnregister
  -> validate handle
  -> reject if Host has active/finalized UI frame
  -> live=false
  -> generation increment
  -> old handle immediately stale
  -> if lastReferencedRenderSerial == 0
        || lastReferencedRenderSerial <= retiredThroughRenderSerial:
         free descriptors immediately
      else:
         retirementPending=true
```

物理释放：

```text id="wvezm2"
RenderFrameLifecycle::MarkGpuFenceRetired
  -> EditorProductUiHost::OnFrameSlotRetired
  -> ImGuiBackend::NotifyRenderFrameRetired(serial.value)
  -> TextureRegistry advances its lifecycle-published
     retiredThroughRenderSerial frontier
  -> TextureRegistry frees pending entries whose
     lastReferencedRenderSerial <= retiredThroughRenderSerial
  -> slot enters free list
```

Host 作为 `IFrameRetirementSubscriber` 注册到产品 render lifecycle。

不得建立独立的 UI frame-completion tracker。

## 4.6 Layout snapshot contract

R3 必须产出：

```cpp id="hyh0ch"
struct EditorPanelOpenStateSnapshot {
    std::string stablePanelId;
    bool open = true;
};

struct EditorLayoutSnapshot {
    dgui::DguiDockLayoutBlob dockLayout;
    std::vector<EditorPanelOpenStateSnapshot> panelStates;
};
```

```cpp id="odamfp"
[[nodiscard]] auto CaptureSnapshot(
    dgui::DguiDockLayoutService& dockService,
    const EditorPanelRegistry& panels)
    -> Result<EditorLayoutSnapshot>;

[[nodiscard]] auto RestoreSnapshot(
    const EditorLayoutSnapshot& snapshot,
    dgui::DguiDockLayoutService& dockService,
    EditorPanelRegistry& panels)
    -> Result<void>;
```

要求：

* capture 必须发生在旧 DGUI generation 仍有效时。
* restore 必须发生在新 DGUI generation 初始化后。
* snapshot 不保存 native dock ID。
* corrupted blob 不得 silently fallback；由 layout source policy 明确决定恢复 built-in default。
* panel stable ID 未知时返回 diagnostic，不按 record index 匹配。

## 4.7 Interactive resize ownership

`EditorInteractiveResizeController` 属于 Product UI generation。

不得创建未定义的 `EditorInteractiveResizeResources` 交接类型。

新增：

```cpp id="v8bm10"
[[nodiscard]] auto HasPendingQuiescentCommit() const noexcept
    -> bool;

[[nodiscard]] auto CommitPendingAfterDrain(
    imgui_backend::ImGuiBackend& backend)
    -> Result<void>;

void ShutdownAfterDrain(
    rhi::RHIDevice& device) noexcept;
```

新增 backend API：

```cpp id="ou2v3h"
[[nodiscard]] auto ReplaceTextureAfterDrain(
    ui_runtime::UiTextureHandle handle,
    rhi::TextureHandle texture,
    rhi::SamplerHandle sampler)
    -> Result<void>;
```

`ReplaceTextureAfterDrain()`：

* 只允许 lifecycle 已 drain。
* 重写该 texture entry 的所有 frame-slot descriptors。
* 不接受 current frame slot。
* 成功返回后，旧 RHI texture 才可销毁。
* 不改变 logical texture handle identity。

Resize commit：

```text id="xj8j3k"
present succeeds
  -> mark pending quiescent commit
  -> do not destroy old current snapshot
next pre-frame boundary
  -> DrainInFlightFrames
  -> ReplaceTextureAfterDrain
  -> swap current/pending
  -> destroy old snapshot texture
  -> continue frame loop
```

## 4.8 Project Manager data flow

```text id="t29uwo"
ProjectManagerDataSource
    -> ProjectManagerUiState
    -> ProjectManagerSurfaceViewModel
    -> ProjectManagerSurface
    -> ProjectManager widgets
    -> ProjectManagerAction
    -> app-owned intent handler
    -> controller / native dialog / application control
```

real 与 mock 共用：

* Product UI Host
* view model
* responsive layout
* widgets
* surface
* modal contract
* renderer
* backend/frame lifecycle

---

# Task R1: Unify Product UI Host and Close Backend Ownership

## Goal

消除 Editor 与 Project Manager 各自拼装 backend/runtime 的重复实现，修复 Editor 首帧 initialization ordering，并让 Product UI Host 真正拥有 backend 的 event、frame-finalization、render、discard、resize 和 shutdown 路径。

## Files

**Create**

* `editor-app/app/render/editor_product_ui_host.h`
* `editor-app/app/render/editor_product_ui_host.cpp`
* `tests/unit/editor_app/test_editor_product_ui_host.cpp`

**Modify**

* `editor-app/app/CMakeLists.txt`
* `editor-app/app/render/editor_product_ui_backend.h`
* `editor-app/app/render/editor_product_ui_backend.cpp`
* `editor-app/app/render/editor_ui_frame_session.h`
* `editor-app/app/render/editor_ui_frame_session.cpp`
* `editor-app/app/render/editor_render_path.cpp`
* `editor-app/app/manager/project_manager_render_path.cpp`
* `editor-app/app/workbench/editor_workbench.h`
* `editor-app/app/workbench/editor_workbench.cpp`
* `engine/ui/imgui_backend/imgui_backend.h`
* `engine/ui/imgui_backend/imgui_backend.cpp`
* `tests/unit/editor_app/CMakeLists.txt`
* affected backend tests

## Interfaces

```cpp id="mwf50a"
struct EditorProductUiHostDesc {
    std::string shaderDir;
    std::uint32_t framesInFlight = 0;
    ui_theme::UiThemeId themeId =
        ui_theme::UiThemeId::PreviewGraphite;
    std::string ownerName;
};

struct EditorProductUiEventResult {
    bool interactionFrozen = false;
    imgui_backend::UiInputCaptureState capture{};
};

struct EditorProductUiFrameGraphResources {
    std::optional<frame_graph::ResourceHandle>
        sampledResizeSnapshot;
};
```

```cpp id="ik1ef8"
class EditorProductUiHost final
    : public render::IFrameRetirementSubscriber {
  public:
    [[nodiscard]] auto Initialize(
        app::EngineContext& engine,
        const EditorProductUiHostDesc& desc)
        -> Result<void>;

    [[nodiscard]] auto ProcessEvent(
        const platform::Event& event)
        -> Result<EditorProductUiEventResult>;

    [[nodiscard]] auto BeginFrame(
        platform::Window& window,
        float deltaSeconds)
        -> Result<EditorUiFrameSession>;

    [[nodiscard]] auto FinalizeFrame(
        EditorUiFrameSession&& session)
        -> Result<void>;

    [[nodiscard]] auto AbortFrame(
        EditorUiFrameSession&& session)
        -> Result<void>;

    [[nodiscard]] auto HasFinalizedFrame() const noexcept
        -> bool;

    [[nodiscard]] auto DiscardFinalizedFrame()
        -> Result<void>;

    [[nodiscard]] auto PrepareFrameGraph(
        frame_graph::FrameGraphBuilder& builder,
        std::uint32_t frameSlot)
        -> Result<EditorProductUiFrameGraphResources>;

    [[nodiscard]] auto RenderFinalizedFrame(
        rhi::RHICommandList& commandList,
        std::uint32_t frameSlot,
        render::RenderFrameSerial renderSerial)
        -> Result<void>;

    [[nodiscard]] auto AppendResizeCapturePass(
        frame_graph::FrameGraphBuilder& builder,
        frame_graph::ResourceHandle backbuffer,
        std::uint32_t width,
        std::uint32_t height)
        -> Result<void>;

    [[nodiscard]] auto HandleFramebufferResized(
        rhi::RHIDevice& device,
        platform::Window& window,
        std::uint32_t width,
        std::uint32_t height,
        rhi::Format format)
        -> Result<void>;

    void NotifyPresentSucceeded() noexcept;

    [[nodiscard]] auto RegisterTexture(
        rhi::TextureHandle texture,
        rhi::SamplerHandle sampler)
        -> Result<ui_runtime::UiTextureHandle>;

    [[nodiscard]] auto UpdateTextureForCurrentFrame(
        ui_runtime::UiTextureHandle handle,
        rhi::TextureHandle texture,
        rhi::SamplerHandle sampler,
        std::uint32_t frameSlot)
        -> Result<void>;

    [[nodiscard]] auto InputCaptureState() const
        -> Result<imgui_backend::UiInputCaptureState>;

    [[nodiscard]] auto IsInitialized() const noexcept -> bool;

    [[nodiscard]] auto State() const noexcept
        -> EditorUiHostState;

    [[nodiscard]] auto DpiScale() const noexcept -> float;

    [[nodiscard]] auto Generation() const noexcept
        -> std::uint64_t;

    [[nodiscard]] auto UiRuntime() noexcept
        -> ui_runtime::EditorUiRuntime&;

    [[nodiscard]] auto DguiRuntime() noexcept
        -> dgui::DguiRuntime&;

    [[nodiscard]] auto DockLayoutService() noexcept
        -> dgui::DguiDockLayoutService&;

    void OnFrameSlotRetired(
        render::RenderFrameSlot slot,
        render::RenderFrameSerial serial) override;
};
```

Backend 新增：

```cpp id="ar3ot4"
[[nodiscard]] auto DiscardFinalizedFrame(
    UiBackendFinalizedFrameToken token)
    -> Result<void>;
```

Backend render signature 修改为：

```cpp id="wxudkq"
[[nodiscard]] auto Render(
    rhi::RHICommandList& commandList,
    std::uint32_t frameSlot,
    UiBackendFinalizedFrameToken token,
    std::uint64_t renderFrameSerial)
    -> Result<void>;
```

## Ownership rules

Host 内部唯一持有：

```cpp id="yfx4xs"
std::unique_ptr<imgui_backend::ImGuiBackend> backend_;
ui_runtime::EditorUiRuntime uiRuntime_;
dgui::DguiRuntime dguiRuntime_;
dgui::DguiDockLayoutService dockLayoutService_;
EditorInteractiveResizeController resizeController_;
std::optional<imgui_backend::UiBackendFinalizedFrameToken>
    finalizedFrame_;
```

Render path 不得：

* 保存 backend pointer；
* 保存 finalized token；
* 调用 backend `ProcessEvent()`；
* 调用 backend `Render()`；
* 调用 resize controller；
* 调用 backend texture API。

## Event route contract

Host：

1. 先调用 resize controller `HandleEvent()`。
2. 未初始化时返回明确 inactive state。
3. resize freezes interaction 时设置 `interactionFrozen=true`。
4. 调用 backend `ProcessEvent()`。
5. 读取 backend capture state。
6. 返回 `EditorProductUiEventResult`。

Render path：

* `Quit`、`WindowClose`、`WindowFramebufferResize` 始终继续交给 application loop。
* Editor 根据 Host result 更新 Workbench capture state，再调用 Workbench event route。
* PM 根据 Host capture state决定 UI event是否 consumed。
* Render path 不读取 backend。

## UI finalize/render contract

* `FinalizeFrame()` 调用 session `End()`，将 token保存到 Host。
* 已有 finalized token 时再次 finalize 返回错误。
* `RenderFinalizedFrame()` 要求有效 render serial。
* backend Render 只通过 Host 调用。
* render成功后 Host清空 finalized token。
* backend Render error 后 Host清空 token并进入 `Failed`。
* FrameGraph build失败且尚未执行 render时，render path调用 `DiscardFinalizedFrame()`。
* discard后允许下一帧。
* discard token mismatch返回错误。

## Initialization order

1. Validate window、RHI、VFS 和 frame prerequisites。
2. Initialize backend。
3. Build font atlas。
4. Register icon atlas。
5. Create UI texture policy。
6. Initialize `EditorUiRuntime`。
7. Initialize `DguiRuntime` required state。
8. Initialize resize controller。
9. Set generation to `1`。
10. Transition `Cold -> Ready`。

## Steps

* [ ] 写首帧回归测试：`Initialize()` 后第一次 `BeginFrame()` 成功。
* [ ] 写 `BeginFrame()` before initialize 失败测试。
* [ ] 写 double begin 失败测试。
* [ ] 写 finalize 后未 render 时第二次 begin 失败测试。
* [ ] 写 finalize → render → next begin 成功测试。
* [ ] 写 finalize → discard → next begin 成功测试。
* [ ] 写 render failure 后 Host进入 `Failed` 测试。
* [ ] 创建完整 Product UI Host。
* [ ] 将 backend、runtime、DGUI runtime、dock service、resize controller 和 finalized token 移入 Host。
* [ ] 删除 `EditorWorkbench::InitializeUiRuntimeIfNeeded()`。
* [ ] Workbench 改为消费 active `DguiFrame`。
* [ ] Editor render path 改为只调用 Host。
* [ ] PM render path 改为只调用 Host。
* [ ] 移除两个 render path 的 `imgui`、`imguiInitialized`、`uiFinalizedFrame`、`resizeController` 字段。
* [ ] `EditorUiFrameSession` backend pointer 改为 Host-private/friend 使用。
* [ ] 增加 backend finalized-token discard。
* [ ] 将 backend Render 扩展为接收 render frame serial。
* [ ] 保持 controller/data source 在 Host 外。
* [ ] 运行 backend、editor-app 和 PM targeted tests。
* [ ] Commit。

## Exit gate

* Editor 首帧进入真实 Workbench draw。
* normal PM 与 preview PM 使用相同 Host。
* render path 不持有 backend。
* render path 不持有 finalized token。
* render path 不直接调用 resize controller。
* event、finalize、render、discard 均通过 Host。
* FrameGraph build failure 不会遗留 finalized token。
* double begin/end/render/discard tests通过。

## Commit

```text id="s7kwo8"
fix(ui): close product UI host ownership
```

---

# Task R2A: Stable Identity, Typed Interaction and Font Generation

## Goal

修复 label-as-ID、row action collision、double-click/hover interaction 丢失，并把 font handle 从 atlas index 假抽象提升为 generational logical handle。

本任务不实现 texture descriptor 的物理释放。

## Files

**Create**

* `engine/ui/dgui/dgui_id.h`
* `engine/ui/dgui/dgui_id.cpp`
* `tests/unit/dgui/test_dgui_identity.cpp`

**Modify**

* `engine/ui/dgui/CMakeLists.txt`
* `engine/ui/dgui/dgui_controls.h`
* `engine/ui/dgui/dgui_controls.cpp`
* `engine/ui/dgui/dgui_widgets.h`
* `engine/ui/dgui/dgui_widgets.cpp`
* `engine/ui/dgui/dgui_draw.cpp`
* `engine/ui/ui_theme/ui_theme_tokens.h`
* `engine/ui/imgui_backend/imgui_font_registry.h`
* `engine/ui/imgui_backend/imgui_font_registry.cpp`
* interactive widget descriptors and call sites
* DGUI/backend/widget tests

## Interfaces

```cpp id="oiv75f"
struct DguiId {
    std::string_view value{};

    [[nodiscard]] auto IsValid() const noexcept -> bool {
        return !value.empty();
    }
};

class DguiIdScope final {
  public:
    [[nodiscard]] static auto Begin(
        const DguiContext& context,
        DguiId id)
        -> Result<DguiIdScope>;

    [[nodiscard]] auto End() -> Result<void>;
};
```

```cpp id="tfs5pw"
struct DguiButtonDesc {
    DguiId id{};
    std::string_view label{};
    DguiButtonVariant variant =
        DguiButtonVariant::Secondary;
    bool disabled = false;
};
```

```cpp id="ec4way"
struct DguiInteractionResult {
    bool pressed = false;
    bool doublePressed = false;
    bool hovered = false;
    bool active = false;
    bool focused = false;
    bool edited = false;
};
```

Font handle：

```cpp id="kgpbas"
struct UiFontHandle {
    std::uint32_t slot = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool {
        return slot != 0 && generation != 0;
    }
};
```

## Query policy

不得把所有 item state query 一刀切改成 `Result`。

规则：

1. 正式 control/widget 直接返回 typed interaction。
2. 调用者需要区分 false 与 invalid context/no item 时，使用 fallible aggregate query。
3. `CurrentFramebufferScale()` 保持现状。
4. product code 不应依赖全局 last-item query 获取正式行为。
5. native item ID 只允许用于 diagnostics，不得成为 product identity。

可选 aggregate：

```cpp id="etk6vd"
struct DguiLastItemState {
    std::uint32_t nativeDebugId = 0;
    DguiRect rect{};
    bool hovered = false;
    bool active = false;
    bool activated = false;
    bool edited = false;
};

[[nodiscard]] auto LastItemState(
    const DguiContext& context)
    -> Result<DguiLastItemState>;
```

## Steps

* [ ] 写相同 visible label、不同 stable ID 测试。
* [ ] 写多行 Pin/Unpin 不冲突测试。
* [ ] 写 real DGUI item double-click 测试。
* [ ] 引入 `DguiId` 和 `DguiIdScope`。
* [ ] 迁移 button、row、card、text input、select、toggle、tree、hit target。
* [ ] 删除 validated but discarded action ID。
* [ ] Project row 分别返回 row click、double-click 和 child actions。
* [ ] product call sites 改为消费 widget result。
* [ ] font registry 改为 slot + generation。
* [ ] native font resolution 保持在 DGUI/backend private implementation。
* [ ] 添加 stale font handle测试。
* [ ] 不在本任务实现 texture unregister。
* [ ] 运行 DGUI 和 font tests。
* [ ] Commit。

## Exit gate

* 同名项目和同名按钮可独立交互。
* double-click 由真实 item path 产生。
* visible label 不再承担 identity。
* stale font handle返回显式错误。
* 本任务没有提前释放 texture descriptor。

## Commit

```text id="2cqpmc"
refactor(dgui): enforce stable identity and font generations
```

---

# Task R3: Real Dock Layout, Panel Open State and Layout Snapshot

## Goal

用 DGUI-owned docking service 替换 metadata-only layout，隐藏 native dock ID，建立真实 panel open/close、save/load/reset，并提供 DPI rebuild 所需的可执行 layout snapshot。

## Files

**Create**

* `engine/ui/dgui/dgui_dock_layout_service.h`
* `engine/ui/dgui/dgui_dock_layout_service.cpp`
* `tests/unit/dgui/test_dgui_dock_layout_service.cpp`

**Modify**

* `engine/ui/dgui/CMakeLists.txt`
* `engine/ui/dgui/dgui_controls.h`
* `engine/ui/dgui/dgui_controls.cpp`
* `engine/ui/editor_framework/editor_layout_manager.h`
* `engine/ui/editor_framework/editor_layout_manager.cpp`
* `engine/ui/editor_framework/editor_panel_registry.h`
* `engine/ui/editor_framework/editor_panel_registry.cpp`
* `engine/ui/editor_framework/editor_shell.cpp`
* `editor-app/app/workbench/editor_workbench.h`
* `editor-app/app/workbench/editor_workbench.cpp`
* corresponding tests

## DGUI-owned docking type

```cpp id="87ni78"
enum class DguiDockPlacement : std::uint8_t {
    Center,
    Left,
    Right,
    Bottom,
    Floating,
};
```

```cpp id="l57mod"
struct DguiDockPanelPlacement {
    std::string stablePanelId;
    DguiDockPlacement placement =
        DguiDockPlacement::Center;
    bool open = true;
};
```

Framework mapping：

```cpp id="7cpnne"
[[nodiscard]] auto ToDguiDockPlacement(
    EditorDockSlot slot)
    -> dgui::DguiDockPlacement;
```

DGUI 不得 include `editor_panel_registry.h`。

## Opaque handle and blob

```cpp id="ec1o6z"
struct DguiDockspaceHandle {
  private:
    std::uint64_t value_ = 0;
    friend class DguiDockLayoutService;
};

struct DguiDockLayoutBlob {
    static constexpr std::uint32_t kSchemaVersion = 1;
    std::string nativePayload;
};
```

```cpp id="ss29ez"
class DguiDockLayoutService final {
  public:
    [[nodiscard]] auto BeginDockspace(
        const DguiContext& context,
        const DguiDockspaceDesc& desc)
        -> Result<DguiDockspaceHandle>;

    [[nodiscard]] auto ApplyBuiltInLayout(
        DguiDockspaceHandle dockspace,
        std::span<const DguiDockPanelPlacement> panels)
        -> Result<void>;

    [[nodiscard]] auto LoadLayout(
        const DguiDockLayoutBlob& blob)
        -> Result<void>;

    [[nodiscard]] auto SaveLayout() const
        -> Result<DguiDockLayoutBlob>;

    [[nodiscard]] auto ResetLayout(
        DguiDockspaceHandle dockspace,
        std::span<const DguiDockPanelPlacement> panels)
        -> Result<void>;
};
```

## Panel registry state

```cpp id="v4744w"
bool open;
bool openByDefault;
EditorDockSlot defaultDockSlot;
```

```cpp id="jt1fzx"
[[nodiscard]] auto IsOpen(EditorPanelId id) const
    -> Result<bool>;

[[nodiscard]] auto SetOpen(
    EditorPanelId id,
    bool open)
    -> Result<void>;

[[nodiscard]] auto ResetOpenStates()
    -> Result<void>;
```

## Layout snapshot

```cpp id="mn19vn"
struct EditorPanelOpenStateSnapshot {
    std::string stablePanelId;
    bool open = true;
};

struct EditorLayoutSnapshot {
    dgui::DguiDockLayoutBlob dockLayout;
    std::vector<EditorPanelOpenStateSnapshot> panelStates;
};
```

```cpp id="gc40i0"
[[nodiscard]] auto CaptureSnapshot(
    dgui::DguiDockLayoutService& dockService,
    const EditorPanelRegistry& panels)
    -> Result<EditorLayoutSnapshot>;

[[nodiscard]] auto RestoreSnapshot(
    const EditorLayoutSnapshot& snapshot,
    dgui::DguiDockLayoutService& dockService,
    EditorPanelRegistry& panels)
    -> Result<void>;
```

## Persistence envelope

```text id="e7si4e"
duct.editor.layout
version=2
backend=dear-imgui-docking
panel=<stable-id>|open=<0|1>
payload_begin
<opaque DGUI payload>
payload_end
```

## Snapshot rules

* capture 使用当前 live DGUI generation。
* snapshot 是 memory value，不立即写磁盘。
* save-to-disk 使用同一 blob/envelope。
* restore 发生在新 DGUI generation 初始化之后。
* unknown panel stable ID产生 diagnostic。
* missing panel不按注册顺序恢复。
* corrupted blob返回错误。
* source fallback 由 `EditorLayoutManager` 的优先级 policy 决定。
* DPI rebuild 使用 in-memory snapshot，不重新从可能过期的磁盘文件加载。

## Steps

* [ ] 写 built-in placement测试。
* [ ] 写 save/reset/load round-trip测试。
* [ ] 写 panel close/reopen persistence测试。
* [ ] 写 capture snapshot → new DGUI generation → restore snapshot测试。
* [ ] 添加 `DguiDockPlacement`。
* [ ] framework添加显式 enum mapping。
* [ ] 删除 `DguiDockspaceResult::nativeId`。
* [ ] DockBuilder/load/save native calls移入 DGUI private implementation。
* [ ] `EditorLayoutManager` 只负责来源优先级、schema、IO 和 atomic replace。
* [ ] 保存 panel open states。
* [ ] 实现 `CaptureSnapshot()`。
* [ ] 实现 `RestoreSnapshot()`。
* [ ] dockspace创建后应用 layout。
* [ ] shutdown 和 DPI rebuild前 capture layout。
* [ ] Reset Layout在当前运行期立即生效。
* [ ] 运行 DGUI/framework layout tests。
* [ ] Commit。

## Exit gate

* DGUI 不依赖 editor framework。
* dock layout 能真实 apply/capture/round-trip。
* panel open state 能 round-trip。
* layout snapshot 可跨 DGUI generation恢复。
* reset立即生效。
* DGUI以上没有 raw native dock ID。

## Commit

```text id="0odtcx"
feat(ui): close dock layout and snapshot lifecycle
```

---

# Task R4A: Enforce Policy A for DPI Rebuild, Resize Commit and Shutdown

## Goal

固定采用 drain-before-destroy，建立 GPU-safe DPI rebuild、interactive resize commit 和 shutdown contract。删除未落地的 deferred generation queue 设计。

## Files

**Modify**

* `engine/rendering/render_core/render_frame_lifecycle.h`
* `engine/rendering/render_core/render_frame_lifecycle.cpp`
* `tests/unit/rendering/render_core/test_render_core.cpp`
* `editor-app/app/render/editor_product_ui_host.h`
* `editor-app/app/render/editor_product_ui_host.cpp`
* `editor-app/app/render/editor_render_path.cpp`
* `editor-app/app/manager/project_manager_render_path.cpp`
* `editor-app/app/render/editor_interactive_resize_controller.h`
* `editor-app/app/render/editor_interactive_resize_controller.cpp`
* `engine/ui/imgui_backend/imgui_backend.h`
* `engine/ui/imgui_backend/imgui_backend.cpp`
* `engine/ui/imgui_backend/imgui_texture_registry.h`
* `engine/ui/imgui_backend/imgui_texture_registry.cpp`
* `tests/integration/rendering/test_editor_ui_dpi_rebuild.cpp`
* integration rendering CMake

## Render lifecycle drain

```cpp id="gy90pn"
[[nodiscard]] auto RenderFrameLifecycle::DrainInFlightFrames()
    -> Result<void>;

[[nodiscard]] auto RenderFrameLifecycle::InFlightCount() const noexcept
    -> std::uint32_t;

[[nodiscard]] auto RenderFrameLifecycle::LastRetiredSerial() const noexcept
    -> RenderFrameSerial;
```

Implementation：

```cpp id="g0rbxg"
auto RenderFrameLifecycle::DrainInFlightFrames()
    -> Result<void> {
    if (state_ != RenderFrameLifecycleState::Idle) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderFrameLifecycle drain requires Idle state");
    }

    while (inFlightCount_ > 0) {
        const RenderFrameSerial serial = OldestInFlightSerial();
        if (serial.value == 0) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderFrameLifecycle drain found no serial "
                "for non-zero in-flight count");
        }

        auto retired = WaitAndRetire(
            serial,
            "render.explicit_drain_failed",
            "explicit lifecycle drain");

        if (retired.IsErr()) {
            return retired;
        }
    }

    return Result<void>::Ok();
}
```

## Retirement-frontier contract

`RenderFrameLifecycle` 是 single-queue retirement progress 的唯一 source of truth：

* 添加 private `RenderFrameSerial lastRetiredSerial_{}`，只在成功 retirement 后更新。
* `MarkGpuFenceRetired(completedSerial)` 必须先比较 `completedSerial` 与 `OldestInFlightSerial()`；两者不相等时返回 `InvalidData`，不修改任何 slot 或 frontier。
* 成功路径的顺序固定为：释放对应 slot、递减 in-flight count、更新 `lastRetiredSerial_`、再通知 subscriber。
* `LastRetiredSerial()` 只读返回这份已提交 frontier。serial 可以跨过从未提交的 frame，但对任何真实 UI draw-record serial，`serial <= LastRetiredSerial()` 等价于该 draw 已 retired。
* registry 不可等待 fence、查询 waiter 或维护 per-serial completion set；它只能消费 callback 中 lifecycle 已发布的 frontier。

## Host generation methods

```cpp id="nxelv5"
[[nodiscard]] auto RequestDpiRebuild(
    float newDpiScale)
    -> Result<void>;

[[nodiscard]] auto DestroyGenerationAfterDrain(
    app::EngineContext& engine)
    -> Result<void>;

[[nodiscard]] auto InitializeGeneration(
    app::EngineContext& engine,
    float dpiScale)
    -> Result<void>;

[[nodiscard]] auto RebuildAfterDrain(
    app::EngineContext& engine,
    float dpiScale)
    -> Result<void>;

[[nodiscard]] auto CommitPendingResizeAfterDrain()
    -> Result<void>;

[[nodiscard]] auto ShutdownAfterDrain(
    app::EngineContext& engine)
    -> Result<void>;
```

## Exact rebuild sequence

Render path orchestration：

```text id="796i1f"
1. Detect DPI mismatch.
2. Do not call ProductUiHost::BeginFrame.
3. Verify RenderFrameLifecycle state is Idle.
4. Verify Host has no active UI frame.
5. If Host has finalized UI frame, render or discard it.
6. Capture EditorLayoutSnapshot for Workbench.
7. Call RenderFrameLifecycle::DrainInFlightFrames().
8. Call ProductUiHost::DestroyGenerationAfterDrain().
9. ProductUiHost resets DguiRuntime.
10. ProductUiHost resets EditorUiRuntime.
11. ProductUiHost initializes backend at new DPI.
12. ProductUiHost resolves fonts/icons/theme handles.
13. ProductUiHost initializes EditorUiRuntime.
14. ProductUiHost initializes DguiRuntime.
15. ProductUiHost initializes resize controller.
16. Workbench restores EditorLayoutSnapshot.
17. Host transitions to Ready.
```

PM 不存在 dock layout时，步骤 6 和 16 使用 `std::nullopt`，其余路径一致。

## DestroyGenerationAfterDrain order

```text id="mnu2wl"
resizeController.ShutdownAfterDrain(device)
  -> backend.Shutdown()
  -> DguiRuntime.Reset()
  -> EditorUiRuntime.Reset()
  -> clear finalized token
  -> clear font/icon/texture policy state
```

不得先 initialize 新 generation 再 reset runtime。

## Resize controller contract

```cpp id="p1t78g"
[[nodiscard]] auto HasPendingQuiescentCommit() const noexcept
    -> bool;

[[nodiscard]] auto CommitPendingAfterDrain(
    imgui_backend::ImGuiBackend& backend)
    -> Result<void>;

void ShutdownAfterDrain(
    rhi::RHIDevice& device) noexcept;
```

Backend：

```cpp id="9u7opk"
[[nodiscard]] auto ReplaceTextureAfterDrain(
    ui_runtime::UiTextureHandle handle,
    rhi::TextureHandle texture,
    rhi::SamplerHandle sampler)
    -> Result<void>;
```

Registry：

```cpp id="oot6d4"
[[nodiscard]] auto ReplaceAllSlotsAfterDrain(
    UiTextureHandle handle,
    rhi::TextureHandle texture,
    rhi::SamplerHandle sampler)
    -> Result<void>;
```

要求：

* `NotifyPresentSucceeded()` 不销毁 old current snapshot。
* 它只把 controller切到 pending quiescent commit。
* 下一 pre-frame boundary由 render path drain lifecycle。
* drain后 Host调用 controller commit。
* registry重写全部 descriptor slots。
* 成功后 controller才销毁 old current texture。
* pending snapshot未被注册/绘制时可安全销毁并替换。
* shutdown只调用 `ShutdownAfterDrain()`。

## Steps

* [ ] 写 `DrainInFlightFrames()` lifecycle unit test。
* [ ] 写 drain 非 Idle state失败测试。
* [ ] 写 drain中 waiter failure保留剩余 frames测试。
* [ ] 写 two-frames-in-flight 时 out-of-order `MarkGpuFenceRetired()` 失败且不推进 frontier测试。
* [ ] 写 successful retirement 在 subscriber callback 前已更新 `LastRetiredSerial()` 测试。
* [ ] 写 two-frames-in-flight + DPI change测试。
* [ ] 写 rebuild前 capture、rebuild后 restore layout测试。
* [ ] 写 runtime reset-before-initialize顺序测试。
* [ ] 写 finalized token pending时 rebuild拒绝测试。
* [ ] 写 resize present success不立即 destroy old texture测试。
* [ ] 写 resize quiescent commit后才 destroy old texture测试。
* [ ] 实现 lifecycle drain。
* [ ] 删除 generation retirement queue设计。
* [ ] 固定 Policy A。
* [ ] 实现 Host generation destroy/init/rebuild。
* [ ] 修正 reset/init顺序。
* [ ] 将 DPI rebuild orchestration移入 render path + Host contract。
* [ ] 修改 resize controller，不再立即销毁 current old texture。
* [ ] 实现 `ReplaceTextureAfterDrain()`。
* [ ] Editor/PM shutdown先 drain lifecycle。
* [ ] lifecycle drain后再 unregister Host retirement subscriber。
* [ ] lifecycle drain后再调用 Host shutdown。
* [ ] 运行 Vulkan validation测试。
* [ ] 运行 D3D12 debug/GPU测试。
* [ ] Commit。

## Exit gate

* Policy A 是唯一 generation rebuild/shutdown policy。
* lifecycle drain真实等待并更新 slot state。
* lifecycle retirement frontier 只由成功的 oldest-serial retirement 推进。
* out-of-order retirement 不会错误发布 completion 或回收资源。
* 不使用 waiter Reset代替 drain。
* reset发生在新 generation initialize之前。
* layout snapshot可恢复。
* resize controller资源属于 generation。
* resize old texture只在 drain后销毁。
* Editor与PM使用同一 rebuild/shutdown顺序。
* failed rebuild停止 UI submission。

## Commit

```text id="70r63w"
fix(ui): drain render frames before UI generation rebuild
```

---

# Task R4B: Record Real Texture Last Use and Reclaim Retired Slots

## Goal

在真实 draw resolve path记录 texture last-use render serial，实现 logical unregister、retirement callback物理释放和 free-list reuse。

## Files

**Modify**

* `engine/ui/imgui_backend/imgui_backend.h`
* `engine/ui/imgui_backend/imgui_backend.cpp`
* `engine/ui/imgui_backend/imgui_rhi_renderer.h`
* `engine/ui/imgui_backend/imgui_rhi_renderer.cpp`
* `engine/ui/imgui_backend/imgui_texture_registry.h`
* `engine/ui/imgui_backend/imgui_texture_registry.cpp`
* `editor-app/app/render/editor_product_ui_host.h`
* `editor-app/app/render/editor_product_ui_host.cpp`
* `editor-app/app/render/editor_render_path.cpp`
* `editor-app/app/manager/project_manager_render_path.cpp`
* texture registry/backend/host tests
* GPU integration tests

## Render serial propagation

Host：

```cpp id="r8a1pe"
[[nodiscard]] auto RenderFinalizedFrame(
    rhi::RHICommandList& commandList,
    std::uint32_t frameSlot,
    render::RenderFrameSerial renderSerial)
    -> Result<void>;
```

Backend：

```cpp id="6oh1j8"
[[nodiscard]] auto Render(
    rhi::RHICommandList& commandList,
    std::uint32_t frameSlot,
    UiBackendFinalizedFrameToken token,
    std::uint64_t renderFrameSerial)
    -> Result<void>;
```

Renderer：

```cpp id="drn5so"
[[nodiscard]] auto Render(
    rhi::RHICommandList& commandList,
    const ImDrawData* drawData,
    std::uint32_t frameSlot,
    std::uint64_t renderFrameSerial)
    -> Result<void>;
```

Registry：

```cpp id="yq3f2q"
[[nodiscard]] auto ResolveForFrame(
    UiTextureHandle handle,
    std::uint32_t frameSlot,
    std::uint64_t renderFrameSerial)
    -> Result<rhi::BindGroupHandle>;
```

`renderFrameSerial == 0` 返回错误。

## Entry model

```cpp id="s2kkcx"
struct Entry {
    rhi::TextureHandle texture{};
    rhi::SamplerHandle sampler{};
    std::uint32_t generation = 0;
    bool live = false;
    bool retirementPending = false;
    std::uint64_t lastReferencedRenderSerial = 0;
    std::vector<rhi::BindGroupHandle> bindGroups{};
    std::vector<bool> slotDirty{};
};
```

```cpp id="ga7lcn"
std::vector<std::uint32_t> freeSlots_;

// 仅是 lifecycle 已发布 completion 的镜像，不是 fence waiter 或第二套 tracker。
std::uint64_t retiredThroughRenderSerial_ = 0;
```

## Registration

```text id="xzf6kf"
if freeSlots_ non-empty:
    pop slot
    initialize entry
    assign new generation
else:
    ensure live + pending count < maxTextures
    append entry
```

Budget：

```text id="m9k9pf"
live entries + retirementPending entries
```

不得继续使用累计 `entries_.size() - 1` 作为 live budget。

## RequestUnregister

```cpp id="ck99e2"
[[nodiscard]] auto RequestUnregister(
    UiTextureHandle handle)
    -> Result<void>;
```

Host preconditions：

* Host state为 `Ready`。
* 没有 active UI frame。
* 没有 finalized UI frame。
* handle不是 current font/icon mandatory resource，除非 generation正在 shutdown。
* duplicate unregister返回错误。

Registry behavior：

```text id="4pbn82"
validate
  -> live=false
  -> generation increment
  -> old handle stale
  -> if lastReferencedRenderSerial == 0
        || lastReferencedRenderSerial <= retiredThroughRenderSerial_:
         free bind groups
         reset entry
         push free slot
     else:
         retirementPending=true
```

## Retirement notification

Backend：

```cpp id="b0owqa"
void NotifyRenderFrameRetired(
    std::uint64_t renderFrameSerial) noexcept;
```

Registry：

```cpp id="kpz1cx"
void NotifyRenderFrameRetired(
    std::uint64_t renderFrameSerial) noexcept;
```

Host：

```cpp id="h0cthr"
void EditorProductUiHost::OnFrameSlotRetired(
    render::RenderFrameSlot,
    render::RenderFrameSerial serial) {
    backend_->NotifyRenderFrameRetired(serial.value);
}
```

Registry释放：

* callback 到达时 lifecycle 已完成对应 slot state 更新，并已发布 `LastRetiredSerial()`。
* `retiredThroughRenderSerial_` 只能由该 callback 推进；registry 不得直接等待 fence、读取 waiter 或自建 per-serial completion set。
* lifecycle 保证 callback serial 按 retirement frontier 单调递增。任何 duplicate/regression callback 都是 lifecycle invariant violation，必须诊断并终止，不得静默忽略。
* 只释放 `retirementPending == true`。
* callback 先更新 `retiredThroughRenderSerial_`，再释放 `lastReferencedRenderSerial <= retiredThroughRenderSerial_` 的全部 pending entry。
* `RequestUnregister()` 在 callback 已先到达的正常时序下，若 `lastReferencedRenderSerial <= retiredThroughRenderSerial_`，必须立即 physical free；不得等待一个永远不会再次发生的相等 callback。
* physical free后清空 handles、dirty flags和 last-use serial。
* slot推入 free list。
* reused slot获得新 generation。

## Finalized-frame race rule

`RequestUnregister()` 在 finalized token pending时必须失败。

原因：

* finalized draw data可能仍引用该 handle；
  -实际 last-use serial只有 render时才知道；
* 不得在 finalize与render之间让 handle变 stale。

## Steps

* [ ] 写 render serial 0失败测试。
* [ ] 写 `ResolveForFrame`记录真实 serial测试。
* [ ] 写 external serial无法传入 unregister的编译/API测试。
* [ ] 写 finalized pending时 unregister失败测试。
* [ ] 写 logical unregister后旧 handle立即 stale测试。
* [ ] 写最后引用 frame未 retired时不 physical free测试。
* [ ] 写 lifecycle retirement callback后 physical free测试。
* [ ] 写 frame 已 retirement、随后 `RequestUnregister()` 时立即 physical free和 free-list reuse测试。
* [ ] 写 callback 推进 frontier 后一次性 collect 多个较早 pending entry测试。
* [ ] 写 free-list reuse和新 generation测试。
* [ ] 扩展 Host/backend/renderer/registry render signatures。
* [ ] 在真实 draw loop向 registry传 render serial。
* [ ] 实现 `RequestUnregister(handle)`。
* [ ] Host注册为 lifecycle retirement subscriber。
* [ ] Host callback通知 backend/registry。
* [ ] 实现 retirement-pending collection。
* [ ] 实现 free-list allocation。
* [ ] shutdown前 lifecycle drain触发全部 callback。
* [ ] drain后 registry不得残留 pending entries。
* [ ] lifecycle out-of-order retirement test 与 retired-before-unregister test 都必须通过。
* [ ] 运行 registry/backend/Host tests。
* [ ] 运行真实 ImGui GPU integration test。
* [ ] Commit。

## Exit gate

* texture last-use来自真实 draw resolve。
* 调用者不能传入 last-use serial。
* finalized frame不会被 unregister破坏。
* stale handle立即失败。
* descriptor在真实 frame retirement前保持。
* retirement callback后安全释放；已退休后才 unregister 也不会泄漏 descriptor 或 slot。
* slot可复用。
* old generation handle无法复活。

## Commit

```text id="3k8sjq"
feat(ui): retire textures from real draw usage
```

---

# Task R5: Restore Workbench Shell, Custom Chrome and Viewport Interaction

## Goal

修复 Workbench root window、custom chrome action、platform hit-test 和 viewport hover/fly-camera 真实链路。

## Files

**Modify**

* `engine/ui/dgui/dgui_frame.h`
* `engine/ui/dgui/dgui_frame.cpp`
* `engine/ui/editor_framework/editor_shell.cpp`
* `engine/ui/editor_framework/editor_chrome_controller.h`
* `engine/ui/editor_framework/editor_chrome_controller.cpp`
* `engine/ui/editor_framework/viewport_panel.h`
* `engine/ui/editor_framework/viewport_panel.cpp`
* `engine/ui/editor_widgets/duct_window_chrome.h`
* `engine/ui/editor_widgets/duct_window_chrome.cpp`
* `engine/ui/editor_widgets/duct_viewport_chrome.*`
* `engine/platform/window_chrome.h`
* `engine/platform/sdl3/window_sdl3.cpp`
* `engine/platform/win32/window_chrome_win32.cpp`
* `editor-app/app/workbench/editor_workbench.cpp`
* corresponding tests

## Workbench root contract

* `DguiWindowPlacement::MainWorkArea`
* no title bar
* no move
* no resize
* no collapse
* no saved state
* no independent root scrollbar
* custom chrome top inset

固定布局顺序：

```text id="f45iwk"
caption/menu
toolbar
dockspace content
status bar
```

## Chrome contract

```cpp id="wuxnzg"
enum class DuctWindowChromeAction : std::uint8_t {
    None,
    Minimize,
    MaximizeOrRestore,
    Close,
};
```

```cpp id="6x2og5"
struct DuctWindowChromeResult {
    DuctWindowChromeAction action =
        DuctWindowChromeAction::None;
    DuctWindowChromeGeometry geometry{};
};
```

所有权：

1. DGUI负责可见按钮和 immediate interaction。
2. Controller执行 typed action。
3. Platform hit-test provider负责 caption、resize和native maximize-button semantics。
4. Windows maximize region使用 `MaximizeButton`，保留 Snap Layout。
5. 同一平台模式只允许一个 click owner。
6. 删除 `IsMouseClickedInRect()` 恒 false占位。

## Viewport contract

```cpp id="bji3dk"
struct DguiViewportImageResult {
    DguiRect rect{};
    bool hovered = false;
    bool active = false;
    bool focused = false;
};
```

Workbench input routing直接消费该 result。

## Steps

* [ ] 写 root main-work-area test。
* [ ] 写 minimize/maximize/close action tests。
* [ ] 写 platform hit-test mapping tests。
* [ ] 写 viewport hover/fly-camera tests。
* [ ] 恢复 root flags和布局顺序。
* [ ] DGUI chrome建立稳定 hit target。
* [ ] chrome返回 typed action。
* [ ] 删除恒 false click helper。
* [ ] 正确映射 platform button regions。
* [ ] 验证 Windows Snap Layout。
* [ ] viewport image返回 interaction result。
* [ ] fly-camera/gizmo依赖 viewport result和capture state。
* [ ] 删除 product-level native hover query。
* [ ] 运行 shell/chrome/viewport tests。
* [ ] Commit。

## Exit gate

* custom chrome三个按钮真实可用。
* Windows Snap Layout正常。
* Workbench root是固定 main work area。
* viewport hover和fly-camera恢复。
* 不存在双 click owner。

## Commit

```text id="o62yma"
fix(editor): restore shell chrome and viewport interaction
```

---

# Task R6: Complete Existing Popup and Modal Contract

## Goal

扩展现有 `DguiPopupScope::BeginModal`，形成完整 production modal contract，并修复真实 PM action owner的失败关闭问题。

不得新增平行 `DguiModalScope`。

## Files

**Modify**

* `engine/ui/dgui/dgui_controls.h`
* `engine/ui/dgui/dgui_controls.cpp`
* `engine/ui/editor_widgets/duct_feedback.*`
* `editor-app/app/workbench/document/editor_pending_close_surface.*`
* `engine/ui/editor_surfaces/project_manager_surface.*`
* `editor-app/app/manager/project_manager_render_path.cpp`
* corresponding tests

如需降低 `dgui_controls.cpp` 体积，可以创建：

* `engine/ui/dgui/dgui_popup_internal.cpp`

但 public abstraction 仍然是 `DguiPopupScope`。

## Existing public API retained

* `DguiPopupScope::Begin`
* `DguiPopupScope::BeginModal`
* `OpenPopup`
* `CloseCurrentPopup`
* `IsPopupOpen`

## Extended descriptor

```cpp id="7vqbs0"
struct DguiPopupDesc {
    std::string_view stableId{};
    std::string_view title{};
    DguiVec2 initialSize{};
    bool noCollapse = true;
    bool autoResize = false;
    bool closeOnEscape = true;
    bool activateDefaultActionOnEnter = false;
};
```

```cpp id="kqkbes"
struct DguiPopupInteraction {
    bool visible = false;
    bool escapePressed = false;
    bool enterPressed = false;
};
```

## Required behavior

* real `BeginPopupModal`
* background input blocking
* modal dim from formal theme
* initial/default focus
* Escape cancel/close
* Enter primary action only when allowed
* controller failure keeps modal open
* failure preserves form buffers
* nested/repeated modal obey fixed no-stack policy
* scope imbalance detected at frame end

## Fixed modal conflict policy

本计划不支持 modal stack、nest 或同帧 replacement；这不是留给执行者自行选择的 UX 行为。

* 每个产品 surface 同时只拥有一个 app-owned modal intent（PM 使用现有 `pendingModalKind`；pending-close surface 使用其对应的单一 intent）。
* 从 `None -> stableId` 的状态转换只调用一次 `OpenPopup()`；同一 stable ID 已打开时的重复 request 必须返回 `Ok` 且不得重置焦点、form buffer 或 pending action。
* 存在 active modal 时，请求不同 stable ID 的 app-owned transition 必须在调用 native `OpenPopup()` 前返回 `Result<void>::Err(ErrorCode::InvalidData)`；当前 modal、错误文本和 form buffer 保持不变。
* 切换 modal 必须显式 `CloseCurrentPopup()`、将当前 intent 变为 `None`，并在下一 UI frame 才请求新的 stable ID；不得同一 frame 关闭并替换。
* `DguiPopupScope::BeginModal()` 在同一 `DguiFrame` 内已出现另一个 visible modal stable ID 时必须返回 `InvalidData`，防止调用方绕过 app-owner policy。它不新增第二个 public modal type。
* 任何违反该策略的路径必须报告显式 `Result`/diagnostic，不得静默忽略、自动关闭旧 modal 或借 native stack 行为继续。

## PM action handler rule

当前任务直接修改真实 owner：

```text id="4d8w4x"
editor-app/app/manager/project_manager_render_path.cpp
```

每个 confirm action：

```cpp id="p4edj8"
auto result = controller.Operation(...);

if (result.IsOk()) {
    pendingModalKind =
        editor::ui::ProjectManagerDialogKind::None;
    // apply success state
} else {
    actionError = std::string(result.GetMessage());
    // pendingModalKind remains unchanged
    // form buffers remain unchanged
}
```

适用于：

* `CreateProjectConfirmed`
* `ImportProjectConfirmed`
* `ScanFolderConfirmed`
* `OpenPathConfirmed`

成功时才关闭 modal。

后续独立 graduation 任务可再评估是否抽取正式 app-owned intent handler；R6 与本期均不提前混入完整 PM architecture migration。

## Steps

* [ ] 写 pending-close background-blocking test。
* [ ] 写 Escape test。
* [ ] 写 Enter/default-action test。
* [ ] 写 same stable ID repeat `OpenPopup()` 不重置 focus/form buffer 的幂等测试。
* [ ] 写 active modal 时请求不同 stable ID 返回 `InvalidData` 且保留当前 modal/form buffer 测试。
* [ ] 写同一 `DguiFrame` 第二个不同 `BeginModal()` 返回 `InvalidData` 测试。
* [ ] 写 PM create failure keeps modal open test。
* [ ] 写 PM import failure keeps modal open test。
* [ ] 写 PM scan failure keeps modal open test。
* [ ] 写 PM open-path failure keeps modal open test。
* [ ] 扩展现有 `DguiPopupDesc`。
* [ ] 扩展现有 `BeginModal`。
* [ ] 添加 focus/default-action policy。
* [ ] pending-close迁移到现有 modal API。
* [ ] PM dialogs迁移到现有 modal API。
* [ ] 修改真实 render-path action handler。
* [ ] operation成功时才清空 `pendingModalKind`。
* [ ] operation失败保留 buffers和modal state。
* [ ] native dialog concurrency继续由 app owner管理。
* [ ] 删除 Card-based fake modal。
* [ ] 运行 DGUI/Workbench/PM modal tests。
* [ ] Commit。

## Exit gate

* 没有第二个 modal public type。
* pending-close和PM dialog都是真实 modal。
* operation failure保留 modal和输入。
  -真实 PM action owner已修复。
* Escape、Enter、background blocking有测试证据。
* modal 不支持 stack；same-ID open 幂等，不同 active modal 的 replacement 显式失败。

## Commit

```text id="8kexhr"
feat(dgui): complete production popup and modal behavior
```

---

# Deferred Appendix: Former R7 — Formal Project Manager Component Tree

> **非本期任务。** 本节仅保留为下一期规划素材，不得创建、执行或提交任何 graduation 代码；
> `project_manager_visual_preview_*` 和自绘 chrome 在本期不可修改、替换或删除。

## Goal

从 approved preview 中提炼正式 widgets 和 surface。

正式 `ui_theme` 继续作为唯一颜色事实源。迁移对象是 preview-specific projection、font/metric mapping 和 composition，而不是复制 preview renderer。

## Target directories

```text id="5nnx42"
engine/ui/editor_widgets/project_manager/
    project_manager_navigation.h/.cpp
    project_manager_toolbar.h/.cpp
    project_manager_project_row.h/.cpp
    project_manager_project_list.h/.cpp
    project_manager_template_card.h/.cpp
    project_manager_detail_panel.h/.cpp
    project_manager_status_bar.h/.cpp
    project_manager_dialogs.h/.cpp
    project_manager_chrome.h/.cpp
    project_manager_metrics.h
```

```text id="dpycuk"
engine/ui/editor_surfaces/project_manager/
    project_manager_view_model.h
    project_manager_actions.h
    project_manager_responsive_layout.h/.cpp
    project_manager_surface.h/.cpp
    project_manager_surface_validation.cpp
```

```text id="u5ejdv"
editor-app/app/manager/project_manager/
    project_manager_ui_state.h/.cpp
    project_manager_surface_adapter.h/.cpp
    project_manager_intent_handler.h/.cpp
    project_manager_real_data_source.h/.cpp
```

## Theme and style ownership

* global colors：`ui_theme`
* reusable PM component metrics：`project_manager_metrics.h`
* page geometry：`project_manager_responsive_layout.*`
* product state：app
* rendering primitives：DGUI
* preview packed color projection：迁移完成后删除
* 禁止向 global theme加入仅服务页面尺寸的 role

## View model

```cpp id="1obsnt"
struct ProjectManagerProjectRowView {
    std::string stableId;
    std::string displayName;
    std::string projectPath;
    std::string lastOpenedText;
    std::string searchableText;
    ProjectManagerRowState state;
    bool favorite = false;
    bool selected = false;
};
```

要求：

* stable business ID
* duplicate display names allowed
* owning string或frame-stable storage
* last-opened使用真实 timestamp
* searchable text由adapter预计算
* filtered indices由adapter/UI state预计算
* surface不执行filesystem/controller/native dialog

## Virtual list contract

`ProjectManagerProjectList` 必须复用：

```text id="cygrjj"
engine/ui/dgui/dgui_virtual_list.h
duct::dgui::DguiVirtualList
```

使用：

```cpp id="cu0wgn"
DguiVirtualList list;

DUCT_TRY(list.Begin(
    DguiVirtualListDesc{
        .itemCount = static_cast<int>(filteredRows.size()),
        .itemHeight = metrics.projectRowHeight,
    }));

while (true) {
    auto step = list.Step();
    if (step.IsErr()) {
        return Result<void>::Err(
            step.GetError(),
            std::string(step.GetMessage()));
    }

    if (!step.Unwrap().visible) {
        break;
    }

    for (int index = step.Unwrap().range.start;
         index < step.Unwrap().range.end;
         ++index) {
        // draw formal project row
    }
}

DUCT_TRY(list.End());
```

约束：

* 不新增 PM-specific clipper。
* 不复制 ImGuiListClipper。
* 当前 row固定高度，不实现 variable-height virtualization。
* 如果现有 `DguiVirtualList` contract不足，只扩展该类型及其tests。

## Migration checklist

* navigation
* project toolbar
* template toolbar
* project row
* project list scrolling
* search
* project detail
* template cards
* template detail
* status bar
* settings dialog
* new-project dialog
* save-as-template dialog
* remove/delete confirmation
* responsive layout
* chrome composition

每个组件执行：

1. 写 failing identity/interaction/layout test。
2. 实现 formal widget。
3. 用 approved preview state绘制。
4. 对比视觉 reference。
5. 接入 real surface。
6. 删除对应 preview-local helper。
7. 在组件组边界提交。

## Required behavior

* single click selects
* double click opens
* favorite targets stable ID
* duplicate names safe
* confirm failure does not close modal
* last-opened uses timestamp
* 500 rows只绘制 visible range
* search不在每帧为每行创建 lowercase copy
* empty、filtered-empty、index-error、missing、corrupt独立展示

## Steps

* [ ] 写 formal navigation tests。
* [ ] 写 toolbar action tests。
* [ ] 写 duplicate row identity tests。
* [ ] 写 double-click open test。
* [ ] 写 `DguiVirtualList` visible-range test。
* [ ] 写 500-row PM list draw-count test。
* [ ] 写 last-opened timestamp adapter test。
* [ ] 写 search no-per-row-normalization test。
* [ ] 提取 formal navigation/toolbar。
* [ ] 提取 project row/list并复用 `DguiVirtualList`。
* [ ] 提取 template cards/grid。
* [ ] 提取 detail/status components。
* [ ] 提取 dialogs。
* [ ] 提取 responsive layout。
* [ ] 将真实 action switch抽取到 `project_manager_intent_handler.*`。
* [ ] real和mock model接入同一 surface。
* [ ] 删除对应 preview-local helper。
* [ ] 执行视觉 checkpoints。
* [ ] Commit groups。

## Exit gate

* real model和mock model通过同一 formal surface。
* formal widgets重现 approved preview。
* 没有新增第二个 theme fact source。
* duplicate identity和double-click tests通过。
* 真实使用现有 `DguiVirtualList`。
* 500-row scalability test通过。
* 不存在第二套 PM clipper。

## Commits

```text id="6z5tcv"
feat(pm-ui): add formal project manager navigation and toolbars
feat(pm-ui): add virtualized project and template content
feat(pm-ui): add formal dialogs and responsive surface
```

---

# Deferred Appendix: Former R8 — Merge Preview and Production Composition Trees

> **非本期任务。** 下述单树、mock data source 与删除 preview renderer 内容已失效，不构成本期
> 执行要求或完成门禁。下一期必须重新基于届时代码事实立项，并在最终删除旧 renderer 前取得用户批准。

## Goal

删除第二棵 Project Manager composition tree。

`--pm-visual-preview` 最终只选择 app-owned mock data source 和 initial state。

## Files

**Create**

* `editor-app/app/manager/project_manager/preview/project_manager_mock_data_source.h`
* `editor-app/app/manager/project_manager/preview/project_manager_mock_data_source.cpp`
* `editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h`
* `editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.cpp`

**Modify**

* `editor-app/main.cpp`
* `editor-app/app/bootstrap/editor_bootstrap.*`
* `editor-app/app/manager/project_manager_render_path.*`
* `editor-app/app/CMakeLists.txt`
* PM tests
* architecture checker

**Delete after parity**

* `project_manager_visual_preview_controls.*`
* `project_manager_visual_preview_layout.*`
* `project_manager_visual_preview_runtime.*`
* `project_manager_visual_preview_style.*`
* `project_manager_visual_preview_surface.*`
* preview-only font resolver/state in engine targets
* render-path draw branch controlled by `visualPreview`
* engine-owned fake projects/templates
* fake local filesystem paths

## Final entry paths

```text id="z2kfn6"
normal mode
  -> ProjectManagerRealDataSource
  -> ProjectManagerUiState
  -> ProjectManagerSurface
```

```text id="dsyp8w"
--pm-visual-preview
  -> ProjectManagerMockDataSource
  -> ProjectManagerUiState
  -> ProjectManagerSurface
```

两条入口共享：

* Product UI Host
* DGUI runtime
* renderer
* formal theme
* responsive layout
* widgets
* surface
* modal
* chrome

## Steps

* [ ] 写 normal mode只创建 real source测试。
* [ ] 写 preview mode只创建 mock source测试。
* [ ] 写 real source failure不fallback测试。
* [ ] 将 render branching改成 draw前data-source selection。
* [ ] mock state/scenarios移到app-owned preview目录。
* [ ] 两种mode都绘制同一surface。
* [ ] formal widgets完成后删除preview color projection。
* [ ] 删除preview-specific font/runtime helpers。
* [ ] 删除parallel preview renderer。
* [ ] engine targets删除fake arrays和fake paths。
* [ ] 执行全部approved visual matrix。
* [ ] Commit。

## Exit gate

* 一个PM surface renderer。
* 一棵PM component tree。
* 一个backend/frame path。
* mock state归app。
* real failure不fallback。
* engine target不含preview-specific state/style/runtime。
* approved visual result保留。

## Commit

```text id="94143y"
refactor(pm-ui): graduate preview into the single production tree
```

---

# Task R9: Remove Inspector, Hierarchy and Viewport Migration Residue

## Goal

删除 UI0 迁移留下的功能退化、双遍历、silent no-op 和 always-error compatibility overload。

## Files

**Modify**

* `engine/ui/editor_panels/inspector_panel.h`
* `engine/ui/editor_panels/inspector_panel.cpp`
* `engine/ui/editor_panels/hierarchy_panel.h`
* `engine/ui/editor_panels/hierarchy_panel.cpp`
* `engine/ui/editor_framework/viewport_panel.h`
* `engine/ui/editor_framework/viewport_panel.cpp`
* panel tests
* affected call sites

## Inspector

* component traversal只执行一次
* 只为真实存在component绘制heading
* 恢复entity title/name/no-components
* writable enum使用正式DGUI select/combo
* read-only enum使用formatted text
* edit action保留transaction/undo
* property使用stable ID

## Hierarchy

* 删除no-op `Draw(EditContext&)`
* 所有caller迁移到唯一真实contract
* 不保留compatibility wrapper

## Viewport

* 删除always-error legacy overload
* 只保留一个正式texture/image result API
* image、overlay、gizmo使用同一rect
* invalid handle是error
* unavailable texture是显式state

## Steps

* [ ] 写 writable enum edit/undo test。
* [ ] 写 no-components state test。
* [ ] 写 hierarchy real draw/select test。
* [ ] 写 viewport shared rect test。
* [ ] 删除 Inspector double traversal。
* [ ] 恢复 Inspector entity information。
* [ ] 实现 enum edit。
* [ ] 删除 Hierarchy no-op overload。
* [ ] 删除 Viewport always-error overload。
* [ ] 迁移所有 call sites。
* [ ] 搜索并确认旧 symbols消失。
* [ ] 运行 panel tests。
* [ ] Commit。

## Exit gate

* 没有 public API故意no-op或always-error。
* Inspector功能恢复。
* panel tests使用真实DGUI frame harness。
* compatibility symbols已删除。

## Commit

```text id="kh8omz"
fix(editor): remove UI migration stubs and restore panels
```

---

# Task R10: CMake, Public Consumer Contracts, Precise Checkers, GPU Gates, ArchMap and Documentation

## Goal

把本轮修正转化为长期机器约束，锁定 CMake public usage requirement，使用真实 GPU/D3D12 commands，并在真实验收后更新事实文档。

## Files

**Create**

* `tests/compile/ui_public_consumers/editor_widgets_public_consumer.cpp`
* `tests/compile/ui_public_consumers/editor_surfaces_public_consumer.cpp`
* `tests/compile/ui_public_consumers/editor_framework_public_consumer.cpp`
* `tests/compile/ui_public_consumers/CMakeLists.txt`

**Modify**

* `tests/CMakeLists.txt`
* `engine/ui/dgui/CMakeLists.txt`
* `engine/ui/editor_widgets/CMakeLists.txt`
* `engine/ui/editor_surfaces/CMakeLists.txt`
* `engine/ui/editor_framework/CMakeLists.txt`
* `engine/ui/editor_panels/CMakeLists.txt`
* `editor-app/app/CMakeLists.txt`
* `tools/check_ui_architecture_boundaries.py`
* `tools/check_include_boundaries.py`
* `tools/tests/test_check_ui_architecture_boundaries.py`
* relevant docs and generated architecture outputs

## CMake usage requirements

规则：

* public header暴露DGUI type的target必须PUBLIC link `duct_dgui`。
* public header暴露theme/runtime type的target必须PUBLIC link对应target。
* native ImGui dependency保持PRIVATE。
* consumer compile 不是唯一证明：`tests/compile/ui_public_consumers/CMakeLists.txt` 必须在 configure 期直接断言每个被测 target 的 `INTERFACE_LINK_LIBRARIES` 含有字面 `duct_dgui`，而不是 `$<LINK_ONLY:duct_dgui>`。
* PM mock source不编入engine target。
* 删除文件和target后没有CMake residue。

当前典型错误必须被 consumer test覆盖：

```text id="qs7j3p"
duct_editor_widgets public header
  -> includes DGUI type
  -> therefore duct_dgui must be PUBLIC
```

## Public consumer compile targets

### Editor Widgets

```cpp id="objr8e"
#include "engine/ui/editor_widgets/duct_button.h"

int main() {
    duct::editor_widgets::DuctButtonDesc desc{};
    (void)desc;
    return 0;
}
```

CMake：

```cmake id="8lg40f"
add_executable(
    duct_test_editor_widgets_public_consumer
    editor_widgets_public_consumer.cpp
)

target_link_libraries(
    duct_test_editor_widgets_public_consumer
    PRIVATE duct_editor_widgets
)

add_test(
    NAME duct_test_editor_widgets_public_consumer
    COMMAND duct_test_editor_widgets_public_consumer
)

set_tests_properties(
    duct_test_editor_widgets_public_consumer
    PROPERTIES LABELS "unit;build-contract"
)
```

不得直接 link：

* `duct_dgui`
* `duct_ui_theme`
* `duct_ui_runtime`

consumer只能link被测试target。

### Editor Surfaces

建立等价consumer，只link：

```text id="pa23md"
duct_editor_surfaces
```

### Editor Framework

建立等价consumer，只link：

```text id="hi4chj"
duct_editor_framework
```

consumer targets必须参与默认all build。

### Configure-time PUBLIC usage assertion

consumer target 的 build/link 只能证明最终 link line 可解析，不能证明静态库没有把 private dependency 以 `LINK_ONLY` 偶然透传。故 `tests/compile/ui_public_consumers/CMakeLists.txt` 必须在 configure 期包含以下断言：

```cmake id="ui-pubdep-assert"
function(duct_require_direct_public_dependency target dependency)
    get_target_property(_interface_links ${target} INTERFACE_LINK_LIBRARIES)
    if(NOT _interface_links)
        message(FATAL_ERROR
            "${target} has no INTERFACE_LINK_LIBRARIES; public headers require ${dependency}")
    endif()

    list(FIND _interface_links "${dependency}" _dependency_index)
    if(_dependency_index EQUAL -1)
        message(FATAL_ERROR
            "${target} must publish ${dependency} as a direct PUBLIC usage requirement; "
            "PRIVATE/LINK_ONLY propagation is not accepted")
    endif()
endfunction()

duct_require_direct_public_dependency(duct_editor_widgets duct_dgui)
duct_require_direct_public_dependency(duct_editor_surfaces duct_dgui)
duct_require_direct_public_dependency(duct_editor_framework duct_dgui)
```

该断言必须在三个 consumer target 被创建前执行；consumer source 仍必须只 link 被测 target，并 include 一个公开暴露 DGUI type 的 header。任何 target 使用 interface wrapper 替代上述直接 `duct_dgui` requirement，必须先更新本计划的 CMake contract，不能悄然放宽测试。

## Checker scope

只校验可稳定词法证明的事实：

1. allowed private directories之外禁止native ImGui/ImGuizmo include/call。
2. DGUI之外禁止raw `ImGuiID`和native docking API。
3. DGUI native bridge只能由允许的DGUI private implementation include。
4. engine source禁止app-owned PM mock provider。
5. preview renderer symbol 只允许出现在专用 `ProjectManagerVisualPreviewRoute` 和受保护 visual 文件；normal/其他 production 文件出现即失败。
6. R9删除的legacy symbol禁止重新引入。
7. backend/DGUI private implementation之外禁止native font atlas access。
8. Editor/PM render path禁止出现 `ImGuiBackend` member或直接 `ProcessEvent/Render`调用。
9. production render path禁止保存 `UiBackendFinalizedFrameToken`。
10. `RequestUnregister` API禁止接受frame serial参数。

默认 exclusions：

* `extern/`
* archived docs
* generated files中明确允许部分
* checker rejection fixtures
* labs，除非具体boundary适用于labs

不得加入：

> every descriptor textually contains stableId

这种宽泛规则。Identity由类型和tests保证。

## Windows CPU/tooling commands

优先 Ninja fast path：

```powershell id="qfj4t5"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --preset debug-msvc-vcpkg-ninja

.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --build `
    --preset debug-msvc-vcpkg-ninja

.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 ctest `
    --preset debug-msvc-ninja-no-benchmark `
    --output-on-failure
```

Ninja失败或实际无输出stall后使用NMake：

```powershell id="wgdjj3"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --preset debug-vcpkg-nmake

.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --build `
    --preset debug-vcpkg-nmake

.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 ctest `
    --preset debug-nmake-no-benchmark `
    --output-on-failure
```

Python：

```powershell id="v70hhk"
python -m pytest tools\tests tools\build_test\tests -q
```

Public consumer gate：

先重新运行上方 configure 命令；该 configure 必须执行 `ui-pubdep-assert`，缺失 direct PUBLIC dependency 时配置即失败。随后再运行以下 build/CTest gate：

```powershell id="0mse25"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --build `
    --preset debug-msvc-vcpkg-ninja `
    --target `
      duct_test_editor_widgets_public_consumer `
      duct_test_editor_surfaces_public_consumer `
      duct_test_editor_framework_public_consumer

.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 ctest `
    --preset debug-msvc-ninja-no-benchmark `
    --output-on-failure `
    -L build-contract
```

## GPU and D3D12 commands

Configure：

```powershell id="l6u8kx"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --preset debug-vcpkg-gpu
```

Build：

```powershell id="vi5l5d"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --build `
    --preset debug-vcpkg-gpu
```

All GPU tests：

```powershell id="m0adh8"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 ctest `
    --preset debug-gpu `
    --output-on-failure
```

UI/D3D12 targeted tests：

```powershell id="e86ksj"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 ctest `
    --preset debug-gpu `
    --output-on-failure `
    -R "duct_test_imgui_backend_gpu|duct_test_editor_ui_generation|duct_test_editor_ui_dpi|duct_test_d3d12_"
```

Clang-cl GPU sensitivity：

```powershell id="4wjvrx"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --preset debug-clangcl-vcpkg-gpu

.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --build `
    --preset debug-clangcl-vcpkg-gpu

.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 ctest `
    --preset debug-clangcl-gpu `
    --output-on-failure
```

Strict GPU manifest gate：

```powershell id="j3swoo"
.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --preset debug-vcpkg-gpu-assets

.\tools\run_with_watchdog.ps1 -- `
  .\tools\with_msvc_env.ps1 cmake `
    --build `
    --preset debug-vcpkg-gpu

python tools\ci\run_gpu_rendering_gate.py `
  --preset debug-gpu `
  --manifest tools\ci\rendering_gpu_gate_manifest.json `
  --strict-no-skips
```

新增 UI generation/DPI/texture retirement GPU targets必须加入：

```text id="mjpbe8"
tools/ci/rendering_gpu_gate_manifest.json
```

禁止只在本地手动运行而不进入 strict manifest。

## Architecture commands

```powershell id="90acfz"
python tools\check_include_boundaries.py
python tools\check_ui_architecture_boundaries.py
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
pytest tools/archmap/tests
git diff --check
```

## Linux and sanitizer

```powershell id="i9tjwy"
.\tools\run_wsl_linux_verification.ps1 -Compiler both

.\tools\run_wsl_linux_verification.ps1 `
  -Compiler clang `
  -Sanitizer asan-ubsan

.\tools\run_wsl_linux_verification.ps1 `
  -Compiler clang `
  -Sanitizer tsan
```

## Documentation

全部门禁通过后才更新：

* `docs/plans/batch-ui0-editor-ui-foundation-reconstruction-spec.md`
* `docs/plans/batch-pm3-project-manager-ui-cutover-spec.md`（原 PM2 已归档，由 PM3 取代）
* `docs/architecture/CODEBASE_REALITY.md`
* relevant editor UI architecture module docs
* generated `MAP.md`
* generated `architecture.json`
* generated module registry

文档必须准确描述：

* single Product UI Host
* Host完整backend operation ownership
* finalized token ownership
* explicit discard path
* RenderFrameLifecycle drain
* Policy A generation rebuild
* real draw serial texture usage
* retirement subscriber reclamation
* dock ownership
* `EditorDockSlot -> DguiDockPlacement` mapping
* `EditorLayoutSnapshot`
* panel open state
* stable identity
* existing popup/modal contract
* single PM component tree
* `DguiVirtualList` reuse
* preview colors from formal theme
* explicit app-owned mock source
* PM2剩余真实产品范围

## Manual acceptance matrix

### Workbench

* first frame
* finalized frame build failure/discard recovery
* restored/maximized
* minimize/maximize/restore/close
* caption drag
* resize borders
* Windows Snap Layout
* 100%/150% DPI
* repeated DPI rebuild
* interactive resize
* resize quiescent commit
* viewport hover
* RMB fly-camera
* gizmo
* panel close/reopen
* dock drag/save/reload/reset
* layout restore after DPI rebuild
* dirty-close modal
* restart placement/layout restore

### Project Manager

* normal real source
* explicit preview mock source
* duplicate project names
* favorite
* real double-click
* modal failure retention
* empty
* filtered-empty
* index-error
* missing
* corrupt
* 500 project rows
* Wide
* Compact
* Narrow
* 1360×980
* 100% DPI
* 150% DPI
* restored/maximized chrome
* approved visual matrix

### GPU

* two or more frames in flight
* explicit lifecycle drain
* out-of-order retirement rejection/frontier preservation
* repeated DPI rebuild
* render failure after finalize
* texture real-use serial
* logical unregister
* retirement callback
* unregister after its last-use frame has already retired
* physical collect
* slot reuse
* resize snapshot replacement
* shutdown while frames are in flight
* shutdown while rebuild pending
* Vulkan validation
* D3D12 debug layer
* strict-no-skips manifest

## Final exit checklist

* [ ] Editor first frame works。
* [ ] Editor and PM share Product UI Host。
* [ ] Host owns backend event/finalize/render/discard/resize/shutdown。
* [ ] Render paths do not own backend。
* [ ] Render paths do not own finalized token。
* [ ] finalized frame always renders or explicitly discards。
* [ ] render lifecycle has explicit drain。
* [ ] Policy A is the only generation policy。
* [ ] DPI rebuild obeys drain-before-destroy。
* [ ] shutdown obeys drain-before-destroy。
* [ ] reset happens before new generation initialization。
* [ ] layout snapshot restores across generation。
* [ ] resize old texture survives until quiescent commit。
* [ ] font handles are generational。
* [ ] texture last-use comes from real draw resolve。
* [ ] RequestUnregister accepts no external serial。
* [ ] texture logical invalidation is immediate。
* [ ] texture physical release follows retirement callback。
* [ ] lifecycle retirement frontier 覆盖已退休后才 unregister 的资源回收。
* [ ] texture slots are reusable。
* [ ] interactive product controls use stable identity。
* [ ] custom chrome works。
* [ ] Windows Snap Layout works。
* [ ] viewport navigation works。
* [ ] existing popup/modal contract is production-complete。
* [ ] PM failure keeps modal open。
* [ ] dock layout round-trips。
* [ ] panel open state round-trips。
* [ ] PM uses existing DguiVirtualList。
* [ ] PM normal/preview routes 均通过同一 Product UI Host/DGUI native boundary，且 preview 视觉真值保持冻结。
* [ ] preview mock data is app-owned。
* [ ] preview-specific projection and renderer 保持受保护、冻结并继续由 dedicated preview route 持有；未经用户单独批准不得迁移、删除或重绘。
* [ ] Inspector/Hierarchy/Viewport migration stubs are removed。
* [ ] CMake usage requirements are correct。
* [ ] CMake configure-time assertion 证明三个 target 将 `duct_dgui` 作为 direct PUBLIC usage requirement 发布，而非 `LINK_ONLY` 透传。
* [ ] downstream consumer targets compile without manual transitive links。
* [ ] checker is precise and non-noisy。
* [ ] ArchMap commands pass。
* [ ] Windows tests pass。
* [ ] Linux tests pass。
* [ ] sanitizer tests pass。
* [ ] Vulkan validation passes。
* [ ] D3D12 debug layer passes。
* [ ] strict GPU manifest passes without skips。
* [ ] visual matrix is accepted。
* [ ] `CODEBASE_REALITY.md` matches implementation。
* [ ] UI0 may be marked complete。
* [ ] PM2 may continue。

---

# 5. Execution Order

```text id="oaqav1"
R1
  -> R2A
  -> R3
  -> R4A
  -> R4B
  -> R5
  -> R6
  -> R9
  -> R10
```

## Non-mergeable production-safety group

```text id="2j56uv"
R1 + R3 + R4A + R4B
```

这四个任务允许独立 commits 和独立 review，但不得只合入其中一部分。

## Foundation blockers

* R1
* R2A
* R3
* R4A
* R4B
* R5
* R6

## Project Manager visual oracle protection

* 专用 `ProjectManagerVisualPreviewRoute`
* visual scenario/capture/exact-RGBA matrix
* 不执行 former R7/R8 graduation

## Cleanup and permanent gates

* R9
* R10

---

# 6. Review Checkpoints

## Checkpoint A — R1

检查：

* first-frame real path
* complete Host ownership
* event routing
* finalize/render/discard
* no backend in render paths
* no finalized token in render paths
* FrameGraph failure recovery

## Checkpoint B — R2A

检查：

* stable ID
* typed interaction
* duplicate labels
* real double-click
* font generation
* no premature texture release

## Checkpoint C — R3

检查：

* no reverse dependency
* `DguiDockPlacement`
* opaque dock handle
* real save/load/reset
* panel open state
* layout snapshot capture/restore

## Checkpoint D — R4A

检查：

* Policy A only
* lifecycle drain
* retirement frontier ordering and subscriber visibility
* reset-before-initialize
* DPI rebuild
* shutdown
* resize quiescent commit
* no immediate old texture destruction

## Checkpoint E — R4B

检查：

* serial propagation
* real draw usage fact source
* no external serial in unregister
* finalized-frame race
* retirement subscriber
* retired-before-unregister immediate reclamation
* free-list reuse

## Checkpoint F — R5/R6

检查：

* root shell
* chrome click ownership
* Snap Layout
* viewport input
* existing popup/modal extension
* no-stack modal conflict policy
* real PM action owner
* failure retention

## Checkpoint G — Protected Project Manager visual oracle

检查：

* Preview 专用 route 与 normal route 严格二选一
* visual state 不冒充 production data source
* approved renderer 与自绘 chrome 未修改
* 100%/150% DPI、restored/maximized、dropdown/scrollbar/modal/chrome 矩阵逐像素一致
* 无 baseline 自动更新、无容差、无 normal fallback

## Checkpoint H — R9/R10

检查：

* legacy stub deletion
* CMake usage requirements
* configure-time direct PUBLIC dependency assertion
* downstream consumer compile
* precise checker
* real GPU commands
* strict manifest
* correct ArchMap commands
* docs truthfulness

---

# 7. Review Issue Coverage Matrix

| Review finding                               | Remediation task |
| -------------------------------------------- | ---------------- |
| Editor first-frame initialization failure    | R1               |
| Editor/PM backend bootstrap duplication      | R1               |
| Render paths directly own backend            | R1               |
| Render paths directly process events         | R1               |
| Render paths directly render finalized UI    | R1               |
| Finalized token has no Host owner            | R1               |
| No explicit finalized-frame discard          | R1               |
| Label-as-ID and row collisions               | R2A              |
| Hardcoded/ignored action identity            | R2A              |
| Double-click not from real item path         | R2A              |
| Font atlas index used as handle              | R2A              |
| DGUI reverse dependency risk                 | R3               |
| Raw dock ID leakage                          | R3               |
| Metadata-only layout                         | R3               |
| Missing panel open state                     | R3               |
| Missing layout snapshot                      | R3               |
| DPI rebuild destroys old generation unsafely | R4A              |
| Shutdown does not drain frames               | R4A              |
| Two retirement policies left open            | R4A              |
| Out-of-order retirement can publish a false frontier | R4A       |
| Reset/initialize order reversed              | R4A              |
| Resize controller resource ownership unclear | R4A              |
| Resize old texture destroyed too early       | R4A              |
| Texture last-use supplied by caller          | R4B              |
| No actual draw serial tracking               | R4B              |
| No texture unregister/reuse                  | R4B              |
| Unregister after retirement callback leaks slot | R4A/R4B       |
| Custom chrome buttons never activate         | R5               |
| Platform button regions mapped as Client     | R5               |
| Viewport hover/fly-camera regression         | R5               |
| Fake Card modal                              | R6               |
| Duplicate modal abstraction risk             | R6               |
| Nested/repeated modal policy undefined       | R6               |
| PM failure closes modal                      | R6               |
| Protected PM preview route boundary          | Visual oracle gate |
| Preview visual regression                    | Exact RGBA matrix |
| PM graduation / single-tree migration        | Deferred next phase |
| Preview state entering production IO         | Visual preview route |
| Inspector/Hierarchy/Viewport migration stubs | R9               |
| CMake PRIVATE/PUBLIC mismatch                | R10              |
| No downstream consumer compile test          | R10              |
| Consumer passes through LINK_ONLY dependency | R10              |
| Checker too broad                            | R10              |
| ArchMap command invalid                      | R10              |
| Missing real GPU/D3D12 commands              | R10              |
| Docs overclaim completion                    | R10              |

---

# 8. Explicitly Rejected Shortcuts

以下实现必须 review reject：

* 在 Workbench 增加一次性 lazy init 掩盖首帧顺序。
* Product UI Host 只保存 backend pointer，但 render path 继续调用 backend。
* render path 继续持有 finalized token。
* FrameGraph build failure后让 finalized token遗留。
* 用永久 `device idle` 解决 DPI rebuild。
* 保留 Policy A/Policy B 两种实现让执行者选择。
* 用 waiter Reset代替 lifecycle drain。
* 让 DGUI include editor framework。
* 在 retirement owner建立前释放 texture descriptor。
* 由 texture caller传 last-use serial。
* 在非实际 draw resolve处猜测 texture usage。
* 用 UI backend frame serial冒充 render lifecycle serial。
* 在 finalized token pending时 unregister texture。
* 用一个 enum混合Host、UI frame、render frame和generation状态。
* 新建第二个 modal public abstraction。
* visible label、row index或随机后缀作为identity。
* 多行复用固定action ID。
* 普通Card冒充modal。
* operation失败后关闭modal。
* layout manager只保存metadata。
* raw dock ID包进另一个整数typedef。
* DPI rebuild重新从磁盘加载layout代替in-memory snapshot。
* font atlas index继续作为最终opaque handle。
* interactive resize commit立即销毁old texture。
* 调大texture budget代替reclamation。
* real source failure fallback到mock。
* 复制preview形成另一个巨型renderer。
* 声称preview是独立色板。
* 为PM新增第二套virtual list/clipper。
* 使用宽泛checker代替类型和测试。
* 只构建主target而不编译public consumer。
* 依赖 static library 的 `LINK_ONLY` 透传或根 include directory 让 consumer 编译通过，却继续把 `duct_dgui` 保持为 PRIVATE。
* GPU测试skip仍报告通过。
* 删除失败测试保持CI绿色。
* 未完成真实门禁就更新文档为complete。

---

# 9. Allowed Completion Statement

全部门禁通过后，只允许作出以下完成声明：

> Duct Engine editor UI foundation now has a single Product UI Host with complete ownership of backend event processing, UI frame finalization, rendering, explicit finalized-frame discard, resize integration, and shutdown. Render-frame retirement and exact no-GPU-work cancellation are separate contracts; DPI rebuild, resize snapshot replacement, shutdown, cancellation, and texture reclamation do not free resources still referenced by GPU work. Project Manager normal and protected visual-preview composition routes share the same Product UI Host and DGUI native boundary. The approved preview renderer, fonts, layout, dialogs, interactions, and custom chrome remain unchanged; graduation and single-tree migration are explicitly deferred. Completion requires CPU/GPU/checker gates plus user-approved exact-RGBA visual matrix evidence, without tolerance or automatic baseline updates.
