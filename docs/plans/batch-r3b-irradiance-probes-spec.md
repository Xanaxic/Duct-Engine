# R3b 光照探针（Irradiance Volume）实施规格

状态（2026-10-23）：片 1 已验收并提交 `d81ab8a6`；片 2 已验收并提交 `1b77d822`；片 3 已验收并提交 `8f0e3e21`；片 3b 已由用户验收，本次提交包含“续 2”全部实现与验证：F1 双后端通过、sampler 去重、E/F2/F3 完成；片 4 尚未开始。结果见 §10.3。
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
    - 正面为正，背面为负；双面材质恒为正。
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
- 距离矩只在每档第 1 轮计算（几何在各轮之间不变），后续轮只算 E。不新增“几何是否变化”的状态。

补充裁定（2026-10-22）：
1. 最终档从零开始（第 1 轮体积内间接 diffuse = 0），不用预览档的 E 作为初值；预览档与最终档互相独立，结果不依赖是否经过预览。
2. 体积外的着色点在捕获时仍使用全局 irradiance，与运行时着色一致；“设为 0”只针对体积内。
3. 预览档、最终档的快照发布方式（WriteSession 及资产写盘时机）与现有反射烘焙的完整快照发布完全一致；不为预览档新增内存专用发布路径。

### 1.2 数据（Q04/Q05/Q06）
- 新组件 `IrradianceVolume`，纯数据。
  - 体积范围沿用 Reflection Probe 的 Transform 约定（位置＋缩放＝盒体）。旋转不参与计算，体积始终轴对齐。
  - 作者字段只有 `spacing`（米）：默认 2.0，范围 [0.25, 8.0]。
- 每轴 N = max(1, ceil(extent / spacing))，实际间距 s = extent / N，探针 i 的位置 = min + (i + 0.5) × s。探针不落在盒体表面。总数上限 32768，超出时禁止烘焙并给出原因。
- 采样时，网格坐标钳制在 [0, N-1] 范围内；某轴 N = 1 时，该轴只有一个探针，权重恒为 1。按研究文档的 Sponza AABB，2 m 为 15 × 7 × 10 = 1,050。
- 每个场景只允许 1 个启用的体积。多于 1 个时 BakeAvailability 不可用，提示中列出体积名称。
- 线性索引 x + Nx*(y + Ny*z)。八面体映射复用 engine/core/math/packing.h，baker 与 shader 共用同一定义。
- atlas：
  - E：内区 6²＋1 px 边框＝8² tile，RGBA16F，存线性 E，约定与 environment_convolution 相同：均匀 L 时 E = πL，已写入单元测试。
  - 距离：内区 14²＋边框＝16² tile，RG16F，存 d/Dmax 和 (d/Dmax)²。Dmax = 1.5 × √(sx² + sy² + sz²)，sx/sy/sz 为格子实际轴间距；写入 metadata（米制）。
  - probe data：RGBA16F，每个探针 1 个 texel，排布与 atlas 的 tile 索引相同（columns × rows）。xyz 存 offset（米），w 存有效位。
  - E atlas 的 alpha 固定写 1，有效位只存 probe data 一份。
- 采样偏移：normalBias = viewBias = 0.1 × 最小轴 spacing，固定常量，不暴露给作者。
- 新资产类型 Baked Irradiance Volume，持久格式标识 DIRV v2。读取 v1 时明确报错，不写迁移代码；编辑器在结果无法加载时显示 Not Baked，不能崩溃或卡住。持久化、AssetId、归属 Scene 以及 Asset Browser 分组（参照 99eb89e1）全部照 Baked Reflection 现有家族；扩展名、kind 命名照同一家族规则。
- runtime-app：Baked Reflection 怎么在 runtime 被消费，GI 就怎么被消费。若 runtime 本来不消费反射，GI 也不接，并在交付中写明。

