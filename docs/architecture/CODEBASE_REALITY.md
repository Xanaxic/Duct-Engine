# Duct Engine — 代码库现状全景（CODEBASE_REALITY）

> 生成日期：2026-06-22
> **本文件直接从代码、CMake 目标、文件系统枚举得出，不从设计文档推断。**
> 目的：让维护者和 agent 一眼看清"现在到底有什么、什么是真的、什么仍只是设计"。
> 与 `MAP.md`（给 AI 的依赖图）不同，本文件是人读的当前事实快照。

---

## 一句话总结

当前仓库已有 **59,407 LOC / 427 个 engine `.h/.cpp` 文件**，`engine/` 下有 **25 个真实
静态库 target**。再加上 `duct_editor_app`、3 个工具静态库和 3 个可执行入口，项目已经从
"只会渲染场景"推进到：场景渲染、资源/序列化、ECS Scheduler、JobSystem、编辑器
Viewport/Hierarchy/可写 Inspector + 项目默认场景 Save、SimulationDomain、Project manifest seam、
networking N0+N1 地基以及 N2 replication pilot 都是真实代码。

仍然要警惕的认知陷阱：大量高层 feature 文档仍是 planned 设计稿。physics、runtime UI、
scripting、audio、runtime save system、terrain、PCG、blueprint 等仍没有 runtime 实现；不要从散文设计推断为
已实现契约。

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
     🟢 application(3591)     🟡 editor-app(入口+EditorRenderPath, app 侧 1524)
     🔵 networking(547)       🟡 replication(1686)
     🟢 tools: asset_importer / asset_database / asset_manifest_io
     🔴 localization          🔴 debugging

L11 编辑器
     🔵 imgui-backend(2138)   🔵 editor-framework(928)
     🔵 editor-panels(334)    🔵 editor-ui(449)   🔵 editor-widgets(21)
     🔴 sequencer

L10 蓝图/材质编辑器
     🔴 blueprint             🔴 material-editor

L9  运行时 UI
     🔴 runtime-ui            （注意：editor ImGui backend 已有，runtime UI 仍未实现）

L8  脚本
     🔴 scripting

L7  世界系统
     🔴 ai-navigation         🔴 terrain    🔴 ocean    🔴 pcg
     🔴 weather               🔴 audio

L6  游戏性系统
     🟡 camera(313)           🔴 physics    🔴 animation    🔴 save

L5  场景/渲染
     🟢 scene(2170)           🟢 scene-renderer(2148)    🔴 vfx

L4  资源/后处理
     🟢 resource(3825)        🟡 post-processing(471)
     🟡 gpu-upload(298)       🟡 gpu-resource-bridge(348)

L3  ECS/序列化
     🟡 ecs(1640)             🟢 serialization(2458)

L2 渲染 RHI
     🟢 rhi(1675)             🟢 rhi-dispatch(112)     🟢 vulkan backend(8462)
     🔵 d3d12 backend clear-slice(3803)
     🟡 frame-graph(850)

L1 核心地基
     🟢 core(16201)           🟡 jobs(1317)

L0 平台
     🟢 platform(1430)
