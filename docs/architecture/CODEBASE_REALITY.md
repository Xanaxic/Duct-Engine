<!-- seiso: allow-file STL001 -- This file is the designated current-facts ledger. Counts and status here are the values other pages link to instead of copying. -->

# Duct Engine — 代码库现状全景（CODEBASE_REALITY）

> 数据口径与日期：本文件全部 LOC 采用 **LF / `wc -l`** 口径（每个 U+000A 计一行，文件末尾无换行的
> trailing 行不计入）。第一/二/五部分的 LOC 与文件数于 **2026-09-18 同批重枚举**，范围为逐顶层目录
> （`engine/` 到模块目录、`editor-app/`、`runtime-app/`、`tests/`、`labs/`、`tools/`、`extern/imguizmo/`、
> `shaders/`），按当日工作树文件统计；不再混用 2026-07/08/09 的旧数字。第三部分 planned 面于 2026-08-31
> 按 Editor 产品路径重核（Asset Browser 已有真实 pane，但仍非资产库）。CV-6 spec 指针同步：2026-08-18。
> **本文件直接从代码、CMake 目标、文件系统枚举得出，不从设计文档推断。**
> 目的：让维护者和 agent 一眼看清"现在到底有什么、什么是真的、什么仍只是设计"。
> 与 `MAP.md`（给 AI 的依赖图）不同，本文件是人读的当前事实快照。

---

## 一句话总结

当前 `engine/` 已有 **179,835 LOC / 926 个 engine `.h/.cpp` 文件**，`engine/` 下有 **40 个真实
静态库 target**（含 E6 新增的 `duct_ui_theme`、`duct_editor_documents`、`duct_editor_tools`、
`duct_editor_project`（位于 `engine/tools/`），E7 新增的 `duct_ui_runtime` 与 `duct_dgui`、`duct_editor_surfaces`，以及
RF-05~RF-11 新增/硬化的 `duct_render_core`、`duct_render_runtime`、`duct_render_pipeline_forward`、
`duct_render_pipeline_forward_runtime_provider`、`duct_render_overlays`、`duct_render_transient_runtime`、`duct_render_residency`、`duct_render_assets`、
`duct_gpu_runtime`、`duct_shader_system`、S1-D 新增且 S1-E 已由产品消费的 `duct_startup_presentation`；`duct_gpu_bridge` 已被 `duct_gpu_runtime` +
`duct_render_residency` 替代移除）。再加上
`duct_editor_app`、4 个工具静态库、3 个产品入口（`duct_runtime` / `duct_editor` / `duct_asset_importer`）和
1 个构建工具入口（`duct_generate_editor_box`；另有 opt-in `rendering_lab` / `native_chrome_lab` / `multi_window_lab`，以及包含设计文档和独立浏览器建模原型的非 CMake lab `modeling_lab`），项目已经从"只会渲染场景"推进到：场景渲染、资源/序列化、ECS Scheduler、
JobSystem、编辑器 Viewport/Hierarchy/可写 Inspector + 项目默认场景 Save、SimulationDomain、
Project manifest seam、networking N0+N1 地基以及 N2 replication pilot，
**加上 E6 新增并在 E8 收口命名的 Editor Platform Foundation（主题系统、Workbench composition
root + Document/Command/Viewport/Chrome/Settings sub-owners、command/document/input registries、
ProjectSession + SceneDocument、InputSystem、ViewportNavigationTool、
analytic grid overlay、gizmo matrix helpers + transform tools + SetTransformCommand）**，
**DGUI Foundation（真实字体、raster icon runtime、Duct-owned frame/window/canvas/style/layout/widgets）**；
UI0 已删除旧 gallery/effect/budget 体系并重建 DGUI 单一 native 边界；
**RF-05~RF-11 渲染基础闭环（Forward pipeline / render_runtime / render_core / render_transient_runtime / render_residency / render_assets / gpu_runtime / shader_system / frame-graph industrialized planning/physicalization / VMA+D3D12MA allocator foundation / D3D12 resource-copy-draw-Forward product path）**，都是真实代码。

仍然要警惕的认知陷阱：大量高层 feature 文档仍是 planned 设计稿。physics、runtime UI、
scripting、audio、runtime save system、terrain、PCG、blueprint 等仍没有 runtime 实现；不要从散文设计推断为
已实现契约。E6 内部也有若干 partial / deferred 项（见"E6 部分/推迟项"小节）。

---

Forward 的相机雾默认沿用解析高度雾。普通实时透视视口可在 Environment v8 的 Fog 卡开启
Froxel：光照注入、已提交历史重投影、径向积分三个 Compute pass，透明物和不透明合成共享近远传输。
XY 从 8 px 起步并封顶 240×135（横屏），深度按 128 层移位对数径向分布。注入在 Compute
复用当前 IrradianceVolume；未覆盖区域以方向光可见性衰减全局天光。方向光阴影每层两次分层采样，
直射与局部光共用双瓣相函数，静帧历史不做邻域夹紧。
正交视口仍用解析雾；Wireframe、间接光调试和离线捕获不调度 Froxel。每灯散射系数只影响实时雾，
不改变离线烘焙输入。见 [Forward 相机介质](01-core/03k-render-pipeline-forward.md)。

## 图例

| 标记 | 含义 |
|------|------|
| 🟢 真实 | 有真实实现，能构建/测试，是当前主力代码 |
| 🟡 v0 | 能用但有明确的有意简化，不是 bug |
| 🔵 地基切片 | 只落地底层 contract / codec / UI seam，完整功能未实现 |
| 🔴 planned | 文档有设计，当前没有 runtime 实现 |

---

## 第一部分：分层全景图（当前代码）

从下往上读。括号内 LOC 只统计对应 `engine/` 源码目录（2026-09-18 同批 LF 重枚举；`editor-app`
为仓库顶层目录；`startup-presentation` 单列于第二部分，不并入 `platform`）。

```text
L12 应用/基础设施
     🟢 application(6825, S1/M1 product frame owner)  🟡 editor-app(入口+EditorRenderPath+Workbench, app 侧 43462)
     🔵 networking(542)       🟡 replication(1679)
     🟢 tools: asset_importer / asset_database / asset_manifest_io
     🔵 editor-project(1253)  🔴 localization    🔴 debugging

L11 编辑器
     🔵 editor-tools(506, E6 新增)
     🔴 sequencer

L10 编辑器框架
     🔵 editor-framework(5298, E6 显著扩展)
     🔵 editor-documents(1513, E6/CV-2/CV-6)
     🔴 blueprint             🔴 material-editor

L9  UI 工具
     🔵 ui-theme(873)         🔵 ui-runtime(1309, runtime resource owner)
     🔴 runtime-ui            （注意：editor ImGui backend 已有，runtime product UI 仍未实现）

L8  控件/DGUI 封装
     🔵 editor-widgets(7989, 产品 widget API + DGUI composition)
     🔵 editor-surfaces(22663, 共享无状态 editor surface drawing)
     🔵 dgui(12068, Duct-owned frame/window/canvas/control facade)
     🔴 scripting

L7  世界系统 / UI backend
     🔵 imgui-backend(7673, 唯一 native owner)   🟢 ui-theme(873)
     🔴 ai-navigation         🔴 terrain    🔴 ocean    🔴 pcg
     🔴 weather               🔴 audio

L6  游戏性系统
     🟡 camera(391)           🔴 physics    🔴 animation    🔴 save

L5  场景/渲染
     🟢 scene(4294)  🟢 scene-renderer(2054, RF-10 瘦身)  🟢 render-core(2467, RF-10/typed overlays)
     🟢 render-runtime(1039, RF-05+typed overlays)  🟢 render-transient-runtime(1700, RF-11.2 新增)
     🟢 pipelines(5176, RF-11 硬化)  🟢 render-overlays(1323, grid + selection)  🔴 vfx

L4  资源/后处理
     🟢 resource(5683, RF-06 mesh+material finalize)  🟡 post-processing(1004)
     🟡 gpu-upload(327)       🟢 render-assets(157, RF-10 新增)
     🟢 render-residency(2578, RF-10 新增)

L3  ECS/序列化
     🟡 ecs(2035)             🟢 serialization(2514)

L2 渲染 RHI
     🟢 rhi(5002)             🟢 rhi-dispatch(116)     🟢 vulkan backend(15740, VMA-backed)
     🔵 d3d12 backend RF-11 resource/draw slice(13482, D3D12MA-backed)
     🟡 gpu-runtime(4115, RF-10 closure)  🟢 shader-system(1324, RF-08)
     🔵 frame-graph(3845, RF-09/RF-11.2 industrialized planning)

L1 核心地基
     🟢 core(17930)           🟡 jobs(1450)

L0 平台
     🟢 platform(9259)        🟢 startup-presentation(4639, S1-D/E)
```

**直观结论**：底层和中层已经有大量真实承重代码；高层玩法/工具链仍多为 planned。下一批计划如
果依赖 planned 模块，必须先补正规 foundation 或拆 batch。

---

## 第二部分：真实 engine 模块逐个定性

