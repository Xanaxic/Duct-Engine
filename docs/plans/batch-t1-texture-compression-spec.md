# T1 纹理块压缩：调研、裁定与实施

状态：**T1 片 1–3 与 BC7 QUICK 裁定已交付。后续按缺口收口裁定推进；环境卷积已迁 C++，探针 GPU Quality / DRFL2 的实施、双后端质量与 Release 端到端预算验证完成，停下等待本片确认。**
核查日期：2026-10-21。源码基点：`2c6f78f17ceda35e8498d7ba70fb9e341bf31b02`。
§1–3 的仓内 `file:line` 是上述调研基点的事实，不代表实施后的现状；外部资料见文末链接。
当前实施合同与分片在 §5；验证记录位于 `build/verification/t1-texture-compression/slice1/verification.md`。

## 1. 调研基点事实表

### 1.1 已定边界

| 事项 | 已核实事实与本批含义 | 出处 |
|---|---|---|
| T1 范围 | 两后端补 BC1/3/5/7/6H 与能力查询；按材质槽选择格式；编码器先由用户决定。不是只加枚举 | `docs/plans/rendering-sample-scenes-plan.md:199–204` |
| 顺序 | **完整 R3a → T1 → R3b → R3c**。R3a 局部 RGBA16F 仅本地；T1 后重 cook 一次，不加迁移/兼容层；T1 前不重烘焙现有全局环境。此裁定覆盖上级计划的旧顺序 | `docs/plans/batch-r3-indirect-lighting-spec.md:354–360,773` |
| 资产存储 | 元数据/小 fixture 进 Git；大可重建产物使用另行批准的工件存储，无服务则本地 bake；Sponza 原图/产物不进 Git | `docs/plans/batch-r3-indirect-lighting-spec.md:780`，D08 |
| 太阳归属 | HDRI 与解析太阳的重复程度尚未量化，不能靠截图宣称解决；T1 重 cook 如需分离须先报告 | `docs/plans/batch-r3-indirect-lighting-spec.md:782`，D10；本报告 §3.6 |
| 最终时限 | **最终结果 ≤10 s** 是本轮用户明确要求。当前 D12 行规定渐进完整快照与发布，但没有把这条数值落实成可直接复用的编码预算 | `docs/plans/batch-r3-indirect-lighting-spec.md:784`；本轮任务 C1 |

当前默认质量为 128²、16/64/256 样本阶段，出处：`editor-app/app/product/editor_lighting_bake.h:30–33`。本文的 8×256² 是用户要求的估算工况。

### 1.2 RHI、上传和拷贝：哪些仍是假定未压缩

| 位置 | 当前事实 / T1 必须处理的边界 |
|---|---|
| `engine/rendering/rhi/rhi_types.h:16–26` | `Format` 只有 BGRA/RGBA8 线性与 sRGB、RGBA16F、RG16F、D32/D16；没有 BC |
| `engine/rendering/rhi/rhi_resource_desc.h:94–108`；`engine/rendering/render_residency/render_residency_manager.h:97–98` | 已有 `TextureCompressionProfile::{Uncompressed,BC,ETC2,ASTC}` 与 `TextureBlockLayout::{compressed,blockWidth,blockHeight,blockDepth,bytesPerBlock}`。这是预留描述，**不等于后端已支持 BC** |
| `engine/rendering/rhi/rhi_device.h:60–76,114–121`；`engine/rendering/d3d12/d3d12_resource_registry.cpp:153` | 公共 profile 的 `supportsTextureCompression` 默认 false，D3D12 显式 false；现有逐格式查询只针对 depth，没有 sampled BC/cube/linear-filter 的公共查询。Vulkan 也未发现把该压缩 flag 置 true 的实现 |
| `engine/rendering/vulkan/vk_common.h:105–127` | Vulkan native format 映射没有 BC；纹理创建沿用该映射 |
| `engine/rendering/d3d12/d3d12_gpu_allocator.cpp:59–93`；`engine/rendering/d3d12/d3d12_device_resource_util_internal.h:19–50`；`engine/rendering/d3d12/d3d12_pipeline.cpp:18–40` | D3D12 分配、copy/SRV、pipeline 各有格式映射；不能只改其中一张表。BC 是 sampled 资源，不应因此开放 BC render target |
| `engine/rendering/gpu_runtime/gpu_runtime_upload.cpp:1211–1258` | `compressed=true` 先检查块参数，随后明确拒绝 block-compressed upload；未压缩行布局按 width×BPP / height 计算 |
| 同文件 `:301,453,930–959`；`engine/rendering/gpu_runtime/gpu_runtime_internal.h:101–153` | 单项/批量 staging 布局、重排、偏移与估算使用 texel BPP；驻留/预算估算也需要按 mip 块数计算，不只是上传入口取消拒绝 |
| `engine/rendering/rhi/rhi_copy.h:13–108` | readback/upload 预检返回 texel size，以 width×texel、rowPitch×height、offset%texel 检查范围。BC 需要块行、块对齐与尾 mip 规则；不能把 BC6H 当“每像素 1 byte” |
| `engine/rendering/vulkan/vk_copy_service.cpp:22–47,358–380,600–782`；`engine/rendering/vulkan/vk_command_list.cpp:697–714` | tooling blocking upload/readback 和帧内 copy 都依赖 texel 大小；`bufferRowLength` 是 texel 数，不是块数。BC copy 必须保持 Vulkan API 的单位与边界规则 |
| `engine/rendering/d3d12/d3d12_device_resource_util_internal.h:244–278`；`engine/rendering/d3d12/d3d12_command_list.cpp:908–950`；`engine/rendering/d3d12/d3d12_device_memory.cpp:852–857,1126–1132` | footprint 的 rowPitch=行 texel 数×BPP，且要求 256-byte pitch；blocking 与 frame copy 都经过这些布局。BC 需使用块行及后端 footprint，保持公共字段单位不变 |
| `engine/rendering/d3d12/d3d12_gpu_allocator.cpp:101–133,293–304` | allocator 的近似字节数也按未压缩格式计算；与 GPU runtime 的驻留估算一起核对，避免只减磁盘、不减预算记账 |

T1 的基础计算应由格式决定：`rowBytes=ceil(width/4)×blockBytes`，
`mipBytes=ceil(width/4)×ceil(height/4)×blockBytes`；1×1、2×2 尾 mip 仍各占一块。
BC1 每块 8 B，BC3/5/6H/7 每块 16 B；BC6H 是 RGB HDR、无 alpha，BC5 是双通道线性格式。[S01][S02]
捕获的线性 HDR readback 仍可保留未压缩合同；新增 BC 上传不要求把 capture render target 改成 BC。

### 1.3 资源 → cook → 驻留的数据流

