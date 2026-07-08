# Duct Engine — 代码库现状全景（CODEBASE_REALITY）

> 生成日期：2026-07-08（per-module LOC 经磁盘重新枚举校准：engine 总计 94,523 LOC / 674 个 `.h/.cpp` 文件；分层全景图与逐模块定性均已更新为当前真实数据）
> **本文件直接从代码、CMake 目标、文件系统枚举得出，不从设计文档推断。**
> 目的：让维护者和 agent 一眼看清"现在到底有什么、什么是真的、什么仍只是设计"。
> 与 `MAP.md`（给 AI 的依赖图）不同，本文件是人读的当前事实快照。

---

## 一句话总结

当前 `engine/` 已有 **94,523 LOC / 674 个 engine `.h/.cpp` 文件**，`engine/` 下有 **42 个真实
静态库 target**（含 E6 新增的 `duct_imgui_theme`、`duct_editor_documents`、`duct_editor_tools`、
`duct_editor_project`，E7 新增的 `duct_ui_runtime` 与 `duct_dgui`、`duct_editor_surfaces`，`engine/tools/` 下的 `duct_editor_project` 与 `duct_ui_authoring`，以及
RF-05~RF-11 新增/硬化的 `duct_render_core`、`duct_render_runtime`、`duct_render_pipeline_forward`、
`duct_render_pipeline_forward_runtime_provider`、`duct_render_overlays`、`duct_render_transient_runtime`、`duct_render_residency`、`duct_render_assets`、
`duct_gpu_runtime`、`duct_shader_system`；`duct_gpu_bridge` 已被 `duct_gpu_runtime` +
`duct_render_residency` 替代移除）。再加上
`duct_editor_app`、3 个工具静态库和 3 个默认可执行入口（另有 opt-in `dgui_lab` / `ui_workbench_lab` / `rendering_lab` / `native_chrome_lab`），项目已经从"只会渲染场景"推进到：场景渲染、资源/序列化、ECS Scheduler、
JobSystem、编辑器 Viewport/Hierarchy/可写 Inspector + 项目默认场景 Save、SimulationDomain、
Project manifest seam、networking N0+N1 地基以及 N2 replication pilot，
**加上 E6 新增并在 E8 收口命名的 Editor Platform Foundation（主题系统、EditorWorkbench composition
root + Document/Command/Viewport/Chrome/Settings sub-owners、panel/menu/command registry、
Layout Manager、ProjectSession + SceneDocument、InputSystem、ViewportNavigationTool、
analytic grid overlay、gizmo matrix helpers + transform tools + SetTransformCommand）**，
**DGUI Foundation（真实字体、raster icon runtime、Duct-owned style/layout/draw/effects/widgets、
visual budget、texture policy、opt-in `dgui_lab` DGUI QA gallery）**，以及
**RF-05~RF-11 渲染基础闭环（Forward pipeline / render_runtime / render_core / render_transient_runtime / render_residency / render_assets / gpu_runtime / shader_system / frame-graph industrialized planning/physicalization / VMA+D3D12MA allocator foundation / D3D12 resource-copy-draw-Forward product path）**，都是真实代码。

仍然要警惕的认知陷阱：大量高层 feature 文档仍是 planned 设计稿。physics、runtime UI、
scripting、audio、runtime save system、terrain、PCG、blueprint 等仍没有 runtime 实现；不要从散文设计推断为
已实现契约。E6 内部也有若干 partial / deferred 项（见"E6 部分/推迟项"小节）。

---

## 图例

| 标记 | 含义 |
|------|------|
| 🟢 真实 | 有真实实现，能构建/测试，是当前主力代码 |
| 🟡 v0 | 能用但有明确的有意简化，不是 bug |
| 🔵 地基切片 | 只落地底层 contract / codec / UI seam，完整功能未实现 |
| 🔴 planned | 文档有设计，当前没有 runtime 实现 |

---

## 第一部分：分层全景图（当前代码）

从下往上读。括号内 LOC 只统计对应 `engine/` 源码目录。

```text
L12 应用/基础设施
     🟢 application(2373, RF-02 瘦身+close seam)  🟡 editor-app(入口+EditorRenderPath+EditorWorkbench, app 侧 7385)
     🔵 networking(444)       🟡 replication(1452)
     🟢 tools: asset_importer / asset_database / asset_manifest_io
     🔵 editor-project(840)   🔴 localization    🔴 debugging

L11 编辑器
     🔵 editor-panels(455)   🔵 editor-tools(480, E6 新增)
     🔴 sequencer

L10 编辑器框架
     🔵 editor-framework(5120, E6 显著扩展)
     🔵 editor-documents(737, E6 新增)
     🔴 blueprint             🔴 material-editor

L9  UI 工具
     🔵 editor-ui(417)   🔵 ui-runtime(770, E7 UI runtime owner)
     🔴 runtime-ui            （注意：editor ImGui backend 已有，runtime product UI 仍未实现）

L8  控件/ImGui 封装
     🔵 editor-widgets(2383, 产品 widget API + DGUI composition + gizmo adapter)
     🔵 editor-surfaces(941, 共享无状态 editor surface drawing)
     🔵 dgui(2154, Duct visual foundation + effects gate)
     🔴 scripting

L7  世界系统 / ImGui 后端
     🔵 imgui-backend(2668)   🟢 imgui-theme(550)
     🔴 ai-navigation         🔴 terrain    🔴 ocean    🔴 pcg
     🔴 weather               🔴 audio

L6  游戏性系统
     🟡 camera(266)           🔴 physics    🔴 animation    🔴 save

L5  场景/渲染
     🟢 scene(2060)  🟢 scene-renderer(1434, RF-10 瘦身)  🟢 render-core(1525, RF-10/E8)
     🟢 render-runtime(547, RF-05+E8 overlays)  🟢 render-transient-runtime(1265, RF-11.2 新增)
     🟢 pipelines(3928, RF-11 硬化)  🟢 render-overlays(603, E8 analytic grid)  🔴 vfx

L4  资源/后处理
     🟢 resource(4749, RF-06 mesh+material finalize)  🟡 post-processing(578)
     🟡 gpu-upload(318)       🟢 render-assets(155, RF-10 新增)
     🟢 render-residency(1778, RF-10 新增)

L3  ECS/序列化
     🟡 ecs(1363)             🟢 serialization(2186)

L2 渲染 RHI
     🟢 rhi(2645)             🟢 rhi-dispatch(98)      🟢 vulkan backend(10678, VMA-backed)
     🔵 d3d12 backend RF-11 resource/draw slice(9299, D3D12MA-backed)
     🟡 gpu-runtime(3111, RF-10 closure)  🟢 shader-system(1245, RF-08)
     🔵 frame-graph(3345, RF-09/RF-11.2 industrialized planning)

L1 核心地基
     🟢 core(13976)           🟡 jobs(1124)

L0 平台
     🟢 platform(2705)
```

**直观结论**：底层和中层已经有大量真实承重代码；高层玩法/工具链仍多为 planned。下一批计划如
果依赖 planned 模块，必须先补正规 foundation 或拆 batch。

---

## 第二部分：真实 engine 模块逐个定性

