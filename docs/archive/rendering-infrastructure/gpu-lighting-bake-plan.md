# GPU 光照烘焙：调研结论与实施方案

日期：2026-10-25（日本时间）。基点：`89198b6f`，`main`，调研开始时工作区干净。
状态：**GPU烘焙已实现，完整帧计时修正完成，C1/C2经测量决定不做。无详细采样的正常Release Vulkan完整Bake为107.690 s / P99 50.515 ms / 最大168.824 ms：120 s通过，50 ms未通过，用户明确接受本次窗口条件及P99欠账，当前双后端产品回归各31项通过，同源码计时/采样和未变的数值/物理证据复用，本次提交收口、不推送。不追求85 s；D3D12整场Release未测。**

## 当前退役决定（2026-10-26）

用户在GPU迁移后的双报告整改中决定退役仅供测试参考的CPU路径，取代下文原实施期的
“保留CPU参考/捕获输出/编码输入”条款：GI保留Statistics版重定位，捕获只接受gpuFace，
最终编码只接受真实GPU图像。数值测试通过生产processor验证独立常量、闭式关系与不变量；
真实HDR CLI卷积、GGX过滤及其jobs继续保留。§11以后已执行的CPU/GPU对照属于历史实验，
保留原数据和当时结论，不再作为可运行入口。

## 1. 结论：搬完整处理链，不只搬一个卷积函数

推荐把 **GI 光照整理、距离/天空信息整理、探针位置统计，以及反射模糊处理**交给 GPU。
捕获图片留在显存里，下一轮 GI 直接读取上一轮 GPU 结果；反射模糊结果直接交给已经存在的 GPU BC6H 编码器。
CPU 留下场景管理、阶段排队、少量位置/状态处理、完整结果发布和写文件。

调研基线的 CPU 路径是：

```text
GPU 拍摄 → 每面读回 CPU → CPU 整理/卷积 → CPU 组装结果 → 上传 GPU
          ↑ 每轮重复；当前批还会等待 CPU 整理完成才继续拍下一批
```

目标是：

```text
GPU 拍摄 → GPU 整理 → GPU 上保存本轮结果 → 下一轮直接使用
                 ├─ 完整档结果：一次成组读回 → 原有资产发布/保存
                 └─ 反射最终结果：GPU BC6H 编码 → 压缩结果读回 → 原有发布
```

不换 GI 算法、不改亮度/权重/样本数、不引入光追或 CUDA。Vulkan 与 D3D12 使用同一套计算定义。
格心漫反射网格、独立扩展天空网格及 DIRV v3 保持；不借 GPU 迁移重新引入已否决的统一网格。
只移植数学函数、却继续每个面读回再上传的版本，可以做验证先导，不能作为这项工作的最终交付。

## 2. 已确认的事实，以及还不能下结论的地方

### 当前工作不是“拍完一次，再做一点模糊”

以下为调研起点的源码事实；产品迁移状态见 §13：

| 位置 | 当前行为 | 对方案的影响 |
|---|---|---|
| `HdrCubeCapture::AppendViewReadback / Poll` | 每面把 RGBA16F 拷回 CPU，展开为 float4，并反转行序 | GPU 路径必须绕开原图读回；仍保持现有六面与上下方向约定 |
| `LightingBake::StartIrradianceCapture` | CPU jobs 执行重定位、GI、距离与天空处理；`readyForBatch` 要求任务为空 | 当前 CPU 计算与批次推进耦合，不能只看 GPU 渲染耗时 |
| `ConvolveProbe` | 每个输入像素向 36 个光照方向累计 RGB；另做四点距离投影及四档天空过滤 | 光照累计适合 GPU 并行；距离处理不能误写成另一种滤波算法 |
| `LightingBake::PollIrradiance / RegisterSnapshot` | 每轮形成 CPU 资源描述，再经 residency 上传 | GPU 中间轮需要正规、带生命周期的输入，不能假造一个黑色 CPU 资产占位 |
| `LightingBake::StartFilter` | 反射仍在 CPU 上逐面生成各粗糙度结果 | 反射卷积尚未搬到 GPU |
| `ReflectionCubeEncoder::Start` | 最终 BC6H 已在 GPU 计算，但输入是 CPU 的 FP16 结果，先重新上传 | 复用编码核与退休管理，补 GPU 输入入口；不要重写编码器 |
| `BindingType` / `CommandList` | 已有 Compute、StorageBuffer、GPU 内拷贝；没有 StorageImage 绑定类型 | 首选已有 buffer 路线，不为本批先扩一整套可写纹理接口 |

源码入口见 §9。

### 可计算的工作量：当前外扩 Sponza 网格

采用已保存 Padded/Placed 的 `17×9×12`：GI 探针 **1,836**，几何采样 **2,926**，其中外圈 **1,090**。
按当前两档独立重定位、预览两轮、正式三轮和一次外圈几何捕获计算：

| 数量 | 计算结果 | 含义 |
|---|---:|---|
| 原始捕获读回 | **1,594,736,640 B = 1.4852 GiB** | 累计 RGBA16F 有效像素载荷；不含行对齐、反射、额外拷贝与上传 |
| CPU 展开后的 float4 | **2.9704 GiB** | 累计经过 CPU 的像素载荷，不是同时占用的 RAM |
| GI 方向累加 | **5,685,313,536 项** | 约 56.85 亿项，每项还有 RGB 运算；不是实测 FLOPs |
| 距离四点投影 | **332,759,040 项** | 源码是每输入点投给四个格子，不是对 196 个格子全部做积分 |
| 一套三张结果图 | **5,498,400 B = 5.2437 MiB** | 不含文件头/元数据和驱动分配对齐 |

