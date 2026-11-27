# 探针 GI 可见性校正与快速验证方案

日期：2026-10-27；收口：2026-10-28。状态：本轮按已验证范围交付；未覆盖区域、一般接缝和未验收性能保留为已知限制。

## 0. 本轮交付范围与已实现的产品闭环

### 当前收口决定（2026-10-28）

用户决定本轮按已验证范围交付：全局＋Local体积产品路径、已覆盖区域的有效性、
固定封闭/开口及旧Sky双后端检查、发布、预览、保存重载、过期/失败收尾已有证据。
整张Sponza的完整灯光配置不再是本轮引擎改动的交付前置。

- 撤销30–35分钟完整Bake前置及继续验证的安排；不再试密度、重烘、补截图、重复人工操作，
  不重跑已有测试/GPU矩阵/性能或全仓门禁，不改产品代码、shader、场景配置或门槛。
- 保留全部失败和未决：当前1/.25/1在地下和屋顶分别失败；未覆盖区域仍可能漏光，
  一般非均匀粗细接缝、正常Release端到端/峰值和未接受的处理包增量仍未验收。
  它们作为交付限制记录，不改成通过，也不自动转成新任务。
- 按用户本条末尾的“分批提交”沿用A/B/C/D，不重新分组或重构，不推送。
  D包含GI主线、必要组件迁移和发布支持；共享文件按既定逻辑块归属，shader源码/产物配套保留。
- 详细事实和收口决定见现有`build/verification/irradiance-visibility/verification.md` §18。
  以下早期实施设计和执行命令用于追溯，不再触发本轮追加实施或验证。

### 已实现合同与历史实施要求

用户批准保留全局覆盖，并用局部精细体积补足薄墙和真实空气夹层的空间支持。
范围包括体积集合、确定性接收点归属、完整轮次运输、预览、结果关联、保存重载、
过期失效和失败收尾；复用每体积 DIRV v3，不建立自动 APV、SDF、光追或第二套烘焙平台。

- 先恢复旧 Sky 的 `.95/.01/.05` 门槛。`.02 m / 0 m` 是失败候选，不是冻结默认值；
  使用已捕获数据分离查询误差，不以跨越夹层的大偏移换取通过。
- 独立冻结数据对照已发现：按真实 p 的几何切平面排除背侧探针、取消位置位移，
  可得到旧 Sky 片区室外约 `.9989`、室内 `0`。先验证这一几何侧约束，
  不改变生产距离矩核或压暗 E；相应生产与质量回归通过后才确定查询规则。
- 几何内外分类依据闭合且一致朝向的实体，不使用材质双面属性，也不以开放薄片的
  背面立体角占比代替包含关系。保留真实命中符号。必要信息只服务实际分类消费者。
- 各作者体积继续用现有变换、格距与独立资源；真实 p 决定归属，重叠按实际单元体积（越小越优先）与稳定 SceneEntityId 排序，不依赖 ECS 遍历顺序。
  选择不由 E 是否为零决定。尚未烘焙与已就绪但无支持明确区分；后者不回退全局。
- 增量作者字段为默认 (1,1,1) 的 `spacingScale`；请求轴间距为原 spacing × 倍率，
  旧场景默认不变，体积上限 32、单体积探针上限不变。DIRV v3 已保存实际 counts，无需改格式。
  分类只处理冻结 OPAQUE 闭合定向边界：精确焊接着色接缝、保留平衡有向边闭合链，
  开放片不进入实体，向内空腔边界相减。MASK/BLEND 不提供闭合实体语义。
- 局部边界放到不透明墙体内或光照相容处，不恰好与重建接收面重合；不对粗细能量淡混。
  捕获近裁剪不大于 .05 m 和实际最小轴间距的十分之一，防止细层的最近表面被裁掉。
- 真正贴边的接收面在 FP32 插值后会有几舍入单位的坐标误差；选择盒采用四舍入单位的
  纯数值比较余量，p/q 和插值网格不移动。这不替代墙内/相容区域的边界放置。
- 运输以体积集合的完整上一轮为输入；未完成的体积不能提前喂给同轮其他体积。
  最终结果关联作为一个完整集合发布，失败保留之前完整结果；不留下半更新关联。
- 边界需用固定点验证连续性和不跨墙混光，不能仅取消第二体积报错或在测试替换唯一体积。
  原单体积沿同一集合路径使用，不保留竞争实现。
- 面数预算、分辨率、轮数、三批在途、32B 批量统计、后轮跳过几何及 GPU 跨轮复用不变。
  已接受 Vulkan 12 颗 farthest-front 包约 `17.28 µs` 增量，不再为它微优化；其他效率
  退步仍需检查。新增局部数量、内存、捕获工作单列，不能降低全局质量或全场加密。
- 固定少量未参与调参的地板/顶板/侧壁点、非格心/半格相位、封闭/开口/P2负对照、
  全局保留、旧 Sky 与边界过渡。从同次捕获/烘焙读取多点；常规迭代先一后端，
  最终同候选双后端相关检查，不重复长 GBV/整场 Bake/未改核测速。

主代理直接收口，按最后的“分批提交”授权执行A/B/C/D；不推送、不清理、不改写原验收工程。
完整Bake和扩展验证已停止，不再请求继续Bake。以下历史章节与本节冲突时，以本节及用户
最新收口决定为准；证据仍保留在既有verification目录。

## 1. 决策：替换错误的几何与采样模型，不继续用调暗掩盖漏光

保留现有光栅化捕获、探针资源、异步烘焙和 Forward 消费链，按成熟 DDGI 的适用语义补齐
**几何命中 → 探针重定位与有效性 → 方向距离统计 → 可见性感知插值**。
参考基线固定为 NVIDIA RTXGI-DDGI **v1.3.7**，不直接接入整套 SDK，不引入硬件光追前提。

首先交付能快速指出失败环节的小测试，再替换已被证据确认有问题的生产规则。
与参考实现不同不自动等于错误；数学规则是否适用、实现是否高效分别验证。
距离角度核先用于小规模对照，只有证明质量收益并通过第 6.4 节成本检查后才替换生产核。
最终必须同时证明：

- 密闭、无光源的真实空气夹层不会借到墙另一侧的光。
- 打开通路后，同一处确实能够被照亮，不能靠全局压暗、扩大无效区域或返回黑色过关。
- 普通受光区域、天空遮蔽和反射烘焙仍符合原合同。
- 保留第 5.6 节的 GPU 数据流与捕获调度，性能不能仅以“仍比旧 CPU 快”验收。