### 1.3 有效性（Q07/Q10）
- 每档开始前做只算距离的预捕获：cube 16²，每帧最多 12 个探针，不算 E。
- 每个探针统计背面比例、最近背面命中的方向与距离、最近正面命中的方向与距离。minFront = 0.25 × 最小轴间距：
  - 背面比例 > 25%：offset += 最近背面方向 × (最近背面距离 + 0.5 × minFront)。
  - 否则，若最近正面距离 < minFront：offset −= 最近正面方向 × (minFront − 最近正面距离)。
- 每轴 offset 钳制在 ±0.45 × 该轴间距。共迭代 2 次，第 2 次在第 1 次移动后的位置重新预捕获。之后的 E 与距离捕获都使用移动后的位置。预览档和最终档各自独立重定位，不共享结果。
- 分类仍由第 1 轮正式捕获的背面比例决定：s < 0 的立体角加权占比 > 25% 判为无效。无效 probe 在采样中权重为 0。
- 参与集：radiance 用捕获时渲染器实际绘制的全部内容（OPAQUE/MASK/BLEND/emissive）；距离只来自 OPAQUE/MASK 写入颜色 alpha 的带符号径向距离，BLEND 保留已有 alpha。
- 体积内 8 个邻居全部无效或权重为 0 时，输出保守黑色（D04），不回退到天空。

### 1.4 着色（D15）

片 3b 续 2 裁定（2026-10-23，覆盖原第 1 步停止条件及完整 Indirect Only 隔离门槛；不能改）：

1. 第 1 步已确认漫反射根因。执行第 2 步：IsInsideIrradianceVolume 的判定点改为 p + n × SurfaceBias，捕获与主视口共用同一函数，并新增边界面内向 / 外向用例（双后端）。fixture 恢复为体积正好等于内部盒体。n 为最终着色法线，含双面材质的背面翻转；SurfaceBias 与采样所用常量相同，不另加容差参数。
2. F1 门槛改为：Indirect Only 中漫反射分量的平均与最大亮度差都 < 1%（双后端）。镜面分量照常报告数值，不作为门槛。原因见 §9 已知限制。不修改 reflection_probes.inc 和 R3a 合同。墙角比值门槛 ≤ 1.1 保留。
3. D3D12 sampler 堆：查清诊断进程中 1,024 个 sampler 耗尽的增长规律——按视图、绘制、材质还是帧数线性增长，并给出每帧实际分配数。
   - 若随视图数或绘制次数增长（同一 sampler 状态被重复分配），就是缺陷：在 D3D12 的 sampler 分配处按状态去重修复，加回归测试；不调大堆容量。
   - 若只随不同 sampler 状态的数量增长且属于合理上限，就报告数值，不改动。
   - 无论哪种，都在 Sponza 2 m 最终档（每帧 12 面）和预览档（每帧 36 面）下，各跑一次 D3D12 烘焙，确认不会耗尽。
4. F1 通过后继续 E（Auto Bake 默认关闭、按阶段排队）、F2、F3，然后交付。

运行 F3 截图和任何 GPU 测试前，先重建 duct_editor 及相关测试目标，不能拿旧主程序配新 shader。

停止条件：第 2 步后漫反射门槛仍不达标；或 sampler 问题需要改动 RHI 公共接口才能修复。既有 Sponza 有效比例、Scene 持久格式 / Undo 停止条件保持不变。