| 模块 | 状态 | LOC | 测试入口 | 它真正做了什么 | 已知简化 / 需要改 |
|------|------|----:|----------|----------------|-------------------|
| **core** | 🟢 | 13976 | `unit/core` + `unit/math` + benchmarks | 数学库、Result/error、日志、VFS、CVar、`.ductproj` Project manifest parser、内存分配/泄漏报告、稳定身份、反射 metadata、时间 primitive | fixed-step primitive 已有；`SimulationStep` 单例已落地；ProjectId/Project parser 是最小 seam，不含 project manager/template UI |
| **rendering/vulkan** | 🟢 | 10678 | `unit/rendering_vulkan` + GPU tests | Vulkan 1.3 backend、swapchain、command list、Texture2D/TextureCube、Sync2、backend-private VMA-backed GPU allocator boundary、backing/placed buffer/texture seam；RF-11.2 prep 已拆出 backend-private `VulkanFrameExecutor`、`VulkanResourceManager`、`VulkanDescriptorBinder`、`VulkanPipelineManager` 和 `VulkanCopyService`，`VulkanDevice` 保留 RHIDevice adapter/composition root；resource manager 通过真实 Vulkan buffer/image memory requirements 暴露 placed-resource preflight query，并被 FrameGraph transient physicalization planner 消费；暴露 backend-neutral 具名 Vulkan 工厂、adapter 枚举和 adapter/window presentation 查询 | descriptor pools 有上限增长和预算诊断；VMA budget sampling 依赖 `VK_EXT_memory_budget`，缺失时显式 unsupported diagnostic；上传仍多为同步 submit+wait；无 pipeline cache；Texture3D/array texture public path 仍未完整接通 |
| **resource** | 🟢 | 4749 | `unit/resource` | AssetRegistry、ResourceRegistry、ResourceRef/Handle、同步 ResourceLoadQueue、mesh/material/texture/environment 资源；`.ducttexture` CPU-side format 支持 RGBA8、RGBA16F、R16G16F；`.ductenv` 保存 RGBA16F cube/irradiance/prefilter payload；demo HDRI 可由 CPU IBL baker `tools/generate_ductenv_from_hdr.py` 生成并写出 provenance sidecar；RF-06 已 finalize mesh geometry resources 与 material system | 无热重载、无异步、无依赖卸载追踪；project-level environment import/cook UI 仍未实现 |
| **application** | 🟢 | 2373 | `unit/application` | Application ownership、outer game loop、EngineContext、product render frame driver、render path adapter 装配、事件路由、JobSystem ownership、GPU Runtime ownership、`ApplicationDesc::projectPath` / `engineResourceRoot`、项目 `/project` VFS mount、按 render-path requirement 挂载 `/engine` built-ins、scene-only built-in mode、给 render path 借用的窄 `IApplicationControl::RequestQuit()` 生命周期边界；`Quit` / `WindowClose` 先询问 `IRenderPath::OnCloseRequested()`，支持 proceed/defer/fail-open close seam；`ApplicationDesc::window.chromeMode` 把产品 window chrome policy 传给 platform window | fixed-step loop 通过 `SimulationDomain` 驱动真实 `VelocityIntegrator` simulation system；project mode 使用项目内 engine config；product frame sequence 由 `product_render_runtime::RenderOneFrame()` 拥有并绑定 `RenderFrameLifecycle` + RHI frame completion + render-runtime physicalization hook；legacy clear/triangle/textured_quad 已退出 production Application，保留为 labs/tests/backend smoke；服务 lifecycle 仍可继续硬化 |
| **serialization** | 🟢 | 2186 | `unit/serialization` | BinaryWriter/Reader format v2、CRC-32、schema validation、stable reflection names、enum metadata/property 支持 | 无 v1->v2 migration reader；新增 persisted 类型必须走 stable literal |
| **imgui-backend** | 🔵 | 2668 | `unit/imgui_backend` | 自写 Dear ImGui RHI backend、asset-backed `ImGuiFontRegistry`、font atlas、raster icon/effect texture PNG decode/upload/register、explicit UI texture budget、texture registry、platform input bridge | 只服务 editor v0；无 official SDL/Vulkan backend 依赖；runtime PNG decode 仅限 backend-private registered UI texture assets；Product/Cinematic 路径必须显式扩大 texture budget，不 silent growth |
| **ui-runtime** | 🔵 | 770 | `unit/ui_runtime` | E7 UI runtime owner：`EditorUiRuntime` 初始化 theme store、raster icon registry、UI texture policy 和 optional effect texture catalog；`Reset()` 清空 runtime-owned initialized/theme/icon/policy/effect state 以支持显式重初始化；`CreateDrawContext()` 未初始化返回 Err；`EditorIconRole` 与 role→UV mapping 由 `tools/ui_icon_atlas/build_editor_icon_atlas.py` 从 manifest 生成；`UiIconRegistry::ApplyAtlas(textureId, manifest)` 校验 manifest 缺失、重复 role、越界 rect、atlas index 等错误；缺 icon atlas / 越界 role 显式 Err；noise/shadow availability 从真实 effect texture descriptors 派生 | raster icon atlas v0 已接 editor/lab；effect texture catalog 只借用 backend packed texture id/size，不拥有 GPU 生命周期；当前 atlas 由 `resources/source/ui/icons/<class>/<role>_<size>.svg` + manifest 生成，provenance 记录 source hash 与 generated atlas hash |
| **scene-renderer** | 🟢 v1 | 1434 | `unit/rendering` + integration（含真实 glTF e2e） | ECS scene extraction、public `RenderItemBatch` / `VisibilitySet`、RenderMetrics frame counters、PBR light v0、RenderEnvironmentSystem、skybox pass、scene shader IBL set=2、CPU frustum culling；GPU mesh/texture/material/environment typed residency records 由 `duct_render_residency::RenderResidencyManager` 拥有，SceneRenderer 只借用该 owner 并消费 render-assets policy；旧 scene_renderer GPU cache owner/public path 已删除；null/missing material 是 hard resource error，只有 StandardPBR optional null texture slot 使用显式 texture fallback policy；`integration/rendering/test_gpu_real_model_e2e` 把下载的 `DamagedHelmet.glb` 经 importer→.ductmesh→GPU→RenderItemBatch→backend-local draw payload 全链跑通，并通过 offscreen texture readback 验证 skybox、BRDF/material IBL、prefilter roughness sweep 和 DamagedHelmet 环境输出 | 无 LOD、instancing、GPU culling、Scene-owned visibility state；skinning/deformer、particle、terrain、procedural contributors 只有 RF-04 稳定 output slots、未实现生产者；旧 draw-command public accessor 和迁移 metrics 已删除，RF-05 Forward pipeline 从 `RenderItemBatch` 生成 backend-local draw payload；project-level environment import/cook UI、材质/纹理导入 e2e 待补；RHI texture readback/golden 基础能力与 real-model environment golden 已落地（见 rhi 行），更复杂的 screenshot/image-diff regression、post-process golden 仍是后续 |
| **render-runtime** | 🟢 v0 | 547 | `unit/application` + rendering integration | `duct_render_runtime` 拥有 RF-05 product scene runtime composition：Application/Editor adapter 通过 `RenderRuntimeInstance` 进入 `RenderSetup` / `RenderFrameLifecycle` / runtime provider registry / `RenderPipelineInstance` 路径；runtime public header/target 不暴露或硬链 Forward concrete 类型，Application/Editor 显式注册内置 Forward provider adapter 并选择 `kForwardRenderPipelineId`；Forward pipeline 负责 scene PBR、sky/IBL、tonemap、viewport/swapchain output；Forward shader bytecode/layout 已经经由 RF-08 ShaderLibrary / ShaderPackage / reflection-owned layout contract，runtime 以 required create-only borrow 接收 loaded ShaderLibrary/service，而不是裸 shaderDir 或 nullable service 指针；E8 overlay seam 通过 `RenderOverlaySetDesc` 进入 pipeline，每个 pass 带 stable id、显式 phase、scene-depth read / scene-color write requirement 和非空 pass，Forward 拒绝重复 id、未知 phase、未保留 scene depth 的 depth-reading overlay 或 null pass，overlay set 支持 whole-set replace/clear 并在测试中覆盖 clear 后不再 build、reconfigure 后只 build 新 set；RF-11.2 neutral controls 已转发 `BindFrameLifecycle` / `PhysicalizeFrameGraph` / `SubmitPhysicalizedFrame` / `AbortPhysicalizedFrame`，但 pool 仍由 concrete pipeline 拥有；产品默认不 bootstrap sample scene，缺 active environment 按 `RequireActiveEnvironment` 显式失败，editor/test 可显式 `AllowNoEnvironment` | 当前 Forward pipeline 内部仍有 `TraditionalGeometryBackend` 桥接固定 vertex/indexed draw path，是 RF-10+ 删除/拆分 gate，不是公共 renderer API；D3D12 Forward product path 已消费同一 RenderRuntime/Forward/FrameGraph/RHI contract，不能 fallback 到 Vulkan 或 clear-only；更完整的 screenshot/image-diff golden、bindless/material import e2e、driver pipeline cache blob 和 prewarm 仍是后续 |
| **render-core** | 🟢 RF-10/E8 | 1512 | `unit/rendering` | `duct_render_core` 拥有 render runtime 公共 contract：`RenderSetup` / `RenderFrameLifecycle` / `FrameContext` / `RenderOutputSurface` / `RenderRuntimeContract` / `RenderCapabilities` / `RenderRegistry` / `RenderPipeline` / `RenderIds` / `RenderDiagnostics` / `RenderOverlayFrameContext` / `RenderOverlayPass`；product frame sequence 通过 `RenderFrameLifecycle` 绑定 RHI frame completion，pass 通过 `FrameContext` 拿到 per-frame serial、backing resource 和 transition policy；runtime provider registry 以 `RenderPipelineInstance` 为稳定契约，不暴露 Forward concrete 类型 | 当前 `RenderPipeline` concrete 实现只有 Forward；`RenderCapabilities` 是 capability 描述 seam，真实 capability gating 仍由各 backend/pipeline 自己持有 |
| **render-transient-runtime** | 🟢 RF-11.2 新增 | 1265 | `unit/rendering` | `duct_render_transient_runtime` 拥有 FrameGraph transient physicalization runtime：transactional `Physicalize()`、per-frame-slot `TransientResourcePool` 状态机、GPU Runtime transient ledger sink、submit/abort/retirement 绑定；pool 命中仍发 aliasing barrier，rollback 不销毁复用资源，reuse key 包含完整 placed-resource signature | 当前只覆盖 transient texture/buffer placed-resource physicalization；native AS/scratch backing、packed transient budget/suballocation、async queue ownership 和 product debug UI 仍是后续 |
| **pipelines (forward)** | 🟢 RF-11/E8 | 3928 | `unit/rendering` + integration | `duct_render_pipeline_forward` + `duct_render_pipeline_forward_runtime_provider`：Forward pipeline 从 `RenderItemBatch` / `VisibilitySet` 生成 backend-local draw payload，负责 scene PBR、sky/IBL、tonemap、viewport/swapchain output；StandardPBR opaque、alpha-mask、alpha-blend 进入显式 draw queues，alpha-blend far-to-near 排序后通过独立 `scene_transparent` pass 读取只读 depth 并写回 scene color；E8 overlay pass seam 通过 typed overlay set 在 `SceneColorBeforeTonemap` phase 读取 scene depth / scene color 并写回 scene color，depth read、color write、id uniqueness、whole-set replace/clear 和 phase support 都是配置验证/测试覆盖的一部分；RF-11.2 后 `ForwardRenderPipelineInstance` 拥有 `TransientResourcePool` 和 GPU Runtime ledger sink，并通过 render-runtime neutral controls 完成 Compile→Physicalize→Execute→Submit/Abort；`forward_runtime_provider.cpp` 是 runtime provider adapter，由 Application/Editor 显式注册并选择 `kForwardRenderPipelineId`；shader bytecode/layout 经 RF-08 ShaderLibrary required-borrow 接入；`duct_test_forward_transparency` 通过 RenderRuntimeInstance→Forward→FrameGraph→RHI 产品路径验证透明排序、depth read 和 ViewportColor readback；`duct_test_d3d12_forward_pipeline` / `duct_test_d3d12_real_model_e2e` 覆盖 D3D12 Forward product path 和真实模型路径 | `traditional_geometry_backend.cpp` 96KB 仍桥接固定 vertex/indexed draw path，是 RF-10+ 删除/拆分 gate，不是公共 renderer API；skin/deformer、particle、terrain 等非 geometry contributors 只有 RF-04 output slots、未实现；更完整的 screenshot/image-diff/perf gates 仍是后续 |
| **render-overlays** | 🟢 E8 | 603 | `unit/rendering` | `duct_render_overlays` 提供产品 overlay pass 实现；当前包含 `AnalyticGridOverlayPass`，从 shader package 解析 SPIR-V/DXIL artifact，按 backend 格式校验 bytecode，通过 push constants 传递 camera/grid/theme 配置，在 frame graph 中声明 scene color load/store 与 scene depth read，按 scene color/depth format lazy 创建 pipeline；config validation 拒绝非 finite color、非法 spacing/major interval/opacity | 当前只有 analytic editor grid；还没有 screenshot/image-diff golden、更多 viewport overlay 类型或 runtime authoring UI |
| **scene** | 🟢 | 2060 | `unit/scene` | SceneWorld、Transform/Hierarchy/Name/Tag/EnvironmentComponent、Scene Serializer v5、SceneEntityId 双向 remap、Velocity/VelocityIntegrator pilot simulation system | prefab/override/save-delta 仍 planned |
| **platform** | 🟢 | 2705 | `unit/platform` + `unit/platform_sdl3` | SDL3 window/events/input/timer 抽象；key modifier 在 `Event::KeyData::modifiers` / `Input::GetModifiers()` 中归一化为 backend-neutral Ctrl/Shift/Alt/Gui flags，raw backend mask 只保留为 diagnostics/tests；native open-file/save-file/folder dialog API 提供 `Begin*Dialog()` + `NativeDialogOperation::Poll()` 的 async 产品路径，blocking wrapper 仅作为测试/工具 convenience 保留且产品 UI 禁止调用，cancel=`Ok(nullopt)`，Duct API 要求 owner window 以保证 custom chrome 下 parent/modal 语义；native dialog backend completion / no-callback seam 位于 `native_dialog_backend_internal.h` 的 `platform::detail::NativeDialogBackendAccess`，不是正式 product API，operation exactly-once completion 与 no-callback Pending 由 unit test 覆盖；Windows path 已实现 `WindowChromeMode::CustomEditorChrome`，包含 borderless HWND 样式、DWM rounded/shadow capability probe、caption/resize/min/max/close hit rect dispatch 和 window command API；平台实现已拆成 `sdl3/platform_sdl3.cpp`、`sdl3/window_sdl3.cpp`、`sdl3/cursor_sdl3.cpp`、`native_dialog.cpp`、`sdl3/vulkan_surface_sdl3.cpp` 与 `win32/window_chrome_sdl3_win32.cpp` / `win32/window_chrome_win32.*`，`Window::Impl` 只在 backend-private internal header 中共享 | 多窗口、剪贴板、跨平台 custom chrome parity、运行时 DPI/font atlas rebuild 仍是后续 |
| **ecs** | 🟡 v0 | 1363 | `unit/ecs` | EnTT World、EntityHandle、components、ECB、System access metadata、顺序 ECS Scheduler、SimulationDomain | Scheduler 不并行；`duct_ecs` 不依赖 `duct_jobs`；simulation/render 双域已拆清（SimulationDomain + render scheduler 各自独立，共享 World） |
| **jobs** | 🟡 v0 | 1124 | `unit/jobs` | enkiTS-backed JobSystem facade、job counters、ParallelFor、main-thread pinned jobs、显式 shutdown | ECS Scheduler/resource async 未接 worker execution |
| **rhi** | 🟢 | 2645 | `unit/rendering` | 后端无关 RHI device/resource/handle/bind group/shader bytecode/feature-profile 接口；`RHIConfig::preferredBackend`、`Backend::D3D12`、`ShaderBytecodeFormat::{Undefined,Spirv,Dxil}` 已是公共 contract，`ShaderModuleDesc::format` 必须由调用方显式设置；新增 window-decoupled adapter 枚举/默认选择、adapter/window presentation 查询声明、显式 adapter 创建签名、多观察者 device-lost seam 和 `WaitForFrameCompletion(FrameResourceContext)` frame-retirement contract；TextureCube 描述校验、mip bound、显式 copy region mip/layer/row-length 合同和 BindGroup update/bind layout 合同校验；texture readback 公共合同（`ReadBuffer` + `CopyTextureToBuffer`，blocking 工具/验证路径、row padding 通过 `bufferRowLength` 显式描述、真实 layout/state snapshot/restore）；`GetPlacedBufferRequirements` / `GetPlacedTextureRequirements` 暴露 backend-neutral placed-resource preflight query，返回 `RhiPlacedResourceRequirements` 并由 helper 填充 backing block desc，已被 FrameGraph transient physicalization planner 消费 | 公共工厂定义已收口到 `duct_rhi_dispatch`；启用 D3D12 时可枚举 adapter、创建 present-capable device，执行 D3D12MA-backed resource allocation、placed-resource requirement query、blocking setup copy/readback helper、public bind group descriptor update、DXIL shader module、pipeline layout/root signature、graphics PSO、command-list barriers、SetBindGroup、draw、submit/present，并被 Forward D3D12 product path 消费；压缩格式 copy/readback、native acceleration-structure owner、dedicated async queue 和更完整 image-diff/perf gates 仍是后续缺口 |
| **shader-system / pipeline-cache** | 🔵 RF-08 foundation | 1245 | `unit/rendering` | `duct_shader_system` 定义 `ShaderId`、versioned `ShaderPackage`、variant/entry point、backend bytecode artifact、backend-neutral `ShaderReflection` / `PipelineLayoutDescriptor`、`PipelineCacheKey` / compatibility report、RayTracing stage / SBT / RT PSO descriptor seam；`shaders/shader_packages.ductshader` 是当前 checked-in package manifest，并已包含 Forward scene、skybox、tonemap 与 E8 analytic grid overlay 的 SPIR-V / D3D12 DXIL artifacts；ShaderLibrary lookup 按目标 backend 选择匹配 bytecode format，不使用 manifest 顺序 fallback；Forward pipeline 已通过 ShaderLibrary lookup 和 reflection-owned layout 创建 scene/material/environment layouts，D3D12 Forward path 使用 DXIL package | 还没有 driver pipeline blob 持久化、prewarm manager、runtime shader compiler、hot reload transaction 或真实 RT PSO/draw path；D3D12 DXIL/reflection seam 是 contract，RT execution 仍留后续 |
| **rhi-d3d12** | 🔵 RF-11 resource/draw slice | 9299 | `unit/rendering`（dispatch + d3d12 adapter/dxc-blob/frame-fence/mapper/shader/descriptor-pipeline/resource/device-lost-debug 覆盖）+ GPU integration clear/resource/copy/pipeline/command-list/forward/real-content gates | Windows-only `duct_rhi_d3d12` target；DXGI 枚举 adapter，填充 backend-neutral `AdapterInfo`（LUID/vendor/device id/type/memory/required feature），按非持久身份校验选中 adapter，并让 presentation 查询复用返回 `IDXGIAdapter1 + AdapterInfo` 的 selected-adapter resolver；backend-private `ResourceState`→`D3D12_RESOURCE_STATES` mapper 已按 buffer/texture 上下文拆分；public `CreateShaderModule` 只接受 DXIL，校验 `DXBC` 容器，把 bytecode 复制进 backend-owned DXC `IDxcBlob` 后动态加载 `dxcompiler.dll` 提取 CBV/SRV/Sampler/resource + VS input reflection；bounded descriptor storage 拥有 CBV/SRV/UAV 与 SAMPLER shader-visible heap、free-list/generation/non-zero fence retirement；public bind group layout/group/update/free、pipeline layout/root signature 和 graphics PSO 创建已接入 D3D12 handle registries，root signature plan 将 `UniformBuffer` 映射为 CBV table、`CombinedImageSampler` 拆成 SRV table + sampler table，并用 DXIL reflection 校验 layout/stage/vertex input 合同；public D3D12 feature profile 暴露 128B push constants、8 bind groups、combined image sampler、DXR/memory-budget probe 结果；public D3D12 device 创建已接通 Win32 HWND 提取、D3D12 device/queue/fence、DXGI swapchain、RTV backbuffer、per-frame allocator/fence slot、resize、command-list recording、texture/buffer/swapchain barriers、render pass begin/end、SetPipeline/viewport/scissor/vertex/index buffer、SetBindGroup、Draw/DrawIndexed、PushConstants、SubmitAndPresent；device-lost tracker 接入 command-list close/reset、submitted frame fence signal、present、submitted lifetime tracking 和 copy helper 失败路径，debug helper 将 `enableValidation` 映射到 D3D12 debug layer/DXGI InfoQueue，将 `enableDebugLabels` 映射到 `ID3D12Object::SetName()`；D3D12MA allocator 已支撑 committed/backing/placed buffer/texture/sampler resource path，`GetPlacedBufferRequirements` / `GetPlacedTextureRequirements` 通过 D3D12 resource allocation info 返回 public requirements，copy/readback helper 通过内部 command list + fence 等待执行 buffer/texture upload/readback，并在 active frame 内显式拒绝阻塞 helper；`duct_test_d3d12_resource_draw`、`duct_test_d3d12_frame_graph_barriers`、`duct_test_d3d12_forward_pipeline`、`duct_test_d3d12_real_model_e2e` 和 `duct_test_d3d12_ray_tracing_unsupported_or_smoke` 是 RF-11 gate | 不含完整 03e global/frame/transient allocator、native acceleration-structure storage/build owner、dedicated async transfer/readback queue、shader-visible bindless product table、压缩/深度格式 copy/readback 和完整 screenshot/image-diff/perf gate；submit 后 resource/bind group/pipeline last-use progress 控制 destroy/free 延迟释放，常规复用只等当前 frame slot recorded fence，resize、WaitIdle、teardown 才全队列 flush；`DUCT_RHI_ENABLE_D3D12` 关闭或非 Windows 时 target 不构建 |
| **rhi-dispatch** | 🟢 | 98 | `unit/rendering` | 中立 dispatch target，唯一拥有 public `CreateRHIDevice` / `EnumerateAdapters` / `AdapterSupportsPresentation` 定义；当前分发到 Vulkan 具名工厂；D3D12 选项开启时分发 adapter 枚举、presentation 查询和 present-capable D3D12 device 创建到 `duct_rhi_d3d12` | Windows dispatch 静态链 Vulkan + D3D12 backend；`DUCT_RHI_ENABLE_D3D12=OFF` 时 D3D12 分支返回 explicit disabled，不 silent fallback |
| **networking** | 🔵 | 444 | `unit/networking` | wire-scoped runtime id、PacketWriter/Reader 小端 codec、single-endpoint loopback transport、`PropertyHints::Replicated` | 无 socket、session、RPC、prediction、interest management；replication pilot 独立在 `duct_replication` |
| **replication** | 🟡 pilot | 1452 | `unit/replication` + `integration/replication` | reflection-driven schema、announce identity reconciliation、full snapshot encode/decode、capture/apply pure functions、SimulationDomain system 壳、loopback Transform host→client e2e | N2 pilot，不是完整 multiplayer stack；无 delta、spawn/despawn、real transport/session、prediction、authority/security policy |
| **post-processing** | 🟡 v0 | 578 | `unit/rendering` | Reinhard tonemap pass、ViewportColor/editor path 使用；tonemap bind group、descriptor slot 和 sampler lifetime 经由 `GpuRuntime`，销毁需要 completed retirement token | 无 bloom、SSAO、TAA |
| **frame-graph** | 🔵 RF-09 foundation | 3345 | `unit/rendering` | builder-only pass 注册、backend-neutral `FrameResourceState` compile plan、resource lifetime intervals、barrier synthesis、queue sync plan、conservative alias plan、pass culling diagnostics、debug dump、imported output final-state policy、explicit history resource initialization policy、AS build/update/read + scratch lifetime contract；执行按 live execution plan 调 pass callback，并在 live pass 前/图末尾消费可解析的 imported/history/backbuffer texture barriers；`CreateTexture/CreateBuffer/CreateAccelerationStructure/CreateScratchBuffer` 声明 API 返回 `Result<ResourceHandle>` 并拒绝局部可判定 invalid desc | 真实 GPU allocator/residency/physical aliasing reuse、buffer/AS backend barrier path 和 async queue execution 仍归后续；unbacked transient texture barrier 或 queue sync point 现在显式 `InvalidData`，不是 silent no-op |
| **gpu-runtime** | 🟡 RF-10 closure | 3111 | `unit/rendering` | `GpuRuntime` 是唯一 GPU lifecycle / descriptor / upload / readback ticket / retirement owner；Application/Forward pipeline/RenderResidencyManager 通过 runtime 创建、上传、消费和退休 buffer/texture/bind group/sampler；upload ticket 支持 logical staging-ring accounting、staging-copy GPU-retirement proof 或同步 copy 完成 proof、direct-write visibility proof、non-coherent flush range proof、padded rowPitch texture copy 和 consumed-ticket leak exclusion；allocation/sampler records 等待 token retired 后才复用；descriptor diagnostics 覆盖 global/frame/transient/bindless-table/sampler-cache scopes，bind group update/retire 同 handle 由 runtime write token 串行化 | Vulkan physical upload 仍是 per-upload RHI staging buffer + 单队列同步 submit/wait；D3D12 RHI resource/copy/command/draw path 已由 RF-11 slice 接通并被 Forward product path 消费，但 GPU Runtime 仍未拥有 backend-executed async transfer/readback queue；shader-visible bindless product path、persistent mapped physical staging ring、dedicated async transfer queue、depth/stencil/compressed texture upload、virtual texture streaming、live sparse/tiled binding、ray tracing execution 和 live defrag relocation 仍未实现 |
| **camera** | 🟡 v0 | 266 | `unit/camera` | CameraComponent、ProjectionType enum reflection、CameraSystem、editor mutable accessor 注册 | 无 camera stack、render target binding、viewport policy |
| **gpu-upload** | 🟡 v0 | 318 | `unit/rendering` | Resource-facing upload request builder；MeshResource 到 GPU mesh buffer request 的 glue，实际创建/上传/消费/retirement 交给 `GpuRuntime` | 不是生命周期 owner；材质/纹理/environment 更完整导入策略仍由 render assets / render residency / importer 承担 |
| **render-assets** | 🟢 RF-10 新增 | 155 | `unit/rendering` | `duct_render_assets` 定义 typed render-asset：`geometry/geometry_asset` (geometry vertex/index layout) + `material/standard_pbr_material` (StandardPBR material model)；依赖 `duct_core` + `duct_resource`，是 SceneRenderer / Forward pipeline 消费的 render-side asset policy 单一事实源 | 只有 StandardPBR + geometry 两种 asset type；其它 material model / skinned mesh / procedural asset type 未实现 |
| **render-residency** | 🟢 RF-10 新增 | 1778 | `unit/rendering` | `duct_render_residency::RenderResidencyManager` 是唯一 GPU mesh/texture/material/environment typed render residency owner；texture residency key 包含 resource handle + slot/color-space policy；records 统计 resident byte metrics、failed upload accounting、device-lost invalidation 和显式 shutdown destroy order；`render_residency_manager.cpp` 68KB + `render_residency_manager.h` 17KB + `render_residency_state`；SceneRenderer 只借用该 owner 并消费 render-assets policy，不再自己持有 GPU cache | streaming eviction/residency policy、virtual texture streaming、BLAS/TLAS residency records、compaction/readback metadata 仍是后续；当前 residency 只覆盖 mesh/texture/material/environment 四类 |
| **editor-ui** | 🔵 | 417 | `unit/editor_ui` | PropertyRenderer 支持只读 + callback 可写重载，标量/vector/enum 展示/编辑 | 不直接写 ECS/Scene，不保存，不含 ECS/Scene 依赖 |
| **imgui-theme** | 🟢 | 550 | `unit/imgui_theme` | EditorThemeSourceTokens / EditorThemeRuntimeTokens 双层；EditorColorRole/SpacingRole/FontRole/IconRole 枚举；MakeThemeSource / ResolveThemeTokens / ApplyThemeToImGuiStyle 三段式 API；EditorThemeRuntimeStore（Apply/Current/Reset）；IEditorFontResolver 接口；DuctIndustrialGraphite 通过 Inter / JetBrains Mono font specs 解析真实字体；public theme access 只走 `TryColor` / `TrySpacing`，空 store / 越界 role accessor 返回 `Err` | IconRole 是 raster atlas 语义角色，不是字形编号槽；backend-only tests 仍可使用内置 ImGui default resolver |
| **editor-framework** | 🔵 | 5120 | `unit/editor_framework` | EditorShell（E7.5 产品 chrome owner：caption/menu、toolbar、status 容器走认证 `DuctShellBar`，caption title 走 `DuctPanelHeader`，工具栏走认证 `DuctToolbar`，状态走认证 `DuctStatusPill`，稳定 dockspace/default layout）、ViewportPanel（缺 texture 显式 Err，不绘制 placeholder）、EditorReflectionContext、EditContext/EditorSelection（多选）、EditorCommandStack/IEditorCommand + explicit merge key；EditorPanelRegistry/MenuRegistry/CommandRegistry（稳定名 + interned handle）；EditorLayoutManager（dock 状态唯一所有者，真实 ImGui context 上 load，default dock build 使用 shell dockspace id + size）；EditorServices borrowed-services bag（含 ui draw context + active tool name）；WriteReflectedProperty；EditorInputChord/ActionRegistry/BindingRegistry/InputSystem（frame resolve + context 优先级）；EditorSettings（editor_settings.toml，含 window chrome mode 持久化）；EditorViewportCameraTuning（飞行速度持久化）；ViewportNavigationTool（RMB 相机 + WASD + 调速）；EditorDebugDrawList（debug line accumulator；产品 grid 已迁到 rendering overlay）；EditorDocumentRegistry/EditorProjectSession/EditorDocument/EditorDocumentId（AssetId / project-relative source / external absolute source / transient exactly-one identity；registry 支持 handle snapshot、count、stable-handle unregister 与 active clear）；EditorTransaction（document-scoped） | 无资产浏览器/编辑器 world；keymap 编辑 UI/IO 未实现；panel header/viewport overlay product state 未由 framework 发明 |
| **editor-documents** | 🔵 | 737 | `unit/editor_documents` | SceneCommandContext（IEditorCommandContext Scene 实现）；SetTrivialReflectedPropertyCommand；SetTransformCommand（带父矩阵 world↔local TRS + undo/redo）；SceneDocument v0（DocumentId 派生自项目相对路径，dirty/save/IsDirty） | v0 只覆盖 Scene 文档；Material/Blueprint/Graph 文档 post-E6 |
| **editor-panels** | 🔵 | 455 | `unit/editor_panels` | Hierarchy + writeable Inspector；ProjectPanel（显示当前项目 session）；panels 消费 framework `EditContext` / 命令栈；Inspector 会清理 stale selection 而非对已删除实体报错 | Console/Asset Browser/Play Mode 等产品面等待新的产品 owner / UI Authoring Workbench 路线后再接回 |
| **editor-tools** | 🔵 | 480 | `unit/editor_tools` | EditorToolManager；IEditorTool；SelectTool（activation-only）；GizmoToolBase（parentWorld TRS helper）；TranslateTool/RotateTool/ScaleTool（调用 EditorGizmo，经 EditorTransaction preview/commit 生成 SetTransformCommand）；工具切换取消活跃 transaction | SelectTool 尚未实现 mouse picking / box selection |
| **editor-widgets** | 🔵 | 2383 | `unit/editor_widgets` + `unit/editor_tools`（compile-boundary + matrix adapter） | `DuctTextButton` / `DuctIconButton` / `DuctStatusPill` 内部组合 DGUI primitives，同时保持兼容 public API；`DuctToolButton` / `DuctToolbarState` / `DuctToolbar` / `DuctToolbarItem` 提供 engine 侧 editor chrome primitive；Batch 3 新增 certified product widget API：`DuctPanelHeader`（width 包含 icon/status/action rail，无 trailing SameLine 泄漏）、`DuctEmptyState`、`DuctFeedbackBanner`（width 包含 severity/action rail，message 与 severity badge label 分离，无 trailing SameLine 泄漏）、`DuctToastStack`、`DuctModalSurface`（最多三个 caller-owned action slot）、`DuctProjectRow`、`DuctViewportOverlay`（无 trailing SameLine 泄漏）；Batch 4 新增 `DuctShellBar` / metrics 和 `DuctWindowChromeButtonStrip` button/caption rect snapshot，供真实 EditorShell caption/menu、toolbar、status container 与 EditorChromeController hit-test provider 消费 certified DGUI chrome；public header 只消费 `UiDrawContext` 与 product-facing desc/result，不暴露 DGUI/ImGui internals；EditorGizmo（真实 upstream ImGuizmo adapter，translate/rotate/scale）；EditorViewGizmo（ViewManipulate orientation cube）；EditorViewportRect；gizmo_matrix_adapter；ImGuizmo headers PRIVATE-only（§19.4 boundary） | ViewGizmo 当前 draw-only，不支持点击切换视角；button/status/product widgets 已迁到 DGUI composition；toolbar/gizmo 仍是 editor-specific widgets；这些 product widgets 只做呈现与本帧 click/hover result，Project Manager/Shell workflow state 与 command execution 仍归产品层；资产浏览器等更完整产品面仍待后续批次 |
| **editor-surfaces** | 🔵 | 941 | `unit/editor_surfaces` | Shared stateless editor surface drawing for product paths; callers build view models and handle returned action intents; header + banners + list + action column + modals live here | Zero persistent business state; business logic stays in the caller, not the shared surface layer |
| **dgui** | 🔵 | 2154 | `unit/dgui` + `dgui_lab` | Duct-owned editor UI visual foundation：`DguiContext`、theme-derived `DguiStyle`/metrics、Duct-owned geometry/layout helpers、frame stats、visual budget/quality resolver、cheap/texture effects、Cinematic blur request gate、draw primitives、Button/IconButton/StatusBadge/DenseRow/Card/SidebarItem/SearchBox、virtual list；public headers 不暴露 ImGui internal types | 无真实 offscreen blur pass、无 thumbnail cache/LRU；DGUI 不拥有 Project Manager/Content Browser/Console 产品流程，Project Manager v0 归 `editor-app` 上层入口所有并消费 DGUI/certified widgets |
| **editor-project** | 🔵 | 840 | `unit/editor_project` | CreateProjectFromTemplate：校验项目目录名 + 铸造 ProjectId + 构造 config::Project + 生成目录树 + atomic 写空 scene / engine.toml + 写 .ductproj（最后一步）；transactional best-effort cleanup；不离线生成 default_layout.ini，默认 workspace 布局由真实 EditorShell/EditorLayoutManager 首次运行路径产生；EditorProjectIndex 以稳定 ProjectId 为 key，提供 versioned text load/save atomic IO、upsert/remove/set-state，缺失 index 返回空、损坏格式返回 Err，remove/set-state 对不存在 ProjectId 返回 `FileNotFound`，save 拒绝无效 entry state | 模板服务 + Project Manager 数据/IO 基础，非 runtime document；Create/Open/Import/Scan/Favorite/Remove/Refresh/Reveal/recent rows 已接产品入口；损坏 recent index 需要显式 repair/reset，不由 Open/Create/Import/Scan 静默覆盖；Scan 对坏 `.ductproj` 只给 diagnostics，不伪造 ProjectId；运行时 workspace 内项目热切换仍未实现 |