| 路径 | mip、颜色空间、身份与当前限制 | 出处 |
|---|---|---|
| 材质纹理 | 源图解码 RGBA8 → 按角色构造 TextureResource → **CPU BuildTextureMipChain** → `.ducttex` → artifact。Albedo/Emissive 为 sRGB，Normal/MR/Occlusion 为线性 | `tools/asset_importer/material_asset_output.cpp:44–71,398–437` |
| 材质 mip | 生成全链；sRGB 先转线性滤波再编码回 sRGB；normal 平均 XYZ 后归一化。BC 编码应在这些 mip 完成之后，不对压缩块直接平均 | `tools/asset_importer/texture_mips.cpp:27–43,58–108` |
| ORM 现状 | importer 的 MR 与 Occlusion 是独立角色/输出；shader 也有对应绑定。不能把计划的“ORM BC7”误读成仓库已做统一 ORM 打包 | `tools/asset_importer/material_asset_output.cpp:44–71`；`shaders/scene_renderer/scene_shading.glsli:146–159` |
| Texture 持久格式 | TextureFormat 仅 RGBA8 UNorm/sRGB、RGBA16F、RG16F；sRGB 是格式身份，不是文件名推断。DTEX **v2**，28-byte header，磁盘格式值显式映射；mip offset/size 按 BPP | `engine/resource/resource_types/texture_resource.h:14–35`；`engine/resource/resource_types/texture_resource.cpp:31–107,144–154,247–252` |
| 材质 GPU 驻留 | TextureFormat 映射 RHI；policy 只对 RGBA8 做 linear/sRGB 解释；逐 mip 上传。未来 BC7 sRGB/UNorm 也须保持该语义，不能 double-gamma | `engine/rendering/render_residency/render_residency_manager.cpp:99–155,790–853` |
| 全局环境 | HDR latlong → base cube 与普通 mip → cosine irradiance（单 mip）→ GGX roughness prefilter mip；由离线 Python 工具生成，不是加载时 GPU 自动生成 | `tools/generate_ductenv_from_hdr.py:257–308,313–445,591–611` |
| 环境持久格式 | `.ductenv` DENV **v1**、52-byte header；env/irradiance/prefilter 三 blob，均隐含 RGBA16F，face-major mip chains，未携带各 blob 的像素格式 | `engine/resource/resource_types/environment_resource.h:14–27`；`engine/resource/resource_types/environment_resource.cpp:20–23,167–185,233–244` |
| 反射探针 | CPU Prepare/Face 生成完整 GGX mip；共享 jobs 跑 face 工作，完整阶段成为预览。DRFL **v1**、104-byte 固定头，另有 provenance，像素 RGBA16F；当前资源描述由不可变共享所有权保活 | `engine/rendering/render_assets/environment/cube_prefilter.cpp:81–169`；`editor-app/app/product/editor_lighting_bake.cpp:238–271,309–326`；`engine/resource/resource_types/reflection_probe_resource.h:23–49`；`engine/resource/resource_types/reflection_probe_resource.cpp:23–25` |
| cube 驻留 | env、irradiance、prefilter 和 reflection 共用 UploadCube；创建 RGBA16F cube，face/mip 偏移硬编码 8 B/texel | `engine/rendering/render_residency/render_residency_manager.cpp:173–288,1260–1280,1493–1540` |
| import/artifact 身份 | importer profile 已含 `ducttex.v2` 等格式身份，ArtifactId 由 source digest/profile 等导出，AssetId 独立稳定。反射发布显式写 `DRFL:1` 到派生 artifact 身份 | `tools/asset_importer/project_asset_import.cpp:87–90,159–170`；`tools/asset_database/reflection_bake_package.cpp:243–271` |

### 1.4 消费方：建议压缩什么

以下是**建议**，不是本轮已修改的行为；现状证据见上表及本表末列。质量收益/风险是工程判断，尚未实测 codec 误差。

| 消费方 | 建议 | 理由与现有入口 |
|---|---|---|
| BaseColor / Emissive | BC7 sRGB | 保留 RGBA/alpha；BC1/3 作为 RHI 能力，不自动替代默认 BC7。颜色与 alpha/mask 质量需要用源资产判断；当前角色见 `tools/asset_importer/material_asset_output.cpp:44–71` |
| Normal | BC5 UNorm，先归一化再存 XY | 与计划一致，需补 Z 重建，详见 §3.2；不是“换格式不用改 shader” |
| MetallicRoughness / Occlusion | BC7 UNorm | 按现有分开的槽接线；不顺带新增 ORM 合并或 BC4 默认策略。若源本来共用 ORM 图，也要保留现有槽/UV 语义 |
| `.ductenv` env + prefilter | BC6H UF16 | 主要容量在这两项；保留线性 HDR。当前 kiara 全部 RGB 非负且未超 FP16 有限范围，见本地统计；任意未来负 radiance 的 SF16/拒绝策略不能由这一个样本推定 |
| `.ductenv` irradiance 32² | **保留 RGBA16F** | 只有 49,152 B，压成 BC6H 仅再省 43,008 B；这是全局 diffuse 输入，建议先保精度。全 BC6H 也列入 §3.5 供选择 |
| reflection bake 产物 | 最终持久/驻留 BC6H；渐进工作快照 RGBA16F | 不给每档预览重复付编码成本；发布与实时预览的最终质量差异必须被接受并量化，见 §3.1 |
| BRDF LUT | 保留 RG16F | 256²×4 B=262,144 B；是 GGX scale/bias 双系数，全场景共用，BC5 的 UNorm 量化或 BC6H 的多余通道都需额外误差代价，不值得默认引入。生成入口 `tools/generate_brdf_lut.py:87–111`，元数据 `resources/engine/brdf_lut.ducttex.meta.json:6–15` |
| UI / 图标 atlas | PNG 磁盘、RGBA8 GPU 保持不变 | 现有 PNG atlas 与 DTEX 导入不是一条链；小图标 alpha/细边/相邻 sprite 不宜默认付有损块误差。生成 `tools/ui_icon_atlas/build_editor_icon_atlas.py:333–349,1031`；加载 `engine/ui/imgui_backend/imgui_texture_asset.cpp:121–155` |
| Asset Browser 纹理缩略图 | 缩略图缓存保持 RGBA8；读取 BC 资产时先显式解码 | 当前 CPU resize 直接按 4-byte RGBA / half 通道索引 `GetData()`，不能把压缩块交给它。必须接入所选库的解码能力，再沿原缩略图缩放/缓存路径；这是已有 UI 的兼容接线，不新增 UI。`editor-app/app/product/editor_texture_thumbnail.cpp:46–102,123–153` |
| capture、运行时 render target、小型常量 fallback | 保持未压缩 | BC 用于采样资产，不用于 HDR capture color attachment。1×1 fallback 无需扩成 4×4 来强求压缩；保留新格式中的 RGBA8/FP16 表示不是旧版本迁移层。[S01][S02] |

## 2. 编码器候选对比

### 2.1 固定 baseline、许可证、平台与格式

项目 `vcpkg.json:4` 的 baseline 与 `extern/vcpkg` 当前 HEAD 均为
`8cc2c328d01d27914329cfc097abace97310bf39`。已逐项读取 ports 清单、portfile 与
`versions/baseline.json`，保存为 `vcpkg-candidates.json`。项目当前未声明这些编码器依赖。
“无 port”仅指这个固定 checkout，不是声称整个 vcpkg 历史或其他包管理器不存在。

