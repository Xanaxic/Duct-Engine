# R3b 照明探针体积调研

> 日期：2026-10-21。性质：事实、估算与待裁定选项；不是实施计划或 UI 规格。
> 源码快照：`main@2c6f78f1`。本轮不改代码、不装依赖、不运行烘焙、不提交。
> 本文 `file:line` 均相对于仓库根目录 `D:/Projects/Duct-Engine`；外部来源见文末链接。

**调研结论：固定网格与方向距离矩不决定必须用哪一种 baker。** 光栅六面捕获加上真正的上一轮 GI 反馈，可以近似求多次漫反射；单次 capture 或只增加滤波样本数不可以。Embree 能提供另一条求交路径，但它不是 GI baker，也未获引入批准。现有反射烘焙责任可以复用，现有反射捕获的输出和内存模型不能原样扩成数千个照明探针。依据分别见 §2、§6。

本轮沿用、不重新裁定的边界：

- D04/D05：世界轴对齐规则网格、八面体线性 irradiance **E**、方向距离一/二阶矩、2D atlas；体积内没有有效邻居时保守黑色并诊断，有效黑色不是缺失。`docs/plans/batch-r3-indirect-lighting-spec.md:308–325,776–777`。
- D06/B03：Embree 只批准评估，版本/features/部署/体积仍待批准。替换为无 Embree 算法也需要本次算法裁定，不自动视作解除了原阻塞。`docs/plans/batch-r3-indirect-lighting-spec.md:778,796,847–862`。
- D12：后台渐进、每次完整快照、失效重排队、取消/失败保留最后完整结果。D15：AO 不重复相乘，不压暗 direct/emissive。`docs/plans/batch-r3-indirect-lighting-spec.md:436–472,784,787`。
- 用户本轮已定：**一个 Bake 入口，GI 先于反射捕获，菜单与状态栏只有一套**。不提出第二个 GI Bake 菜单或状态栏。

## 1. 业界做法对比表

表内是各自产品/版本的事实，不表示 Duct 要复制其表示、UI 或依赖。外部产品没有在本机运行；文档未说明的交互不补写为事实。

| 引擎 / 范围 | 数据表示与放置 | 烘焙 / 更新方式 | 防漏光与局限 | 编辑器入口；详细证据见 §4 |
|---|---|---|---|---|
| Unity 6 Light Probe Group | 每点 L2 SH，RGB 共 27 个 float；组内手工点，不是自动自适应体积；采样采用四面体空间划分 | Progressive CPU/GPU lightmapper 烘焙 | 人工在明暗边界加点；稀疏点插值不等于几何可见性 | Light Probe Group 编辑工具；点可移动/复制；[U01]、[U02]、[U10] |
| Unity 6 URP Adaptive Probe Volumes | 自动分层 bricks；可选 SH L1/L2；Global/Scene 自动范围或 Local 手动 Size，Baking Set 控制最小/最大间距 | Lighting 窗口烘焙；可单独 Bake Probe Volumes；不是实时多反弹更新器 | Virtual Offset、无效点 Dilation、Rendering Layers、采样偏移；仍有薄墙漏光问题 | APV Inspector + Rendering Debugger；[U03]–[U09] |
| Unreal Volumetric Lightmap | 自适应 4×4×4 采样 bricks；第三阶 SH（原文术语）；Importance Volume 内几何附近更密，GPU 逐像素插值 | Lightmass 构建静态间接光，Movable 接收 | 降低 Detail Cell Size/加厚墙；受 Maximum Brick Memory 限制；不是精确逐点可见性 | World Settings / Lightmass、Show → Visualize → Volumetric Lightmap；[E01] |
| Unreal Lumen（仅对比） | 动态 GI/反射系统，不是作者放置的 baked irradiance grid | 软件距离场追踪或硬件 RT 路径；无需把本批改成 Lumen | 需要另一组场景表示/追踪能力 | Project Settings 选择；不当作 R3b 编辑器模板；[E03] |
| Godot 4 LightmapGI 的 probes | 自动生成点或手工 LightmapProbe；4.5 源码为每点 9 个颜色 SH 系数 + 四面体/BSP | 和 GPU lightmap bake 一起生成；probe 只存间接光，动态物体的 direct 仍实时计算 | 低密度插值有精度限制；并非 DDGI 的方向距离矩防漏光 | LightmapGI Bake Lightmaps；白球/Gizmos；[G01]、[G02]、[G06] |
| Godot 4 VoxelGI | 有界体素 GI，不是每点八面体网格；Node 原点 + Extents，Subdiv 控制分辨率 | 先 bake 静态几何；灯与配置允许的动态物体可实时贡献；可启用 Two Bounces | Bias/Normal Bias、Interior 等；加大偏移有漏光代价 | Node、盒体手柄、顶部 Bake；Forward+ 限定；[G03] |
| Godot 4 SDFGI | 跟随相机的 SDF cascades/probes，不是固定作者体积 | 自动生成；支持动态灯，不支持动态遮挡体贡献 | Use Occlusion 增加射线；cell size/偏移；反馈过强可能发散 | WorldEnvironment → Environment → SDFGI；无独立盒子 Bake；[G04]、[G05] |
| NVIDIA RTXGI DDGI SDK / UE4 插件 | 规则 probe grid、八面体 irradiance + 距离矩、probe 状态/偏移；当前 SDK 用 texture arrays，不等于 Duct 的 2D atlas ABI | RT 采集、时间累计、递归 irradiance；SDK 仍要求应用负责追踪/材质；UE 插件可 Runtime Static | 距离统计可见性、relocation/classification；薄墙仍可能漏光 | UE4 DDGIVolume Actor、Transform、Probe Counts、球/距离调试；[N01]–[N05] |
| Frostbite（公开的 2018 Flux / 2024 GIBS） | Flux 输出 lightmaps/irradiance volumes；GiGrid 流送体积；GIBS 的探针后来改为八面体与距离衰减 | Flux：CPU path tracing + Embree；GIBS：动态 surfels/probes + RT，不能混称一种 baker | GIBS 公开展示 variance depth attenuation；不证明 Duct 已有其能力 | 公开演讲说明艺术工作流，但未核实完整创建/状态 UI；[F01]、[F02] |

**不能把“有探针球”当作同一种方案。** Unity Group/Godot LightmapGI 的 SH 点、UE 的自适应 VLM、DDGI 的带可见性规则网格，存储与失效责任不同；D05 已选最后一种方向，前几种主要提供交互和质量问题的参照。[U01]、[E01]、[G06]、[N01]

## 2. 烘焙算法选项

### 2.1 选项 A：无 Embree，光栅 cube + 跨轮反馈

**可行性判断：算法上可行，属于带空间缓存误差的迭代光传输，不是现有 capture 已完成 GI。** NVIDIA 的集成资料明确在 ray hit 处做 direct，再查询附近 probe 的 recursive irradiance；将第一段可见性采集改成全景光栅，是本报告的算法推导，不是 NVIDIA 对 Duct 或此替代实现的验证。[N01]

令 `P` 为探针集合，`E^(0)=0`，把 geometry/material/light/environment 冻结为同一份输入：

1. 第 k 轮对所有有效探针捕获线性 HDR 入射 radiance。命中表面 x 的出射项是 `L_base(x) + ρ_d(x)/π × E^(k-1)(x,n)`；`L_base` 包括光源直接照明和 emissive，miss 使用约定的环境 radiance。这里用漫反射运输近似；不把反射 cubemap 的镜面递归加入这个环。
2. 对捕获方向按立体角和半球余弦积分，得到所有方向上的新 `E^k(p,n)`；方向距离矩由**探针第一段几何距离**产生，不能用色值/亮度代替。
3. 所有探针都完成后才交换上一轮/下一轮。不能让后烘的点读本轮已更新的邻居，否则结果受遍历次序影响。

以算子记为 `E^k = S + T(E^(k-1))`。这会产生 `S + TS + …` 的逐阶贡献；**不是** `E^k = E^(k-1) + S + T(E^(k-1))`，后者会反复累加已有能量。基础来自光传输的递归形式；将其离散到 D05 grid 是有偏近似，不能宣称等价于收敛路径追踪。[P01]、[N01]