**DDGI 的距离矩是近似可见性，不是精确遮挡判定。** 若补齐后仍因没有同侧样本而失败，
必须进入第 7 节的空间支持决策，不能以“与 SDK 一样”或“夹层不在旧验收范围”宣布完成。

本方案覆盖用户现在提出的漏光问题，不重开先前已经关闭的八项整改。

## 2. 当前证据：哪些已经确认，哪些还没有

### 2.1 已确认的实现差异

以下路径均相对仓库根 `D:\Projects\Duct-Engine`；行号为本方案核查时的位置，实施时按符号定位。

| 环节 | 当前实现与位置 | 影响及本次处置 |
|---|---|---|
| 几何命中 | `shaders/scene_renderer/scene.frag.hlsl:241`：双面材质的捕获距离强制为正；捕获本身已经关闭背面剔除 | 材质是否双面参与了几何内外判定，可能掩盖实体内部探针。分离材质着色与几何朝向；不能再用 `doubleSided` 直接抹去背面信息 |
| 查询法线 | 同文件约 163–226：已有未受法线贴图扰动的 `geometricNormal`，GI 查询却传入贴图后的 `normal` | 法线贴图会改变采样偏移及遮挡权重。拆开几何查询法线和辐照度采样方向 |
| 查询位置 | `shaders/common/irradiance_volume.inc:56–149`：距离查询用偏移后位置，八邻居与三线性坐标用原位置 | 同一次查询使用两套空间位置；改为明确的一次偏移，邻域、插值坐标和距离测试一致 |
| 偏移尺度 | `IrradianceGrid::SurfaceBias()` 为实际最小格距的 0.1 倍，同一值同时用于法线与视线方向 | 实际格距 2 m 时，合成偏移最大可达 0.4 m。取消两种偏移的隐式耦合与固定格距倍数 |
| 距离矩 | `LightingBakeGpuProcessor::Impl::PrepareCoefficients()`：每个 cubemap 像素仅向四个八面体 bin 双线性投点 | 不等于参考角度核，但尚未证明这是当前漏光原因。先作独立几何与质量对照；生产替换必须同时满足第 5.3、6.4 节 |
| 重定位 | `RelocateIrradianceProbe()`：只有最近正/背面，近墙时沿最近正面反方向移动，逐轴夹紧 | 缺少最远正面候选和方向约束；逐轴 0.45 格距不是参考椭球约束。替换整个候选生成与接受规则 |
| 有效性 | `editor_lighting_bake.cpp`：背面比例阈值 0.25，元数据 w 为有效性 | 补齐几何分类；保留最终位置捕获后再判定的要求。不把 SDK 的“远离几何，暂不更新”优化等同于几何无效 |
| 权重与归一化 | `IrradianceProbeWeight()` 已有三次 Chebyshev、0.05 下限、小权重压缩及归一化 | 这些并非全部是自造简化，参考 SDK 也保留类似逻辑。不能把删除 0.05 当作已证实的修法 |

当前格距是 `bounds.extent / counts`，不是 Inspector 请求值；所有诊断必须打印实际格距。
当前重定位后还有正式捕获，不能把问题描述成“完全没有重抓最终位置”。

### 2.2 现有测试没有证明薄墙不漏光

`tests/integration/rendering/test_forward_transparency.cpp:4492` 已有 `ForwardIrradianceThinWall`：
两个 6 × 3 × 6 m 密闭房间、0.1 m 中隔墙、0.3 m 外墙，只有一侧有发光板。

现有 `ReportsCorrespondingPartitionSamplesWithoutAnAcceptanceThreshold` 会输出亮侧 E、暗侧 E
和比值，但仅要求亮侧大于零、暗侧有限。**它是观测用例，不是漏光质量门禁。** 保留其原断言；
新增从本问题推导的质量用例，不改旧测试来制造“已有测试覆盖”的印象。

### 2.3 历史证据能排除一种草率修法，不能替代当前重现

已有记录：
`build/verification/r3-indirect-lighting/r3b/lattice-check/f1-visibility/verification.md`。
该记录针对后来被撤回的统一网格候选，不是当前恢复的 DIRV v3。

- 该候选的一个问题点，8 个邻居均未触发 0.05 下限，三次 Chebyshev 值约 0.183–0.979。
- 该点约 99.1% 的 E 来自外部探针；整幅新增能量中约 96.93% 经过非下限路径。

所以“删除下限／再压小权重”没有充分依据；这份历史结果不证明当前夹层的具体根因。
当邻居 E 全部偏亮时，把所有权重一起缩小再归一化，也不能获得正确的暗区。

现有用户截图记录在
`build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/visual-feedback.md`，
尚缺对应的固定相机、世界坐标及漫反射/镜面分量读数。单个暗预览球不代表该表面实际使用的八邻居。

## 3. 研究取舍：采用 DDGI 主链，借鉴 APV 的空间隔离，不重做整个 GI 平台

| 成熟路线 | 对本问题的价值 | 本次决定 |
|---|---|---|
| RTXGI-DDGI：方向距离矩、可见性插值、重定位、分类 | 与当前管线最接近，能逐环节对照源码和构造反例 | 主参考；补齐适用语义，不照搬其编码、动态更新和资源管理 |
| Unity APV：探针有效性、Virtual Offset、局部密度、Rendering Layers | 说明“样本来自哪一侧”与“附近是否有样本”是独立问题；偏移和膨胀也可能引入漏光 | 用于第 7 节的支持不足分支；不先塞一套层系统或无效值膨胀 |
| Unreal Volumetric Lightmap：几何附近增加密度 | 成熟体积采样也受薄墙和空间分辨率限制 | 用作分辨率限制的交叉证据，不把换成体积纹理视为解决方案 |
| SSAO / 屏幕空间遮蔽 | 能改变画面接触暗部，不能纠正烘焙跨墙传光 | 不用于此修复 |
| Lumen / SDF / 运行时射线可见性 | 能提供更直接的几何约束，但涉及新的场景表示、平台和生命周期 | 本方案不作为前置；若确需扩大架构，提供反例和成本再决策 |

参考资料与版本见第 11 节。成熟算法提供可核查的合同，不提供本项目的自动验收结论。

## 4. 第一片交付：先快速定位，不等整个工程重烘