| 模块 | 状态 | LOC | 测试入口 | 它真正做了什么 | 已知简化 / 需要改 |
|------|------|----:|----------|----------------|-------------------|
| **startup-presentation** | 🔵 S1-D Windows native compositor + S1-E repo-run product consumer；Linux typed-unavailable | 4639 | `unit/startup_presentation`（Windows 47 / Linux 26 no-window）+ editor product-native integration | 独立 `duct_startup_presentation` 静态库；冻结 model/validation/latest-wins mailbox、move-only opaque `StartupWindow`、Per-Monitor V2 capability、creator-thread affinity、dedicated STA thread、隐藏 `WS_POPUP + WS_EX_TOOLWINDOW` HWND/message loop、create handshake、sticky terminal、Close/join/RAII 均已闭合；target-private owner 拆为 public handle、pure layout/animation、native thread、Win32 monitor、WIC image、DirectWrite text 与 Direct2D compositor；pure resolver 固定 800×450 design grid、16:9/70% cap/signed centering/nearest-not-smaller tier；cursor-monitor/primary fallback/真实 HWND DPI/initial placement、`WM_DPICHANGED` transactional target+tier rebuild、120 ms delayed reveal、native drag、约 30 Hz bounded activity redraw 和 device-target recreate 均进入真实 native owner，失败 sticky terminal/headless；Linux public owner 只返回携 Platform diagnostic 的 typed unavailable，不伪成功、不建 native state/thread、不读 assets；source/link checker冻结唯一 PRIVATE product consumer 和 `duct_platform` 零 compositor-library 边界；S1-E 上层 `StartupSession` 已从真实 bootstrap resource root 消费专用 1x/2x/4x JPEG/font loose bundle，Windows hidden product-native integration 验证 WIC/DirectWrite/Direct2D、Unicode 与 96/144/192/288 DPI tier/layout，repo asset gate 验证 hash/ICC/sRGB/aspect/opaque/license/provenance | 产品 repo-run 接线已实现，但正式可见 Splash 的视觉 oracle、focus/黑白帧人工门、真实 150% PM gate、install/package staging 与 Linux native compositor/deferred-show 尚未完成；不能宣称最终视觉或 installed distribution 完成 |
| **core** | 🟢 | 17930 | `unit/core` + `unit/math` + benchmarks | 数学库、Result/error、日志、VFS、`.ductproj` Project manifest parser、内存分配/泄漏报告、稳定身份、反射 metadata、时间 primitive | fixed-step primitive 已有；`SimulationStep` 单例已落地；ProjectId/Project parser 是最小 seam，不含 project manager/template UI |
| **rendering/vulkan** | 🟢 | 15740 | `unit/rendering_vulkan` + GPU tests | Vulkan 1.3 backend、command list、Texture2D/TextureCube/Texture3D、Sync2、backend-private VMA-backed GPU allocator boundary、backing/placed buffer/texture seam；RF-11.2 prep 已拆出 backend-private `rhi::vulkan::FrameExecutor`、`rhi::vulkan::ResourceManager`、`rhi::vulkan::DescriptorBinder`、`rhi::vulkan::PipelineManager` 和 `rhi::vulkan::CopyService`，`rhi::vulkan::Device` 保留 Device adapter/composition root；resource manager 通过真实 Vulkan buffer/image memory requirements 暴露 placed-resource preflight query，并被 FrameGraph transient physicalization planner 消费；当前 RHI 路径由 device 管理多个 generation-checked presentation target 的原生 surface/swapchain payload，以显式 batch acquire、单次 queue submit 和 per-target present outcome 驱动产品帧；`rhi::vulkan::CopyService` 对 blocking copy batch 先做整批 preflight，再用一个 command buffer、一次 submit/wait 执行 buffer 与 buffer-to-texture copies，同一 texture 每批只 transition/restore 一次且成功后才提交 tracked layout；`vk_swapchain_status.h` 封闭分类 acquire/present 原生状态，multi-target present 使用 `VkPresentInfoKHR::pResults` 保留每个 target 的权威结果；正常 recreate 通过 `oldSwapchain` 安装新 generation，把旧 generation 移入预分配 retirement storage，即使 native create 已退休旧 swapchain 后失败也保留旧 payload；GPU frontier 与 maintenance1 present-fence completion 共同约束销毁，缺少 pollable fence 时只在显式 safe point fallback present-queue drain，不在正常 resize 中 device/queue idle；暴露 backend-neutral 具名 Vulkan 工厂、adapter 枚举和 adapter/window presentation 查询 | descriptor pools 有上限增长和预算诊断；VMA budget sampling 依赖 `VK_EXT_memory_budget`，缺失时显式 unsupported diagnostic；上传批次仍是单队列同步 submit+wait，不是 async transfer queue；无 pipeline cache；更广泛的 array texture public path 仍未完整接通；`duct_test_vulkan_hidden_multi_target_presentation` 已用 validation-on 的隐藏原生窗口覆盖当前 public RHI 真实 1/4-target acquire、单 submit、多 Present、frame completion、repeated follower resize/generation retirement 与两阶段 target retirement；该 GPU/window gate 保持 opt-in，不进入默认 unit CTest |
| **resource** | 🟢 | 5683 | `unit/resource` | AssetRegistry、ResourceRegistry、ResourceRef/Handle、同步 ResourceLoadQueue、mesh/material/texture/environment 资源；IrradianceVolumeResource 的 DIRV v3、稳定 kind 与默认 loader 已实现（RGBA16F E＋三个 RG16F 几何 atlas 平面（距离矩与四档方向性天空可见度）＋RGBA16F probe data（offset xyz / 唯一有效位 w）；格子中心布局，Dmax 为实际网格单元对角线的 1.5 倍），GI 发布、驻留及前向着色已接线；`.ducttex` v3 保存 mip-major 完整链，支持 RGBA8 UNorm/SRGB、RGBA16F、R16G16F、BC1/3/7 UNorm+sRGB、BC5 UNorm、BC6H UF16；每层布局由格式推导，旧 DTEX v1/v2 要求重新导入/生成；材质经 tools/texture_codec 唯一 CPU 编解码入口按槽输出 BC7 sRGB/BC5/BC7 UNorm，非 4 倍数顶层留 RGBA8 并警告，Asset Browser 后台只读取并解码目标 mip，BC5 缩略图重建法线 Z；DMAT v5/schema 3 保存五槽 sampler、UV 变换和 UV 集选择；DMSH v3/schema 3 为 72B 统一顶点（UV0/UV1/linear RGBA COLOR_0）及独立整体/逐 submesh AABB；UV0/UV1 和扩展 texCoord 覆盖生效，>=2 明确 warning 后回退 UV0，旧网格产物明确拒绝/需重新导入；`.ductenv` v2 分段保存格式：env/prefilter 为 BC6H UF16，irradiance 保持 RGBA16F；只读 v2，旧版本明确要求重新生成；duct_asset_importer --import-environment 通过已有 stb 读 HDR、render-assets CPU shared jobs 完成 cube/cosine/GGX 卷积，再经统一 codec 压缩并原子写出 DENV2，meta 来自最终文件；RF-06 已 finalize mesh geometry resources 与 material system | 编辑器重导入在帧边界换绑路径、刷新持有引用，GPU 常驻按 `Registry::GetUnloadedCount()` 释放已卸载资源；无通用文件监视热重载、无异步、无依赖卸载追踪；编辑器项目导入 HDRI 时复用同一 DENV2 bake，通过项目资产事务登记稳定身份 |
| **application** | 🟢 | 6825 | `unit/application` + opt-in Vulkan/D3D12 GPU integration | Application ownership、outer game loop、EngineContext、product render frame driver、render path adapter 装配、JobSystem/GPU Runtime ownership 与项目/engine VFS；ApplicationWorlds 拥有主世界及独立 Play 会话，帧边界克隆/挂接成功后发布，Stop 先解除渲染借用再销毁；会话只模拟 Play 世界，无会话时按 simulateMainWorld（Editor false、runtime true）选择主世界，EngineContext 暴露只读本帧 Play 借用。`EventDisposition::InputOnly` 更新游戏 Input 并跳过 Escape 默认退出；owned-aux 只准入显式 InputOnly 的 key/mouse，生命周期仍隔离；`ReleaseGameInput` 同步释放持有按键、按钮和修饰键，不另存产品捕获状态。M1-C 后 `ApplicationDesc` 在 Platform 创建前冻结 pointer routing，`RenderPathRuntimeContract` 可捕获唯一 UI-agnostic supplemental owner，事件按 process/primary/owned-aux fail-closed 分流；frame transaction 交叉验证 primary + unique live Follower targets 的 WindowId ownership，在同一 device frame/command list/submission 中返回 owner-local Inactive/Submitted facts，primary minimized 时仍可驱动 visible aux、全不可用时 bounded event wait；每个 safe boundary PollOnly service retirement，显式无 active batch safe point 才允许 queue drain；S1 产品路径仍以冻结的 18-gate `StartupTransaction` 和 typed primary `FrameOutcome` 为 readiness 唯一事实，aux Presented 不推进 Ready；Windows Editor deferred visibility、extent drift、shutdown disposition 和 closed render-path service profile 均已闭合 | 正式 Editor 已通过 `EditorRenderPath` / `ProductUiHost` 成为唯一 supplemental owner，并与 `multi_window_lab` 共用 aux-capable frame contract；Primary minimized 时仍可驱动可见 Tool Window，Project Manager 继续保持 `SingleWindowDefault`；native startup presentation/visual assets 由 editor-app 上层拥有；fixed-step loop 仍是当前单线程 Application owner；product frame sequence 由 move-only transaction/cleanup table 绑定 RHI、lifecycle、physicalization；imported-only profile 拒绝 transient graph；legacy clear/triangle/textured_quad 仅保留 labs/tests/backend smoke；编辑器会话与输入捕获已接入产品，完整人工验收仍待完成；按用户反馈删除 Play 常驻操作提示 |
| **serialization** | 🟢 | 2514 | `unit/serialization` | BinaryWriter/Reader format v2、CRC-32、schema validation、stable reflection names、enum metadata/property 支持 | 无 v1->v2 migration reader；新增 persisted 类型必须走 stable literal |
| **imgui-backend** | 🔵 M1-D | 7673 | `unit/imgui_backend` + GPU smoke + opt-in `multi_window_lab` | 自写 Dear ImGui native host、asset-backed font/icon/texture registry、platform input bridge、frame token 与 RHI draw submission；默认 Disabled 保持产品单窗口，Required 在 creation-time CrossWindowDrag + 完整 Platform/RHI capability 下安装 PlatformIO/Renderer callbacks，main Window/target borrowed，aux Window/target owned；绝对鼠标/hovered viewport/cursor/focus/DPI/IME targeted，主辅 draw data 一次 aggregate upload/FrameGraph recording；aux first Presented 后才由 owner Show，平台提前 native reveal 则被显式接纳而不重复 Show；typed owner-local faults、sticky fatal mailbox、GPU+WSI target ticket→Window retirement、有界 managed-window/fault budget和公开诊断均已落地；texture generation allocator 跨 rebuild 单调且耗尽显式失败；native/vendor 类型只存在 private implementation | 正式 Editor 显式 Required 并消费 managed Floating Tool Window、detach/redock、custom Chrome、first-present reveal 与 supplemental retirement；Project Manager 保持 Disabled；无 official SDL/Vulkan backend 依赖；mixed-DPI font sharpness、future panel/layout/error UX 尚未决定；Windows Vulkan/D3D12 真实人工矩阵完成前不能写 certified，X11/Wayland 仍未验证/不可声明 supported |
| **ui-runtime** | 🔵 | 1309 | `unit/ui_runtime` | `Runtime` 初始化 preview-derived theme store、raster icon registry 和 UI texture policy；`Reset()` 清空 runtime-owned initialized/theme/icon/policy state 以支持显式重初始化；`CreateDrawContext()` 未初始化返回 Err；`EditorIconRole` 与 role→UV mapping 由 `tools/ui_icon_atlas/build_editor_icon_atlas.py` 从 manifest 生成；缺 icon atlas / 越界 role 显式 Err；public context 只暴露 Duct-owned handles | 不拥有 native context、widget、page 或业务 workflow；ThumbnailCache 由编辑器产品注册；BlurTransient 未有产品消费者，不提供旧 effect catalog |
| **scene-renderer** | 🟢 v1 | 2054 | `unit/rendering` + integration（含真实 glTF e2e） | runtime-owned `RenderSceneSource` 执行 Capture（scheduler 更新 transform/lighting/environment，view-local `CullingSystem` 产出 `ViewCullingResult`，`SceneRenderer::OnUpdate` 只做 CPU extract）并发布 owning `RenderSceneFrame`；公开 `RenderItemBatch` / `VisibilitySet` 是帧内 CPU 数据，产品路径经 `ReadFrame(serial, OutputId)` 读取。Source 按 WorldId 显式挂接世界，每个参与世界每帧一次更新变换，按 view 选择世界与 ECS/外部相机，独立剔除和 extract，全部成功才发布；解除挂接失效 publication 并释放该世界系统、storage 与 fallback leases。无游戏相机发布 hasActiveCamera=false、无几何、不回退。CPU RenderMetrics、PBR light v0、RenderEnvironmentSystem；`SceneRenderer` 解析 mesh/material CPU 引用并构造 RenderItem。GPU mesh/texture/material/environment typed residency records 由 `duct_render_residency::RenderResidencyManager` 拥有，由 Forward prepare path 在单一 upload transaction 内消费 render-assets color-space/fallback policy；null/missing material 是 extract hard resource error，只有 StandardPBR optional null texture slot 在 GPU prepare 使用显式 texture fallback；`integration/rendering/test_gpu_real_model_e2e` 把下载的 `DamagedHelmet.glb` 经 importer→.ductmesh→GPU→RenderItemBatch→geometry-pass draw payload 全链跑通，并通过 offscreen texture readback 验证 skybox、BRDF/material IBL、prefilter roughness sweep 和 DamagedHelmet 环境输出 | 无 LOD、instancing、GPU culling、Scene-owned visibility state；skinning/deformer、particle、terrain、procedural contributors 只有 RF-04 稳定 output slots、未实现生产者；旧 draw-command public accessor 和迁移 metrics 已删除，Forward pipeline 从 `RenderItemBatch` 生成 geometry-pass draw payload；材质/纹理导入 e2e 待补；RHI texture readback/golden 基础能力与 real-model environment golden 已落地（见 rhi 行），更复杂的 screenshot/image-diff regression、post-process golden 仍是后续 |
| **render-runtime** | 🟢 v0 | 1039 | `unit/application` + rendering integration | `duct_render_runtime` 拥有 RF-05 product scene runtime composition：独占 `RenderSceneSource`；每帧直接接收非空 `ViewRequest` 列表，各 view 携带 OutputId/world/camera/extent/clear/environment fallback、hidden 集合和 `ObjectMaskRequest`；拒绝重复 OutputId。ViewShading variant 默认 Lit，也可请求 Wireframe；颜色为线性 scene-referred RGBA，有限性在请求入口校验，provider 映射至 Forward，缺线框能力沿帧执行返回 InvalidData、不降级为 Lit。网格配置由 overlay pass 按 OutputId 持有，不经过 ViewRequest。Extract 先批量 Capture 再让单个 pipeline GPU prepare；任一 view 失败整帧 abort。同一 Instance 的所有 view 进入一个 FrameGraph、一次提交，Application 产品仍只传一个 view，Editor 按当前布局提交 1 至 4 个 view；view 可选择主世界或显式 AttachWorld 返回的 WorldId，camera variant 是唯一相机来源，不再有 CreateOptions.cameraSource。DetachWorld 仅在帧边界执行，释放世界状态并失效已发布帧；未挂接请求返回 Err。Application/Editor adapter 通过 `Instance` 进入 `RenderSetup` / `FrameLifecycle` / runtime provider registry / `PipelineInstance` 路径；runtime public header/target 不暴露或硬链 Forward concrete 类型，Application/Editor 显式注册内置 Forward provider adapter 并选择 `render_pipeline_forward::kRenderPipelineId`；Forward pipeline 负责 scene PBR、sky/IBL、tonemap、viewport/swapchain output；Forward shader bytecode/layout 已经经由 RF-08 ShaderLibrary / ShaderPackage / reflection-owned layout contract，runtime 以 required create-only borrow 接收 loaded ShaderLibrary/service，而不是裸 shaderDir 或 nullable service 指针；typed overlay seam 通过 `OverlaySetDesc` 进入 pipeline，每个 pass 带 stable id、scene-depth 读取要求和非空 pass；Forward 仅在 ViewportTexture 输出接受非空 overlay set，拒绝重复 id、缺少 SceneDepth 保留或 null pass，Tonemap 后按注册顺序依次绘制，overlay set 支持 whole-set replace/clear；neutral runtime control 通过 `ViewRequest.objectMask` 携带当帧 selected ID copy，不把 Forward concrete draw payload 或 editor selection owner抬到 runtime public contract；RF-11.2 neutral controls 已转发 `BindFrameLifecycle` / `PhysicalizeFrameGraph` / `SubmitPhysicalizedFrame` / `AbortPhysicalizedFrame`，但 pool 仍由 concrete pipeline 拥有；产品默认不 bootstrap sample scene，缺 active environment 按 `RequireActiveEnvironment` 显式失败，editor/test 可显式 `AllowNoEnvironment` | 当前 Forward 已按 geometry / material bindings / environment / HDRI sky / frame target 拆分，`render_pipeline_forward::PipelineInstance` 拥有 composition；D3D12 Forward product path 已消费同一 RenderRuntime/Forward/FrameGraph/RHI contract，不能 fallback 到 Vulkan 或 clear-only；更完整的 screenshot/image-diff golden、bindless/material import e2e、driver pipeline cache blob 和 prewarm 仍是后续 |
| **render-core** | 🟢 RF-10/typed overlays | 2467 | `unit/rendering` | `duct_render_core` 拥有 render runtime 公共 contract：`RenderSetup` / `FrameLifecycle` / `FrameContext` / `RenderOutputSurface` / `RenderRuntimeContract` / `RenderCapabilities` / `Registry` / `RenderPipeline` / `RenderIds` / `Diagnostics` / `OverlayFrameContext` / `OverlayPass`；overlay contract 包含 Tonemap 后的 DisplayAcesUnorm ViewportColor 与 SceneDepth 图绑定 与 this-graph `ObjectMaskRequest` / `ObjectMaskBindings`（selected `SceneEntityId` copy plus selection depth/class），但不包含 `EditContext` 或 selection ownership；product frame sequence 通过 `FrameLifecycle` 绑定 RHI frame completion，pass 通过 `FrameContext` 拿到 per-frame serial、backing resource 和 transition policy；runtime provider registry 以 `PipelineInstance` 为稳定契约，不暴露 Forward concrete 类型 | 当前 `RenderPipeline` concrete 实现只有 Forward；`RenderCapabilities` 是 capability 描述 seam，真实 capability gating 仍由各 backend/pipeline 自己持有 |
| **render-transient-runtime** | 🟢 RF-11.2 新增 | 1700 | `unit/rendering` | `duct_render_transient_runtime` 拥有 FrameGraph transient physicalization runtime：transactional `Physicalize()`、per-frame-slot `TransientResourcePool` 状态机、GPU Runtime transient ledger sink、submit/abort/retirement 绑定；pool 命中仍发 aliasing barrier，rollback 不销毁复用资源，reuse key 包含完整 placed-resource signature（含 texture creation-time optimized clear metadata） | 当前只覆盖 transient texture/buffer placed-resource physicalization；native AS/scratch backing、packed transient budget/suballocation、async queue ownership 和 product debug UI 仍是后续 |
| **pipelines (forward)** | 🟢 RF-11/typed overlays | 5176 | `unit/rendering` + integration | `duct_render_pipeline_forward` + `duct_render_pipeline_forward_runtime_provider`：透明队列按逐 submesh AABB 中心经 world/view 变换的深度排序，不透明排序不变；72B StaticPBR 顶点支持 UV0/UV1 和线性 COLOR_0，逐槽 UV 选择后应用 SRT，颜色乘 baseColor RGB/alpha。Forward 经 `RenderSceneSource::ReadFrame(serial, OutputId)` 消费各 view 的 published `RenderSceneFrame`（内含 `RenderItemBatch` / `VisibilitySet`）。`render_pipeline_forward::PipelineInstance::BuildGraph` 拥有 composition：`render_pipeline_forward::GeometryPass`、`MaterialBindings`/`FrameUniforms`、`render_pipeline_forward::Environment`/`HdriSkyPass`、`IndexedObjectMaskPass`、`PostChain`、`render_pipeline_forward::FrameTargets`。GPU prepare（fallback texture、GetOrUpload*、单一 upload transaction）生成 geometry-pass draw payload；`ValidateStandardPBRMaterial` 在 GPU cache lookup 前执行；负责 scene PBR、sky/IBL、tonemap、viewport/swapchain output；逐 view ViewShading 默认 Lit，Wireframe 使用请求的线性 scene-referred RGBA 在 tonemap 前画所有 draw queues 的线框，不画 sky/Lit 几何、不建 transparent pass，grid/selection/object mask 接线保留；共享 GeometryPass 在能力启用时创建 Wireframe PSO/layout，完整 80 字节 model+color push 对 vertex+fragment 可见，缺能力显式 InvalidData，不降级。DrawCommands 显式消费 ViewShading，共用一个 indexed draw 循环；Environment::ValidateAdmission 对两种 shading 执行相同准入，只有 Lit 准备 BRDF/IBL/inert GPU 资源，Wireframe 不准备或绑定它们；PreparedEnvironment 直接归 ViewState，在准备前与帧结束时清空。StandardPBR 支持单面 Back 剔除、双面 None/背面法线翻转、world 负缩放 CW 正面、AO 仅作用间接光与 HDR emissive；Lit PSO 按透明/剔除/正面组合懒创建；opaque、alpha-mask、alpha-blend 进入显式 draw queues，Lit alpha-blend far-to-near 排序后通过独立 `scene_transparent` pass 读取只读 depth 并写回 scene color；场景色经 TAA → CAS → Exposure → Bloom → Tonemap，编辑器 Overlay 在其后依次写 DisplayAcesUnorm ViewportColor；Forward 从已完成 residency resolution 的 geometry 记录生成 this-graph ObjectMask（仅 Opaque StaticMesh），供 overlay composite 消费 typed depth/class bindings。SceneColor/SceneDepth 是 FrameGraph transient，SceneDepth 具 attachment + sampled usage；Forward-owned `TransientResourcePool` 在产品默认路径逐帧 physicalize placed textures，FrameGraph 负责 depth attachment→ShaderRead 与 SelectionDepth/Class 的 transient barriers，随后解析物理 SceneColor 并在 execute 前刷新 runtime-owned tonemap bind group；失败走显式 abort、无持久纹理 fallback。一个 pipeline 共享 shader/PSO、overlay pipeline、residency 和每帧一次 upload transaction；各 view 的相机、extent、clear、hidden/object mask、draw queues、frame uniform/input binding 独立，pass 名和 GraphBindingIdentity 区分 OutputId。ViewportColor 按 OutputId 持久拥有，消失或替换的输出通过 gpu_runtime retirement 等待 GPU frontier 后释放，保留 view 的同尺寸 handle 不变；同帧可消费不同挂接世界及各自相机的 published frame，Forward 不借用 ECS 世界，解除时失效 pipeline 输入。`forward_runtime_provider.cpp` 是 runtime provider adapter，由 Application/Editor 显式注册并选择 `render_pipeline_forward::kRenderPipelineId`；shader bytecode/layout 经 RF-08 ShaderLibrary required-borrow 接入；定向测试覆盖 Tonemap → grid → outline → world lines 的显示层顺序、sampled depth 与 selection callback execution，D3D12 shader/package/resource mapping 另有合同测试 | indexed geometry 仍是固定 vertex/DrawIndexed 路径，由 `render_pipeline_forward::GeometryPass` 拥有；skin/deformer、particle、terrain 等非 geometry contributors 只有 RF-04 output slots、未实现；更完整的 screenshot/image-diff/perf gates 仍是后续 |
| **render-overlays** | 🟢 grid + selection + world lines | 1715 | `unit/rendering` | `duct_render_overlays` 提供 typed product overlay pass。`AnalyticGridPass` 按 OutputId 整表替换 XZ / XY / ZY 平面配置，省略视图不残留，缺配置返回 Err；在 Tonemap 后按主题显示色混合到 ViewportColor，使用只读 SceneDepth 硬件测试；`EditorSelectionOutlinePass` 消费 Forward 几何路径产出的 this-graph ObjectMask（D32 SelectionDepth + UNORM SelectionClass），在 tonemap 后采样 SceneDepth / SelectionDepth / SelectionClass 并 alpha-blend 到 ViewportColor。coverage 仍只接受选中 stable id 对应的 Opaque StaticMesh；可见外轮廓使用 theme 2px，遮挡外轮廓使用同色 1px / alpha 0.42，不做 X-ray fill。`WorldLinePass` 在 tonemap 后按 OutputId 绘制 GI / Reflection Probe 的世界 AABB（含 blend 内框）及主选局部灯的范围线段，只读 SceneDepth，LessOrEqual 绘制可见色、Greater 绘制低饱和低 alpha 遮挡色，两层均不写深度；配置整表替换，省略视图不绘制。三套 pass 均从 shader package 解析 SPIR-V/DXIL 并按 backend 格式校验，初始化/资源/FrameGraph 错误通过 `Result` 传播 | AlphaTest、Transparent、Skinned/instance selection coverage 未实现；可见外轮廓已通过真实 Editor 人工 gate；遮挡边仍缺单独视觉签收，且还没有 screenshot/image-diff golden |
| **scene** | 🟢 | 4294 | `unit/scene` | SceneWorld、Transform/Hierarchy/Name/Tag/EnvironmentComponent、ReflectionProbe/IrradianceVolume 组件（spacing＋烘焙资源引用，轴对齐网格），Scene Serializer v7（v6 兼容读取、场景级 Lightmap AssetId、自描述 component record；未知组件无损直通：`LoadReport` + World 单例 `UnknownComponentStore`）、SceneEntityId 双向 remap、Velocity/VelocityIntegrator pilot simulation system；`SetParentAt` 提供会话内精确 sibling-order 重挂并在提交前校验双向层级一致性；`CloneTo` 对整森林一次校验、一次恢复事务，所有根共用 rollback，失败不残留已恢复实体 | prefab/override/save-delta 仍 planned；场景文件不持久化 sibling order；v5 文件不兼容（无 migration reader） |
| **platform** | 🟢 | 9259 | `unit/platform` + `unit/platform_sdl3` | SDL3 window/events/input/timer 抽象；M1-A 已落地 generation-checked `WindowId`、Platform-owned SDL window registry、move-only Window lease、SDL ID/timestamp/tombstone stale-event rejection，以及 close/resize/input/text/display-scale/move/pointer-enter-leave/minimized-restored 的 typed target routing；`WindowMoved` 复用 virtual-desktop logical coordinate type 并保留负坐标，新增 lifecycle enum 追加在既有数值之后；mouse motion/button/wheel 共享带 `hasLocal` / `hasDesktop` 的 `PointerEventPositionData`，Windows 由 ordered window origin + event-local position 生成同一事件的负值合法 desktop position，Input 继续只消费 local，X11/Wayland 在 global capability 闭合前不伪造 desktop；`Platform::ShouldQuit()` 只响应 process Quit，WindowClose 不再修改 global quit；Window/Platform SDL 操作有 owner-thread guard，shared non-owning lifetime witness 防止错误 teardown 顺序演变成 SDL UAF；Window 创建已支持 typed deferred visibility、utility taskbar、focusable、always-on-top 与可选 virtual-desktop logical position，`Show(NoActivate|Activate)` / strict Hide、position、visible/focus/minimize Result query、title/opacity/topmost runtime control 进入真实 SDL path；typed parent create/reparent 同步验证 registry 与 native relation，拒绝 self/cycle/stale/retiring/sibling-UB；`BeginRetirement` 先 quarantine typed event routing 再隐藏，live child 阻止 parent retirement，误序析构会显式诊断并安全拆除 native parent relation；retiring Window 的 text-input query 也返回 Err，不伪装为 false；`Platform::GetDisplays()` 每次从 SDL 构建 owned `DisplaySnapshot`，验证唯一 primary、ID、正 extent 与 finite positive DPI，支持负 virtual-desktop 坐标且不泄漏 SDL pointer；`GetMultiWindowCapabilities()` 只声明当前 Duct public path 已闭合的 backend 能力；pointer contract 提供 immutable routing policy、float virtual-desktop global position、Windows capture-independent typed hover WindowId，仅 `CrossWindowDrag` 可用的短时 capture，以及与 routing policy 无关的 per-window relative pointer mode（`Window::SetRelativePointerMode` 隐藏光标并在窗口/桌面边缘继续产生 motion，同一时刻单 owner，`Begin` 快照 window-local 位置并在关闭前 warp 回去，focus loss / retirement / Quit / poll fault / teardown 强制释放，相对模式期间 `PopulatePointerPosition` 把 `hasLocal` / `hasDesktop` 置 false 只保留 dx/dy），X11/Wayland pointer capability 在真实 probe/闭环前保持 fail-closed；`CrossWindowDrag` 的 SDL pointer hints 由 Platform 精确快照并在 SDL teardown 后恢复，capture 要求 live target 同时是物理 hover 与 SDL mouse-focus owner、且有真实按下的 mouse button；native acquire 期间失焦返回可重试 `DeferredFocusChanged`，在末键释放、focus loss、Quit、poll fault、retirement/destruction/shutdown 时释放并与 native state 重对账；Windows native/custom chrome 均支持 runtime `Normal`/`Passthrough`，passthrough 由 `WM_NCHITTEST` 返回 `HTTRANSPARENT`；`Platform::WaitForEvents()` 只接受非负且可表示的 bounded timeout，与 `PollEvents()` 共享 owner-thread/non-reentrant guard，使用 SDL non-removing wait 探测 availability，显式区分 event、timeout 与 native failure，后续 Poll 仍恰好转换一次 queued targeted event；fixed event budget 由 `platform::InitDesc::eventQueueCapacity` 配置且默认 256，同一 Poll epoch 只按 `(EventType, WindowId)` 合并 move、logical/framebuffer resize、display-scale 与 mouse motion，保留最后 occurrence order，mouse relative delta 仅在 finite 时累加；close/focus/key/button/wheel/text/interactive-resize 等是 hard barrier；安全合并后仍超预算会返回含 type/window/count/capacity 的显式 Error；1/2/4 hidden-window resize/mouse storm 已覆盖远超 256 条 native event；未初始化与跨线程查询显式失败；Platform 独占 process-global SDL init/quit/event pump 与 scoped show/raise activation hints，竞争 owner 返回 `AlreadyExists`，teardown 成对恢复原 hint；Wayland/未知 backend 的绝对位置显式 unsupported；`WindowSurfaceIntent::{NativeHandleOnly,VulkanSurface}` 是 backend-neutral 创建合同，只有 Vulkan intent 设置 SDL Vulkan property，未知值 fail-closed，Platform 不引用 RHI backend；key modifier 在 `Event::KeyData::modifiers` / `Input::GetModifiers()` 中归一化为 backend-neutral Ctrl/Shift/Alt/Gui flags，raw backend mask 只保留为 diagnostics/tests；native open-file/save-file/folder dialog API 提供 `Begin*Dialog()` + `NativeDialogOperation::Poll()` 的 async 产品路径，blocking wrapper 仅作为测试/工具 convenience 保留且产品 UI 禁止调用，cancel=`Ok(nullopt)`，Duct API 要求 owner window 以保证 custom chrome 下 parent/modal 语义；native dialog backend completion / no-callback seam 位于 `native_dialog_backend_internal.h` 的 `platform::detail::NativeDialogBackendAccess`，不是正式 product API，operation exactly-once completion 与 no-callback Pending 由 unit test 覆盖；Windows path 的 `WindowChromeMode::CustomEditorChrome` 包含 borderless HWND、DWM rounded/shadow、caption/resize/window commands、产品尺寸约束、interactive-resize begin/end 和拖拽结束工作区可达性归一化；caption button paint policy 与 native hit-test 分离，Project Manager 可由 DGUI client-draw visual，同时保留 `HTMAXBUTTON`/Snap 并由 Win32 唯一执行 maximize click；Linux path 在窗口创建前设置 SDL borderless property，并通过 `SDL_SetWindowHitTest()` 把共享 `WindowHitTestProvider` 映射到当前 X11/Wayland video backend，maximize click 由 client owner 唯一执行，实际 video driver 进入 capability diagnostics；Project Manager 在 Windows/Linux 都走 custom chrome，Linux Manager 通过 `WindowSystemPreference::PreferWayland` 请求 `wayland,x11`，Workspace Editor 主/辅窗口均消费 Custom Editor Chrome，环境 override 保留且 SDL hint 不跨顺序 Application 泄漏；Linux maximize/restore 保持 compositor 异步，不用 `SDL_SyncWindow()` 阻塞主线程；platform-private resize policy 区分交互拖边与 startup/maximize/restore/DPI 等非交互 resize burst，capability 显式声明 Platform 或 Product UI presentation owner；平台实现已拆成 `sdl3/platform_sdl3.cpp`、`sdl3/display_snapshot_sdl3_internal.*`、`sdl3/event_wait_sdl3_internal.*`、`sdl3/multi_window_capabilities_sdl3_internal.*`、`sdl3/pointer_routing_sdl3_internal.*`、`sdl3/window_sdl3.cpp`、`sdl3/cursor_sdl3.cpp`、`native_dialog.cpp`、`sdl3/vulkan_surface_sdl3.cpp` 与 `win32/window_chrome_sdl3_win32.cpp` / `win32/window_chrome_win32.*`，共享 resolver 位于 platform-private `window_chrome_internal.*`，`Window::Impl` 只在 backend-private internal header 中共享 | M1 的 Platform/RHI/Application/ImGui multi-viewport foundation 已由正式 Editor Floating Tool Window 消费；Windows owned Tool Window 保留真实 Primary owner，不使用 SDL 私有隐藏 utility owner；Windows Vulkan/D3D12 人工矩阵通过前不宣称 certified；剪贴板、Linux compositor 外框阴影/圆角与 Windows 的像素级 parity 仍是后续；editor-app 已在 DPI 改变时重建 font/UI backend 并恢复 ImGui layout |
| **ecs** | 🟡 v0 | 2035 | `unit/ecs` | EnTT World、EntityHandle、components、ECB、System access metadata、顺序 ECS Scheduler、SimulationDomain | Scheduler 不并行；`duct_ecs` 不依赖 `duct_jobs`；simulation/render 双域已拆清（SimulationDomain + render scheduler 各自独立，共享 World） |
| **jobs** | 🟡 v0 | 1450 | `unit/jobs` + Project Manager product tests | enkiTS-backed JobSystem facade、job counters、ParallelFor、main-thread pinned jobs、显式 shutdown；Application-owned instance 已被 scene culling 和 Project Manager cancellable folder discovery 使用，scan worker 只拥有 path/index snapshot，主线程以 generation + index revision 原子发布 draft | ECS Scheduler/resource async 未接 worker execution；JobSystem 仍无通用 cancellation-token API，Project Manager cancellation 是 operation-owned cooperative flag |
| **rhi** | 🟢 v13 | 5002 | `unit/rendering` + opt-in multi-target GPU/window gates | 后端无关 RHI device/resource/handle/bind group/shader bytecode/feature-profile 接口；timestamp pool 为 generation-checked handle，能力包含 timestampQueries / timestampPeriodNs / timestampValidBits，命令支持 Reset / Write / Resolve，ReadTimestamps 非阻塞且按退休 slot 读取；`GraphicsPipelineDesc::fillMode` 支持 `FillMode::{Solid, Wireframe}`（默认 Solid），Vulkan 映射 FILL/LINE 并启用物理设备支持的 fillModeNonSolid，D3D12 映射 SOLID/WIREFRAME；`DeviceLimits::maxSamplerAnisotropy` 公开真实已启用上限（无能力为 1）；`supportsWireframeFill` 表示 Device 实际启用能力（D3D12 恒 true），两个 Device 入口复用 `ValidateGraphicsPipelineSupport`，非法模式或缺线框能力返回 InvalidData，不静默回退；`GraphicsPipelineDesc::cullMode` / `frontFace` 支持 None/Front/Back 与 CounterClockwise/Clockwise，默认 None/CounterClockwise；两后端映射真实光栅状态，同一 authored CCW 三角形已做正面与剔除回归，PipelineCacheKey schema 2 纳入两个字段；可配置线宽仍未实现。`kApiVersion == 13`；双后端已有 compute PSO、计算 bind group/PushConstants、Dispatch、compute-only 读写 structured StorageBuffer 和帧内 CopyBufferRegion；FrameGraph 负责 ShaderWrite 同态依赖及 compute/transfer 转换，不新增队列或 storage image；BC1/3/7 UNorm+sRGB、BC5 UNorm、BC6H UF16 已接通两后端 sampled/linear/cube 查询、块上传/拷贝及预算估算，BC 禁止 attachment/storage/MSAA，缺能力仅在资产加载/驻留点明确报错，公共 presentation contract 以 generation-checked `PresentationTargetHandle`、显式 primary target、`PresentationBatch` 和 move-only exactly-once submission token 取代单隐式 swapchain；factory 原子返回 device + named primary target，FrameGraph 只能通过 `ImportPresentationTarget` 导入获得的 target image；一个 batch 执行一次 common queue submission，并以 closed per-target outcome 报告 Presented/NotPresented/Failed，post-submit 无法继续追踪的提交只允许 terminal untrackable/device-lost 结果；backend-private resource retirement tracker 以 opaque id 和预留/提交状态同时管理 target ticket 与 retired swapchain generation，把 monotonic GPU frontier、pollable WSI completion 或显式 present-queue drain 分成独立 gate，native payload 销毁 acknowledge 前记录不出队；`Config::preferredBackend`、`Backend::D3D12`、`ShaderBytecodeFormat::{Undefined,Spirv,Dxil}`、window-decoupled adapter 枚举/选择、adapter/window presentation 查询、多观察者 device-lost seam 和 `WaitForFrameCompletion(FrameResourceContext)` 已是公共 contract；TextureCube 描述校验、mip bound、显式 copy region mip/layer/row-length 合同和 BindGroup update/bind layout 合同校验；RHI v7 新增帧内 `CommandList::CopyBufferToTexture`，显式区域/pitch、DeviceLimits 对齐约束、rendering scope 外录制且不提交/等待；D3D12 PLACED_FOOTPRINT 与 Vulkan buffer-image copy 由调用方/FrameGraph 声明 CopyDst。保留 `ExecuteBlockingCopyBatch()`，整批 preflight 后一次 submit/wait，空批次不提交、active frame/无效命令/device-lost 整批失败且无部分执行；texture readback 公共合同（`ReadBuffer` + `CopyTextureToBuffer`，blocking 工具/验证路径、row padding 通过 `bufferRowLength` 显式描述、真实 layout/state snapshot/restore）；`GetPlacedBufferRequirements` / `GetPlacedTextureRequirements` 暴露 backend-neutral placed-resource preflight query，返回 `PlacedResourceRequirements` 并由 FrameGraph transient physicalization planner 消费 | 公共 v2 swapchain/submit-present shim 已删除，公共工厂定义收口到 `duct_rhi_dispatch`；启用 D3D12 时可枚举 adapter、创建 present-capable device，执行 D3D12MA-backed resource allocation、placed-resource requirement query、blocking setup copy/readback/batch helper、public bind group descriptor update、DXIL shader module、pipeline layout/root signature、graphics PSO、command-list barriers、SetBindGroup、draw 和 presentation batch，并被 Forward D3D12 product path 消费；`duct_test_vulkan_hidden_multi_target_presentation` 与 `duct_test_d3d12_hidden_multi_target_presentation` 已在窗口全程隐藏的当前 public RHI 路径通过真实 1/4-target GPU/window 与 repeated follower resize/retirement certification；`supportsInlineRayQuery` 准入双后端静态 BLAS/TLAS 与 Compute TLAS 绑定，Opaque Lightmap 用 FrameGraph 调度原生 AS 依赖；深度格式 copy/readback、dedicated async queue 和更完整 image-diff/perf gates 仍是后续缺口 |
| **GPU 逐 pass 计时** | 🟢 | — | `unit/rendering` + application lifecycle + opt-in Vulkan/D3D12 timestamp gates | `Application::Impl` 默认拥有单一 query pool / frame-slot timer；最近完成帧只读快照包含 frameSerial、frameGpuNs、passes（startNs / Owner）、unattributedGpuNs、truncated、可空 gpuStartCpuNs 和显式状态；GetFrameTiming 公开同 serial 的 CPU interval 与两段 wait。FrameGraph 自动包围 pass，前置屏障归当前 pass，editor_swapchain 正常包含 UI；unattributed 只包含 frame 范围内未被任何 pass 范围覆盖的工作。可选 Tracy 手动接口复用同一批 query；`duct_bench_gpu_frame_timing` 使用 Application 产品帧路径、固定离屏 extent 和 Immediate 呈现，输出 GPU/CPU 分列的逐帧 CSV 与 nearest-rank / 1% low 汇总 | 普通帧pass上限64，详细采样时1,024，超出仍显式截断；编辑器已接入 GPU Profiler 页，真实后端页面与视觉验收待完成；GPU frame 范围不含 Present 或 CPU 等待；外部工具对拍、Tracy 前端与 Linux GPU gate 另行验证 |
| **shader-system / pipeline-cache** | 🔵 RF-08 foundation | 1324 | `unit/rendering` | `duct_shader_system` 定义 `shader::Id`、versioned `shader::Package`、variant/entry point、backend bytecode artifact、backend-neutral `ShaderReflection` / `PipelineLayoutDescriptor`、`PipelineCacheKey` / compatibility report、RayTracing stage / SBT / RT PSO descriptor seam；`shaders/shader_packages.ductshader` 是当前 checked-in package manifest，并包含 Forward scene、skybox、tonemap、analytic grid、indexed object mask、editor selection outline 的 SPIR-V / D3D12 DXIL artifacts；ShaderLibrary lookup 按目标 backend 选择匹配 bytecode format，不使用 manifest 顺序 fallback；Forward pipeline 已通过 ShaderLibrary lookup 和 reflection-owned layout 创建 scene/material/environment layouts，D3D12 Forward 与 overlay path 使用 DXIL package | 还没有 driver pipeline blob 持久化、prewarm manager、runtime shader compiler、hot reload transaction 或真实 RT PSO/draw path；D3D12 DXIL/reflection seam 是 contract，RT execution 仍留后续 |
| **rhi-d3d12** | 🔵 RHI v5 / RF-11 resource-draw slice | 13482 | `unit/rendering`（dispatch + d3d12 adapter/dxc-blob/frame-fence/present-status/presentation-target-policy/mapper/shader/descriptor-pipeline/resource/device-lost-debug 覆盖）+ GPU integration clear/resource/copy/pipeline/command-list/forward/real-content/multi-target gates | Windows-only `duct_rhi_d3d12` target；DXGI 枚举 adapter，填充 backend-neutral `AdapterInfo`（LUID/vendor/device id/type/memory/required feature），按非持久身份校验选中 adapter，并让 presentation 查询复用返回 `IDXGIAdapter1 + AdapterInfo` 的 selected-adapter resolver；backend-private `ResourceState`→`D3D12_RESOURCE_STATES` mapper 已按 buffer/texture 上下文拆分；public `CreateShaderModule` 只接受 DXIL，校验 `DXBC` 容器，把 bytecode 复制进 backend-owned DXC `IDxcBlob` 后动态加载 `dxcompiler.dll` 提取 CBV/SRV/Sampler/resource + VS input reflection；bounded descriptor storage 拥有 CBV/SRV/UAV 与 SAMPLER shader-visible heap、free-list/generation/non-zero fence retirement；public bind group layout/group/update/free、pipeline layout/root signature 和 graphics PSO 创建已接入 D3D12 handle registries，root signature plan 将 `UniformBuffer` 映射为 CBV table、`CombinedImageSampler` 拆成 SRV table + sampler table，并用 DXIL reflection 校验 layout/stage/vertex input 合同；public D3D12 feature profile 暴露 128B push constants、8 bind groups、combined image sampler、DXR/memory-budget probe 结果；public D3D12 device 创建已接通 Win32 HWND 提取、D3D12 device/queue/fence 与 per-frame allocator/fence slot，device-owned target registry 为每个 live target 持有独立 DXGI swapchain、RTV heap/backbuffers、extent/present mode/pending resize；当前 presentation batch 对 active targets acquire 后只做一次 common queue submission，再独立分类每个 target 的 present 状态，并在本批所有 `Present` 后向同一 direct queue signal common progress，使 frame/resource lifetime 与 target resize 使用同一 post-present frontier；pending resize 未越过该 target frontier 时只返回 target-local `NotReady`，完成后直接 `ResizeBuffers`，正常路径不再 `WaitForGpu()`；`d3d12_present_status.h` 只把 `S_OK` 视为 Presented/可刷新 back-buffer index，occluded、still-drawing、unknown-success 与 failure 保留原生 HRESULT 并形成 typed per-target outcome；target release 进入 GPU frontier + WSI/drain retirement ticket，teardown/显式 safe-point drain 的 queue completion ownership保持显式；device-lost tracker 接入 command-list close/reset、submitted frame fence signal/wait、present、submitted lifetime tracking 和 copy helper 失败路径；fence wait 先识别 device-removal sentinel，并以有界健康轮询复查 device reason。config-aware pre-device bootstrap 在第一次 device probe 前固定 DRED/debug layer/GPU-based validation policy；final executable 导出由 Agility header 驱动的 SDK version/path，构建系统把同一 vcpkg 包的 Core/SDK Layers 部署到 executable-relative `D3D12/`，不依赖宿主系统 DLL 版本恰好匹配；`enableDebugLabels` 映射到 `ID3D12Object::SetName()`；D3D12MA allocator 已支撑 committed/backing/placed buffer/texture/sampler resource path，`GetPlacedBufferRequirements` / `GetPlacedTextureRequirements` 通过 D3D12 resource allocation info 暴露 public requirements，copy/readback helper 通过内部 command list + fence 等待执行 buffer/texture upload/readback；blocking copy batch 先做整批 preflight，再用一个 direct command list、一次 execute/signal/wait 完成，active frame 内显式拒绝且失败无部分执行；`duct_test_d3d12_resource_draw`、`duct_test_d3d12_frame_graph_barriers`、`duct_test_d3d12_forward_pipeline`、`duct_test_d3d12_real_model_e2e`、`duct_test_d3d12_ray_tracing_unsupported_or_smoke` 与 `duct_test_d3d12_hidden_multi_target_presentation` 是真实 GPU gates | 不含完整 03e global/frame/transient allocator、native acceleration-structure storage/build owner、dedicated async transfer/readback queue、shader-visible bindless product table、深度格式 copy/readback 和完整 screenshot/image-diff/perf gate；submit 后 resource/bind group/pipeline last-use progress 控制 destroy/free 延迟释放，常规复用只等当前 frame slot recorded fence；全队列 flush 只保留给显式 `WaitIdle()`、teardown 和获批 retirement drain safe point；隐藏 1/4-target、repeated-follower resize/retirement gate 已在 validation + GPU-based validation 路径通过，`multi_window_lab` 同配置 100-cycle scripted soak 完整回收 5 个窗口资源且无 device removal；`DUCT_RHI_ENABLE_D3D12` 关闭或非 Windows 时 target 不构建 |
| **rhi-dispatch** | 🟢 | 116 | `unit/rendering` | 中立 dispatch target，唯一拥有 public `CreateDevice` / `EnumerateAdapters` / `AdapterSupportsPresentation` 定义；当前分发到 Vulkan 具名工厂；D3D12 选项开启时分发 adapter 枚举、presentation 查询和 present-capable D3D12 device 创建到 `duct_rhi_d3d12` | Windows dispatch 静态链 Vulkan + D3D12 backend；`DUCT_RHI_ENABLE_D3D12=OFF` 时 D3D12 分支返回 explicit disabled，不 silent fallback |
| **networking** | 🔵 | 542 | `unit/networking` | wire-scoped runtime id、PacketWriter/Reader 小端 codec、single-endpoint loopback transport、`PropertyHints::Replicated` | 无 socket、session、RPC、prediction、interest management；replication pilot 独立在 `duct_replication` |
| **replication** | 🟡 pilot | 1679 | `unit/replication` + `integration/replication` | reflection-driven schema、announce identity reconciliation、full snapshot encode/decode、capture/apply pure functions、SimulationDomain system 壳、loopback Transform host→client e2e | N2 pilot，不是完整 multiplayer stack；无 delta、spawn/despawn、real transport/session、prediction、authority/security policy |
| **post-processing** | 🟡 v0 | 1004 | `unit/rendering` | `PostChain` 拥有 TAA、CAS、曝光、Bloom 和 Tonemap 的 prepare/build/retire；输入 scene-linear HDR，输出 ViewportTexture ACES UNORM 或 swapchain sRGB。曝光使用手动 EV 或当帧自动测光，ACES 在 shader 内完成，shader 不写 sRGB encode。bind group/sampler lifetime 经由 `gpu_runtime::Runtime`。`duct_postprocess` 不包含 Forward | 无后处理 registry / 任意 callback；GTAO 归 Forward 管线 |
| **frame-graph** | 🔵 RF-09 foundation | 3845 | `unit/rendering` | builder-only pass 注册、使用 RHI 公共 `rhi::ResourceState` 的 compile plan、resource lifetime intervals、barrier synthesis、queue sync plan、conservative alias plan、pass culling diagnostics、debug dump、imported output final-state policy、explicit history resource initialization policy、持久 BLAS/TLAS 外部导入、AS build/read 与 scratch hazard；执行按 live execution plan 调 pass callback，并在 live pass 前/图末尾消费可解析的纹理、缓冲和原生 AS 屏障；`CreateTexture/CreateBuffer/CreateAccelerationStructure/CreateScratchBuffer` 声明 API 返回 `Result<ResourceHandle>` 并拒绝局部可判定 invalid desc | 真实 GPU allocator/residency/physical aliasing reuse和 async queue execution 仍归后续；unbacked transient texture barrier 或 queue sync point 现在显式 `InvalidData`，不是 silent no-op |
| **gpu-runtime** | 🟡 RF-10 closure + CV-3 sync batch | 4115 | `unit/rendering` | `gpu_runtime::Runtime` 是唯一 GPU lifecycle / descriptor / upload / readback ticket / retirement owner；Application/Forward pipeline/RenderResidencyManager 通过 runtime 创建、上传、消费和退休 buffer/texture/bind group/sampler；legacy upload ticket 语义保留；move-only `gpu_runtime::UploadBatch` 显式 Begin/Queue/Submit/Consume/Abort，拥有 queued CPU bytes，以复用的单个有界 staging buffer 分块提交缓冲区与贴图（默认 64 MiB，限制暂存区而非资源总量），每块同步等待，全部完成后才整批 Resident，任一失败则整批 Failed；upload diagnostics 分离 direct writes/staging copies，并报告 blocking submit count/wait ns/max copies per submit；upload ticket 继续支持 logical staging-ring accounting、staging-copy GPU-retirement proof 或同步 copy 完成 proof、direct-write visibility proof、non-coherent flush range proof、padded rowPitch texture copy 和 consumed-ticket leak exclusion；allocation/sampler records 等待 token retired 后才复用；descriptor diagnostics 覆盖 global/frame/transient/bindless-table/sampler-cache scopes，bind group update/retire 同 handle 由 runtime write token 串行化 | 当前 batch 仍是单队列同步 submit/wait，不是 backend-executed async transfer/readback queue；persistent mapped physical staging ring、shader-visible bindless product path、dedicated async transfer queue、depth/stencil texture upload、virtual texture streaming、live sparse/tiled binding、ray tracing execution 和 live defrag relocation 仍未实现 |
| **camera** | 🟡 v0 | 391 | `unit/camera` | CameraComponent、ProjectionType enum reflection、CameraSystem、editor mutable accessor 注册；FindActiveCamera 与 CameraSystem 共用 priority / SceneEntityId 稳定排序，无持久身份的 runtime 相机保留 index 排序 | 无 camera stack、render target binding、viewport policy |
| **gpu-upload** | 🟡 v0 | 327 | `unit/rendering` | Resource-facing upload request builder；MeshResource 到 GPU mesh buffer request 的 glue，实际创建/上传/消费/retirement 交给 `gpu_runtime::Runtime` | 不是生命周期 owner；材质/纹理/environment 更完整导入策略仍由 render assets / render residency / importer 承担 |
| **render-assets** | 🟢 RF-10 新增 | 157 | `unit/rendering` | `duct_render_assets` 定义 typed render-asset：`geometry/geometry_asset` (geometry vertex/index layout) + `material/standard_pbr_material` (StandardPBR color-space 与 explicit fallback resource)；依赖 `duct_core` + `duct_resource`。Forward 支持政策（model/double-sided/alpha）不在此层 | 只有 StandardPBR + geometry 两种 asset type；其它 material model / skinned mesh / procedural asset type 未实现 |
| **render-residency** | 🟢 RF-10 + CV-3 transaction | 2578 | `unit/rendering` | `duct_render_residency::RenderResidencyManager` 是唯一 GPU mesh/texture/material/environment typed render residency owner；完整 mip 链上传，逐槽 sampler/UV transform/texCoord 持久化；sampler 由 MaterialRecord 按实际描述从 GPU Runtime 缓存获取/退休，默认三线性并按已启用上限开启至多 16x 各向异性，显式 glTF filter 优先；texture residency key 包含 resource handle + color-space policy（无 slot 标签；MR/AO 同资源共用 Data 表示）；material GPU layout 校验 texture/sampler handle、StandardPBR color-space，不执行 Forward 支持政策；move-only upload transaction 限制同一 manager 只有一个活动事务，Forward prepare 把 mesh/texture/material/environment resolution 全部加入该事务，新 record 保持 Uploading，batch 成功后统一 Resident，submit failure/abort/RAII destruction 逆序销毁并撤销 map publication；非事务调用不能绕过活动事务；records 统计 resident byte metrics、failed upload accounting、device-lost invalidation 和显式 shutdown destroy order | streaming eviction/residency policy、virtual texture streaming、BLAS/TLAS residency records、compaction/readback metadata 仍是后续；当前 residency 只覆盖 mesh/texture/material/environment 四类 |
| **ui-theme** | 🟢 | 873 | `unit/ui_theme` | `EditorGraphite` 是正式 Editor/Project Manager/fixture 共用的唯一 source/runtime token 源；拥有 opaque font binding、semantic icon roles 和 generated role contract；不依赖 native UI | theme persistence and user-authored themes are future work |
| **editor-framework** | 🔵 | 5298 | `unit/editor_framework` | reflection/edit context、selection、CompositeCommand（顺序 Apply、逆序 Revert、失败补偿）、command/input/document/session registries、settings、Perspective / Top / Front / Left / Right 相机状态、显式 focusDistance 与共享相机轴向，Left / Right 沿 ZY 平面镜像平移、正交高度缩放导航，以及 native chrome coordination | 不拥有 menu/pane registry、dock topology 或 workspace persistence；正式 menu/pane composition 与 layout owner 位于 app-private product workspace，keymap 编辑 UI 仍待后续 |
| **editor-documents** | 🔵 | 1513 | `unit/editor_documents` | SceneCommandContext（ICommandContext Scene 实现）；CreateEntityCommand（构造期稳定 SceneEntityId、失败回滚、undo/redo 同身份）；CreateMeshEntityCommand（调用方分配 SceneEntityId + MeshRenderer AssetId、强回滚 Apply、Undo 销毁）；ReparentEntityCommand（稳定 id + sibling-order + before/after local，保持世界变换）；SetTrivialReflectedPropertyCommand；SetTransformCommand（带父矩阵 world↔local TRS + undo/redo）；DeleteEntityCommand（Create 捕获 root SceneEntityId + move-only SubtreeSnapshot，Apply destroy、Revert restore、Redo by ID） | 场景文档 source/save/dirty 由 editor-app 的 SceneDocument 所有；Delete undo/redo 不经过 Serializer，未登记组件在 Create 阶段失败，SceneWorld 后续预检失败时也不增加命令历史。产品选择经 Replace/Toggle/Extend 模式及目标列表统一更新，Ctrl 切换、Shift 并入（Hierarchy 为可见范围）；Delete 从整个选择集只删无选中祖先的根，工厂先按兄弟位置降序排序并捕获全部快照，多根打包为一个撤销步。正式 Delete 键路径为 Workbench event → BindingRegistry → action/default command → CommandRouter → CommandStack；文本 capture、Inspector merge gesture、活跃 gizmo session 均只消费不执行，成功后才剪枝失效 selection。Create Box 产品路径经 `CreateMeshEntityCommand` + Viewport LMB；Create Empty / Empty Child、Set Parent / Clear Parent、三个 local Reset 已经 router → coordinator → 文档工厂接产品菜单与快捷键；多对象 gizmo 按 Median / Active / Individual 轴心冻结选中根的 before-world，以一个 Transaction 和 CompositeCommand 撤销；顶栏 Import 与 Workspace Ctrl+Shift+I 已经 ProductSurface::QueuePaneAction → AssetBrowserSession 的现有 Import intent / Apply 路径接通，目标为 Asset Browser 当前 Content 目录；不依赖面板焦点，modal / NameEdit 阻断；对话框与导入落点待人工验收；视口 / Hierarchy 右键复用顶栏的描述构建与命令执行，router 在 RMB 待定期间保持 capture 与 Absolute 指针并丢弃阈值内移动，超过 6px 位移、导航键或滚轮后才进入 Relative 并路由给相机，产品依右键目标调整选择，行 Create 只含 Empty Child，Selected / Row 菜单打开时标题取 Hierarchy 投影行 label 或 N objects；Material/Blueprint/Graph 文档 post-E6 |
| **editor-tools** | 🔵 | 506 | `unit/editor_tools` | ToolManager；ITool；SelectTool（activation-only）；CreateTool（activation-only，`"create"`）；GizmoToolBase（parentWorld TRS helper，observation-only）；TranslateTool/RotateTool/ScaleTool（调用 Gizmo，填写 GizmoObservation） | SelectTool 仍是 activation-only。产品 Viewport 点选由 editor-app `ViewportPicker` 经 `RequestSelection` 写入；Create 的 Viewport LMB 由 `SceneEditCoordinator::PlaceBox` 写入 `CreateMeshEntityCommand`。框选仍未实现。Gizmo 预览/commit 由 editor-app `SceneInteractionSession` + `ObserveGizmo` 拥有 |
| **editor-widgets** | 🔵 | 7989 | `unit/editor_widgets` | 有正式消费者的 Duct-owned Button、PanelHeader、Row、Toolbar、Scrollbar、Window Chrome、`28` 高 Floating Tool Window compact Chrome、modal、compact divider、raised/inset surface 与 Inspector section relief；公开 canvas recipe 使用稳定 `Id` 并返回本帧 typed interaction | 零消费者 cursor widget、project card/row、badge/status/shell/pane/viewport overlay 已在 UL-13 删除；组件不拥有 controller、filesystem、dialog 或 page state |
| **editor-surfaces** | 🔵 | 22663 | `unit/editor_surfaces` | 正式 Project Manager、Global/Context Toolbar、Scene pane-local surfaces、Asset Browser、Console、Output Log 与 planned workspace-host foundation 的无状态绘制；正式入口为 `ProductSurface -> pane-local surface`，surface 返回 owning typed intents。Scene Viewport 绘制 Single / TwoColumns / TwoRows / Three / Four 的各 cell 输出，布局与每 cell 投影选择返回 intent，active 边框使用 theme 色；Output Log surface 绘制 store 预过滤后的条目与可见行窗口 | 旧绝对布局 `EditorWorkspaceSurface` / `EditorSceneWorkspaceSurface` / `editor::workspace::Layout` / Work Tray root wrappers 已删除；Material/Animation 工作区未实现，早期 typed surface 原型已删除，顶部 Workspace Tab 保留并显式 Unavailable；Profiler 已接真实 CPU/GPU 数据，surface 返回运行时选择/缩放/暂停结果，历史归 editor-app，CPU Hotspots 未实施，人工视觉验收待完成；Workspace Host/Column 仍是 planned/test-only，不得称 real product consumer |
| **dgui** | 🔵 CV-5 dependency closure | 12068 | `unit/dgui` | 唯一 Duct-owned native drawing facade：frame/window scope、stable ID、布局/命中/focus/disabled、popup/modal、canvas rect/line/text/icon/image/multicolor fill/filled circle/outline circle/filled ellipse/cubic Bezier/filled convex polygon（显式 rotation、segment、thickness 与严格凸顶点合同）、font/texture handle resolution、transform/orientation gizmo、input capture 和 Result/error contract；typed input snapshot 暴露文本输入占用、Enter/Tab/Up/Down 等类型化键、修饰键、screen-space pointer position/delta 与 backend-neutral 单帧 scroll delta，由产品层解释快捷键、拖拽和滚动行为；transparent input style 可显式绑定正文与 placeholder 颜色；CV-5 将 raw style stack 与 raw item interaction 分别集中到两个 private adapter，产品 style 值只来自 Duct theme/descriptor，public draw/result 失败语义保持；单帧 semantic target probe 可记录真实 hit rect / native vertical scrollbar thumb logical geometry；main-viewport resize presentation 为 Linux SDL custom chrome Product UI Host 提供唯一 native presentation seam；`AuxiliaryHostWindowScope` 以 stable id/placement/minimum/chrome inset 表达正式 Editor Floating Tool Window；native owner 由全生产树默认拒绝的 checker 锁定 | docking 与 text input/IME 是点名 host 锁定，不自研替代状态机；`imgui_internal.h` 仍在 3 个顶层 private implementation 与 1 个 internal header 中，未来可继续物理收口但不构成 public 泄漏；不拥有 resize 事件分类、平台 owner 或 Project Manager/Content Browser/Console workflow |
| **editor-project** | 🔵 | 1253 | `unit/editor_project` | CreateProjectFromTemplate：完整 preflight 后在同父目录 owned staging 内 atomic 写空 scene / engine.toml / .ductproj，经 `LoadProject(path)` 验证，再以 atomic no-replace directory rename 作为唯一 commit point；失败只清理 owned staging，cleanup failure 作为 related error；显式 legacy policy 暂时兼容预存在空目录且不删除调用方根目录/ACL；项目模板不生成机器本地 workspace 布局；ProjectIndex 以稳定 ProjectId 为 key，提供 versioned text load/save atomic IO、upsert/remove/set-state，缺失 index 返回空、损坏格式返回 Err，remove/set-state 对不存在 ProjectId 返回 `FileNotFound`，save 拒绝无效 entry state | 数据/IO 已由正式 Project Manager product session消费：Create 显式要求 missing target，Open/Import/Scan/Remove/Reveal/reset进入产品路径，Favorite/Refresh仍只有controller API；正式模板仅`empty-project`。Application handoff由editor-app/bootstrap拥有；Workspace内项目热切换、per-project registry隔离和完整模板管理未实现 |