反弹口径必须说清：首轮接收“表面被 direct 照亮后向探针返回”的 radiance，已经包含供接收表面使用的一级间接贡献；后续轮再传播一个表面反射阶。环境 miss 是边界输入，不是“反弹次数”。增加 cube 分辨率或 GGX 滤波 samples 不增加反弹阶。

**满足原禁令的条件**：实际把上一整轮 E 用于下一轮表面着色，并以被遮住 direct 的第二房间/拐角验证新增的颜色传递；一个无反馈六面 capture 无论重拍多少次都不满足。它仍可能因缓存泄漏而“错误地变亮”，所以变亮本身不证明运输正确。禁令与验收来源：`docs/plans/batch-r3-indirect-lighting-spec.md:346`。

#### 与当前渲染器相接时，真正多出来的工作

- 已有 `HdrCubeCapture` 是真实 Forward、tonemap 前 RGBA16F 读回；`NextView()` 一次返回一个面。其 `TakeCubes()` 只给颜色，没有距离、front/back hit、几何法线或材质身份。`engine/rendering/render_runtime/hdr_cube_capture.h:19–46`；`hdr_cube_capture.cpp:58–84,101–130`。
- 多反弹需要在 capture 中绑定上一轮 diffuse atlas。当前共享 query 的 diffuse 仍仅取 global irradiance，局部体积只替换 specular。`shaders/common/indirect_lighting.inc:17–60`。
- 需要 radial distance 与正反面信息：可从专门的线性距离/朝向颜色输出取得，或重建深度再补朝向；**仅有现有深度附件不等于已有可读回的距离矩**。当前 GraphicsPipeline 只有单颜色附件，公共通用 readback 也只承诺单 mip/layer 2D color。不能默认有 MRT 或深度 readback。`engine/rendering/rhi/rhi_pipeline.h:103–113`；`rhi_command_list.h:506–511`。
- 低分辨率 capture 会丢窄门缝、细小 emissive、MASK 细节；增加像素数只能减少采集误差，不能修复最终低密度 probe 插值误差。此为离散采样推论；不是已在 Duct 测出的瑕疵。
- GI cube 内不能直接叠原来的 global diffuse。环境应作为被几何遮挡的运输边界进入；否则室内“天空穿墙”会被烘进结果。HDRI sun/analytic sun 的能量归属仍受 D10 约束。`docs/plans/batch-r3-indirect-lighting-spec.md:782,799–801`。

#### 反弹次数、渐进与 D12

- 固定质量下，B 轮约需 `6 × N × B` 次场景面捕获，加每轮卷积/atlas 上传。未改变几何时，距离数据不必随光照反弹重复计算；重定位改变位置后则必须重算。前者为算法工作量，后者是几何依赖推论。
- **采样质量与运输深度是两个轴**：32²→64² 或增加 jitter samples 是细化；1→3→更多轮是增加运输阶。相同输入下不能把“16→64→256 GGX samples”的现有反射档位直接叫作 GI 收敛。当前反射只拍一次 cubes，后续重做预滤波：`editor-app/app/product/editor_lighting_bake.cpp:288–301,542–554`。
- D12 可以采用“每档完成全部 probe、该档规定的全部反馈轮和距离数据后发布”，或“每完整运输轮作为有明确质量身份的预览”。两种都不能发布半张 atlas，且都需要用户决定质量口径；本文不定 UI 文案。
- GI 后才能拍反射。若每个低质量 GI 快照后都重拍反射，首次预览更一致但重复 capture 成本更高；若只在 GI 最终档拍反射，中间需区分旧反射所依赖的 GI。**GI-first 的顺序已定，这个预览粒度尚未定。** D12 的 complete snapshot/取消语义见 `docs/plans/batch-r3-indirect-lighting-spec.md:455–472`。

### 2.2 选项 B：Embree CPU 路径追踪

**额外好处**：在探针处发路径，沿真实三角形继续反弹，不必每一跳查询粗 probe grid；因此最终仍有 probe 插值误差，但不会把每次反弹都量化到同一网格。原始几何 hit distance、法线/正反面也可用于距离矩、分类和重定位。路径的 direct next-event estimation、BSDF/环境重要性采样可帮助窄门洞/小光源收敛；不是“装上 Embree 就自动具备”。依据：[P01]；Frostbite Flux 确实采用 CPU path tracer、NEE、Embree BVH/traversal：[F01] pp.4–5。

**实际代价**：

- Embree 是求交内核，不负责 Duct 的 PBR/MASK/纹理采样、灯与 HDRI、反弹、距离矩卷积、降噪、资产或编辑器发布。[B01]、[B02]。MASK 可利用 intersection filter 拒绝 alpha hit，但仍需 Duct 实现相同 UV/alpha cutoff 语义。[B03]
- 需要 CPU 材质求值与 GPU 对照，尤其纹理色空间、normal/几何法线、double-sided、emissive、环境能量；否则可以获得“精确求交、错误着色”的结果。现有 CPU mesh/材质资源可读不代表已有这一整条路径，见 §6。
- 需要 BVH 构建/实例更新、CPU RAM、任务预算与取消边界；增加样本和反弹增加成本，RR/提前终止使耗时不严格按最大反弹数线性增长。[P01]
- 本地固定 port 是 Embree **4.4.0**，默认 features 包含 TBB；不是最小依赖配置。`extern/vcpkg/ports/embree/vcpkg.json:1–31,71–78`；`vcpkg.json:4`。官方网页当前列 4.4.1，不构成升级批准。[B01]
- 许可为 Apache-2.0；Windows/Linux x86 支持有官方说明。最小 CPU-only DLL/so、符号/依赖与峰值构建空间**未实测**。原 §7.3 的完整 SDK 压缩包大小不能冒充集成增量；本轮不下载/安装来制造这组数字。`docs/plans/batch-r3-indirect-lighting-spec.md:851–862`；[B01]
- 不要求 Duct 先有 R4 compute 或 GPU RT；最终 GPU 仍消费相同 E/距离 atlas。反过来，未来 R7 GPU DDGI 的 AS/shader/compute 也不会因已有 CPU Embree 而自动获得。[N01]、§6。

**算法倾向（非裁定）**：如果 B03 的依赖与资源成本可接受，B 更适合作为离线质量基准及后续共用 baker，理由是运输精度不在每跳受探针间距约束。代价是材质/光照的 CPU 一致性实现和依赖部署。A 是有效的无新库候选，优势是复用真实材质着色；但必须接受并验证空间反馈偏差、逐面开销以及额外几何数据通路。两者的本机吞吐均未测，**不按下面假设的分钟数判定胜负**。

### 2.3 Sponza 数量与 atlas 显存估算

**模型尺寸是本轮从现有文件计算的；体积布局/格式是显式估算假设，不是新增裁定。**

来源为本仓固定的 Khronos Sponza：`tests/data/gltf_samples_manifest.json:1–3,279–564`，上游 commit `8ea0867004bd62e22abc5a80fc827f5e734a3833`，不是 Intel 新 Sponza。读取本地已有 glTF 的 103 个 primitive POSITION accessor min/max，再应用唯一 mesh node 的 scale `0.00800000038`；无下载。节点见本地 `build/debug-msvc-ninja-gpu/test_data/gltf_samples/Models/Sponza/glTF/Sponza.gltf:8555–8563`；公开原文件见 [A01]。

计算的世界 AABB：

- min = `(-15.367568, -1.011540, -9.462457)` m；max = `(14.399265, 11.435466, 8.843409)` m。
- 尺寸约 **29.766833 × 12.447006 × 18.305866 m**（X/Y/Z）。依据是 accessor 包围盒，不是逐顶点重新求最紧盒；作者实例另有缩放时必须重算。
- 假设覆盖整个 AABB、包含两端，`Ni = ceil(Li/s)+1`，不剔除内部/空中点。末端可能比 AABB 多不到一个间距；不是已创建的作者体积。额外外墙 padding、多个重叠体积均未计入。