**工具与入口（非 engine/LOC 表）**：

- `duct_runtime`：runtime executable。
- `duct_editor` + `duct_editor_app`：编辑器入口与 L12 装配层，当前能运行 editor workspace render path 和 Project Manager render path；`EditorRenderPath`
  保留 ScenePreview/ImGui backend/viewport texture/frame-graph 边界，editor state 由 `EditorWorkbench`
  组合并拆成 Document/Command/Viewport/Chrome/Settings sub-owner（theme/reflection/editContext/panels/menus/commands/input/tools/projectSession/documents 仍通过 `EditorServices` 暴露）。
  支持 `--project <path>` / `--engine-resource-root <path>` / `--dev-empty-workspace`；
  `EditorBootstrap` 决策启动模式：`--project` 先校验项目再进入 workspace；无参数启动进入 Project
  Manager；项目校验失败进入 Project Manager 并显示错误。Manager 使用同一产品 ImGui/backend/UI
  runtime 路径（Graphite fonts、raster icon atlas、Product DGUI texture budget、effect atlases），
  加载/保存 ProjectIndex，Create/Open 成功后尝试更新 stable ProjectId recent row 并通过正常 quit 边界
  进入既有 workspace path；recent index 损坏或写入失败会显示 warning/IndexError，但不阻断已验证项目
  进入 workspace，也不会静默覆盖损坏 index。workspace/manager 在 ImGui font atlas 初始化后检测到
  DPI scale 变化仍返回显式 Err，后续需补 backend/font atlas 重建或 restart-required 产品状态。空 workspace 只允许显式
  `--dev-empty-workspace` 开发路径，Release build 会回到 Project Manager 并显示阻塞错误；
  project workspace 启动加载/创建项目默认场景；dev-empty workspace 注册 0 实体 `Unsaved` dirty scene document，
  Save 到达 document/source 边界后显式要求 SaveAs，不静默写默认路径；
  File -> Save 项目默认场景 atomic replace 写出；Edit 菜单/Ctrl+Z/Ctrl+Y 接 `EditorCommandStack`；
  dirty document close 通过 `EditorWorkbench::OnCloseRequested()` 委托 `EditorDocumentController` 扫描 registry dirty document 并 defer 到 pending close state，Workbench 下一帧显示 modal dirty decision surface，pending 期间阻断背景命令输入，Escape/Enter 分别映射 Cancel/Save，Cancel/Discard/SaveAndClose 显式处理，保存失败不退出；
  EditorShell + panel/menu/command registry 接线，E7.5 产品 caption/menu/toolbar/status chrome 走认证 widgets；
  EditorLayoutManager 接线（dock 状态，启动时解析
  global user / project-recommended / project-scoped user layout 并在 ImGui context 创建后、首帧前加载）；
  InputSystem 接线；`EditorViewportController` 拥有 preview runtime policy、editor camera、viewport size 与 analytic grid overlay config，`EditorRenderPath` 只应用这些 runtime adapter policy；device-lost 后 preview environment residency rebuild 诊断仍是后续硬化项；`EditorChromeController` 从 chrome widget 返回的 button/caption rect snapshot 构造 OS hit-test provider；`EditorSettingsController` 接线；
  EditorToolManager + gizmo tools 接线（真实 ImGuizmo + document-scoped transaction）；
  未认证占位产品面已移除；Content Browser/Console/Profiler/Graph/Sequencer 尚未接入。
  Project Manager 是真实产品入口，使用 certified project rows、feedback/empty widgets、DGUI search、
  最小 ImGui 文本字段，以及 owner-window async native Browse：Open Project 用 native file dialog 选择 `.ductproj`，
  Create Project 用 native folder dialog 选择 parent folder；dialog cancel 是非错误状态，dialog/backend
  失败作为可恢复诊断显示，不绕过 `ProjectManagerController`。ProjectIndex 数据模型与 atomic IO
  仍在 `duct_editor_project` 工具层实现；recent row 打开失败会把 missing 与 corrupt project 区分成不同
  row state，权限/IO 等其它错误只显示诊断不改 row state；损坏 index 需要用户显式 reset 才会被空 index
  原子替换；Import/Scan/Reveal/Refresh/Favorite/Remove 等 Project Manager actions 已接线，Reveal 通过 platform file-manager seam。File -> Open Scene / Save As 使用 owner-window async native file dialog
  和 `EditorSceneDocumentController`；dirty Open Scene 会先进入 document controller 的 dirty decision state 并由 Workbench surface 显示，用户确认
  Save/Discard 后才替换 active document，Save As 会 rekey active
  document source/binding 并支持 project-relative 与 external absolute source。若后续新增第三个 standalone editor 产品入口，需要先抽 app-side
  UI render path lifecycle helper，避免继续复制 frame delta / DPI / BeginFrame / swapchain pass glue。