> LOC 列为 2026-09-18 同批 LF 重枚举的对应模块目录 `.h/.cpp` 行数；`platform` 行不含
> `startup-presentation`（其行单列），两者不重复计入 engine 总量。

**工具与入口（非 engine/LOC 表）**：

- `duct_runtime`：独立开发 Runtime。显式 `--project` 启动严格读取项目默认场景，从项目配置的 SceneEntityId 建立内存相机，并加载显式 dev manifest 的项目资源；不依赖 Editor 的资产目录。
- `duct_editor` + `duct_editor_app`：编辑器入口与 L12 装配层，当前能运行 editor workspace render path 和 Project Manager render path；`EditorRenderPath`
  通过 backend token + DGUI frame/canvas 组合 ScenePreview/viewport texture/frame-graph 边界，`Workbench`
  协调 `DomainSession`、`ProductFrameSnapshot`、`ProductStyleSheet` 和
  `ProductSurface`，后者驱动正式 pane tree 并在 UI finalization 后提交 intents。
  支持 `--project <path>` / `--engine-resource-root <path>` / `--pm-visual-preview` / `--pm-visual-preview-scenario <id>` / capture-sync typed `--pm-visual-preview-target <id>`（preview/capture 参数 dev-only）；Windows executable 已嵌入同时含 legacy `true/pm` 与 modern `PerMonitorV2, PerMonitor` 的 process manifest，integration-only `--diagnose-process-dpi-awareness` 在 bootstrap/SDL/HWND 前无窗口验证真实 executable resource 与 effective context；
  `EditorBootstrap` 决策启动模式：`--project` 先形成 owned candidate，coordinator 进入 Workspace 状态后
  才校验项目；无参数启动进入 Project Manager；项目校验失败进入 Project Manager 并显示 startup error。
  无参数、startup-error 与 dev-only
  preview scenario 都经 app-private `editor::project_manager::SurfaceRoute` 调用唯一 `editor::project_manager::DrawSurface`，
  共用产品 backend/DGUI/UI runtime 路径（`EditorGraphite` fonts、raster icon atlas、opaque texture
  handles）。正式 route 拥有真实 ProjectIndex-backed product session，执行 finalized intent 后的
  Create/Open/Import/Scan、owner-window async Browse、Reveal/Remove和显式reset；dev-only preview route才
  使用deterministic mock catalog/handler。Open/Create通过one-shot owned typed request携带ProjectId、
  canonical native path和origin并请求退出；Manager Application完整析构后bootstrap coordinator加载
  manifest并校验path与ProjectId identity，再把canonical path与expected ProjectId传给Application；
  Application在自己的manifest reload后再次比较身份，匹配后才创建Platform/Workspace。bootstrap validation
  failure把原ProjectId和typed error交给新的startup-error Manager；direct CLI失败不伪造recovery origin。
  coordinator 在 CLI/Project Manager 两条 Workspace 候选路径、manifest validation 之前解析产品
  engine resource root 并创建 `StartupSession`；session 以固定 800×450 DIP visual spec 和 repo-run
  1x/2x/4x JPEG/font loose bundle 消费 `duct_startup_presentation`。manifest 的 Unicode `Project.name` 先更新
  observer product model，再由紧邻 transaction emission 单点发布；presentation capability/update/close
  failure 只产生可追踪 warning 并转 headless，不修改真实 transaction。Windows Workspace 的 hidden
  Presented → `Show(NoActivate)` → event/resize settle → matching post-show Presented → Ready 由 Application
  独立拥有，terminal snapshot 才 close/join presentation；presentation observer 不拥有 Application/RHI。
  新Manager在首次内容投影前将对应recent entry更新为Missing/Corrupt，
  index-save failure作为原handoff error的related error保留。runtime fatal error直接传播。workspace/manager在DPI scale变化时要求
  backend/runtime显式重建，不能复用失效font/texture handle。
  UI0 已删除旧的 `--dev-empty-workspace` 空 workspace 试跑入口；project workspace 启动加载/创建项目默认场景，
  Save 到达 document/source 边界后显式要求 SaveAs，不静默写默认路径；
  File -> Save 项目默认场景 atomic replace 写出；Edit 菜单/Ctrl+Z/Ctrl+Y 接 `CommandStack`；
  dirty document close 通过 `Workbench::OnCloseRequested()` 委托 `DocumentController` 扫描 registry dirty document 并 defer 到 pending close state，Workbench 下一帧显示 `EditorDirtyDocumentDialog`（`StructuredModal` shell），pending 期间阻断背景命令输入，Escape/Enter 分别映射 Cancel/Save，Cancel/Discard/SaveAndClose 显式处理，保存失败不退出；OS 关机来源（`EventType::Quit` → `CloseRequestOrigin::OperatingSystemShutdown`）不进入交互确认，改走 `DocumentController::RequestOperatingSystemShutdown`：能无对话框保存则保存，异步写盘返回 Defer，无法静默保存时放弃未保存修改并 Proceed；
  `ProductSurface` + product projection/dispatch 接线，E7.5 产品 caption/menu/toolbar/status chrome 走认证 widgets；
  正式 Workspace 使用 project-scoped `editor_workspace.json` 保存 Accepted product state；启动首帧前由
  `Workbench` 加载，缺失/损坏时使用 deterministic Scene default，坏文件不改写。Workbench 拥有
  唯一 Frozen Pane Registry 与 `editor::workspace::Session`；`ProductSurface` 求解 Geometry、绘制
  Viewport / Tool Station、调用 Immediate Dock View，并通过五个 typed Provider 收集 Pane intent。
  Session 使用同一 Candidate 生成 Preview 与 Commit，原子 remap Scene anchors / RecoveryAnchor，并以
  revision + dirty 拒绝 stale commit。Close / Show / Reset、Window 菜单、splitter 与单 Pane Dock 已走
  同一 Session。Main/Left/Right/Bottom roots、Viewport/Pane Dock 与 Bottom Strip 控件已经进入正式产品
  路径。固定 `Tool Station | Left? | Main | Right?` 状态/Geometry、Bottom Strip coverage、Local/Outer
  scope 和 exact schema v7 已进入当前实现；Tool Station 不再保存 placement，旧 schema 不迁移。Outer Side
  Dock 与 Bottom Strip coverage 的原子联动、Local `24 x 24`、Outer/Bottom 状态 Target `32 x 32`、统一
  `40 x 40` hit rect 已通过 focused 自动 Gate。正式 Editor 的 100% / 125% / 150% 可见交互人工 Gate 尚未
  完成，因此自动合同已闭合，但仍不得宣称视觉与平台交互已人工签收；
  InputSystem 接线；`ViewportController` 独占稳定视图槽位、布局/active、每视图相机、渲染模式、尺寸和网格参数，并比较加载/上次保存的持久化基线；相机只提供 const 读取，写入入口建立有效性保证；Session 的 `AcceptedState` 只含工作区状态，Workbench 在保存边界显式组合 codec 的 `PersistenceState`，关闭仅保存脏状态；Workbench 按 slot 累积导航输入，同批跨视图滚轮分别消费，RMB 捕获固定原槽位；相机显式持有 focusDistance，投影切换围绕同一观察点并按 vFOV 换算正交高度/透视距离，Frame Selected / Home 同步距离，v7 缺字段回默认并拒绝 Side；Four 默认为 Perspective / Top / Front / Right，Left / Right 网格均为 ZY；surface 的 typed Projection 与 RenderMode 在 dispatcher 映射，空 intent 直接返回；一次 pane 绘制复用已验证的布局和文字测量，控件绘制和 chrome 命中共用控件矩形；Surface 绘制要求 DGUI Context，只有标准 dropdown 路径；ContextIconDropdown 的投影与渲染模式文字 / 固定布局 SVG trigger 共用 18 logical px 行，布局 trigger 不随预设变化，trigger 与候选项均无 tooltip，Viewport 区域 trigger 与 SelectPopup 使用目录登记的半透明背景、无长下划线，候选行高 24，布局菜单右锚定且候选项仅显示分格 SVG，Play / Pause / Stop 占位已删除；画面输入路由与同帧 gizmo 前建立 active；正交深度为 [-farPlane, farPlane]，投影与拾取同源，gizmo 显式接收 orthographic；`EditorRenderPath` 在 EndFrame 后采样 selection ids、Extract 前复制进 `ViewRequest.objectMask`，保留每 view 的 shading，并只应用这些 runtime adapter policy；device-lost 后 preview environment residency rebuild 诊断仍是后续硬化项；`ChromeController` 从 chrome widget 返回的 button/caption rect snapshot 构造 OS hit-test provider；bootstrap-lifetime `SettingsSession` 作为 Project Manager 与 Editor 共用设置的唯一进程 owner；
  Viewport 分格 splitter 已接入 TwoColumns / TwoRows / Three / Four；Controller 按布局保存比例，
  临时捕获值实时更新几何，松手 / 双击才经 dispatcher 提交并参与脏比较，取消不持久化。
  capture 只由 Controller 实时手势裁决，pane 只保留几何，区域排除共用 ContainsSplitter；
  指针 / 比例锚点按位移计算，原地松手或返回按下位置不污染精确脏比较；反馈消费明确命中轴
  和当前几何，Workspace / Viewport 的中心线共用 editor_widgets::DrawSplitterFeedback。
  Four 中心同时调两轴，DGUI ResizeAll primitive 映射双向光标；splitter 命中和捕获优先排除
  点选、gizmo、放置、拖放、右键、active 与导航。workspace schema v7 保存各布局比例及 renderModes[4]，v6 回默认；
  Global Toolbar 的 Play / Simulate / Stop 经 Workbench → DomainSession → IApplicationControl 请求；
  tabs 后分隔线右侧为 Play／Simulate 两个纯图标切换按钮（Success 绿色／Info 蓝色），
  短 tooltip 按内容收缩；
  当前运行项换 Danger Stop、另一项禁用，
  无下拉、构建配置或独立 Stop，runningMode 只投影 DomainSession 的实际模式；
  Workbench 在 HandleEvent 交出捕获的游戏输入，统一恢复鼠标、ReleaseGameInput，再提交 Stop；
  ViewportInputRouter 独占 captureWindow，Application 不保存同义状态。主辅窗口使用既有
  managed-window adapter 调用真实 Window 的相对鼠标能力；Simulate 不捕获游戏输入。
  Workbench 统一原生指针交接，Absolute 失败保留待释放窗口责任并清空 held keys；Relative
  失败通过已有会话错误 Modal 展示，保留未捕获的会话。实际 OnCloseRequested 在 Defer 前
  释放输入，Cancel 不重新捕获；Game repeat 与 release 共用 owner，不进入 Native UI。
  CommandRouter 统一只读 admission，Hierarchy / Inspector 投影本帧 Play 世界与冻结的选择；
  无游戏相机时 Play active 使用 DomainSession 会话观察相机，不改编辑机位；生效即捕获，
  Shift+F1 释放、点击重新捕获、Esc 停止，Alt+G／Alt+S 与按钮一样切换。观察相机通过现有
  navigationInputs／ResolveInput／spectatorNav 驱动，捕获事实替代导航 RMB 门槛，事件
  Consumed 不进游戏 Input；游戏相机仍 InputOnly。Play 画面不显示常驻操作提示，
  已进入 Relative 的 RMB MouseMove 与 Play 捕获一样在 HandleEvent 累计，避免 UI 按键
  队列推迟鼠标响应；共用同一 mouseSensitivity / Tick，不增加 Play 倍率。
  activeSlot 会话中冻结；Play active 排除 grid/objectMask，Simulate 保留，均不画 gizmo。
  导航动作由 router 捕获槽位解析并只交给该槽位，无捕获才用 activeSlot；不复制输入解析器。
  渲染模式按稳定槽位持有，默认槽 0 Lit、槽 1/2/3 Wireframe；左上文字下拉与投影共用
  ContextIconDropdown / ViewportText，Show/Camera 只在 active 显示。设备能力统一投影到
  capabilities，缺能力禁用 Wireframe；存储值仍保留，UI 与 ViewRequest.shading 生效为 Lit。
  线框颜色直接来自线性 ColorRole::ViewportWireframe，不修改 Forward、grid 或 selection 接线；
  extent 变化使用既有 ViewportColor 重建 / retirement，未改渲染路径；
  ToolManager + Duct-owned gizmo/result seam 接线（overlay observation → coordinator session transaction）；Local gizmo 方向来自实体与父级的旋转链，不分解缩放后的矩阵；native seam 显式传递有符号轴向增量，显示矩阵下限不截断手势；uniform 按倍率保持非均匀初值比例，多选沿共享 delta；主实体 Local Scale 直接写入候选，轴向结果正数下限 0.001，重复 preview 不累加；
  Scene 的 Toolbox/Viewport/Hierarchy/Inspector/Asset Browser/Console/Output Log 已进入正式 pane tree；
  Output Log 由 `OutputLogStore` 拥有增量 recent-log 历史，经 `GetRecentRevision` /
  `ReadRecentDelta` 同步后再交给 pane surface；
  缺 real service 的能力显式 unavailable/disabled。Materials/Animation 顶部 Workspace Tab 保留既定
  视觉和产品入口，但 document/graph/timeline owner 未接入，不回退 Preview fixture。
  Profiler 页使用 Application 真实帧查询与 editor-app 自有历史，GPU Hotspots、Frame/Wait Timeline
  和共享主 viewport 已接通；CPU scope 页签与真实后端页面视觉验收仍待完成。
  Project Manager 是正式产品入口并使用 certified project rows、feedback/empty widgets、DGUI search、
  DGUI text fields、typed intents与自绘chrome。正式presentation来自真实ProjectIndex/product session；
  Create/Open/Import/Scan/Browse/Reveal/Remove、index repair和顺序Workspace handoff已进入runtime entry path。
  正式模板仅`empty-project`；Favorite/Refresh controller API尚未进入surface intent contract，Duplicate、
  Rename、Save as Template、Custom Template persistence、Template Folder和Delete Template未实现。
  File -> Open Scene / Save As 使用 owner-window async native file dialog
  和 `SceneDocumentController`；dirty Open Scene 会先进入 document controller 的 dirty decision state 并由 Workbench surface 显示，用户确认
  Save/Discard 后才替换 active document，Save As 会 rekey active
  document source/binding 并支持 project-relative 与 external absolute source。若后续新增第三个 standalone editor 产品入口，需要先抽 app-side
  UI render path lifecycle helper，避免继续复制 frame delta / DPI / BeginFrame / swapchain pass glue。