| 间距（估算） | Nx × Ny × Nz | 探针数 N | 与 1 m 相比 |
|---|---:|---:|---:|
| 1 m | 31 × 14 × 20 | **8,680** | 1 |
| 2 m | 16 × 8 × 11 | **1,408** | 16.22%；有限尺寸/边界使它不是精确 1/8 |

容量示例假设：E 内区 6²、单边 1 texel border，共 8²，RGBA16F 8 B/texel；距离内区 14²，同样 border 后 16²，RG16F 4 B/texel；无 mip；每点另假设 16 B 偏移/有效性 metadata。**这些尺寸和 16 B 都是容量演算选值，待小 fixture/格式裁定**，不是套用 RTXGI gamma/ABI。D05 仍要求线性 E、距离单位/归一化可解码；FP32 距离会再增容。

每有效槽纹理字节为 `8²×8 + 16²×4 = 1,536 B`。按近方形槽阵列 `C=ceil(sqrt(N)), R=ceil(N/C)`，空槽也分配：

| 间距 | 槽阵列 | E atlas 像素 | 距离 atlas 像素 | 两 atlas（估算） | 含 metadata 的一个快照 | 三份完整快照情景 |
|---|---:|---:|---:|---:|---:|---:|
| 1 m | 94×93 | 752×744 | 1504×1488 | 12.806 MiB | **12.938 MiB** | **38.814 MiB** |
| 2 m | 38×38 | 304×304 | 608×608 | 2.115 MiB | **2.137 MiB** | **6.410 MiB** |

三份指“当前可见 + 后台下一轮/档 + 尚在 GPU 退休中的旧快照”的容量情景，不规定实现必须固定三缓冲，也不保证三份是无条件上限。未含 allocator 对齐、场景纹理/几何、capture/depth/readback、baker 累计量；CPU atlas 副本另算。这些是**算术估算，不是 VRAM 测量**。格式在 RHI 已有枚举：`engine/rendering/rhi/rhi_types.h:22–23`。

一个容易漏掉的 RAM 问题：当前 capture 最终保存所有面为 `float4`，不是只保留压缩 atlas。若照搬为所有 probe 保存 64² cube，颜色单项为 `N×6×64²×16 B`：1 m **3.179 GiB**，2 m **0.516 GiB**；32²为其 1/4，128²为其 4 倍，另有读回/中间副本。依据：`engine/rendering/render_assets/environment/cube_radiance.h:13–16`；`hdr_cube_capture.cpp:50–53,214–230`。这是当前容器形状推算的风险，不能用 12.9 MiB atlas 数字掩盖。按面/探针转换后丢弃原 cube 可以改变这个峰值，但该能力尚未实现，也不在本轮偷偷改。

### 2.4 烘焙耗时量级：工作量确定，吞吐未测

**所有下列时间都是情景估算；毫秒/面与 CPU 吞吐是假设，标为“无来源估计”，不作为性能承诺。** 本轮未运行两种 GI baker，不能把反射 bake、空场景或 Embree 论文的裸 ray/s 当本机 Sponza 全材质吞吐。

#### A：光栅迭代

设 `B=3`、`cube=64²`，共 `6NB` 面；时间表达式为：

`T = 冻结/准备 + Σ(每面调度+draw+readback) + 每轮E/距离处理与上传 + 发布/退休等待`。

| 间距 | 3 轮总面数 | 64² 总面像素 | 有效 2–20 ms/面的纯 capture 情景（无来源估计） | 若每渲染帧最多推进一面、维持 60 帧/s 的调度下界 |
|---|---:|---:|---:|---:|
| 1 m | 156,240 | 639,959,040 | **5.21–52.08 min** | **43.40 min** |
| 2 m | 25,344 | 103,809,024 | **0.845–8.448 min** | **7.04 min** |

后两列是**不同调度假设，不能相加或把较小者当现状**。60 Hz 列的 16.667 ms/面来自“一面/帧”的假设，不是 GPU 实测。当前 API 只提供一个 `NextView`，若不改变其调用调度就不能承诺数千 probe 秒级预览。更多反弹近似线性增加面数；32²、64²、128²面像素数比为 **1∶4∶16**，但几何遍历、draw 提交与读回同步不随像素同比例缩小。

已有实测只可作警示：R3a Debug 必需验证配置下 128²反射首个完整预览，Vulkan 2.078–3.381 s，D3D12 7.238–11.288 s；其中包含 capture/过滤/上传，D3D12 含 GPU-based validation。它不是每探针 GI 吞吐，也不是 Release 预计时间。来源：`docs/plans/batch-r3-indirect-lighting-spec.md:733–749`。

#### B：CPU 路径追踪

设每 probe 1,024 条初始方向路径、平均 3 个表面着色点，每点另做 1 次光源遮挡查询；示例 query 数 `Q=N×1024×(1+3×(1+1))`。这是计费模型，不规定最终样本/反弹数；alpha filter、多灯、环境采样会改变 Q。

| 间距 | 示例求交/遮挡查询数 | 假设有效全流程吞吐 0.1–1 M queries/s 的运输时间（无来源估计） |
|---|---:|---:|
| 1 m | 62,218,240 | **1.04–10.37 min** |
| 2 m | 10,092,544 | **10.09–100.93 s** |

吞吐假设必须包含 hit 后材质/纹理/光照求值，不能只测 Embree traversal。未计 BVH 构建、卷积、快照上传；未知机器可能慢于或快于区间。与 A 的 64²×6 采样数/空间反馈误差也不等价，不能据表断言 B 快多少。路径反弹与样本的一般关系来自 [P01]，此处机器速率**没有外部来源或实测**。

计算输入、完整精度结果保留于 `build/verification/r3-indirect-lighting/r3b-research/estimates.json`；无大资料副本。屏幕 1080p/1440p/4K 不直接决定离线探针 N；运行时像素查询成本另受可见面积/重叠/采样次数影响。R3 新增总预算仍是 1/1.5/3 ms，不能把它重新全部分给 R3b：`docs/plans/batch-r3-indirect-lighting-spec.md:783`。

## 3. 质量问题与手段

表内“代价”包含推论，均未宣称已在 Duct 实测。不能因烘焙离线就省略运行时可见性。