### 4.1 第一次检查的产物

先复用 `tests/integration/rendering/test_lighting_bake_gpu.cpp` 的 `LightingBakeGpu` fixture，
验证生产 processor 的统计、距离矩、有效性和必要成本；已有独立不变量及
`LaterRoundsDoNotComputeGeometry` 保持。真实捕获与最终表面查询再复用 Forward fixture。
两者各自验证所属环节，不在 Forward 内再造一份 processor 测试设施。

所属已有目标为 `duct_test_vulkan_resource_contract` / `duct_test_d3d12_resource_contract`，
以及 `duct_test_forward_transparency` / `duct_test_d3d12_forward_pipeline`。
新增的 Forward 用例名是**计划名，当前尚不存在**：

- `ForwardIrradianceVisibility.*`：少量捕获、合成 atlas 和生产查询；不进行全场景多轮烘焙。
- `ForwardIrradianceVisibilityBake.*`：确认首个失败环节后，才运行小场景完整烘焙。

第一片只需要控制台摘要和一个小 JSON，放入
`build/verification/irradiance-visibility/`。每个固定点最多记录八邻居，不全帧逐像素导出，
不另建诊断应用、构建树或复刻一份采样器。

在现有 GPU fixture 内增加仅测试使用的有限读回入口：测试 shader 包含生产
`irradiance_volume.inc`，以测试编译开关导出必要中间量；正常产品 shader 不带运行时诊断状态。
若现有读回已能取到某字段，直接复用。不为每个字段增加一个测试程序或新公共渲染 API。

每条摘要回答：`capture / pose / moments / query / support` 哪一环首先违反独立预期。
保留后续异常，不把“第一个失败”误写成唯一根因。

### 4.2 三个小场景，先做最有判别力的配置

1. **薄墙双室**：复用现有封闭双室几何、发光板、黑环境和线性 HDR 读回。
   取中隔墙暗侧、暗室地面、亮室对照点。先固定实际格距 1 m、零网格相位；
   之后只补 0.5 格相位和实际格距 0.5 m，区分对齐偶然性与密度问题。
2. **真实空气夹层**：新增由不透光闭合 slab 围成的 2 × 2 × 0.2 m 空气腔，周边封闭，
   腔内范围 x/z=(-1,1)、y=(-0.1,0.1) m，slab 厚 0.1 m；腔内没有光源。
   板中心为 (0,0.8,0) m、尺寸 1 × 1 m、朝下、L=16，位置/强度在封闭和开口间不变。
   取内地面中心 P0=(0,-0.1,0)、偏心点 P1=(0.4,-0.1,0)、靠边点 P2=(0.8,-0.1,0) m；
   判内外/线段时只沿空气侧移入几何 epsilon，
   不把 receiver 本身与查询偏移 q 混为一谈。
   诊断格的名义 bounds 为 [-2,2]³ m、counts=(4,4,4)，未重定位中心 y 为 ±0.5、±1.5 m；
   bounds 整体平移 (0.5,0.5,0.5) m 后有中心 y=0。快速查询先用已知位置构造有/无腔内支持，
   完整 bake 再按实际重定位结果分组，不能预设某个相位必然有效。
   这是两个不同能力检查，不能只保留容易通过的一个。
3. **开口对照**：移除夹层顶板中 x/z=(-0.5,0.5) m、贯穿板厚的窗口，接收点及发光板不动。
   P0/P1 是开口直接受光正对照，独立面积积分必须先确认 E_ref>0；P2 是仍被遮挡的负对照。
   对 P2，连向发光板的射线在顶板下表面 y=0.1 m 的 x 范围为 [0.5111,0.7333] m，
   完全在窗口之外，直接入射 E_ref=0。不能要求它开口后直接变亮或除以自己的零参考值。
   独立求交同时检查窗口上下表面，其他材质、强度、格距和曝光不变。

墙体先用闭合、朝向正确的 OPAQUE 网格；单独增加双面闭合物体和单张双面薄片各一个几何用例，
不把它们混进第一张能量结果。MASK/BLEND 使用现有合同回归。

### 4.3 无完整烘焙的四步检查

**A. 命中符号和距离。** 对已知 slab 内外点抓少量立方体面，按独立射线–盒求交检查首次命中、
径向距离和正背面。CPU 只负责解析几何真值，不重建一套 GI baker。
闭合物体切换材质双面属性，不应改变几何命中朝向；薄片用例不得被误解释为封闭实体。

**B. 重定位。** 用上述几何生成统计输入，检查起点、候选位移、最终量化位置及其内外状态。
输出最近正面、最近背面、最远正面的距离/方向和背面比例。
分别构造近单墙、窄缝两墙、实体内部、无命中四种情况；不能只测一条轴。

**C. 距离矩。** 使用能解析首次命中的方向场，包括“近墙与远背景交界”。
分别按现有核和候选角度核的定义，用独立双精度计算检查各自的生成值、atlas 边界及采样值，
再用更密的球面积分量化角分辨率误差。参考计算不共享 GPU 的系数表，
高密度积分方向和查询方向包含非 texel 中心。是否更能阻止漏光，仍由 D 的几何真值和实际 E 对照决定，
不能因为现有核的矩不同于候选核就判现有核失败。

**D. 查询与支持。** 给实际生产查询提供可控 E 和距离 atlas，检查原位置、偏移位置、邻居索引、
三线性系数、μ、m2、可见性因子、归一化权重及最终 E。
对每个实际重定位探针，独立计算“接收点空气侧到探针”的线段是否穿过 slab，标记同侧可见支持数。
这是真值标签，不能用被测 Chebyshev 值反过来定义“可见”。

测试专用精确线段遮挡替换只用于回答“若邻居选择正确且遮挡准确，剩余误差有多少”，
不作为临时生产修复，也不把其黑色结果当成最终产品通过。

### 4.4 固定记录字段

每个问题点保留以下信息即可，不建立全编辑器遥测：

```text
scene / backend / sourceRevision / shaderPackage / bakeQuality
sampleId / receiverEntity / worldPosition / geometricNormal / shadingNormal
cameraPosition / actualSpacing / gridPhase / normalBiasMeters / viewBiasMeters
neighbor[0..7]: gridIndex / finalProbePosition / valid / geometryVisible
               mean / secondMoment / queryDistance / trilinear
               visibilityFactor / normalizedWeight / irradianceContribution
result: diffuseE / directRadiance / specularIndirect / sameSideSupportCount
```

