# 渲染样例场景与缺陷收敛计划

> Status: planned（2026-10-14 立项）。P0 → R0 → R8 顺序执行，每批交付并验收后再开下一批。
> 角色：评审写计划与提示词并验收；执行者写代码；用户提交与人工验收。
> 本文件记录目标、裁定、依赖与验收；逐批执行细节由任务消息给出。

## 1. 目标

1. 用业界公认的 glTF 样例分三档（单项 / 标准 / 完整场景）检验渲染，替代目前唯一的测试模型。
2. 先如实列出缺陷，再按缺陷影响逐批修复；不为样例临时改渲染路径。
3. 人工验收通过的样例才进入 golden 基线，防止回退。

## 2. 评审裁定

| # | 裁定 |
|---|------|
| R-U1 | 样例不入仓库：沿用 `tests/data/gltf_samples_manifest.json` + `fetch_gltf_samples.py`，固定 commit 下载到构建树，仓库只存清单、来源与许可 |
| R-U1a | 许可只记录、不作准入门槛（用户裁定：素材只留本地，不再分发）。清单逐样例写原样 SPDX；非 CC0 / CC-BY-4.0 的样例（如 Sponza 的 `LicenseRef-CRYENGINE-Agreement`、含 CC-BY-NC 的 DamagedHelmet）不入 golden 基线、不把截图或渲染图提交进仓库，只在本地 `build/` 下使用 |
| R-U2 | 三档样例全部来自 KhronosGroup/glTF-Sample-Assets（同一固定 commit）；Intel Sponza、Amazon Bistro 推迟到性能批，届时另核许可与格式 |
| R-U3 | golden 基线是本引擎自身输出，只在用户视觉验收后入库；Khronos 官方截图只作人工对照，不做像素比较 |
| R-U4 | 固定对照条件：现有单方向光 + `kiara_1_dawn` 环境，按包围盒自动取景；对照条件变化必须重拍全部基线 |
| R-U5 | 不支持的 glTF 特性必须在导入或渲染时可见地报告，不静默降级成“看起来差不多” |
| R-U6 | 多灯直接做 Clustered Forward，不先做逐物体灯列表的朴素多灯；现有 Forward 几何 / 材质 / 着色路径保留，clustered 只替换局部光源的选取方式 |
| R-U7 | 只有一条 Forward 管线；烘焙间接光与实时 GI 是同一间接光输入的两种实现，不各开 `PipelineProvider`。`PipelineProvider` 只留给几何 / 着色组织真正不同的管线 |
| R-U8 | 间接光输入按 [RF-14D](batch-rf-14-lighting-shadows-gi-sky-spec.md) 区分 irradiance / radiance / AO；第二种实现必须声明替换、残差或权重，不得与第一种直接相加 |
| R-U9 | 先做烘焙（起源 2 式：局部反射探针、照明探针、方向性 lightmap），以此确立画风；实时 GI 在 compute 与 clustered 落地后作为第二实现，与烘焙并存可切换 |
| R-U10 | 性能以毫秒计，不以帧数计；基准一律不锁帧（Immediate present），只认 GPU timestamp 测得的时间，CPU 计时不得冒充 GPU 时间 |
| R-U11 | 从 R2 起每批必须先交单独规格（算法选型与理由、业界参考、pass 预算、验收方法），用户确认后才实现；本文件只管顺序、依赖与总预算 |

## 3. 立项时已核实的现状