完整公式及单位在 [calculated-costs.json](../../build/verification/r3-indirect-lighting/r3b/gpu-bake-research/calculated-costs.json)。
这些量说明减少往返值得做，**不直接给出提速倍数**。

### 已有耗时不能直接当成 CPU 卷积占比

- Tight 产品 GI 阶段墙钟约 **980.238 s**；这是总阶段等待，不是 CPU 卷积独占时间。
- 屋顶 Debug 用例 Vulkan **423.400 s**、D3D12 **57.399 s**，比值约 **7.38**；历史 Vulkan 运行存在其他采集重叠，验证设置也不等同于 Release 对照。
- Placed 反射-only：总计 **9.068 s**，日志 `capture=0.858, filter=3.800, encode=0.104, commit=4.170`。
  但 `filterSeconds` 从反射捕获结束量到最终阶段采用，含过滤后的上传/帧推进及编码等等待；`encode` 与它有重叠。
  GI+反射请求的 `captureSeconds` 还从整次请求开始计时，包含此前 GI 阶段。不能把这些字段相加或直接解释为互斥的 CPU/GPU 工作时间。

证据：[Fit 验证](../../build/verification/r3-indirect-lighting/r3b/fit-padding/verification.md)、[Tight 阶段时间](../../build/verification/r3-indirect-lighting/r3b/fit-padding/bake-results.json)、[Placed 产品日志](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/bake-engine.log)。
本轮没有重新跑性能基准，因此不承诺几倍提速或多少秒。约 7 倍差异的正式归因仍在后续片 5；本批只取得验证自身收益所需的阶段时间。
两后端调用的是同一套 CPU 数学代码，现有 7.38 倍墙钟差异不能仅凭“卷积在 CPU”就解释；捕获、验证、批次等待和提交开销需要分开记录。

## 3. 路线选择

| 路线 | 收益与代价 | 决定 |
|---|---|---|
| 只优化 CPU、缓存方向和积分系数 | 可减少重复三角函数，但保留大量方向累计、读回和批次等待 | 不作为下一批主线；可复用相同不变量预计算 |
| 只把卷积放 GPU，原图仍先读回 CPU 再上传 | 改动较小，但留下核心往返与等待 | 只允许先导验证，不算完成 |
| **GPU 捕获结果直接处理，GPU 结果跨轮复用，完整档才导出** | 一次解决重计算和往返；需要补齐 GPU 结果的消费/生命周期 | **推荐** |
| GPU 直接写所有结果纹理 | 需新增 StorageImage 绑定、后端映射和格式能力检查 | 当前没有必要；后续有实测依据再考虑 |
| 改为 RTXGI/硬件光追 | 改动采样、硬件要求、结果与验收范围 | 本批不做 |

首选输出方式：**Compute 写现有 StorageBuffer，GPU 内 `CopyBufferToTexture` 写进原有格式的图像**。
这不是回 CPU；既有两后端接口可以完成。行距、起始偏移遵守设备的
`bufferCopyRowPitchAlignment` / `bufferCopyOffsetAlignment`，小 tile 也不能忽略 D3D12 对齐。

现有 StorageBuffer 是 Compute 的读写结构缓冲，不能按 SRV 只读缓冲假定其状态。
计算工作缓冲可在同一资源中有只读系数区和写入结果区，按实际 UAV/ShaderWrite 用途交由 FrameGraph 排序；不偷用不匹配的 ShaderRead 状态。

## 4. 保持现有算法，怎样拆成 GPU 工作

### 4.1 捕获结果留在 GPU

- `HdrCubeCapture`只保留GPU结果模式；原CPU `completedCube / TakeCubes`入口按当前退役决定移除。
- 当前 SceneColor 仅属于本次帧图，不能把它的引用留到后面帧。每面在本帧内复制到拥有明确所有者的持久临时纹理。
- 第一版用六张普通 2D 纹理保存一颗 probe 的六面，复用现有接口；不新增纹理数组、额外视图或条带图像尺寸限制。
- 六面齐备后，GPU 处理服务取得带所有权/退休信息的结果；暂存数量有界，禁止保留整个场景的所有原始 cube。
- “齐备”不要求 CPU 等六面 GPU 执行退休后才发 Compute；最后一面复制和后续计算可在同一帧图排队，由 GPU 依赖保证顺序。只有 CPU 读取少量统计或导出文件结果时才等对应 ticket 就绪。
- 预算继续遵守原正式/预览捕获面数，不以加大每帧拍摄量冒充卷积优化。

### 4.2 GI 光照、距离、天空、位置统计

- **光照**：沿用现有每输入像素的立体角与余弦加权。按输出方向分组并行，分段求和后合并；不改为低阶近似或减少输入像素。
- **距离**：严格保留当前四点双线性投影、先平方再平均、边框折叠。可按分辨率一次生成“每个输出格接收哪些输入点”的索引/系数表，再由 GPU 分组求和，避免跨线程浮点原子加，也避免退化成每输出格扫描整张 cube。
- **天空可见度**：继续从未经距离截断的 `65504` 天空标记生成，不能把远处墙面误当天空；保持四档粗糙度、256 个采样及现有过滤定义。
- **重定位/有效性**：GPU 归约背面占比、最近正/背面与方向；CPU 可保留读取少量统计、安排下一次捕获和状态显示，不再读回整组六面彩色图做遍历。
- **精度**：现 CPU 使用 double 累计，GPU 不能直接宣称位级一致。采用固定归约顺序，明确并测试最近距离并列时按原 face/y/x 顺序选取；输出位置按原 FP16 量化后再捕获。有效位、阈值附近样例及重定位结果必须单列对照。首片未通过就停，不改 25%、0.45、0.05 等常量适应新实现。
- **边框/打包**：独立收尾工作把内区边缘按当前映射补齐，打包成原来的 FP16 数据。没有有效邻居仍为黑色，当前采样函数不改。
- **输出与错误**：保留当前未使用 slot 的初始化、E alpha=1、有限值/FP16 溢出及距离格零权重报错。GPU 汇总错误标志交回 owner 后结束失败，不以黑图、截断或 NaN 继续发布。导出剥离设备行对齐空隙，不把这些空隙写入原有文件布局。