| 候选 / 核查版本 | 固定 baseline 的 port / features | 许可证与再分发 | Windows / Linux x64；所需 BC 格式 |
|---|---|---|---|
| **DirectXTex** `may2026` | `directxtex` **2026-05-07#0**；默认 Windows `dx11`。可选 dx11/dx12/jpeg/png/openexr/spectre/tools/xbox；CPU 路径可关闭 default features。依赖 DirectXMath，Linux 另有 DirectX-Headers。见本地 `extern/vcpkg/ports/directxtex/vcpkg.json:3–81`、`extern/vcpkg/ports/directxtex/portfile.cmake:1–44` | MIT；随分发保留版权与许可。其依赖仍须各自保留 notice。[S04] | 两者均有上游构建路径、port 明示支持；CPU 支持 **BC1/3/5/7/6H**，含 BC6H UF16/SF16。GPU 压缩是另一路 D3D11 DirectCompute，不是现成 Vulkan/D3D12 双后端编码能力。[S05][S06] |
| **bc7enc_rdo** `b9438627eef73a1157e84201b6fa6eb2ffd6d9f0` | **无对应 port**；也未查到 GitHub latest release，故用 research commit，而不编造版本号 | 主体可选 MIT 或 Unlicense；可选 `bc7e.ispc` 是 Apache-2.0，LodePNG 有其独立通知。不能把全仓称为公有领域；修改/分发相应组件须保留各自声明。[S08] | README 给出 MSVC x64 与 Ubuntu 构建；实际 encoder 支持 **BC1/3/5/7，不支持 BC6H**。不是仅看 README “BC1–7”标题猜全覆盖。[S07][S09] |
| **ISPC Texture Compressor** `79ddbc90334fc31edd438e68ccb0fe99b4e15aab` | **无对应 port**；需另引 ISPC 编译工具。仓库已归档，上游明确停止维护，不能只把 SIMD 速度当净收益 | MIT；保留版权及许可。[S10] | Windows x64 工程及 Linux Makefile；**BC1/3/5/7/6H**，BC6H 输入 FP16。BC6H signed 支持在本轮未核实；不能默认等同 DirectXTex 的 UF/SF 两种接口。[S10][S11] |
| **AMD Compressonator** `V4.6.0` | **无对应 port**；发布 API 确认 2026-10-20 发布 V4.6.0，本表按此 release 核查。需要用户批准固定源码/打包方式 | 根许可 MIT；分发保留声明。完整 SDK/CLI/GUI 所含第三方组件另核 notices；若只选 CMP_Core，不引 GUI 整套依赖。4.6 发布 CLI/GUI 有 DLL 签名校验规则，不能直接当成自编 SDK 的部署合同。[S12][S13] | 上游 Windows/Linux x64；Core/SDK 覆盖 **BC1/3/5/7/6H**；CLI 有 signed BC6H 选项。[S14][S15] |
| **basis_universal** 固定 port `v2_1_0` | `basisu` **2.1.0#0**；无可选 features，static-only，依赖 zstd，x64 开 SSE、关 examples，仍安装 CLI。见 `extern/vcpkg/ports/basisu/vcpkg.json:2–17`、`extern/vcpkg/ports/basisu/portfile.cmake:1–46`。上游 latest 为 v2_50，不将其能力混入 2.1 | Apache-2.0；保留 LICENSE/适用 NOTICE，修改文件标明修改；第三方另有 MIT/BSD 等。port 的 `license:null` 不表示无许可，portfile 已收集这些许可。[S16][S17] | Windows/Linux x64 构建路径；LDR 中间表示可转 **BC1/3/5/7**；2.1 已有 UASTC HDR→**BC6H**。这是先编码中间格式再转 BC，不是一个直接原生 BC encoder。[S16] |

未安装或编译候选，因此“支持平台”是上游/port 合同，不是本仓已通过构建。

### 2.2 线程、质量档位与确定性

**确定性分两个问题：同一 binary/ISA/参数/线程配置重复运行，以及跨 Windows/Linux、编译器、ISA 的逐字节一致。**
本轮没有执行编码，五者的前者均标为**未核实**，也未取得跨平台 bit-exact 的充分保证。
并行 block 独立、没有显式随机调用，不能代替这项验证；encoder 版本、参数、ISA 路径、线程策略必须属于 cook 配置身份。

| 候选 | 线程模型与 Duct 接法选项 | 质量 / 速度档位；可据此得出的结论 |
|---|---|---|
| DirectXTex | 默认调用不启用并行；`TEX_COMPRESS_PARALLEL` 使用 OpenMP。可由 Duct shared jobs 分 face/image 调串行 CPU API，避免内部再开满核。[S05][S06] | BC7 DEFAULT / QUICK（主要 mode 6）/ USE_3SUBSETS；CPU BC6H 没有同样的 fast/basic/slow 开关，不能把 BC7 QUICK 当 BC6H 加速档。上游称 CPU BC6H/7 较慢；无本机吞吐实测 |
| bc7enc_rdo | 普通块编码、可选 ISPC bc7e；RDO 有自己的 multithreading 参数与工作量。需固定并关闭内部并行或统一预算，不可默认嵌套。[S09] | BC7 uber/partition/mode 档；RDO lambda 交换质量与后续 LZ 可压缩性。RDO **不会改变 BC7 固定 8 bpp GPU 占用**。缺 BC6H，单独采用仍需第二个库 |
| ISPC TC | SIMD kernel 由 C++ wrapper 直接调用；wrapper 无独立线程池。可在 Duct jobs 外层分 face/块行，ISPC 自身 SIMD 不等于多线程池。[S11] | BC7 ultrafast/veryfast/fast/basic/slow，含 alpha profile；BC6H veryfast/fast/basic/slow/veryslow。速度/质量优势仅为上游报告，未做同机比较 |
| Compressonator | CMP_Core 是 block API，可按 Duct jobs 预算分工；CLI/framework 的 NumThreads=0 自动扩线程不是必须采用的方式。[S14][S15] | Core 文档 BC1/3 分离散质量档，BC5 无质量档，BC6H/7 q∈[0,1]；更高质量更慢是厂商声称。文档部分 mode-mask 行含未来实现说明，不能当所有版本都已生效 |
| Basis | encoder 有 job_pool、multithreading 与 RDO 并行开关；部分 codec 即使关一个 flag 也仍可能用所给 pool，需连 pool 规模一起约束。[S18] | ETC1S quality 1–255；UASTC LDR/HDR effort、可选 RDO。中间编码+转码增加工序；多目标分发有价值，但本批仅桌面 BC，不能把“快速转码”当“完整 HDR 编码快速” |

DirectXTex 还有一个打包细节：固定 tag 的 `CMakeLists.txt:38–39,276–281` 默认探测并链接 OpenMP，
而本地 port 没有对应 feature。**`default-features=false` 不等于禁用 OpenMP 构建依赖/运行库**。
如果选择该库，必须明确允许其实际传递依赖，或另批准最小 port 配置；本轮没有改 port。[S19]

结论：**优先 DirectXTex CPU-only 作为单依赖方案**；ISPC TC 是性能备选，但要承担已停维护与 ISPC 工具链/打包成本。
Compressonator Core 也是全格式备选，但没有固定 baseline port；bc7enc_rdo 缺 HDR；Basis 的跨格式中间层超出本批主要收益。
这项排序基于覆盖与接入成本，不是未经测量的速度/质量冠军排名。

## 3. 设计问题与选项

### 3.1 渐进预览、BC6H 发布与 ≤10 s

**推荐分开工作格式和发布格式：**capture / GGX 各完整渐进快照保持线性 RGBA16F，只在最终完整结果发布时编码一次 BC6H。
现有 `LightingBake::StartFilter` 和 `ProjectAssets::PublishReflectionBake → SubmitWrite` 已分别掌握 CPU 工作与后台发布，
不需要新建编码线程池或发布 Manager。出处：`editor-app/app/product/editor_lighting_bake.cpp:238–271,600–615`；
`editor-app/app/product/editor_reflection_bake_assets.cpp:69–108`。

