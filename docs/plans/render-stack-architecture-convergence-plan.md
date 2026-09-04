# Rendering 架构与分阶段执行计划

> Status: active staged execution plan；第一可实施 slice 为 R-1 / RF-13A。
> Baseline: `main @ 80faeb6845f6cf4deee0902aab6baedbc3890140`。
> 本文件替代此前仅有目标分类、缺少闭合实施入口的宏观计划；不声明目标 Renderer 已实现。
> Decisions: [ADR-0003](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md)，
> [ADR-0004](../adr/0004-asset-publication-and-render-resolution-boundaries.md)。
> 对照：[Asset Browser 执行入口](asset-browser-product-closure-plan.md)，
> [目标架构图](../reference/rendering/duct-render-stack-architecture.svg)，
> [联合审查记录](../reference/rendering/asset-rendering-review.md)。

## 1. 愿景与本轮裁决

Duct 提供完整官方渲染器，并使 Material/Shading、Lighting、Environment、Color、Reconstruction
与扩展效果具有正式变化路径。默认好用不等于强制某种画风。画风还取决于资产与美术指导，不能
用“采用某引擎必然只有一种画面”作为技术前提。

保持现有 Pipeline provider、RenderItemBatch、FrameGraph、GpuRuntime/residency 和错误合同。
不为一张图一次性建立 RenderScene manager、全局 resolver、全部 domain registry 与 plugin runtime。
先用真实产品 slice 验证边界；复杂算法按能力明确增加，不承诺从此所有功能都不动 RHI。

项目可以先执行 Asset Browser AB-1～4。Browser 不是本计划的子模块，GI/Mesh Shader 也不是它的
前置。两者在 import/artifact publication、resource version 与 preview 上共享合同。

## 2. 当前真实路径

```text
Application RenderFrameTransaction / RenderSetup / RenderFrameLifecycle
  → Editor or runtime adapter
  → RenderRuntimePipelineRegistry / RenderRuntimePipelineProvider
  → Forward RenderPipelineInstance
  → SceneRenderer extraction / RenderItemBatch / VisibilitySet
  → internal TraditionalGeometryBackend
  → FrameGraph + pipeline-owned transient physicalization
  → RHI submission / GPU retirement
```

代码依据：`render_core/render_pipeline.h`、`render_runtime/render_runtime_pipeline_registry.h`、
`pipelines/forward/**`、`scene_renderer/**`、`resource/resource_registry.h`。
当前已有 StandardPBR、indexed draws、HDRI/IBL、tonemap、Editor grid/selection；没有证据说明
RenderStackResolver、可变 GI、GPU-driven、Mesh Shader 或公共 Feature SDK 已完成。

`RenderOverlayMeshDraw` 仍携带 vertex/index buffers；它不是长期跨 geometry 的 coverage 合同。
`EnvironmentResource` 保存 environment/irradiance/prefilter cubemaps；BRDF LUT 是独立资源，
不能继续写成 `.ductenv` 内嵌 LUT。`GpuEnvironmentCache` 不是待重建的架构 owner。

## 3. 稳定职责，不按框机械建类

### 3.1 三组输入共同进入 Pipeline

```text
Scene → extraction / RenderScene data ───────────┐
Camera / View requests / output purpose ─────────┼→ selected Pipeline → FrameGraph
Build/cook compatibility + resolved policies ────┘
```

RenderScene 是 renderer-facing 世界状态；Pipeline 决定如何画；View 指定相机、用途与输出。
一个 Scene 可被多个 View/Pipeline 消费，但独立资产预览可使用隔离的 Preview scene。
View purpose 与 XR/multiview 配置是不同维度，不把 XR 当作所有 camera purpose 的替代项。

现有 SceneRenderer 是 extraction 起点，不通过再包一层薄类宣称完成 RenderScene。
Scene update snapshot 的不可变性、生命周期与 renderer-owned GPU 表示必须分别定义。
保持 ADR-0002：没有真实线程移交与资源完成证据，不把 Application frame transaction 随便搬走。

### 3.2 配置与解析时机