- `duct_editor_project`（`engine/tools/editor_project/`）：E6.4 项目模板服务，已在工具链层落地。
- `duct_ui_authoring`（`engine/tools/ui_authoring/`）：UI Authoring Workbench 工具层资产模型，当前提供 Button Component `.ductwidget` v1 的默认文档创建、文本 JSON 读写和 validation。持久身份使用 `AssetId`，不使用路径 hash / runtime handle / ImGui id；不依赖 DGUI、editor widgets、editor-app 或 labs。
- `dgui_lab`（`labs/ui/dgui_lab/`，需 `DUCT_BUILD_LABS=ON`）：opt-in DGUI QA lab，独立
  `ApplicationDesc::renderPathFactory` 注入 slim `DguiLabRenderPath`，通过 `DguiLabRuntimeHost`
  拥有 ImGui/UI runtime，通过 `DguiLabRouter` 分发 lab windows，只依赖 engine 侧
  UI/backend/runtime targets。当前提供 DGUI Lab Control、Diagnostics、DGUI Foundation、Theme
  Gallery，以及 Icon / Button / Toolbar / Panel Shell / Viewport Chrome / Dialog and Feedback /
  DGUI Quality Matrix 独立 ImGui 窗口；`DguiLabAppState` 只持有 runtime-only QA record
  （matrix name、pass/warn/error、first diagnostic、manual notes），不写持久 report。Diagnostics
  汇总 runtime/widget/DGUI errors，并支持只显示 failing/warn matrix。DGUI Foundation Gallery 展示
  typography、surfaces、controls、badges、rows、Basic/Refined/Product/Cinematic quality preview、
  texture shadow/noise availability、Cinematic blur request gate、previous-frame draw stats 和
  downgrade reason；Icon Matrix 展示当前登记的 raster atlas 角色、多尺寸、tint/background 和 UV
  诊断；Button/Toolbar Matrix 调用现有 DGUI/editor widget primitives 覆盖状态、disabled/selected、
  missing icon 和 disabled command diagnostics；Panel Shell、Viewport Chrome、Dialog and Feedback
  Matrix 仍用 lab-local QA 数据覆盖视觉状态。旧 Project Manager / Editor Workspace /
  Window Chrome 产品 fixture、Project Manager showcase 和 widget inspector 已从 lab path 删除。
  UI Authoring Workbench 走新的 asset-centric 工具路线，不得复用旧 `labs/ui_lab` 产品壳或当前
  `dgui_lab` QA router/app state。