| 方案 | 代价 / 结论 |
|---|---|
| 每个渐进阶段都编码 BC6H | 预览接近最终压缩结果，但重复编码、延迟第一完整预览；不推荐 |
| **FP16 预览，最终仅编码一次** | 最快反馈，编码失败保留最后完整 FP16 快照；发布后与内存预览可能有有损差异，应以已发布 BC6H 的实际采样做最终质量验收 |
| 产品先宣告 final，编码在计时之外 | 只能证明滤波结束，不能证明持久结果可用；不建议用此口径满足 ≤10 s |
| GPU BC6H encoder | 可能快，但 DirectXTex 是 D3D11 路径；另一个实时 GPU BC6H 项目的 P4000 数据不是本机 CPU 数据，也不提供当前双后端既成接线。[S20] 本批不据此擅自引 compute 路径 |

**工作量与条件耗时估算：**8×6×Σ(256²…1²)=**4,194,288 texels**；按尾 mip 至少一块，
是 **262,224 个 BC6H block**，最终像素 payload **4,195,584 B（4.00122 MiB）**。
FP16 输入为 **33,554,304 B（31.99988 MiB）**。依据为 [S01][S02] 的块规格，完整计算在 `size-and-workload.json`。

`T_encode ≈ 262224 / R_blocks_per_second = 4.194288 / Q_Mtex_per_second`，还不含调度、临时分配和磁盘事务：

| 假设有效总吞吐（不是实测） | 8 个 cube 含 mip 的编码时间量级 |
|---|---|
| 0.1 Mtex/s | 41.94 s，几十秒 |
| 1 Mtex/s | 4.19 s，数秒 |
| 10 Mtex/s | 0.419 s，亚秒 |

这是一张**条件估算表，不是“预计该 CPU 一定落在此区间”**。本轮未找到可直接套用到固定版本 CPU BC6H、
同质量档/线程预算的可靠一手吞吐数据；真实编码耗时与赢家均为**未核实**。
例如若给编码留 2 s，实际总吞吐至少要 **2.097144 Mtex/s（131,112 blocks/s）**；
若 capture+filter 已占满 10 s，再快的非零编码也不能使总耗时达标。
R3 既有 Debug/validation 记录的 final 已有 Vulkan 12.674–13.983 s、D3D12 17.548–21.881 s，
不是 Release 对照，不能把“加压缩”说成已满足新目标（`docs/plans/batch-r3-indirect-lighting-spec.md:746–749`）。

建议 ≤10 s 计时从用户请求被接受至**最终编码/事务成功且该版本被采用可用**；同时分列 capture、filter、encode、commit/adopt。
取消/过期在最终 commit 前不得发布；commit 后按既有 receipt 收尾，不能冒称撤销了已写入文件。
先获编码器批准，再用上述固定工作量做一次 Release CPU 编码测量及质量比较，才选择可承诺的最终 profile。
这些是实施前的决策依据，不是本轮启动安装/测试的授权。

### 3.2 BC5 Normal 的 Z 重建与 shader 范围

现有 GLSL `shaders/scene_renderer/scene_shading.glsli:138–144` 和 HLSL
`shaders/scene_renderer/scene.frag.hlsl:153–161` 都读取 XYZ，缩放 XY 后归一化。
BC5 只有 RG，不能继续读取默认 B 当 Z。[S02]

推荐 cook 先把**包括 mip 0** 的源 XYZ 归一化，再存 XY；shader：

```text
xy = sample.rg * 2 - 1
z = sqrt(max(0, 1 - dot(xy, xy)))
n = normalize((xy * normalScale, z))
```

先重建 Z，后应用 normalScale；先 scale 再 sqrt 会改变已有语义。
glTF 规范定义正 Z 切线空间 normal，并规定映射后先 scale XY、再归一化。[S21]
负 Z 内容会丢符号；用户已裁定仍编码 BC5，导入警告报告负 Z / 越界 texel 数量，不拒绝导入。
保留 RGBA8 normal/fallback 的 XYZ 解码；由资源实际格式派生编码标志，传入现有材质数据路径，不按文件名猜、不新增 bind group。

受影响家族：GLSL 上述共用 include，以及 `scene`、`scene_shadowed`、`scene_indirect_debug`、
`scene_shadowed_indirect_debug`、`scene_local_reflections`、`scene_local_reflections_indirect_debug`、
`scene_shadowed_local_reflections`、`scene_shadowed_local_reflections_indirect_debug` 八个 fragment 入口；
HLSL 对应家族共用 `scene.frag.hlsl`。出处为这些文件开头 include/define，例如
`shaders/scene_renderer/scene.frag.glsl:3`、`shaders/scene_renderer/scene_shadowed_local_reflections_indirect_debug.frag.hlsl:4`；
包条目见 `shaders/shader_packages.ductshader:22,95,122,136,162,194,218,240`。
实施时需要生成两种二进制，不能只改一个普通 Lit shader。

### 3.3 能力查询与无 BC 设备

不能仅把 `supportsTextureCompression` 置 true。推荐按**格式+用途**建立实际支持事实：
Vulkan 查询具体 BC 的 optimal-tiling sampled/linear-filter、image usage/cube 条件；D3D12 查询
`D3D12_FEATURE_FORMAT_SUPPORT` 的 texture2D/cube/shader sampling 条件，上传另遵守 copy footprint。[S03][S22]
BC1/3/7 的 UNorm/sRGB 是不同枚举；BC5 不设 sRGB；BC6H UF16/SF16 不混淆。

| 无所需格式时的合同 | 代价 / 推荐 |
|---|---|
| **拒绝该必需资产的加载/驻留，返回精确错误** | 最小明确合同：指出格式/用途/资产；不把损坏或不支持伪装成 NotBaked。空场景/只用未压缩资源无需无条件拒绝启动；若默认环境是必需 BC6H，启动在该加载点明确失败 |
| offline 另 cook RGBA 目标变体 | 可覆盖更多设备，但增加产物、profile、选择和存储合同；不是本轮已批准的自动 fallback |
| runtime 解码回 RGBA | 多 CPU 工作、峰值内存和驻留恢复到未压缩，新增默认运行路径；不推荐默默加入 |
| 所有无 BC 设备一律拒绝启动 | 最简单平台最低要求，但会拒绝本不需要 BC 的工具/场景；需用户批准平台合同 |

还有独立边界：D3D12 `OPTIONS8.UnalignedBlockTexturesSupported=false` 时，**顶层**尺寸须为 4 的倍数，尾 mip 不受此顶层限制。[S23]
不能只给 encoder 边缘补块，就假定非 4 对齐的 GPU 纹理可创建；也不能偷偷扩大纹理尺寸而不改变 UV 采样域。
推荐 portable BC cook 要求顶层 4 对齐，其他尺寸明确保留新格式的 RGBA8，或按用户批准的源图重采样规则处理；两者的取舍见 T-D03。

### 3.4 新格式与一次重 cook：不用迁移层怎么落地

选项一是旧版本里扩展格式值，旧 loader 将未知值拒绝；选项二是**显式提升 cooked schema 版本**并整体重 cook。
用户已批准后者：**DTEX v3、DENV v2** 已落地；**DRFL v2** 在缺口收口片 6 接线；旧 DRFL1 明确要求重新生成，不保留 reader。
保留真实稳定 AssetId / SceneEntityId / source 归属；更新 encoder/profile/schema 使 ArtifactId 换代。
每个 blob 明确存储格式，布局从格式规则推导，不同时持久化可互相矛盾的 BPP/块宽副本。
依据：现有三个格式及 artifact profile 见 §1.3；不迁移的裁定见 §1.1。