```

**直观结论**：底层和中层已经有大量真实承重代码；高层玩法/工具链仍多为 planned。下一批计划如
果依赖 planned 模块，必须先补正规 foundation 或拆 batch。

---

## 第二部分：真实 engine 模块逐个定性

| 模块 | 状态 | LOC | 测试入口 | 它真正做了什么 | 已知简化 / 需要改 |
|------|------|----:|----------|----------------|-------------------|
| **core** | 🟢 | 16201 | `unit/core` + `unit/math` + benchmarks | 数学库、Result/error、日志、VFS、CVar、`.ductproj` Project manifest parser、内存分配/泄漏报告、稳定身份、反射 metadata、时间 primitive | fixed-step primitive 已有；`SimulationStep` 单例已落地；ProjectId/Project parser 是最小 seam，不含 project manager/template UI |
| **rendering/vulkan** | 🟢 | 8462 | `unit/rendering_vulkan` + GPU tests | Vulkan 1.3 backend、swapchain、command list、pipeline、bind group 到 descriptor set 映射、buffer/texture、Texture2D/TextureCube、Sync2、backend-private GPU allocator boundary；暴露 backend-neutral 具名 Vulkan 工厂、adapter 枚举和 adapter/window presentation 查询 | descriptor pools 有上限增长和预算诊断；allocator 仍用 raw Vulkan allocation；上传仍多为同步 submit+wait；无 VMA / pipeline cache；Texture3D/array texture public path 仍未完整接通 |
| **resource** | 🟢 | 3825 | `unit/resource` | AssetRegistry、ResourceRegistry、ResourceRef/Handle、同步 ResourceLoadQueue、mesh/material/texture/environment 资源；`.ducttexture` CPU-side format 支持 RGBA8、RGBA16F、R16G16F；`.ductenv` 保存 RGBA16F cube/irradiance/prefilter payload；demo HDRI 可由 CPU IBL baker `tools/generate_ductenv_from_hdr.py` 生成并写出 provenance sidecar | 无热重载、无异步、无依赖卸载追踪；project-level environment import/cook UI 仍未实现 |
| **application** | 🟢 | 3591 | `unit/application` | Application ownership、game loop、EngineContext、render path 装配、事件路由、JobSystem ownership、`ApplicationDesc::projectPath` / `engineResourceRoot`、项目 `/project` VFS mount、按 render-path requirement 挂载 `/engine` built-ins、ScenePreviewRenderPath options/external camera input | fixed-step loop 通过 `SimulationDomain` 驱动真实 `VelocityIntegrator` simulation system；project mode 使用项目内 engine config；clear/triangle/textured_quad 不要求 `/engine`，scene/editor 要求显式资源根；服务 lifecycle 仍可继续硬化 |
| **serialization** | 🟢 | 2461 | `unit/serialization` | BinaryWriter/Reader format v2、CRC-32、schema validation、stable reflection names、enum metadata/property 支持 | 无 v1->v2 migration reader；新增 persisted 类型必须走 stable literal |
| **imgui-backend** | 🔵 | 2138 | `unit/imgui_backend` | 自写 Dear ImGui RHI backend、font atlas、texture registry、platform input bridge | 只服务 editor v0；无 official SDL/Vulkan backend 依赖 |
| **scene-renderer** | 🟢 v1 | 2148 | `unit/rendering` + integration（含真实 glTF e2e） | ECS draw collection、RenderMetrics frame counters、PBR light v0、GPU mesh/texture/material/environment cache、RenderEnvironmentSystem、skybox pass、scene shader IBL set=2、CPU frustum culling；`integration/rendering/test_gpu_real_model_e2e` 把下载的 DamagedHelmet.glb 经 importer→.ductmesh→GPU→draw command 全链跑通，并通过 offscreen texture readback 验证 skybox、BRDF/material IBL、prefilter roughness sweep 和 DamagedHelmet 环境输出 | 无 LOD、instancing、GPU culling、Scene-owned visibility state；project-level environment import/cook UI、材质/纹理导入 e2e 待补；RHI texture readback/golden 基础能力与 real-model environment golden 已落地（见 rhi 行），更复杂的 screenshot/image-diff regression、post-process golden 仍是后续 |
| **scene** | 🟢 | 2170 | `unit/scene` | SceneWorld、Transform/Hierarchy/Name/Tag/EnvironmentComponent、SceneSerializer v5、SceneEntityId 双向 remap、Velocity/VelocityIntegrator pilot simulation system | prefab/override/save-delta 仍 planned |
| **platform** | 🟢 | 1430 | `unit/platform` + `unit/platform_sdl3` | SDL3 window/events/input/timer 抽象 | 多窗口/剪贴板/高级 editor platform 能力仍 planned |
| **ecs** | 🟡 v0 | 1640 | `unit/ecs` | EnTT World、EntityHandle、components、ECB、System access metadata、顺序 ECS Scheduler、SimulationDomain | Scheduler 不并行；`duct_ecs` 不依赖 `duct_jobs`；simulation/render 双域已拆清（SimulationDomain + render scheduler 各自独立，共享 World） |
| **jobs** | 🟡 v0 | 1317 | `unit/jobs` | enkiTS-backed JobSystem facade、job counters、ParallelFor、main-thread pinned jobs、显式 shutdown | ECS Scheduler/resource async 未接 worker execution |
| **rhi** | 🟢 | 1675 | `unit/rendering` | 后端无关 RHI device/resource/handle/bind group/shader bytecode/feature-profile 接口；`RHIConfig::preferredBackend`、`Backend::D3D12` 与 `ShaderBytecodeFormat::Dxil` 已是公共 contract；新增 window-decoupled adapter 枚举/默认选择、adapter/window presentation 查询声明、显式 adapter 创建签名和多观察者 device-lost seam；TextureCube 描述校验、mip bound、显式 copy region mip/layer/row-length 合同和 BindGroup update/bind layout 合同校验；texture readback 公共合同（`ReadBuffer` + `CopyTextureToBuffer`，同步工具/验证路径、tightly-packed v0、真实 layout snapshot/restore） | 完整 command/resource/draw backend 仍只有 Vulkan；公共工厂定义已收口到 `duct_rhi_dispatch`；启用 D3D12 时可枚举 adapter，并能创建 present-capable clear-only device；D3D12 真实资源/command/draw path（含 readback）显式返回 unsupported；depth/stencil、压缩格式、padded row-pitch readback 是已知后续缺口 |
| **rhi-d3d12** | 🔵 clear-present slice | 3803 | `unit/rendering`（dispatch + d3d12 adapter/dxc-blob/frame-fence/mapper/shader/descriptor-pipeline/device-lost-debug 覆盖）+ GPU integration clear / unsupported-resource gates | Windows-only `duct_rhi_d3d12` target；DXGI 枚举 adapter，填充 backend-neutral `AdapterInfo`（LUID/vendor/device id/type/memory/required feature），按非持久身份校验选中 adapter，并让 presentation 查询复用返回 `IDXGIAdapter1 + AdapterInfo` 的 selected-adapter resolver；backend-private `ResourceState`→`D3D12_RESOURCE_STATES` mapper 已按 buffer/texture 上下文拆分；DXIL shader module 校验 `DXBC` 容器，把 bytecode 复制进 backend-owned DXC `IDxcBlob` 后动态加载 `dxcompiler.dll` 提取 CBV/SRV/Sampler/resource + VS input reflection；D1 minimal bounded descriptor storage 拥有 CBV/SRV/UAV 与 SAMPLER shader-visible heap、free-list/generation/non-zero fence retirement；root signature plan 将 `UniformBuffer` 映射为 CBV table、`CombinedImageSampler` 拆成 SRV table + sampler table，并在 WARP unit test 中创建真实 root signature 与 graphics PSO；public D3D12 device 创建已接通 Win32 HWND 提取、D3D12 device/queue/fence、DXGI swapchain、RTV backbuffer、per-frame allocator/fence slot clear-present 和 resize clear integration；device-lost tracker 接入 clear-present/fence/present 失败路径，debug helper 将 `enableValidation` 映射到 D3D12 debug layer/DXGI InfoQueue，将 `enableDebugLabels` 映射到 `ID3D12Object::SetName()` | 不含真实 command list recording API、draw/PSO binding path、buffer/texture public resource path、完整 03e global/frame/transient allocator；当前 public D3D12 backend 只承诺 clear-present gate，feature profile 不暴露 bind group / sampler capability；resource/copy API 必须显式 unsupported，不能 fallback；clear-present 不再每帧 present 后全队列等待，仅在 frame slot 复用、resize、WaitIdle、teardown 时等待；`DUCT_RHI_ENABLE_D3D12` 关闭或非 Windows 时 target 不构建 |
| **rhi-dispatch** | 🟢 | 112 | `unit/rendering` | 中立 dispatch target，唯一拥有 public `CreateRHIDevice` / `EnumerateAdapters` / `AdapterSupportsPresentation` 定义；当前分发到 Vulkan 具名工厂；D3D12 选项开启时分发 adapter 枚举、presentation 查询和 present-capable clear-only device 创建到 `duct_rhi_d3d12` | Windows dispatch 静态链 Vulkan + D3D12 backend；`DUCT_RHI_ENABLE_D3D12=OFF` 时 D3D12 分支返回 explicit disabled，不 silent fallback |
| **networking** | 🔵 | 547 | `unit/networking` | wire-scoped runtime id、PacketWriter/Reader 小端 codec、single-endpoint loopback transport、`PropertyHints::Replicated` | 无 socket、session、RPC、prediction、interest management；replication pilot 独立在 `duct_replication` |
| **replication** | 🟡 pilot | 1686 | `unit/replication` + `integration/replication` | reflection-driven schema、announce identity reconciliation、full snapshot encode/decode、capture/apply pure functions、SimulationDomain system 壳、loopback Transform host→client e2e | N2 pilot，不是完整 multiplayer stack；无 delta、spawn/despawn、real transport/session、prediction、authority/security policy |
| **post-processing** | 🟡 v0 | 471 | `unit/rendering` | Reinhard tonemap pass、ViewportColor/editor path 使用 | 无 bloom、SSAO、TAA |
| **frame-graph** | 🟡 v0 | 850 | `unit/rendering` | builder-only pass 注册、显式 compile plan、基础资源声明校验、顺序执行 | 无自动 barrier、aliasing、pass 剔除 |
| **gpu-resource-bridge** | 🟡 v0 | 348 | `unit/rendering` | CPU resource 到 GPU resource 的 typed bridge 基础；texture upload 要求显式 RHI format，支持 tightly packed RGBA8/RGBA16F/R16G16F | 功能有限；padded rowPitch、staging ring、异步 GPU upload/resource async 仍未实现 |
| **camera** | 🟡 v0 | 313 | `unit/camera` | CameraComponent、ProjectionType enum reflection、CameraSystem、editor mutable accessor 注册 | 无 camera stack、render target binding、viewport policy |
| **gpu-upload** | 🟡 v0 | 298 | `unit/rendering` | CPU->GPU buffer/texture upload glue | 同步上传；无 staging ring |
| **editor-ui** | 🔵 | 472 | `unit/editor_ui` | PropertyRenderer 支持只读 + callback 可写重载，标量/vector/enum 展示/编辑 | 不直接写 ECS/Scene，不保存，不含 ECS/Scene 依赖 |
| **editor-panels** | 🔵 | 334 | `unit/editor_panels` | Hierarchy + writeable Inspector；panels 消费 framework `EditContext` / 命令栈 | 无 Gizmo、Asset Browser、多选编辑 |
| **editor-framework** | 🔵 | 920 | `unit/editor_framework` | ViewportPanel、EditorReflectionContext owning TypeRegistry + read-only/mutable component registries；EditContext/EditorSelection；EditorCommandStack/IEditorCommand + explicit merge key；SetTrivialReflectedPropertyCommand 按 SceneEntityId 写回 trivial property 子集；WriteReflectedProperty 统一反射写回与 Transform dirty preflight/mark 策略 | 仅 editor v0 seam；无资产浏览器/编辑器 world |
| **editor-widgets** | 🔵 | 21 | 间接覆盖 | editor widget target 骨架 | 目前几乎为空，后续 widget 家 |

**工具与入口（非 engine/LOC 表）**：

- `duct_runtime`：runtime executable。
- `duct_editor` + `duct_editor_app`：编辑器入口与 L12 装配层，当前能运行 editor render path；RenderPath
  保留 ScenePreview/ImGui backend/viewport texture/frame-graph 边界，editor state 已收进 `EditorHost`
  服务容器（theme/reflection/editContext、DockSpace、Viewport、Hierarchy/writeable Inspector、Save、Undo/Redo、
  viewport camera、editor-side event routing）。支持 `--project <path>` / `--engine-resource-root <path>`，启动加载/创建项目默认场景，以及
  File -> Save 项目默认场景 atomic replace 写出（app 侧 `editor_scene_file_io`）；Edit 菜单/Ctrl+Z/Ctrl+Y 已接
  `EditorCommandStack`，repeat keydown 不重复执行 undo/redo；无 project 启动进入 0 实体空场景且 Save 不可用。
- `duct_asset_importer_core` / `duct_asset_importer`：glTF/GLB import、sidecar、manifest/meta 输出。
- `duct_asset_database`、`duct_asset_manifest_io`：离线工具链支撑库。

---

## 第三部分：仍是 planned 的主要 feature 面

这些不是当前可以直接依赖的 runtime 实现。写计划时如果需要它们，必须显式拆出前置 foundation。

| 层 | planned / 未实现 feature |
|----|--------------------------|
| L12 | localization、debugging、真实网络 session/server/socket |
| L11 | sequencer、资产浏览器、完整 editor world、file picker/Open/SaveAs/多场景 tab |
| L10 | blueprint、material-editor |
| L9 | runtime-ui |
| L8 | scripting |
| L7 | audio、ai-navigation、terrain、ocean、pcg、weather |
| L6 | physics、animation、save |
| L5 | vfx-particles |

---

## 第四部分：已实现但会继续承重的缺口

这些不是"没有"，而是已有 v0/地基切片，后续相关功能推进时必须先硬化。

| 缺口 | 当前事实 | 什么信号出现时必须补 |
|------|----------|---------------------|
| **固定步长 simulation execution domain** | ✅ 已实现：`GameClock` / `FixedStepAccumulator` 已有；`SimulationStep` 单例、`Velocity` 组件、`VelocityIntegrator` 系统、`SimulationDomain` 均已落地；game loop fixed-step 循环通过 `SimulationDomain::Step(fixedDt,tick)` 驱动真实 simulation 系统；`scene::MarkTransformDirty` 自由函数作为 dirty 协议单一事实源；双域 handoff 测试端到端验证 | 做 physics、gameplay、network N2 replication 时通过 `SimulationDomain::RegisterSystem` 接入，不再往 Application runtime state 硬塞 scheduler 特例 |
| **ECS Scheduler 并行化** | 顺序 scheduler 已落地，access metadata 和 buckets 已有；不调用 JobSystem | 系统数量/成本上来，或 worker-backed ECS execution 成为需求时 |
| **Editor 写回与保存** | ✅ 已实现 v0：Inspector 经 framework `SetTrivialReflectedPropertyCommand` + mutable registry + `PropertyInfo::SetRawValue` 写回 trivial property 子集；命令以 `SceneEntityId` 寻址并复用 `WriteReflectedProperty`，Transform 写回先 preflight dirty 条件再写值并标 dirty；Edit 菜单/Ctrl+Z/Ctrl+Y 接 `EditorCommandStack`，命令合并必须带显式 `EditorCommandMergeKey`，保存成功 `MarkSavePoint()`；project mode 启动加载 `Project.defaultScene`，缺失时创建 root + light 最小场景并要求首次 Save；File -> Save 使用 `Project.defaultScene` 相对 content root atomic replace 写出（非断电级 durability）；无 project 启动是 0 实体空场景且 Save 不可用/显式失败 | 推进 Gizmo、多场景、file picker/Open/SaveAs/非 trivial editor value model 前需扩展为更完整的命令/场景资产管理模型 |
| **Project manifest seam** | 🟡 已实现 v0：`.ductproj` v1、`ProjectId`、项目内 `engine.toml`、Application `/project` mount、runtime/editor `--project` / `--engine-resource-root` 和 editor defaultScene open/save | 需要 project manager UI、模板、最近项目、运行时切换项目、per-project registry 隔离时 |
| **Networking replication pilot** | 🟡 已实现 N2 pilot：reflection schema + announce + full snapshot + SimulationDomain system 壳，经 loopback 验证 Transform host→client 和 skip announce 负向路径 | 需要真实多人功能时补 delta、spawn/despawn、transport/session、prediction/reconciliation、interest management、authority/security policy |
| **Environment lighting / SP-B+C** | ✅ 已实现可见 v0：RHI/Resource/Vulkan foundation 支持 HDR texture formats、TextureCube、mip/layer copy 和显式格式 texture upload；Resource/Scene 已有 `.ductenv` 与 `EnvironmentComponent`；Scene Renderer 已有 `RenderEnvironmentSystem`、environment bind group set=2、`GpuEnvironmentCache`、内置 BRDF LUT、Poly Haven demo environment、CPU IBL baker provenance、skybox pass 和 scene shader IBL 分支；texture readback 公共合同与 golden 基础已落地（RHI `ReadBuffer`/`CopyTextureToBuffer` + deterministic 逐字节 readback + clear-to-color golden smoke）；`test_gpu_real_model_e2e` 已把 spec §10 环境 golden 接入真实 DamagedHelmet，覆盖 skybox readback、IBL 开关、roughness/prefilter LOD sweep 和最终 presentation smoke | 继续推进时先补 project-level environment import/cook UI；D3D12 resource/draw parity、padded row pitch/depth/compressed readback、更完整的 image-diff golden 仍是独立后续批次 |
| **Frame Graph 图编译器** | 已有显式 compile plan 和 builder-only API，但仍按声明顺序执行 | 需要自动 barrier、transient aliasing、多 pass 剔除时 |
| **GPU memory / descriptor scaling** | Vulkan backend 的 explicit descriptor pools 已支持有上限增长；D3D12 backend 有 D1 minimal bounded descriptor storage（view/sampler heap + generation/non-zero fence retirement）和 clear-present gate，但还不是 03e 完整 allocator；GPU allocation policy 已收口到 backend-private `VulkanGpuAllocator`，但仍是 raw Vulkan allocation；upload path 仍是立即同步 v0，只支持显式格式的 tightly packed texture upload | 大量资源、padded texture upload、bindless、streaming、residency 出现时 |
| **Save/Prefab 上层格式** | SceneSerializer v5 和 SceneEntityId 已落地；仓库没有历史 record-order scene 资产集 | 需要 prefab override、save delta、runtime dynamic entity persistence 时 |

---

## 第五部分：数据快照（客观，可复核）

- `engine/` 自写代码：**59,407 LOC**，**427** 个 `.h/.cpp` 文件。
- 仓库 runtime/editor/tool 源码合计：**65,889 LOC**，**459** 个 `.h/.cpp` 文件。
- `engine/` 静态库 target：**25** 个。
- 其他静态库 target：`duct_editor_app` + 3 个 tool libs。
- 可执行入口：**3** 个（`duct_runtime`、`duct_editor`、`duct_asset_importer`）。
- 测试源码文件：**245** 个。

### 怎么自己复核这份报告（PowerShell）

```powershell
# engine LOC / file count
$files = Get-ChildItem -Path engine -Recurse -File | Where-Object { $_.Extension -in '.h', '.cpp' }
$lines = 0
foreach ($f in $files) { $lines += (Get-Content $f.FullName).Count }
"engine_files=$($files.Count)"
"engine_loc=$lines"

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
3. **下一阶段焦点**：当前环境光照 v0 已接入 runtime preview，GPU readback/golden 基础能力和
   spec §10 real-model environment golden 已落地；下一步应硬化 project-level HDRI import/cook UI、
   资源/descriptor scaling、更完整的 image-diff/post-process golden；地基侧继续关注第四部分的承重缺口，它们最可能阻塞后续 physics、gameplay、
   networking、editor 写回和 resource/rendering 扩展。
4. **过期保护**：本文件快照日期以顶部生成日期为准。代码改了就用第五部分命令重新核对，不要盲信旧数字。