- `ui_workbench_lab`（`labs/ui/workbench_lab/`，需 `DUCT_BUILD_LABS=ON`）：UI Authoring Workbench 第一批入口，独立
  `ApplicationDesc::renderPathFactory` 注入 `UiWorkbenchRenderPath`，拥有自己的 runtime host 与 app state。
  当前提供 Library / Canvas / Inspector / Diagnostics 四区，支持 Button Component `.ductwidget` v1
  的 New / Open / Save / Validate，Canvas 通过 DGUI preview 当前 Button。它不实现 Surface Composer、
  Mock Data、Binding 或 Handoff Contract，也不让 editor-app 消费 `.ductwidget`。
- `native_chrome_lab`（`labs/native_chrome_lab/`，需 `DUCT_BUILD_LABS=ON`）：真实 OS/native window
  chrome validation lab，独立 `ApplicationDesc::renderPathFactory` 注入 `NativeChromeLabRenderPath`。
  支持 `--mode native`、`--mode custom`、`--dirty`、`--dpi-warning`，使用 engine-side
  `EditorChromeController` 初始化 `platform::Window` chrome mode、提交 custom chrome hit-test provider，
  并通过 render path close seam 验证 dirty close guard route；不依赖 `editor-app/**`。
- `rendering_lab`（`labs/rendering_lab/`，需 `DUCT_BUILD_LABS=ON`）：E7.6 Rendering Lab
  shell，独立 `ApplicationDesc::renderPathFactory` 注入 `RenderingLabRenderPath`，只依赖
  engine 侧 application/core/RHI/frame-graph 装配。当前提供 Clear Screen、PBR Material
  Spheres、Grid Line Pipeline 三个 screen 描述；实际渲染路径仍只是 swapchain clear/present
  foundation，PBR spheres 与 grid line pipeline 尚未毕业为真实 GPU 管线或产品路径能力。