方向、立体角、固定采样序列和距离映射可按分辨率预计算一次，不在每颗 probe、每个输出点重新计算。
原实施期保留CPU参考的决定已被当前退役决定取代；生产Bake没有CPU兜底。

### 4.3 反射模糊与压缩接起来

- 原始六面图在 GPU；按请求中的 `sampleStages` 生成原有各档完整粗糙度结果，默认仍为 **16 / 64 / 256**。
- 最清晰层保留原图；其它层保持现有 GGX 分布、采样序列、立方体跨面采样和粗糙度对应关系。
- 不直接换成硬件 Cube 采样就认定与 CPU 相同：先核对当前 `Project / Tap / Sample` 的跨面规则以及捕获行翻转。必要时在 shader 中复现该规则。
- 给现有 `ReflectionCubeEncoder` 增加 GPU 输入入口，直接读取过滤后的 GPU 结果；仅保留真实GPU输入入口；原CPU参考输入按当前决定退役。
- GPU 输入校验真实图像的尺寸、格式、层级与完整性；不能伪造 CPU pixels 来通过旧 `ValidateReflectionProbe`。最终得到实际 BC6H 字节后仍使用原持久资源校验。
- 最终发布仍使用现有 BC6H 核和 DRFL 写盘；不改编码质量，不重写压缩器，也不把一次自动生成 mip 当成完整反射过滤。

## 5. 真正需要补的基础：GPU 中间结果如何被下一轮使用

现有 `RenderIrradianceVolume` 只有 CPU 资源句柄；`GetOrUploadIrradianceVolume` 要求完整、有效的 CPU 数据。
所以 **“让 Compute 写完就结束”不可执行**：下一轮捕获仍会从 CPU 资源上传，往返并未消失。

推荐在现有 render-runtime → Forward 输入链上增加一个明确的、只在本次烘焙期间有效的 GPU 结果来源：

- 它携带布局/位置元数据及有生命周期保证的 GPU 图像，不伪装成已发布 AssetId，不往资源库塞黑图占位。
- 输入明确选择“现有资源”或“本次 GPU 结果”，不能两个来源不明不白同时生效；现有已保存资源和调用方继续按原合同工作。
- 下一轮 GI 只读完整上一轮，写另一套结果；整轮结束后才能交换。预览与正式独立起算，正式重新定位并清零，保持原两轮/三轮规则。
- 轮间双缓冲之外，仍须保留主视口正在使用的上一完整档；不能原位改写其 E、geometry 或 probe-data。最终档内部几何/位置重新计算，外圈只读数据可复用，但不能因此让正在显示的预览档被提前改掉。
- 捕获、主视口、反射预览都沿现有 Forward 绑定消费结果；共用纹理布局和采样公式，不复制另一套着色器算法。
- 屏幕继续只显示完整档；原档在新档 GPU 工作、导出和发布过程中保持可用。
- 完整预览档/正式档导出 CPU 数据，继续走原资源校验与事务发布。两次完整 GI 导出及正常资产采用时的上传可以保留；**每面/每轮原图往返必须去掉**。
- 不能把结果尚未算完、尚未导出或尚未被目录采用记成 Baked。场景保存、Undo、只改反射只重烘反射、GI→反射顺序保持不变。

这里是有真实默认 Bake 消费者的渲染输入补齐，不是新建第二个资产系统或新的全局 Manager。
正式接口形状在实施第一片核对，但来源互斥、GPU 所有权和整轮交换是本方案固定合同。

## 6. 所有权、失败与内存

| 对象 | 管理者与职责 |
|---|---|
| Bake 请求、场景冻结、两档/多轮、过时/取消、发布 | 现有 Editor `LightingBake`，仍是唯一流程管理者 |
| 六面捕获及本帧输出完整性 | 现有 `HdrCubeCapture`，新增 GPU 输出模式，不绕过 `GetOutputContent` 完整性检查 |
| Compute、临时工作缓冲、GPU 图像、导出 | 在 `duct_render_runtime` 新增领域服务 `LightingBakeGpuProcessor`（拟新增），不放 Editor、RHI 或 render_assets 数学库 |
| 资源状态、计算/拷贝依赖 | 现有 FrameGraph；继续使用现有 graphics queue，不引入异步计算队列 |
| 分配、上传/读回 ticket、提交后退休 | 现有 gpu_runtime；Poll 不等待，正常取消不 `WaitIdle` |
| 持久资源和写盘 | 现有 ProjectAssets / WriteSession / DIRV v3 / DRFL；不改 Scene 或 Undo 格式 |

真实产品接线仍为 `Scene → Lighting → Bake` → `LightingBake::Bake/Observe` →
`EditorRenderPath` 的 `NextViews` / 构建帧图 / 捕获追加与 `AppendEncoding` → `LightingBake::FinishFrame/Poll` →
`Publish`。新增服务进入这些现有帧入口，不能另建后台循环自行提交 GPU 命令。