| 内容 | Owner / 生命周期 |
|---|---|
| RenderStackAsset | 项目技术组合与支持集合；真实资产出现时复用 AssetId 体系 |
| Quality profile | 平台预算与显式选择政策，不等于美术 look |
| Look settings/profile | 曝光/创意调色等参数；参数变化不无条件重 cook |
| Environment | Scene 内容/参数；按 view/volume 解析，不放进全局 stack |
| Cook compatibility signature | build target、实际版本和依赖的确定性签名 |
| ResolvedRenderStack | pipeline 创建时的不可变支持集合与路由政策 |
| Frame semantic bindings | 每图/每 view 的资源与有效性；绝不持久化 ResourceHandle |

Cook 打包的是目标平台需要的 variants；设备创建从中选可用组合；每帧在规则内选择 item/pass
route。三者不是一个 hash，也不是每帧重跑完整模块发现。资源流送导致物体变化不要求重建 stack。

### 3.3 扩展的正确粒度

- 一个模块可贡献 Scene processing、Shader/material、graph pass、tool/cook 和 diagnostics；
  不强迫全部继承一个 AddPass 基类。
- Geometry 区分 producer、deformation、submission 三轴；只实现当前需要的合法组合。
- Material model 按材质混用，涉及 source schema、编译、Shader variants、pass participation。
- Shadow 可按光源选择；GI/reflection 可混合，但必须定义覆盖与组合，不能假设全部直接相加。
- HDRI/Procedural 是 SkyModel 的产品选择；完整 Atmosphere 可额外提供 transmittance/aerial data。
- 共享服务按兼容 scope 去重，而非全局 singleton。两个相机的 HiZ 不得误用同一结果。
- public source API、stable binary ABI、动态加载分别裁决；runtime 动态加载仍禁止。

### 3.4 GPU 所有权

FrameGraph 管图内依赖、读写、barrier、transient 规划和执行。Persistent history/PSO/descriptor/
scene GPU state 由现有 pipeline/service/GpuRuntime/residency/RHI owners 持有并退休，必要时导入图。
不能因 graph Reset 就释放 GPU 在用的 persistent 对象；不能从一个 RenderFeature 私建第二套 barrier。

## 4. Semantic 的最低完整合同

新增 semantic 先回答：生产什么、谁消费、scope、数据表示、坐标/色彩、extent/sample、当前与历史
版本、validity、读写方式。数据表示可以是 texture、buffer、参数或受约束的 Shader sampling API。

必须固定的例子：

- Color：working space、scene/display referred、pre-exposure、alpha、render/output extent。
- Depth：device/linear、compare/reversed-Z、clip convention、MSAA resolve。
- Motion：current→previous 或反向、pixel/UV、jitter、无效像素、current/previous pose。
- GI：irradiance 与已乘 BRDF radiance 不可混用；probe query 不强制转成全屏纹理。
- History：view/pipeline/pass/config key、最近成功提交版本、初始化/失效原因；不是简单 frame-slot 下标。

生产者选择政策可在 create 时固定；本帧具体 handles 在 graph build 时绑定。顺序依赖须显式进入
图或 pipeline build 合同；不能假定现有 FrameGraph 已自动支持任意 DAG 排序、async queue 或所有
subresource hazards。每项能力须由真实 tests 证明。

## 5. 跨 Asset Browser 的唯一交接

共用 `.ductmeta` / project asset index / importer / artifact publication。Browser 不拥有 shader
layout 或材质 schema；Rendering 不拥有项目扫描与资产改名。

新 import 发布完整依赖集合，resource owner 在安全时机采用版本；已加载资源 reimport 可显式
ReloadRequired。未完成 live rebind 前，不能直接 Unregister/Register 后声称场景已换新资源。
RF-12 的 shipping pack 复用这些服务，不创建第二数据库或第二 Editor importer。

未来 Preview 请求携带资产版本、view purpose、recipe 与 look/output 配置，返回 UI 可消费结果。
其场景、任务调度、缓存、GPU retirement 有各自 owner。Browser 不暴露 Forward/private geometry。

## 6. 实施顺序与依赖图