- `duct_editor_project`（`engine/tools/editor_project/`）：E6.4 项目模板服务，已在工具链层落地。
- UI0 已删除旧 `dgui_lab` 与 `ui_tool_shell_reference`。它们的 gallery、theme、visual budget、
  effect diagnostics 和 tool-shell brief 不再是当前代码库入口或新 DGUI 的兼容来源；新 DGUI
  由 engine 单测、正式产品 surface、dev fixture 交互复现、人工视觉验收和 boundary checker 验证；
  fixture 截图不定义产品样式。
- `native_chrome_lab`（`labs/native_chrome_lab/`，需 `DUCT_BUILD_LABS=ON`）：真实 OS/native window
  chrome validation lab，独立 `ApplicationDesc::renderPathFactory` 注入 `RenderPath`。
  支持 `--mode native`、`--mode custom`、`--dirty`、`--dpi-warning`，使用 engine-side
  `ChromeController` 初始化 `platform::Window` chrome mode、提交 custom chrome hit-test provider，
  显示 client hit-test、maximize action owner 与当前 SDL video driver，并通过 render path close seam 验证
  dirty close guard route；不依赖 `editor-app/**`。
- `rendering_lab`（`labs/rendering_lab/`，需 `DUCT_BUILD_LABS=ON`）：E7.6 Rendering Lab
  shell，独立 `ApplicationDesc::renderPathFactory` 注入 `RenderPath`，只依赖
  engine 侧 application/core/RHI/frame-graph 装配。当前提供 Clear Screen、PBR Material
  Spheres、Grid Line Pipeline 三个 screen 描述；实际渲染路径仍只是 swapchain clear/present
  foundation，PBR spheres 与 grid line pipeline 尚未毕业为真实 GPU 管线或产品路径能力。