| 事实 | 位置 |
|------|------|
| 下载设施已存在：固定 commit、sha256 校验，仅 Box、DamagedHelmet 两个样例；`DUCT_FETCH_TEST_ASSETS` 默认关，`debug-msvc-vcpkg-ninja-gpu-assets` 预设开 | `tests/data/` |
| 下载脚本每次运行都整包下载，只能复制单文件，不支持多文件 `.gltf` 目录 | `tests/data/fetch_gltf_samples.py` |
| 导入器基于 assimp，把节点层级烘焙进一个网格的多个 submesh；只读 TexCoord0；拒绝 Draco | `tools/asset_importer/assimp_mesh_import.cpp`、`gltf_preflight.cpp` |
| 材质导入五类贴图、alpha/cutoff/双面；逐槽 sampler 与 UV SRT 已读取，普通 UVWSRC 保存；UV1 和扩展 texCoord 覆盖待 R1b | `assimp_mesh_import.cpp:392-470` |
| 项目导入的纹理依赖列表不含 occlusion（待核实是否丢失） | `tools/asset_importer/project_asset_import.cpp:99` |
| 真实模型 golden 只有 DamagedHelmet | `tests/integration/rendering/real_model/test_gpu_real_model_e2e.cpp` |
| 只有一盏方向光；`ShadowCaster` 队列被 Forward 拒绝；后处理只有固定曝光 ACES tonemap；无 AA / bloom / SSAO；无 LOD / instancing | CODEBASE_REALITY、`forward_geometry_pass.cpp` |
| CPU profiling 已接 Tracy（vcpkg 依赖），但 `DUCT_ENABLE_PROFILING` 默认关；只有 CPU zone 与帧标记 | `engine/core/profiler/profiler.h`、`engine/core/CMakeLists.txt:130-135` |
| RHI 无 GPU timestamp / query：`CommandList` 没有任何查询接口 | `engine/rendering/rhi/rhi_command_list.h:457` |
| “锁 60”来源：D3D12 把 Mailbox 解析为 Fifo（垂直同步）；编辑器附属窗口固定 Fifo；`Immediate` 两后端都已支持 | `d3d12_presentation_target.cpp:46-55`、`editor_product_ui_host.cpp:76`、`config/engine.toml:23` |

## 4. 样例分档

| 档 | 样例 | 用途 |
|---|---|---|
| 单项 | BoxTextured、MetalRoughSpheres、NormalTangentMirrorTest、AlphaBlendModeTest、TextureSettingsTest、TextureCoordinateTest、MultiUVTest、VertexColorTest、OrientationTest、TextureTransformTest、EmissiveStrengthTest | 每个只测一项特性，定位缺陷 |
| 标准 | DamagedHelmet、FlightHelmet、SciFiHelmet、WaterBottle | 完整 PBR 资产，业界通用对照 |
| 完整 | Sponza（Khronos 版） | 多材质、alpha 遮罩、室内光照、规模 |
| 性能（推迟） | Intel Sponza、Amazon Bistro | LOD / 剔除 / 实例化落地后再引入 |

## 5. 性能预算

参考硬件：RTX 5060 Ti。2026-10-15 已按 R0 的 Sponza 实测完成第一次预算修订；
源码、配置、两后端逐 pass 数据及复测见 [Sponza GPU 基线](../reference/rendering/sponza-gpu-baseline.md)。
后续预算调整在对应规格批里说明依据。

| 分辨率 | 目标 | 整帧 GPU 总预算 | 当前基础开销预留 | 后续功能可分配余量 |
|---|---|---:|---:|---:|
| 1080p | 稳定 60 FPS 以上 | 10 ms | 0.6 ms | 9.4 ms |
| 1440p | 稳定 60 FPS | 14 ms | 0.8 ms | 13.2 ms |
| 4K 原生 | 30 FPS | 33 ms | 1.1 ms | 31.9 ms |

基础预留使用 R1b 修复后的六组采样：每后端 × 分辨率 120 预热 + 600 帧，
同分辨率取两后端整帧最慢 1% 均值的最大者，再向上取整到 0.1 ms；
实测值为 0.587104 / 0.779611 / 1.078229 ms，对应预留 0.6 / 0.8 / 1.1 ms。
4K HDR / 1024 cubemap、validation off、shader 调试编译关闭；配置与逐 pass 数据见参考基线
“网格属性与透明排序修复后的基线”一节，不混合旧采样计算百分位。
该取整是规划分配，既不是所有单帧的上限，也不建立性能回归阈值。整帧总预算继续服务既定帧率目标，
这次修订把已测基础成本及余量分别入账；余量尚未分配给阴影、GI、多灯或后处理。