需要屏幕验证时再补固定相机、目标标记和像素位置。不能只保存“这里看着亮”的截图。
`Indirect Only` 仍可能包含镜面间接光；漫反射实验须黑环境、无局部反射探针、关闭直接光，
采用现有 fixture 的已知材质因子从线性 HDR 还原 E，不以曝光后的 RGB 判漏光。

## 5. 替换合同：不是把 SDK 代码逐字搬过来

### 5.1 几何信息与材质着色分开

- 捕获继续双面光栅化；几何命中保存真实正背面，不能因材质 `doubleSided` 改写符号。
- 材质自身的双面着色、MASK 丢弃和 BLEND 下方不透明距离合同保留。
- 背面比例只是基于朝向的内部判据，有闭合/一致朝向假设。单片背面不等于实体内部。
  闭合双面物体和开放薄片必须分别通过；若它们不能由现有几何合同区分，先提交最小反例，
  再决定是否增加独立几何用途标记，不能擅自添加材质/UI 字段或恢复“全部正距离”。
- 统计保留当前 cubemap 的立体角权重；NVIDIA 固定射线计数与这个估计器不完全相同，
  对已知几何验证 0.25 阈值的实际结果，不能以常量相同声称分类等价。

### 5.2 一次查询用一套空间约定

定义 `q = p + geometricNormal * normalBiasMeters + towardCamera * viewBiasMeters`。
法线和视线均归一化，`towardCamera` 明确为表面指向相机，不能直接照抄 SDK 相反方向的参数名。

- q 用于邻域选择、三线性坐标和探针距离比较；实际探针位置包含最终重定位量。
- 几何法线参与偏移和遮挡侧约束；受法线贴图影响的方向仅用于 E 的方向查询及原有材质着色。
- 不改变现有 E 单位及消费者的 E/π 约定，不照搬 RTXGI 的 gamma、距离二倍缩放或辐亮度解码。
- 体积“是否拥有该接收表面”与插值坐标钳制是两回事。首选以真实 p 判所属范围，
  q 在该体积内求邻域并钳制；边界内外、counts=1 轴及天空扩展一格都需明确测试。
  该项替换目前仅法线偏移的 `IsInsideIrradianceVolume`，须连同旧边界回归一起验收。
- 漫反射网格与天空网格仍各自计算索引，不能以“统一查询位置”为由重新合并两张网格。

**本方案的待验证初始参数**：normal bias 0.02 m、view bias 0 m；独立于格距。
这是提出的新候选，不是已有测量结论，也不是照搬 SDK 默认值。先以零视线偏移消除漫反射
随相机变化的来源。先作为渲染域单一配置传入 CPU/GLSL/HLSL，不新增 Inspector、场景字段或资产迁移。
候选必须同时通过自遮挡、薄墙和开口照明；不过就继续定位误差，不能通过无边界扫描偏移值选一张好图。
最终采用值、适用几何尺度及独立依据必须随实现记录，未通过前不能宣称产品默认值已定稿。

### 5.3 距离角度核先证明收益，再决定生产替换

参考候选定义：输出方向 ω，输入方向 ωi，权重为 `max(dot(ω, ωi), 0)^p * solidAngle_i`；
对归一化命中距离 d 分别累计 `w*d`、`w*d*d`，除以权重和。
初始指数 p=50，来源为参考 SDK 的默认参数；距离仍归一化到 Duct 当前 Dmax，保持资源单位自洽。

先在少量探针/方向上建立完整参考，不把全扫描接入默认 Bake。进入生产替换须同时满足：

1. 固定捕获、重定位、查询和参数，只替换距离生成时，当前核在独立遮挡反例上存在可重现误差，
   候选核确实降低相应漏光且不破坏开口受光；不是只把 μ/m2 改成与 SDK 相似。
2. 正式候选符合声明的核或给出有界误差，完成第 6.4 节旧 GPU／新 GPU 成本对照。
3. 若候选没有质量收益，不实施这项替换，继续定位其他环节；若质量有效但成本退步，先优化或
   提交质量/耗时取舍，由用户决定，不能以“成熟算法必需”为由自动接受。

生产实现优先沿现有 processor 复用按分辨率准备的方向、权重和受控邻域；与场景无关的角度权重
不在每颗探针重新计算。分块加载和有界系数表由实际工作量选择，不强制某种缓存或新增管理器。
若使用角度邻域截断，明确舍弃权重及 μ/m2 误差界，并对墙边方向反例验证。
全积分只作为小规模参考，不能先把朴素全扫描上线，再把提速留作后续任务。

成本必须明算：64 面分辨率有 6 × 64² = 24,576 个输入，14² = 196 个输出方向；
朴素全配对每探针 4,816,896 次权重求值，当前四投点约 98,304 次，数量比 49。
按既有 1,836 个 GI / 1,090 个外圈探针及当前几何计算次数，贡献项由 332,759,040 增至
16,305,192,960；这是工作量推算，不是耗时倍率。禁止预存每探针全配对巨表；共享表也计入
准备时间与峰值内存。修复后只保留通过质量/性能验收的生产规则，不留旧核产品回退开关。

### 5.4 重定位补齐候选信息和空间约束

- GPU 统计补最远正面距离/索引；CPU 从同一方向表还原方向。现有 32 字节/探针读回的
  float4.w、uint4.w 可容纳这两个字段，保留现有 faults.z，不新增一套读回队列。
- 实体内部：向最近背面逃逸；近墙：选择远离最近正面、朝向可用空间的候选；安全空旷处允许回归格心。
- 全位移满足 `length(offset / spacing) < 0.45`，替换逐轴夹紧。边界按最终 FP16 量化值检查；
  不允许量化后的点落回实体或违反位移约束却仍标 valid。
- 候选不能仅因“最远方向”而被认为不会穿墙；以候选步长和首次命中距离约束，最后位置捕获复核。
  外部起点的移动路径需在几何反例中证明不穿障；内部逃逸单独判定，不能套外部路径规则。
- 参考 v1.3.7 近墙分支中，farthest distance 的处理与最终 offset 表达式存在值得核查的不一致；
  本方案不把其注释当穿墙安全证明，也不照抄该表达式。目标以几何真值、明确步长和空间界为准。
- 不盲增重定位轮数。保留现有两次更新；没有安全位移候选时，保留原有效位置。
  是否无效由最终位置的几何分类决定，不能由“没有移动”或“没达到理想离墙距离”决定。
  最终仍在实体内部的点才按几何规则排除；由此造成的真实支持不足进入第 7 节。