具体落地顺序：

1. 先补 RHI block 上传/能力查询与新资源 codec，保留 RGBA 工作格式；用小 fixture 验证，不提前重烘焙 kiara。
2. 材质从权威源图/模型重导入，先生成语义正确 mip，再编码；profile 固定 encoder 版本、格式、质量、线程/ISA 策略。
3. 全局环境在 T1 获批且太阳策略定稿后，从原始 HDR 重新生成 env/irradiance/prefilter，随后编码；同步发布必需 built-in 与 metadata。
4. 局部 reflection 从作者场景与 `.ductbake` 的来源/参数重新生成，或使用仍存活的最终 FP16 工作快照编码；**若只剩旧 DRFL，须回到作者场景重建，不引入旧 reader 转换器**。源场景/依赖缺失则报告无法重建。
5. 由现有 WriteSession/ProjectAssets 原子发布、采用新 locator；不改 source 身份，不覆写其他场景 recipe。旧格式明确报“重导入/重新生成”，不回退 Unknown/NotBaked；旧 artifact 的回收沿既有 in-use/last-good/事务保护。

这意味着旧项目必须完成一次重 cook 后再用新 loader；不是“旧文件无需操作仍可读”。BRDF LUT 即使保持 RG16F，
若 DTEX 统一升版，也要由现有生成器重写新 header；UI PNG 不涉及这个版本变化。
发布真实入口为 `editor-app/app/product/editor_reflection_bake_assets.cpp:69–108`、`tools/asset_database/reflection_bake_package.cpp:243–280`；
现有 DTEX 版本拒绝已有明确 regenerate 诊断（`engine/resource/resource_types/texture_resource.cpp:247–252`）。

### 3.5 kiara 预计容量与 D08

现有文件实际 **71,352,340 B（68.04689 MiB）**。参数来自
`resources/engine/kiara_1_dawn.ductenv.meta.json:8–21`；读取原文件头确认 52-byte DENV v1 header。
按 `6×Σ ceil(mipWidth/4)×ceil(mipHeight/4)×16` 计算 BC6H，不套简单除 8 忽略小 mip：

| blob | 尺寸 / mip 数 | 当前 RGBA16F payload / B | BC6H payload / B |
|---|---|---:|---:|
| env | 1024² / 11 | 67,108,848 | 8,388,768 |
| irradiance | 32² / 1 | 49,152 | 6,144 |
| prefilter | 256² / 9 | 4,194,288 | 524,448 |
| 全压缩合计 | | 71,352,288 | **8,919,360（8.50616 MiB）** |
| **保留 irradiance FP16** | | | **8,962,368（8.54718 MiB）** |

新 header 尚未定，以上是像素 payload，不假定额外 zstd 比例。推荐方案约省 **87.44%** 文件容量，
不是 GPU 实际 heap commitment 保证；实际 allocation 仍有后端对齐。计算原始数据在 `size-and-workload.json`。
**T-D06 已批准压缩后的 kiara 与 metadata 作为普通 Git 文件替换现有版本，不引入 LFS。**
片 3 报告实际文件大小及 Git 历史新增量；HDR 源、Sponza cook 与 probe bake 产物仍只在本地。

### 3.6 D10：HDRI 太阳能量与解析太阳归属

#### 本轮实际统计了什么

输入是 metadata 指向的本地 `build/verification/HDR/source/kiara_1_dawn_4k.hdr`，
4096×2048，25,413,182 B；复用现有 `read_hdr` 只读 RGBE，不运行 bake。
元数据声明 Poly Haven kiara_1_dawn / CC0；官方描述是曙光场景，不提供可直接用作分割真值的太阳 mask。[S24]
方法沿现有采样坐标 `tools/generate_ductenv_from_hdr.py:127–163`：

```text
Y = 0.2126 R + 0.7152 G + 0.0722 B
dΩ(row) = (2π/W) × [cos(row·π/H) - cos((row+1)·π/H)]
区域占比 = Σ区域(Y·dΩ) / Σ全图(Y·dΩ)
longitude = atan2(z,x); elevation = asin(y)
```

像素用中心角，面积用精确纬带；ΣdΩ=4π。Y 是线性 RGB 的亮度代理，**不是经光谱/曝光标定的物理太阳功率或 lux**。
记录见 `hdri-statistics.json`、`hdri-direction-analysis.json`；`hdr-overview.png` 用于识别区域，
没有用 tonemap 后像素代替 HDR 积分。

| 量 | 结果 | 能说明 / 不能说明 |
|---|---:|---|
| 全图 ΣYdΩ；平均 Y | 10.54690282；0.83929586 | 本地输入的相对亮度积分；不是太阳分量 |
| 最大 Y | 67.0424002；RGB=(77,65.5,53)，像素(1381,521)，零起点 | 没有负值、非有限值或超 FP16 范围通道；可评估 UF16。不能证明最高点是太阳 |
| 最亮点方向 | (0.373962,0.696727,−0.612146)；高度44.165°、经度−58.579° | 总览中是高处的孤立亮点；其天体身份**未核实**，不能把它擅称太阳或月亮 |
| 围绕最亮点 0.266° / 1° / 5° 圆帽 | **0.01321% / 0.02312% / 0.14828%** | 对选定 mask 的积分；**不是已量化的太阳能量占比** |
| 全图 Y≥10 的像素 | 占积分 **24.85827%** | 能量不只集中在那个小亮点；阈值不能自动分离太阳 |
| 曙光区域：高度−5°…10°、经度43.374°±15° | **14.28248%**；RGB 各自积分占比20.87236% / 12.77891% / 5.01612% | 先在该纬带滑动30°窗口取最大积分，再按固定 mask 统计；包含云/天空/部分地面，不能把整块删掉当“去太阳” |
| 整个−5°…10°纬带 | **31.54333%** | 说明宽范围低空亮度；同样不是太阳独立分量 |

**“物理太阳区域的独立能量占比”仍为未核实。** 已给出可复算候选区域与上下文，但没有独立太阳分割/辐射基线，
不能把任一阈值、最亮点或曙光窗口标为太阳真值，更不能据此声称只重复了 0.013%。

#### 当前解析光是否同源

RealModelComparison 的可核实预设：local −Z 旋到 `(0.35,0.8,0.45)`，白色默认，intensity=4，
ambientStrength=0.12（`tests/integration/rendering/test_gpu_real_model_e2e.cpp:3404–3416`；
`engine/scene/components/light.h:8–15`）。LightingSystem 把旋转后的 −Z 直接作为 toward-light，
不是再反号（`engine/rendering/scene_renderer/render_lighting_system.cpp:88–91,151–153`）。
归一化后 `(0.356291,0.814379,0.458088)`，高度54.526°、经度52.125°。

它与最亮点夹角 **65.151°**，与曙光窗口亮度加权方向（高度6.018°、经度44.415°）夹角 **48.906°**。
围绕解析光方向0.266°圆帽仅占全图积分 **0.0005714%**；没有同方向的小太阳峰证据。
所以：**该预设没有按 HDRI 亮点方向对齐；同一次物理太阳的强度标定也未核实**。
数值在测试里固定写入，并非读取 HDR 元数据推导。
仓库另有 preview preset intensity=3、不同方向，不能把所有编辑器场景统称一个太阳预设
（`tests/shared/rendering/preview_sample_scene.h:118–123`）。