每个已提交帧、未提交/失败帧都走现有 `FinishFrame` 收尾；GPU 仍在用的输入和上一档结果必须保活。
取消、切 Scene、关 Editor、设备丢失不显示半成品，不重试失败请求，不回退 CPU 偷跑。

暂存原图按有界批次保留，随提交完成退休。用原有资源统计报告 GPU 图像、工作缓冲和 CPU 导出峰值；
5.24 MiB 是 Sponza 的结果载荷，不是整个烘焙的 VRAM 峰值。最大合法细长网格仍要核对多份工作图的峰值，不能把 512 MiB 单文件预算误当总显存预算。

不加 EngineContext feature 指针，不扩大 PipelineLayoutGroupRole 等冻结清单，不引入插件或新线程池；遵守 OVR-002/009/010。

## 7. 按四片完成，不交付半套路线

| 片 | 要做什么 | 退出证据 |
|---|---|---|
| 1：同输入证明 | 用现有 CPU 数学输入做两后端 GPU 对照：光照、距离、天空、重定位/有效性、反射 GGX。计时拆分 CPU 计算、GPU 计算、必要拷贝/等待；复用已有 timestamp/计时能力，不新建监控框架 | 不改样本数/阈值，结果达到现有对应精度和状态断言；代表性批次按下述统一边界计入必要搬运后比 CPU 路线更短，否则停下复核路线 |
| 2：GI 产品路径 | GPU 六面输出、GPU 结果来源、整轮双缓冲、预览两轮/正式三轮、完整档导出/发布；外圈几何与档间复用照旧 | 真实 Bake 不再每面读回彩色图或每轮上传 CPU 光照；相关全部物理门槛、发布/取消/退休通过 |
| 3：反射产品路径 | GPU GGX，各完整预览档，直接接现有 GPU BC6H，最后读取压缩结果；原CPU参考编码入口按当前决定退役 | 反射-only 不重算 GI，GI→反射一致；质量、保存重载、旧资产加载及失败路径通过；没有过滤结果的 CPU→GPU 中转 |
| 4：整体验证 | 独立临时副本、相同场景/分辨率/采样/验证设置，两后端串行测试与 Sponza Bake、保存重载、图像核对；本批只报告实际提速 | 原门槛全过；处理与端到端耗时、读回/上传字节和峰值有前后对照；完整 Bake 实测缩短。若仅内核快、总时间没有稳定改善，报告剩余瓶颈，不宣布提速完成。正式 Release 合格判定仍留给片 5 |

四片由同一实现管理者串行贯通核心状态与共享写区，不按文件拆给多个所有者。
先导输入的 CPU 上传只用于证明计算正确，不能代替第 2/3 片的真实 GPU 输入。

### 首个决定性检查

选用同一组六面数据，覆盖均匀天空、远处亮墙、黑天空、正背面、跨面边缘和粗糙度端点。
输入先按生产 RGBA16F 量化，再同时交给 CPU 参考与 GPU，避免把输入精度不同误判为新算法误差。
比较 **CPU 参考输出**与**GPU 处理后读回输出**，同时计入生产所需 GPU 内复制、buffer→texture 转换。
它能最快分清：问题是新数学不一致、GPU 调度/搬运过重，还是确实能获得处理阶段收益。

性能比较统一从“相同 GPU 原始六面数据已准备好”到“可供下一轮读取的 GPU 结果已准备好”：CPU 路线计入原图读回、展开、CPU 处理和重新上传，GPU 路线计入内部复制、计算和结果写图。CPU 直接数学耗时、GPU timestamp 另列；不能只量 CPU 发出 Dispatch 的时间，也不能把测试输入的一次性上传只算给 GPU 路线。数值核对所需的最终读回单列。
以正式 32/64 GI、128 反射的代表性批次作比较，短处理用例重复到数值稳定；不以单个小统计任务的启动开销或最好看的孤例代表整条链。

不在这一步跑长 Sponza Bake，也不因为大场景慢就先减少采样数。

## 8. 验收合同与停线

保持 [R3b spec](batch-r3b-irradiance-probes-spec.md)及 [Fit 最新矩阵](../../build/verification/r3-indirect-lighting/r3b/fit-padding/gpu-summary-final.json)：

- F1 漫反射均值/最大值差 **<1%**；墙角/中部 **≤1.1**。
- 外墙镜面 **≥95%**，内墙 **<1%**；屋顶回归 **95%–105%**。
- 无遮挡均匀天空、黑天空/远亮墙、距离矩、重定位、有效性、预览球、只遮全局镜面、所有既有发布/取消/Clear/Undo/退休用例。
- 位置使用原 FP16 量化；已有 fixture 的有效位和选择边界不得通过放宽断言掩盖变化。其它值按原有数值精度合同，不要求 CPU double 与 GPU float 位级相同。
- 21 项 Lit 一致性方法保留；Sponza 不重写 GISkyVulkan 或 GISkyPlaced，另用获准范围内的副本作相同保存状态对照。
- 正常不穿墙空间的视觉验收，继续遵守 spec §9；不在性能批重新追查已排除的几何内部现象。
- 构建走现有 MSVC canonical tree / watchdog；相关 CPU 与双后端 GPU、GLSL/HLSL/SPIR-V/DXIL/package 检查、全仓三门禁、check_test_edits.py 逐项理由及 diff 检查；架构/CMake 声明变化按 archmap 完整流程。

停线：计算精度/既有物理门槛失败，首片含必要搬运的 GPU 处理无收益，生命周期无法沿现有 owner 收尾，
或需要改采样算法、Scene/Undo/持久格式、GBV 策略、冻结清单。报告对应输入、数据和缺的决定，不继续换权重、减少样本或加 CPU 隐式兜底。