- 必测窄缝内有效但无法达到理想间距的点：0.2 m 空气腔中心离墙 0.1 m，格距 0.5 m 时
  当前理想前方距离为 0.125 m。不能为了这个目标丢掉腔内有效样本；开口受光仍须保留。

### 5.5 最终位置捕获、几何有效性与烘焙发布绑定

更新 offset → 量化到实际存储精度 → 在该位置正式捕获 → 判有效性并生成距离矩/E → 完整发布。
任何来自移动前的统计不得为移动后数据背书。已有正式捕获流程尽量直接复用。

`probeData.w` 继续表达几何有效性，不复用为 SDK 的空旷区域更新优化开关。
特别是独立天空扩展网格，不能因附近没有表面就全部标无效。
有效且 E=0 的暗探针必须保留 valid=1，不能与无样本混淆或被剔除。

保留 Preview 32 / 2 轮、Final 64 / 3 轮的当前运输合同，不把能量迭代轮数与重定位轮数混为一谈。
每轮只读取完整上一轮 E，取消/失败不发布半成品；保留现有 GPU retirement 和有界批处理。

### 5.6 烘焙流程与提速成果保持不变

本次改数学规则及必要参数，不重写捕获调度、队列同步、导出或反射处理流程。
沿现有 `StartIrradianceCapture()`、`Processing()` 和 `LightingBakeGpuProcessor` 保留：

- 重定位 16² / 72 面每帧、预览 32² / 36 面每帧、正式及外圈 64² / 12 面每帧；
  不通过改分辨率、减样本、减轮数或减少每帧面数取得性能“通过”。
- 三个在途批次，各自按真实提交退休复用；`ReadyForBatch()` 不等待 CPU 清空全部统计。
  最后一面与后续计算继续在同帧图依赖内接续，不增加逐探针 CPU 等待。
- 每探针统计仍为 32 字节，每批一次连续复制/读回；新增 farthest front 使用既有空闲字段。
  几何真值 oracle 只在测试中使用，不进入生产逐探针/逐像素 CPU 查询。
- 距离、天空和几何元数据仍只在必要轮次生成；GI 后续反弹保持 `includeGeometry=false`，
  仅检查辐亮度错误/进度。外圈 64² 捕获仍跨预览/正式档复用，不额外重抓。
- 同尺寸/操作的 processor、固定系数和共享 shader 继续复用；完整上一轮 atlas 留在 GPU，
  下一轮使用现有 GPU mirror/Clone，不恢复原始 cubemap 的 CPU 读回、卷积或重新上传。
- 完整档发布、预览可用状态、取消/失败与资源退休维持现有合同；诊断读回不进入正常 Bake。

源码依据：`editor_lighting_bake.cpp` 的 `Processing/StartIrradianceCapture/StartIrradianceTier`，
`lighting_bake_gpu_processor.cpp` 的 `AppendProcess/AppendReadback/ReadyForBatch`；
既有测试 `LightingBakeGpu.LaterRoundsDoNotComputeGeometry` 和批次/导出生命周期用例继续有效。
若修复确实需要突破任一项，提交因果证据和增量成本，取得决定后再改变流程。

## 6. 验收：物理真值、质量阈值和原有回归分开

以下是本方案提出的**新增验收**，不是现有测试已经证明的指标。

### 6.1 先证明输入和空间关系正确

- slab 首次命中、正背面、接收点内外、线段穿墙由独立几何判定。
- CPU 数学重定位检查使用独立约束与反例，不照实现填 expected。
- 归一化 μ/m2 对照其所声明核、同捕获方向的独立双精度离散积分：FP32 积分先限定绝对误差 1e-5；
  存储/采样另计 FP16 舍入，连续方向参考另计有限角分辨率误差。
  误差界分别列出；不能拿最终烘焙漏光量反推容忍值。
- 固定 p 和几何法线，旋转相机，view bias=0 时邻居、几何权重和 E 查询输入应相同；
  实际屏幕比较要匹配世界点，不能比较两个不同像素命中的位置。
- 改变法线贴图时允许方向辐照度/BRDF 改变，但 q、邻居及几何遮挡输入不能跟着改变。

### 6.2 封闭应黑、开口应亮

密闭空气腔无光源、墙体不透射，物理漫反射 E=0；用这个事实判暗侧，不用另一侧同样可能有错的 E
作为唯一真值。开口控制采用已知发光板，使用独立几何和面积积分计算直接入射辐照度：

`E_direct = integral_panel L * visibility * max(cos(receiver),0) * max(cos(panel),0) / r² dA`。

黑吸收周边的直接控制先验证该积分与生产捕获；接收面的 E 用独立读回或已知 BRDF 因子还原，
不把零反照率的显示黑色当作 E=0。P0/P1 为正对照，P2 的直接入射应为零。
常规反射材质的完整烘焙再验证隔墙、夹层及亮区保真；此时开口 P2 可以收到反弹光，不能仍要求总 E=0。

建议本次质量门槛：

- 对 P0/P1，密闭 E 的亮度不超过各自独立开口参考 E 的 1%；绝对量与比值同时记录。
  P2 的密闭/黑吸收直接控制，用 P0 的正参考作为固定归一化尺度，限值同为 1%，
  明确这不是 P2 自己的受光比例。其他点也必须先声明非零参考，禁止除以零或临时换分母。
- P0/P1 开口直接控制的 E 与各自独立积分相差不超过 10%，防止“全部压黑”；
  参考积分需先收敛到 0.1% 内，并确认 E_ref>0。
- 对照亮区不能通过降低发光强度、材质反照率、天空强度、曝光或 AO 取得暗区通过。
- 关闭/打开通路、两种格距及半格相位必须使用同一组算法参数，不能每个场景单独调参。

1% 与 10% 是提出的工程质量目标，不是从旧观测倒推的已批准门槛。
若独立分辨率实验显示达不到，报告实际误差和限制，由用户决定接受范围或采用第 7 节扩展；
不得直接放宽门槛。旧 sky/反射/闭室测试原断言保持。

### 6.3 用户画面的最终对应

只在自动用例有因果结论后，请用户在临时小场景确认封闭/开口各一个固定视角。
原问题工程先只读定位实体、材质、墙厚、空气间隙、相机和受影响世界点，不改资产、不原地重烘。
若需原场景新 bake，另行确认输出及保存位置；不复制整个工程。