| 问题 | 有来源的常见做法 | 代价 / 对 D05 的边界 |
|---|---|---|
| 墙后亮/暗串色 | 方向距离的均值 μ、二阶矩 m2，`σ²=max(m2−μ²,0)`；查询距离 t>μ 时用 `σ²/(σ²+(t−μ)²)` 衰减，再结合方向/三线性权重。[N03] | 统计可见性不是确定性遮挡；高方差可能漏，压权过强会过暗。需要更多方向 texel/更好的几何采集，增加内存/采样；不把 Chebyshev 上界称成真实可见概率 |
| 自遮挡、表面条纹 | 法线偏移与沿视线偏移；NVIDIA 的 surface bias 是世界位置偏移，Unity APV 也暴露两者。[N03]、[U07] | 偏移太大会跨薄墙、离开接触区，随视角产生差异；不是 R2 shadow depth/normal bias 的同一参数。几何法线用于可见性，不能直接用 normal map 扰动去搬查询位置；[N01] |
| 探针在实体内部 | RTXGI 依据背面命中比例移动 capture 点，最大移动限制在网格单元内；残余内部点 classification 为 inactive。Unity Virtual Offset/Dilation 是另一做法。[N02]、[U06] | 需要正反面/距离，不是检查 mesh AABB 包含就够。偏移后 baker/consumer 必须用同一实际位置。Duct 已定无邻居黑色，不能照抄邻居 Dilation 后掩盖整个空洞；D04 |
| 有效黑色 vs 无效 | 显式 validity/classification 与 E 分开；只有不参与的点被剔除，E=0 且有效的点仍正常插值。[N03]；D04 | 增加状态/诊断数据，但不能用 `luminance==0`、黑球或高 brightness 猜是否 bake 失败 |
| 薄墙/零厚度面 | RTXGI 明确警告零厚度墙；Unity/UE 文档都列加厚墙或增加密度。[N02]、[U07]、[E01] | 增密增加 bake/内存；修改模型有内容成本。不能偷偷加厚 Sponza 或把内容限制说成已修算法；单面/双面、MASK 的运输语义需明确 |
| 门洞、狭窄亮区 | 在明暗变化处提高采样密度；高质量采集/路径重要性采样减少漏掉光源的机会。Unity Group 文档建议变化处加点；路径采样见 [U01]、[P01] | 更密 grid 不能消除角分辨率不足；A 的低分辨率 cube 和 B 的低 samples 都可能漏小孔。距离图过滤可把门洞与墙混成高方差 |
| 室内外过渡 | 保持体积覆盖/邻点有效性，边缘按显式权重和其他来源组合；Unity Rendering Layers 可约束跨房间采样，DDGI 提供 volume blend 权重。[U06]、[N01] | 房间 mask/多体积策略会扩作者数据和采样合同；不是现有 B02 的反射优先级自动适用于 diffuse。体积内有效黑色必须阻止 global 穿入；体积外才走既定 fallback |
| 动态接收物体 | UE VLM 逐像素插值；Godot probes 给动态物体间接光；baked grid 可对移动物体位置/法线查询。[E01]、[G01] | “动态接收”不等于“动态物体参与遮挡/反弹”。门移动、角色遮挡、动态 emissive 不会被静态 bake 自动更新；实时部分留给明确的 R7 范围 |
| 多次反弹能量发散 | 正确的 `S+T(previous)`，材料能量约束与采样；Godot 明确警告过大 Bounce Feedback 会迅速过亮。[P01]、[G04] | 不以手动把 Energy 调暗掩盖重复相加。A 的插值近似可能引入额外增益；B 也需要正确 throughput 与采样权重 |
| 与局部反射的能量衔接 | GI 的 E 只进入 diffuse BRDF；反射保存已有 GI 场景的 outgoing radiance，再用于 specular。已有 query 分 E/specular，反射 capture 排除全部局部反射防递归。`shaders/common/indirect_lighting.inc:1–60`；`editor_lighting_bake_inputs.cpp:109–112` | “先 GI 后反射”不代表镜面与漫反射重复相加；反射不得回馈 GI。快照必须记录/区分反射使用的 GI 代次，否则几何没改也可能已经过期 |
| AO 重复遮蔽 | 方向距离 visibility 负责邻点贡献有效性，不自动变成另一个乘整帧的 AO。现有 AO 只乘 indirect；D15 同尺度第二 AO 取 min，而不是串乘。`shaders/common/indirect_lighting.inc:63–78`；R3 规格 D15 | GI 已包含的几何遮挡与材质 AO 尺度可能重叠，最终组合仍需图像对照；不能给 direct/emissive 再乘一次，亦不能未经裁定取消材质 AO |

注意两个外部实现细节不能直接复制为 Duct 合同：RTXGI 为非零贡献设置权重下限，并使用非线性 irradiance 编码/解码；Duct 已定保守空洞与线性 E。只移植 Chebyshev 几行而忽略权重/编码/单位，会得到不同结果。[N02]、[N03]；`docs/plans/batch-r3-indirect-lighting-spec.md:320–326`。

## 4. 编辑器交互调研（各引擎实际做法）

本节只记录查到的交互；没有操作这些编辑器，也不从一张截图推断自动失效、取消或性能承诺。文档链接本身含截图时直接指向原页，不下载图片进仓库。

### 4.1 Unity Light Probe Group

- **创建/调整**：在 GameObject 上加 Light Probe Group，进入组编辑工具；新组初始 8 点立方体，可选单点/多点移动、复制。点不是独立 GameObject，不是“Transform scale 决定固定间距盒子”的产品。文档提供黄色球和疏密布点截图。[U01]
- **密度/展示**：点距由作者布置，光照变化处密、变化小处稀；SH 数据大小见 §1。动态物体用四面体空间插值，不具备 DDGI 距离图含义。[U01]、[U02]
- **问题提示/大场景**：文档说明不要放多余点；本轮未核实 Group 专门的无效探针颜色、漏光告警或球绘制预算，因此不写这些能力已存在。
- **烘焙/自动**：Progressive lightmapper 生成 Light Probes。[U10]。**Unity 6 已删除 Lighting 窗口的 Auto Generate**，改用 Generate Lighting/Bake API；旧版教程的自动烘焙不能当 Unity 6 事实。[U11]。渐进更新/ETA 的 2021.1 文档作为历史工作流参考，不能外推为当前 APV 完整快照保证。[U12]
- **图示来源**：[官方组编辑/布点页][U01]，不是本轮实机截图。

### 4.2 Unity 6 URP Adaptive Probe Volumes

- **创建/范围**：GameObject → Light → Adaptive Probe Volume。Global 覆盖 Baking Set 合格 renderer，Scene 覆盖当前场景，Local 暴露 Size；最小/最大间距由 Baking Set 管理，可局部 override。[U03]、[U04]、[U05]。Inspector 页明确 Size，但本轮未进一步核实“Transform scale 与 Size 连乘”的精确规则，不能拿它替 Duct 决定。
- **密度/球**：Rendering Debugger → Probe Volume 可显示 probe 存储光照、bricks/cells、选择表面后的邻 probe 权重；SH/SHL0/validity 等调试方式及 Virtual Offset 调试见 Debugger reference。[U08]、[U09]。
- **无效/漏光**：Virtual Offset 尝试移出几何，Dilation 用有效邻居补残余无效点；Probe Adjustment Volume 可标无效，Rendering Layers 可隔离来源。它是实际作者补救工具，不是一个“图变亮即有效”的判定。[U06]、[U07]
- **开关/大场景成本**：Debugger 有绘制距离和 live subdivision 的 cells/frame、更新频率；更高更新量可能使 Editor 变慢。URP Asset 有 Memory Budget/Streaming/Estimated GPU Memory Cost。[U09]、[U13]。这是限制/观测手段，未核实每万球的 GPU 毫秒数。
- **烘焙状态**：Lighting → APV，可 Generate Lighting 或单独 Bake Probe Volumes；Baking Set 的 Status 一栏指场景是否加载，不是 Duct 的 Current/Stale。不要照名复制状态含义。[U03]、[U05]。Unity 6 Auto Generate 的移除同上；APV 自动重算布局不等于自动完成 GI bake。[U11]
- **截图链接**：[probe/bricks/cells/采样权重图][U08]、[Virtual Offset/Dilation 对照图][U06]。

### 4.3 Unreal Volumetric Lightmap；Lumen 仅对比

- **创建/范围**：VLM 由 Lightmass Importance Volume 引导，不是每点 Actor；World Settings 的 Detail Cell Size 与 Maximum Brick Memory 控制密度/容量。Density Volume 从 Place Actors 添加，提供局部密度控制，文档限定凸形状。[E01]
- **球与开关**：Show → Visualize → Volumetric Lightmap；显示采样球及靠近静态几何的高密度分布。原页有范围、bricks、球和动态角色对照图。[E01]。未核实一个统一的“无效点红球”交互。
- **漏光反馈**：官方 troubleshooting 说明墙后角色漏光可降 cell size 或加厚墙；内存上限过低会裁掉细 bricks。它没有承诺把所有被裁点逐个弹窗提示。[E01]
- **构建/预览**：VLM 在 lighting build 产生；新建/移动静态物体可暂用已有 VLM 预览，直到重建。[E01]。GPU Lightmass 的 Full Bake/Bake What You See 有交互预览/进度条；**VLM 即使在 Bake What You See 下也始终完整生成**，不是只烘视野内的 probe。Workload Factor 过高可能让 Editor 无响应。[E02]
- **边界**：GPULM 的瓦片进度和 Irradiance Cache 调试不是 VLM 每球的完成状态。Lumen 是动态系统，有软件/硬件追踪依赖和独立调试；没有把其“无需 bake”当作本项目 Auto Bake 语义。[E02]、[E03]
- **截图链接**：[VLM 可视化与参数][E01]、[GPU Lightmass 面板与进度][E02]。