- `duct_asset_importer_core` / `duct_asset_importer`：glTF/GLB import、sidecar、manifest/meta 输出。
- `duct_asset_database`、`duct_asset_manifest_io`：离线工具链支撑库。

---

## 第三部分：仍是 planned 的主要 feature 面

这些不是当前可以直接依赖的 runtime 实现。写计划时如果需要它们，必须显式拆出前置 foundation。

| 层 | planned / 未实现 feature |
|----|--------------------------|
| L12 | localization、debugging、真实网络 session/server/socket |
| L11 | sequencer、资产浏览器、完整 editor world、多场景 tab、Play Mode |
| L10 | blueprint、material-editor |
| L9 | runtime-ui |
| L8 | scripting |
| L7 | audio、ai-navigation、terrain、ocean、pcg、weather |
| L6 | physics、animation、save |
| L5 | vfx-particles |

---

## 第三部分 bis：E6 partial / deferred 项（不是 done，不是 planned — 是已建好地基但故意留缺口）

以下各项在 E6 内部处于 **PARTIAL（地基已落，完整功能未达）** 或 **DEFERRED（E6 范围内明确推迟）** 状态。
后续 E7+ 批次接入时必须先确认这些缺口仍存在，不得假装已全部闭合。

| 项 | 状态 | 事实 | 闭合条件 |
|----|------|------|---------|
| **grid render pass** | 🟢 CLOSED E8 | 产品 grid 已迁到 `duct_render_overlays::AnalyticGridOverlayPass`：GLSL/HLSL + SPIR-V/DXIL shader package rows、scene depth read、scene color load/store、per-backend pipeline validation、`EditorViewportController` theme-derived config 和 EditorRenderPath overlay install 已落地；旧 `editor_grid_overlay` CPU 产品路径已删除。`EditorDebugDrawList` 仍是非产品 debug line accumulator | 后续可补 screenshot/image-diff/perf gate；不再是 E6 closeout 缺口 |
| **keymap.json IO / 可编辑快捷键** | 🔴 DEFERRED | §12.7 明确推迟（E6 范围外）。`EditorInputChord` 文本 round-trip 已落地；绑定编辑 UI、冲突报告、keymap.json 文件 IO 均未实现 | E7+ 中 keymap editor 批次 |
| **raster icon atlas runtime 接线** | 🟢 CLOSED E7.4 + generated mapping/source pipeline | `duct_imgui_backend` decode/upload/register 一张 atlas，`duct_ui_runtime` 以 packed texture id + generated manifest 初始化，editor/lab 产品路径都必须传 atlas descriptor + manifest；`EditorIconRole`、role metadata、role→atlas rect 由 `tools/ui_icon_atlas/build_editor_icon_atlas.py` 从 `resources/source/ui/icons/editor_icons.manifest.json` 和独立 source SVG 生成；generator 校验 role/class/source/size/alpha 并拒绝 `sourceRect`，输出 source hash + atlas hash provenance | 后续若要替换图标集，更新 source icon manifest 并重新生成 repo atlas + generated headers + provenance，不回退到字形编号路径、整图 `sourceRect` product entry 或 enum ordinal grid ABI |
| **单活动 SceneDocument / Open/SaveAs** | 🔵 PARTIAL E8 | 当前仍只有单活动 scene document；`EditorSceneDocumentSource` 已区分 Unsaved / ProjectSceneFile / ExternalSceneFile，`EditorDocumentId` 已支持 external absolute source identity；registry 已有 handle snapshot、count 和 stable-handle unregister，为未来多 document lifecycle 提供基础，但多场景 tab 不是本阶段验收项；platform native dialog async API、Project Manager Browse、document Open Scene command 和 Save As command 已接。Open Scene 先加载到临时 world、rebuild scene indices、构造 document identity 并通过 registry preflight 后再提交 live world/document 替换；dirty active document 时产品路径先进入 Workbench Save/Discard/Cancel modal guard，底层 controller 默认仍拒绝 dirty open，只有用户确认 Discard 后才使用显式 replace-dirty policy；close veto 扫描全 registry dirty document，active Save enable 仍只看 active document；Save As cancel 是非错误状态，成功后 rekey active document source/binding | 多 tab、dirty document switch UX、非 defaultScene 场景管理仍是后续批次 |

---

## 第四部分：已实现但会继续承重的缺口

这些不是"没有"，而是已有 v0/地基切片，后续相关功能推进时必须先硬化。