尚未取得原图对应点时，可以报告小场景修复通过，不能说用户原夹层已经验收。

### 6.4 性能以旧 GPU 对新 GPU 验收，不回退到 CPU 基线

历史锚点来自 `docs/plans/gpu-lighting-bake-plan.md` §14.1 及其原始验证记录：
正常 Release Vulkan、1,836 个 GI 探针、1800×1275 窗口，完整 Bake 为 **107.689686 s**。
当时 120 s 总时长门槛通过，P99 50.5154 ms 欠账由用户接受暂留；D3D12 整场 Release 未测。
历史记录不代替当前候选对照，不把距 120 s 的余量当作允许退步预算，也不重开 P99 优化。

**先做短对照，后做一次最终产品确认：**

1. 改动前用现有 processor fixture 保存当前 GPU 路径的基线；正式成本准入使用既有
   `release-msvc-vcpkg-ninja` / `build/release-msvc-ninja`，Debug 只作功能/早期成本排查。
   候选使用相同输入、后端、编译档、
   捕获尺寸、批量、有效性布局和采样数重复。至少覆盖受改的重定位统计、32²/6 颗、64²/2 颗
   首轮处理，以及受改的 geometry-free 后续轮路径；未改的反射核不另做速度矩阵。
2. 预热后每个受影响工作包先做三次短重复，记录中位数和范围；旧/新都记录从六面 GPU 输入已就绪
   到输出 GPU 可用的时间、相关 GPU timestamp、CPU 准备、读回字节、批次等待和峰值临时内存。
   系数/processor 首次准备另外计时计内存，不能藏在预热里。无并行构建或 GPU 采集，禁止逐帧打印扰动计时。
3. 复用现有构建树先测基线再测候选。确需交错对照时，仅在 verification 保留必要旧产物，
   不复制工程、不另建树、不在产品保留旧核开关。测试读回验算在计时区间外，必需搬运仍计入。
4. 出现可重复、超出同条件重复波动的耗时退步，或新增背压/明显内存增长，先优化或提交
   质量收益与增量成本给用户决定；不能以“比旧 CPU 快”或“仍低于 120 s”自行接受。
   小包检查只证明受改环节，不能据此承诺全场景仍为 107.690 s。
5. 质量、短成本检查和接线稳定后，再请求用户协助一次正常 Release 完整 Bake，使用明确获准的
   验证工程及输出位置。固定旧记录的场景、格距、探针数、档位、窗口、机位、呈现与 validation 条件，
   关闭详细 trace/CSV；记录总时长、阶段时长、完整帧数据及可用的背压指标。
   条件不同则只报绝对时间，不能声称相对原结果无退步。若确需新的同条件完整基线，再说明缺口并征得同意。

不恢复已退役 CPU baker，不跑全套 benchmark，不为本任务重做 C1/C2 或 P99 优化。
最终完整 Bake 尚未获准/执行时，交付必须保留端到端性能未验收这一缺口。

## 7. 必须提前规定的分叉：没有同侧样本，或距离矩仍放过遮挡

这两个结果会改变架构方向，不能埋在“剩余已知问题”里。

| 实际证据 | 结论 | 下一步首选 |
|---|---|---|
| 捕获/重定位/查询输入违反几何真值 | 当前实现错误，不能先归咎密度 | 按第 5 节修对应环节，用同一反例复验 |
| 存在同侧样本；精确线段遮挡查询能通过，距离矩查询仍漏 | 距离统计/可见性近似不够，而不是样本不存在 | 按第 5.3 节比较现有核与候选核；候选须有质量收益并通过第 6.4 节成本检查，仍失败则提交方向分辨率与几何隔离对照 |
| 八邻居没有同侧有效探针；加入一个腔内样本后开口控制恢复 | 当前空间表示缺少支持 | 优先局部密度/区域隔离；禁止仅返回黑色或借墙外 E 当完成 |
| 同侧支持和精确可见性均正确，capture E 已错 | 光在捕获/运输阶段进入了错误空间 | 检查直接光、材质、上一轮 GI 和捕获状态；不能继续修改最终插值掩盖它 |

对“支持不足”的最小判别实验：保持墙、光、相机不变，只改变现有格距与格心相位，
用几何 oracle 记录腔内支持数；对比封闭/开口 E。它验证机制，不是要求用户把全场景永久加密。
若最低允许格距仍无法提供支持，或达到支持必须把全局探针数大幅拉高，直接记录资源量与失败反例。

**推荐的扩展顺序**：能用现有独立体积约束隔离时，先验证该能力的真实消费方式；
当前若不能同时选择/组合局部体积，则不得伪称已支持。此时提出局部细分及区域归属的明确数据合同，
以 APV 的局部密度/层隔离作参考，单独批准必要的作者数据、格式和产品接线。
显式运行时几何可见性作为更大成本的后选，不先引入 SDF/BVH 平台。

第 4 节就要跑出这条分叉，避免补完整条 DDGI 后才发现其无法表达目标夹层。
若进入扩展决策，本方案的结果是“根因和下一步已确定，产品修复未完成”；不得交付半套简化版为稳定结果。

## 8. 执行顺序、文件和每片交付

取得实施授权后，按以下依赖连续推进已具备证据的工作；阶段结果不自动增加一轮审批。
只有第 7、10 节列出的范围/合同/成本决定，以及用户窗口操作，才暂停其依赖部分。

### A. 首先给出可复现的因果结果

在现有目标内完成第 4 节快速检查，保存 baseline 的小 JSON、关键几何、实际参数和首个失败环节。
先跑一个后端；必须实际选中并执行测试，SKIP、零测试或仅构建成功不算证据。
最小首交付是“哪一类反例失败、哪项独立事实被违反”，不等完整 bake，不开 Editor 让用户反复猜。
在修改生产 shader/processor 前取得第 6.4 节受影响工作包的旧 GPU 短基线，不为此先跑全场景 Bake。

### B. 替换查询与几何合同

处理真实命中符号、几何法线/方向分离、一次偏移位置和独立米制偏移。
单片完成相应新失败用例转绿；正常着色、MASK/BLEND、边界与 sky 回归保持。
若遇开放薄片的分类合同冲突，按 5.1 提交具体几何反例后决定，不用 silent fallback。

### C. 修正重定位/分类；距离核按证据准入