### 4.4 Godot 4 LightmapGI 的 probes

- **创建/范围**：LightmapGI 随参与烘焙的场景节点工作；Gen Probes → Subdiv 自动生成，也可加 LightmapProbe Node3D 手动点。自动点不是可逐点修改的 Scene tree 节点。这里没有文档化的独立 probe box/固定米制 spacing 控件。[G01]、[G02]、[G07]
- **球/开关**：烘焙后白球表现动态物体所收间接光；不进入运行游戏；3D View → Gizmos → LightmapGI 可隐藏。不是每球采样镜面 cubemap。[G01]
- **失效/进度**：选 LightmapGI 后顶部 Bake Lightmaps；添加/修改手动点后必须重烘才有效。提高 subdivision 增精度也增 bake 时间/文件量。[G01]、[G02]。未核实整套自动重排队、取消后保留何种半成品或每点无效诊断的产品保证。
- **存储/大场景**：文档建议独立 `.lmbake`，避免把动态 capture 数据 Base64 塞进 `.tscn`；并说明最多同时渲染 8 个 LightmapGI 的限制。此数字不作为 Duct 的容量建议。[G01]
- **截图链接**：[顶部 Bake 与动态球说明][G01]。

### 4.5 Godot 4 VoxelGI

- **创建/调整**：创建 VoxelGI Node，Transform 移动中心，红色手柄或 Inspector 调 Extents，Subdiv 控密度；Extents 以节点原点为中心。不是拖动每个 probe 球。[G03]
- **烘焙/动态**：选中后顶部 Bake；静态 mesh 改动后要重烘，动态 mesh 可实时贡献但更贵。其 bake 主要固定体素场景表示，不能当作所有间接能量永久静态。[G03]
- **问题提示**：Inspector 的 Bias/Normal Bias、Interior、Two Bounces 是实际调节；官方说明 Normal Bias 太大增加漏光/变平。[G03]。公开页未证实无效 probe 球 UI；体素 GI 的诊断 buffer 由 RenderingServer 提供。[G05]
- **性能边界**：Forward+ only，细分增加运行/bake/存储成本；没有找到本场景等价的每分辨率耗时，不给虚构数字。[G03]
- **截图链接**：[官方 VoxelGI 设置/对比页][G03]。

### 4.6 Godot 4 SDFGI

- **创建/密度**：WorldEnvironment → Environment → SDFGI → Enabled；跟随相机，**不设置作者盒 extents**。Cascades/Min Cell Size/Y Scale 等决定覆盖与密度。[G04]
- **可视化/诊断**：有 SDFGI cascade/probe debug draw；编辑器点 probe 可显示遮挡点，白色无遮挡、红色完全遮挡，中间值可见。[G05]。这是 occlusion 信息，不是“红 probe 无效”的同义颜色。
- **失效/更新**：没有一次性 Bake 完成进度；静态几何改动后文档说明需移远再返回或重开 SDFGI 才重新生成。支持动态灯但不支持动态遮挡体；不能描述为任意修改即时正确。[G04]
- **大场景/质量**：增加 cascades、减小 cell、Use Occlusion 都有成本；偏移/feedback 影响条纹与漏光。运行更新与离线 D12 不同，不能照搬状态机。[G04]
- **资料链接**：[参数与对比图][G04]、[可点击 probe 的遮挡调试说明][G05]。

### 4.7 RTXGI DDGI 的 UE4 插件

- **版本边界**：这里核对的是仓库 `ue4-plugin/4.27/RTXGI` 文档的 RTXGI 1.1 系工作流，不是 UE5 默认功能；该插件的 Vulkan 静态模式限制不等于 DDGI SDK 不支持 Vulkan。[N04]、[N01]
- **创建/调整**：Volumes 中放 `RTXGI DDGI Volume` Actor，用 UE Transform 平移/旋转/缩放拟合；Probe Counts 控各轴点数，网格密度由数量/体积形成。本文不从中推出 Duct 可以旋转其已定的轴对齐网格。[N04]；数量字段另见 [N06] 的 `ProbeCounts`。
- **球/内容**：组件 Visualize Probes 控制本体积球显示（[N06]）；项目设置可统一关闭、切 irradiance/Hit Distance/Squared Hit Distance，Debug Probe Radius 是世界单位。[N04]。材质颜色、hit 距离、有效状态不是同一模式。
- **无效/漏光诊断**：ProbesTextureVis 的 miss/hit/backface 分别蓝/绿/红，可查几何是否参与 RT；SDK relocation/classification 资料有内部点移动和 inactive 红轮廓对照。不能据此声称插件已经有每个 relocation 失败的可点击列表。[N04]、[N02]
- **更新/成本**：放入后时间累计；一帧按加权 round-robin 更新一个 volume，Probe Update Ray Budget 限制更新量。[N04]。Runtime Static 只在编辑器更新、运行时保留已存结果，见 [N06]。文档不是离线 Bake ETA/取消事务；未核实它有 D12 的完整快照保证。
- **截图链接**：[Actor/Transform/参数/球图集][N04]；[SDK relocation/classification 对照图][N02]。球全部显示的本机性能未测。

### 4.8 Frostbite 公开资料

- [F01] 说明 Flux 与艺术工作流、CPU/交互 GPU baker；[F02] 展示 probe/surfel debug 和八面体可见性改进。
- **未核实**：最终产品的体积创建菜单、Transform/独立尺寸、间距 Inspector、每球拾取、invalid 状态、Auto Bake/Cancel、进度条具体操作。公开算法演讲不足以写出这些 UI 行为。
- 因而这里只将其作为算法与数据规模的公开参照，不编出一个“寒霜编辑器标准 UI”。原演讲 PDF 直接链接于 [F01]/[F02]，未保存到仓库。

## 5. 与已定 B01 的冲突 / 需扩展清单

以下是**已批准方向与当前反射专用实现之间的差额**，不是本轮定稿的控件清单。已有菜单/外壳/状态栏不重做；球的形状、颜色、半径、密度显示和开关名称都不在本报告自行定稿。