| 缺口 | 当前事实 | 什么信号出现时必须补 |
|------|----------|---------------------|
| **固定步长 simulation execution domain** | ✅ 已实现：`GameClock` / `FixedStepAccumulator` 已有；`SimulationStep` 单例、`Velocity` 组件、`VelocityIntegrator` 系统、`SimulationDomain` 均已落地；game loop fixed-step 循环通过 `SimulationDomain::Step(fixedDt,tick)` 驱动真实 simulation 系统；`scene::MarkTransformDirty` 自由函数作为 dirty 协议单一事实源；双域 handoff 测试端到端验证 | 做 physics、gameplay、network N2 replication 时通过 `SimulationDomain::RegisterSystem` 接入，不再往 Application runtime state 硬塞 scheduler 特例 |
| **ECS Scheduler 并行化** | 顺序 scheduler 已落地，access metadata 和 buckets 已有；不调用 JobSystem | 系统数量/成本上来，或 worker-backed ECS execution 成为需求时 |
| **Editor 写回与保存** | ✅ 已实现 v0：Inspector 经 framework `SetTrivialReflectedPropertyCommand` + mutable registry + `PropertyInfo::SetRawValue` 写回 trivial property 子集；命令以 `SceneEntityId` 寻址并复用 `WriteReflectedProperty`，Transform 写回先 preflight dirty 条件再写值并标 dirty；Ctrl+Z/Ctrl+Y 接 `EditorCommandStack`，命令合并必须带显式 `EditorCommandMergeKey`，保存成功 `MarkSavePoint()`；project mode 启动加载 `Project.defaultScene`，缺失时创建 0 实体 initial-save `ProjectSceneFile` document 并把保存目标设为项目 default scene；Save 使用 `Project.defaultScene` 相对 content root atomic replace 写出（非断电级 durability）；Open Scene / Save As 通过 `EditorDocumentController` 与 owner-window async native file dialogs 工作，dirty Open Scene 先进入 Workbench Save/Discard/Cancel modal guard，Save As 成功会 rekey source/binding；dirty document close 进入 `EditorPendingCloseState` 并在 Draw 中显示 modal dirty decision surface，pending 期间阻断背景命令输入，SaveAndClose 失败保留 pending close 并阻止 quit；dev-empty workspace（`--dev-empty-workspace`）是 0 实体 `Unsaved` dirty scene document，Save 不静默写默认路径而是显式 SaveAsRequired；Release build 禁止进入该模式并回到 Project Manager；正常无参数启动进入 Project Manager | 多场景 tab、dirty document switch UX 和非 trivial editor value model 仍需后续扩展 |
| **Project manifest seam** | 🟡 已实现 v0：`.ductproj` v1、`ProjectId`、项目内 `engine.toml`、Application `/project` mount、runtime/editor `--project` / `--engine-resource-root`、Project Manager create/open/import/scan/async native Browse/recent index/corrupt-index explicit reset/Reveal 和 editor defaultScene open/save/save-as | 需要 workspace 内项目切换、per-project registry 隔离和更完整 project settings/templates 时 |
| **Networking replication pilot** | 🟡 已实现 N2 pilot：reflection schema + announce + full snapshot + SimulationDomain system 壳，经 loopback 验证 Transform host→client 和 skip announce 负向路径 | 需要真实多人功能时补 delta、spawn/despawn、transport/session、prediction/reconciliation、interest management、authority/security policy |
| **Environment lighting / SP-B+C** | ✅ 已实现可见 v0：RHI/Resource/Vulkan foundation 支持 HDR texture formats、TextureCube、mip/layer copy 和显式格式 texture upload；Resource/Scene 已有 `.ductenv` 与 `EnvironmentComponent`；Scene Renderer 已有 `RenderEnvironmentSystem` 和 environment bind group set=2，typed environment residency record 由 `duct_render_residency::RenderResidencyManager` 拥有 cubemap/irradiance/prefilter/BRDF LUT GPU 资源；内置 BRDF LUT、Poly Haven demo environment、CPU IBL baker provenance、skybox pass 和 scene shader IBL 分支已接入；texture readback 公共合同与 golden 基础已落地（RHI `ReadBuffer`/`CopyTextureToBuffer` + deterministic 逐字节 readback + clear-to-color golden smoke）；`test_gpu_real_model_e2e` 已把 spec §10 环境 golden 接入真实 DamagedHelmet，覆盖 skybox readback、IBL 开关、roughness/prefilter LOD sweep 和最终 presentation smoke；`duct_test_d3d12_real_model_e2e` 覆盖 D3D12 真实模型产品路径 | 继续推进时先补 project-level environment import/cook UI；depth/compressed readback、更完整的 image-diff golden 仍是独立后续批次 |
| **Frame Graph 图编译器** | RF-09 foundation 已让 compile plan 拥有 lifetime/state/barrier/queue/conservative-alias/culling/debug/history/AS-scratch contract，并按 live execution plan 执行；RF-11.2 后 transient physical allocation、physical aliasing、aliasing barrier 和持久化 transient pool 已实现：`BuildPhysicalizationPlan` + `Physicalize` 通过 RHI placed resource 分配真实物理内存，Forward concrete pipeline 拥有 `TransientResourcePool` 并跨帧复用，`Execute` 发出真实 aliasing barrier；forward/post pass 使用 `RenderingTransitionPolicy::External`，当前 backed texture/backbuffer 和有物理 handle 的 buffer/scratch/transient barriers 由 FrameGraph 通过 RHI `TransitionResources` 执行；`duct_test_d3d12_frame_graph_barriers` 覆盖 D3D12 barrier path | AS native backing/barrier execution 和 async queue waits/signals 仍未完成；Forward 产品路径当前零 transient 资源（所有 scene targets 仍为 imported），physicalize hook 已接线但为 no-op 直到 Forward pass 迁移到 transient 声明 |
| **GPU memory / descriptor scaling** | Vulkan backend 的 explicit descriptor pools 已支持有上限增长；D3D12 backend 有 D1 minimal bounded descriptor storage（view/sampler heap + generation/non-zero fence retirement）和 RF-11 resource/copy/draw slice，但还不是 03e 完整 allocator；Vulkan production GPU allocation policy 已收口到 backend-private VMA-backed `VulkanGpuAllocator`，并暴露 memory budget、DeviceLocalHostVisible、buffer-device-address、backing/placed seam、placed-resource requirements query、non-preferred heap placement diagnostics 与 pressure escalation；D3D12 allocator 记录 D3D12MA metadata/budget capability 与 residency-risk placement diagnostics，并支撑 committed/backing/placed buffer/texture/sampler public resource path 和 placed-resource requirements query；RF-11.2 已增加 `duct_render_transient_runtime`，通过 concrete pipeline-owned pool 把 FrameGraph transient texture/buffer physicalization 接到 RHI placed-resource seam 和 GPU Runtime ledger；RF-10 后 `duct_render_residency` 是唯一 GPU mesh/texture/material/environment typed render residency owner，texture residency key 包含 resource handle + slot/color-space policy，records 统计 resident byte metrics、failed upload accounting、device-lost invalidation 和显式 shutdown destroy order；`GpuRuntime` 是唯一 GPU lifecycle/descriptor/upload/readback ticket/retirement owner，提供 deterministic budget provider、memory pressure levels、runtime descriptor/upload/sampler-cache/bindless-table pressure diagnostics、render residency eviction-request signal，以及 RHI committed/backing resource ledger 与 GPU Runtime pool/descriptor/ticket/transient-suballocation ledger 的 split leak reports；RF-10.10 已命名 future seams：DeviceAddressable/GPU virtual address capability、acceleration-structure/scratch domains、BLAS/TLAS residency records、compaction/readback metadata、texture compression block layout、streaming mip range、virtual/tiled texture handles、sparse/tiled 独立 allocation strategy、defrag relocation record 和 setup-time unsupported diagnostics；runtime upload 支持 padded rowPitch texture copy，但仍是单队列同步执行 | 大量资源、compressed/depth texture upload backend execution、shader-visible bindless product path、product debug UI、virtual texture streaming、live sparse/tiled page binding、ray tracing execution、live defrag relocation、streaming eviction/residency policy 出现时 |
| **Save/Prefab 上层格式** | SceneSerializer v5 和 SceneEntityId 已落地；仓库没有历史 record-order scene 资产集 | 需要 prefab override、save delta、runtime dynamic entity persistence 时 |
| **Editor Platform（E6/E8 spine）** | ✅ 已实现 v0：Editor Platform Foundation（主题/Workbench composition root、Document/Command/Viewport/Chrome/Settings sub-owners、registries/layout/session/document/input/nav-tool/debug-draw/gizmo helpers/tools/transaction）已落地；E8 已将 close seam、scene document controller Open/SaveAs、window chrome policy 和 analytic grid overlay 接到真实产品路径，PARTIAL 项见"E6 partial/deferred 项"小节 | 接入 E7+ 功能时先确认 keymap IO、viewport picking、多场景 tab 等缺口是否已补；raster icon atlas 已在 E7.4 接线 |
| **本地并行构建稳定性** | AV 进程（杀毒软件）会在 Ninja 并行构建时锁定 post-build 文件，导致 all-target 并行构建偶发性失败；使用 NMake（serial）构建和 `run_with_watchdog.ps1` 可规避；BT-4 已新增 opt-in `debug-msvc-vcpkg-ninja` 作为 MSVC+Ninja 快速路径，但默认本地 agent gate 仍是 `debug-vcpkg-nmake` | 推进到 CI 服务器环境时（无 AV 干扰），或本机重复 clean profile 证明稳定后，可把 Ninja 路径升级为推荐内循环 |

---

## 第五部分：数据快照（客观，可复核）

> **LOC 统计口径定义（agent 复核前必读）**：本文件所有 LOC 数字一律采用
> **`Measure-Object -Line` 口径**，即等价于 Unix `wc -l`：只数真正的换行符，
> 文件末尾无换行符的 trailing 行不计入。这是跨 shell、跨平台可重复的标准口径，
> 也是 Pylance/CI/`cloc` 等常用工具的默认行为。
> - ⚠️ **不要用 `(Get-Content $f).Count` 统计**。PowerShell `Get-Content` 默认按行
>   切数组，会把每个文件最后一个无换行符的行也计成一行，导致 LOC 偏高约 **13k
>   行**（639 个文件每文件约多 1 行）。早期文档里的 `98,164 / 191,176` 即此口径，
>   已废弃。
> - ⚠️ **不要用 `[IO.File]::ReadAllText() -split "`n"`**：按字节 LF 切分会把每个文件
>   末尾的 LF 产生一个空 segment，LOC 偏高约 639 行，同样不标准。
> - 跨 shell 验证（Linux/Bash 可直接复现）：`wc -l $(find engine -name '*.h' -o -name '*.cpp')`。

- `engine/` 自写代码：**94,523 LOC**，**674** 个 `.h/.cpp` 文件。
- 仓库 runtime/editor/tool/labs/tests/imguizmo/shaders 合计：**187,217 LOC**，**1,106** 个 `.h/.cpp` 文件。
     - 口径拆分：`engine/` 94,523 + `editor-app/` 7,385 + `runtime-app/` 60 + `tests/` 73,100 + `labs/` 4,587 + `tools/` 4,315 + `extern/imguizmo/` 3,247 + `shaders/` 0（无 `.h/.cpp`）。`extern/imguizmo` 是 vendored 上游库，纯用于离散差异计算时排除即可。
- `engine/` 静态库 target：**42** 个（含 E6 新增：`duct_imgui_theme`、`duct_editor_documents`、`duct_editor_tools`、`duct_editor_project`，E7 新增 `duct_ui_runtime`、`duct_dgui`、`duct_editor_surfaces`，UI-W1 新增 `duct_ui_authoring`，RF-05~RF-11/E8 新增/硬化 `duct_render_core`、`duct_render_runtime`、`duct_render_pipeline_forward`、`duct_render_pipeline_forward_runtime_provider`、`duct_render_overlays`、`duct_render_transient_runtime`、`duct_render_residency`、`duct_render_assets`、`duct_gpu_runtime`、`duct_shader_system`；`duct_gpu_bridge` 已移除）。
- 其他静态库 target：`duct_editor_app` + 3 个 tool libs。
- 可执行入口：**3** 个默认入口（`duct_runtime`、`duct_editor`、`duct_asset_importer`）+ **4** 个 opt-in lab（`dgui_lab`、`ui_workbench_lab`、`rendering_lab`、`native_chrome_lab`，需 `DUCT_BUILD_LABS=ON`）。
- 测试源码文件：**312** 个。
- 快照日期：2026-07-08（per-module LOC 经磁盘重新枚举校准为 `Measure-Object -Line` 口径；总量较旧口径偏小纯属计数方法变化，代码并未删除）。