不承诺固定提速倍数。可用阶段实测占比计算整体收益上限，再报告实测；Vulkan/D3D12 各自对比自身同设置基线，不能拿一个后端的验证开销当另一个的 GPU 算力。

## 9. 源码修改面（已存在与拟新增分开）

| 已存在路径 | 本批预计职责 |
|---|---|
| `engine/rendering/render_runtime/hdr_cube_capture.h/.cpp` | 仅GPU六面输出；帧内复制、输出完整性、取消/退休 |
| `engine/rendering/render_runtime/reflection_cube_encoder.h/.cpp` | GPU过滤结果入口；复用编码/读回/失败收尾，退役原CPU参考入口 |
| `engine/rendering/render_runtime/render_view_request.h`、`render_runtime_instance.cpp` | 向下传递明确的本次 GPU 光照来源及有效生命周期 |
| `engine/rendering/pipelines/forward/forward_render_pipeline.cpp`及其绑定实现 | 统一的结果绑定；已有资源路径继续工作，不复制采样公式 |
| `editor-app/app/product/editor_lighting_bake.h/.cpp` | 用 GPU 服务替换 CPU 重计算；旧产品阶段/质量/发布/过时合同不变 |
| `editor-app/app/render/editor_render_path.cpp` | 在原帧图入口追加捕获复制、计算与导出，所有成功/失败帧 FinishFrame |
| `engine/rendering/render_assets/environment/irradiance_probe_relocation.*`、`cube_prefilter.*` | 保留Statistics重定位与HDR CLI真实过滤；GI CPU oracle退役 |
| `engine/rendering/render_residency/render_residency_manager.*` | 原完整持久资源采用路径保留；不得伪造 CPU 资源绕过其校验 |
| `shaders/shader_packages.ductshader`、runtime CMake、现有 rendering tests | 正式计算 package、构建接线、真实两后端测试，更新源与二进制 |

实际新增：`engine/rendering/render_runtime/lighting_bake_gpu_processor.h/.cpp`、`irradiance_bake_gpu_volume.h/.cpp`、`reflection_bake_gpu_images.h/.cpp`，以及 `shaders/render_runtime/lighting_bake.comp.hlsl` 和对应 SPIR-V / DXIL。按操作分派同一计算包，分别完成光照、距离/统计、天空、反射与打包；不新增五套管线。
不新增独立产品或烘焙入口，也不把 GPU 资源管理放入 CPU 数学库。

## 10. 外部一手参考及取舍