当前基础开销覆盖 `scene_color`、`tonemap`、`scene_presentation` 和 unattributed。
本基准走 Application scene 路径，不包含编辑器 UI、Present 或 CPU 等待；表中余量仍需承担后续
GPU 功能、编辑器合成（适用时）及波动，不能据此声称产品已达到目标帧率。
R1a、R1c、R1b 均已重测并更新基础成本；后续改变工作量时仍须重测，
不得为守住本次预留而丢弃正确的渲染工作。4K 60 FPS 仍依赖超分，前置为 R6 的 TAA，超分另立批。

统计口径：固定场景 + 固定相机路线，预热后记录平均、P99 与 1% low；每个 pass 单独计时。
各 pass 的毫秒预算在对应批的规格里给出，连同 unattributed 预留合计不得超过整帧 GPU 总预算。
逐 pass P99 不可相加作为整帧 P99；新增功能后须同时核对实测整帧与对应 pass。

## 6. 分批

### P0 — 性能测量

状态：已完成（`e47229d9`）。两后端逐 pass timestamp、Application scene 路径基准 `duct_bench_gpu_frame_timing`；
DamagedHelmet 基线 1440p 约 0.19–0.25 ms，两遍差 ≤ 1.65%，只证明测量链路，不用于修订预算。
缺口：外部 PresentMon 对拍未完成（本机 FrameViewSDK 附带 1.8 版 exit 1 无 CSV，根因未定）。

- RHI 在 Vulkan / D3D12 加 GPU timestamp query（查询池、写入、延迟回读、tick→ns 换算）。
- render graph 按 pass 自动计时；结果按帧延迟回读，不阻塞提交。
- Tracy GPU zone 作为可选查看器接入（受 `DUCT_ENABLE_PROFILING` 控制）；引擎自身计时不依赖 Tracy。
- 基准模式：指定场景、相机路线、分辨率，Immediate present，输出逐帧 CPU / GPU / 逐 pass CSV
  与汇总（平均 / P99 / 1% low）。编辑器 Profiler 页面不在本批。
- 验收：两后端真实 GPU 上逐 pass 时间之和与整帧 GPU 时间吻合；同场景两次运行结果稳定；
  以 PresentMon 或 Nsight 外部工具对拍一次整帧时间；产出现有 DamagedHelmet 场景
  1080p / 1440p / 4K 的第一份基线。

### R0 — 样例库、导入与缺陷清单

状态：已完成（2026-10-15，R0-V4）。16 项项目导入结果、32 张两后端对照图及缺陷清单齐全；
用户查看三张分档总图后回复“无”预期之外的差异。此确认不批准任何 golden 基线。

扩展清单与下载脚本，三档样例记录编辑器产品导入结果，并由 harness 自动出图；golden harness 改为按清单驱动；
输出逐样例缺陷清单（现象、根因定位、归属模块、建议批次）。不修渲染缺陷。

按 R0-V1/V4 裁定，从编辑器截图改为 harness 出图：画面由同一个 Forward 决定，导入器共享；
项目导入仍单独通过 ProjectAssets 核实，人工对照入口不写或比较 golden 基线。

下载改为按清单逐文件（P0 实测整仓 zip 超时）；基准程序改为按清单取模型，产出 Sponza 三档分辨率基线，
作为 §5 预算的第一次修订依据。

性能收尾状态（2026-10-15）：逐文件获取目标成功，114 项文件 SHA256 复核通过；当前主线两后端
三档基准及 1440p 复测完成，逐 pass 数值已存入参考基线，§5 预算已修订。
视觉收尾：全部样例的两后端 512×512 自动出图与 Khronos 并排对照已完成，
缺陷表预期现象均标“与静态证据一致（用户确认）”；没有新增预期之外的缺陷。
本地产物和完整证据保留于 `build/verification/R0/delivery.md` §9 及 `capture/`。