- shaders/common/indirect_lighting.inc：
  - 按 p + n × SurfaceBias 判定着色点在已烘焙体积盒内时，对 8 邻居依次应用下列 DDGI 权重并归一化；toProbe 用未加偏移的着色点算，距离与矩用加偏移后的点算。
  - 包裹权重：w = ((dot(normalize(probePos − p), n) + 1) × 0.5)² + 0.2。
  - Chebyshev：若 d > mean，则 v = max(mean2 − mean², 0)，c = v / (v + (d − mean)²)，c = c³，w *= max(c, 0.05)；否则不乘。
  - w = max(w, 1e-6)；若 w < 0.2，则 w *= w² / 0.04。之后乘上三线性权重。无效探针跳过；8 个都无效时输出黑色（D04）。
  - 盒外仍用全局 irradiance。边界硬切换，本批不淡出，把这一点写进 spec 的已知限制。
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
- specular：捕获模式 → 0；局部反射变体 → 现有反射探针路径；其余 → 全局 prefilter。
- 两者各算一次 Fresnel，最后只调用一次 `ComposeIndirectLighting`，AO 也只在那里乘一次。删掉片 2 中覆盖 `ambient` 的整块代码。
- 新增一个 GPU 测试（双后端）：体积 atlas 填成均匀 E，并令它等于全局 irradiance 在同一法线方向的值；体积内外同材质、同法线的像素读回结果必须一致（容差按 FP16）。用它证明 AO 和 Fresnel 没有算两遍，且镜面反射路径没有变化。

#### 3. 捕获接口只留一条
- 删除 `NextView`。反射烘焙改用 `NextViews`，viewsPerFrame = 1，保持现有每帧一个面的节奏。
- `TakeCubes` 仅在反射仍然需要一次拿到整组 cube 时保留，并在头文件里用一行注释写明原因；不需要就删掉，改成流式消费。

#### 4. 消费范围
- 作者视口、Play、runtime-app 都消费已发布的 GI。规则与 Baked Reflection 相同：反射在哪里被消费，GI 就在哪里被消费；反射没被消费的地方 GI 也不接，并在交付中写明。
- indirect-only 调试视图显示 GI 的结果，不新增调试模式。
- 编辑过程中失效的结果按现有反射规则处理（Outdated 期间继续显示旧结果，或直接不显示——以反射现有行为为准，不另立规则）。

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
  - 64² 档：每帧最多 2 个 probe（12 face）。
  - 以常量形式实现，不做自适应。
- 不扩展 RHI 深度回读；GI 捕获沿用现有 RGBA16F 颜色回读路径。
- 距离 tile 由 |s| 计算 d/Dmax 和 (d/Dmax)²。只在每档第 1 轮使用。
- 某个 probe 的 6 个 face 回读完成后，立刻在 jobs 上卷积成 E tile 和距离 tile，然后丢弃 cube。全程不保留整组 cube。

### 1.6 UI（Q08/Q09/Q11，全部由我定）
- 创建：与 Reflection Probe 放在同一个创建菜单分组，条目名 `Irradiance Volume`。放置规则同 Reflection Probe，默认缩放 10×4×10 m。
- Inspector（IrradianceVolume 段），顺序固定：
  1. `Spacing`：数值框，单位 m，范围同 §1.2。
  2. `Probe Count`：只读，格式 `15 × 7 × 10 = 1,050`；超上限时显示为错误色并附原因。
  3. `Fit to Scene Bounds`：按钮，把 Transform 位置/缩放设为场景可渲染物 AABB，进入 undo。
  4. `Status`：只读，取值 `Not Baked` / `Baking · Preview 1/2` / `Baking · Final 2/3` / `Baked` / `Outdated`。已烘焙时追加 ` · Invalid 37`。
  5. 旋转非单位时显示一行警告：`Rotation is ignored; the volume is always axis-aligned.`
- Show 菜单：新增 `Irradiance Volumes`，放在 `Reflection Probes` 之后，每视口内存设置，默认开。同步更新 scene-tool-panels.md 中的 Show 描述句。
  - 未选中：不画盒体线框。
  - 选中：盒体＋全部 probe 小球。有效 probe 的球面按球面法线方向采样该 probe 的 E 着色；无效 probe 为纯红实心小球。球半径 = 0.1 × 最小轴 spacing。