- `duct_asset_importer_core` / `duct_asset_importer`：glTF/GLB 走私有 cgltf 1.15（MIT）；材质 slot 保留源索引，扩展 texCoord 优先。源包以 2 MiB 缓冲流式暂存并单次 SHA-256，保留 v1 指纹。唯一贴图按任务并行解码、生成 Mip、压缩与序列化，槽位共享编码字节。CLI 可跳过 xatlas；超出单页细化预算时保留源 UV 并告警。
- `duct_asset_database`、`duct_asset_manifest_io`：离线工具链支撑库。
- 反射探针渐进预览保持 FP16；最终结果由 `render_runtime::ReflectionCubeEncoder` 在现有 FrameGraph/GPU Runtime
  路径执行 GPURealTimeBC6H Quality，输出 BC6H UF16 / DRFL2，再走既有 ProjectAssets 写盘与采用。
  尾 mip 各占至少一个块，DRFL1 明确要求重新生成；engine 不依赖 tools 的 texture_codec 或 DirectXTex。
- Editor Lightmap 默认 `Auto`：Vulkan / D3D12 启用 `supportsInlineRayQuery` 时选硬件路径，
  否则选软件 BVH，不加载硬件 shader；硬件执行失败不会自动重试软件。支持
  `DUCT_LIGHTMAP_TRACE_BACKEND=auto|hardware|software` 与请求级覆盖。光追几何用每批至多
  1,048,576 三角形的 BLAS 跨帧构建，TLAS 独立提交并在 trace 前退休构建帧。软件路径、
  atlas 格式和单页 receiver 准入不变。两套求交共用 MASK 覆盖函数，独立只读缓冲保存
  去重后的 mip-0 线性 8-bit Alpha；MASK 参与遮挡和二次反弹，receiver 仍只收 OPAQUE，BLEND 排除。