验收：全部样例导入结果有记录；两后端自动出图与 Khronos 参考并排对照，经用户确认；缺陷清单完整。
已有下载、SHA256 校验与两后端 Sponza 性能基线保留，条件及来源见上述参考。

### R1 — 材质与导入缺陷

状态：已完成（2026-10-16）。R1a → R1c → R1b 的实现、回归、性能与用户视觉确认已记录。
仍不支持 KHR_materials_transmission（导入明确 warning）、texCoord >= 2（warning 后 UV0）；
透明排序限于 submesh 中心，没有逐三角形排序或 OIT，同一 submesh 内的透明自交仍是已知限制。

按 R0 清单修复导入与材质正确性（预期涉及：occlusion、sampler wrap、TexCoord1、顶点色、
KHR_texture_transform、KHR_materials_emissive_strength、alpha blend 排序）。范围以 R0 证据为准。

R0 确认后的输入（仅缺陷与证据，不包含实现设计）：

- occlusion：模型 AO 被明确警告后丢弃，未进入材质；
  `tools/asset_importer/material_asset_output.cpp:373–378`。
- sampler wrap / filtering：导入只取贴图 URI，运行固定 Linear / Repeat；
  `tools/asset_importer/assimp_mesh_import.cpp:294–299`、
  `engine/rendering/render_residency/render_residency_manager.cpp:806`。
- TexCoord1 / texCoord selector：仅提取 UV0，材质贴图的 UV 集选择未传递；
  `tools/asset_importer/assimp_mesh_import.cpp:180–192`、`:294–299`，
  `engine/resource/resource_types/mesh_resource.h:81–86`。
- 顶点色：顶点格式与提取未保留 COLOR_0；
  `engine/resource/resource_types/mesh_resource.h:81–86`、
  `tools/asset_importer/assimp_mesh_import.cpp:180–196`。
- KHR_texture_transform：贴图读取未消费变换，postprocess 未启用 UV transform；
  `tools/asset_importer/assimp_mesh_import.cpp:294–299`、`:510–511`。
- KHR_materials_emissive_strength：仅读取 emissiveFactor，未消费独立强度；
  `tools/asset_importer/assimp_mesh_import.cpp:440–447`。
- alphaMode / alphaCutoff / doubleSided：sidecar 构造材质时丢失这些已导入字段；
  `tools/asset_importer/material_asset_output.cpp:441–446`。双面若保留，现有 Forward 仍明确拒绝；
  `engine/rendering/pipelines/forward/forward_material_support.cpp:27–30`。
- alpha blend 排序：透明深度来自对象 translation，烘焙进同一网格的 submesh 无独立几何深度；
  `engine/rendering/pipelines/forward/forward_geometry_pass.cpp:78–89`，
  `tools/asset_importer/assimp_mesh_import.cpp:109`。
- KHR_materials_transmission：FlightHelmet 的透射参数未进入材质；
  `tools/asset_importer/assimp_mesh_import.cpp:377–480`。

拆三个子批，按 R1a → R1c → R1b 执行（R1c 的 mip 缺口是 Sponza 黑点走样的已确认相关项，画面影响最大）；
每批结束 Sponza 三档重测，更新 §5 基础预留。持久格式变更提升真实格式版本，
旧产物明确拒绝并要求重新导入，不写迁移。

- **R1a 材质数据与 Forward 渲染状态**：alphaMode / alphaCutoff / doubleSided 进入材质并由 Forward 渲染
  （MASK 着色器 discard、BLEND 走透明队列、双面关闭剔除并按 front-face 翻转法线）；occlusion 槽；
  emissive strength；transmission 暂不实现，导入给出明确警告（R-U5）。