不带遮挡的相对量级参考：用同一 HDR 积分 `E(N)=ΣY·max(N·ω,0)·dΩ`，
向上 N 的 E=**3.16381**，朝解析太阳 N 的 E=**5.43559**；解析白光 intensity4 的对应项为
**3.25751 / 4.00000**。这是 renderer 线性数值的入射亮度代理，尚未乘材质 BRDF、阴影、AO、局部反射选择或曝光，
**不是“重复计光百分比”的渲染实测**。它表明解析项不小，而非一个已校准 HDRI 太阳的准确替身。

当前 direct BRDF 与 IBL diffuse/specular 相加；有环境时 ambientStrength 不再作为额外平光叠上去
（`shaders/scene_renderer/scene_shading.glsli:164–215`）。预计影响：室外额外 direct 会改变受光面和高光，
方向未对齐时可能有不一致的光影线索；室内解析光受启用的阴影约束，但全局 irradiance 本身没有房间几何可见性，
由其导致的漏光是另一个问题，不能把去太阳当作遮挡/GI 修复。具体场景前后能量差**未实测**。

| T1 重 cook 可选方案 | irradiance / prefilter 与视觉代价 |
|---|---|
| 保持当前 HDR 与解析光 | 保留现有画面，明确艺术组合；已由 T-D07 选定，不再等待太阳分离 |
| 保留 HDR，关掉或下调解析光 | 少一个潜在重复源；当前 IBL 无对应方向的几何阴影，可能丢失需要的直射/阴影，不能直接认为更正确 |
| 识别真实 solar component，从 HDR 扣除，由解析光承担 | 要先得到太阳 mask、残余天空填充、方向与强度标定；不是抹黑一片。去除后的 HDR 必须**重新生成 irradiance 与所有 GGX mip**，不能只换 skybox；低粗糙度高光/有限太阳圆盘与解析方向光的差异也需比较 |
| 更换有明确太阳归属的 HDR / 分离天空和太阳输入 | 最易建立校准真值，但改变环境内容、基线与来源；需要用户同意，不在调研中改资产 |

用户已裁定 **不改 HDR、不分离太阳**：方向上无重复，解析光与 HDRI 方向不一致属艺术组合。
如果用户选择分离，应与 T1 那一次全局重 cook 合并，先处理原始 HDR，再做卷积和 BC6H；
现有工具直接对输入做 irradiance/prefilter 的证据为 `tools/generate_ductenv_from_hdr.py:277–389,591–611`。

## 4. 推荐方案

1. **DirectXTex 固定 baseline 的 CPU 库优先**，关闭默认 DX11 功能及不需要的工具/图片 I/O features；明确 OpenMP 传递依赖与实际运行库。只在工具/产品 bake 的编码职责里消费，不把 SDK 类型暴露进 RHI。
2. 先建立真实 BC 格式/用途能力和块布局，再接资源 codec、residency、cook 与现有 CPU 缩略图解码；按现有角色选 BC7 sRGB / BC5 / BC7 UNorm，env+prefilter 与最终 probe 用 BC6H；irradiance、LUT、UI 保持未压缩。
3. 共享 jobs 预算；渐进完整 FP16 快照不压缩，最终发布只编码一次。版本/参数进入 artifact profile；取消、过期、失败与 GPU 退休继续由现有 owner 管，不增加同义服务。
4. 显式 cooked schema 升版，权威源一次重 cook，不加旧版 reader、自动迁移或兼容别名。保留 AssetId 和事务采用事实；体积下降不改变 D08。
5. 太阳策略与压缩质量分别判断。本轮未建立物理太阳 mask，不改 HDR；若决定分离，在同一次环境重 cook 前完成输入归属。

本批**不需要新增 UI**：已有槽角色、import/bake 入口足以承载默认策略。只有用户以后要求逐资产质量/格式覆盖，
才需要独立定义配置与界面；本报告不提前设计设置面板。

探针 CPU BC6H 的 Release 实测为 8×256² 全 mip 47.042 s、8×128² 11.208 s，均非整体 ≤10 s。
用户已确认片 5/6：最小 compute 已交付，GPU Quality 编码已接入最终发布；不将环境 CPU 编码更换为 GPU，
不降低质量或改变时限。CPU 测量依据和 GPU 编码合同见缺口收口研究的 B 节及末尾裁定。

## 5. 用户裁定与分片验收

| 编号 | 已批准的合同 |
|---|---|
| **T-D01** | vcpkg baseline `8cc2c328d01d27914329cfc097abace97310bf39` 的 DirectXTex **2026-05-07**，`default-features=false`，只用 CPU API。允许 OpenMP 构建依赖；禁止 `TEX_COMPRESS_PARALLEL`，并行由 shared jobs 按 face/mip 分派。SDK 类型仅留在编码/解码实现文件，不进入 RHI/resource 公共头。 |
| **T-D02** | 材质 BC7 UNorm / sRGB 唯一档为 QUICK。参考测量：Release、16 个 worker、Sponza 完整 cook，DEFAULT 1125 s / QUICK 56 s；mip0 RGB PSNR 42.77 / 38.93 dB。否决 DEFAULT：导入时间过长。渐进预览保持 RGBA16F；最终发布时只用 GPURealTimeBC6H Quality 编码一次 BC6H UF16（不是 CPU DirectXTex）。≤10 s 从请求接受到最终写入并采用，分列 capture / filter / encode / commit。 |
| **T-D03** | 缺所需格式能力时只拒绝该资产，错误包含格式、用途、资产，不全局拒绝启动。顶层尺寸非 4 倍数的材质纹理保留新格式 RGBA8，并输出一条导入警告。 |
| **T-D04** | DTEX v3 / DENV v2 / DRFL v2（probe 最终使用 GPU Quality BC6H）；每个 blob 记录自身格式，布局由格式推导。旧版本明确要求重新导入/生成，不留旧 reader、转换器或迁移层。 |
| **T-D05** | §1.4 的未压缩例外保持。Normal 先归一化再存 XY；负 Z / 越界 texel 不拒绝，警告报告数量。shader 先重建 Z，再 normalScale，再归一化；解码分支来自实际资源格式。 |
| **T-D06** | 压缩 kiara 与 meta 普通 Git 替换现有版本，不用 LFS；`.ductenv/.ducttex/.ductrefl/.ductreflection` 标为 binary。HDR、Sponza cook、probe bake 本地，不提交；fixture 仅小尺寸。片 3 报告大小与仓库增长量。 |
| **T-D07** | 不改 HDR、不分离太阳。D10 结论：方向上无重复，解析光与 HDRI 方向不一致属艺术组合。测量依据见 §3.6，不把候选区域积分当太阳真值。 |

每片单独交付、单独提交，经用户确认后才开始下一片；不新增 UI。

编解码统一入口为 `tools/texture_codec/` / `duct_texture_codec`，仅其 `.cpp` 调用 DirectXTex。
依赖向 core/resource，不允许 engine 反向依赖；当前消费者是材质导入、后台纹理缩略图和 BC GPU
fixture 与环境导入；反射探针最终发布改由 engine 的 GPU 编码器负责，不依赖此 tools 模块。材质 importer 在自己的 shared jobs 中按 image/mip 编码，
CLI 只拥有一份 Duct jobs，不在 SDK 内启用并行。编码 profile 固定 BC7 QUICK、其余格式 DEFAULT / threshold=0.5，
输入先生成完整语义 mip；BC5 mip0 也归一化，负 Z / XY 超单位圆仅计数警告。