按已定位反例补 farthest front 统计、候选规则及椭球约束；保留无法安全移动的原有效点。
验证最终 FP16 位置的正式捕获、几何有效性与 E/geometry 同位置。
距离核先按第 5.3 节作质量对照，收益成立且第 6.4 节短成本检查通过后才替换；
没有收益则不做该项，不能仅凭“原实现简化”强制换核。删除实际被替换的错误规则及过时解释，
保留正确的高效实现，不留产品旧核回退开关。

旧重定位测试中的逐轴 clamp 和空旷处原地不动是旧合同，可能需要明确修订；
列出每个变更断言与本方案对应依据，不能只调整 expected 使新实现通过。
`python tools/check_test_edits.py` 的结果随交付逐项解释。

### D. 接入失效与发布，再跑小场景完整运输

通过现有 `CaptureLightingBakeInputs()` 的输入身份加入烘焙算法语义修订及有效算法参数，旧产物显示过期，
反射探针沿现有 GI 输入/内容依赖失效。不要再造 hash 体系，也不把旧 bake 静默当成新结果。

当前 DIRV 为 **v3**，漫反射格心网格与独立天空扩展网格保留。若 atlas/元数据布局不变，
不因改算法就升级为 v4；历史统一网格 v4 曾被撤回，不能复活。
若第 7 节确需新持久数据，先作格式/迁移决定，不把它藏在实现细节里。

运行完整小场景 bake、取消/失败/不完整轮次发布相关回归；不重烘原验收工程。
最后用两个后端证明同一目标结果，补第 6.3 节用户画面对应，以及获准后的第 6.4 节完整性能确认。

### 文件触达表

| 所属职责 | 已有入口；必要相邻修改 |
|---|---|
| 产品烘焙管理 | `editor-app/app/product/editor_lighting_bake.cpp`；统计消费、阶段、最终位置捕获 |
| 输入身份与冻结 | `editor-app/app/product/editor_lighting_bake_inputs.cpp`；算法语义修订，保持 FrozenLightingScene |
| 捕获与运行时查询参数 | `shaders/scene_renderer/scene.frag.hlsl`、GLSL 对应入口；`shaders/common/indirect_lighting.inc`、`irradiance_volume.inc` |
| uniform 接线 | `engine/rendering/pipelines/forward/forward_frame_uniforms.h`、`shaders/scene_renderer/irradiance_volume.glsli` / `.hlsli`；独立偏移及所有真实消费者 |
| 重定位计算 | `engine/rendering/render_assets/environment/irradiance_probe_relocation.h` / `.cpp` |
| GPU 积分和统计 | `engine/rendering/render_runtime/lighting_bake_gpu_processor.cpp`；`shaders/render_runtime/lighting_bake.comp.hlsl` / GLSL 对应入口 |
| 资源几何与边界 | `engine/resource/resource_types/irradiance_volume_resource.h` / `.cpp`；移除失效的固定偏移推导，保留网格/格式合同 |
| 已有单测 | `tests/unit/rendering/test_irradiance_probe_relocation.cpp`、`tests/unit/resource/test_irradiance_volume_resource.cpp`、`tests/unit/editor_app/test_editor_lighting_bake.cpp`；按实际消费者补同域测试 |
| GPU 行为与成本验证 | `tests/integration/rendering/test_lighting_bake_gpu.cpp` 优先承担 processor 数值、统计、生命周期和短成本检查；`test_forward_transparency.cpp` 承担真实捕获与最终查询；两个后端共用断言 |
| shader 产物 | GLSL/HLSL、SPIR-V/DXIL、`shaders/shader_packages.ductshader` 按既有编译/封装合同同步；validator 不替代生成 |
| 模块合同 | `docs/architecture/01-core/03j-render-runtime.md`、`03l-render-assets.md` 受影响正文；已批准后才把计划写成当前能力 |

这是职责范围，不是要求每个文件都改。实施前重新核查当前 diff 与调用者，避免覆盖主线程工作。

## 9. 运行入口：短检查先行，完整 bake 后置

本轮未执行以下构建/测试；以下为实施入口。使用已经配置的官方 GPU 树，不新建构建树。
若树尚未配置，沿现有 GPU preset 配置，并先确认没有其他线程正在构建同一树。
先选一个可用后端完成快速归因，另一后端用于相同候选的最终回归；不要求第一片先跑完整双后端矩阵。

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_vulkan_resource_contract duct_test_d3d12_resource_contract

# 先复用 processor 的已有真实入口；新增统计/距离/成本用例也放在这个 fixture。
$processorVk = '.\build\debug-msvc-ninja-gpu\tests\integration\rendering\duct_test_vulkan_resource_contract.exe'
$processorDx = '.\build\debug-msvc-ninja-gpu\tests\integration\rendering\duct_test_d3d12_resource_contract.exe'
$env:PATH = "$PWD\build\debug\vcpkg_installed\x64-windows\debug\bin;$PWD\build\debug\vcpkg_installed\x64-windows\bin;$env:PATH"
& $processorVk '--gtest_list_tests' '--gtest_filter=LightingBakeGpu.LaterRoundsDoNotComputeGeometry'
.\tools\run_with_watchdog.ps1 -- $processorVk '--gtest_filter=LightingBakeGpu.LaterRoundsDoNotComputeGeometry'
.\tools\run_with_watchdog.ps1 -- $processorDx '--gtest_filter=LightingBakeGpu.LaterRoundsDoNotComputeGeometry'

# 需要真实捕获和表面查询时，再构建/运行 Forward 对照。
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_forward_transparency duct_test_d3d12_forward_pipeline

$vk = '.\build\debug-msvc-ninja-gpu\tests\integration\rendering\duct_test_forward_transparency.exe'
$dx = '.\build\debug-msvc-ninja-gpu\tests\integration\rendering\duct_test_d3d12_forward_pipeline.exe'

# 新用例实现后，先列出确认非零；以下过滤器不是当前已有测试的声明。
& $vk '--gtest_list_tests' '--gtest_filter=ForwardIrradianceVisibility.*'
.\tools\run_with_watchdog.ps1 -- $vk '--gtest_filter=ForwardIrradianceVisibility.*'