- `duct_texture_codec`（`tools/texture_codec/`）：唯一 DirectXTex CPU 编解码入口；当前真实消费者为材质/环境导入和 Asset Browser 后台缩略图，GPU fixture 与 CPU 质量参考复用同一实现。探针产品发布走 GPU 编码；engine 不依赖它。

---

Editor 的 Frame Selected / Frame All 已经通过 CommandRouter 的独立 LambdaCommandHandler
接入菜单、右键和 Workspace 的 F / Home。包围盒计算位于 ViewportPicker 同文件，复用网格解析，
Selected 与文档命令共用公共 FilterSelectedRoots 后纳入子树；没有网格的对象以其 LocalToWorld 平移作为点并入包围盒。
FrameViewportScene 显式接收 ViewportFrameScope::Selected / All；Selected 的空列表不移动相机。
Router 的 Frame 可用性与执行复用 SceneEditCoordinator::SelectedSceneIds，不再各自转换选择身份。
ViewportController 保持 yaw / pitch，按当前视口 FOV 定位，最小半径为 1 米；导航捕获时不执行。
Hide / Unhide All / Isolate / Lock 经同一命令注册表与 SceneEditCoordinator 接入，
Hide / Isolate / Lock 复用 SelectedSceneIds。coordinator 持有 hidden / locked SceneEntityId 集合，
不写场景、不进撤销栈，DocumentLifecycle 清空；删除后保留 ID，Undo 恢复同一 ID 时仍保留状态。
Hide 只隐藏直接选中项并经 SelectionController 移出选择；Isolate 保留选中根及其子树。
EditorRenderPath 经 Workbench 读取 hidden，填入 ViewRequest.hiddenSceneEntityIds；Capture 将其
构建到可跨帧复用容量的隐藏集合，候选收集与 SceneRenderer 借用该集合，
与 ViewportPicker 共用 scene::IsMeshVisible，统一组合 MeshRenderer::visible 与隐藏过滤，
沿用 HiddenByAuthoring。ViewportPicker 直接借用 coordinator 的 hidden 和 locked 两个集合，
Create 放置路径不受影响。Select All / Invert 跳过 hidden；Hierarchy
投影读取集合，眼睛 / 锁 intent 转发 coordinator，隐藏或锁定的行仍可从层级选择。

RenderSceneSource 的候选数组、RenderItemBatch 与 VisibilitySet 容量按 (WorldId, OutputId) 归还和复用，
请求中消失的视图释放对应 CPU 容量；published frame 仍拥有独立数据，借用在下一次 Capture /
InvalidateFrame 失效。逐视图直接执行 ECS camera system 后检查 LastError，任一失败整批不发布；
每个参与世界的变换每帧只更新一次；各 view 可选择主世界或显式挂接的 Play 世界，以及 ECS /
外部相机。解除挂接失效全部已发布帧并释放对应 renderer 状态。

Application 已拥有独立 Play 会话和帧边界 Start/Stop 控制：场景整体克隆保留 SceneEntityId、
hierarchy、扩展 codec 与 unknown 组件；失败不发布候选。定步长只推进 Play 世界；无会话时由
ApplicationDesc.simulateMainWorld 显式选择是否推进主世界（Editor false，runtime true）。
EngineContext 暴露本帧只读 Play 世界和可选 WorldId。P1b 已接通 Toolbar、只读与输入捕获；
DomainSession 从运行帧取得 Application 控制接口，创建阶段不缓存空接口。只读 UI 保留
当前工具和冻结选择的标记，可操作性独立。Play 无游戏相机时使用独立会话观察相机，
生效即捕获并显示顶部操作提示，停止后编辑机位保持。实际产品上手验收仍在返工中。

## 第三部分：仍是 planned 的主要 feature 面

这些不是当前可以直接依赖的 runtime 实现。写计划时如果需要它们，必须显式拆出前置 foundation。

| 层 | planned / 未实现 feature |
|----|--------------------------|
| L12 | localization、debugging、真实网络 session/server/socket |
| L11 | sequencer、Asset Browser 的最终人工验收（项目资产目录、Refresh、Import/Reimport、Rename/Move、Trash/Restore 与多材质 Scene 创建/Undo/Redo/保存重开已接通并有自动化证据；Baked Reflection 按真实 Scene 归组、探针名展示，保存名录由查询 worker 读取，当前作者名由帧内投影叠加）、Material Graph / Animation / Console 的真实 owner、Profiler CPU scopes/Hotspots 与真实页面人工验收、完整 editor world、多场景 tab、Play Mode、viewport box selection、keymap.json IO；Linux 上的 Viewport 相机导航因相对指针模式 fail-closed 而降级为光标可见且在屏幕边缘停住 |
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
| **grid render pass** | 🟢 CLOSED E8 | 产品 grid 已迁到 `duct_render_overlays::AnalyticGridPass`：GLSL/HLSL + SPIR-V/DXIL shader package rows、只读 SceneDepth、Tonemap 后 ViewportColor load/store、per-backend pipeline validation、`ViewportController` theme-derived config 和 EditorRenderPath overlay install 已落地；旧 `editor_grid_overlay` CPU 产品路径已删除。`DebugDrawList` 仍是非产品 debug line accumulator | 后续可补 screenshot/image-diff/perf gate；不再是 E6 closeout 缺口 |
| **keymap.json IO / 可编辑快捷键** | 🔴 DEFERRED | §12.7 明确推迟（E6 范围外）。`EditorInputChord` 文本 round-trip 已落地；绑定编辑 UI、冲突报告、keymap.json 文件 IO 均未实现 | E7+ 中 keymap editor 批次 |
| **raster icon atlas runtime 接线** | 🟢 CLOSED E7.4 + generated mapping/source pipeline | `duct_imgui_backend` decode/upload/register 一张 atlas，`duct_ui_runtime` 以 packed texture id + generated manifest 初始化，editor/lab 产品路径都必须传 atlas descriptor + manifest；`EditorIconRole`、role metadata、role→atlas rect 由 `tools/ui_icon_atlas/build_editor_icon_atlas.py` 从 `resources/source/design/editor_icons.manifest.json` 和独立 source SVG 生成；generator 校验 role/class/source/size/alpha 并拒绝 `sourceRect`，输出 source hash + atlas hash provenance | 后续若要替换图标集，更新 source icon manifest 并重新生成 repo atlas + generated headers + provenance，不回退到字形编号路径、整图 `sourceRect` product entry 或 enum ordinal grid ABI |
| **单活动 SceneDocument / Open/SaveAs** | 🔵 PARTIAL E8 | 当前仍只有单活动 scene document；`SceneDocumentSource` 已区分 Unsaved / ProjectSceneFile / ExternalSceneFile，`DocumentId` 已支持 external absolute source identity；registry 已有 handle snapshot、count 和 stable-handle unregister，为未来多 document lifecycle 提供基础，但多场景 tab 不是本阶段验收项；platform native dialog async API、Project Manager owner-window Browse/Import/Scan Folder、document Open Scene command 和 Save As command 均已接入各自正式 runtime route。Open Scene 先加载到临时 world、rebuild scene indices、构造 document identity 并通过 registry preflight 后再提交 live world/document 替换；dirty active document 时产品路径先进入 Workbench Save/Discard/Cancel modal guard，底层 controller 默认仍拒绝 dirty open，只有用户确认 Discard 后才使用显式 replace-dirty policy；close veto 扫描全 registry dirty document，active Save enable 仍只看 active document；Save As cancel 是非错误状态，成功后 rekey active document source/binding | 多 tab、dirty document switch UX、非 defaultScene 场景管理仍是后续批次 |