1. **RHI 与资源格式**：两后端 BC1/3/7 UNorm+sRGB、BC5 UNorm、BC6H UF16；按 sampled / linear filter / cube 查询。共享块布局覆盖 §1.2 的上传、拷贝、预算与驻留；BC 不可作 render target；DTEX3。每种格式双后端 GPU 采样与 DirectXTex CPU 解码对照，含 1×1/2×2 尾 mip、六面 cube、缺能力错误与重复编码逐字节一致性。内置 LUT/常量纹理由源生成 DTEX3，暂不动全局环境。
2. **材质纹理**：先生成 mip 再按槽编码；encoder 版本、参数、质量进入 artifact profile。八个 fragment 入口接 BC5，缩略图先 CPU 解码。重 cook 本地 Sponza，报告磁盘/驻留体积、Release 双后端基线帧时及同机位前后图。
3. **全局环境**：DENV2 分段格式与 CPU BC6H 已交付；缺口收口片 4 用
   `duct_asset_importer --import-environment <input.hdr> --output <output.ductenv>` 替代环境 Python
   生成器和单独压缩命令。已有 stb 读取 HDR，render-assets 的 shared jobs 做 cube、cosine/π
   irradiance 和共享 GGX 卷积，统一 codec 编码 env/prefilter，irradiance 保持 FP16。
   命令直接写 DENV2 和相同 schema 的 meta；不引入额外 FP16 导出文件或 executable。
   仅最终 kiara/meta 普通 Git 替换；验证用未压缩 DENV 留在 build。
4. **反射探针**：缺口收口片 6 以 GPURealTimeBC6H Quality 完成最终一次 BC6H UF16 编码、块读回、DRFL2 和既有写盘采用闭环；渐进预览仍 FP16。commit 前取消/过期不发布。完整质量与 Release 双后端 ≤10 s 验证记录在 `build/verification/gap-closure/slice6/verification.md`；未通过门槛时停止，不降质量。