# 有因果结论后，再跑小场景完整 bake；第二后端使用同一组用例。
.\tools\run_with_watchdog.ps1 -- $vk '--gtest_filter=ForwardIrradianceVisibilityBake.*'
.\tools\run_with_watchdog.ps1 -- $dx '--gtest_filter=ForwardIrradianceVisibility.*:ForwardIrradianceVisibilityBake.*'
```

当前可用的薄墙观测过滤器是
`ForwardIrradianceThinWall.ReportsCorrespondingPartitionSamplesWithoutAnAcceptanceThreshold`。
其五分钟是测试内部截止，不是承诺运行时间；不把它当作第一步的快速检查。

第 6.4 节正式短成本检查在**既有** Release 树具名构建相同 processor 目标：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-msvc-vcpkg-ninja --target duct_test_vulkan_resource_contract duct_test_d3d12_resource_contract
```

对应程序在 `build/release-msvc-ninja/tests/integration/rendering/`；运行时使用共享 vcpkg 的
`x64-windows/bin` Release DLL 路径，不能沿用 Debug DLL 优先的环境。成本用例复用 fixture，
实施后先核实其真实过滤器和执行状态；这里不虚构尚不存在的 benchmark 命令。

已核实的单测目标：重定位属于 `duct_test_material`，体积资源属于 `duct_test_environment_resource`，
产品烘焙管理属于 `duct_test_editor_utility_pane_integration`。只选本次受影响用例及原有直接回归，
不跑全编辑器、全套 benchmark 或 CPU baker 对比；第 6.4 节的旧 GPU／新 GPU 定向成本检查属于本任务。

仓库目前没有已核实的统一 shader 生成脚本。按 `shaders/README.md` 的编译参数和 manifest
记录的 producing compiler 重编受影响阶段，再同步 manifest；不得虚构生成 target，或用当前
DXC 覆盖不同 producing compiler 的图形阶段而不处理工具链/版本合同。验证入口为：

```powershell
python tools\validate_shaders.py --root .
```

代码交付执行 AGENTS.md 要求的三项全仓门禁、适用 shader 校验、`check_test_edits.py`、
`git diff --check`。架构 front-matter/目标声明若实际改变，再执行相应 archmap 流程。

GPU 用例若需窗口，由测试自有窗口运行；不接管用户鼠标，不关闭用户正在使用的 Editor。
没有 GPU/窗口权限或后端不可用，就报告具体缺证，不能把 SKIP 记作通过。

## 10. 交付与停止条件（2026-10-28收口）

- **当前交付**：按已记录的验证范围交付引擎能力，不要求先完成整张Sponza灯光作者配置。
- **提交顺序及依赖**：A默认Debug窗口（依赖既有hover修复）→B离屏主图像可用性→
  C原生Open文档切换时序→D完整GI产品主线。D将spacingScale及其旧组件迁移、长路径发布支持
  一起交付，不恢复撤回的中间版本；相应测试、文档和shader产物与实现同组。
- **保留限制**：未覆盖范围、一般接缝、原整场景问题点、端到端/峰值及未接受性能增量
  继续标为未验收；1m密度失败和OBS/Vulkan loader零告警检查失败保留。
- **停止条件**：两份现有记录更新并按最后授权完成A/B/C/D分批提交后结束；不追加测试、
  Bake、算法/配置修改，不推送、清理或操作用户Editor。

早期§10缺口记录（历史状态，保留追溯，不是当前待办）：

摩擦/缺口：当前截图缺精确世界点与分量读回；候选距离核无质量收益/性能实测；
新质量门槛和偏移值仍待验证。第一片补因果证据和当前 GPU 成本基线，不能以测试通过或单张暗图替代。

## 11. 可核查来源

### 外部一手资料

1. [RTXGI-DDGI v1.3.7 发布](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/releases/tag/v1.3.7)：固定比较版本。
2. [Irradiance.hlsl](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/v1.3.7/rtxgi-sdk/shaders/ddgi/Irradiance.hlsl)：偏移、邻域、距离权重及归一化；0.05 下限确实存在。
3. [ProbeBlendingCS.hlsl](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/v1.3.7/rtxgi-sdk/shaders/ddgi/ProbeBlendingCS.hlsl)：角度核距离矩；Duct 需适配单位，不能照抄编码。
4. [ProbeRelocationCS.hlsl](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/v1.3.7/rtxgi-sdk/shaders/ddgi/ProbeRelocationCS.hlsl)：最近/最远方向及椭球接受；具体步长表达式仍需独立验证。
5. [ProbeClassificationCS.hlsl](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/v1.3.7/rtxgi-sdk/shaders/ddgi/ProbeClassificationCS.hlsl)：几何判据与更新活动状态的区别。
6. [DDGIVolume 参数](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/v1.3.7/rtxgi-sdk/include/rtxgi/ddgi/DDGIVolume.h)：距离指数默认 50，Normal/View Bias 为独立参数。
7. [RTXGI 集成说明](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/v1.3.7/docs/Integration.md)：几何法线使用建议。
8. [RTXGI 几何配置](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/v1.3.7/docs/DDGIVolume.md#geometry-configuration)：几何厚度、密度与近似限制。
9. [Unity 6 APV 漏光排查](https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-troubleshoot-light-leaks.html)、[覆盖项参数](https://docs.unity3d.com/6000.0/Documentation/Manual/urp/probevolumes-options-override-reference.html)：有效性、偏移与 Rendering Layers 的取舍。
10. [Unreal Volumetric Lightmaps](https://dev.epicgames.com/documentation/en-us/unreal-engine/volumetric-lightmaps-in-unreal-engine)：几何附近密度与薄墙漏光限制。

### 仓库内依据

- 当前实现：第 2、8 节的源码和测试入口。
- 既有运输/资源合同：`docs/plans/batch-r3b-irradiance-probes-spec.md`，本方案实施时同步受改部分，
  不继续沿用其中对真实空气夹层的旧验收排除。
- 已有网格决定：`docs/plans/r3b-workspace-handoff.md`；保留格心漫反射网格、独立天空网格和 DIRV v3。
- 已有 GPU 流程与性能证据：`docs/plans/gpu-lighting-bake-plan.md` §14.1；
  `build/verification/r3-indirect-lighting/r3b/gpu-bake/implementation/verification.md` §10–11，
  以及同目录 `bake-profile-buffered-analysis.json`、`closeout-performance.json`。
  沿用提速后的数据流与有效历史记录，不恢复已退役 CPU 对比路径。
- 历史反例与用户画面线索：第 2.3 节两个 verification 记录。它们是调查输入，不是当前候选的通过证据。