---

## 第四部分：已实现但会继续承重的缺口

**3D 纹理基础**：Vulkan 与 D3D12 支持未压缩线性 `Texture3D` 的普通/placed 创建、完整 mip
链采样、逐 mip storage 绑定和带 Z 区域的阻塞/录制上传；同一描述可用于 FrameGraph placed
transient 与跨帧 history。尚无 3D 附件、纹理间拷贝或直接回读，尚未接入体积雾产品管线。

这些不是"没有"，而是已有 v0/地基切片，后续相关功能推进时必须先硬化。

| 缺口 | 当前事实 | 什么信号出现时必须补 |
|------|----------|---------------------|
| **固定步长 simulation execution domain** | ✅ 已实现：`GameClock` / `FixedStepAccumulator` 已有；`SimulationStep` 单例、`Velocity` 组件、`VelocityIntegrator` 系统、`SimulationDomain` 均已落地；game loop fixed-step 循环通过 `SimulationDomain::Step(fixedDt,tick)` 驱动真实 simulation 系统；`scene::MarkTransformDirty` 自由函数作为 dirty 协议单一事实源；双域 handoff 测试端到端验证 | 做 physics、gameplay、network N2 replication 时通过 `SimulationDomain::RegisterSystem` 接入，不再往 Application runtime state 硬塞 scheduler 特例 |
| **ECS Scheduler 并行化** | 顺序 scheduler 已落地，access metadata 和 buckets 已有；不调用 JobSystem | 系统数量/成本上来，或 worker-backed ECS execution 成为需求时 |
| **Editor 写回与保存** | ✅ 已实现 v0：Inspector 经 framework `SetTrivialReflectedPropertyCommand` + mutable registry + `PropertyInfo::SetRawValue` 写回 trivial property 子集；命令以 `SceneEntityId` 寻址并复用 `WriteReflectedProperty`，Transform 写回先 preflight dirty 条件再写值并标 dirty；CV-2 已补 CreateEntityCommand 与 ReparentEntityCommand，稳定身份跨 undo/redo，改父级经 SceneWorld owner 恢复会话内 sibling order，命令执行进入同一 dirty/save-point 路径；Create Box 经 Toolbox/Shift+C 武装 `CreateTool`，Viewport LMB 与 construction plane `Y=0` 求交后每次 click 新建 `CreateMeshEntityCommand`（正式 `kEditorBoxMeshAssetId` / `kEditorBoxMaterialAssetId`），Execute 成功后 `SelectionSource::Create` 自动选中且 Create 保持激活；Ctrl+Z/Ctrl+Y 接 `CommandStack`，命令合并必须带显式 `CommandMergeKey`，保存成功 `MarkSavePoint()`；project mode 启动加载 `Project.defaultScene`，缺失时创建 0 实体 initial-save `ProjectSceneFile` document 并把保存目标设为项目 default scene；Save 使用 `Project.defaultScene` 相对 content root atomic replace 写出（非断电级 durability）；Open Scene / Save As 通过 `DocumentController` 与 owner-window async native file dialogs 工作，dirty Open Scene 先进入 Workbench Save/Discard/Cancel modal guard，Save As 成功会 rekey source/binding；dirty document close 进入 `PendingCloseState` 并在 Draw 中显示 modal dirty decision surface，pending 期间阻断背景命令输入，SaveAndClose 失败保留 pending close 并阻止 quit；UI0 已删除 `--dev-empty-workspace` 临时入口；Save 不静默写默认路径而是显式 SaveAsRequired；正常无参数启动进入 Project Manager | Create Box 已接 Toolbox/Viewport 产品路径；Create Empty / Empty Child、Set Parent / Clear Parent、三个 local Reset 已经 router → coordinator → 文档工厂接产品菜单与快捷键；多对象 gizmo 按 Median / Active / Individual 轴心冻结选中根的 before-world，以一个 Transaction 和 CompositeCommand 撤销；顶栏 Import 与 Workspace Ctrl+Shift+I 已经 ProductSurface::QueuePaneAction → AssetBrowserSession 的现有 Import intent / Apply 路径接通，目标为 Asset Browser 当前 Content 目录；不依赖面板焦点，modal / NameEdit 阻断；对话框与导入落点待人工验收；Delete 的任意组件子树快照、事务恢复、命令与产品接线只在 Editor 重写进入可编辑 Hierarchy 时同批交付；多场景 tab、dirty document switch UX 和非 trivial editor value model 仍需后续扩展 |
| **Project manifest / Manager workflow** | 🟡 已实现 v0：`.ductproj` v1、`ProjectId`、项目内`engine.toml`、Application `/project` mount、runtime/editor `--project` / `--engine-resource-root` 和 editor defaultScene open/save/save-as；正式Manager已接真实ProjectIndex/empty/index-error、Create/Open/Import/Scan/Browse/Reveal/Remove/reset，真实副作用只在finalized action后执行；Scan Folder 使用 product-owned 状态机、Application JobSystem、cooperative cancel、generation/index revision guard 和主线程 atomic index draft commit，扫描期间原按钮切换为 Cancel Scan；Open/Create经携带ProjectId/path/origin的one-shot typed request与Manager完整teardown进入owned Workspace candidate，coordinator manifest validation得到expected ProjectId，Application独立reload并二次比较后才启动Platform/Workspace；bootstrap validation失败按原ProjectId回写Missing/Corrupt，CLI失败不伪造recovery，index-save failure保留为related error；合法launch不因index-save warning被阻断；neutral shutdown disposition 与 Workbench `DiscardTransientState` 映射已落地，settings写入收敛到shutdown commit point；`RunEditor`/coordinator seam 已使用 closed `WorkspaceRunOutcome`，consumer 能把 typed startup failure 的 gate ID + 原始Error送回PM，只有PM-origin带recovery，连续失败不泄漏旧状态，外层Err保持fatal；真实 `RunEditor` 已向 Application 交付 startup writers，消费 typed gate-18 completion，并在 pre-ready terminal failure 上选择 `StartupFailed` 后有序 teardown；CLI/PM→Workspace 已在 manifest validation 前创建 product `StartupSession`，从 resolved resource root 消费专用 loose assets，并由 Windows deferred-show readiness 在匹配 visible Present 后关闭 presentation；headless/Immediate readiness、产品 native asset/DPI 路径和双 backend handoff 均有自动证据 | Workspace内项目热切换、per-project registry隔离、Favorite/Refresh surface contract、完整project settings/templates仍是后续工作；folder scan 仍是 coarse operation status，不提供逐文件进度百分比；正式可见 Splash 的视觉/focus/黑白帧人工门、真实 150% PM gate、installed asset staging 和 Linux native presentation 尚未完成 |
| **Networking replication pilot** | 🟡 已实现 N2 pilot：reflection schema + announce + full snapshot + SimulationDomain system 壳，经 loopback 验证 Transform host→client 和 skip announce 负向路径 | 需要真实多人功能时补 delta、spawn/despawn、transport/session、prediction/reconciliation、interest management、authority/security policy |
| **Environment lighting / SP-B+C** | ✅ 已实现可见 v0：RHI/Resource/Vulkan foundation 支持 HDR texture formats、TextureCube、mip/layer copy 和显式格式 texture upload；Resource/Scene 已有 `.ductenv` 与 `EnvironmentComponent`；Scene Renderer 已有 `RenderEnvironmentSystem` 和 environment bind group set=2，typed environment residency record 由 `duct_render_residency::RenderResidencyManager` 拥有 cubemap/irradiance/prefilter/BRDF LUT GPU 资源；内置 BRDF LUT、Poly Haven demo environment、CPU IBL baker provenance、skybox pass 和 scene shader IBL 分支已接入；texture readback 公共合同与 golden 基础已落地（RHI `ReadBuffer`/`CopyTextureToBuffer` + deterministic 逐字节 readback + clear-to-color golden smoke）；`test_gpu_real_model_e2e` 已把 spec §10 环境 golden 接入真实 DamagedHelmet，覆盖 skybox readback、IBL 开关、roughness/prefilter LOD sweep 和最终 presentation smoke；`duct_test_d3d12_real_model_e2e` 覆盖 D3D12 真实模型产品路径 | 编辑器项目导入及 Inspector 指派 HDRI 已接通；depth/compressed readback、更完整的 image-diff golden 仍是独立后续批次 |
| **Irradiance volume capture / data** | 🟡 产品路径已接线：Scene v6/v7 / DIRV v3、格子中心网格、八面体 tile 与全局＋局部体积集合（最多 32）；Preview 执行核心/外圈各 16²×2 重定位、外圈 64² Sky 和 32²×2 传输；Final 复用完整 Preview GPU 结果、offset/有效性与外圈，只做 64²×1（含几何）；传输跳过无效核心，保留固定 tile/offset/valid=0；24/18/12 face、三批复用、32 B 统计、跨轮 GPU 数据与完整轮交换不变；采集前检查合并 atlas 产品/设备上限，residency 检查实际设备上限 | 主视口与 Play 共用 GI 消费路径；显式 `--project` 启动的开发 Runtime 可加载已产出资源；真实接收点 p 决定体积归属，有效黑色/不支持样本不回落到粗网格；查询核、几何分类与重定位规则本轮不改。Preview 只进视口；Auto Preview 默认关闭、会话内有效，永不发布；只改反射探针时保留 GI：Preview 复用当前 Preview GI、Bake 复用新鲜完整 Final GI（内存或已发布）；需要 GI 时显式 Bake 可续接同输入完整 Preview，全部已发布阶段新鲜时手动 Bake 强制完整重烘；Final 后重新采集反射，再经 ProjectAssets/WriteSession 单事务发布/采用；Clear/Undo、保存重载、创建/Inspector/Show 已接线。本轮自动证据见 `build/verification/lighting-preview/verification.md`；Vulkan 严格零告警仍受既有 OBS loader 告警阻断，Release 人工交互与新流程 Sponza 端到端耗时未验收；不将已有 Local 有效范围扩大为全场景验收 |
| **Frame Graph 图编译器** | RF-09 foundation 已让 compile plan 拥有 lifetime/state/barrier/queue/conservative-alias/culling/debug/history/AS-scratch contract，并按 live execution plan 执行；RF-11.2 后 transient physical allocation、physical aliasing、aliasing barrier 和持久化 transient pool 已实现：`BuildPhysicalizationPlan` + `Physicalize` 通过 RHI placed resource 分配真实物理内存，Forward concrete pipeline 拥有 `TransientResourcePool` 并跨帧复用，`Execute` 发出真实 aliasing barrier；Forward 产品路径已将 SceneColor/SceneDepth 声明为 transient，因此默认 scene frame 的 physicalization plan/allocations 非空，placed texture、pool submit/abort/retirement 与 aliasing barrier 不再是 no-op；forward/post pass 使用 `RenderingTransitionPolicy::External`，当前 backed texture/backbuffer 和有物理 handle 的 buffer/scratch/transient barriers 由 FrameGraph 通过 RHI `TransitionResources` 执行；`duct_test_d3d12_frame_graph_barriers` 覆盖 D3D12 barrier path | AS native backing/barrier execution 和 async queue waits/signals 仍未完成；ViewportColor 因 editor UI 跨帧采样语义继续保持 imported persistent |
| **GPU memory / descriptor scaling** | Vulkan backend 的 explicit descriptor pools 已支持有上限增长；D3D12 backend 有 D1 minimal bounded descriptor storage（view/sampler heap + generation/non-zero fence retirement）和 RF-11 resource/copy/draw slice，但还不是 03e 完整 allocator；Vulkan production GPU allocation policy 已收口到 backend-private `vulkan::GpuAllocator`，并暴露 memory budget、DeviceLocalHostVisible、buffer-device-address、backing/placed seam、placed-resource requirements query、non-preferred heap placement diagnostics 与 pressure escalation；D3D12 allocator 记录 D3D12MA metadata/budget capability 与 residency-risk placement diagnostics，并支撑 committed/backing/placed buffer/texture/sampler public resource path 和 placed-resource requirements query；RF-11.2 已增加 `duct_render_transient_runtime`，通过 concrete pipeline-owned pool 把 FrameGraph transient texture/buffer physicalization 接到 RHI placed-resource seam 和 GPU Runtime ledger；RF-10 后 `duct_render_residency` 是唯一 GPU mesh/texture/material/environment typed render residency owner，CV-3 让 Forward startup 的 typed residency 通过显式 transaction 合并到一次 blocking copy batch，整批完成后才发布 Resident，失败则整批回滚；`gpu_runtime::Runtime` 是唯一 GPU lifecycle/descriptor/upload/readback ticket/retirement owner，提供 deterministic budget provider、memory pressure levels、runtime descriptor/upload/sampler-cache/bindless-table pressure diagnostics、upload submission diagnostics、render residency eviction-request signal，以及 RHI committed/backing resource ledger 与 GPU Runtime pool/descriptor/ticket/transient-suballocation ledger 的 split leak reports；RF-10.10 已命名 future seams：DeviceAddressable/GPU virtual address capability、acceleration-structure/scratch domains、BLAS/TLAS residency records、compaction/readback metadata、texture compression block layout、streaming mip range、virtual/tiled texture handles、sparse/tiled 独立 allocation strategy、defrag relocation record 和 setup-time unsupported diagnostics；runtime upload 支持 padded rowPitch texture copy，当前仍是单队列同步批处理执行 | 大量资源、compressed/depth texture upload backend execution、shader-visible bindless product path、product debug UI、virtual texture streaming、live sparse/tiled page binding、ray tracing execution、live defrag relocation、streaming eviction/residency policy 出现时 |
| **Save/Prefab 上层格式** | Serializer v7 和 SceneEntityId 已落地；v6/v7 用自描述 component record，未知组件无损直通（`LoadReport` + `UnknownComponentStore`）；仓库没有历史 record-order scene 资产集，v5 文件不兼容 | 需要 prefab override、save delta、runtime dynamic entity persistence 时 |
| **Editor Platform（E6/E8 spine）** | ✅ 已实现 v0：Editor Platform Foundation（主题/Workbench composition root、Document/Command/Viewport/Chrome/Settings sub-owners、command/document/input registries、session/nav-tool/debug-draw/gizmo helpers/tools/transaction）已落地；close seam、scene document controller Open/SaveAs、window chrome policy、analytic grid 与 editor selection GPU silhouette 已接到真实产品路径，PARTIAL 项见"E6 partial/deferred 项"小节 | selection silhouette 的自动合同与真实 Editor 可见外轮廓人工 gate 已闭合，遮挡边仍待单独视觉签收；keymap IO、viewport box selection、多场景 tab 等缺口仍须按各自批次推进 |
| **ImGui viewport owner 内部状态模型** | 🟡 已实现并承重：`engine/ui/imgui_backend/imgui_viewport_owner_internal.cpp`（1,854 行）是 multi-viewport 生命周期的真实产品路径，M1 认证已通过。但其中 846 行（46%）是单个 `ImGuiViewportOwner::Impl` 结构体定义，成员函数实现直接写在结构体作用域内；嵌套的 `ViewportRecord` 有 20 个字段，混合窗口所有权、presentation target/retirement ticket、last-known 几何量与四个独立布尔状态，其中 `borrowed` / `borrowedWindow` / `ownedWindow` 三元组合**可以表达无效状态**（`WindowRef()` 每次调用重新推导）。另有 14 个 ImGui 平台/渲染回调转发器为纯样板。对比：结构健康的同类 owner `vk_presentation_owner.cpp`（1,671 行）是 49 个平坦方法，**已复核判定不需要拆分** | **编辑器 UI 重写批次必须先处理**：把 `ViewportRecord` 提取为独立类型并消除无效状态组合、14 个回调转发器移入独立 TU、`Impl` 成员函数实现移出结构体定义。当前不动的原因是 UI 重写会重新决定 viewport 所有权模型，提前拆有返工风险；但**新 UI 不得在现状之上继续堆叠 viewport 状态**。 |
| **本地并行构建稳定性** | 当前本地 agent gate 使用 `debug-msvc-vcpkg-ninja`，严格 GPU gate 使用独立 `debug-msvc-vcpkg-ninja-gpu` 树并由 canonical `debug-gpu` test preset 消费；MSVC 路径真实失败时可用 `debug-clangcl-vcpkg` 做 compiler-sensitivity fallback。NMake preset 已移除，长命令使用 `run_with_watchdog.ps1` | Ninja 在当前会话真实失败或停滞时保留具体 host/tooling 证据；不得通过 ad-hoc NMake generator 绕过。CPU、GPU、Debug benchmark 与 Release benchmark 都必须由正式 Ninja preset 驱动 |