同输入、同参数重复编码必须逐字节一致；跨平台一致性记录实际结果，不作为通过条件。
片 1：579 项相关 CPU 测试、Vulkan 20 / D3D12 19 项 GPU 用例通过；Windows/Linux 各 288 组重复编码一致，本批跨平台 288/288 一致。完整日志只放 `build/verification/t1-texture-compression/slice1/`。
片 2：材质槽压缩、唯一 codec、八组双语言 BC5 shader 和 BC 缩略图已接线；238 项相关 CPU、
Vulkan 18 / D3D12 18 项 GPU 测试通过，Windows 串行/共享 jobs 编码逐字节一致；当前统一
codec 的 Windows/Linux 各 288/288 重复编码一致，跨平台 288/288 一致（仅记录实测结果）。
本地 Sponza 的 73 张 DTEX 总大小 402655216 → 100667308 bytes；两后端真实纹理逻辑驻留
402915332 → 100927424 bytes。Release 固定路线六组均值/中位数下降，部分尾延迟上升；
配对表见 [Sponza 基线](../reference/rendering/sponza-gpu-baseline.md#t1-材质纹理压缩对照2026-10-21release)。
双后端同机位前后图、命令、原始数据与逐项测试修改理由在
`build/verification/t1-texture-compression/slice2/verification.md`；产物未入库。Linux 另对四个
受影响实现做 GCC C++20 严格语法检查，未做全引擎/GPU 验收。
材质档位裁定已落实：QUICK 唯一档、profile 已换代；两个预 cook 测量入口已删除。193 项相关 CPU、双后端各 18 项 GPU 复验通过；BC7 两格式 Windows/Linux 各 72/72 重复及跨平台字节一致。最终本地 Sponza 已重 cook；17 号挂布双后端 DEFAULT/QUICK 特写供用户验收，记录仍在片 2 verification。
片 3 的历史交付：DENV2 分段格式、唯一 codec 环境压缩和当时的 Python 编排已接通；当前命令见上文。
kiara 71352340 → 8962432 B（减少 87.439%），irradiance 原样；新 DENV 的 Git loose blob
新增 8488339 B，旧 blob 保留在历史中（不是仓库缩减）；实际环境逻辑驻留 Vulkan
71352352 → 8962432 B、D3D12 71352544 → 8962624 B（含各后端对齐 UBO）。
相对 FP16，全脸全 mip 线性 RGB、以各段源峰值归一的 PSNR 为 env 68.4756 / prefilter 63.4712 dB；
相应 SNR 为 36.5062 / 32.3667 dB。Release 默认 15 个编码 worker 的 kiara 编码阶段为 208.940 s，
不是片 4 的八探针计时。完整重复编码逐字节一致。96 项 CPU、8 项 Python、双后端各 6 项 GPU
及各 1 项 Sponza 实际出图通过；新旧相机 JSON 完全一致，截图保留给用户人工验收。
具体命令、逐项测试修改理由、质量数据和 Git 增量见
`build/verification/t1-texture-compression/slice3/verification.md`。探针当前发布路径见本节第 4 项。
实施同步 CODEBASE_REALITY、资源合同、R3 D10 与上级 T1 顺序；每片交付最后一行记录“摩擦/缺口”。

缺口收口片 3/4（2026-10-22）：Sponza 同源图解码/mip/编码复用，73 个 AssetId 与文件保留，
Release 完整 cook 53.733718 s（对照 56.0 s）；两组 MR 同字节、不同身份已核实。
HDR 卷积已迁入 C++：相对旧 FP16 中间产物，env/irradiance/prefilter 的全脸全 mip 线性 RGB
PSNR 分别为 97.9238 / 75.6811 / 96.9555 dB，均达到 ≥45 dB。Release 原生命令的卷积
0.2920743 s（原 Python 70.8 s），BC6H 编码另计 194.9849491 s。kiara 文件前后均
8,962,432 B；新环境和 meta 的 Git loose blob 合计增加 8,489,275 B，旧产物留在历史中。
双后端各前后同机位 PNG 已生成，视觉判断由用户完成。命令、原始数据、测试与逐项测试修改理由见
`build/verification/gap-closure/verification.md`。片 5/6 后续已获确认，当前实施与验收见本节第 4 项。


缺口收口片 6（2026-10-22）：GPURealTimeBC6H Quality 最终发布、块读回与 DRFL2 采用已接通。
真实 Sponza 八探针 FP16、全 mip 线性 RGB，以整个测试集 peak=56.9375 计算 PSNR：

| 指标 | CPU DirectXTex DEFAULT | Vulkan GPU Quality | D3D12 GPU Quality |
|---|---:|---:|---:|
| 汇总 PSNR（dB） | 75.593882 | 74.934035 | 74.933687 |
| 最差 face-mip（dB） | 64.182675 | 62.592096 | 62.592096 |

两后端均达到汇总不低于 CPU−1 dB、最差不低于 CPU 最差−3 dB。每后端重复编码
432/432 个 face-mip 逐字节一致；跨后端 161/432 相同、271/432 不同，只记录、不作门槛。
Release、16 shared workers、8×256² 完整 mip，从请求接受到写入并完成目录采用：

| 后端 | capture（s） | filter（s） | encode（s） | commit / adopt（s） | 总计（s） |
|---|---:|---:|---:|---:|---:|
| Vulkan | 0.092467 | 2.441226 | 0.041083 | 0.332543 | 2.911284 |
| D3D12 | 0.800240 | 2.050122 | 0.058513 | 0.370492 | 3.283286 |

前一次有效整链测量分别为 3.923008 / 3.599997 s，也在 10 s 内；未清理驱动 PSO 缓存。
质量原始表、最终 Release 日志、采用与文件格式证据、取消/过期回归及命令见
`build/verification/gap-closure/slice6/verification.md`。旧 DRFL1 必须重新烘焙，不新增迁移层。


## 6. 来源与本轮证据

### 仓内源码与一次性数据

表中源码行号固定于开头 HEAD；依赖核查沿 R3 §7.3 的“baseline + port + features + 上游”口径。
本轮数据目录：`build/verification/t1-texture-compression/research/`，不入库：

- `vcpkg-candidates.json`：baseline、ports、portfile、依赖清单；各候选 `*-repository/release/head.json`：GitHub 元数据，含查询失败的真实状态。
- `directxtex-{cmake,compress}.txt`、`bc7enc*-header.txt`、`ispc-wrapper.txt`、`basisu-parameters.txt`：所核查的一手源码；`encoder-source-urls.json` 记录原 URL。
- `ispc-presentation.pdf/.txt`：上游 BC7 SIMD 技术材料；没有可用来推算本机 CPU BC6H 的吞吐表。
- `size-and-workload.json`：块数/文件容量/条件吞吐换算；`hdri-statistics.json`、`hdri-direction-analysis.json`、`hdr-overview.png`：本地 HDR 只读统计与区域检查。
- `polyhaven-kiara-info.json`：来源元数据；`document-checks.json`：源码行号与文档检查记录。

调研阶段验证是源码/port 核查、上游资料核查、HDR 数值积分与格式容量计算；当时没有编码器实测、引擎构建、GPU 测试或质量排名。后续实施证据另见 §5。

### 外部一手来源（2026-10-21 核查）

- **S01** [Microsoft：BC 格式与用途](https://learn.microsoft.com/en-us/windows/win32/direct3d11/texture-block-compression-in-direct3d-11)。
- **S02** [Microsoft：BC1–5 的块布局](https://learn.microsoft.com/en-us/windows/win32/direct3d10/d3d10-graphics-programming-guide-resources-block-compression)；[BC6H](https://learn.microsoft.com/en-us/windows/win32/direct3d11/bc6h-format)；[BC7](https://learn.microsoft.com/en-us/windows/win32/direct3d11/bc7-format)。
- **S03** [Khronos：textureCompressionBC 与逐格式能力查询](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceFeatures.html)。
- **S04** [DirectXTex may2026 MIT license](https://raw.githubusercontent.com/microsoft/DirectXTex/may2026/LICENSE)。
- **S05** [DirectXTex Compress API 说明](https://github.com/microsoft/DirectXTex/wiki/Compress)。
- **S06** [固定 tag 的压缩实现](https://raw.githubusercontent.com/microsoft/DirectXTex/may2026/DirectXTex/DirectXTexCompress.cpp)；[参数/API](https://raw.githubusercontent.com/microsoft/DirectXTex/may2026/DirectXTex/DirectXTex.h)；[平台说明](https://raw.githubusercontent.com/microsoft/DirectXTex/may2026/README.md)。
- **S07** [bc7enc_rdo README，固定 commit](https://github.com/richgel999/bc7enc_rdo/blob/b9438627eef73a1157e84201b6fa6eb2ffd6d9f0/README.md)。
- **S08** [bc7enc_rdo 各组件许可](https://raw.githubusercontent.com/richgel999/bc7enc_rdo/b9438627eef73a1157e84201b6fa6eb2ffd6d9f0/LICENSE)。
- **S09** [rdo encoder 参数](https://raw.githubusercontent.com/richgel999/bc7enc_rdo/b9438627eef73a1157e84201b6fa6eb2ffd6d9f0/rdo_bc_encoder.h)；[实际格式分派](https://raw.githubusercontent.com/richgel999/bc7enc_rdo/b9438627eef73a1157e84201b6fa6eb2ffd6d9f0/rdo_bc_encoder.cpp)。
- **S10** [ISPC TC 平台、停维护声明和许可](https://github.com/GameTechDev/ISPCTextureCompressor/blob/79ddbc90334fc31edd438e68ccb0fe99b4e15aab/readme.md)；[归档状态](https://github.com/GameTechDev/ISPCTextureCompressor)。
- **S11** [ISPC TC profile/API](https://raw.githubusercontent.com/GameTechDev/ISPCTextureCompressor/79ddbc90334fc31edd438e68ccb0fe99b4e15aab/ispc_texcomp/ispc_texcomp.h)；[wrapper](https://raw.githubusercontent.com/GameTechDev/ISPCTextureCompressor/79ddbc90334fc31edd438e68ccb0fe99b4e15aab/ispc_texcomp/ispc_texcomp.cpp)。
- **S12** [Compressonator V4.6.0 release](https://github.com/GPUOpen-Tools/compressonator/releases/tag/V4.6.0)；[release API](https://api.github.com/repos/GPUOpen-Tools/compressonator/releases/latest)。
- **S13** [Compressonator V4.6.0 MIT license](https://raw.githubusercontent.com/GPUOpen-Tools/compressonator/V4.6.0/license/license.txt)。
- **S14** [AMD CMP_Core API/质量说明](https://compressonator.readthedocs.io/en/latest/developer_sdk/cmp_core/)；[上游平台/SDK](https://github.com/GPUOpen-Tools/compressonator/tree/V4.6.0)。
- **S15** [AMD CLI 格式、线程与质量参数](https://compressonator.readthedocs.io/en/latest/command_line_tool/commandline.html)。
- **S16** [Basis v2_1_0 的格式、平台与许可说明](https://raw.githubusercontent.com/BinomialLLC/basis_universal/v2_1_0/README.md)。
- **S17** [Basis 固定版本 LICENSE](https://raw.githubusercontent.com/BinomialLLC/basis_universal/v2_1_0/LICENSE)；[第三方 DEP5](https://raw.githubusercontent.com/BinomialLLC/basis_universal/v2_1_0/.reuse/dep5)。
- **S18** [Basis 固定版本线程/质量参数](https://raw.githubusercontent.com/BinomialLLC/basis_universal/v2_1_0/encoder/basisu_comp.h)。
- **S19** [DirectXTex 固定 tag CMake / OpenMP](https://raw.githubusercontent.com/microsoft/DirectXTex/may2026/CMakeLists.txt)。
- **S20** [GPURealTimeBC6H 作者的 GPU 速度/质量表](https://github.com/knarkowicz/GPURealTimeBC6H)。仅为作者报告，不作本机 CPU 预测。
- **S21** [Khronos glTF 2.0：Normal Texture](https://github.com/KhronosGroup/glTF/blob/main/specification/2.0/Specification.adoc#normal-texture)。
- **S22** [D3D12_FEATURE_DATA_FORMAT_SUPPORT](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_format_support)。
- **S23** [D3D12 OPTIONS8：顶层 BC 尺寸对齐](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_d3d12_options8)。
- **S24** [Poly Haven kiara_1_dawn](https://polyhaven.com/a/kiara_1_dawn)；[官方 asset info](https://api.polyhaven.com/info/kiara_1_dawn)。

摩擦/缺口：同源图计算已复用，73 个输出身份/文件仍各自保留；HDR 卷积已迁 C++，编辑器 HDR 导入 UI 未实现；旧 DRFL1 需重新烘焙；GPU 跨后端字节不同，质量与时限均已过门槛。不再将物理太阳分割作为 T1 前置。