| 对象 | 当前事实 / 位置 | 加入 GI 后的冲突或待定语义 |
|---|---|---|
| 唯一 Bake | Scene → Lighting 已有 Bake / Cancel Bake / Auto Bake / Clear Baked；`editor-app/app/product/composition/editor_command_menus.cpp:229–234` | 保留单套；需要覆盖“只有 GI volume、没有反射 probe”的场景。当前 BakeAvailability 只检查 ReflectionProbe，会错误禁用未来 GI-only 请求；`editor_domain_session.cpp:1005–1013` |
| 顺序 | 当前 LightingBake 直接 capture 反射 → GGX filter → upload；`editor_lighting_bake.cpp:216–228,288–301` | 用户已定 GI → reflection；每个 GI 预览后是否都拍反射、取消时保留哪一组一致结果尚待裁定，不建立反向 GI←reflection 依赖 |
| 活动与有效性 | Phase 与 NotBaked/Current/Stale 已分开；`editor_lighting_bake.h:18–28,54–65` | 需能判断正在 GI 运输、反射捕获还是发布，不能拿现有 samples 数当反弹/点数。怎么投影到同一个状态栏需另审，不能擅自加第二条状态 |
| 进度 N/M | 当前自动文案/ProbeState 是反射探针和 samples；`docs/reference/editor-ui/scene-tool-panels.md:214–221` | GI 有体积数、点数、轮数、样本四种量；统一 Bake 的分母如何跨 GI 与反射加权未定。不能把同一条 N/M 中途换单位 |
| Auto Bake | 默认开；作者修改/Undo/Redo/相关热重载失效，手势结束排队，开场景不自动烘，Play 不取消；`scene-tool-panels.md:196–204,223` | 行为基线保留；GI 修改必须使依赖它的反射结果 stale，但反射输出不反向触发 GI。现有 SourceRevision 责任可复用，不复制队列 |
| Clear Baked / Undo | 当前只清 ReflectionProbe.reflection 引用及预览，不删文件；`editor_domain_session.cpp:1016–1024`；`scene-tool-panels.md:208–213` | “清全部照明”加入 GI 后应覆盖哪些结果/关联，需要补合同；不能只清反射却告诉用户 GI 也清了 |
| Show | 每 viewport 的 Reflection Probes 默认开，Icons 不控制它；隐藏时不能视口拾取，Hierarchy 仍可；`scene-tool-panels.md:161–166` | 要区分作者体积、数千个数据点与现有反射球的可见性/拾取责任；新增什么开关/是否共享由用户定，不照搬外部所有 debugger |
| 预览球的含义 | 当前每个反射球半径 0.25 m，直接采自身 cube LOD0，写 HDR/depth；无数据是已批准金属球；`scene-tool-panels.md:161–173` | irradiance 球表达 E 的方向分布，不是镜面 cube；有效黑色、内部无效点和 NotBaked 不能共用“看起来黑”的判据。原金属占位球不能自动扩作 GI 无效状态设计 |
| 创建/编辑盒 | 反射盒边长取 LocalToWorld 列长、固定世界轴，含 capture offset；`scene-tool-panels.md:146–155` | D05 只定 GI 轴对齐网格，未定 Transform scale vs 独立 Size、spacing 与 count 谁是作者输入；不能拿反射 captureOffset 直接当每点 relocation |
| 大场景诊断 | 原预览球性能目标是反射球 ≤0.5 ms；`scene-tool-panels.md:190–195` | 数千 probe 的球/连线成本和屏幕杂乱度不同。是否选择体积才显示、范围/数量限制、是否可选单点，均需决定；原目标不是 8,680 球已验收证据 |
| Profiler / Play | 原 Profiler 可显示不可拾取反射球，Play 隐藏编辑标记并消费已发布资源；`scene-tool-panels.md:190–193,223` | GI 调试点在这些表面是否可见尚未定。保持 Editor/Play 资源隔离，不能把作者中间预览自动传给 Play |
| 诊断模式 | 现有 Normal/off/only/AO-only；producer 诊断等真实功能加入；`docs/plans/batch-r3-indirect-lighting-spec.md:838–845` | 当前 indirect-only 同时含 diffuse/specular，不能独自定位无效邻点/来源。额外有效性、距离、权重视图是否加入/入口如何呈现留用户裁定 |

## 6. 缺失前置：按当前源码区分，不把 R4 全部列成 R3b 前置

### 6.1 已有能力与实际缺口

| 能力 | 本轮核对的源码事实 | 对 R3b 的影响 |
|---|---|---|
| 作者冻结/资源租约 | FrozenLightingScene clone 作者 world，持有 mesh/material/texture/environment 精确资源，移除局部反射参与捕获；`editor_lighting_bake_inputs.h:20–58`、`.cpp:72–151` | 所有权机制可复用；现在枚举的是 ReflectionProbe，不是现成 irradiance volume 或 CPU hit 场景 |
| 排队/取消/发布 | LightingBake 有 phase/validity、整预览、frame token 退休、WriteSession 发布；`editor_lighting_bake.h:18–120`；`.cpp:422–447,564–590,593–614` | 不缺第二个协调器；缺 GI 任务/数据与 GI-first 依赖接入。当前 Preview 类型仍为 RenderReflectionProbe vector，不能当通用 GI 快照 |
| 真正 HDR cube capture | 已有 pre-tonemap capture/readback，保留错误与资源退休；`hdr_cube_capture.h:19–49`；`.cpp:101–130,207–230` | A 可复用渲染边界，不必重新造截图器；但距离/朝向输出、迭代输入、内存峰值/批量调度未具备 |
| CPU 几何基础 | MeshResource 有 vertices/indices/submesh/bounds；`engine/resource/resource_types/mesh_resource.h:258–279`。math 有 ray-triangle；`engine/core/math/intersections.h:172–198` | 不是“没有任何 CPU 几何”。但没有由这些 API 构成的完整 baker 场景求交/材质运输消费链 |
| BVH | `engine/core/math/bvh.h:137–184` 的 IntersectRayBVH 叶子测试的是 primitive **AABB**，返回 id/t；不是叶子真实 triangle/MASK hit | 不可把此函数当已具生产三角形求交加速器；用它实现自有求交也有工作量，Embree 才是另一个候选，二者均未获本轮实现授权 |
| CPU 光照/纹理求值 | 冻结会租约 Material/Texture 资源（`editor_lighting_bake_inputs.cpp:53–60`），当前后台工作是 PrefilterReflectionFace（`editor_lighting_bake.cpp:248–270`） | B 缺与 Forward 一致的 hit shader、alpha/材质/环境运输和采样；不是加库即可解决。A 则主要复用 GPU 材质，但须处理 GI 输入/采集语义 |
| 八面体工具 | `engine/core/math/packing.h:92–118` 已有方向 encode/decode；cube 有统一 face 方向（`cube_radiance.h:19–28`） | 不是“缺八面体编码”。缺 E/方向距离矩的生成、atlas 索引和 seam border/过滤、匹配 GLSL/HLSL consumer 的共同合同/验证 |
| CPU 卷积/像素资源 | 环境资源已有 irradiance blob，反射有 GGX 预滤波；`engine/resource/resource_types/environment_resource.h:14–42`；`cube_prefilter.cpp:117–163` | 已有环境 irradiance 数据不等于已有局部 probe 运输/距离矩卷积；GGX 卷积不能代替 E 的余弦积分 |
| 纹理格式/2D atlas | RGBA16F、RG16F 枚举和 color copy 已有；`rhi_types.h:22–23`、`rhi_copy.h:23–27,66–70` | 离线 CPU 产 atlas + graphics 采样无须先加 storage/compute；数值范围和双后端所用格式能力仍须按真实 consumer 验证 |
| **texture array** | TextureDesc 已有 arrayLayers；Vulkan 创建 2D_ARRAY view，D3D12 创建 TEXTURE2DARRAY SRV；`rhi_resource_desc.h:429–437`、`vulkan/vk_texture.cpp:109–119`、`d3d12/d3d12_device_binding.cpp:723–735` | **不能笼统声称数组纹理完全缺失。** 缺的是完整的选层附件/存储写入等用法合同；当前 attachment target 无 layer 选择字段（`engine/rendering/rhi/rhi_rendering.h:35–39`）。D05 仍用 2D atlas，数组扩展不是本批必需前置；不修改旧规格文字 |
| descriptor array | BindGroupLayoutEntry.count 与 BindGroupWrite.arrayElement 已有；`rhi_bind_group.h:40–44,63–71` | descriptor array ≠ texture array；也不等于支持非一致动态索引。R3a K=8 是反射候选槽，不自动成为 diffuse volume 上限 |
| storage/compute | BufferUsage::Storage/Compute stage 枚举存在，但 BindingType 只有 UBO/CombinedImageSampler；公共命令列表只有 graphics，没有 Dispatch/compute pipeline；D3D12 texture Storage 明确拒绝；`rhi_resource_desc.h:25`、`rhi_bind_group.h:13–22`、`rhi_command_list.h:514–552`、`d3d12_gpu_allocator.cpp:201–207` | **R4 未形成可用消费链**。CPU bake+atlas graphics 采样可以避开；搬 SDK GPU blend/relocation 或 GPU baker 才需要对应扩展，不能本轮假定已有 |
| GPU RT | RHI 有 AS 资源/能力声明；`rhi_device.h:70,316–322`；但没有 ray pipeline/TraceRays/AS shader binding 的本条消费链（同一 rhi_bind_group/command_list） | 分配 AS 资源不等于能跑 DDGI；RTXGI SDK 要求应用自己的 AS/trace/shading。[N01]。它是未来实时路线的缺口，不阻塞 CPU 离线 baker |
| grid/资源/查询 | 当前 RenderSceneData 包含 lighting/environment/reflectionProbes/reflectionPreview；`scene_renderer/render_scene_frame.h:60–66`。共享 query 的 E 只读 global；`shaders/common/indirect_lighting.inc:30–60` | 缺 GI volume 提取、距离/状态数据资源、residency、E 选择/coverage/空洞消费。不是“照明探针组件接 UI 就完成” |
| 绑定预算 | R3a 最坏局部反射 profile 56 DWORD/root，余8；`docs/plans/batch-r3-indirect-lighting-spec.md:820–830` | E/距离/状态至少增加资源/常量，必须核对实际布局及设备 profile；2D atlas 能降低每体积独立绑定需求，但不是容量无限 |
| T1 / 依赖准入 | 子批顺序明确 T1 后 R3b；Embree B03 未批准；`docs/plans/batch-r3-indirect-lighting-spec.md:346,773,796` | 本轮没有核实 T1 已验收，不把它写成已满足。A 若获选需修订“求交依赖”阻塞的适用范围，由用户另定 |