### 怎么自己复核这份报告（PowerShell，统一使用 `Measure-Object -Line` 口径）

```powershell
# engine LOC / file count —— 必须用 Measure-Object -Line（等价 wc -l）
$files = Get-ChildItem -Path engine -Recurse -File | Where-Object { $_.Extension -in '.h', '.cpp' }
$lines = 0
foreach ($f in $files) { $lines += (Get-Content $f.FullName | Measure-Object -Line).Lines }
"engine_files=$($files.Count)"
"engine_loc=$lines"

# 全仓库总 LOC（含 tests/labs/tools/imguizmo）
$total = 0
foreach ($r in 'engine','editor-app','runtime-app','tests','labs','tools','extern/imguizmo','shaders') {
  if (Test-Path $r) {
    $rf = Get-ChildItem -Path $r -Recurse -File -Include *.h,*.cpp
    foreach ($f in $rf) { $total += (Get-Content $f.FullName | Measure-Object -Line).Lines }
  }
}
"repo_total_loc=$total"

# target list
rg "add_library\(|add_executable\(" engine runtime-app editor-app tools -g CMakeLists.txt

# planned docs with no CMake target
rg -n "^id:|^status: planned|^cmake_targets: \[\]" docs/architecture -g "*.md"
```

---

## 第六部分：如何使用这份报告

1. **它是"是什么"，不是"该做什么"。** 它只描述当前事实。
2. **判断 AI 计划是否靠谱**：计划依赖的模块在第二部分是真实/v0，还是第三部分 planned？
   依赖 planned feature 时必须拆前置 foundation，不要假装已经实现。
3. **下一阶段焦点（RF-11 之后）**：RF-05~RF-11 渲染基础闭环已落地（Forward pipeline / render_runtime / render_core / render_transient_runtime / render_residency / render_assets / gpu_runtime / shader_system / frame-graph industrialized planning/physicalization / VMA+D3D12MA allocator foundation / D3D12 resource-copy-draw-Forward product path）；后续渲染侧主轴转向 cook/pack runtime、post-chain、lighting/shadow/GI、GPU-driven/meshlet、tooling/golden/perf（`traditional_geometry_backend.cpp` 96KB 是后续删除/拆分 gate）。
   Editor 侧：E6/E8 Editor Platform Foundation 已落地；E7+ 推进时先补仍存在的 editor closeout 缺口
   （keymap IO、viewport picking、多场景 tab），再推进
   E7 Platform Multi-Window / E8 Asset Browser / E9 Mouse Picking。
   低层侧：继续关注第四部分承重缺口，它们最可能阻塞 physics、gameplay、networking、resource/rendering 扩展。
4. **过期保护**：本文件快照日期以顶部生成日期为准。代码改了就用第五部分命令重新核对，不要盲信旧数字。

---

## 第七部分：E6 完成标准核实（§24，PR 10b audit）

> 核实日期：2026-06-24。核实方法：逐条对照代码/CMake targets/头文件实际存在，不假装全绿。

### 前置 foundation（§24 P0–P4）

| 项 | 结论 | 证据 |
|----|------|------|
| P0 IEditorCommand 从 SceneWorld 解耦，命令吃 IEditorCommandContext | 🟢 GREEN | `editor_command_context.h`；`EditorCommandStack::Execute(IEditorCommandContext&)`；`SetTrivialReflectedPropertyCommand` 迁到 `duct_editor_documents` |
| P1a config 层 SaveProjectManifest / WriteProjectManifestAtomic | 🟢 GREEN | `engine/core/config/project_config.h` + `project_manifest_writer.h` 已存在；校验非空 ProjectId |
| P1b editor/tools 层 CreateProjectFromTemplate，调 P1a writer | 🟢 GREEN | `engine/tools/editor_project/`，`duct_editor_project` 已建；create→load round-trip 测试绿 |
| P2 editor_widgets/editor_ui re-layering 完成 | 🟢 GREEN | `duct_editor_widgets` 不含 ECS/Scene；`duct_editor_framework` 不依赖 `duct_imgui_backend` target；archmap check 绿 |
| P3 EditorSelection 多选化 + SceneEntityId | 🟢 GREEN | `edit_context.h` 中 `EditorSelection` 含多选 add/remove/primary；`unit/editor_framework` 多选测试 |
| P4 gizmo transform helper 接收 parentWorld | 🟢 GREEN | `GizmoToolBase::ComputeLocalFromWorld(parentWorld)`；`SetTransformCommand` 接受 parentWorld；`unit/editor_tools` 等值测试 |

### 功能与门槛（§24）

| 项 | 结论 | 证据 / 备注 |
|----|------|-------------|
| Duct Industrial Graphite theme（三段式 API，token 表驱动） | 🟢 GREEN | `duct_imgui_theme`；MakeThemeSource/ResolveThemeTokens/ApplyThemeToImGuiStyle；`unit/imgui_theme` 测试 |
| EditorWorkbench 成为 editor 内部服务 owner | 🟢 GREEN | `editor_workbench.h/.cpp` 作为 composition root；document/command/viewport/chrome/settings owner 已拆出；EditorRenderPath 瘦身并委托 close request |
| Panel 通过 registry 注册和绘制 | 🟢 GREEN | `EditorPanelRegistry`；稳定名 + interned handle |
| Main menu 通过 command registry 执行命令 | 🟢 GREEN | `EditorCommandRegistry`；`EditorMenuRegistry` |
| Dock layout deterministic default + reset + dock 状态唯一所有者 | 🟢 GREEN | `EditorLayoutManager`（`io.IniFilename=nullptr`；real workbench path 首帧前 load；DockBuilder root size 由 shell 传入） |
| ProjectSession 持有 config::Project | 🟢 GREEN | `EditorProjectSession::project`（`optional<config::Project>`，不拆字段） |
| Scene document + DocumentId 派生自源路径 + exactly-one invariant | 🟢 GREEN | product path: `EditorSceneDocument` + `EditorSceneDocumentSource`；framework identity: `EditorDocumentId` AssetId / project-relative / external absolute / transient；`EditorDocumentRegistry` |
| Save/dirty/undo/redo 通过 document boundary 工作 | 🟢 GREEN | `EditorSceneDocument::Save()`/`IsDirty()`；`EditorCommandStack` 与 document 绑定 |
| Input actions + context 优先级 + frame API | 🟢 GREEN | `EditorInputSystem::ResolveFrame`；contexts Global/Workspace/.../TextEditing；`unit/editor_framework` 测试 |
| InputChord 文本 round-trip | 🟢 GREEN | `EditorInputChord` format/parse；`unit/editor_framework` round-trip 测试 |
| keymap.json IO / 可编辑快捷键 | 🔴 GAP（DEFERRED）| §12.7 明确推迟；E6 范围外 |
| RMB + mouse editor camera | 🟢 GREEN | `ViewportNavigationTool` |
| WASD/QE/Shift + RMB+滚轮调速持久化 | 🟢 GREEN | `EditorSettings`→`EditorViewportCameraTuning`；round-trip 测试 |
| FOV viewport 滚动条 | 🟢 GREEN | ViewportPanel FOV slider |
| editor_settings.toml schema/path/atomic/recovery | 🟢 GREEN | `EditorSettings` |
| Grid floor + theme 颜色 | 🟢 CLOSED E8 | `duct_render_overlays::AnalyticGridOverlayPass` + shader package + scene-depth overlay seam 已落地；`EditorViewportController` 生成 theme-derived config，EditorRenderPath 安装 overlay pass，旧 `editor_grid_overlay` CPU 产品路径已删除 |
| ImGuizmo transform tool + 带父实体正确 + document-scoped transaction | 🟢 GREEN | `duct_editor_widgets` vendored upstream ImGuizmo；`duct_editor_tools` Translate/Rotate/Scale + `GizmoToolBase`；active document 通过 `EditorToolFrameDesc` 传入，drag start/preview/commit 走 `EditorTransaction` + `SetTransformCommand` |
| Gizmo 拖拽生成一次 undo command + undo/redo 恢复 | 🟢 GREEN | `SetTransformCommand` Apply/Revert 正确；gizmo drag path 通过 transaction commit 一次命令；工具切换/关闭显式 cancel 活跃 transaction |
| 第三方 UI headers adapter-contained（§19.4 compile-boundary） | 🟢 GREEN | ImGuizmo headers PRIVATE-only in `duct_editor_widgets`；`unit/editor_tools` compile-boundary 测试 |
| 未实现 panel 占位 | 🔴 REMOVED | 未认证占位 panel 已清理；Console/Content Browser/Profiler/Graph/Sequencer 尚未接入，后续必须经产品 owner / UI Authoring Workbench 路线明确后再接回 |
| 测试覆盖（targeted gates） | 🟢 GREEN | 单测已覆盖 input/config/document/tool/theme/project/panel/render overlay 等 contracts；更完整 screenshot/image-diff gate 仍是后续 |
| watchdog ctest 全绿（各 PR gate） | ⚠️ UNVERIFIED | C++ 构建环境本地 AV 锁问题，未在本 PR 运行完整 ctest；各 PR 的 gate 测试在提交时独立绿 |
| archmap check --generated 全绿 | 🔵 PARTIAL（内容绿，git 状态未 commit）| `archmap check` 绿；`archmap generate` 完成；内容一致性验证绿；`check --generated` git-status 检查在 commit 前返回"uncommitted"错误（预期——coordinator commits） |
| CODEBASE_REALITY 更新 | 🟢 GREEN | 本文件已更新至 Editor UI Industrialization Batch 5 |

### §24 GAP 汇总（E6 closeout 项）

E8 已关闭 E6 内部遗留的 grid render GPU pass 缺口；剩余 deferred 项（keymap IO、多场景 tab
和更完整 dirty document switch UX）仍需按功能批次补齐；不得用
silent fallback 或临时 UI 约定冒充已实现。