- 2026-10-24 用户后续裁定：Show 新增 `Volume Bounds`，默认开、按视口独立、仅会话内保存，统一控制选中 GI / Reflection 外框与 blend 内框。关闭不影响球或 Gizmo，更换选择不自动开启；原 Mesh Bounds 仍默认关。
- 盒线使用场景深度分成两层连续线、不写深度：可见层保留选中色，遮挡层低饱和、低 alpha；当前样式与验收以 control-catalog 的 Viewport Show 合同为准。
- 状态栏：只有一个 Lighting 状态。格式 `Lighting: GI Preview 1/2 · 640/1408` → `Lighting: GI Final 3/3 · …` → `Lighting: Reflections 5/8` → 完成态沿用现有文案。N/M 统一为“本轮已完成 probe / 总 probe”。
- Bake 仍是一个入口。BakeAvailability 改为：≥1 个 ReflectionProbe，或恰好 1 个启用的 IrradianceVolume（editor_domain_session.cpp 现有判断处）。
- Clear Baked 同时清除反射结果和 GI 结果。
- 所有新文案写入 scene-tool-panels.md，结构参照 Reflection Probe 一节。

### 1.7 烘焙范围与 Auto Bake（片 3b，2026-10-23）
- GI 输入：可渲染几何、材质、变换、灯光、环境、IrradianceVolume，不含 ReflectionProbe。
- 反射输入：GI 输入 ＋ ReflectionProbe ＋ 已采用的 GI 结果身份。只改 ReflectionProbe → 只有反射过时；GI 重新烘焙后 → 反射也过时。
- `Bake` 只烘过时或缺失的阶段，需要时先 GI、后反射；都不过时时，全部重烘。入口仍然只有一个。
- Auto Bake 复用现有 `duct.command.scene.lighting.auto` 命令与菜单项，菜单位置保持现状，不新增第二份。默认关闭：编辑只标记 Outdated，不自动开始，继续显示旧结果，状态栏显示 `Lighting: Outdated`。开启后沿用现有机制，只排过时的阶段。
- 原条件偏好条款由后续“只改默认值和排队范围”裁定收窄：保留现有会话内 Auto Bake，不扩展 Settings 持久合同。交付写明。不改变 Scene 持久格式或 Undo 模型。
- 阶段物理输入身份写入现有 `.ductbake` recipe 的 `inputRevision`；完整 `sourceSceneRevision` 保持原有 Scene provenance 含义。没有阶段身份的旧 recipe 继续显示结果，但标记过时，重烘后建立阶段身份。
- 烘焙每帧捕获预算保持 §1.5；重定位预捕获预算按 §1.3。帧率影响在片 5 实测。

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
5. 测量与证据（§3）。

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

## 4. 验收脚本（你自己走，用户再走一遍）
1. 打开 Sponza，创建 Irradiance Volume，点 Fit to Scene Bounds，确认 Probe Count = 15 × 7 × 10 = 1,050 附近。
2. 点 Bake，观察状态栏依次出现 GI Preview → GI Final → Reflections → 完成；预览档发布后室内即变暗。
3. 选中体积，看到 probe 小球；柱子内部的 probe 为红色；Inspector 显示 Invalid 数。
4. 把 Spacing 改为 3，状态变为 Outdated；Auto Bake 关闭时不排队，开启时只排过时阶段。
5. Show 中关闭 Irradiance Volumes，盒体和小球全部消失，另一个视口不受影响。
6. Clear Baked 后两类结果都消失，Status = Not Baked，室内恢复全局 irradiance 的亮度。
7. 再加一个体积，Bake 不可用且提示列出两个体积名；删掉其中一个后恢复可用。
8. 保存、重开场景，烘焙结果仍在并直接生效。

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

反射探针在盒面上按 R3a 混合合同退回全局 prefilter；盒体等于室内时，墙面镜面来自天空。影响盒与投影盒分离、镜面遮蔽另立批次。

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
创建/Inspector/Show 属片 4，完整场景与性能证据属片 5；片 4 未开始。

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
编辑只标记 Outdated 并保留旧结果，开启后只排过时阶段；手动 Bake 在全部新鲜时全部重烘。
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