```text
当前产品基线 ─→ AB-1 ─→ AB-2 ─→ AB-3（文件事务）
                        ├────→ AB-4（Scene authoring）
                        └────→ RF-12（shipping cook/pack）
当前产品基线 ─→ R-1 / RF-13A ─→ R-2（真实第二材质 + 最小组合解析）
                     └→ RF-13B/C（history、motion、temporal/output gates）
R-1 + 合法环境资源 ─→ R-3 / RF-14
R-2 + R-3 + 已实现 pass participation ─→ R-4 / RF-15 ─→ R-5 / RF-16
R-2 + R-3 ─→ R-6（第一方风格差异验证）；不等待 R-5
每个 slice ─→ diagnostics / negative tests / GPU gates
```

一个箭头代表真实数据/能力前置，不代表必须先完成编号较小的全部文档。RF-18 的相应 diagnostics
随能力进入，不等 RF-17。两个主计划以此图协调；不可形成 AB 等 RF-12、RF-12 又等 AB 的循环。

### R-1 / RF-13A：最小 PostChain，保持现有效果

前置：当前可工作的 Forward、ShaderLibrary、FrameGraph、输出路径。
详见 [RF-13](batch-rf-13-post-chain-temporal-foundation-spec.md)。

只做：现有 SceneColor/ViewportColor 的明确语义、Tonemap 经正式 PostChain、Bloom 第二真实 pass、
显式顺序/读写/错误政策、Editor selection/grid 不回归。先保留当前默认视觉，再独立启用 Bloom。

不做：全部 semantic 名称、通用 plugin host、GPU Scene、世界增量同步、TAA 占位实现。
验收：关闭 Bloom 的输出与原路径在规定容差内一致；启用 Bloom 有可测结果与受控开销；尺寸变化、
空 Scene、offscreen/swapchain、错误 Shader、Vulkan/D3D12 适用路径可验证。

### R-2：第二个真实材质与最小组合解析

前置：R-1。真实消费者为 StandardPBR 与 Unlit；后续 Toon 不是第一步必须完成的复杂模型。
修改 `render_assets/material`、resource material schema、shader package 与 Forward 消费，不新建
全局 ServiceLocator。OVR-009 的 MaterialModelId 冻结须在此真实第二实现 slice 正式解开为稳定身份
与注册/验证，不能继续给 enum 加项，也不凭文档先造无消费者 registry。

实现顺序：material identity/schema/显式迁移 → PBR/Unlit 编译与绑定 → depth/color/mask 等能力表 →
冷启动组合校验 → 同场景混合 → diagnostics → tests。基础解析先校验显式选项，不写自动求最优的
通用约束求解器。真实 RenderStack asset 出现时再加入 cook artifact/signature。

验收：同一帧 PBR 与 Unlit 并存；未知模型与缺变体错误定位到资产；Unlit 不被强制环境照明；
alpha/deform/motion 只在已有真实路径下可选。不能以两个名称映射同一 Shader 冒充第二模型。

### R-3 / RF-14：光源、天空、IBL 与第一阴影路径

前置：R-1 需要的语义及合法资源，不要求完成 TAA、全部 RF-12 或公共 resolver SDK。
详见 [RF-14](batch-rf-14-lighting-shadows-gi-sky-spec.md)。

按多灯数据 → 保持 HDRI/IBL → 第二 Procedural Sky → 可见天空/照明源分离 → 第一 Shadow
technique 分批。保留高级 GI/RT 未实现状态，不建空 GI/Atmosphere registry。
验收：背景黑而 HDRI 照明有效；Procedural 背景配独立 HDRI；两种天空均有实际输出；shadow 使用
正确 material coverage；不重复累计同一间接光。

### R-4 / RF-15：真实 GPU-driven indexed 与覆盖合同

前置：已实现材质/pass 能力与 indirect/compute 资源合同。
详见 [RF-15](batch-rf-15-gpu-driven-rendering-spec.md)。

把 CPU indexed 与 GPU-driven indexed 作为同帧可用 submission routes。路由规则在 setup 固定，
实际 item 在每帧按数据解析；实现 compute culling/indirect/HiZ 时只支持已验证 queue 行为。
将 Selection 的 indexed replay 接线替换为 geometry-owned ObjectMask request/coverage；
原 seam 的调用者、tests、注释同步迁移，不长期保留两条正式路径。