---

### Scene Duplicate / Copy / Paste / Cut

SceneEditCoordinator 持有进程内、跨文档保留的共享子树剪贴板。Copy 不改场景、dirty 或撤销栈；
Cut 先捕获，删除成功才替换剪贴板，Copy / Cut 均可重复使用；Undo Cut 恢复原 ID / 名称 / Tag。
Duplicate 追加到原父级且保留 local；Ctrl+V、Edit 和 Hierarchy 的 Paste 全部顶层，
保持复制时世界位置。剪贴板只保存共享快照和复制时根的世界矩阵，不记录来源或父级。
视口右键 Paste 由 surface slot 发出带可选落点 intent；菜单打开时冻结拾取命中点或 y=0
构造平面交点，无落点则原位粘贴。复制时根的世界原点平均值与 gizmo Median 共用计算，
整批平移到落点并放到顶层，保留旋转、缩放与相对位置，复用同一 Paste 工厂。
Box、资产拖放及视口 Paste 的构造平面落点在 DomainSession 内共用一处私有函数。
左键点选与右键上下文拾取共用 BuildViewportPickRequest，统一排除会话隐藏与锁定对象；
近处隐藏对象不挡住后方可见对象的选择和表面落点。构造平面求交不读取隐藏或锁定集合。
Duplicate / Paste 共用 InstantiateSubtreeCommand 与
SceneWorld 原有的原子恢复路径，Redo 保持创建时的 ID / 名称 / Tag 决定；根名称从快照读取，
在目标场景及本批名称中空闲则保留，冲突才取最小空闲 `.NNN` 编号，
无名根及子级名称不变。逐实体 Tag 在目标场景与本批尚未占用时保留，否则省略；
Redo 的 Tag 冲突仍返回错误。Duplicate 选择原选择集的 ID 映射，Paste 选择新根。
四个命令已接 Edit 与共用右键描述表、Workspace Ctrl+C/V/X/D；与 Delete 共用
Hierarchy / Viewport 焦点、文档及选择快照检查，文本编辑沿用原生输入拦截。

### Hierarchy 实体重命名

Hierarchy 的 F2 与 Edit / 视口 Selected / Hierarchy Row 菜单通过 ProductSurface 开始就地编辑。
编辑目标使用 SceneEntityId，草稿、聚焦请求和文档代次由 HierarchyUiState 持有；投影将字段借给
行输入框。开始编辑展开祖先和场景根，并消费现有滚动偏移定位到行。Enter / 失焦提交，Esc 取消；
目标删除或文档切换静默结束，失败保留草稿并重新聚焦，完整错误进入 Output Log，
Hierarchy 意图分发继续本帧并返回 Ok。SceneEditCoordinator 去掉首尾空白，
空名或名称不变不产生撤销步；RenameEntityCommand 保存 before/after 名称，支持 Undo/Redo，
无名对象可往返，不使用 merge key。

## 第五部分：数据快照（客观，可复核）

> **LOC 统计口径（agent 复核前必读）**：本文件所有 LOC 一律采用 **LF 口径**，等价于 Unix
> `wc -l`：每个 U+000A 换行符计一行，文件末尾无换行符的 trailing 行不计入。
> PowerShell 的 `Measure-Object -Line` **不等价**：无尾换行的文件会被多计 1 行；早期
> 2026-09-05 及更早的 LOC 数字混用过该口径，已废弃。
> - ⚠️ **不要用 `(Get-Content $f).Count` 或 `Measure-Object -Line` 统计**；也不要直接对
>   `ReadAllText() -split "`n"` 的 segment 数当行数（末尾 LF 会多出一个空 segment）。
> - 权威复核（Linux/Bash 可直接复现）：`wc -l $(find engine -name '*.h' -o -name '*.cpp')`。
> - PowerShell 复核用下方的 LF split 计数；Python 可用 `p.read_bytes().count(b"\n")`。

- `engine/` 自写代码：**179,835 LOC**，**926** 个 `.h/.cpp` 文件（2026-09-18 同批重枚举）。
- 仓库 runtime/editor/tool/labs/tests/imguizmo/shaders 合计：**399,191 LOC**，**1,642** 个 `.h/.cpp` 文件（2026-09-18 同批重枚举）。
     - 口径拆分：`engine/` 179,835 + `editor-app/` 43,462 + `runtime-app/` 123 + `tests/` 159,820 + `labs/` 3,010 + `tools/` 9,197 + `extern/imguizmo/` 3,744 + `shaders/` 0。`extern/imguizmo` 是 vendored 上游库，纯用于离散差异计算时排除即可。（`labs/` 已于 2026-09-16 删除两个已过 admission 的 probe；本数字为删除后的同批重枚举值。）
- `engine/` 静态库 target：**40** 个（含 E6 新增：`duct_ui_theme`、`duct_editor_documents`、`duct_editor_tools`、`duct_editor_project`（位于 `engine/tools/`），E7 新增 `duct_ui_runtime`、`duct_dgui`、`duct_editor_surfaces`，RF-05~RF-11/E8 新增/硬化 `duct_render_core`、`duct_render_runtime`、`duct_render_pipeline_forward`、`duct_render_pipeline_forward_runtime_provider`、`duct_render_overlays`、`duct_render_transient_runtime`、`duct_render_residency`、`duct_render_assets`、`duct_gpu_runtime`、`duct_shader_system`，S1-D 新增 `duct_startup_presentation`；`duct_gpu_bridge` 已移除）。
- 其他静态库 target：`duct_editor_app` + 3 个 tool libs。
- CMake 可执行入口：**3** 个产品入口（`duct_runtime`、`duct_editor`、`duct_asset_importer`）+ **1** 个构建工具入口（`duct_generate_editor_box`，手动重建已入库的 editor box 资源）+ **3** 个 opt-in lab（`rendering_lab`、`native_chrome_lab`、`multi_window_lab`，需 `DUCT_BUILD_LABS=ON`）；`labs/modeling_lab/` 包含设计文档和独立浏览器建模原型，当前入口为 `studio/`、`r3/` 为历史参考，不构建引擎，不计入 CMake 可执行目标。
- 测试源码文件：**470** 个（`tests/` 下 `.h/.cpp`）。
- 快照日期：本文件于 2026-09-18 按 LF/`wc -l` 口径同批重枚举第一/二/五部分（按当日工作树文件统计）；此前 2026-07-26 / 2026-08-18 / 2026-09-05 的数值已由本批替换，不再逐行加总。

### 怎么自己复核这份报告（PowerShell，统一使用 LF / `wc -l` 口径）

```powershell
# engine LOC / file count —— 按 LF 计数（等价 wc -l）
$files = Get-ChildItem -Path engine -Recurse -File | Where-Object { $_.Extension -in '.h', '.cpp' }
$lines = 0
foreach ($f in $files) {
  $lines += ([System.IO.File]::ReadAllText($f.FullName)).Split("`n").Count - 1
}
"engine_files=$($files.Count)"
"engine_loc=$lines"

# 全仓库总 LOC（含 tests/labs/tools/imguizmo）
$total = 0
foreach ($r in 'engine','editor-app','runtime-app','tests','labs','tools','extern/imguizmo','shaders') {
  if (Test-Path $r) {
    $rf = Get-ChildItem -Path $r -Recurse -File -Include *.h,*.cpp
    foreach ($f in $rf) {
      $total += ([System.IO.File]::ReadAllText($f.FullName)).Split("`n").Count - 1
    }
  }
}
"repo_total_loc=$total"

# target list
rg "add_library\(|add_executable\(" engine runtime-app editor-app tools -g CMakeLists.txt

# engine/ 静态库 target 计数（口径：STATIC 实体，排除 alias/interface 与第三方）
(rg -n "add_library\(duct_[A-Za-z0-9_]+ STATIC" engine -g CMakeLists.txt | Measure-Object).Count

# planned docs with no CMake target
rg -n "^id:|^status: planned|^cmake_targets: \[\]" docs/architecture -g "*.md"
```

---

## 第六部分：如何使用这份报告

1. **它是"是什么"，不是"该做什么"。** 它只描述当前事实。
2. **判断 AI 计划是否靠谱**：计划依赖的模块在第二部分是真实/v0，还是第三部分 planned？
   依赖 planned feature 时必须拆前置 foundation，不要假装已经实现。
3. **下一阶段焦点（RF-11 之后）**：RF-05~RF-11 渲染基础闭环已落地（Forward pipeline / render_runtime / render_core / render_transient_runtime / render_residency / render_assets / gpu_runtime / shader_system / frame-graph industrialized planning/physicalization / VMA+D3D12MA allocator foundation / D3D12 resource-copy-draw-Forward product path）；后续渲染侧主轴转向 cook/pack runtime、post-chain、lighting/shadow/GI、GPU-driven/meshlet、tooling/golden/perf。
   Editor 侧：E6/E8 Editor Platform Foundation 已落地；E7+ 推进时先补仍存在的 editor closeout 缺口
   （keymap IO、viewport picking、多场景 tab），再推进
   E7 Platform Multi-Window / E8 Asset Browser / E9 Mouse Picking。
   低层侧：继续关注第四部分承重缺口，它们最可能阻塞 physics、gameplay、networking、resource/rendering 扩展。
4. **过期保护**：本文件数值日期与口径以顶部说明为准（本次同批重枚举 2026-09-18）。代码改了就用第五部分命令重新核对，不要盲信旧数字。

---

## 第七部分：E6 完成标准核实（已归档）

> E6 完成标准核实（§24，PR 10b audit；2026-06-24）已整体移入
> [`docs/archive/editor-e6/e6-completion-audit.md`](../archive/editor-e6/e6-completion-audit.md)。
> 归档内容保留当时结论，不代表当前 HEAD。

### Directional shadow implementation

Forward 支持显式开启的单方向光 4×1024 CSM；四个 Scene-owned shadow_depth_N pass 写独立 D32
transient texture，scene_color/transparent 通过固定四元素非比较最近点深度数组采样，默认关闭。
透视使用 λ=.8 实用混合分割，正交均匀四级（允许负 near），覆盖上限为 min(cameraFar, shadowDistance)。
shadowDistance 默认 100 m，按 view depth 淡出：有效 far>0 保持 90%～100% far，far≤0 用实际
覆盖区间末尾 10%；这是跨零不连续的分段规则。每级包围球含前一级
blend 段，半径按固定 1/16 世界单位向上取整；光源旋转仅由光方向决定、网格原点固定在世界原点，
球心按 2r/1024 对齐。上游 z 边界来自本帧全部投影者的真实世界 AABB 与接收球，下游来自接收球。
ShadowUniforms 为 368 B，包含各级 texelWorld/depthRange；336 B 处是阴影启用、采集噪声域和 TAA 相位，
352 B 处为半角正切、贴图尺寸倒数、尺寸和保留位。零直径使用手写 2×2 双线性比较；正直径用
16 点遮挡搜索、接收平面校正与 16 点 PCSS 滤波。TAA 时，视口 CSM 与局部阴影共用 64 步旋转，
相机抖动仍为八步；探针空间哈希不随帧改变。GPU Prepare 前按四级盒剔除，只准备可见并集的资源，
RecordShadow 只提交与本级正交盒相交的 caster，四级外的驻留项继续老化。
Scene shading 的 IBL 按环境是否启用执行，掠射角 N·V 夹紧为零也保留环境光，不再出现由该分支
突然关闭 IBL 引起的内拱黑带；Sponza 固定拱门机位在双后端、阴影开关两态有真实图像回归。
DirectionalLight schema 4 持久化光源视直径（以弧度存储、默认 0.53°）。v3 补默认值，v2
保持 opaque。shadowDepthBias / shadowNormalOffset 仍为 texel 单位、默认 1 / 1。GeometryPass 保留
创建期 shader package 值，首次开启阴影不依赖创建期 ShaderLibrary 的生命周期。
Editor 的 `Create → Light → Directional` 创建并选中带默认 DirectionalLight 的场景实体，
支持撤销/重做与持久身份回读；锚点固定为世界原点，有有效 Scene 视图时自动 Frame Selected，
初始光线朝 world −Y。方向只由 Transform 旋转决定，父级旋转参与，平移/缩放不影响光照。
Scene viewport 使用 36 logical px 太阳 SVG / 40 px 命中区，选中时显示一根沿真实光向的箭头；Show → Icons 为每视图会话状态，
Profiler / Play / Simulate 不绘制这些编辑标记。Inspector 勾选 `Casts Shadow` 实时开启，保存场景后保留。
Inspector 旋转输入显示 XYZ 度数并写回 Quaternion，编辑期间缓存欧拉角且只改当前轴，结束后刷新；灯色使用公共 RGB / HSV / HDR ColorPicker，
预览、确认的一次 Undo 与取消回滚由现有属性编辑会话持有。
Vulkan/D3D12 均支持 depth-only、OPAQUE vertex-only、MASK discard 和固定 descriptor array；数组
逐元素写入、越界拒绝，D3D12 连续分配并追踪全部元素。数学与整条双后端投影图像回归见
`test_csm_split_calculation.cpp`、`test_shadow_matrix_texel_snap.cpp`、`test_forward_transparency.cpp`。
性能和 Sponza 视觉验收与实现分开记录于 `docs/reference/rendering/sponza-gpu-baseline.md`，不由构建成功推断。

### Local light shadow implementation

Forward 的不透明、MASK 与透明队列通过 Shadow set 3 的 binding 5 读取同一世界级 D32 Atlas，
通过 binding 6 读取各视口独立上传的元数据；局部阴影与 CSM 可独立开启。Point/Spot 使用旋转
Vogel PCF，Rectangle 使用各向异性 PCSS；局部可见性只乘对应灯的直射贡献。Reflection 探针六面共享
按联合视锥规划的独立 Atlas，并读取新鲜 Lightmap；Irradiance 不消费局部灯或 Lightmap。