- **R1b 前置：glTF 专用解析器**：在实现 R1b 网格、材质和 Forward 改动前，将 glTF 解析从 Assimp
  切换到专用 glTF parser，直接保留源材质索引及 primitive 到材质的关系，供扩展字段可靠映射。
  仅替换 glTF 路径，其他格式继续使用 Assimp；不新增并行导入路径。核对许可证、维护状态与构建集成后选型，
  并用无名、同属性但扩展值不同的材质 fixture 验证身份关联；通过后再继续 R1b。
  状态：前置已完成，采用 cgltf 1.15（MIT、固定 vcpkg 基线）；127 项 CPU 测试、16 项产品导入和
  两后端各 1 项原真实模型 E2E 通过后，开始后续 R1b；fixture 同时覆盖重名及反向 primitive 引用。
- **R1b 网格属性与透明排序**：顶点 UV1、COLOR_0；逐 submesh 包围盒，透明排序改用 submesh 世界空间中心；
  KHR_texture_transform 的 texCoord 覆盖（Assimp 丢失，R1c 只发 warning）。
  验收包含固定室内机位的黑点对照；已有细碎边缘走样没有靠改 golden 抹除。
  状态：已完成（2026-10-16，用户确认“已检查，无新增问题”）；488 项 CPU 测试、24 项 GPU 回归、
  16 项产品导入、14 张两后端出图、六组 Sponza 基准与门禁通过；未批准或刷新 golden。
- **R1c 贴图采样**：逐槽 sampler（wrap / filter）、mip 链核实与补齐、KHR_texture_transform、texCoord 选择。
  状态：已完成（2026-10-16，用户确认“肉眼看了没问题”）；537 项 CPU 测试、26 项 GPU 回归、
  14 张两后端对照出图、六组 Sponza 基准与门禁通过；未批准或刷新 image golden 基线。

验收：单项与标准档用户视觉验收；通过者经用户批准入 golden 基线（R-U3）。

### P1 — 编辑器 Profiler 视图

状态：已完成（2026-10-17，用户已验收）。P1a：`74d10261`、`ed7e8fd2`、`2aebb5a5`；
P1b 与 GPU 可读显示名：`6a68c0bc`，相关旧网格测试 fixture 修正：`7bb72007`。