1. [NVIDIA RTXGI ProbeBlendingCS](https://raw.githubusercontent.com/NVIDIAGameWorks/RTXGI-DDGI/main/rtxgi-sdk/shaders/ddgi/ProbeBlendingCS.hlsl)：显示探针光照/距离可按计算线程组、共享内存处理。参考 GPU 工作组织；本仓继续使用自己的 cubemap 输入和当前数学，不搬入 SDK 或新增光追要求。
2. [Sascha Willems 的 GPU 反射过滤 shader](https://raw.githubusercontent.com/SaschaWillems/Vulkan/master/shaders/glsl/pbribl/prefilterenvmap.frag)：展示 GPU 的方向/粗糙度过滤。它包含与本仓不同的采样细节，不能直接替换当前公式；本批选 compute 以统一 GI 归约与统计，而非照搬 fragment 示例。
3. [Khronos Vulkan 格式规范](https://docs.vulkan.org/spec/latest/chapters/formats.html)：格式能力需查询；支持 compute 不代表现有所有纹理格式都能任意作为可写图像。因此选择已有 StorageBuffer＋GPU copy，暂不新增 StorageImage 路线。
4. [Microsoft Typed UAV loads](https://learn.microsoft.com/en-us/windows/win32/direct3d12/typed-unordered-access-view-loads)：RG16F 的 typed UAV **读取**属于逐格式可选能力。本方案不依赖 typed image load，不把它混同为所有 UAV 写入能力或设备必备前提。

以上参考已在线核对；没有 clone、安装或下载源码到工作区。主要依据仍是本仓现有 CPU 数学、GPU BC6H 路径与 R3b 既有合同。

## 11. 执行进度：首片数值未通过，按停线条件停止

2026-10-25 用户批准执行。已完成同输入候选计算核和验证接线：六张 RGBA16F 输入、
GPU 光照/距离/天空/统计/反射处理、按现有截断规则打包，再由 GPU buffer 写入结果纹理。
这仍是首片验证候选，默认产品 Bake 没有切换。

Vulkan 与 D3D12 各跑 **12 项，7 通过、5 失败**，两后端结果相同：

- **64×64 的恰好 25% 背面输入**：CPU 比例 `0.25`、有效；GPU 比例 `0.25000006`、无效。
  同一输入的重定位从不移动，变为错误地向最近背面移动；FP16 存储后仍不一致。
- **均匀输入的精确端点**：原合同要求距离矩/天空数据精确为 0 或 1，候选有应为 `1` 的通道得到
  `0.999511719`。32/64 均匀天空、32 远亮墙、32 黑天空四项因此失败。
- 十组 GI 输入的最终 FP16 光照 tile 与 CPU 参考最大绝对差均为 `0`；32 面宽、256 样本的
  反射对照最大 RGB 绝对差为 `0.00389289856`（GPU 浮点输出对 CPU FP16 结果）。这些局部结果不覆盖上述失败。

完整输入定义、逐例数据、构建与检查见 [首片记录](../../build/verification/r3-indirect-lighting/r3b/gpu-bake/verification.md)
和 [机器数据](../../build/verification/r3-indirect-lighting/r3b/gpu-bake/numerical-summary.json)。
调研计算量仍见 [gpu-bake-research/](../../build/verification/r3-indirect-lighting/r3b/gpu-bake-research/)。

没有改 25% 判定或其它参数，没有用 CPU 原图遍历兜底。按 §8 停线：**第 2–4 片、128 反射对照、
完整生命周期/错误矩阵、处理速度比较及 Sponza Bake 尚未进行**，不报告提速。
继续实施前须先解决归约与归一化的精度，重新通过首片；不以扩大误差或门槛容忍这些离散状态变化。

canonical 双后端目标构建通过；18 项已有 CPU 数学测试通过；shader 检查、全仓三门禁、archmap 三步与
13 项工具测试、测试变更清单及 diff 检查通过。仅测试 CMake 增加候选接线，没有改既有测试断言。
原验收工程、产品采样/烘焙路径、持久格式保持原状。

**摩擦/缺口：**首片候选尚未保持有效性、重定位及均匀端点合同；生产级 GPU 中间结果来源仍未实施。
这两项分别挡住首片验收和第 2 片，不能把计算核能运行写成 GPU 烘焙已完成。

## 12. 精度修法已验证：补偿加总与余数校正除法

用户本轮要求先查清修法。诊断代码、不同算式和产物均放在
[precision-check/](../../build/verification/r3-indirect-lighting/r3b/gpu-bake/precision-check/verification.md)；
本轮没有改产品代码、正式候选 shader、测试断言或 package。

### 两个原因已分开证实

1. **25% 错判发生在加总。**将 GPU 的同一组 float 系数、64 线程内的加法顺序及合并顺序放到 CPU 重演，
   得到相同的 `0.25000005960464478`；同一 float 系数改用 double 加总则为 `0.25`。
   这个反例中，主要误差来自加法，不是捕获读写，也不是必须把整套系数换成 double。
2. **精确端点失败发生在除法。**读取到同一分子、分母均为 `0.09145684540271759`
   （位模式同为 `0x3dbb4dba`），GPU 商却为 `0.99999994039535522`。
   现有截断存储将它变成 `0.99951171875`。开 `-Gis` 或给结果加 `precise` 未消除这类偏差；
   这些标记约束优化，不会把 32 位除法升级为精确实数除法。

### 采用的算式，不改变光照规则

- **统计用补偿加总**：每个线程分别保留 total/back 两个和及各自丢失的低位；线程组合并时也合并低位。
  最后按原 25% 规则分类、按原距离和并列顺序重定位。只修统计算式，不扩大判断容差。
- **归一化用余数校正除法**：先求近似商 `q = a / b`，再求余数 `r = a − q × b`，最后补上 `r / b`。
  `q × b` 用高低两段计算并保留乘法余项，避免求余数时再丢掉所需低位；相关中间值用 `precise`
  保留运算顺序。这是一般除法修正，没有针对 0.5、1 或 25% 加吸附区间。
- 距离矩、天空与反射的最终归一化共用这一算式；仍按原 FP16 截断存储。
  使用普通 32 位 float / uint，不要求硬件 double、不改 RHI 能力、格式或采样参数。
  空距离格的零分母仍须走原失败路径，不能把 `0/0` 处理为 1。

没有选“相同分子分母直接返回 1”作为最终修法：它虽然让原 12 项通过，额外的常量/混合距离检查却把
应至少为 `0.5` 的均值算成 `0.499755859`。余数校正同时恢复了这些半值和原来的单位端点。
也不假设 `mad` 在所有后端都必为单次舍入的融合乘加；诊断版本用普通乘加的高低位分解。

### 验证结果与下一步

- CPU 重演 16/32/64 三种分辨率、不同朝向的整面＋半面，以及单像素增减：共 **1,080 种**。
  普通加总 **210 次**分类不一致；补偿加总 **0 次**。
- 修正实验在 **Vulkan 22/22、D3D12 22/22** 通过：20 项数值断言用例＋2 项中间数读取。
  包含原 12 项、两个距离下界检查、6 个旋转/单像素边界检查；没有放宽断言。
- 原反例恢复为 `0.25`、有效，位置与 CPU 一致；四个均匀输入的完整几何 tile 精确端点全部一致。
  新距离下界为 `0.5`；反射 32 面宽对照最大绝对差仍为 `0.00389289856`。

**推荐按上述两处修正正式候选，再继续首片剩余检查与处理速度对照。**当前结果证明了修法的数值可行性；
128 面宽反射、错误/退休矩阵、正式候选构建和完整 Bake 仍按原顺序完成。
尚未测量额外运算的成本，不从这些短测试的总耗时推导烘焙提速。

逐项数据、原始位模式、失败方案与重现方法见
[精度取证报告](../../build/verification/r3-indirect-lighting/r3b/gpu-bake/precision-check/verification.md)和
[机器数据](../../build/verification/r3-indirect-lighting/r3b/gpu-bake/precision-check/summary.json)。

## 13. 正式精度修正与处理速度门已通过

2026-10-25。两处修正已写入实际 HLSL、重新生成 SPIR-V/DXIL 与 package。当前数值/生产计算检查 Vulkan 31/31、D3D12 31/31；覆盖实际三张 GI 图像、128 反射的 16/64/256 样本、错误输入与 4 KiB 预算下的初始化/克隆/导出，无放宽断言。

按 §7 的同一边界，对含重定位 offset 的当前 64 字节参数 shader 复测：Vulkan 的 GI32 / GI64 / 反射128 为 4.78 / 15.56 / 32.61 倍；D3D12 为 5.63 / 18.45 / 27.57 倍。CPU 使用现有 jobs、16 个 worker；计入原图读回和结果上传，GPU 计入计算、写图、提交等待。三轮交错顺序取中位数。属于 Debug 处理阶段，不是完整 Bake 或 Release 提速。

完整数据及命令日志见 [implementation/verification.md](../../build/verification/r3-indirect-lighting/r3b/gpu-bake/implementation/verification.md)。§11–§12 保留为历史取证；其中“未应用/停线”仅指当时状态。当前继续第 2–4 片，不改原验收工程、不提交。

### 13.1 产品接线中的既有预览合同

实际实现采用六张原始面图的有界池；反射过滤输出保存为逐面、逐 mip 的 2D 图像，直接交给现有编码器，不新增 cubemap 视图或 StorageImage。GI 中间轮使用正式的 GPU 数据来源，整轮结束再交换；GPU 镜像缓冲保存输出 atlas 的行布局，供下一轮 GPU 复制与整档导出，避免把正在采样的上一轮纹理切到 CopySrc。

现有 `CancellingFinalEncodingDoesNotPublishOrLoseTheFp16Preview` 合同要求：完整最终预览仍是可查询的 FP16 资源，取消编码后保留它。因此完整反射预览档（含最终档）保留一次 FP16 导出和正常预览采用；最终编码**直接读取保留的 GPU 过滤图像**，不使用该 CPU 副本、不重新上传过滤结果。发布出口读取 BC6H 字节。不能把整条反射路径表述成“只有压缩字节回读”；预览有独立、既存的 FP16 消费者。GI 两个完整档也保留原资源查询入口，GPU 中间轮不伪造 CPU 资源。

这保留原 FP16 预览质量、编码取消时机与资产发布/Undo 合同；不以提前显示有损压缩预览替代原行为。相关产品检查已覆盖每后端 41 个不同用例。Vulkan 14 个捕获/物理用例与 27 个生命周期用例通过；D3D12 复用本轮 13 个未受跨帧状态修正影响的通过结果，重跑 F1 与 27 个生命周期用例，28/28 通过。完整场景和端到端速度仍待下述对照。

### 13.2 两处接线修正及场景状态

- 中间图集必须与原已发布资源一样使用线性采样。新方向变化图块测试在误用最近点时 HDR 最大差为 0.447753906，恢复原 sampler 后差为 0。
- 逐面反射捕获保留 FrameGraph 的 Offscreen/SameFrame 合同。FrameGraph 在帧尾把已写图像转为 ShaderRead；处理 owner 记录该实际最终状态，而不是复制步骤的 CopyDst。D3D12 F1 因此从状态错误恢复；未改 RHI 校验或采样算法。
- 2026-10-25 用户选择用已视觉验收的约 2.008 m 状态对比。当前 GISkyPlaced 保存的是 1 m；只把四个测试副本恢复至验收记录中的精确 `2.007999897003174 m`。副本重载为 `1,836 · 17 × 9 × 12`，作者字段与验收记录全相同，GI 与六个反射均为 Baked。原 1 m 工程不变。
- 对照副本位于 `build/verification/r3-indirect-lighting/r3b/gpu-bake/GISkyCpuVulkan`、`GISkyGpuVulkan`、`GISkyCpuD3D12`、`GISkyGpuD3D12`；缩短路径避免仅诊断 helper 的 Windows 长路径限制。CPU 基线在私有 helper 中使用 HEAD 的原 CPU Bake 实现，其余公共库与当前候选相同；不是产品 fallback。

当前数据、被中断并排除的 1 m 试跑与路径问题均在 implementation/verification.md。原验收工程、权重/阈值/样本数、Scene/Undo/持久格式未改；不提交。

## 14. 完整帧计时与测量驱动的后续优化

执行顺序：A修计时 → B短采样辨别瓶颈 → C1/C2先选一项 → 验证实际收益 → 按剩余耗时决定是否做第二项。完整合同为用户2026-10-25修订方案，证据续写现有 `gpu-bake/implementation/verification.md`，不另建报告。

- **A**：正常Editor帧入口读取 `applicationControl->GetFrameTiming()`；Bake起止改用同域的 `platform::ReadMonotonicTimeNs()`。按真实frameSerial去重，只纳入与活动区间相交的完整帧；阶段边界不拆帧，最后一帧在下一次循环收齐，产品发布不等待统计。无正式帧数据明确不可用。两处Observe任务推进保留。旧106.212 s仍有效，旧帧数/均值/P99撤回；测试覆盖60 ms不拆分、重复读取、首尾、取消/失败与下一次Bake隔离。
- **B**：正常Release Editor代表性片段短采样。按同一帧编号关联CPU收集/包围盒、帧图/录制、GPU捕获/卷积/复制及空闲间隔，记录面数/批次等待。检查GPU计时可用状态和64阶段上限的truncated；不足则在现有计时能力补齐，不能降低面预算规避截断。
- **C1**：仅当重复场景准备限制提交时，做一次Capture内同世界基础对象/包围盒共享。相机、隐藏、剔除与可见结果仍逐视图；无相机不新增几何解析，所有视图隐藏对象不新增资源错误，多世界/失败发布语义不变。不做跨帧缓存。
- **C2**：仅当帧图/零碎计算/资源切换有实测成本时，合并同帧已就绪探针的同类阶段和写回。不跨帧凑批；保持统计初始化→计算→打包→复制/读回顺序，FrameGraph同步、三槽真实退休和旧入口合同不变。不同内容同批与跨批复用必须验证；报告节点、Dispatch、复制、屏障以及CPU/GPU实际耗时，只有实际提速才保留。
- 若GPU拍摄占主导，或收益来源不在C1/C2，报告并停止受影响的优化，不扩展到新采集路线。第一项之后第二项仍须有耗时依据；未到85 s直接报告，不降质量或改统计口径。
- **最终**：正常Release、固定GISkyGpuVulkan约2.008 m/1836探针与窗口/机位/呈现/validation，关闭详细trace/CSV，由用户点击完整Bake，无并行GPU测试。开发只跑定向检查，最终同一候选集中跑双后端原物理/生命周期回归和全仓门禁；D3D12沿用API校验、GBV关闭。不能拿反射-only当完整Bake；条件不同则只报绝对时间。

保持72/36/12面、样本/权重/阈值/曝光/FP16/线性采样/格式/Scene/Undo不变。不修改GISkyVulkan或GISkyPlaced，不提交，不清理其他修改，不操作桌面。

首次B记录为111.123 s / P99 62.298 ms（含短采样）；216个采样帧CPU数据可用，但72面阶段48个GPU样本超过512项而截断，逐帧打印明细也进入CPU路径。原始记录保留，不当作最终性能验收或优化收益。

B补齐：仍用 `DUCT_BAKE_PROFILE=1` 和原采样窗口。GPU详细记录容量为1,024项，普通帧仍64项；CPU固定1,024条记录并检查dropped。已有CPU scope覆盖每个FrameGraph执行pass和探针处理节点准备，不改命令或同步；按同帧GPU执行序列匹配CPU pass。详细数据先作有界内存拷贝，完整发布及尾帧自然结束后输出。修正轮为107.111129 s / P99 54.148300 ms，216个样本CPU/GPU可用、零截断、零丢弃、CPU/GPU pass数量及对应均有效；GI样本全部按72/36/12面预算发出，未观察到批次背压。

**决定：C1/C2均不实施，按本方案停止条件收口。**C1正式GI收集/包围盒准备约0.006 ms/帧；C2直接节点准备+相关pass录制首轮0.0895 ms/帧、后两轮约0.049 ms/帧。场景捕获录制约1.93–1.95 ms/正式GI帧，在72面重定位帧约11.4 ms，其中阴影录制约9.25 ms；不能把这些采集工作归入C2。全图编译/物化存在共享成本，但不能把它全部算作合批可消除的收益。

下一步推荐先辨别Editor tick未细分的8–11 ms墙钟时间中哪些是工作、哪些是等待，再决定采集侧阴影/绘制准备的专用路线；GPU主帧计时间隔不能直接叫整卡空闲。不改变光照参数，不擅自扩大到这条新路线，也不为收尾再补烘焙。当前关闭详细采样后的最终性能验收、最终同一候选双后端全套回归仍未执行；已有计算正确性证据保持原适用范围，定向计时/采样检查已通过。下一范围由用户批准后再推进。


### 14.1 性能与正确性收口

2026-10-25用户要求停止扩展优化，补齐当前候选验收并授权提交。关闭`DUCT_BAKE_PROFILE`和额外GPU CSV/trace后，由用户在正常Release Vulkan Editor手动清除副本烘焙并触发完整Bake。GI预览45.674402 s、GI正式60.215000 s、反射0.825773 s、发布0.973919 s，总计107.689686 s；真实完整帧P99为50.515400 ms，最大168.823500 ms。

120 s门槛通过，50 ms门槛未通过。实际窗口1800×1275，前次短采样为2560×1392，条件不同只报绝对时间。用户明确接受本次窗口结果并暂留P99问题，正确性验证通过后收口提交；这不是放宽门槛。本次不追求85 s，不自行追加优化或重测。D3D12正常Release Sponza耗时未测。

验证按实际差异选取：正式帧/延迟GPU编号、缓冲数据生命周期和溢出/截断的同源码定向证据继续有效；补齐当前产物的双后端捕获放行、完整阶段发布、取消/失败、保存重载、Undo和资源回收。光照计算核、采样及物理fixture未再修改，适用的原双后端数值和物理证据复用，不重跑全部数学用例。命令、结果、测试编辑理由及最终提交范围续写原验证报告§11。

GPU产品接线与计时修正共同修改`LightingBake`的阶段/结束状态及Editor入口，本次合为一个可构建提交，避免为拆分重造已撤回的旧计时中间版本。提交包含GPU处理与吞吐、正确完整帧计时、Profiler覆盖和缓冲采样；不包含C1/C2改造，不含`build/`证据、副本或脚本。

收口验证已补齐：Debug/Release构建通过；当前双后端产品回归各31/31，无失败或跳过。完整帧/采样单元证据及未变数值、物理、shader、archmap结果按原适用范围复用；本次只新增必要的当前产物回归，不追加D3D12全场景测速。


### 2026-10-28：Preview 续接 Final 的产品决定

本决定取代本计划原先的“正式档重新定位并清零、64² 三轮”：Preview 保持核心/外圈重定位、外圈 Sky 与 32² 两轮；Final 直接复用完整 Preview 的 GPU 结果、offset/有效性和外圈，只做一轮 64²（含几何）。传输跳过无效核心，三批在途、32 B 统计、面数预算及整轮交换不变。新增 Preview；Auto Bake 改为默认关闭、永不发布的 Auto Preview。只有显式 Bake 才运行 Final 并发布。当前合同以 editor-app、render-runtime 与控件文档为准；本段不将未执行的 Release 手动验收记为通过。
