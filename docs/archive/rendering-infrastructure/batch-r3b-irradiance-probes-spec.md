# R3b 光照探针（Irradiance Volume）实施规格

状态补充（2026-10-25）：GPU烘焙链路及完整帧计时已实现；C1/C2经测量决定不做，没有新增提速成果。关闭详细采样后的正常Release Vulkan完整Bake为 **107.690 s（≤120 s通过）/ 完整帧P99 50.515 ms（≤50 ms未通过）/ 最大168.824 ms**。用户明确接受按本次1800×1275窗口结果暂留P99问题，当前双后端产品回归各31项通过，同源码计时/采样、数值与原物理证据有效；P99按该裁定暂留收口，门槛不变。本次不追求85 s，D3D12全场景Release耗时未测。GISkyGpuVulkan约2.008 m、1,836探针、validation disabled，72/36/12面预算及其余片5项不变。原106.212 s总耗时保留，旧Observe帧统计撤回。构建、回归与历史采样见 `build/verification/r3-indirect-lighting/r3b/gpu-bake/implementation/verification.md` §10–§11。

状态（2026-10-24）：片 1/2/3 已验收并提交 `d81ab8a6` / `1b77d822` / `8f0e3e21`；片 3b 已验收并提交 `a21b0763`；片 4/4b 视觉验收已关闭（可达空间），采用 GISkyPlaced，正常巡视无明显问题，穿墙异常按 §9 不修。提交分组见 [工作区交接 §11](r3b-workspace-handoff.md#11-提交分组)。后续依次为 GPU 卷积提速、片 5 Release 性能、影响盒与投影盒分离、需用户批准的清理。
补充（2026-10-23）：用户已将反射覆盖/全局天空镜面漏光纳入修复，并批准方向性天空可见度、DIRV 格式升级，以及保持漫反射网格不变的外侧几何采样与独立进度；见 §1.8。
修订（2026-10-22）：RHI 不支持深度→buffer 拷贝，不为 R3b 扩展；改由颜色 alpha 携带距离。

## 0. 前置与边界
- 开工前核对 main 已包含 include-boundary 修复与 gap-closure slice 6（GPU BC6H）提交；任一缺失则停止并报告。
- 依据：docs/plans/batch-r3-indirect-lighting-spec.md（D04/D05/D12/D13/D15）、docs/plans/batch-r3b-irradiance-probes-research.md（§2–§7）、docs/reference/editor-ui/scene-tool-panels.md（反射探针 UI 合同）。
- 下列 §1 裁定就是本批合同，覆盖研究文档 §7 的 R3b-Q01…Q12。先把 §1 原样写入新文件 docs/plans/batch-r3b-irradiance-probes-spec.md，并在研究文档 §7 每个问题后标注“已裁定→spec §x”，然后再写代码。
- 本批不做：Embree（D06/B03）、dirty-probe 局部重烘、多体积混合、体积边界淡出、texture array、MRT、BC6H 压缩 GI 数据、scrolling/相机锚定 grid、点光源着色。

## 1. 裁定（你不能改）

### 1.1 算法（Q01/Q02/Q03/Q12）
- 方案 A：复用 HdrCubeCapture 光栅 cube 捕获，跨轮反馈 E^k = S + T(E^(k-1))。每一轮所有 probe 采完后才切换到新 E；轮内只读上一轮 E。
- 第 1 轮体积内的间接 diffuse 设为 0，不用全局 irradiance 代替。天空作为捕获背景直接进入 radiance，太阳与其他直接光照照常进入 S，不额外缩放（Q12：能量只来自正常渲染，不加系数）。
- GI 捕获模式（只用于 GI 捕获，不影响反射捕获和主视口）：
  - cull none。GI 捕获变体的颜色目标仍是现有 RGBA16F，回读路径不变。
  - alpha 写入带符号径向距离（米）：s = ±length(worldPos − probePos)。
    - 正面为正，背面为负，与材质双面着色属性无关（2026-10-27 可见性修订）。
    - 天空/背景写 +65504（FP16 最大值）。CPU 端 |s| ≥ Dmax 时按 Dmax 处理，正负号照常判正背面。
  - OPAQUE/MASK 不开混合，直接写 alpha。
  - BLEND 材质在 GI 变体中颜色混合不变；alpha 混合因子设为 src=Zero、dst=One，保留下面不透明表面的距离，与“距离只来自 OPAQUE/MASK”一致。
  - 间接 specular 关闭；直接光（含 specular）、emissive、天空保留。
  - 间接 diffuse 来自上一轮 E 的 atlas。
- 两档进度（D12，只发布完整快照）：
  - 预览档：cube 32²，2 轮。
  - 最终档：cube 64²，3 轮。
  - 每档完成后发布一次完整快照。
- 反射探针捕获排在最终档 GI 发布之后（Q03），捕获时 diffuse 使用最终 GI。
- 编辑失效与排队范围按 §1.7；取消、Play/Profiler 下的行为沿用现有反射烘焙。
- 内部探针的距离矩与方向性天空可见度只在每档第 1 轮计算；外侧几何样本在 Preview 反弹前以 64² 捕获一次。几何在各轮之间不变，后续轮只算 E。

补充裁定（2026-10-22）：
1. 最终档从零开始（第 1 轮体积内间接 diffuse = 0），不用预览档的 E 作为初值；预览档与最终档互相独立，结果不依赖是否经过预览。
2. 体积外的着色点在捕获时仍使用全局 irradiance，与运行时着色一致；“设为 0”只针对体积内。
3. 预览档、最终档的快照发布方式（WriteSession 及资产写盘时机）与现有反射烘焙的完整快照发布完全一致；不为预览档新增内存专用发布路径。

### 1.2 数据（Q04/Q05/Q06）
- 新组件 `IrradianceVolume`，纯数据。
  - 体积范围沿用 Reflection Probe 的 Transform 约定（位置＋缩放＝盒体）。旋转不参与计算，体积始终轴对齐。
  - 作者字段 `spacing`（米）默认 2.0，范围 [0.25, 8.0]；`spacingScale` 默认 (1,1,1)，各轴请求间距为两者乘积。旧场景缺倍率时沿用默认。
- 每轴 N = max(1, ceil(extent / (spacing × spacingScale)))，实际间距 s = extent / N，探针 i 的位置 = min + (i + 0.5) × s。探针不落在盒体表面。总数上限 32768，超出时禁止烘焙并给出原因。
- 采样时，网格坐标钳制在 [0, N-1] 范围内；某轴 N = 1 时，该轴只有一个探针，权重恒为 1。按研究文档的 Sponza AABB，2 m 为 15 × 7 × 10 = 1,050。
- 同场景最多 32 个体积，按实际单元体积、稳定 SceneEntityId 排序；真实 p 选择最细的已就绪来源。局部有效黑/无支持不回退全局。每轮读取完整上一轮集合，每体积沿用独立 DIRV v3；集合事务发布。
- 线性索引 x + Nx*(y + Ny*z)。八面体映射复用 engine/core/math/packing.h，baker 与 shader 共用同一定义。
- atlas：
  - E：内区 6²＋1 px 边框＝8² tile，RGBA16F，存线性 E，约定与 environment_convolution 相同：均匀 L 时 E = πL，已写入单元测试。
  - 几何 atlas：覆盖原网格及外侧一圈的 RG16F atlas，每样本 16×24 tile。上方 16×16 存 d/Dmax 和 (d/Dmax)²；下方并排两个 8×8 存 §1.8 的四档方向性天空可见度。Dmax = 1.5 × √(sx² + sy² + sz²)，sx/sy/sz 为格子实际轴间距；写入 metadata（米制）。
  - probe data：RGBA16F，每个几何样本 1 个 texel，排布与几何 atlas 的 tile 索引相同（columns × rows）；原探针映射到扩展网格的内部 slot。xyz 存 offset（米），w 存有效位。
  - E atlas 的 alpha 固定写 1，有效位只存 probe data 一份。
- 查询位置保留真实 p（normal/view bias 均为 0）；Sky 邻域先排除几何切平面背侧样本。生产距离核不变。
- 新资产类型 Baked Irradiance，持久格式标识 DIRV v3。读取 v1/v2 时明确报错，不写迁移代码；编辑器在结果无法加载时显示 Not baked，不能崩溃或卡住。持久化、AssetId、归属 Scene 以及 Asset Browser 分组（参照 99eb89e1）全部照 Baked Reflection 现有家族；扩展名、kind 命名照同一家族规则。
- runtime-app：Baked Reflection 怎么在 runtime 被消费，GI 就怎么被消费。若 runtime 本来不消费反射，GI 也不接，并在交付中写明。

### 1.3 有效性（Q07/Q10）
- 每档开始前做只算距离的预捕获：cube 16²，每帧最多 12 个探针，不算 E。
- 每个探针统计背面比例、最近背面、最近正面和最远正面的方向与距离。minFront = 0.25 × 最小轴间距：
  - 独立冻结闭合 OPAQUE 几何分类为实体内部：offset += 最近背面方向 × (最近背面距离 + 0.5 × minFront)。
  - 否则，若最近正面距离 < minFront 且最远正面方向远离该近面：沿最远正面方向提出候选，步长不超过所缺间距与该方向首次命中距离一半中的较小者。
- 候选最终 FP16 位移必须满足 `length(offset / spacing) < 0.45`；不安全则保留原位置，不因无法移动而判无效。共迭代 2 次，第 2 次在第 1 次移动后的位置重新预捕获。之后的 E 与距离捕获都使用移动后的位置。预览档和最终档各自独立重定位，不共享结果。
- 有效性由最终 FP16 捕获位置的闭合定向几何包含关系决定；开放薄片背面和材质双面属性不判内部。GPU 保留真实朝向统计，按显式包含标志与数值故障写有效位。无效 probe 在采样中权重为 0。
- 参与集：radiance 用捕获时渲染器实际绘制的全部内容（OPAQUE/MASK/BLEND/emissive）；距离只来自 OPAQUE/MASK 写入颜色 alpha 的带符号径向距离，BLEND 保留已有 alpha。
- 体积内 8 个邻居全部无效或权重为 0 时，输出保守黑色（D04），不回退到天空。

### 1.4 着色（D15）

片 3b 续 2 裁定（2026-10-23，覆盖原第 1 步停止条件及完整 Indirect Only 隔离门槛；不能改）：

1. 2026-10-27 用户批准替换旧边界语义：体积所属按真实接收点 p 判定，不随法线或采样偏移改变；边界内外及正背面共用该规则。原 2026-10-23 的法线偏移所属规则被替换，其余质量门槛不变。
2. F1 门槛改为：Indirect Only 中漫反射分量的平均与最大亮度差都 < 1%（双后端）。镜面分量照常报告数值，不作为门槛。原因见 §9 已知限制。该阶段不修改 reflection_probes.inc 和 R3a 合同；2026-10-23 后续修复按 §1.8 修改全局天空镜面遮挡。墙角比值门槛 ≤ 1.1 保留。
3. D3D12 sampler 堆：查清诊断进程中 1,024 个 sampler 耗尽的增长规律——按视图、绘制、材质还是帧数线性增长，并给出每帧实际分配数。
   - 若随视图数或绘制次数增长（同一 sampler 状态被重复分配），就是缺陷：在 D3D12 的 sampler 分配处按状态去重修复，加回归测试；不调大堆容量。
   - 若只随不同 sampler 状态的数量增长且属于合理上限，就报告数值，不改动。
   - 无论哪种，都在 Sponza 2 m 最终档（每帧 12 面）和预览档（每帧 36 面）下，各跑一次 D3D12 烘焙，确认不会耗尽。
4. F1 通过后继续 E（Auto Bake 默认关闭、按阶段排队）、F2、F3，然后交付。

运行 F3 截图和任何 GPU 测试前，先重建 duct_editor 及相关测试目标，不能拿旧主程序配新 shader。

停止条件：第 2 步后漫反射门槛仍不达标；或 sampler 问题需要改动 RHI 公共接口才能修复。既有 Sponza 有效比例、Scene 持久格式 / Undo 停止条件保持不变。

- shaders/common/indirect_lighting.inc：
  - 按真实 p 判体积所属。一次计算 q = p + geometricNormal × normalBiasMeters + towardCamera × viewBiasMeters；q 用于邻域、三线性坐标和距离查询。当前参数为 0 m / 0 m，渲染域单一配置，不新增作者字段。toProbe 仍用 p 算，包裹权重用几何法线；法线贴图仅改变 E 的方向查询及材质着色。
  - 包裹权重：w = ((dot(normalize(probePos − p), n) + 1) × 0.5)² + 0.2。
  - Chebyshev：若 d > mean，则 v = max(mean2 − mean², 0)，c = v / (v + (d − mean)²)，c = c³，w *= max(c, 0.05)；否则不乘。
  - w = max(w, 1e-6)；若 w < 0.2，则 w *= w² / 0.04。之后乘上三线性权重。无效探针跳过；8 个都无效时输出黑色（D04）。
  - 体积集合外仍用全局 irradiance。按真实 p 归属，不跨墙淡混；局部边界放在实体内或光照相容处。盒比较有四FP32舍入单位的数值余量，不移动采样点。
- 材质 AO 只乘一次。全局 irradiance 路径上已有的 AO 不能在 probe 路径里再乘一次。
- 反射探针 specular 路径不变。
- 调试视图 indirect-only 必须显示 probe 结果，不新增调试模式（D13）。

片 3 补充裁定（2026-10-22，覆盖片 2 的独立 GI 变体结构）：

#### 1. 变体结构（取消 GI 变体）
- GI 采样并入现有前向着色器源码，由运行时的 uniform 标志控制是否启用：没有已发布的体积时标志为 0，跳过采样。删除 `DUCT_IRRADIANCE_VOLUME` 宏、`scene_irradiance.*`、`scene_shadowed_irradiance.*` 及其包登记；前向变体数恢复到片 2 之前的 8 个，不新增。
- 所有前向变体的 Frame 组都固定绑定 `IrradianceVolumeUniforms`、两张 atlas 和 probe data。没有体积时绑定 1×1 默认纹理，归 RenderResidency 所有，与现有默认纹理同一机制。
- 捕获沿用标准 / 阴影变体，加上捕获标志和它自己的管线状态（cull none、alpha 混合因子 Zero/One），不再依赖 `DUCT_INDIRECT_DEBUG`。“关闭间接镜面”和“alpha 写距离”只由捕获标志决定，与调试宏无关。

#### 2. 间接光只组合一次
- diffuse 的 E：按最终法线偏移后的判定点在体积内且体积有效 → `SampleIrradianceVolume`；否则 → 全局 irradiance。
- specular：GI 捕获模式 → 0；全局 prefilter 按 §1.8 受方向性天空可见度约束；局部反射继续按现有覆盖权重混合，不重复乘这份天空遮挡。
- 两者各算一次 Fresnel，最后只调用一次 `ComposeIndirectLighting`，AO 也只在那里乘一次。删掉片 2 中覆盖 `ambient` 的整块代码。
- 新增一个 GPU 测试（双后端）：体积 atlas 填成均匀 E，并令它等于全局 irradiance 在同一法线方向的值；体积内外同材质、同法线的像素读回结果必须一致（容差按 FP16）。用它证明 AO 和 Fresnel 没有算两遍，且无遮挡体积不会改变镜面反射。

#### 3. 捕获接口只留一条
- 删除 `NextView`。反射烘焙改用 `NextViews`，viewsPerFrame = 1，保持现有每帧一个面的节奏。
- `TakeCubes` 仅在反射仍然需要一次拿到整组 cube 时保留，并在头文件里用一行注释写明原因；不需要就删掉，改成流式消费。

#### 4. 消费范围
- 作者视口、Play、runtime-app 都消费已发布的 GI。规则与 Baked Reflection 相同：反射在哪里被消费，GI 就在哪里被消费；反射没被消费的地方 GI 也不接，并在交付中写明。
- indirect-only 调试视图显示 GI 的结果，不新增调试模式。
- 编辑过程中失效的结果按现有反射规则处理（Out of date 期间继续显示旧结果，或直接不显示——以反射现有行为为准，不另立规则）。

#### 5. 证据
- 构建，运行相关单元测试和双后端 GPU 测试，全仓 include / error-policy / clang-format、shader 检查、archmap。
- 用 Sponza（Debug 即可）在同一机位截三张图：烘焙前、烘焙后、indirect-only。这三张只作为证据，不算人工验收；性能测量放到片 5。
- 在 python tools/check_test_edits.py 列出的每个已有测试旁写明修改理由。

#### 停止条件
- 合并变体后，任一后端的管线或 shader 校验失败，且只有恢复独立变体才能修好。
- §2 的等价测试不通过，且原因不在本片的改动里。

### 1.5 捕获调度与内存
- 修改 HdrCubeCapture 调度：每帧可以返回多个 view。
  - 32² 档：每帧最多 6 个 probe（36 face）。
  - 64² 档：每帧最多 2 个 probe（12 face）。外侧几何捕获固定用 64²，也遵守此预算。
  - 以常量形式实现，不做自适应。
- 不扩展 RHI 深度回读；GI 捕获沿用 RGBA16F 颜色与 alpha 距离，默认 Bake 在本帧图中复制到有界 GPU 六面池，不逐面读回原图。
- 距离 tile 由 |s| 计算 d/Dmax 和 (d/Dmax)²。只在每档第 1 轮使用。
- 某个 probe 的第 6 个 face 复制后，在同一帧图中追加 GPU 卷积，写入 E / 几何 / probe-data tile；统计仅回读 32 字节，沿用原重定位与 FP16 位置量化规则。池在消费完成后复用，全程不保留整组原始 cube。
- 下一轮直接采样完整上一轮 GPU 图集，使用与已发布资源相同的线性采样与着色器；预览、最终整档才分块导出并按原资源校验、事务发布。原 CPU 数学和显式捕获入口保留给既有消费者及对照测试，默认 Bake 不隐式回退 CPU。捕获预算、档数、反弹数及外圈几何复用规则不变。

### 1.6 UI（片 4b 用户裁定，2026-10-23）

#### 词汇与格式
- 状态值复用 Reflection Probe：`Not baked` / `Out of date` / `Not saved` / `Baked`；标签与命令用标题大写。
- 用户界面统一使用 `Irradiance`、`Bounce`、`Preview`、`Placing probes`、`Placing sky samples`、`Sky visibility`；最终档不另加名称。不得显示内部术语 GI、E、tier、round、atlas、DIRV、relocation、Dmax、snapshot。
- 数字带千位分隔符，长度带单位 m；不显示等式或公式。

#### Inspector：Irradiance Volume 段，顺序固定
- 各段与 Reflection Probe 实体保持相同顺序：领域组件段在前，Transform 在后。
- 标签/值列分割线贯穿每段内容区，不按属性行切成短线段。
- 只消费现有 Inspector 行、NumberField、Button、只读文字 recipe，不新增 recipe。

| 顺序 | 标签 | 值与行为 |
|---|---|---|
| 1 | `Irradiance` | 与 Reflection Probe 第一行 `Reflection` 的只读状态控件、样式和位置一致。状态后可用 ` · ` 追加 `Queued`、`Baking 640/1,050`、`Saving`、`Cancelled`、`Failed`；不显示 Preview、Final、Bounce。 |
| 2 | `Probe Spacing` | 米制 NumberField，范围 0.25–8，默认 2。 |
| 3 | `Probes` | 主文字 `1,050`，Muted 辅文 `  15 × 7 × 10`。超限时整行 Error 色，值为 `40,000 · Limit 32,768`。 |
| 4 | `Invalid Probes` | 行始终存在。有结果且非零时主文字 `79`、Muted 辅文 `  7.5%`；为零显示 `0`；无结果显示 Muted `—`。比例以当前显示的烘焙结果探针总数为分母。 |
| 5 | `Bounds` | 值列左对齐、自身宽度的 Secondary 按钮 `Fit to Scene`；把 Transform 位置/缩放设为场景可渲染物 AABB 每侧外扩一个 Probe Spacing，进入一次撤销历史。不占用标签列、不撑满整行、不居中。 |
| 6 | 无标签 | 仅有旋转时显示 Warning 图标及 `Rotation ignored. The volume is always axis-aligned.`，位于段末。 |

Warning 样式补充批准：用户已批准给现有 Warning 行补上图标支持；扩展现有行，不新增独立 recipe。

#### Show 与可视化
- `Irradiance Volumes` 位于 Show 菜单的 `Reflection Probes` 之后；每视口独立、默认开启，仅保存会话内存状态。
- 未选中不画盒体或探针球；选中且 Volume Bounds 开启时画盒体，有烘焙结果时增加全部探针球。Show → Irradiance Volumes 控制该视口的盒体及探针球，实体图标仍由 Icons 控制。
- 2026-10-24 用户后续裁定：Show 新增 `Volume Bounds`，默认开、按视口独立、仅会话内保存，统一控制选中 GI / Reflection 外框与 blend 内框。关闭不影响球或 Gizmo，更换选择不自动开启；原 Mesh Bounds 仍默认关。
- 盒线使用场景深度分成两层连续线、不写深度：可见层保留选中色，遮挡层低饱和、低 alpha；当前样式与验收以 control-catalog 的 Viewport Show 合同为准。
- 盒体沿用 Reflection Probe 盒体样式。球位于实际重定位位置，不受光照、不参与光照计算。
- 有效球颜色为按球面法线采样自身 E 后除以 π，再与场景使用同一套曝光和色调映射。
- 半径固定为 `clamp(0.05 × 最小轴间距, 0.05 m, 0.2 m)`；无效球为相同半径的纯红实心球。

#### 图标与创建
- 新图标角色 `EditorIrradianceVolume`，源 SVG 为 `resources/source/design/icons/48/icon-editor-irradiance-volume-48-filled.svg`。
- 图形为正方形描边框与内部 3 × 3 等距实心圆点；无渐变、阴影、文字。采用已确认的实寸原型，并沿用 Reflection Probe 的 viewBox、视觉尺度、填充与圆角规则。
- 按现有生成流程更新 manifest 和 provenance，不手改生成文件。
- 接入 Hierarchy、Inspector 标题、受 Show → Icons 控制的视口实体图标、Asset Browser 烘焙资产；创建菜单仅在 Reflection Probe 同位置有图标时对应接入。
- `Create → Environment → Irradiance Volume` 与 Reflection Probe 同组，同放置规则；默认缩放 10 × 4 × 10 m。
- Asset Browser 的资产类型显示为 `Baked Irradiance`，与 `Baked Reflection` 对应。核实 `Missing Probe (…)` 的来源；缺陷修复，既有合同规定的行为附截图报告而不更改。

#### 状态栏与菜单
- 只有一个 Lighting 状态，活动阶段依次显示：
  1. `Lighting: Placing probes 300/1,050`
  2. `Lighting: Placing sky samples 300/786`，随后 `Lighting: Sky visibility 300/786`（Preview 反弹前）
  3. `Lighting: Irradiance preview · Bounce 1/2 · 640/1,050`
  4. `Lighting: Irradiance · Bounce 2/3 · 640/1,050`
  5. `Lighting: Reflections 5/8`
- 空闲时依反射的聚合规则显示最差状态：`Lighting: Out of date` / `Lighting: Not saved` / `Lighting: Not baked`；全部 Baked 时隐藏。
- `Auto Bake` 复用现有菜单项，不移动、不改名。默认关闭。
- BakeAvailability：至少一个 ReflectionProbe 或 IrradianceVolume；最多 32 个体积，其余保存和数量准入不变。
- Clear Baked 同时清除两类结果。

不得自行改变上述文案、顺序、默认值、颜色、菜单位置、半径与颜色规则；不增加作者字段、Show 项或设置，不改变反射探针 UI。

### 1.7 烘焙范围与 Auto Bake（片 3b，2026-10-23）
- GI 输入：可渲染几何、材质、变换、灯光、环境、IrradianceVolume，不含 ReflectionProbe。
- DirectionalLight 的阶段输入只记录世界空间光照方向、颜色、强度、捕获使用的 Ambient Strength 与阴影参数；不记录位置、缩放或绕光轴的旋转。方向分量以 `1e-5` 为修订精度，消除旋转运算的 FP32 舍入噪声；此精度内的细微变化不要求标过时，实际渲染方向不量化。
- 反射输入：GI 输入 ＋ ReflectionProbe ＋ 已采用的 GI 结果身份。只改 ReflectionProbe → 只有反射过时；GI 重新烘焙后 → 反射也过时。
- `Bake` 只烘过时或缺失的阶段，需要时先 GI、后反射；都不过时时，全部重烘。入口仍然只有一个。
- Auto Bake 复用现有 `duct.command.scene.lighting.auto` 命令与菜单项，菜单位置保持现状，不新增第二份。默认关闭：编辑只标记 Out of date，不自动开始，继续显示旧结果，状态栏显示 `Lighting: Out of date`。开启后沿用现有机制，只排过时的阶段。
- 原条件偏好条款由后续“只改默认值和排队范围”裁定收窄：保留现有会话内 Auto Bake，不扩展 Settings 持久合同。交付写明。不改变 Scene 持久格式或 Undo 模型。
- 阶段物理输入身份写入现有 `.ductbake` recipe 的 `inputRevision`；完整 `sourceSceneRevision` 保持原有 Scene provenance 含义。没有阶段身份的旧 recipe 继续显示结果，但标记过时，重烘后建立阶段身份。
- 方向光输入计算方式调整后，包含方向光的既有 recipe 会标为过时，继续显示原结果；不改持久格式、不迁移修订值，下一次正常烘焙写入当前输入身份。
- 烘焙每帧捕获预算保持 §1.5；重定位预捕获预算按 §1.3。帧率影响在片 5 实测。

### 1.8 方向性天空镜面遮挡（2026-10-23 用户批准）

夹层异常亮及反射盒明暗分区已由 HDR 分量隔离定位为镜面来源；本项覆盖此前“不改反射路径”的限制。
用户批准扩展烘焙数据、升级 DIRV、不做旧格式迁移、不新增作者调参。

- 从每档第 1 轮原始捕获 alpha 判定几何可见性：`+65504` 为天空，正背面的有限几何命中均为遮挡。
  判定先于 Dmax 钳制；远墙不能因距离矩饱和而被当成天空。颜色和 E 大小不参与判断。
- 天空可见度使用带一圈外侧样本的网格，轴数量为 `(Nx+2, Ny+2, Nz+2)`；原 Bounds、Spacing、
  漫反射探针数量、位置、E 与权重不变。内部样本与漫反射探针共用重定位和唯一有效位，不保存同义副本。
  外侧样本位于边界外半个实际格距，使用同一重定位/背面分类算法，不参与 E、预览球或 Inspector 的 Probes/Invalid Probes 统计。
- Preview 前完成原探针的两次重定位，再完成外侧样本的两次重定位及一次 64² 几何捕获，随后进入原来的两次反弹。
  最终档仍独立重定位原探针、清零 E 并执行三次反弹；冻结几何未变，因此复用外侧几何及其位置，不重复捕获。
  状态栏分别显示 `Placing sky samples N/M`、`Sky visibility N/M`；M 只计本次额外样本。
  外侧捕获同样流式回读、jobs 卷积、立即释放 cube，取消和失败沿同一捕获 owner 收尾；不发布部分几何结果。
- 每个几何样本的 RG16F tile 为 16×24：上方 16×16 存内区 14² 的距离矩，下方并排两个 8×8
  存内区 6² 的四档方向可见度，各有独立的八面体折叠边框。roughness = 0、1/3、2/3、1 使用现有
  GGX prefilter 同一核（256 Hammersley 样本）卷积，范围 [0,1]，运行时按方向和粗糙度插值。
  几何 atlas 列数为 `ceil(sqrt(1.5×几何样本数))`，行数向上取整；RGBA16F probe data 采用相同 slot 布局。
- Frame binding 3 原位承载完整几何 atlas，仍共三张 GI 纹理，最坏 local/shadowed 路径仍为
  24 个采样纹理和 63 DWORD。体积 uniform 扩为 64 字节，增加几何 atlas 的列/行，不新增 descriptor。
  Sponza 1,050 个漫反射探针对应 1,836 个几何样本，其中 786 个在外侧；几何 atlas 为 848×840、
  2.717285 MiB，三张纹理合计 3.247063 MiB。最细长的合法 1×1×32,768 网格对应 294,930 个几何样本，
  三张纹理合计约 450.52 MiB，几何图像 10,656×10,632；未突破原有 512 MiB 单文件预算或桌面 16K 图像上限。
- E 继续使用原 8 邻居；天空可见度使用扩展网格中的 8 邻居，并采用相同的有效位、重定位、距离与法线
  权重公式，无有效估计为 0。仅约束全局天空 prefilter 及局部反射混合里的全局剩余项，不乘到局部反射
  cube、漫反射、直接光或 emissive 上。无体积和体积外保持既有全局环境行为。反射捕获消费最终可见度；
  GI 捕获仍关闭间接镜面。
- DIRV v3 保留 100 字节头、Scene/Asset 身份与事务；offset 92 改为完整几何 atlas 字节数。
  v1/v2 需要重新烘焙；未加载结果沿现有 `Not baked` 行为处理，不自动迁移、不覆盖 Scene 作者数据。
- 分开预滤波天空 radiance 与可见度是低频近似；不把它描述为逐像素射线遮挡或精确镜面求交。
  现有探针空间插值与局部反射盒近似仍须由实际图像检查。
- 验证恢复封闭房间**完整间接光**均值/最大值的天空开关差 <1%，保留漫反射和墙角门槛；
  无遮挡均匀天空保持原能量；检验黑天空/远亮墙、方向与粗糙度、格式拒绝和发布/退休。
  额外验证同一封闭盒的内外墙：两表面均处于作者 Bounds 内、原探针全在墙内，外墙镜面保持无遮挡对照的至少 95%，内墙小于 1%。
  Vulkan、D3D12 都运行，并复查 Sponza 原夹层/走廊机位、真实外墙及开放空间，不以压暗整图通过验收。

## 2. 切片（每片：构建＋相关测试＋全仓 include / error-policy / clang-format 检查，然后报告；不跨片堆积）
1. 数据与数学：
   - 组件与序列化、数量/索引、atlas 布局、八面体共用定义。
   - CPU 卷积（一个 cube → E tile＋距离 tile＋背面比例）。
   - DIRV v1 与资产 kind。
   - 单元测试。
2. 捕获：
   - GI 捕获模式、多 view 调度、alpha 距离编码、轮/档流程、分类。
   - 快照发布、BakeAvailability、Clear Baked、状态栏。
3. 着色消费：双后端、AO 规则、indirect-only。
3b. 漏光修正与烘焙范围拆分：§1.2 格子中心、§1.4 DDGI 权重、§1.3 重定位、DIRV v2 / probe data、§1.7。证据与停止条件见 §3.1；停在本片交付点，不开始片 4。
4. UI：创建、Inspector、Show、probe 可视化、文档。交付前自己按 §4 验收脚本完整走一遍并截图。完成后停下，等用户做人工视觉验收。
5. 测量与证据（§3）：在 GPU 卷积提速之后执行 Release 性能验收，并查清现有 Debug 用例中 Vulkan 烘焙比 D3D12 慢约 7 倍的原因；Debug 倍率与 Release 门槛分别记录。

## 3. 测试与证据
- 单元测试（从合同推导，不抄实现）：
  - 八面体往返与边框复制。
  - 均匀环境 L → E 符合 §1.2 约定（误差 < 1%）。
  - 用 FP16 量化 s 后再生成距离矩，在 0.5–30 m 范围内与 float 结果的相对误差 < 1%。
  - 实心立方体内的 probe 被判为无效。
  - 索引布局。
  - DIRV 读写往返与损坏输入报错。
- 集成 fixture：
  - 漏光：两个房间以 0.1 m 墙隔开，一侧有光。暗房贴墙采样点的 E 必须 < 亮房对应点的 1%。
  - 封闭：带一扇窗的封闭盒，室内平均 E 必须低于室外。
- Sponza（Release，2 m）报告：
  - probe 数和无效数。
  - 从点击 Bake 到预览档发布、最终档发布、反射完成三个时间点。
  - 烘焙期间编辑器帧时间（均值/P99）。
  - 烘焙期间相对开始前的峰值 RAM 增量。
  - 1080p/1440p/4K 着色新增 GPU 时间（双后端，方法同 sponza-gpu-baseline）。
- Sponza 截图：同一机位烘焙前/后各一张室内图、indirect-only 一张、选中体积时 probe 可视化一张。
- python tools/check_test_edits.py：逐项说明为什么改动了已有测试。

### 3.1 片 3b 证据与停止条件
1. F1 封闭盒：内部 6 × 3 × 6 m，墙厚 0.3 m；体积正好等于内部盒体，外部亮天空与太阳。内部光源为 1 × 1 m 自发光面片，位于天花板中心下方 0.05 m，朝下、单面、roughness=1、metallic=0，自发光强度为写入 fixture 的固定常量。验证光照隔离，点光源不在范围。
   盒内增加 1 个 ReflectionProbe，盒体等于内部盒体，和 GI 一起烘焙。在 Indirect Only 中，外部天空强度 1 与 0 时，漫反射分量的内部平均亮度和最大亮度差均须 < 1%；镜面分量报告数值但不作为门槛。完整 Indirect Only 的墙角区域平均亮度不得高于墙面中部 × 1.1。Vulkan / D3D12 都测。
2. F2：§3 的双房间 0.1 m 薄墙 fixture 提前测一次，只报数字，不作为本片门槛。
3. F3：Sponza 2 m，片 3 同一机位的烘焙后 / Indirect Only 两张图（选中体积图跳过），每张保留 A、A+B、A+B+C 三个阶段；报告探针数、重定位数、无效数。
4. 构建、相关测试、全仓 include / error-policy / clang-format、shader、archmap；check_test_edits.py 逐项说明已有测试修改理由。

以下任一成立则停下报告：法线偏移修正后 F1 漫反射门槛仍不达标；sampler 问题需要改变 RHI 公共接口；Sponza 2 m 重定位后有效比例低于 70%；依赖拆分需要改变 Scene 持久格式或 Undo 模型。片 4 UI 不在本片范围。

### 3.2 片 4b 正确性与能量门槛

按序执行，各步未通过时停止后续步骤；第 0 步失败允许定位根因并修复，不降低门槛。

1. 双后端空场景：只有均匀亮天空与 4 × 4 × 4 m、spacing 2 的体积，无几何、无太阳，完成 Preview 两轮和最终三轮。所有探针有效、重定位数为零；逐 texel 的 E 与同方向全局 irradiance 相差 < 2%。烘焙后加入 roughness=1 的白色平面，其体积路径与全局路径的 Indirect Only 读回相差 < 2%；预览球颜色读回与 E / π 相差 < 2%。修复后重跑双后端 F1、F2。
2. Sponza：逐有效探针报告第一轮捕获的天空立体角占比 f，以及同方向 E / 全局 E 的平均值；分组为 0、(0, 0.1]、(0.1, 0.3]、> 0.3。报告重定位距离最小值、中位数、P90、最大值（m）。任一 f ≥ 0.25 的有效探针，其 E 低于全局 E 的 10% 时停止。
3. 第 2 步通过后，落实 §1.6 的预览球、图标、Inspector 和文案。
4. 不得为提高亮度调整曝光、强度或其他常量。

## 4. 验收脚本（执行者先完整走一遍并截图，用户再验收）
1. 打开 Sponza，创建 Irradiance Volume，点 Fit to Scene，确认 Probes 为 `1,836  17 × 9 × 12`。
2. Auto Bake 关闭时点 Bake：状态栏依次出现 Placing probes、Irradiance preview、Irradiance、Reflections；全部 Baked 后隐藏。
3. 选中体积：显示小球和盒体，Inspector 显示 Invalid Probes。2 m 间距下球肉眼看为小点，无效球纯红。
4. Probe Spacing 改为 3：Irradiance 为 Out of date，状态栏同状态，不自动烘焙；点 Bake 后先处理体积，再反射。
5. 只移动一个 Reflection Probe 后点 Bake：只出现 Reflections 阶段。
6. Auto Bake 开启后改 Probe Spacing：自动排队，只烘过时阶段。
7. 关闭一个视口 Show → Irradiance Volumes：该视口盒体与球消失，另一视口不变。
8. Clear Baked：两类结果引用消失，Irradiance 为 Not baked、Invalid Probes 为 `—`，室内恢复全局 irradiance。
9. 添加局部精细体积：与全局体积共同 Bake、保存重载，按真实 p 稳定选择，局部黑/无支持不回退。
10. 烘焙、保存并重新打开：结果保留并直接生效。

额外证据：
- Inspector：Not baked、Baking、Baked（Invalid > 0）、超限、旋转 Warning 五张截图。
- Sponza 中庭仰视和中庭地面 Lit 两张同机位对照：朝天探针球不是黑色，墙面不是全黑，2 m 间距下球为小点，四处图标都显示。任一项不满足不得交付。
- 搜索产品代码、测试和文档，旧 UI 词 `Not Baked`、`Outdated`、`GI Preview`、`GI Final`、`Probe Count` 清零；本条为修订说明，保留搜索词。
- 重建 duct_editor，运行相关测试、全仓 include/error-policy/clang-format、shader、archmap；运行 check_test_edits.py 并逐项说明已有测试修改理由。

完成后停下等待用户人工视觉验收，不提交片 4/4b。

## 5. 你不能决定的事
- 上述任何常量、档位、文案、菜单位置、Inspector 顺序。
- 新增作者字段、调试模式、设置或 §1.6 已裁定 `Volume Bounds` 以外的 Show 项。
- 用全局 irradiance 或 AO 填补体积内的空洞。
- 改变反射探针现有行为（§1.1 规定的捕获时序及 §1.6 用户裁定的体积框显示除外）。

## 6. 停止条件（停下报告，不自行换方向）
- 任一后端的 GI 变体无法按管线单独设置 alpha 混合因子。
- FP16 量化测试不达标。
- Sponza Release 最终档完成 > 120 s，或烘焙期间编辑器 P99 帧时间 > 50 ms。
- 峰值 RAM 增量 > 64 MiB。
- 1080p 下 probe 采样新增 GPU 时间 > 0.5 ms。
- 漏光 fixture 不达标，且只能靠增加作者参数或修改裁定常量才能通过。
- 现有测试与本合同冲突。

## 7. 交付
每片列出：改动文件、运行过的命令及结果、未运行项及原因、“摩擦/缺口”一行。

## 8. 开工核对

核对源码基点：`d9532c4e`，分支 `main`；include-boundary 修复 `cc6de918` 与
GPU BC6H slice 6 `d9532c4e` 均已包含（两次 ancestor 检查 exit 0）。
现有 `ColorBlendState` 已分别表达颜色与 alpha 的混合因子，Vulkan 与 D3D12 管线分别映射：
`engine/rendering/rhi/rhi_pipeline.h:89–109`、`engine/rendering/vulkan/vk_common.h:298–307`、
`engine/rendering/d3d12/d3d12_pipeline.cpp:253–263`。本批不扩展 RHI。

## 9. 已知限制

实体几何内部的旧视觉验收限制保留；真实空气夹层不再排除，现按 [可见性校正方案](irradiance-visibility-correction-plan.md) 检查封闭应黑、可见开口应亮。当前修订仍未通过该质量验收。历史巡视记录见 [placement-check/visual-feedback.md](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/visual-feedback.md)。

Fit to Scene 外扩后，靠近薄墙或棱边的外层探针可能向室内漏光。upper (722,242) 实测 Tight 作者 Bounds 外探针贡献加权 E 亮度的 **48.06%**，正常巡视未见明显问题；该值是单点贡献，不是漏光率。依据为 [Fit 外扩与七机位证据](../../build/verification/r3-indirect-lighting/r3b/fit-padding/verification.md)及 [Placed 单点数据](../../build/verification/r3-indirect-lighting/r3b/fit-padding/placement-check/upper-energy.json)。统一网格的 [F1 邻居与能量取证](../../build/verification/r3-indirect-lighting/r3b/lattice-check/f1-visibility/verification.md)表明距离方差受天空距离影响，正常可见的墙外邻居也可能无法由既有 Chebyshev 权重排除；统一网格已撤回，不继续尝试其他权重。

开启 GBV 的 D3D12 长流程烘焙会出现 SDK 内部内存增长（[根因报告](../../build/verification/d3d12-device-removal/README.md)、[纯 API 复现](../../build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/native-standalone/texture_lifetime.cpp)），本候选已跑的短 GPU 测试通过，长流程问题已搁置。

天空可见度是按网格插值的低频近似，屋顶细边等小于一个格子的结构可能残留亮点，见[天空修复报告与同机位对照](../../build/verification/r3-indirect-lighting/r3b/slice4b/sky-visibility/verification.md)。

反射探针使用单一轴对齐盒，影响范围与淡出共用同一个盒；中庭类空间无法同时覆盖内壁又排除外侧屋面，需按 [反射探针放置规则](../reference/editor-ui/scene-tool-panels.md)折中。盒面上仍按 R3a 混合合同退回全局 prefilter，全局天空镜面按 §1.8 接受几何可见度约束。**影响盒与投影盒分离 / 镜面遮挡**列为后续批次，本批不改反射模型。

片 4 第 0 项用户裁定：墙地交界蓝边按局部对照判为镜面，归入上述镜面限制；漫反射沿柱脚的阶梯状浅带判为光从帘子下方进入后形成的真实反弹，不是漏光。单像素蓝通道占比不再作为停止依据，停止定点调查并恢复片 4。完整/镜面/漫反射图及裁定来源进入片 4 交付记录。

体积边界采用硬切换，不做边界淡出。探针按 §1.3 有限重定位；体积内没有有效邻居时输出黑色，
不回退天空。其余不做项保持 §0，不能为通过漏光或性能门槛自行放宽。

片 1 证据：`build/verification/r3-indirect-lighting/r3b/slice1/verification.md`。
组件已进入 Scene v6 持久化与快照克隆，DIRV v1 已注册 kind/默认 loader；CPU 卷积只接收单个
cube 并输出固定尺寸 tile。片 1 不将数学/资源测试记为整批产品验收。

片 2 证据：`build/verification/r3-indirect-lighting/r3b/slice2/verification.md`。
GI 多 view 捕获、符号距离、跨轮反馈、完整档快照、统一写盘采用、双类 Clear/Undo、
BakeAvailability 和状态栏已接线。Vulkan/D3D12 各 28 项捕获回归通过，新增真实 Editor GI
多视图回读失败恢复及原有预览上传失败保留各在双后端通过。两条旧 Reflection 回读回归
首次因窗口焦点前置失败，取得焦点后补跑均通过，实际进入错误注入并验证恢复与不重试。
片 2 累计 400 个不同 C++ 用例通过，不重复计算补跑；全仓 include、错误策略、格式及
shader/archmap 检查通过。完整命令、边界和初次失败记录见上述证据。

片 3 证据：`build/verification/r3-indirect-lighting/r3b/slice3/verification.md`。
统一八个 Forward 变体、作者/Play/共享 runtime 消费、单次 AO/BRDF 组合与 NextViews 调用迁移已完成。
Forward/runtime/residency 单元分别 61/63/46 项通过；双后端各 51 个不同 GPU 用例通过，包含
等 E 体积内外比较、黑 E 真实消费对照、原全局 shader 像素对照、BC5 normal 与 Lit/Wireframe 回归。
三张 Vulkan Debug Sponza 图使用相同机位和 60-probe 粗网格，仅证明本片消费接线，
不替代片 5 的 2 m 网格和性能验收。全部门禁、既有测试变更理由与初次失败修复见证据记录。
上述为片 3 交付时的范围记录；当前片 4/4b 的可达空间视觉验收已关闭，性能证据仍属片 5。

## 10. 片 3b 历史停止与续阶段记录（2026-10-23）

A/B/C 与 DIRV v2 / probe-data 链路已实现。F1 使用固定自发光面片（radiance=16）及一个室内
ReflectionProbe，仍检验完整 Indirect Only 的线性 HDR 输出。原始体积的结果（外扩实验前）：

| 后端 | 平均亮度差 | 最大亮度差 | 墙角/中部最大比值 | 结论 |
|---|---:|---:|---:|---|
| Vulkan | 336.124934% | 96.967522% | 0.964327 | 隔离失败；墙角门槛通过 |
| D3D12 | 336.124943% | 96.967522% | 0.964327 | 隔离失败；墙角门槛通过 |

百分比以天空强度 0 的结果为分母。约 94.863% 的平均亮度差来自漫反射，不是镜面主导。
没有放宽 1% 门槛、改成仅漫反射测试、改变体积范围或继续调整算法。

按停止条件，E（烘焙范围拆分与 Auto Bake 默认/排队调整）、F2、F3 的 A+B+C 图及计数未继续。
Sponza 的 A 和 A+B 均为 1,050 probes、218 invalid，两组同机位图已保存。当前 Auto Bake 仍是
原实现的默认开启，不能把本片记为完整交付。证据、完整双后端漫反射/镜面数值、已有测试修改理由：
`build/verification/r3-indirect-lighting/r3b/slice3b/verification.md`。

### 10.1 续阶段：第 1 步外扩仍未达标，停止

仅在实验 fixture 中把 GI 体积每边外扩 0.05 m（6.1 × 3.1 × 6.1 m，按既定网格规则为
4 × 2 × 4 = 32 probes）；ReflectionProbe、房间、光源和门槛不变。平均 / 最大亮度差：
Vulkan 为 3.649748% / 1.460240%，D3D12 诊断进程为 3.649748% / 1.460240%。未进入第 2 步。

双后端、天空 1 / 0 的逐轮有效探针 E 均值完全相同；两档第 1 轮所有 probe 的天空 alpha
立体角占比最大值与平均值均为 0；F1 六个主视口表面视图中，体积外室内像素均为 0/97,820。
剩余平均亮度差约 99.975% 来自镜面。完整逐轮数值与分项数据见上述停止报告的续阶段补充。

D3D12 默认 1,024 sampler 堆在外扩实验中耗尽，未得到亮度结果；补充数据仅在诊断进程中用
既有 Config 的 2,048 sampler 预算采集，生产默认未改。Editor 和相关测试目标已先行重建；
实验后正式 F1 fixture 已还原为内部盒体大小并重建。没有修改生产采样、合同或门槛。

摩擦/缺口：外扩后完整 F1 仍失败，D3D12 默认 sampler 堆另有资源容量缺口；第 2 步及 E/F2/F3 未继续，改动未提交，片 4 未开始。

### 10.2 续 2：恢复实施

用户确认第 1 步已确认漫反射根因，按 §1.4 实施法线偏移；原始 F1 与外扩结果保留为历史证据。当前 F1 验收已明确改为漫反射平均 / 最大差 <1%，镜面仅报告，完整输出的墙角比值 ≤1.1 保留。D3D12 默认堆容量不扩大，先定位重复分配并在后端内修复；完成后继续 E/F2/F3，不开始片 4。

### 10.3 续 2 完成：F1 通过，E/F2/F3 已交付

共享内外判定改用最终着色法线的 `p + n × SurfaceBias`，原始盒体 fixture 已恢复；
双后端边界面朝内、朝外及双面背面翻转用例通过。F1 漫反射平均亮度差为 Vulkan
0.381484%、D3D12 0.381480%，最大亮度差均为 0.070356%；完整输出的墙角/中部比值
最大 0.791102。镜面仍受 §9 的 R3a 限制，未改反射混合合同。

D3D12 原 sampler 分配随重复视图/绘制增长：仅 4 种状态，首个 72-face 捕获帧新增
597 个 descriptor，次帧又申请 425 个后耗尽。修复在后端按有序原生 sampler 状态表共享，
不改 RHI 公共接口、不扩大默认 1,024 容量。Sponza 2 m 预览 36 face/frame、最终
12 face/frame 全部完成；6,714 帧中仅初始化帧新增 11 个 descriptor，编码阶段另新增 1 个，
high-water=12，所有捕获帧新增 0。

E 已完成：GI/反射输入分离并把阶段输入身份写入既有 recipe；Auto Bake 会话默认关闭，
编辑只标记 Out of date 并保留旧结果，开启后只排过时阶段；手动 Bake 在全部新鲜时全部重烘。
真实项目发布、保存重开、仅反射重烘沿用已采用 GI、Clear/Undo 与取消/失败保留路径均已验证。
Scene 持久格式、Undo 模型、Settings 与菜单位置未改变。

F2 双后端 9 对同坐标薄墙采样，暗/亮 E 比值最大 0.163739%，按本片合同只报告数字。
F3 A、A+B 均为 1,050 probes、218 invalid；最终 A+B+C 双后端均为 528 relocated、
79 invalid，有效比例 92.476190%。同机位烘焙后/Indirect Only 图已保留，仍可见蓝色接缝，
不把数值通过写成人工视觉通过。Editor 与相关测试目标已先行重建；构建、相关测试、
全仓 include/error-policy/clang-format、shader 与 archmap 检查通过。

当前完整结果、图像、命令、已有测试修改理由：
`build/verification/r3-indirect-lighting/r3b/slice3b/continuation2-verification.md`。
片 3b 已由用户验收并纳入本次提交，片 4/5 未开始。