R2 前交付：先验收 HTML，再接帧记录、GPU 轨与 CPU scope。日常使用见
[Profiler 与 Stats Overlay](../architecture/05-infrastructure/editor-app.md#profiler-与-stats-overlay)，
画面及操作以 [Editor Profiler 控件合同](../reference/editor-ui/control-catalog.md#editor-profiler) 为准。

### R2 — 方向光阴影（RF-14C）

状态：已完成，2026-10-19 用户人工验收通过。已按 [RF-14](batch-rf-14-lighting-shadows-gi-sky-spec.md)
完成第一阴影路径，以 Sponza 为主验收场景。现行行为见
[Forward 合同](../architecture/01-core/03k-render-pipeline-forward.md)，测量与原始验证缺口见
[Sponza GPU 基线](../reference/rendering/sponza-gpu-baseline.md)；人工验收不补写独立 golden 基线。

### T1 — 纹理块压缩

在完整 R3a 之后、R3b 之前完成（R3a → T1 → R3b → R3c）。RHI 两后端补 BC1 / BC3 / BC5 / BC7 / BC6H 格式与能力查询；导入按槽选择压缩格式
（BaseColor BC7 sRGB、Normal BC5、ORM BC7、HDR 环境 BC6H）；材质与离线环境走 CPU 编码，参见
[导入器合同](../architecture/05-infrastructure/29-tools-cli.md#hdr-environment-import)及
[T1 Sponza 压缩对照](../reference/rendering/sponza-gpu-baseline.md#t1-材质纹理压缩对照2026-10-21release)。
原动因：默认环境未压缩约 68 MiB。片 3 已按 T-D06 重新生成 DENV2：env/prefilter BC6H、
irradiance RGBA16F，文件 8,962,432 B（约 8.55 MiB），最终文件与 meta 普通 Git 替换。
T1 片 1–3 已交付。后续缺口收口片 4 已将卷积迁入 C++，统一命令为
`duct_asset_importer --import-environment <in.hdr> --output <out.ductenv>`；不新增 UI。
局部反射渐进预览为 RGBA16F，最终发布为 GPU Quality BC6H / DRFL2，见
[最终反射编码合同](../architecture/01-core/03j-render-runtime.md#final-reflection-cube-encoding)。
缺口收口在 R3b / R3c 之前已接入 compute、离线环境卷积和 GPU 反射编码；不再使用旧的开工阻塞。
片 6 的 Release 双后端、八个 256² 探针 ≤10 s 为当时自动验证，口径为请求接受到写盘且资源采用，
含捕获、滤波、编码、写盘采用四段，不将它外推到现行完整 GI 烘焙。

### R3 — 烘焙间接光（RF-14D 第一实现）

画风批。拆三个子批，顺序执行；每个子批开始前核对 RF-14D 与当时源码。

- **R3a 间接光输入合同 + 局部反射探针**：定义 Forward 着色读取的间接光输入（irradiance /
  specular radiance / AO 及缺失数据策略），现有全局 `kiara_1_dawn` 环境作为默认实现接入同一合同；
  Scene 纯数据的反射体积（盒形范围 + 捕获原点），编辑器内用现有渲染器捕获 cubemap 并预滤波，
  持久化为资源；着色按物体所在体积选择，带盒形视差校正。
  验收：Sponza 室内外反射不再统一取天空；体积缺失时回退到全局环境且可见报告。
- **R3b 照明探针**：Scene 纯数据的探针体积，烘焙到球谐或等效方向基底，持久化为资源；
  非 lightmap 物体按位置插值。验收：动态物体在室内外过渡处明暗随位置变化。
- **R3c 方向性 lightmap**：导入时生成第二套 UV（展开库为新依赖，开工前报用户定）；离线烘焙器
  （CPU / GPU 方式在设计时定，R4 compute 未落地前不得依赖 compute）；方向性基底存储格式
  （参照 AHD：环境 + 主方向 + 方向色，法线贴图仍有响应）；着色选择顺序 lightmap → 探针。
  验收：Sponza 烘焙后间接光、软阴影与 Khronos 参考截图人工对照通过；重烘焙结果确定性一致。

本批成本集中在内容管线（UV 展开、烘焙器、格式、编辑器预览）；开放世界与可破坏场景不适合
烘焙，由 R7 覆盖。

### R4 — RHI storage buffer 与 compute

Vulkan / D3D12 两个 backend 同时补 `BindingType::StorageBuffer`、compute pipeline、`Dispatch`
与对应 barrier；立项时 `BindingType` 只有 UniformBuffer / CombinedImageSampler。
验收：两 backend 真实 GPU 上 compute 写 storage buffer、graphics 读取的 readback 测试。

### R5 — 多灯 + Clustered Forward（RF-14A）

点光 / 聚光为 Scene 纯数据；光源列表进 storage buffer；按 view 用 compute 把灯分配到
view-space 簇（屏幕 tile × 指数深度切片），Forward 着色按像素所在簇遍历灯。
不做 depth prepass 前置；方向光仍走全局路径。
验收：Sponza 放数百盏点光的真实画面；簇分配 CPU 参考实现对拍；灯数增加时着色开销按簇内灯数增长。

R5 的 Editor 标记、创建落点与属性事务已验收，见 [Scene 局部灯编辑](../reference/editor-ui/scene-tool-panels.md#scene-局部灯编辑)；
实际灯表与着色见 [Forward 局部灯](../architecture/01-core/03k-render-pipeline-forward.md#local-direct-lights)。
[局部光双后端基线](../reference/rendering/sponza-gpu-baseline.md#r5-局部灯回归门与产品验收)保留已裁定的分项门、
独立开发 Runtime 的验收与原生混合 DPI 未证边界。4K 分簇的 **2.35 ms 是门，2.00 ms 是优化目标**。

### R6 — 后处理（RF-13 子集）

曝光控制、抗锯齿、bloom；具体范围在 R2–R5 后按画面缺陷确定。

### R7 — 实时 GI（RF-14D 第二实现）

接入 R3a 合同，与烘焙并存、按场景切换；算法与范围在 R4–R6 落地后另行设计并报用户定。
验收：同一 Sponza 场景烘焙 / 实时两种结果人工对照；动态光源与移动几何的间接光可见响应。

### R8 — 性能场景

引入 Intel Sponza / Bistro；前置为导入保留节点层级（多实体）、剔除与实例化。

## 7. 不在本计划内

- 物理、脚本、gameplay。
- Deferred、tiled（非 clustered）光源剔除、硬件光追。
- 资产 cook / pack（RF-12）。

## 8. 每批通用要求

- 先在交付里写设计：真实入口、状态 owner、失效时机、失败结果，再实现。
- 从 R2 起：规格先行（R-U11）；交付附 1080p / 1440p / 4K 基准 CSV，本批 pass 不超预算，
  其他 pass 相对上一份基线无未解释的回退。
- 视觉证据走编辑器产品路径或 R0-V4 人工对照出图入口；自动化 golden 与人工验收分开记录。
- 同步 CODEBASE_REALITY 与本文件状态；架构可见变更跑 archmap。

## 9. 跟踪缺口

执行中发现、尚未排入批次或只需在某批顺带处理的问题。处理后从表中删除。

| 缺口 | 影响 | 处理时机 |
|---|---|---|
| 外部 PresentMon 对拍未完成（FrameViewSDK 附带 1.8 版 exit 1 无 CSV） | P0 整帧时间缺外部交叉验证 | 用户安装 PresentMon 2.x 后补一次 |
| 旧 Assimp 项目的材质槽可能不同于 glTF 源索引（旧 TextureTransformTest 副本实测 NeedsRemap） | 现有身份保护拒绝直接重导入，避免错绑；本批新导入正常 | 用户另定显式重映射方案，不在 R1b 写迁移 |
| 2026-10-17 4K 交错 A/B：历史双后端约 +0.055 ms 未原样复现；Vulkan 无稳定增量，D3D12 四组配对均偏高，A/B 均值 0.153089/0.166664 ms（+0.013575 ms）。已进入专项调查，详见 [受控复测](../reference/rendering/sponza-gpu-baseline.md#r2-前的-4k-tonemap-受控复测2026-10-17) | 剩余 D3D12 差异仍可能干扰性能归因，不将其冒称为 tonemap shader 自身回归 | R2 前处理剩余归因；后续按当前 P1 固定配置基线对照，不再直接减跨日历史单次均值 |
| 环境资源已压缩为约 8.55 MiB，按 T-D06 用普通 Git | 旧 Git 历史仍保留；后续重生成也会新增 blob | T1 片 3 已处理，增长量见验证记录 |
| `tests/data/golden/real_model/<backend>/` 缺少清单中 12 个样例的已批准图像基线；2026-10-17 strict GPU gate 的两后端共 24 项因此失败 | 真实渲染已执行，但不能完成图像回归门禁 | 按 R-U3 人工验收后建立基线；不以当次 actual 自证或放宽断言 |
| 编辑器启动首批模型仍同步 `LoadResourceNow`（历史主线程峰值 62.57 ms）；缩略图 CPU 链已移至独立 worker 准备，主线程仅接纳 | 启动卡顿；缩略图旧同步缺口已处理 | 启动路径另定异步加载合同；缩略图线程边界见 [线程合同](../architecture/01-core/threading-model.md) |
| dgui `HitTarget` 读取 ImGui 内部 `ImDrawList::_ClipRectStack` | ImGui 升级可能失效 | 升级 ImGui 时核对；非本计划 |
| 缩略图 key 同时编入 `sourceContentHash` 与其派生的 `ArtifactId` | 冗余，不影响正确性 | 下次改缩略图 key 时；非本计划 |
| 所有 ViewRequest 必须与整帧同一 frameKind | 离屏预览只能沿用 `SceneWithUiComposite` | 出现第二个离屏视图消费者时重审 |