验收：真实资产中两路都确实执行；culling 结果、遮挡边界、moving camera、missing residency、
ObjectMask、提交失败和 GPU retirement 均有证据；不能靠回退传统路由让 GPU-driven gate 通过。

### R-5 / RF-16：可选 Mesh Shader 能力

前置：R-4 的共享输入、route 与测试基础；有实际支持硬件。
详见 [RF-16](batch-rf-16-meshlet-mesh-shader-virtual-geometry-spec.md)。

实现 cook meshlet 数据与真实 mesh-shader submission，验证 depth/color/ObjectMask；shadow、
velocity、deformation 只接受实际支持的组合。Meshlet 是所选实现的数据设计，不称为所有 Mesh
Shader API 的强制格式。不要把 virtual-geometry page/streaming 占位当成本 slice 已交付。

### R-6：风格验证，不等于两套完整 Renderer

前置：R-2 与 R-3；不等待 R-5。

第一套 ReferencePbrDesktop；第二套 StylizedDesktop 使用真实 Unlit/风格化材质、程序化天空、
不同创意色彩政策和按需描边。PBR/Unlit 可同场景共存；Toon 扩展单独证明 Shader/light contract。

验收：同一基础场景形成可解释差异；不必强制 filmic/TAA；Editor/Game/Preview 明确各自政策；
不支持的材质/技术在组合校验时报错。每套独立 golden 与性能基线，而非靠 UI 名称证明“多画风”。

### R-7：扩展按领域开放

[RF-17](batch-rf-17-plugin-runtime-render-extensions-spec.md) 仍限制完整 SDK；不把它当作前面
静态官方代码、配置或窄接口的前置。完整高级扩展包在双栈与真实跨域 Feature 后再毕业。
[RF-18](batch-rf-18-editor-tooling-debug-profiling-spec.md) 的已有数据源工具随对应 slice 推进。

## 7. 验收、测试发现与进度证据

每次只领一个 slice，并在 PR 中记录：基线 SHA、入口/owner、可见结果、异常状态、schema 影响、
实际目标与 case 清单、真实 GPU 适用性、性能与回归输出、已移除旧路径。没有运行的测试明确列出。

测试目标名是构建契约，不是代码已实现的证据。读取当前 CMake，使用 ctest 的 JSON 发现结果，
逐组检查应有 case 数非零；不能一个 OR regex 匹配到一组就通过全部 gate。
实际 target 可能映射 `target::case`，regex 使用 `^目标名(::|$)`。不建空 target 满足计划名称。

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --show-only=json-v1
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
python tools/ci/run_gpu_rendering_gate.py --preset debug-gpu --manifest tools/ci/rendering_gpu_gate_manifest.json --strict-no-skips
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

定向测试在全量回归前执行。Golden 固定 scene/asset revisions、camera、seed、time、exposure、
extent、jitter/history 和 backend；没有正式 stack hash 时记录实际 pipeline/shader/settings 指纹，
不能为了 golden 提前伪造 ResolvedRenderStack。性能记录真实机器、配置与容差，不编造通用帧预算。

History 初帧/resize/camera cut 是正常初始化或失效状态，不是运行时必然失败；所选 temporal
算法缺少必需 motion/depth 则是配置错误。Device-lost/abort 不把未提交数据变成下一帧有效 history。

## 8. 文档维护与停止条件

ADR-0004 的具体澄清优先于旧 ADR-0003 过宽句子；其余愿景保持。两份执行入口给出顺序，RF
文件给出领域验收细节。目录/owner 演化同步更新模块文档与 reality/status；不为计划给 archmap
增加并不存在的 CMake module。已 accepted ADR 不编辑，用新 ADR 记录真正决策变化。

停止并修复：Browser/Renderer 各建资产服务；runtime hash 反向依赖 cook；永久配置存 FG handle；
全局共享错相机 HiZ；GI/IBL 重复计光；skin/mesh-shader 互斥建模；所有 GPU 对象交给 graph 销毁；
只复制 span 就叫 immutable snapshot；未知 variant 自动换默认材质；为后续所有功能先建空框架；
把 GPU mock、缺失 CTest case 或未运行的 CI 说成通过。