### 6.2 不需要预先引入的东西

在“CPU 生成 E/距离 atlas、Forward fragment 只读采样”的前提下，**RHI texture3D/完整 texture-array 附件、storage buffer、compute pipeline、硬件 RT、RTXGI SDK、降噪库都不是必然依赖**。这不等于这些功能已经实现，也不等于 Duct 已有完整 CPU baker。依据是 D05 的 2D atlas 与 R4 前置限制，以及上表当前 API：`docs/plans/batch-r3-indirect-lighting-spec.md:318–325,786`；`docs/plans/rendering-sample-scenes-plan.md:215–229`。

如果改选 GPU SDK 更新或 GPU path tracing，则公共资源/命令/shader/平台能力需另行批准；不能为了复用一个 relocation shader 悄悄把 R4/R7 变成本批基础设施。

## 7. 需要决定的事项

以下问题已由用户裁定，当前合同见 [R3b 实施规格](batch-r3b-irradiance-probes-spec.md) §1。表中原候选保留为调研记录，每行末尾指向生效裁定，不再作为待决定项。

| 编号 | 待决定问题与选项 | 决定会改变什么 |
|---|---|---|
| **R3b-Q01** | A：光栅反馈；B：批准明确版本/features 的 Embree CPU 路径；或要求先补两种候选的质量/吞吐证据再选。算法倾向及其代价见 §2.2 | B03 是否保留/改写、baker 消费链、质量误差和机器资源占用；本轮不安装来先斩后奏；[已裁定→spec §1.1](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q02** | 渐进按“固定运输深度、逐档提高采集质量”，或“完整运输轮也作为预览档”，或两者结合；最大反弹/误差终止条件未定 | 首次预览亮度、最终运输深度、成本，N/M 的物理单位；不能只拿当前 GGX samples 复用；[已裁定→spec §1.1](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q03** | 每个 GI 完整预览后再拍反射，或 GI 最终档后再拍反射；中间旧反射的有效性怎样报告 | 用户已定 GI-first 保留；差别是重复 capture 开销与中间快照一致性，不是是否另建入口；[已裁定→spec §1.1、§1.6](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q04** | 作者体积的尺寸由 Transform scale 还是独立 Size 驱动；spacing 是作者输入、counts 推导，还是相反；轴对齐/父级缩放如何表达 | 保持 D05 的世界规则网格，避免 Size/scale/count 三个真值源。本文不制定 Inspector 布局；[已裁定→spec §1.2](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q05** | 默认覆盖与密度：全模型 1 m、2 m，或按室内/过渡区分多个规则体积；多个 diffuse 体积的优先级/重叠权重 | 探针量/内存/门洞质量；不把反射 K=8/排序自动套给 diffuse；[已裁定→spec §1.2](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q06** | E/距离内区分辨率、FP16/FP32、Dmax、归一化精度和每请求 RAM/VRAM/工作预算 | §2.3 只是容量情景；关系到薄墙/长距离误差与机器可用性，不以“8,680 点不多”跳过峰值；[已裁定→spec §1.2](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q07** | relocation/classification 的作者可见程度：仅自动结果，或还允许局部显式失效/调整；失败点与“无邻居”诊断如何让用户定位 | D04 保守黑色不变；是否增加作者数据/交互及其维护成本。不能让用户只能从暗图猜失败；[已裁定→spec §1.3](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q08** | GI 点/体积可视化与 Show 的关系；显示哪些点/方向数据/有效状态，是否逐点拾取；大场景显示范围/数量控制 | 只扩展一套 B01，不沿用反射镜面球作为 irradiance；具体 SVG、球样式、开关名称需另审；[已裁定→spec §1.6](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q09** | 单状态栏怎样表达 GI/反射阶段与总进度；Clear Baked 对两类结果的作用范围；既有球状态如何扩展 | 防止 N/M 换单位、只清一种却声称清全部、已发布与中间结果混淆；不增加第二套菜单/状态栏；[已裁定→spec §1.6](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q10** | 静态 bake 的参与集合：动态物体只接收，哪些 mesh/light 贡献；double-sided、MASK、BLEND/透射、emissive 的运输范围 | CPU/GPU 一致性与薄墙/背面判定；R2 的“不投影”不是自动排除该材质的所有 GI 运输；[已裁定→spec §1.1、§1.3](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q11** | 诊断需要展示哪些真实来源/coverage/邻点权重/距离/无效状态；已有 indirect-only 是否足够首批人工诊断 | D13 只准有真实生产者才加来源诊断；本文只列诊断需求，不定新菜单/UI；[已裁定→spec §1.4、§1.6](batch-r3b-irradiance-probes-spec.md) |
| **R3b-Q12** | HDRI 与 analytic sun 的能量归属仍未量化；是否要求在运输候选对比中先提供重复计光证据 | 不重复投同一个太阳；不能用调低 GI 强度代替能源边界。D10 已要求避免重复，未批准本轮改环境；[已裁定→spec §1.1](batch-r3b-irradiance-probes-spec.md) |

## 8. 来源列表与核对范围

链接于 2026-10-21 查阅。Unity 以 6000.0/URP 文档为主；明确标出的历史文档只支撑历史工作流。Godot stable 文档会随版本更新，涉及具体 SH/四面体数据补用 **4.5** 源码；UE 官方当前页面为 5.8 文档，RTXGI 插件另限 UE4。PDF 只在线读取，未下载进仓库。

### Unity

- **U01**：[Place Light Probes with the Editor][U01]：组编辑、8 点初始布局、黄色球、变化处密布、L2/27 floats；含截图。
- **U02**：[LightProbes.needsRetetrahedralization][U02]：四面体空间划分与点集合变化。
- **U03**：[Use Adaptive Probe Volumes][U03]：创建、参与对象/灯、Generate Lighting/Bake Probe Volumes。
- **U04**：[APV Inspector reference][U04]：Global/Scene/Local、Size、间距 override。
- **U05**：[APV panel reference][U05]：Baking Set、Status=场景加载、min/max spacing。
- **U06**：[Light Probe validity][U06]：内部无效点、Virtual Offset、Dilation、Rendering Layers；含对照图。
- **U07**：[Troubleshooting light leaks][U07]：墙厚、normal/view bias、layer/adjustment 补救。
- **U08**：[Display Adaptive Probe Volumes][U08]：probe/bricks/cells/邻点权重与截图。
- **U09**：[Rendering Debugger reference][U09]：SH/validity/offset 调试、显示距离和更新预算。
- **U10**：[CPU/GPU lightmapper selection][U10]：烘焙 lightmaps 与 Light Probes 的后端。
- **U11**：[Unity 6 upgrade guide：Auto-generated lighting removed][U11]：Auto Generate 移除、手动/API 和 Preview 行为。
- **U12**：[Progressive Lightmapper，2021.1 历史文档][U12]：渐进/ETA，不证明 Unity 6 APV 自动烘焙。
- **U13**：[URP Asset reference][U13]：SH bands、内存预算、streaming、estimated GPU memory。

### Epic / Godot

- **E01**：[Volumetric Lightmaps][E01]：bricks/SH、密度/内存、Show、动态接收/预览、墙后漏光。
- **E02**：[GPU Lightmass][E02]：进度/交互工作负载、VLM 始终完整生成的限制；含 UI 图。
- **E03**：[Lumen overview][E03]：动态 GI/反射与距离场/RT 路线，仅作对比。
- **G01**：[Using LightmapGI][G01]：动态点、白球/Gizmos、Bake 与存储；含截图。
- **G02**：[LightmapProbe class][G02]：手工 Node3D 点、重烘要求、dynamic receiver。
- **G03**：[Using VoxelGI][G03]：节点/Extents/Bake、偏移、双反弹、动态参与限制。
- **G04**：[Using SDFGI][G04]：相机跟随、cascades、反馈与失效限制。
- **G05**：[RenderingServer DebugDraw][G05]：SDFGI probe 点击后的白/红遮挡点；GI buffer。
- **G06**：[Godot 4.5 lightmap_gi.cpp][G06]：约 1227–1246 行 9 系数和 tetrahedralize；不是从截图猜表示。
- **G07**：[LightmapGI class][G07]：自动点 subdivision/不可作为 Scene tree 节点编辑。

### DDGI / Frostbite / 算法与依赖

- **N01**：[RTXGI Integration Guide][N01]：应用负责追踪、recursive irradiance、几何法线、volume 混合。
- **N02**：[RTXGI DDGIVolume reference][N02]：八面体边框、非线性编码、relocation/classification、薄墙限制。
- **N03**：[RTXGI Irradiance.hlsl][N03]：bias、8 邻点、Chebyshev、状态/权重与 gamma；本文只讨论语义，不复制代码。
- **N04**：[RTXGI UE4 插件 README / Artist Overview][N04]：Actor/Transform/Counts、球/距离、ray budget、Runtime Static、诊断和图片。
- **N05**：[DDGI 2019 作者论文入口][N05]：visibility-aware irradiance field 研究背景；本文算法细节以可读的 SDK 文档/源码为直接证据。
- **N06**：[UE4 DDGIVolumeComponent 源码][N06]：`ProbeCounts`、`VisualizeProbes`、`RuntimeStatic` 及 relocation 的实际编辑属性/语义。
- **F01**：[Precomputed Global Illumination in Frostbite，GDC 2018][F01]：pp.4–5 CPU path tracing/Embree/artist workflow；不证明完整编辑器 UI。
- **F02**：[Shipping Dynamic Global Illumination with GIBS，2024][F02]：pp.4–17 Flux/GiGrid/GIBS 区分、八面体与 variance depth；不把其性能当 Duct 估计。
- **P01**：[PBRT 4，Path Tracing][P01]：光传输递归与路径采样；本文轮数/时间公式是注明假设的推导。
- **B01**：[Embree 官方主页][B01]：平台、Apache-2.0、当前版本；不使用营销吞吐声称本机性能。
- **B02**：[Embree kernel framework 论文][B02]：Embree 不是独立 GI 系统。
- **B03**：[Embree 4.4.0 intersection filter API][B03]：可拒绝命中，不自动完成 alpha texture 求值。
- **A01**：[本仓锁定版本的 Sponza.gltf][A01]：accessor bounds 与 node scale 的原始来源。

### 本仓可追查的核心证据

- 方向/空洞/渐进与依赖合同：`docs/plans/batch-r3-indirect-lighting-spec.md:308–334,343–347,436–479,773–797`。
- 已定 B01：`docs/reference/editor-ui/scene-tool-panels.md:144–223`；真实菜单：`editor-app/app/product/composition/editor_command_menus.cpp:229–234`。
- 当前 bake/capture/snapshot：`editor-app/app/product/editor_lighting_bake.h:18–120`、`editor_lighting_bake.cpp:216–301,535–590`；`engine/rendering/render_runtime/hdr_cube_capture.cpp:35–84,207–230`。
- CPU 几何与八面体：`engine/resource/resource_types/mesh_resource.h:258–279`；`engine/core/math/intersections.h:172–198`；`engine/core/math/bvh.h:137–184`；`engine/core/math/packing.h:92–118`。
- 研究算术元数据：`build/verification/r3-indirect-lighting/r3b-research/estimates.json`（ignored，不进 Git）。无本轮实测 bake/球性能结果。

[U01]: https://docs.unity3d.com/6000.0/Documentation/Manual/class-LightProbeGroup.html
[U02]: https://docs.unity3d.com/6000.0/Documentation/ScriptReference/LightProbes-needsRetetrahedralization.html
[U03]: https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-use.html
[U04]: https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-inspector-reference.html
[U05]: https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-lighting-panel-reference.html
[U06]: https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-light-probe-validity.html
[U07]: https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-troubleshoot-light-leaks.html
[U08]: https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-showandadjust.html
[U09]: https://docs.unity3d.com/6000.0/Documentation/Manual/urp/features/rendering-debugger-reference.html
[U10]: https://docs.unity3d.com/6000.0/Documentation/Manual/progressive-lightmapper.html
[U11]: https://docs.unity3d.com/6000.0/Documentation/Manual/UpgradeGuideUnity6.html#auto-generated-lighting
[U12]: https://docs.unity3d.com/es/2021.1/Manual/progressive-lightmapper.html
[U13]: https://docs.unity3d.com/cn/6000.0/Manual/urp/universalrp-asset.html
[E01]: https://dev.epicgames.com/documentation/en-us/unreal-engine/volumetric-lightmaps-in-unreal-engine
[E02]: https://dev.epicgames.com/documentation/en-us/unreal-engine/gpu-lightmass-global-illumination-in-unreal-engine
[E03]: https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-global-illumination-and-reflections-in-unreal-engine
[G01]: https://docs.godotengine.org/en/stable/tutorials/3d/global_illumination/using_lightmap_gi.html
[G02]: https://docs.godotengine.org/en/stable/classes/class_lightmapprobe.html
[G03]: https://docs.godotengine.org/en/stable/tutorials/3d/global_illumination/using_voxel_gi.html
[G04]: https://docs.godotengine.org/en/stable/tutorials/3d/global_illumination/using_sdfgi.html
[G05]: https://docs.godotengine.org/en/stable/classes/class_renderingserver.html#enum-renderingserver-viewportdebugdraw
[G06]: https://github.com/godotengine/godot/blob/4.5/scene/3d/lightmap_gi.cpp#L1227-L1246
[G07]: https://docs.godotengine.org/en/stable/classes/class_lightmapgi.html#class-lightmapgi-property-generate-probes-subdiv
[N01]: https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/main/docs/Integration.md
[N02]: https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/main/docs/DDGIVolume.md
[N03]: https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/main/rtxgi-sdk/shaders/ddgi/Irradiance.hlsl
[N04]: https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/main/ue4-plugin/4.27/RTXGI/README.md
[N05]: https://research.nvidia.com/index.php/publication/2019-05_dynamic-diffuse-global-illumination-ray-traced-irradiance-fields
[N06]: https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/main/ue4-plugin/4.27/RTXGI/Source/RTXGI/Public/DDGIVolumeComponent.h
[F01]: https://media.contentapi.ea.com/content/dam/eacom/frostbite/files/gdc2018-precomputedgiobalilluminationinfrostbite.pdf
[F02]: https://advances.realtimerendering.com/s2024/content/EA-GIBS2/Apers_Advances-s2024_Shipping-Dynamic-GI.pdf
[P01]: https://pbr-book.org/4ed/Light_Transport_I_Surface_Reflection/Path_Tracing
[B01]: https://www.embree.org/
[B02]: https://www.embree.org/papers/2014-Siggraph-Embree.pdf
[B03]: https://github.com/RenderKit/embree/blob/v4.4.0/doc/src/api/rtcSetGeometryIntersectFilterFunction.md
[A01]: https://github.com/KhronosGroup/glTF-Sample-Assets/blob/8ea0867004bd62e22abc5a80fc827f5e734a3833/Models/Sponza/glTF/Sponza.gltf

摩擦/缺口：两种 GI baker 的本机吞吐、薄墙误差和数千探针可视化成本均未实测；Frostbite 完整作者 UI 未核实；B03/算法选择、质量档位与 B01 扩展仍需用户裁定。
